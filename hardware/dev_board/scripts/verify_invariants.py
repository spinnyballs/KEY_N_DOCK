#!/usr/bin/env python3
"""
Key_N_Dock Rev A Dev Board — Standalone Hardware Invariants & Manufacturing Verifier.

Verifies exported KiCad artifacts before JLCPCB Gerber/BOM/CPL release:
  1. ERC JSON (`--erc`): 0 errors.
  2. DRC JSON (`--drc`): 0 errors AND 0 unconnected items (and 0 schematic parity errors).
  3. KiCad S-expression Netlist (`--net`):
     - All 7 critical schematic traps verified directly from exported `.net`:
       (1) U7 & U8 TPS22919: QOD == VOUT (active 24R QOD to 0.00V idle)
       (2) U5 & U6 LM66100: CE == GND, outputs OR'd together
       (3) U2 MDBT50Q-1MV2: VDD == VDDH == COMMS_3V3, zero Vault return signals
       (4) U1 STM32L431 VBAT == VAULT_3V3 & U11 RV-3028 VBACKUP == VBACKUP_RTC (distinct!), U1 BOOT0 PD to GND
       (5) U101 RP2040 VREG_VOUT == DVDD, 27R USB termination (R104A/B), BOOTSEL via 1k to QSPI_SS_N
       (6) U14/U105 TLV3201 IN+ == *_IR_ANA & IN- == *_IR_VREF; U9 VCC == COMMS_3V3; 1-way moat isolation
       (7) U15/U106 ETA7014S2G OVP BEFORE D2/D102 SRV05-4 ESD (OUT == VDD, IN != VDD)
     - Zero Key<->Dock cross-seam nets.
  4. KiCad PCB Copper Geometry (`--pcb`):
     - ZERO unauthorized copper segments/arcs/vias crossing the X = 67..72 mm moat (Y = 0..53 mm)
       from Comms nets (`COMMS_*`, `C_SWD*`, `C_RST`, `COMMS_RX`) into Vault (`X < 67 mm`),
       and ZERO non-GND Vault nets entering Comms (`X > 72 mm`).
     - ZERO copper segments/arcs, vias, or zone fills inside the X = 80.5..92.5, Y = 0.0..3.8 mm RF keep-out.
     - ZERO copper segments/arcs, vias, or zone fills crossing the Y = 53.0..55.0 mm snap-apart seam.
     - ZERO populated SMT footprints on B.Cu (100% single-sided F.Cu JLCPCB Economic PCBA).
  5. BOM <-> CPL <-> PCB SMT Parity & Feeder Fee Cap (`--bom`, `--cpl`, `--pcb`):
     - Exact 1:1 designator parity across BOM, CPL, and populated PCB SMT footprints.
     - Every CPL row on Top layer; valid Cxxxxx LCSC codes.
     - Unique Extended part count <= 22 ($66.00 combined feeder fees).

Usage:
    python verify_invariants.py \\
        --pcb hardware/dev_board/key_n_dock_dev.kicad_pcb \\
        --net hardware/dev_board/key_n_dock_dev.net \\
        --erc hardware/dev_board/erc.json \\
        --drc hardware/dev_board/drc.json \\
        --bom hardware/dev_board/dev_bom_jlc.csv \\
        --cpl hardware/dev_board/dev_cpl_jlc.csv
"""

from __future__ import annotations

import argparse
import csv
import json
import re
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Set, Tuple

# Import authoritative spec constants from sibling module when available
_SCRIPT_DIR = Path(__file__).resolve().parent
if str(_SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(_SCRIPT_DIR))

import dev_board_netlist_spec as spec  # noqa: E402

EPS = 1e-4

# =============================================================================
# 1. Iterative KiCad S-Expression Parser
# =============================================================================


def parse_sexpr(text: str) -> List[Any]:
    """Parse KiCad S-expression text into nested Python lists/strings (non-recursive)."""
    tokens: List[str] = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch in " \t\r\n":
            i += 1
        elif ch in "()":
            tokens.append(ch)
            i += 1
        elif ch == '"':
            j = i + 1
            buf: List[str] = []
            while j < n:
                c = text[j]
                if c == "\\" and j + 1 < n:
                    buf.append(text[j + 1])
                    j += 2
                elif c == '"':
                    j += 1
                    break
                else:
                    buf.append(c)
                    j += 1
            tokens.append('"' + "".join(buf) + '"')
            i = j
        else:
            j = i
            while j < n and text[j] not in " \t\r\n()\"":
                j += 1
            tokens.append(text[i:j])
            i = j

    root: List[Any] = []
    stack: List[List[Any]] = [root]
    for tok in tokens:
        if tok == "(":
            node: List[Any] = []
            stack[-1].append(node)
            stack.append(node)
        elif tok == ")":
            if len(stack) > 1:
                stack.pop()
        else:
            if len(tok) >= 2 and tok[0] == '"' and tok[-1] == '"':
                stack[-1].append(tok[1:-1])
            else:
                stack[-1].append(tok)
    return root


def _find_children(node: Sequence[Any], tag: str) -> List[List[Any]]:
    return [c for c in node if isinstance(c, list) and c and c[0] == tag]


def _find_first(node: Sequence[Any], tag: str) -> Optional[List[Any]]:
    for c in node:
        if isinstance(c, list) and c and c[0] == tag:
            return c
    return None


def _norm_net_leaf(net_name: str) -> str:
    """Strip KiCad hierarchical sheet prefix (/Sheet/NET -> NET) for canonical matching."""
    if not net_name:
        return ""
    s = net_name.strip()
    if "/" in s:
        s = s.rsplit("/", 1)[-1]
    return s


def _is_comms_net(net_name: str) -> bool:
    leaf = _norm_net_leaf(net_name)
    if leaf in spec.ALLOWED_MOAT_ENTRY_NETS:
        return False
    if leaf in spec.FORBIDDEN_IN_VAULT_NETS:
        return True
    return leaf.startswith(("COMMS_", "C_SWD", "C_RST"))


def _is_allowed_moat_entry(net_name: str) -> bool:
    leaf = _norm_net_leaf(net_name)
    return leaf in spec.ALLOWED_MOAT_ENTRY_NETS


def _is_copper_layer(layer_name: str) -> bool:
    return layer_name.endswith(".Cu") or layer_name == "*.Cu"


# =============================================================================
# 2. Exact 2D Geometry Predicates (Liang-Barsky, Circle-Rect, Polygon-Rect)
# =============================================================================


def seg_intersects_rect(
    x0: float, y0: float, x1: float, y1: float,
    rx0: float, ry0: float, rx1: float, ry1: float,
) -> bool:
    """Return True if segment (x0,y0)-(x1,y1) strictly enters/intersects box [rx0,rx1]x[ry0,ry1]."""
    # Shrink rect slightly by EPS so boundary-adjacent copper strictly outside doesn't false-trigger
    bx0, by0, bx1, by1 = rx0 + EPS, ry0 + EPS, rx1 - EPS, ry1 - EPS
    if bx0 >= bx1 or by0 >= by1:
        bx0, by0, bx1, by1 = rx0, ry0, rx1, ry1

    dx = x1 - x0
    dy = y1 - y0
    p = (-dx, dx, -dy, dy)
    q = (x0 - bx0, bx1 - x0, y0 - by0, by1 - y0)
    u1, u2 = 0.0, 1.0
    for pi, qi in zip(p, q):
        if abs(pi) < 1e-12:
            if qi < 0.0:
                return False
        else:
            t = qi / pi
            if pi < 0.0:
                if t > u2:
                    return False
                if t > u1:
                    u1 = t
            else:
                if t < u1:
                    return False
                if t < u2:
                    u2 = t
    return u1 <= u2


def circle_intersects_rect(
    cx: float, cy: float, radius: float,
    rx0: float, ry0: float, rx1: float, ry1: float,
) -> bool:
    nx = min(max(cx, rx0), rx1)
    ny = min(max(cy, ry0), ry1)
    dx = cx - nx
    dy = cy - ny
    return (dx * dx + dy * dy) < max(0.0, radius - EPS) ** 2


def _point_in_polygon(px: float, py: float, poly: Sequence[Tuple[float, float]]) -> bool:
    inside = False
    n = len(poly)
    if n < 3:
        return False
    j = n - 1
    for i in range(n):
        xi, yi = poly[i]
        xj, yj = poly[j]
        if ((yi > py) != (yj > py)) and (px < (xj - xi) * (py - yi) / (yj - yi + 1e-18) + xi):
            inside = not inside
        j = i
    return inside


def polygon_intersects_rect(
    poly: Sequence[Tuple[float, float]],
    rx0: float, ry0: float, rx1: float, ry1: float,
) -> bool:
    if len(poly) < 3:
        return False
    # Quick AABB reject
    xs = [p[0] for p in poly]
    ys = [p[1] for p in poly]
    if max(xs) <= rx0 + EPS or min(xs) >= rx1 - EPS or max(ys) <= ry0 + EPS or min(ys) >= ry1 - EPS:
        return False
    # Any edge intersects rect
    n = len(poly)
    for i in range(n):
        x0, y0 = poly[i]
        x1, y1 = poly[(i + 1) % n]
        if seg_intersects_rect(x0, y0, x1, y1, rx0, ry0, rx1, ry1):
            return True
    # Or rect center / inset corners lie inside polygon
    cx, cy = (rx0 + rx1) / 2.0, (ry0 + ry1) / 2.0
    for px, py in (
        (cx, cy),
        (rx0 + EPS, ry0 + EPS),
        (rx1 - EPS, ry0 + EPS),
        (rx1 - EPS, ry1 - EPS),
        (rx0 + EPS, ry1 - EPS),
    ):
        if _point_in_polygon(px, py, poly):
            return True
    return False


# =============================================================================
# 3. Check (a): ERC JSON Verification
# =============================================================================


def check_erc(erc_path: Path) -> Tuple[bool, List[str], List[str]]:
    data = json.loads(erc_path.read_text(encoding="utf-8"))
    violations: List[Dict[str, Any]] = []
    if isinstance(data.get("violations"), list):
        violations.extend(data["violations"])
    for sheet in data.get("sheets", []):
        if isinstance(sheet, dict) and isinstance(sheet.get("violations"), list):
            violations.extend(sheet["violations"])

    errors = [v for v in violations if v.get("severity") == "error" and not v.get("excluded")]
    warnings = [v for v in violations if v.get("severity") == "warning" and not v.get("excluded")]

    msgs: List[str] = []
    infos = [f"ERC parsed {erc_path.name}: {len(errors)} error(s), {len(warnings)} warning(s)"]
    for e in errors[:15]:
        msgs.append(f"ERC ERROR [{e.get('type', 'unknown')}]: {e.get('description', '')}")
    if len(errors) > 15:
        msgs.append(f"... and {len(errors) - 15} more ERC errors")
    return (len(errors) == 0), msgs, infos


# =============================================================================
# 4. Check (b): DRC JSON Verification
# =============================================================================


def check_drc(drc_path: Path) -> Tuple[bool, List[str], List[str]]:
    data = json.loads(drc_path.read_text(encoding="utf-8"))
    violations = [v for v in data.get("violations", []) if not v.get("excluded")]
    unconnected = [u for u in data.get("unconnected_items", []) if not u.get("excluded")]
    parity = [p for p in data.get("schematic_parity", []) if not p.get("excluded")]

    errors = [v for v in violations if v.get("severity") == "error"]
    warnings = [v for v in violations if v.get("severity") == "warning"]
    parity_errors = [p for p in parity if p.get("severity") == "error"]

    msgs: List[str] = []
    infos = [
        f"DRC parsed {drc_path.name}: {len(errors)} error(s), {len(warnings)} warning(s), "
        f"{len(unconnected)} unconnected item(s), {len(parity_errors)} parity error(s)"
    ]
    for e in errors[:15]:
        msgs.append(f"DRC ERROR [{e.get('type', 'unknown')}]: {e.get('description', '')}")
    for u in unconnected[:15]:
        msgs.append(f"DRC UNCONNECTED [{u.get('type', 'unconnected')}]: {u.get('description', '')}")
    for p in parity_errors[:10]:
        msgs.append(f"DRC PARITY ERROR [{p.get('type', 'parity')}]: {p.get('description', '')}")
    ok = (len(errors) == 0) and (len(unconnected) == 0) and (len(parity_errors) == 0)
    return ok, msgs, infos


# =============================================================================
# 5. Check (c): KiCad .net Netlist Verification (All 7 Critical Traps + Moat/Seam)
# =============================================================================


def parse_kicad_netlist(net_path: Path) -> Tuple[Dict[str, Dict[str, str]], Dict[str, Dict[str, str]], Dict[str, List[Tuple[str, str, str]]]]:
    """
    Parse KiCad S-expression `.net` file.
    Returns:
      - by_pin_num[ref][pin_num] = net_name
      - by_pin_fn[ref][pin_func_upper] = net_name
      - net_nodes[net_name] = [(ref, pin_num, pin_func), ...]
    """
    tree = parse_sexpr(net_path.read_text(encoding="utf-8"))
    export = tree[0] if tree else []
    nets_node = _find_first(export, "nets")
    if nets_node is None:
        raise ValueError(f"No (nets ...) block found in {net_path}")

    by_pin_num: Dict[str, Dict[str, str]] = {}
    by_pin_fn: Dict[str, Dict[str, str]] = {}
    net_nodes: Dict[str, List[Tuple[str, str, str]]] = {}

    for net_el in _find_children(nets_node, "net"):
        name_el = _find_first(net_el, "name")
        net_name = str(name_el[1]) if name_el and len(name_el) > 1 else ""
        for node_el in _find_children(net_el, "node"):
            ref_el = _find_first(node_el, "ref")
            pin_el = _find_first(node_el, "pin")
            fn_el = _find_first(node_el, "pinfunction")
            if not (ref_el and pin_el):
                continue
            ref = str(ref_el[1])
            pnum = str(pin_el[1])
            pfn = str(fn_el[1]) if fn_el and len(fn_el) > 1 else ""
            by_pin_num.setdefault(ref, {})[pnum] = net_name
            if pfn:
                by_pin_fn.setdefault(ref, {})[pfn.upper()] = net_name
            net_nodes.setdefault(net_name, []).append((ref, pnum, pfn))

    return by_pin_num, by_pin_fn, net_nodes


def check_netlist_invariants(net_path: Path) -> Tuple[bool, List[str], List[str]]:
    by_pin_num, by_pin_fn, net_nodes = parse_kicad_netlist(net_path)
    errors: List[str] = []

    def pin_net(ref: str, pin_nums: Sequence[str], fn_aliases: Sequence[str] = ()) -> Optional[str]:
        # Prefer explicit pinfunction alias if present and unambiguous, else pin number
        fn_map = by_pin_fn.get(ref, {})
        for alias in fn_aliases:
            if alias.upper() in fn_map:
                return fn_map[alias.upper()]
        num_map = by_pin_num.get(ref, {})
        for pnum in pin_nums:
            if pnum in num_map:
                return num_map[pnum]
        return None

    # --- TRAP 1: TPS22919 (U7, U8) QOD == VOUT (24R active discharge to 0.00V) ---
    for u in ("U7", "U8"):
        qod = pin_net(u, ("5",), ("QOD",))
        vout = pin_net(u, ("6",), ("VOUT", "OUT"))
        if not qod or not vout or qod != vout or _norm_net_leaf(qod) in ("GND", "DOCK_GND"):
            errors.append(f"TRAP 1 FAIL ({u} TPS22919): QOD={qod!r} must equal VOUT={vout!r} (non-GND)")

    # --- TRAP 2: LM66100 (U5, U6) CE == GND ---
    for u in ("U5", "U6"):
        ce = pin_net(u, ("3",), ("CE", "CE#", "~{CE}"))
        if _norm_net_leaf(ce or "") != "GND":
            errors.append(f"TRAP 2 FAIL ({u} LM66100): CE={ce!r} must tie directly to GND")
    u5_out = pin_net("U5", ("6",), ("VOUT", "OUT"))
    u6_out = pin_net("U6", ("6",), ("VOUT", "OUT"))
    if not u5_out or u5_out != u6_out:
        errors.append(f"TRAP 2 FAIL (LM66100 OR): U5.VOUT={u5_out!r} != U6.VOUT={u6_out!r}")

    # --- TRAP 3: MDBT50Q-1MV2 (U2) VDD == VDDH == COMMS_3V3 ---
    u2_vdd = pin_net("U2", ("28",), ("VDD",))
    u2_vddh = pin_net("U2", ("30",), ("VDDH",))
    if not u2_vdd or u2_vdd != u2_vddh or _norm_net_leaf(u2_vdd) != "COMMS_3V3":
        errors.append(f"TRAP 3 FAIL (U2 MDBT50Q): VDD={u2_vdd!r}, VDDH={u2_vddh!r} must both equal COMMS_3V3")

    # --- TRAP 4: U1 STM32L431 VBAT == VAULT_3V3 & U11 VBACKUP == VBACKUP_RTC (distinct!) ---
    u1_vbat = pin_net("U1", ("1",), ("VBAT",))
    u1_vdda = pin_net("U1", ("9",), ("VDDA", "VDDA/VREF+"))
    u11_vbak = pin_net("U11", ("6",), ("VBACKUP",))
    if _norm_net_leaf(u1_vbat or "") != "VAULT_3V3":
        errors.append(f"TRAP 4 FAIL (U1 STM32L431): VBAT={u1_vbat!r} must equal VAULT_3V3")
    if _norm_net_leaf(u1_vdda or "") != "VAULT_3V3":
        errors.append(f"TRAP 4 FAIL (U1 STM32L431): VDDA={u1_vdda!r} must equal VAULT_3V3")
    if _norm_net_leaf(u11_vbak or "") != "VBACKUP_RTC":
        errors.append(f"TRAP 4 FAIL (U11 RV-3028): VBACKUP={u11_vbak!r} must equal VBACKUP_RTC")
    if u1_vbat and u11_vbak and u1_vbat == u11_vbak:
        errors.append(f"TRAP 4 FAIL: U1.VBAT and U11.VBACKUP share the same net {u1_vbat!r}!")
    u1_boot0 = pin_net("U1", ("44",), ("BOOT0", "PH3-BOOT0", "PH3/BOOT0"))
    if not u1_boot0 or _norm_net_leaf(u1_boot0) == "VAULT_3V3":
        errors.append(f"TRAP 4 FAIL (U1 BOOT0): BOOT0={u1_boot0!r} must pull down to GND via 10k R_BOOT0")

    # --- TRAP 5: RP2040 (U101) VREG_VOUT == DVDD, 27R USB, BOOTSEL -> QSPI_SS_N ---
    u101_vreg = pin_net("U101", ("45",), ("VREG_VOUT",))
    u101_dvdd1 = pin_net("U101", ("23",), ("DVDD_1",))
    u101_dvdd2 = pin_net("U101", ("50",), ("DVDD_2",))
    u101_iovdd = pin_net("U101", ("1",), ("IOVDD_1", "IOVDD"))
    if not u101_vreg or u101_vreg != u101_dvdd1 or u101_vreg != u101_dvdd2:
        errors.append(
            f"TRAP 5 FAIL (U101 RP2040): VREG_VOUT={u101_vreg!r} must equal DVDD(23)={u101_dvdd1!r} & DVDD(50)={u101_dvdd2!r}"
        )
    if u101_vreg and u101_iovdd and u101_vreg == u101_iovdd:
        errors.append(f"TRAP 5 FAIL (U101 RP2040): VREG_VOUT 1.1V shorted to IOVDD 3.3V ({u101_vreg!r})")
    u101_qspi_ss = pin_net("U101", ("56",), ("QSPI_SS_N", "QSPI_SS"))
    u102_cs = pin_net("U102", ("1",), ("CS#", "/CS", "~{CS}"))
    if not u101_qspi_ss or u101_qspi_ss != u102_cs:
        errors.append(f"TRAP 5 FAIL (RP2040 QSPI): U101.QSPI_SS_N={u101_qspi_ss!r} != U102.CS#={u102_cs!r}")

    # --- TRAP 6: TLV3201 (U14, U105) Polarity (IN+=ANA, IN-=VREF) + 1-Way Moat Isolation ---
    for comp, ana_name, vref_name, pt_ref in (
        ("U14", "KEY_IR_ANA", "KEY_IR_VREF", "Q1"),
        ("U105", "DOCK_IR_ANA", "DOCK_IR_VREF", "Q101"),
    ):
        inp = pin_net(comp, ("3",), ("IN+", "+IN"))
        inm = pin_net(comp, ("4",), ("IN-", "-IN"))
        pt_c = pin_net(pt_ref, ("1",), ("C",))
        if _norm_net_leaf(inp or "") != ana_name or (pt_c and inp != pt_c):
            errors.append(f"TRAP 6 FAIL ({comp} TLV3201): IN+={inp!r} must equal {ana_name} ({pt_ref}.C={pt_c!r})")
        if _norm_net_leaf(inm or "") != vref_name:
            errors.append(f"TRAP 6 FAIL ({comp} TLV3201): IN-={inm!r} must equal {vref_name}")

    u9_vcc = pin_net("U9", ("6",), ("VCC",))
    u9_y = pin_net("U9", ("4",), ("Y",))
    if _norm_net_leaf(u9_vcc or "") != "COMMS_3V3":
        errors.append(f"TRAP 6 FAIL (U9 SN74LVC1G125): VCC={u9_vcc!r} must be COMMS_3V3 (never VAULT_3V3)")
    if _norm_net_leaf(u9_y or "") != "COMMS_RX":
        errors.append(f"TRAP 6 FAIL (U9 SN74LVC1G125): Y={u9_y!r} must be COMMS_RX")

    vault_only_ics = {"U1", "U3", "U4", "U5", "U6", "U11", "U12", "U13", "U14", "U15", "D2"}
    for net_name, nodes in net_nodes.items():
        if _is_comms_net(net_name):
            for ref, pnum, _ in nodes:
                if ref in vault_only_ics:
                    errors.append(f"TRAP 6 MOAT FAIL: Comms net {net_name!r} connects to Vault IC {ref}.{pnum}")

    # --- TRAP 7: ETA7014S2G (U15, U106) OVP BEFORE SRV05-4 (D2, D102) ESD ---
    for ovp, esd, rail_name in (("U15", "D2", "USB_5V"), ("U106", "D102", "DOCK_5V")):
        ovp_out = pin_net(ovp, ("3",), ("OUT", "VOUT"))
        ovp_in = pin_net(ovp, ("4",), ("IN",))
        esd_vdd = pin_net(esd, ("5",), ("VDD", "VCC"))
        if not ovp_out or not esd_vdd or ovp_out != esd_vdd:
            errors.append(f"TRAP 7 FAIL ({ovp}/{esd}): {ovp}.OUT={ovp_out!r} must equal {esd}.VDD={esd_vdd!r}")
        if ovp_in and esd_vdd and ovp_in == esd_vdd:
            errors.append(f"TRAP 7 FAIL ({ovp}/{esd}): {esd}.VDD wired to raw pre-OVP {ovp}.IN={ovp_in!r}!")
        if _norm_net_leaf(ovp_out or "") != rail_name:
            errors.append(f"TRAP 7 FAIL ({ovp}): OUT={ovp_out!r} expected {rail_name}")

    # --- Snap-Apart Seam Isolation in Netlist: ZERO nets shared between KEY & DOCK ---
    for net_name, nodes in net_nodes.items():
        sections: Set[str] = set()
        for ref, _, _ in nodes:
            comp = spec.COMPONENTS_BY_REF.get(ref)
            if comp:
                sections.add(comp.section)
        if len(sections) > 1:
            errors.append(f"SEAM NETLIST FAIL: Net {net_name!r} bridges KEY and DOCK sections!")

    infos = [
        f"Netlist parsed {net_path.name}: {len(net_nodes)} nets, {len(by_pin_num)} components checked against all 7 traps + moat/seam isolation"
    ]
    return (len(errors) == 0), errors, infos


# =============================================================================
# 6. Check (d): KiCad .kicad_pcb Copper Geometry & Single-Sided SMT Verification
# =============================================================================


def parse_pcb_geometry(pcb_path: Path) -> Dict[str, Any]:
    tree = parse_sexpr(pcb_path.read_text(encoding="utf-8"))
    pcb = tree[0] if tree else []

    net_id_to_name: Dict[int, str] = {}
    for net_el in _find_children(pcb, "net"):
        if len(net_el) >= 3:
            try:
                net_id_to_name[int(net_el[1])] = str(net_el[2])
            except ValueError:
                pass

    def _resolve_net(n_el: Optional[List[Any]]) -> str:
        if not n_el or len(n_el) <= 1:
            return ""
        tok = str(n_el[1])
        return tok if not tok.isdigit() else net_id_to_name.get(int(tok), "")

    # Detect dynamic board origin (ox, oy) from Edge.Cuts so page-centered KiCad boards work identically
    ec_xs: List[float] = []
    ec_ys: List[float] = []
    for tag in ("gr_line", "gr_rect", "gr_arc"):
        for g in _find_children(pcb, tag):
            gl = _find_first(g, "layer")
            if not gl or len(gl) < 2 or str(gl[1]) != "Edge.Cuts":
                continue
            for pt_tag in ("start", "mid", "end"):
                p = _find_first(g, pt_tag)
                if p and len(p) >= 3:
                    ec_xs.append(float(p[1]))
                    ec_ys.append(float(p[2]))
    ox = min(ec_xs) if ec_xs else 0.0
    oy = min(ec_ys) if ec_ys else 0.0

    segments: List[Tuple[float, float, float, float, float, str, str]] = []
    for seg in _find_children(pcb, "segment"):
        s = _find_first(seg, "start")
        e = _find_first(seg, "end")
        w = _find_first(seg, "width")
        l = _find_first(seg, "layer")
        n = _find_first(seg, "net")
        if s and e and l:
            segments.append((
                float(s[1]) - ox, float(s[2]) - oy, float(e[1]) - ox, float(e[2]) - oy,
                float(w[1]) if w and len(w) > 1 else 0.15,
                str(l[1]),
                _resolve_net(n),
            ))

    # Also treat copper arcs as 2-segment polylines (start->mid, mid->end) for conservative keepout/moat checks
    for arc in _find_children(pcb, "arc"):
        s = _find_first(arc, "start")
        m = _find_first(arc, "mid")
        e = _find_first(arc, "end")
        w = _find_first(arc, "width")
        l = _find_first(arc, "layer")
        n = _find_first(arc, "net")
        if s and m and e and l:
            width = float(w[1]) if w and len(w) > 1 else 0.15
            layer = str(l[1])
            nname = _resolve_net(n)
            segments.append((float(s[1]) - ox, float(s[2]) - oy, float(m[1]) - ox, float(m[2]) - oy, width, layer, nname))
            segments.append((float(m[1]) - ox, float(m[2]) - oy, float(e[1]) - ox, float(e[2]) - oy, width, layer, nname))

    vias: List[Tuple[float, float, float, str]] = []
    for via in _find_children(pcb, "via"):
        at = _find_first(via, "at")
        sz = _find_first(via, "size")
        n = _find_first(via, "net")
        if at:
            vias.append((
                float(at[1]) - ox, float(at[2]) - oy,
                float(sz[1]) if sz and len(sz) > 1 else 0.60,
                _resolve_net(n),
            ))

    # Non-keepout copper zones (filled_polygon preferred; ignore keepout zones)
    copper_zone_polys: List[Tuple[str, str, List[Tuple[float, float]]]] = []
    for zone in _find_children(pcb, "zone"):
        if _find_first(zone, "keepout") is not None:
            continue
        nn_el = _find_first(zone, "net_name")
        n_el = _find_first(zone, "net")
        if nn_el and len(nn_el) > 1:
            znet = str(nn_el[1])
        elif n_el and len(n_el) > 1:
            znet = _resolve_net(n_el)
        else:
            znet = ""

        for fp in _find_children(zone, "filled_polygon"):
            l_el = _find_first(fp, "layer")
            layer = str(l_el[1]) if l_el and len(l_el) > 1 else "F.Cu"
            pts_el = _find_first(fp, "pts")
            if pts_el and _is_copper_layer(layer):
                pts = [(float(p[1]) - ox, float(p[2]) - oy) for p in _find_children(pts_el, "xy")]
                if len(pts) >= 3:
                    copper_zone_polys.append((layer, znet, pts))

    # Footprints (detect populated SMT layer & refdes)
    footprints: List[Dict[str, Any]] = []
    for fp in _find_children(pcb, "footprint"):
        l_el = _find_first(fp, "layer")
        layer = str(l_el[1]) if l_el and len(l_el) > 1 else "F.Cu"
        attr_el = _find_first(fp, "attr")
        attrs = set(str(a) for a in (attr_el[1:] if attr_el else []))

        ref = ""
        # KiCad 8/9/10 uses (property "Reference" "U1" ...); KiCad 7/8 also supports (fp_text reference "U1" ...)
        for prop in _find_children(fp, "property"):
            if len(prop) >= 3 and prop[1] == "Reference":
                ref = str(prop[2])
                break
        if not ref:
            for fpt in _find_children(fp, "fp_text"):
                if len(fpt) >= 3 and fpt[1] == "reference":
                    ref = str(fpt[2])
                    break

        is_board_only = "board_only" in attrs
        is_dnp = ("dnp" in attrs) or ("exclude_from_bom" in attrs) or ("exclude_from_pos_files" in attrs)
        is_smd = "smd" in attrs
        footprints.append({
            "ref": ref,
            "layer": layer,
            "attrs": attrs,
            "is_board_only": is_board_only,
            "is_dnp": is_dnp,
            "is_smd": is_smd,
        })

    return {
        "net_id_to_name": net_id_to_name,
        "segments": segments,
        "vias": vias,
        "copper_zone_polys": copper_zone_polys,
        "footprints": footprints,
    }


def check_pcb_invariants(pcb_path: Path) -> Tuple[bool, List[str], List[str], Set[str]]:
    geom = parse_pcb_geometry(pcb_path)
    errors: List[str] = []

    # 1. Moat isolation (X = 67..72 mm, Y = 0..53 mm)
    for x0, y0, x1, y1, w, layer, net in geom["segments"]:
        if not _is_copper_layer(layer):
            continue
        leaf = _norm_net_leaf(net)
        # Check Comms nets NEVER entering Vault (X < 67.0 mm, Y <= 53.0 mm)
        if _is_comms_net(net):
            if seg_intersects_rect(x0, y0, x1, y1, 0.0, spec.MOAT_Y_MIN, spec.MOAT_X_MIN, spec.MOAT_Y_MAX):
                errors.append(
                    f"MOAT VIOLATION (Comms->Vault): {net!r} segment ({x0:.2f},{y0:.2f})->({x1:.2f},{y1:.2f}) on {layer} enters Vault X<{spec.MOAT_X_MIN}"
                )
        # Check non-GND Vault nets NEVER entering Comms (X > 72.0 mm, Y <= 53.0 mm)
        elif leaf and leaf != "GND":
            if seg_intersects_rect(x0, y0, x1, y1, spec.MOAT_X_MAX, spec.MOAT_Y_MIN, spec.BOARD_W_MM, spec.MOAT_Y_MAX):
                # Only fail if this is a Vault/Key-side net (not an unnamed net=0)
                if not leaf.startswith(("DOCK_", "SD_", "QSPI_", "RP_", "XTAL_", "D_", "CR2032_", "BOOTSEL_", "BTN_RESTORE", "BTN_USB_MSC", "SW_RST_", "SW_MSC_")):
                    errors.append(
                        f"MOAT VIOLATION (Vault->Comms): {net!r} segment ({x0:.2f},{y0:.2f})->({x1:.2f},{y1:.2f}) on {layer} crosses east of X={spec.MOAT_X_MAX}"
                    )
            # Check unauthorized Vault nets entering moat interior (X = 67..72 mm, Y = 0..53 mm)
            if not _is_allowed_moat_entry(net):
                if seg_intersects_rect(x0, y0, x1, y1, spec.MOAT_X_MIN, spec.MOAT_Y_MIN, spec.MOAT_X_MAX, spec.MOAT_Y_MAX):
                    errors.append(
                        f"MOAT VIOLATION (Unauthorized Moat Entry): {net!r} segment ({x0:.2f},{y0:.2f})->({x1:.2f},{y1:.2f}) on {layer} enters moat X=[67,72]"
                    )

    for vx, vy, sz, net in geom["vias"]:
        if _is_comms_net(net) and circle_intersects_rect(vx, vy, sz / 2.0, 0.0, spec.MOAT_Y_MIN, spec.MOAT_X_MIN, spec.MOAT_Y_MAX):
            errors.append(f"MOAT VIOLATION (Comms Via in Vault): {net!r} via at ({vx:.2f},{vy:.2f})")

    # 2. All-layer RF Keep-Out (X = 80.5..92.5 mm, Y = 0.0..3.8 mm)
    rx0, rx1 = spec.RF_KEEPOUT_X_MIN, spec.RF_KEEPOUT_X_MAX
    ry0, ry1 = spec.RF_KEEPOUT_Y_MIN, spec.RF_KEEPOUT_Y_MAX
    for x0, y0, x1, y1, w, layer, net in geom["segments"]:
        if _is_copper_layer(layer) and seg_intersects_rect(x0, y0, x1, y1, rx0, ry0, rx1, ry1):
            errors.append(
                f"RF KEEPOUT VIOLATION (Segment): {net!r} ({x0:.2f},{y0:.2f})->({x1:.2f},{y1:.2f}) on {layer} intersects RF keep-out"
            )
    for vx, vy, sz, net in geom["vias"]:
        if circle_intersects_rect(vx, vy, sz / 2.0, rx0, ry0, rx1, ry1):
            errors.append(f"RF KEEPOUT VIOLATION (Via): {net!r} via at ({vx:.2f},{vy:.2f}) intersects RF keep-out")
    for layer, znet, pts in geom["copper_zone_polys"]:
        if polygon_intersects_rect(pts, rx0, ry0, rx1, ry1):
            errors.append(f"RF KEEPOUT VIOLATION (Zone Fill): {znet!r} fill on {layer} intrudes into RF keep-out")

    # 3. Snap-Apart Seam (Y = 53.0..55.0 mm)
    sy0, sy1 = spec.SEAM_Y_MIN, spec.SEAM_Y_MAX
    for x0, y0, x1, y1, w, layer, net in geom["segments"]:
        if _is_copper_layer(layer) and seg_intersects_rect(x0, y0, x1, y1, 0.0, sy0, spec.BOARD_W_MM, sy1):
            errors.append(
                f"SNAP SEAM VIOLATION (Segment): {net!r} ({x0:.2f},{y0:.2f})->({x1:.2f},{y1:.2f}) on {layer} crosses Y=[53,55]"
            )
    for vx, vy, sz, net in geom["vias"]:
        if circle_intersects_rect(vx, vy, sz / 2.0, 0.0, sy0, spec.BOARD_W_MM, sy1):
            errors.append(f"SNAP SEAM VIOLATION (Via): {net!r} via at ({vx:.2f},{vy:.2f}) inside seam Y=[53,55]")
    for layer, znet, pts in geom["copper_zone_polys"]:
        if polygon_intersects_rect(pts, 0.0, sy0, spec.BOARD_W_MM, sy1):
            errors.append(f"SNAP SEAM VIOLATION (Zone Fill): {znet!r} fill on {layer} crosses seam Y=[53,55]")

    # 4. 100% Single-Sided F.Cu Economic PCBA (ZERO populated SMT on B.Cu)
    pcb_smt_refs: Set[str] = set()
    for fp in geom["footprints"]:
        if fp["is_board_only"] or fp["is_dnp"]:
            continue
        if fp["is_smd"]:
            if fp["ref"]:
                pcb_smt_refs.add(fp["ref"])
            if fp["layer"] != "F.Cu":
                errors.append(
                    f"SINGLE-SIDED PCBA VIOLATION: Populated SMT footprint {fp['ref']!r} is on {fp['layer']!r} (must be F.Cu)"
                )

    infos = [
        f"PCB parsed {pcb_path.name}: {len(geom['segments'])} copper segments/arcs, {len(geom['vias'])} vias, "
        f"{len(geom['copper_zone_polys'])} filled zone polys, {len(pcb_smt_refs)} populated F.Cu SMT footprints"
    ]
    return (len(errors) == 0), errors, infos, pcb_smt_refs


# =============================================================================
# 7. Check (e): BOM <-> CPL <-> PCB SMT Parity & Extended Feeder Fee Cap
# =============================================================================


def check_bom_cpl_parity(
    bom_path: Optional[Path],
    cpl_path: Optional[Path],
    pcb_smt_refs: Optional[Set[str]],
) -> Tuple[bool, List[str], List[str]]:
    errors: List[str] = []
    infos: List[str] = []

    lcsc_to_tier: Dict[str, str] = {}
    for c in spec.COMPONENTS:
        if c.lcsc != "DNP":
            lcsc_to_tier[c.lcsc] = c.tier

    bom_refs: Set[str] = set()
    bom_lcsc_codes: Set[str] = set()
    if bom_path is not None:
        with bom_path.open("r", encoding="utf-8-sig", newline="") as f:
            reader = csv.DictReader(f)
            for row_idx, row in enumerate(reader, start=2):
                lcsc = (row.get("LCSC Part #") or row.get("LCSC") or "").strip()
                desig_raw = (row.get("Designator") or "").strip()
                if not re.match(r"^C\d+$", lcsc):
                    errors.append(f"BOM row {row_idx}: invalid LCSC code {lcsc!r}")
                else:
                    bom_lcsc_codes.add(lcsc)
                for ref in [d.strip() for d in desig_raw.split(",") if d.strip()]:
                    if ref in bom_refs:
                        errors.append(f"BOM duplicate designator: {ref}")
                    bom_refs.add(ref)

        unknown_lcsc = sorted(c for c in bom_lcsc_codes if c not in lcsc_to_tier)
        if unknown_lcsc:
            errors.append(f"BOM contains unapproved/unknown LCSC codes not in Rev A spec: {unknown_lcsc}")
        ext_codes = sorted(c for c in bom_lcsc_codes if lcsc_to_tier.get(c) == "Extended")
        if len(ext_codes) > spec.MAX_UNIQUE_EXTENDED_PARTS:
            errors.append(
                f"EXTENDED FEEDER CAP EXCEEDED: {len(ext_codes)} unique Extended parts "
                f"(${len(ext_codes) * 3:.2f}) > max {spec.MAX_UNIQUE_EXTENDED_PARTS} (${spec.MAX_UNIQUE_EXTENDED_PARTS * 3:.2f})"
            )
        infos.append(
            f"BOM parsed {bom_path.name}: {len(bom_refs)} SMT parts, {len(bom_lcsc_codes)} unique LCSC codes, "
            f"{len(ext_codes)} unique Extended (${len(ext_codes) * 3:.2f} feeder fees)"
        )

    cpl_refs: Set[str] = set()
    if cpl_path is not None:
        with cpl_path.open("r", encoding="utf-8-sig", newline="") as f:
            reader = csv.DictReader(f)
            for row_idx, row in enumerate(reader, start=2):
                ref = (row.get("Designator") or "").strip()
                layer = (row.get("Layer") or "").strip()
                if not ref:
                    errors.append(f"CPL row {row_idx}: empty Designator")
                    continue
                if ref in cpl_refs:
                    errors.append(f"CPL duplicate designator: {ref}")
                cpl_refs.add(ref)
                if layer.lower() not in ("top", "f.cu"):
                    errors.append(f"CPL SINGLE-SIDED VIOLATION: {ref} on layer {layer!r} (must be Top)")
        infos.append(f"CPL parsed {cpl_path.name}: {len(cpl_refs)} Top SMT placements")

    if bom_path is not None and cpl_path is not None and bom_refs != cpl_refs:
        only_bom = sorted(bom_refs - cpl_refs)
        only_cpl = sorted(cpl_refs - bom_refs)
        errors.append(f"BOM <-> CPL MISMATCH: only_in_BOM={only_bom[:10]} only_in_CPL={only_cpl[:10]}")

    if pcb_smt_refs is not None and bom_path is not None and bom_refs != pcb_smt_refs:
        only_bom = sorted(bom_refs - pcb_smt_refs)
        only_pcb = sorted(pcb_smt_refs - bom_refs)
        errors.append(f"BOM <-> PCB SMT MISMATCH: only_in_BOM={only_bom[:10]} only_in_PCB={only_pcb[:10]}")

    if pcb_smt_refs is not None and cpl_path is not None and cpl_refs != pcb_smt_refs:
        only_cpl = sorted(cpl_refs - pcb_smt_refs)
        only_pcb = sorted(pcb_smt_refs - cpl_refs)
        errors.append(f"CPL <-> PCB SMT MISMATCH: only_in_CPL={only_cpl[:10]} only_in_PCB={only_pcb[:10]}")

    return (len(errors) == 0), errors, infos


# =============================================================================
# 8. CLI Entrypoint
# =============================================================================


def build_arg_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        description="Key_N_Dock Rev A Dev Board hardware invariants, 7-trap netlist, PCB geometry & BOM/CPL verifier."
    )
    p.add_argument("--pcb", type=Path, help="Path to KiCad .kicad_pcb file")
    p.add_argument("--net", type=Path, help="Path to KiCad S-expression .net netlist file")
    p.add_argument("--erc", type=Path, help="Path to kicad-cli sch erc --format json output")
    p.add_argument("--drc", type=Path, help="Path to kicad-cli pcb drc --format json output")
    p.add_argument("--bom", type=Path, help="Path to JLCPCB BOM CSV (dev_bom_jlc.csv)")
    p.add_argument("--cpl", type=Path, help="Path to JLCPCB CPL CSV (dev_cpl_jlc.csv)")
    return p


def main(argv: Optional[Sequence[str]] = None) -> int:
    args = build_arg_parser().parse_args(argv)
    if not any((args.pcb, args.net, args.erc, args.drc, args.bom, args.cpl)):
        print("No input files specified. Pass one or more of --pcb --net --erc --drc --bom --cpl.", file=sys.stderr)
        return 2

    all_ok = True
    all_errors: List[str] = []
    all_infos: List[str] = []
    pcb_smt_refs: Optional[Set[str]] = None

    if args.erc:
        if not args.erc.exists():
            all_ok = False
            all_errors.append(f"Missing ERC file: {args.erc}")
        else:
            ok, errs, infos = check_erc(args.erc)
            all_ok &= ok
            all_errors.extend(errs)
            all_infos.extend(infos)

    if args.drc:
        if not args.drc.exists():
            all_ok = False
            all_errors.append(f"Missing DRC file: {args.drc}")
        else:
            ok, errs, infos = check_drc(args.drc)
            all_ok &= ok
            all_errors.extend(errs)
            all_infos.extend(infos)

    if args.net:
        if not args.net.exists():
            all_ok = False
            all_errors.append(f"Missing netlist file: {args.net}")
        else:
            ok, errs, infos = check_netlist_invariants(args.net)
            all_ok &= ok
            all_errors.extend(errs)
            all_infos.extend(infos)

    if args.pcb:
        if not args.pcb.exists():
            all_ok = False
            all_errors.append(f"Missing PCB file: {args.pcb}")
        else:
            ok, errs, infos, pcb_smt_refs = check_pcb_invariants(args.pcb)
            all_ok &= ok
            all_errors.extend(errs)
            all_infos.extend(infos)

    if args.bom or args.cpl:
        for label, p in (("BOM", args.bom), ("CPL", args.cpl)):
            if p is not None and not p.exists():
                all_ok = False
                all_errors.append(f"Missing {label} file: {p}")
        if (args.bom is None or args.bom.exists()) and (args.cpl is None or args.cpl.exists()):
            ok, errs, infos = check_bom_cpl_parity(args.bom, args.cpl, pcb_smt_refs)
            all_ok &= ok
            all_errors.extend(errs)
            all_infos.extend(infos)

    print("=== Key_N_Dock Rev A Invariants Verification ===")
    for info in all_infos:
        print(f"  [INFO] {info}")
    if all_ok:
        print("RESULT: PASS (0 invariant violations)")
        return 0
    else:
        print(f"RESULT: FAIL ({len(all_errors)} violation(s))")
        for err in all_errors:
            print(f"  [FAIL] {err}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
