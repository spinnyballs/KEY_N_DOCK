#!/usr/bin/env python3
"""
Key_N_Dock Rev A (100.0 x 100.0 mm Snap-Apart Dev Board) — Native KiCad 10 PCB Generator,
Disjoint-Half Single-Pass Isolation-Safe Autorouter (FreeRouting v2.6.0),
Pre-Dropped In1.Cu GND Fanout Vias, Zone Filler & JLCPCB Fab/Preview Exporter.

Run with KiCad 10 bundled Python (native pcbnew):
    "<path-to-kicad-10>/bin/python" -u hardware/dev_board/scripts/generate_pcb_and_route.py
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Set, Tuple

import pcbnew

SCRIPT_DIR = Path(__file__).resolve().parent
DEV_BOARD_DIR = SCRIPT_DIR.parent
REPO_ROOT = DEV_BOARD_DIR.parent.parent

if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import dev_board_netlist_spec as spec
import verify_invariants as vi

# Tool paths (auto-resolved from environment, KiCad bundled bin, or PATH)
_KICAD_BIN = Path(sys.executable).resolve().parent
KICAD_CLI = Path(
    os.environ.get("KICAD_CLI")
    or shutil.which("kicad-cli")
    or str(_KICAD_BIN / ("kicad-cli.exe" if os.name == "nt" else "kicad-cli"))
)
JAVA_EXE = Path(os.environ.get("JAVA_EXE") or shutil.which("java") or "java")
FREEROUTING_JAR = Path(os.environ.get("FREEROUTING_JAR", "freerouting.jar"))

FP_LIB_DIR = DEV_BOARD_DIR / "lib" / "knd_lcsc.pretty"
PIN_AUDIT_PATH = DEV_BOARD_DIR / "lib" / "pin_audit.json"
NETLIST_PATH = DEV_BOARD_DIR / "fab" / "key_n_dock_dev.net"
BOM_PATH = DEV_BOARD_DIR / "dev_bom_jlc.csv"
CPL_PATH = DEV_BOARD_DIR / "dev_cpl_jlc.csv"
PCB_PATH = DEV_BOARD_DIR / "key_n_dock_dev.kicad_pcb"
FAB_DIR = DEV_BOARD_DIR / "fab"
LAYERS_DIR = FAB_DIR / "layers"
DRC_PATH = FAB_DIR / "key_n_dock_dev_drc.json"
GERBERS_ZIP_PATH = FAB_DIR / "key_n_dock_dev_gerbers.zip"

# Physical orientation overrides where factory EasyEDA footprint 0-deg differs from board-edge facing:
# USB-C_SMD-TYPE-C-31-M-12_1: at rot=270 deg in KiCad, front receptacle faces -X (Left Edge X=0)
# and signal pads face +X (into the board).
ROTATION_OVERRIDES: Dict[str, float] = {
    "J1": 270.0,
    "J101": 270.0,
}

# Fine placement tweaks (x, y) to satisfy strict factory courtyard / edge clearances
PLACEMENT_OVERRIDES: Dict[str, Tuple[float, float]] = {
    "J_SWD_D": (13.0, 94.5),  # +1.5mm X shift so 1x3 header courtyard cleanly clears H7 M3 mounting hole
}

# Mounting holes adjusted so M3 screw-head courtyards (r=3.25mm) strictly clear U2 RF keepout & J102 SD slot
MOUNTING_HOLES_BOARD_MM: Tuple[Tuple[float, float], ...] = (
    (4.5, 4.5),    # H1 Key TL
    (96.0, 11.0),  # H2 Key TR (south/east of U2 ceramic chip antenna RF keepout)
    (4.5, 48.5),   # H3 Key BL
    (95.5, 48.5),  # H4 Key BR
    (4.5, 59.5),   # H5 Dock TL
    (81.5, 58.6),  # H6 Dock TR (clear of J102 microSD and C_U104 courtyards)
    (4.5, 95.5),   # H7 Dock BL
    (95.5, 95.5),  # H8 Dock BR
)

# Plane-backed / fine-pitch (0.4mm RP2040, 0.5mm STM32/UQFN) power & GND nets use 0.18mm fanout necks
# into the solid In1.Cu/In2.Cu copper planes so they strictly clear adjacent 0.4mm-pitch pads by >=0.21mm (>0.20mm POWER rule).
FINE_PITCH_PLANE_POWER_NETS: Set[str] = {
    "GND",
    "DOCK_GND",
    "VAULT_3V3",
    "COMMS_3V3",
    "DOCK_3V3",
    "DOCK_1V1",
    "VBACKUP_RTC",
    "IR_PWR",
    "IR_RX_PWR",
    "CR2032_POS",
    "DOCK_VBACKUP",
}

L_FCU = pcbnew.F_Cu
L_IN1 = pcbnew.In1_Cu
L_IN2 = pcbnew.In2_Cu
L_BCU = pcbnew.B_Cu


def mm(val: float) -> int:
    return pcbnew.FromMM(val)


def pt(x: float, y: float) -> pcbnew.VECTOR2I:
    return pcbnew.VECTOR2I_MM(x, y)


def parse_netlist_full(net_path: Path) -> Tuple[Dict[str, Dict[str, Any]], Dict[str, List[Tuple[str, str]]]]:
    tree = vi.parse_sexpr(net_path.read_text(encoding="utf-8"))
    export = tree[0]

    comp_meta: Dict[str, Dict[str, Any]] = {}
    comps_node = vi._find_first(export, "components")
    if comps_node:
        for comp_el in vi._find_children(comps_node, "comp"):
            ref_el = vi._find_first(comp_el, "ref")
            val_el = vi._find_first(comp_el, "value")
            fp_el = vi._find_first(comp_el, "footprint")
            sp_el = vi._find_first(comp_el, "sheetpath")
            ts_el = vi._find_first(comp_el, "tstamps")
            if not ref_el:
                continue
            ref = str(ref_el[1])
            sheet_ts = "/"
            if sp_el:
                st = vi._find_first(sp_el, "tstamps")
                if st and len(st) > 1:
                    sheet_ts = str(st[1])
            comp_ts = str(ts_el[1]) if ts_el and len(ts_el) > 1 else ""
            full_path = f"{sheet_ts.rstrip('/')}/{comp_ts}" if comp_ts else sheet_ts
            ds_el = vi._find_first(comp_el, "datasheet")
            desc_el = vi._find_first(comp_el, "description")
            fields: Dict[str, str] = {}
            fields_node = vi._find_first(comp_el, "fields")
            if fields_node:
                for f_el in vi._find_children(fields_node, "field"):
                    fn_el = vi._find_first(f_el, "name")
                    if fn_el and len(fn_el) > 1:
                        fname = str(fn_el[1])
                        fval = str(f_el[2]) if len(f_el) > 2 and isinstance(f_el[2], str) else ""
                        fields[fname] = fval
            for p_el in vi._find_children(comp_el, "property"):
                pn = vi._find_first(p_el, "name")
                pv = vi._find_first(p_el, "value")
                if pn and len(pn) > 1 and pv and len(pv) > 1:
                    k = str(pn[1])
                    if k in ("LCSC", "LCSC Part", "Tier"):
                        fields[k] = str(pv[1])
            comp_meta[ref] = {
                "path": full_path,
                "value": str(val_el[1]) if val_el and len(val_el) > 1 else "",
                "footprint": str(fp_el[1]) if fp_el and len(fp_el) > 1 else "",
                "datasheet": str(ds_el[1]) if ds_el and len(ds_el) > 1 else "",
                "description": str(desc_el[1]) if desc_el and len(desc_el) > 1 else "",
                "fields": fields,
            }

    net_to_nodes: Dict[str, List[Tuple[str, str]]] = {}
    nets_node = vi._find_first(export, "nets")
    if nets_node:
        for net_el in vi._find_children(nets_node, "net"):
            name_el = vi._find_first(net_el, "name")
            if not name_el or len(name_el) < 2:
                continue
            net_name = str(name_el[1])
            nodes: List[Tuple[str, str]] = []
            for node_el in vi._find_children(net_el, "node"):
                r_el = vi._find_first(node_el, "ref")
                p_el = vi._find_first(node_el, "pin")
                if r_el and p_el:
                    nodes.append((str(r_el[1]), str(p_el[1])))
            if nodes:
                net_to_nodes[net_name] = nodes

    return comp_meta, net_to_nodes


def configure_board_stackup_and_rules(board: pcbnew.BOARD) -> None:
    ds = board.GetDesignSettings()
    board.SetCopperLayerCount(4)

    board.SetLayerName(L_FCU, "F.Cu")
    board.SetLayerName(L_IN1, "In1.Cu")
    board.SetLayerName(L_IN2, "In2.Cu")
    board.SetLayerName(L_BCU, "B.Cu")
    board.SetLayerType(L_FCU, pcbnew.LT_SIGNAL)
    board.SetLayerType(L_IN1, pcbnew.LT_POWER)
    board.SetLayerType(L_IN2, pcbnew.LT_POWER)
    board.SetLayerType(L_BCU, pcbnew.LT_SIGNAL)

    ds.SetBoardThickness(mm(1.6))
    ds.m_CopperEdgeClearance = mm(0.30)
    ds.m_TrackMinWidth = mm(0.127)
    ds.m_ViasMinSize = mm(0.45)
    ds.m_ViasMinAnnularWidth = mm(0.10)
    ds.m_MinThroughDrill = mm(0.20)
    ds.m_HoleClearance = mm(0.25)
    ds.m_HoleToHoleMin = mm(0.25)
    ds.m_MinClearance = mm(0.127)
    ds.m_SilkClearance = mm(0.0)
    ds.m_SolderMaskExpansion = mm(0.05)
    ds.m_SolderMaskMinWidth = mm(0.10)

    tb = board.GetTitleBlock()
    tb.SetTitle("Key_N_Dock Rev A — 100x100mm Snap-Apart Dev Board")
    tb.SetRevision("Rev A (0.3)")
    tb.SetCompany("Key_N_Dock")
    tb.SetDate("2026-12-05")
    tb.SetComment(0, "4-Layer JLC04161H-3313 1.6mm ENIG | 100% F.Cu Economic PCBA (150 SMT + 20 DNP)")
    tb.SetComment(1, "Top: Pocket Key Dev (STM32L431 + 1-Way Moat + nRF52840) | Bot: Dock Dev (RP2040)")


def add_edge_line(board: pcbnew.BOARD, x0: float, y0: float, x1: float, y1: float, width_mm: float = 0.15) -> None:
    seg = pcbnew.PCB_SHAPE(board)
    seg.SetShape(pcbnew.SHAPE_T_SEGMENT)
    seg.SetLayer(pcbnew.Edge_Cuts)
    seg.SetStart(pt(x0, y0))
    seg.SetEnd(pt(x1, y1))
    seg.SetWidth(mm(width_mm))
    board.Add(seg)


def add_silk_line(
    board: pcbnew.BOARD, x0: float, y0: float, x1: float, y1: float, layer: int = pcbnew.F_SilkS, width_mm: float = 0.16
) -> None:
    seg = pcbnew.PCB_SHAPE(board)
    seg.SetShape(pcbnew.SHAPE_T_SEGMENT)
    seg.SetLayer(layer)
    seg.SetStart(pt(x0, y0))
    seg.SetEnd(pt(x1, y1))
    seg.SetWidth(mm(width_mm))
    board.Add(seg)


def add_silk_text(
    board: pcbnew.BOARD,
    text: str,
    x: float,
    y: float,
    size_mm: float = 1.2,
    thickness_mm: float = 0.18,
    angle_deg: float = 0.0,
    layer: int = pcbnew.F_SilkS,
) -> None:
    t = pcbnew.PCB_TEXT(board)
    t.SetText(text)
    t.SetPosition(pt(x, y))
    t.SetLayer(layer)
    t.SetTextSize(pcbnew.VECTOR2I_MM(size_mm, size_mm))
    t.SetTextThickness(mm(thickness_mm))
    t.SetTextAngleDegrees(angle_deg)
    if layer == pcbnew.B_SilkS:
        t.SetMirrored(True)
    board.Add(t)


def sanitize_footprint_silkscreen(fp: pcbnew.FOOTPRINT, min_width_mm: float = 0.16) -> None:
    min_w = mm(min_width_mm)
    for item in fp.GraphicalItems():
        if item.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS):
            if hasattr(item, "GetWidth") and item.GetWidth() < min_w:
                item.SetWidth(min_w)
    ref = fp.Reference()
    ref.SetTextSize(pcbnew.VECTOR2I_MM(0.85, 0.85))
    ref.SetTextThickness(mm(0.16))
    fp.Value().SetVisible(False)


def build_board_outline_and_mechanicals(board: pcbnew.BOARD) -> None:
    outer_pts = [
        (0.0, 0.0),
        (100.0, 0.0),
        (100.0, 53.0),
        (85.0, 53.0),
        (85.0, 55.0),
        (100.0, 55.0),
        (100.0, 100.0),
        (0.0, 100.0),
        (0.0, 55.0),
        (15.0, 55.0),
        (15.0, 53.0),
        (0.0, 53.0),
    ]
    for i in range(len(outer_pts)):
        x0, y0 = outer_pts[i]
        x1, y1 = outer_pts[(i + 1) % len(outer_pts)]
        add_edge_line(board, x0, y0, x1, y1)

    for sx0, sx1 in ((21.0, 47.0), (53.0, 79.0)):
        slot_pts = [(sx0, 53.0), (sx1, 53.0), (sx1, 55.0), (sx0, 55.0)]
        for i in range(len(slot_pts)):
            x0, y0 = slot_pts[i]
            x1, y1 = slot_pts[(i + 1) % len(slot_pts)]
            add_edge_line(board, x0, y0, x1, y1)

    for idx, (hx, hy) in enumerate(MOUNTING_HOLES_BOARD_MM, start=1):
        fp = pcbnew.FootprintLoad(str(FP_LIB_DIR), "MountingHole_M3")
        fp.SetReference(f"H{idx}")
        fp.SetValue("M3_NPTH")
        fp.Reference().SetVisible(False)
        fp.Value().SetVisible(False)
        fp.SetPosition(pt(hx, hy))
        fp.SetAttributes(pcbnew.FP_BOARD_ONLY | pcbnew.FP_EXCLUDE_FROM_BOM | pcbnew.FP_EXCLUDE_FROM_POS_FILES)
        sanitize_footprint_silkscreen(fp)
        board.Add(fp)

    mb_idx = 0
    for bx in spec.MOUSE_BITE_BRIDGES_X_MM:
        for by in (53.0, 55.0):
            for dx in (-2.0, -1.0, 0.0, 1.0, 2.0):
                mb_idx += 1
                fp = pcbnew.FootprintLoad(str(FP_LIB_DIR), "MouseBite_0.55mm")
                fp.SetReference(f"MB{mb_idx}")
                fp.SetValue("MB_0.55mm")
                fp.Reference().SetVisible(False)
                fp.Value().SetVisible(False)
                fp.SetPosition(pt(bx + dx, by))
                fp.SetAttributes(pcbnew.FP_BOARD_ONLY | pcbnew.FP_EXCLUDE_FROM_BOM | pcbnew.FP_EXCLUDE_FROM_POS_FILES)
                board.Add(fp)

    for mx in (67.0, 72.0):
        y = 2.0
        while y < 51.0:
            add_silk_line(board, mx, y, mx, min(y + 1.5, 51.0), layer=pcbnew.B_SilkS, width_mm=0.16)
            y += 3.0
    add_silk_text(board, "KEY_N_DOCK REV A - KEY DEV (STM32L431 + 1-WAY MOAT + NRF52840)", 50.0, 2.0, 1.1, 0.18, 0.0, pcbnew.B_SilkS)
    add_silk_text(board, "KEY_N_DOCK REV A - OPTICAL DOCK DEV (RP2040 + 940NM + SD)", 50.0, 97.5, 1.1, 0.18, 0.0, pcbnew.B_SilkS)
    add_silk_text(board, "1-WAY MOAT (0.00V IDLE)", 69.5, 26.5, 1.0, 0.16, 90.0, pcbnew.B_SilkS)
    add_silk_text(board, "RF KEEPOUT", 86.5, 2.0, 1.0, 0.16, 0.0, pcbnew.B_SilkS)


def add_keepout_zone(
    board: pcbnew.BOARD,
    name: str,
    x0: float,
    y0: float,
    x1: float,
    y1: float,
    layers: Sequence[int],
    no_tracks: bool = True,
    no_vias: bool = True,
    no_pads: bool = False,
    no_fills: bool = True,
    no_footprints: bool = False,
) -> pcbnew.ZONE:
    z = pcbnew.ZONE(board)
    z.SetZoneName(name)
    z.SetIsRuleArea(True)
    lset = pcbnew.LSET()
    for lyr in layers:
        lset.AddLayer(lyr)
    z.SetLayerSet(lset)
    z.SetDoNotAllowTracks(no_tracks)
    z.SetDoNotAllowVias(no_vias)
    z.SetDoNotAllowPads(no_pads)
    z.SetDoNotAllowZoneFills(no_fills)
    z.SetDoNotAllowFootprints(no_footprints)
    outline = z.Outline()
    outline.NewOutline()
    for px, py in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
        outline.Append(mm(px), mm(py))
    board.Add(z)
    return z


def add_copper_zone(
    board: pcbnew.BOARD,
    name: str,
    net_name: str,
    layer: int,
    poly_pts: Sequence[Tuple[float, float]],
    clearance_mm: float = 0.20,
    min_thickness_mm: float = 0.20,
    thermal_gap_mm: float = 0.25,
    thermal_bridge_mm: float = 0.30,
    priority: int = 0,
) -> pcbnew.ZONE:
    z = pcbnew.ZONE(board)
    z.SetZoneName(name)
    net = board.FindNet(net_name)
    if net is None:
        raise RuntimeError(f"Zone {name}: net {net_name!r} not found on board")
    z.SetNet(net)
    z.SetLayer(layer)
    z.SetLocalClearance(mm(clearance_mm))
    z.SetMinThickness(mm(min_thickness_mm))
    z.SetThermalReliefGap(mm(thermal_gap_mm))
    z.SetThermalReliefSpokeWidth(mm(thermal_bridge_mm))
    z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL)
    z.SetAssignedPriority(priority)
    z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    outline = z.Outline()
    outline.NewOutline()
    for px, py in poly_pts:
        outline.Append(mm(px), mm(py))
    board.Add(z)
    return z


def fixup_factory_footprint_quirks(fp: pcbnew.FOOTPRINT, ref: str) -> None:
    if ref in ("J1", "J101"):
        for pad in fp.Pads():
            pnum = str(pad.GetNumber()).strip()
            if pnum == "" and pad.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
                pad.SetAttribute(pcbnew.PAD_ATTRIB_NPTH)
                pad.SetLayerSet(pcbnew.LSET.AllCuMask())
            elif pnum in ("A1B12", "A4B9", "B1A12", "B4A9"):
                pad.SetShape(pcbnew.PAD_SHAPE_RECT)
                pad.SetSize(pcbnew.VECTOR2I_MM(0.60, 1.30))
                pad.SetLocalClearance(mm(0.127))
            else:
                pad.SetLocalClearance(mm(0.127))
        fp.SetLocalClearance(mm(0.127))

    if ref in ("U10", "U101", "U1", "U3", "U5", "U6", "U7", "U8", "U9", "U11", "U12", "U14", "U105"):
        for pad in fp.Pads():
            pad.SetLocalClearance(mm(0.127))
        fp.SetLocalClearance(mm(0.127))

    if ref == "U101":
        to_remove = [it for it in fp.GraphicalItems() if it.GetLayer() == pcbnew.F_CrtYd]
        for it in to_remove:
            fp.Remove(it)
        corners = [(-4.05, -4.05), (4.05, -4.05), (4.05, 4.05), (-4.05, 4.05)]
        pos = fp.GetPosition()
        for i in range(4):
            x0, y0 = corners[i]
            x1, y1 = corners[(i + 1) % 4]
            s = pcbnew.PCB_SHAPE(fp)
            s.SetShape(pcbnew.SHAPE_T_SEGMENT)
            s.SetLayer(pcbnew.F_CrtYd)
            s.SetStart(pcbnew.VECTOR2I(pos.x + mm(x0), pos.y + mm(y0)))
            s.SetEnd(pcbnew.VECTOR2I(pos.x + mm(x1), pos.y + mm(y1)))
            s.SetWidth(mm(0.05))
            fp.Add(s)


def place_all_components(
    board: pcbnew.BOARD,
    comp_meta: Dict[str, Dict[str, Any]],
    net_to_nodes: Dict[str, List[Tuple[str, str]]],
) -> Dict[str, pcbnew.FOOTPRINT]:
    for net_name in sorted(net_to_nodes.keys()):
        if board.FindNet(net_name) is None:
            ni = pcbnew.NETINFO_ITEM(board, net_name)
            board.Add(ni)
    board.BuildListOfNets()

    pin_to_net: Dict[Tuple[str, str], str] = {}
    for net_name, nodes in net_to_nodes.items():
        for ref, pnum in nodes:
            pin_to_net[(ref, pnum)] = net_name

    fps: Dict[str, pcbnew.FOOTPRINT] = {}
    for comp in spec.COMPONENTS:
        fp_lib_name = comp.kicad_footprint.split(":", 1)[-1]
        fp = pcbnew.FootprintLoad(str(FP_LIB_DIR), fp_lib_name)
        if fp is None:
            raise RuntimeError(f"Failed to load footprint {fp_lib_name} for {comp.ref}")

        fp.SetFPID(pcbnew.LIB_ID("knd_lcsc", fp_lib_name))
        fp.SetReference(comp.ref)
        fp.SetValue(comp.value)

        meta = comp_meta.get(comp.ref)
        if meta and meta.get("path"):
            fp.SetPath(pcbnew.KIID_PATH(meta["path"]))

        px, py = PLACEMENT_OVERRIDES.get(comp.ref, (comp.x, comp.y))
        rot = ROTATION_OVERRIDES.get(comp.ref, comp.rot)
        fp.SetLayer(L_FCU)
        fp.SetPosition(pt(px, py))
        fp.SetOrientationDegrees(rot)

        if comp.dnp or comp.lcsc == "DNP":
            fp.SetDNP(True)
            fp.SetExcludedFromBOM(True)
            fp.SetExcludedFromPosFiles(True)
        else:
            fp.SetAttributes(pcbnew.FP_SMD)
            fp.SetDNP(False)
            fp.SetExcludedFromBOM(False)
            fp.SetExcludedFromPosFiles(False)

        if meta:
            if meta.get("datasheet") is not None:
                fp.SetField("Datasheet", meta["datasheet"])
            if meta.get("description") is not None:
                fp.SetField("Description", meta["description"])
            for fk, fv in meta.get("fields", {}).items():
                if fk in ("LCSC", "LCSC Part", "Tier"):
                    fp.SetField(fk, fv)
            for fld in fp.GetFields():
                if fld.GetName() not in ("Reference",):
                    fld.SetVisible(False)
        elif comp.lcsc and comp.lcsc != "DNP":
            fp.SetField("LCSC", comp.lcsc)

        for pad in fp.Pads():
            pnum = str(pad.GetNumber())
            nname = pin_to_net.get((comp.ref, pnum))
            if nname:
                net_obj = board.FindNet(nname)
                if net_obj is not None:
                    pad.SetNet(net_obj)
            else:
                pad.SetNetCode(0)

        fixup_factory_footprint_quirks(fp, comp.ref)
        sanitize_footprint_silkscreen(fp)
        board.Add(fp)
        fps[comp.ref] = fp

    return fps


def add_permanent_keepouts_and_planes(board: pcbnew.BOARD) -> None:
    all_cu = (L_FCU, L_IN1, L_IN2, L_BCU)

    add_keepout_zone(
        board,
        "KO_RF_ANTENNA",
        spec.RF_KEEPOUT_X_MIN,
        spec.RF_KEEPOUT_Y_MIN,
        spec.RF_KEEPOUT_X_MAX,
        spec.RF_KEEPOUT_Y_MAX,
        all_cu,
        no_tracks=True,
        no_vias=True,
        no_pads=True,
        no_fills=True,
    )

    add_keepout_zone(
        board,
        "KO_SNAP_SEAM",
        0.0,
        52.7,
        100.0,
        55.3,
        all_cu,
        no_tracks=True,
        no_vias=True,
        no_pads=False,
        no_fills=True,
    )

    key_gnd_poly = [
        (0.4, 0.4),
        (80.1, 0.4),
        (80.1, 4.1),
        (92.9, 4.1),
        (92.9, 0.4),
        (99.6, 0.4),
        (99.6, 52.6),
        (0.4, 52.6),
    ]
    add_copper_zone(board, "PLANE_KEY_GND", "GND", L_IN1, key_gnd_poly, clearance_mm=0.20, priority=1)

    dock_gnd_poly = [(0.4, 55.4), (99.6, 55.4), (99.6, 99.6), (0.4, 99.6)]
    add_copper_zone(board, "PLANE_DOCK_GND", "DOCK_GND", L_IN1, dock_gnd_poly, clearance_mm=0.20, priority=1)

    add_copper_zone(
        board,
        "PWR_VAULT_3V3",
        "VAULT_3V3",
        L_IN2,
        [(18.0, 12.0), (66.5, 12.0), (66.5, 46.0), (18.0, 46.0)],
        clearance_mm=0.20,
        priority=1,
    )
    add_copper_zone(
        board,
        "PWR_COMMS_3V3",
        "COMMS_3V3",
        L_IN2,
        [(72.5, 4.5), (96.0, 4.5), (96.0, 48.0), (72.5, 48.0)],
        clearance_mm=0.20,
        priority=1,
    )
    add_copper_zone(
        board,
        "PWR_DOCK_3V3",
        "DOCK_3V3",
        L_IN2,
        [(0.4, 55.4), (99.6, 55.4), (99.6, 99.6), (0.4, 99.6)],
        clearance_mm=0.20,
        priority=1,
    )


def build_base_board(
    comp_meta: Dict[str, Dict[str, Any]],
    net_to_nodes: Dict[str, List[Tuple[str, str]]],
) -> pcbnew.BOARD:
    board = pcbnew.BOARD()
    configure_board_stackup_and_rules(board)
    build_board_outline_and_mechanicals(board)
    place_all_components(board, comp_meta, net_to_nodes)
    add_permanent_keepouts_and_planes(board)
    return board


# =============================================================================
# Instant Pre-Dropped In1.Cu GND / DOCK_GND Fanout Vias & Obstacle-Safe Geometry
# =============================================================================


def _seg_dist_to_rect(
    x0: float, y0: float, x1: float, y1: float, rx0: float, ry0: float, rx1: float, ry1: float
) -> float:
    """Conservative minimum Euclidean distance between segment (x0,y0)-(x1,y1) and AABB [rx0,rx1]x[ry0,ry1]."""
    steps = max(4, int(math.hypot(x1 - x0, y1 - y0) / 0.15) + 1)
    best = 1e9
    for i in range(steps + 1):
        t = i / steps
        px = x0 + (x1 - x0) * t
        py = y0 + (y1 - y0) * t
        nx = min(max(px, rx0), rx1)
        ny = min(max(py, ry0), ry1)
        d = math.hypot(px - nx, py - ny)
        if d < best:
            best = d
    return best


def _pad_aabb_mm(pad: pcbnew.PAD) -> Tuple[float, float, float, float]:
    bb = pad.GetBoundingBox()
    return (
        pcbnew.ToMM(bb.GetLeft()),
        pcbnew.ToMM(bb.GetTop()),
        pcbnew.ToMM(bb.GetRight()),
        pcbnew.ToMM(bb.GetBottom()),
    )


def plan_gnd_fanout_vias(
    board: pcbnew.BOARD,
) -> Tuple[List[Tuple[str, float, float, float, float, float]], List[Tuple[str, float, float, float, float]], List[str]]:
    """
    Plan clean F.Cu fanout stubs + 0.55/0.25mm through-vias into solid In1.Cu GND & DOCK_GND planes
    for every SMD GND/DOCK_GND pad (and thermal vias inside QFN/WSON exposed pads).
    Returns:
      - stubs: [(net_name, x0, y0, x1, y1, width_mm), ...]
      - vias:  [(net_name, vx, vy, pad_mm, drill_mm), ...]
      - failed_pads: ["REF.PAD", ...] that could not place a clean fanout via
    """
    via_pad = 0.55
    via_drill = 0.25
    via_r = via_pad / 2.0
    stub_w = 0.18
    stub_r = stub_w / 2.0
    power_clr = 0.23  # 0.20mm POWER clearance + 0.03mm safety margin

    # Collect all pad AABBs & hole positions for collision checks
    all_pads: List[Tuple[str, str, str, float, float, float, float, bool]] = []
    # (ref, pnum, net, x0, y0, x1, y1, is_thru)
    holes: List[Tuple[float, float, float]] = []
    for fp in board.Footprints():
        ref = fp.GetReference()
        for pad in fp.Pads():
            x0, y0, x1, y1 = _pad_aabb_mm(pad)
            nn = pad.GetNetname()
            is_thru = pad.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH)
            all_pads.append((ref, str(pad.GetNumber()), nn, x0, y0, x1, y1, is_thru))
            if is_thru:
                pos = pad.GetPosition()
                dsz = pad.GetDrillSize()
                dr = max(pcbnew.ToMM(dsz.x), pcbnew.ToMM(dsz.y)) / 2.0
                holes.append((pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y), dr))

    stubs: List[Tuple[str, float, float, float, float, float]] = []
    vias: List[Tuple[str, float, float, float, float]] = []
    failed_pads: List[str] = []

    def valid_via_pos(vx: float, vy: float, net_name: str, allow_same_net_pad: bool = False) -> bool:
        if vx < 1.0 or vx > 99.0 or vy < 1.0 or vy > 99.0:
            return False
        if net_name == "GND":
            if vy > 52.1:
                return False
            if 79.8 <= vx <= 93.2 and vy <= 4.5:
                return False
        else:  # DOCK_GND
            if vy < 55.9:
                return False
        # Clear of all holes (min_hole_to_hole=0.25 -> via_drill/2 + hole_r + 0.30)
        for hx, hy, hr in holes:
            if math.hypot(vx - hx, vy - hy) < hr + via_drill / 2.0 + 0.32:
                return False
        # Clear of already-placed vias (drill-to-drill >= 0.32, pad-to-pad >= 0.25)
        for _, ovx, ovy, ovp, _ in vias:
            if math.hypot(vx - ovx, vy - ovy) < via_r + ovp / 2.0 + 0.26:
                return False
        # Clear of all pads (other nets strictly >= power_clr; same-net SMD pad avoided unless thermal EP!)
        for _, _, pnet, x0, y0, x1, y1, is_thru in all_pads:
            nx = min(max(vx, x0), x1)
            ny = min(max(vy, y0), y1)
            d = math.hypot(vx - nx, vy - ny)
            if pnet != net_name:
                if d < via_r + power_clr:
                    return False
            elif not allow_same_net_pad:
                # Avoid via-in-pad on regular SMD pads (JLCPCB Economic PCBA rule!)
                if d < via_r + 0.08:
                    return False
        return True

    def valid_stub(x0: float, y0: float, x1: float, y1: float, net_name: str, src_ref: str, src_pnum: str) -> bool:
        # CheckRF & seam
        if net_name == "GND" and (y1 > 52.3 or (79.9 <= x1 <= 93.1 and y1 <= 4.3)):
            return False
        if net_name == "DOCK_GND" and y1 < 55.7:
            return False
        for ref, pnum, pnet, rx0, ry0, rx1, ry1, _ in all_pads:
            if ref == src_ref and pnum == src_pnum:
                continue
            if pnet == net_name:
                continue
            if _seg_dist_to_rect(x0, y0, x1, y1, rx0, ry0, rx1, ry1) < stub_r + power_clr:
                return False
        return True

    # 1. Process every SMD pad on GND / DOCK_GND
    gnd_smd_pads: List[Tuple[pcbnew.FOOTPRINT, pcbnew.PAD]] = []
    for fp in board.Footprints():
        if fp.GetAttributes() & pcbnew.FP_BOARD_ONLY:
            continue
        for pad in fp.Pads():
            nn = pad.GetNetname()
            if nn not in ("GND", "DOCK_GND"):
                continue
            if pad.GetAttribute() == pcbnew.PAD_ATTRIB_SMD:
                gnd_smd_pads.append((fp, pad))

    for fp, pad in gnd_smd_pads:
        ref = fp.GetReference()
        pnum = str(pad.GetNumber())
        nn = pad.GetNetname()
        px, py = pcbnew.ToMM(pad.GetPosition().x), pcbnew.ToMM(pad.GetPosition().y)
        fx, fy = pcbnew.ToMM(fp.GetPosition().x), pcbnew.ToMM(fp.GetPosition().y)
        x0, y0, x1, y1 = _pad_aabb_mm(pad)
        pw, ph = x1 - x0, y1 - y0

        # Large thermal exposed pads (U3.7, U12.9, U101.57): drop clean 0.50/0.25mm thermal via inside EP
        if (ref, pnum) in (("U3", "7"), ("U12", "9"), ("U101", "57")):
            if ref == "U101":
                for dx, dy in ((-0.75, -0.75), (0.75, -0.75), (-0.75, 0.75), (0.75, 0.75)):
                    vias.append((nn, px + dx, py + dy, 0.50, 0.25))
            else:
                vias.append((nn, px, py, 0.50, 0.25))
            continue

        # Check if an already-placed same-net via is very close AND straight stub is clear (share via for adjacent GND pads!)
        shared = False
        for vnet, ovx, ovy, _, _ in vias:
            if vnet == nn and math.hypot(ovx - px, ovy - py) <= 1.6:
                if valid_stub(px, py, ovx, ovy, nn, ref, pnum):
                    stubs.append((nn, px, py, ovx, ovy, stub_w))
                    shared = True
                    break
        if shared:
            continue

        # Outward unit vector away from footprint center (also allow inward into open LQFP-48/QFN body!)
        odx, ody = px - fx, py - fy
        olen = math.hypot(odx, ody)
        base_ang = math.atan2(ody, odx) if olen > 0.05 else 0.0
        # For U1 (STM32L431 LQFP-48), center body has zero EP — inward fanout to GND via under package is ideal!
        if ref == "U1":
            inward_ang = base_ang + math.pi
            angles = [inward_ang, base_ang] + [inward_ang + k * (math.pi / 8.0) for k in (1, -1, 2, -2, 3, -3, 4, -4)]
        else:
            angles = [base_ang] + [base_ang + k * (math.pi / 8.0) for k in (1, -1, 2, -2, 3, -3, 4, -4, 5, -5, 6, -6, 7, -7, 8)]
        placed = False
        for dist in (0.75, 0.90, 1.05, 1.25, 1.45, 1.70, 2.00, 2.40, 2.90, 3.40):
            for ang in angles:
                vx = round(px + math.cos(ang) * dist, 3)
                vy = round(py + math.sin(ang) * dist, 3)
                if valid_via_pos(vx, vy, nn) and valid_stub(px, py, vx, vy, nn, ref, pnum):
                    stubs.append((nn, px, py, vx, vy, stub_w))
                    vias.append((nn, vx, vy, via_pad, via_drill))
                    placed = True
                    break
            if placed:
                break

        if not placed:
            # For U101.19 (TESTEN=DOCK_GND), connect directly inward to the already-placed U101.57 thermal EP!
            if ref == "U101":
                best_ep = min(
                    ((ovx, ovy) for vnet, ovx, ovy, _, _ in vias if vnet == nn),
                    key=lambda xy: math.hypot(xy[0] - px, xy[1] - py),
                    default=None,
                )
                if best_ep is not None and valid_stub(px, py, best_ep[0], best_ep[1], nn, ref, pnum):
                    stubs.append((nn, px, py, best_ep[0], best_ep[1], stub_w))
                    placed = True
        if not placed:
            failed_pads.append(f"{ref}.{pnum}({nn})")

    return stubs, vias, failed_pads


def add_tracks_and_vias_to_board(
    board: pcbnew.BOARD,
    stubs: Sequence[Tuple[str, float, float, float, float, float]],
    vias: Sequence[Tuple[str, float, float, float, float]],
) -> None:
    for nn, x0, y0, x1, y1, w in stubs:
        net = board.FindNet(nn)
        if net is None:
            continue
        tr = pcbnew.PCB_TRACK(board)
        tr.SetLayer(L_FCU)
        tr.SetStart(pt(x0, y0))
        tr.SetEnd(pt(x1, y1))
        tr.SetWidth(mm(w))
        tr.SetNet(net)
        board.Add(tr)

    for nn, vx, vy, vpad, vdrill in vias:
        net = board.FindNet(nn)
        if net is None:
            continue
        v = pcbnew.PCB_VIA(board)
        v.SetPosition(pt(vx, vy))
        v.SetViaType(pcbnew.VIATYPE_THROUGH)
        v.SetWidth(L_FCU, mm(vpad))
        v.SetDrill(mm(vdrill))
        v.SetNet(net)
        board.Add(v)


# =============================================================================
# Specctra DSN Filtering & Disjoint Single-Pass Half Routing
# =============================================================================


def _extract_sexpr_block(text: str, start_idx: int) -> Tuple[int, int]:
    depth = 0
    in_str = False
    i = start_idx
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == '"' and (i == 0 or text[i - 1] != "\\"):
            in_str = not in_str
        elif not in_str:
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
                if depth == 0:
                    return start_idx, i + 1
        i += 1
    raise ValueError(f"Unbalanced S-expression starting at {start_idx}")


def _split_top_children(block_inner: str) -> List[str]:
    children: List[str] = []
    i = 0
    n = len(block_inner)
    while i < n:
        while i < n and block_inner[i] in " \t\r\n":
            i += 1
        if i >= n:
            break
        if block_inner[i] == "(":
            s, e = _extract_sexpr_block(block_inner, i)
            children.append(block_inner[s:e])
            i = e
        else:
            j = i
            while j < n and block_inner[j] not in " \t\r\n()":
                j += 1
            i = j
    return children


def _dsn_strip_quotes(tok: str) -> str:
    return tok[1:-1] if len(tok) >= 2 and tok[0] == '"' and tok[-1] == '"' else tok


def _rect_poly_dsn(layer: str, x0_mm: float, y0_mm: float, x1_mm: float, y1_mm: float) -> str:
    # KiCad Specctra DSN uses micrometers with Y negated!
    ax0, ax1 = int(round(x0_mm * 1000)), int(round(x1_mm * 1000))
    ay0, ay1 = int(round(-y0_mm * 1000)), int(round(-y1_mm * 1000))
    return f'(keepout "" (polygon {layer} 0 {ax0} {ay0} {ax1} {ay0} {ax1} {ay1} {ax0} {ay1} {ax0} {ay0}))'


def prepare_half_dsn(
    dsn_path: Path,
    out_dsn_path: Path,
    target_nets: Set[str],
    gnd_stubs: Sequence[Tuple[str, float, float, float, float, float]],
    gnd_vias: Sequence[Tuple[str, float, float, float, float]],
    y_min_filter: float,
    y_max_filter: float,
    use_small_vias: bool = True,
) -> None:
    """
    Prepare a single-pass DSN for one completely disjoint board half:
      - Filters `(network ...)` to ONLY `target_nets` (never re-routes GND/DOCK_GND or other half).
      - Injects compact `(keepout ...)` boxes around pre-dropped GND/DOCK_GND fanout vias & stubs
        so FreeRouting strictly avoids them with >=0.20mm POWER clearance!
      - Splits POWER into POWER (400um trunk) and POWER_FANOUT (180um fine-pitch plane fanout, 200um clr).
      - Adds 550:250um via padstack option (0.150mm annular ring = JLCPCB 4L PASS) so 0.4mm RP2040 routes 100%.
    """
    text = dsn_path.read_text(encoding="utf-8")

    # 1. Inject smaller 550:250um via (0.150mm annular ring) into library padstack & structure via list
    if use_small_vias:
        small_via_name = "Via[0-3]_550:250_um"
        if small_via_name not in text:
            # Add to (structure ...) right after existing (via "Via[0-3]_600:300_um")
            text = text.replace(
                '(via "Via[0-3]_600:300_um")',
                f'(via "{small_via_name}")\n    (via "Via[0-3]_600:300_um")',
                1,
            )
            # Add padstack definition inside (library ...) right before (padstack "Via[0-3]_600:300_um"
            ps_def = (
                f'(padstack "{small_via_name}"\n'
                f'      (shape (circle F.Cu 550))\n'
                f'      (shape (circle In1.Cu 550))\n'
                f'      (shape (circle In2.Cu 550))\n'
                f'      (shape (circle B.Cu 550))\n'
                f'      (attach off)\n'
                f'    )\n    '
            )
            text = text.replace('(padstack "Via[0-3]_600:300_um"', ps_def + '(padstack "Via[0-3]_600:300_um"', 1)

    # 2. Inject keepouts around pre-dropped GND fanout vias & stubs inside (structure ...)
    ko_lines: List[str] = []
    for _, vx, vy, vpad, _ in gnd_vias:
        if not (y_min_filter <= vy <= y_max_filter):
            continue
        # Half-size = via_radius + 0.14mm (FreeRouting adds its own clearance on top of keepout edge!)
        r = vpad / 2.0 + 0.12
        ko_lines.append(_rect_poly_dsn("F.Cu", vx - r, vy - r, vx + r, vy + r))
        ko_lines.append(_rect_poly_dsn("B.Cu", vx - r, vy - r, vx + r, vy + r))

    for _, x0, y0, x1, y1, w in gnd_stubs:
        if not (y_min_filter <= y1 <= y_max_filter):
            continue
        # Shrink stub keepout slightly away from pad start (x0,y0) so adjacent pads aren't shadowed;
        # guard midpoint-to-via segment on F.Cu
        dx, dy = x1 - x0, y1 - y0
        L = math.hypot(dx, dy)
        if L > 0.35:
            sx = x0 + dx * (0.25 / L)
            sy = y0 + dy * (0.25 / L)
            r = w / 2.0 + 0.08
            bx0, bx1 = min(sx, x1) - r, max(sx, x1) + r
            by0, by1 = min(sy, y1) - r, max(sy, y1) + r
            ko_lines.append(_rect_poly_dsn("F.Cu", bx0, by0, bx1, by1))

    if ko_lines:
        # Insert right before `(via "` inside `(structure`
        ins_idx = text.find('(via "')
        if ins_idx > 0:
            text = text[:ins_idx] + "\n    ".join(ko_lines) + "\n    " + text[ins_idx:]

    # 3. Filter (network ...) to ONLY target_nets and split POWER / POWER_FANOUT
    net_start = text.find("(network")
    if net_start < 0:
        raise RuntimeError("No (network ...) block in DSN")
    net_s, net_e = _extract_sexpr_block(text, net_start)
    net_inner = text[net_s + len("(network") : net_e - 1]

    new_net_children: List[str] = []
    for child in _split_top_children(net_inner):
        if child.startswith("(net "):
            m = re.match(r'\(net\s+("([^"]+)"|([^\s()]+))', child)
            if m:
                nname = m.group(2) if m.group(2) is not None else m.group(3)
                if nname in target_nets:
                    new_net_children.append(child)
        elif child.startswith("(class "):
            inner = child[len("(class ") : -1].strip()
            first_paren = inner.find("(")
            header = inner[:first_paren].strip() if first_paren >= 0 else inner
            tail = inner[first_paren:] if first_paren >= 0 else ""
            if use_small_vias:
                tail = tail.replace('(use_via "Via[0-3]_600:300_um")', '(use_via "Via[0-3]_550:250_um")')
            toks = re.findall(r'"[^"]+"|\S+', header)
            cls_name = toks[0]
            cls_nets = [t for t in toks[1:] if _dsn_strip_quotes(t) in target_nets]
            if cls_name == "POWER":
                trunk_nets = [t for t in cls_nets if _dsn_strip_quotes(t) not in FINE_PITCH_PLANE_POWER_NETS]
                fanout_nets = [t for t in cls_nets if _dsn_strip_quotes(t) in FINE_PITCH_PLANE_POWER_NETS]
                if trunk_nets:
                    new_net_children.append(f"(class POWER {' '.join(trunk_nets)}\n      {tail}\n    )")
                if fanout_nets:
                    fan_tail = re.sub(r"\(width\s+\d+\)", "(width 180)", tail)
                    new_net_children.append(f"(class POWER_FANOUT {' '.join(fanout_nets)}\n      {fan_tail}\n    )")
            elif cls_nets or cls_name == "kicad_default":
                rebuilt = f"(class {cls_name}"
                if cls_nets:
                    rebuilt += " " + " ".join(cls_nets)
                if tail:
                    rebuilt += "\n      " + tail
                rebuilt += "\n    )"
                new_net_children.append(rebuilt)
        else:
            new_net_children.append(child)

    rebuilt_network = "(network\n    " + "\n    ".join(new_net_children) + "\n  )"
    text = text[:net_s] + rebuilt_network + text[net_e:]

    out_dsn_path.write_text(text, encoding="utf-8")


def route_half_single_pass(
    comp_meta: Dict[str, Dict[str, Any]],
    net_to_nodes: Dict[str, List[Tuple[str, str]]],
    half_name: str,
    target_nets: Set[str],
    temp_keepouts: Sequence[Tuple[str, float, float, float, float]],
    gnd_stubs: Sequence[Tuple[str, float, float, float, float, float]],
    gnd_vias: Sequence[Tuple[str, float, float, float, float]],
    y_min_filter: float,
    y_max_filter: float,
    work_dir: Path,
    max_passes: int = 25,
) -> List[Tuple[str, Any]]:
    """
    Route one half of the board in a SINGLE clean FreeRouting pass on an isolated fresh board copy.
    Returns extracted tracks and vias: [('track', (net, layer, x0, y0, x1, y1, w)), ('via', (net, x, y, w, d)), ...]
    """
    t0 = time.time()
    print(f"    [{half_name}] Single-pass routing {len(target_nets)} nets...", flush=True)

    b = build_base_board(comp_meta, net_to_nodes)
    for kname, x0, y0, x1, y1 in temp_keepouts:
        add_keepout_zone(b, kname, x0, y0, x1, y1, (L_FCU, L_BCU), no_tracks=True, no_vias=True, no_pads=False, no_fills=False)

    # Save to PCB_PATH & reload so KiCad loads key_n_dock_dev.kicad_pro netclasses
    b.Save(str(PCB_PATH))
    br = pcbnew.LoadBoard(str(PCB_PATH))

    raw_dsn = work_dir / f"{half_name}_raw.dsn"
    filt_dsn = work_dir / f"{half_name}.dsn"
    out_ses = work_dir / f"{half_name}.ses"

    if not pcbnew.ExportSpecctraDSN(br, str(raw_dsn)):
        raise RuntimeError(f"[{half_name}] ExportSpecctraDSN failed")

    prepare_half_dsn(raw_dsn, filt_dsn, target_nets, gnd_stubs, gnd_vias, y_min_filter, y_max_filter, use_small_vias=True)

    cmd = [
        str(JAVA_EXE),
        "-Xmx2g",
        "-jar",
        str(FREEROUTING_JAR),
        "-de",
        str(filt_dsn),
        "-do",
        str(out_ses),
        "-mp",
        str(max_passes),
        "-mt",
        "4",
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
    if not out_ses.exists() or out_ses.stat().st_size < 100:
        print(res.stdout[-1500:], flush=True)
        print(res.stderr[-1500:], flush=True)
        raise RuntimeError(f"[{half_name}] FreeRouting failed to produce {out_ses}")

    if not pcbnew.ImportSpecctraSES(br, str(out_ses)):
        raise RuntimeError(f"[{half_name}] ImportSpecctraSES failed")

    items: List[Tuple[str, Any]] = []
    n_tr, n_via = 0, 0
    for tr in br.GetTracks():
        nn = tr.GetNetname()
        if isinstance(tr, pcbnew.PCB_VIA):
            p = tr.GetPosition()
            w = max(0.55, pcbnew.ToMM(tr.GetWidth(L_FCU)))
            d = max(0.25, pcbnew.ToMM(tr.GetDrillValue()))
            items.append(("via", (nn, pcbnew.ToMM(p.x), pcbnew.ToMM(p.y), w, d)))
            n_via += 1
        else:
            s = tr.GetStart()
            e = tr.GetEnd()
            # Clamp any FreeRouting micro-neckdown (<0.127mm) cleanly to 0.130mm
            w = max(0.130, pcbnew.ToMM(tr.GetWidth()))
            items.append(("track", (nn, tr.GetLayer(), pcbnew.ToMM(s.x), pcbnew.ToMM(s.y), pcbnew.ToMM(e.x), pcbnew.ToMM(e.y), w)))
            n_tr += 1

    print(f"    [{half_name}] Done in {time.time() - t0:.1f}s: {n_tr} tracks, {n_via} vias", flush=True)
    return items


def apply_routed_items(board: pcbnew.BOARD, items: Sequence[Tuple[str, Any]]) -> None:
    for kind, data in items:
        if kind == "via":
            nn, vx, vy, vw, vd = data
            net = board.FindNet(nn)
            if net is None:
                continue
            v = pcbnew.PCB_VIA(board)
            v.SetPosition(pt(vx, vy))
            v.SetViaType(pcbnew.VIATYPE_THROUGH)
            v.SetWidth(L_FCU, mm(vw))
            v.SetDrill(mm(vd))
            v.SetNet(net)
            board.Add(v)
        elif kind == "track":
            nn, lyr, x0, y0, x1, y1, w = data
            net = board.FindNet(nn)
            if net is None:
                continue
            t = pcbnew.PCB_TRACK(board)
            t.SetLayer(lyr)
            t.SetStart(pt(x0, y0))
            t.SetEnd(pt(x1, y1))
            t.SetWidth(mm(w))
            t.SetNet(net)
            board.Add(t)


def add_gnd_stitching_vias(board: pcbnew.BOARD) -> int:
    obstacles_xyr: List[Tuple[float, float, float]] = []
    for fp in board.Footprints():
        for pad in fp.Pads():
            pos = pad.GetPosition()
            sz = pad.GetSize()
            r = max(pcbnew.ToMM(sz.x), pcbnew.ToMM(sz.y)) / 2.0 + 0.65
            obstacles_xyr.append((pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y), r))
    for tr in board.GetTracks():
        if isinstance(tr, pcbnew.PCB_VIA):
            pos = tr.GetPosition()
            obstacles_xyr.append((pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y), pcbnew.ToMM(tr.GetWidth(L_FCU)) / 2.0 + 0.65))

    seg_obs: List[Tuple[float, float, float, float, float]] = []
    for tr in board.GetTracks():
        if not isinstance(tr, pcbnew.PCB_VIA):
            s = tr.GetStart()
            e = tr.GetEnd()
            w = pcbnew.ToMM(tr.GetWidth())
            seg_obs.append((pcbnew.ToMM(s.x), pcbnew.ToMM(s.y), pcbnew.ToMM(e.x), pcbnew.ToMM(e.y), w / 2.0 + 0.60))

    def point_to_seg_dist(px: float, py: float, x0: float, y0: float, x1: float, y1: float) -> float:
        dx, dy = x1 - x0, y1 - y0
        l2 = dx * dx + dy * dy
        if l2 < 1e-9:
            return math.hypot(px - x0, py - y0)
        t = max(0.0, min(1.0, ((px - x0) * dx + (py - y0) * dy) / l2))
        return math.hypot(px - (x0 + t * dx), py - (y0 + t * dy))

    def is_clear(vx: float, vy: float) -> bool:
        if vx < 1.2 or vx > 98.8 or vy < 1.2 or vy > 98.8:
            return False
        if 51.8 <= vy <= 56.2:
            return False
        if 79.8 <= vx <= 93.2 and vy <= 4.6:
            return False
        if vy <= 53.0 and 66.5 <= vx <= 72.5:
            return False
        for hx, hy in MOUNTING_HOLES_BOARD_MM:
            if math.hypot(vx - hx, vy - hy) < 3.7:
                return False
        for ox, oy, r in obstacles_xyr:
            if math.hypot(vx - ox, vy - oy) < r:
                return False
        for x0, y0, x1, y1, r in seg_obs:
            if point_to_seg_dist(vx, vy, x0, y0, x1, y1) < r:
                return False
        return True

    candidates: List[Tuple[float, float, str]] = []
    for y in range(6, 51, 6):
        candidates.append((66.0, float(y), "GND"))
        candidates.append((73.0, float(y), "GND"))
    for x in (79.5, 83.0, 86.5, 90.0, 93.5):
        candidates.append((x, 18.0, "GND"))
    for y in (6.0, 10.0, 14.0):
        candidates.append((79.5, y, "GND"))
        candidates.append((93.5, y, "GND"))
    for x in range(8, 65, 14):
        for y in range(8, 50, 12):
            candidates.append((float(x), float(y), "GND"))
    for x in range(8, 95, 14):
        for y in range(58, 96, 10):
            candidates.append((float(x), float(y), "DOCK_GND"))

    added = 0
    for vx, vy, net_name in candidates:
        if not is_clear(vx, vy):
            continue
        net_obj = board.FindNet(net_name)
        if net_obj is None:
            continue
        via = pcbnew.PCB_VIA(board)
        via.SetPosition(pt(vx, vy))
        via.SetViaType(pcbnew.VIATYPE_THROUGH)
        via.SetWidth(L_FCU, mm(0.60))
        via.SetDrill(mm(0.30))
        via.SetNet(net_obj)
        board.Add(via)
        obstacles_xyr.append((vx, vy, 0.95))
        added += 1
    return added


def generate_cpl_csv(board: pcbnew.BOARD, out_path: Path) -> int:
    audit_comps = json.loads(PIN_AUDIT_PATH.read_text(encoding="utf-8")).get("components", {})

    rows: List[Dict[str, str]] = []
    for comp in spec.COMPONENTS:
        if comp.dnp or comp.lcsc == "DNP":
            continue
        fp = board.FindFootprintByReference(comp.ref)
        if fp is None:
            raise RuntimeError(f"CPL export: footprint {comp.ref} not found on board")
        aux = board.GetDesignSettings().GetAuxOrigin()
        ax, ay = pcbnew.ToMM(aux.x), pcbnew.ToMM(aux.y)
        pos = fp.GetPosition()
        mx = pcbnew.ToMM(pos.x) - ax
        # Negate Y relative to Drill/Place aux origin (bottom-left of board) -> all-positive Y-up [0..100] matching Gerbers & JLCPCB CPL
        my = -(pcbnew.ToMM(pos.y) - ay)
        kicad_rot = fp.GetOrientationDegrees()
        rot_offset = float(audit_comps.get(comp.audit_key, {}).get("jlcpcb_cpl_rotation_offset_deg", 0.0))
        jlc_rot = (kicad_rot + rot_offset) % 360.0
        if abs(jlc_rot - 360.0) < 1e-3:
            jlc_rot = 0.0
        rows.append({
            "Designator": comp.ref,
            "Mid X": f"{mx:.4f}mm",
            "Mid Y": f"{my:.4f}mm",
            "Layer": "Top",
            "Rotation": f"{jlc_rot:.1f}",
        })

    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        writer.writeheader()
        writer.writerows(rows)
    return len(rows)


def run_drc(pcb_path: Path, out_json: Path, schematic_parity: bool = True) -> Dict[str, Any]:
    out_json.parent.mkdir(parents=True, exist_ok=True)
    cmd = [
        str(KICAD_CLI),
        "pcb",
        "drc",
        "--severity-all",
        "--format",
        "json",
        "-o",
        str(out_json),
    ]
    if schematic_parity:
        cmd.append("--schematic-parity")
    cmd.append(str(pcb_path))
    subprocess.run(cmd, check=False, capture_output=True, text=True)
    return json.loads(out_json.read_text(encoding="utf-8"))


def export_gerbers_and_drill_zip(pcb_path: Path, zip_path: Path) -> List[str]:
    zip_path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="knd_gerbers_") as td:
        tdir = Path(td)
        gerber_layers = "F.Cu,In1.Cu,In2.Cu,B.Cu,F.Mask,B.Mask,F.Silkscreen,B.Silkscreen,F.Paste,B.Paste,Edge.Cuts"
        res1 = subprocess.run(
            [
                str(KICAD_CLI),
                "pcb",
                "export",
                "gerbers",
                "--layers",
                gerber_layers,
                "--no-x2",
                "--subtract-soldermask",
                "--use-drill-file-origin",
                "-o",
                str(tdir) + os.sep,
                str(pcb_path),
            ],
            capture_output=True,
            text=True,
        )
        if res1.returncode != 0:
            raise RuntimeError(f"Gerber export failed: {res1.stderr}")

        res2 = subprocess.run(
            [
                str(KICAD_CLI),
                "pcb",
                "export",
                "drill",
                "--format",
                "excellon",
                "--drill-origin",
                "plot",
                "--excellon-units",
                "mm",
                "--generate-map",
                "--map-format",
                "gerberx2",
                "-o",
                str(tdir) + os.sep,
                str(pcb_path),
            ],
            capture_output=True,
            text=True,
        )
        if res2.returncode != 0:
            raise RuntimeError(f"Drill export failed: {res2.stderr}")

        files = sorted(p for p in tdir.iterdir() if p.is_file())
        with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
            for f in files:
                zf.write(f, arcname=f.name)
        return [f.name for f in files]


def export_layer_views(pcb_path: Path, layers_dir: Path) -> None:
    layers_dir.mkdir(parents=True, exist_ok=True)
    views = [
        ("f_cu", "F.Cu,Edge.Cuts"),
        ("in1_cu", "In1.Cu,Edge.Cuts"),
        ("in2_cu", "In2.Cu,Edge.Cuts"),
        ("b_cu", "B.Cu,Edge.Cuts"),
        ("top_assembly", "F.Cu,F.Silkscreen,F.Fab,F.CrtYd,Edge.Cuts"),
        ("all_copper", "F.Cu,In1.Cu,In2.Cu,B.Cu,F.Silkscreen,Edge.Cuts"),
    ]
    for stem, lyr_str in views:
        out_svg = layers_dir / f"{stem}.svg"
        res = subprocess.run(
            [
                str(KICAD_CLI),
                "pcb",
                "export",
                "svg",
                "--layers",
                lyr_str,
                "--page-size-mode",
                "2",
                "--exclude-drawing-sheet",
                "-o",
                str(out_svg),
                str(pcb_path),
            ],
            capture_output=True,
            text=True,
        )
        if res.returncode != 0:
            raise RuntimeError(f"SVG export failed for {stem}: {res.stderr}")

    out_pdf = DEV_BOARD_DIR / "dev_board_preview.pdf"
    subprocess.run(
        [
            str(KICAD_CLI),
            "pcb",
            "export",
            "pdf",
            "--layers",
            "F.Cu,In1.Cu,In2.Cu,B.Cu,F.Silkscreen,Edge.Cuts",
            "--include-border-title",
            "-o",
            str(out_pdf),
            str(pcb_path),
        ],
        check=True,
        capture_output=True,
        text=True,
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate and route Key_N_Dock Rev A Dev Board PCB.")
    parser.add_argument("--max-passes", type=int, default=25, help="FreeRouting max passes per half.")
    args = parser.parse_args()

    print("[1/6] Parsing exported KiCad netlist:", NETLIST_PATH, flush=True)
    comp_meta, net_to_nodes = parse_netlist_full(NETLIST_PATH)
    active_nets = {k for k, v in net_to_nodes.items() if len(v) >= 2}
    print(f"      Parsed {len(comp_meta)} components, {len(active_nets)} multi-pin nets (+ {len(net_to_nodes) - len(active_nets)} NC pins).", flush=True)

    print("[2/6] Building master board & planning instant In1.Cu GND/DOCK_GND fanout vias...", flush=True)
    master = build_base_board(comp_meta, net_to_nodes)
    gnd_stubs, gnd_vias, failed_gnd = plan_gnd_fanout_vias(master)
    print(f"      Planned {len(gnd_stubs)} GND/DOCK_GND fanout stubs + {len(gnd_vias)} plane vias (fallback={len(failed_gnd)}).", flush=True)
    if failed_gnd:
        print(f"      Fallback GND pads: {failed_gnd}", flush=True)

    # Split active nets into two 100% physically disjoint halves (Key Y=0..53, Dock Y=55..100)
    key_nets: Set[str] = set()
    dock_nets: Set[str] = set()
    for nname in active_nets:
        if nname in ("GND", "DOCK_GND"):
            continue
        secs = {spec.COMPONENTS_BY_REF[r].section for r, _ in net_to_nodes[nname] if r in spec.COMPONENTS_BY_REF}
        if "DOCK" in secs:
            dock_nets.add(nname)
        else:
            key_nets.add(nname)

    print(f"[3/6] Routing 2 Disjoint Halves via Single-Pass FreeRouting (Key={len(key_nets)} nets, Dock={len(dock_nets)} nets)...", flush=True)
    with tempfile.TemporaryDirectory(prefix="knd_route_") as td:
        wdir = Path(td)

        # Half A: Key Dev Half (Y = 0..53). Add thin moat boundary guide walls outside U7/U8/U10/U9/Q3 entry bands
        key_fences = [
            ("KO_TEMP_DOCK", 0.0, 52.7, 100.0, 100.0),
            ("KO_MOAT_W_TOP", 66.85, 0.0, 67.15, 11.8),
            ("KO_MOAT_W_BOT", 66.85, 49.5, 67.15, 53.0),
            ("KO_MOAT_E_TOP", 71.85, 0.0, 72.15, 11.8),
            ("KO_MOAT_E_BOT", 71.85, 36.2, 72.15, 53.0),
        ]
        key_items = route_half_single_pass(
            comp_meta, net_to_nodes, "half_key", key_nets, key_fences, gnd_stubs, gnd_vias, 0.0, 53.0, wdir, args.max_passes
        )

        # Half B: Dock Dev Half (Y = 55..100)
        dock_fences = [
            ("KO_TEMP_KEY", 0.0, 0.0, 100.0, 55.3),
        ]
        dock_items = route_half_single_pass(
            comp_meta, net_to_nodes, "half_dock", dock_nets, dock_fences, gnd_stubs, gnd_vias, 55.0, 100.0, wdir, args.max_passes
        )

    print("[4/6] Merging Key + Dock + GND fanouts, adding stitching vias, filling In1.Cu/In2.Cu zones...", flush=True)
    master = build_base_board(comp_meta, net_to_nodes)
    add_tracks_and_vias_to_board(master, gnd_stubs, gnd_vias)
    apply_routed_items(master, key_items)
    apply_routed_items(master, dock_items)
    n_stitch = add_gnd_stitching_vias(master)
    print(f"      Added {n_stitch} GND/DOCK_GND stitching vias.", flush=True)

    pcbnew.ZONE_FILLER(master).Fill(master.Zones())
    master.Save(str(PCB_PATH))
    n_cpl = generate_cpl_csv(master, CPL_PATH)
    print(f"      Saved {PCB_PATH.name} and {CPL_PATH.name} ({n_cpl} SMT placements).", flush=True)

    print("[5/6] Exporting JLCPCB Gerbers + Drill ZIP and Layer SVGs/PDF...", flush=True)
    gfiles = export_gerbers_and_drill_zip(PCB_PATH, GERBERS_ZIP_PATH)
    print(f"      Packaged {len(gfiles)} Gerber/Drill files into {GERBERS_ZIP_PATH.name}.", flush=True)
    export_layer_views(PCB_PATH, LAYERS_DIR)
    print(f"      Exported layer SVGs to {LAYERS_DIR} and dev_board_preview.pdf.", flush=True)

    print("[6/6] Running KiCad 10 DRC (--severity-all --schematic-parity)...", flush=True)
    drc = run_drc(PCB_PATH, DRC_PATH, schematic_parity=True)
    viols = [v for v in drc.get("violations", []) if not v.get("excluded")]
    errs = [v for v in viols if v.get("severity") == "error"]
    warns = [v for v in viols if v.get("severity") == "warning"]
    unconn = [u for u in drc.get("unconnected_items", []) if not u.get("excluded")]
    parity = [p for p in drc.get("schematic_parity", []) if not p.get("excluded")]
    print(f"      FINAL DRC: {len(errs)} error(s), {len(warns)} warning(s), {len(unconn)} unconnected, {len(parity)} parity", flush=True)
    if errs:
        by_type: Dict[str, int] = {}
        for e in errs:
            by_type[e.get("type", "?")] = by_type.get(e.get("type", "?"), 0) + 1
        print("      Error breakdown:", json.dumps(by_type, indent=2), flush=True)
        for e in errs[:25]:
            print(f"        ERR [{e.get('type')}]: {e.get('description')}", flush=True)
            for it in e.get("items", []):
                print(f"           - {it.get('description')}", flush=True)
    if unconn:
        for u in unconn[:20]:
            print(f"        UNCONN: {u.get('description')}", flush=True)
            for it in u.get("items", []):
                print(f"           - {it.get('description')}", flush=True)
    return 0 if (len(errs) == 0 and len(unconn) == 0 and len(parity) == 0) else 1


if __name__ == "__main__":
    sys.exit(main())
