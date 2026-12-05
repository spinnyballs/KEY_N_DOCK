#!/usr/bin/env python3
"""
Key_N_Dock Rev A (100.0 x 100.0 mm Snap-Apart Dev Board) — KiCad 10 Multi-Sheet Schematic Generator.

Generates a clean, visually readable, self-contained KiCad 10 hierarchical schematic project
directly from the single-source-of-truth netlist specification (`dev_board_netlist_spec.py`)
and official factory EasyEDA/LCSC symbol library (`hardware/dev_board/lib/knd_lcsc.kicad_sym`):

Outputs:
  - hardware/dev_board/sym-lib-table
  - hardware/dev_board/fp-lib-table
  - hardware/dev_board/key_n_dock_dev.kicad_pro
  - hardware/dev_board/key_n_dock_dev.kicad_sch          (Root overview + 4 hierarchical sheet blocks)
  - hardware/dev_board/key_power_ovp.kicad_sch           (Sheet 1: Key AAA Boost, USB-C OVP/ESD, Ideal-Diode OR)
  - hardware/dev_board/key_vault_optics.kicad_sch        (Sheet 2: STM32L431 Vault, RTC, ATECC608B, UI & 940nm Optics)
  - hardware/dev_board/key_moat_comms.kicad_sch          (Sheet 3: 5mm 1-Way Isolation Moat & MDBT50Q Comms Bay)
  - hardware/dev_board/dock_rp2040.kicad_sch             (Sheet 4: Standalone Optical Dock — RP2040, Optics, SD, RTC)
  - hardware/dev_board/dev_bom_jlc.csv                   (150 F.Cu SMT parts, 43 unique LCSC, 22 Extended = $66.00)

Usage:
    python hardware/dev_board/scripts/generate_schematic.py
"""

from __future__ import annotations

import csv
import json
import math
import re
import sys
import uuid
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Set, Tuple

SCRIPT_DIR = Path(__file__).resolve().parent
DEV_BOARD_DIR = SCRIPT_DIR.parent
LIB_DIR = DEV_BOARD_DIR / "lib"
SYM_LIB_PATH = LIB_DIR / "knd_lcsc.kicad_sym"

if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import dev_board_netlist_spec as spec  # noqa: E402
import verify_invariants as vi  # noqa: E402

PROJECT_NAME = "key_n_dock_dev"
KICAD_SCH_VERSION = 20260306
UUID_NAMESPACE = uuid.UUID("7f3b8c2a-4d1e-4b9a-9f61-5c02a8e19d44")

GRID = 2.54
STUB_LEN = 5.08  # 200 mil (exact multiple of 1.27mm)

PAPER_DIMS_MM: Dict[str, Tuple[float, float]] = {
    "A3": (420.0, 297.0),
    "A2": (594.0, 420.0),
    "A1": (841.0, 594.0),
}


def det_uuid(key: str) -> str:
    """Deterministic UUID5 so repeated runs produce byte-identical schematics."""
    return str(uuid.uuid5(UUID_NAMESPACE, key))


def snap(val: float, step: float = GRID) -> float:
    return round(round(val / step) * step, 4)


def fmt_num(val: float) -> str:
    if abs(val) < 1e-6:
        return "0"
    s = f"{val:.4f}".rstrip("0").rstrip(".")
    return s if s != "-0" else "0"


def qstr(s: str) -> str:
    escaped = s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    return f'"{escaped}"'


# =============================================================================
# 1. Exact Symbol Extractor & Pin Geometry Parser (from knd_lcsc.kicad_sym)
# =============================================================================

PWR_FLAG_RAW = """\t\t(symbol "power:PWR_FLAG"
\t\t\t(power global)
\t\t\t(pin_numbers
\t\t\t\t(hide yes)
\t\t\t)
\t\t\t(pin_names
\t\t\t\t(offset 0)
\t\t\t\t(hide yes)
\t\t\t)
\t\t\t(exclude_from_sim no)
\t\t\t(in_bom yes)
\t\t\t(on_board yes)
\t\t\t(in_pos_files yes)
\t\t\t(duplicate_pin_numbers_are_jumpers no)
\t\t\t(property "Reference" "#FLG"
\t\t\t\t(at 0 1.905 0)
\t\t\t\t(show_name no)
\t\t\t\t(do_not_autoplace no)
\t\t\t\t(hide yes)
\t\t\t\t(effects
\t\t\t\t\t(font
\t\t\t\t\t\t(size 1.27 1.27)
\t\t\t\t\t)
\t\t\t\t)
\t\t\t)
\t\t\t(property "Value" "PWR_FLAG"
\t\t\t\t(at 0 3.81 0)
\t\t\t\t(show_name no)
\t\t\t\t(do_not_autoplace no)
\t\t\t\t(effects
\t\t\t\t\t(font
\t\t\t\t\t\t(size 1.27 1.27)
\t\t\t\t\t)
\t\t\t\t)
\t\t\t)
\t\t\t(property "Footprint" ""
\t\t\t\t(at 0 0 0)
\t\t\t\t(show_name no)
\t\t\t\t(do_not_autoplace no)
\t\t\t\t(hide yes)
\t\t\t\t(effects
\t\t\t\t\t(font
\t\t\t\t\t\t(size 1.27 1.27)
\t\t\t\t\t)
\t\t\t\t)
\t\t\t)
\t\t\t(property "Datasheet" ""
\t\t\t\t(at 0 0 0)
\t\t\t\t(show_name no)
\t\t\t\t(do_not_autoplace no)
\t\t\t\t(hide yes)
\t\t\t\t(effects
\t\t\t\t\t(font
\t\t\t\t\t\t(size 1.27 1.27)
\t\t\t\t\t)
\t\t\t\t)
\t\t\t)
\t\t\t(property "Description" "Special symbol for telling ERC where power comes from"
\t\t\t\t(at 0 0 0)
\t\t\t\t(show_name no)
\t\t\t\t(do_not_autoplace no)
\t\t\t\t(hide yes)
\t\t\t\t(effects
\t\t\t\t\t(font
\t\t\t\t\t\t(size 1.27 1.27)
\t\t\t\t\t)
\t\t\t\t)
\t\t\t)
\t\t\t(property "ki_keywords" "flag power"
\t\t\t\t(at 0 0 0)
\t\t\t\t(show_name no)
\t\t\t\t(do_not_autoplace no)
\t\t\t\t(hide yes)
\t\t\t\t(effects
\t\t\t\t\t(font
\t\t\t\t\t\t(size 1.27 1.27)
\t\t\t\t\t)
\t\t\t\t)
\t\t\t)
\t\t\t(symbol "PWR_FLAG_0_0"
\t\t\t\t(pin power_out line
\t\t\t\t\t(at 0 0 90)
\t\t\t\t\t(length 0)
\t\t\t\t\t(name ""
\t\t\t\t\t\t(effects
\t\t\t\t\t\t\t(font
\t\t\t\t\t\t\t\t(size 1.27 1.27)
\t\t\t\t\t\t\t)
\t\t\t\t\t\t)
\t\t\t\t\t)
\t\t\t\t\t(number "1"
\t\t\t\t\t\t(effects
\t\t\t\t\t\t\t(font
\t\t\t\t\t\t\t\t(size 1.27 1.27)
\t\t\t\t\t\t\t)
\t\t\t\t\t\t)
\t\t\t\t\t)
\t\t\t\t)
\t\t\t)
\t\t\t(symbol "PWR_FLAG_0_1"
\t\t\t\t(polyline
\t\t\t\t\t(pts
\t\t\t\t\t\t(xy 0 0) (xy 0 1.27) (xy -1.016 1.905) (xy 0 2.54) (xy 1.016 1.905) (xy 0 1.27)
\t\t\t\t\t)
\t\t\t\t\t(stroke
\t\t\t\t\t\t(width 0)
\t\t\t\t\t\t(type default)
\t\t\t\t\t)
\t\t\t\t\t(fill
\t\t\t\t\t\t(type none)
\t\t\t\t\t)
\t\t\t\t)
\t\t\t)
\t\t\t(embedded_fonts no)
\t\t)"""


@dataclass(frozen=True)
class SymPin:
    num: str
    name: str
    etype: str
    x: float  # Symbol-local X (right positive)
    y: float  # Symbol-local Y (up positive in .kicad_sym!)
    angle: float  # 0=right (pin on left), 180=left (pin on right), 90=up (pin on bottom), 270=down (pin on top)
    length: float


@dataclass
class SymDef:
    name: str
    raw_block: str  # Raw S-expr from knd_lcsc.kicad_sym with outer name prefixed "knd_lcsc:<name>"
    pins: List[SymPin]
    datasheet: str
    description: str
    # Symbol-local bounds in SCHEMATIC Y-down coordinates (x_min, x_max, y_min_top, y_max_bot)
    x_min: float
    x_max: float
    y_min: float
    y_max: float


def extract_symbol_raw_blocks(lib_text: str) -> Dict[str, str]:
    """Extract exact raw top-level (symbol "<name>" ...) text blocks from knd_lcsc.kicad_sym."""
    blocks: Dict[str, str] = {}
    i = 0
    n = len(lib_text)
    depth = 0
    in_str = False
    while i < n:
        ch = lib_text[i]
        if in_str:
            if ch == "\\" and i + 1 < n:
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
            continue
        if ch == '"':
            in_str = True
            i += 1
            continue
        if ch == "(":
            depth += 1
            if depth == 2 and lib_text.startswith("(symbol ", i):
                # Capture entire top-level symbol block
                start = i
                sub_depth = 1
                j = i + 1
                sub_str = False
                while j < n and sub_depth > 0:
                    c = lib_text[j]
                    if sub_str:
                        if c == "\\" and j + 1 < n:
                            j += 2
                            continue
                        if c == '"':
                            sub_str = False
                    else:
                        if c == '"':
                            sub_str = True
                        elif c == "(":
                            sub_depth += 1
                        elif c == ")":
                            sub_depth -= 1
                    j += 1
                raw = lib_text[start:j]
                m = re.match(r'^\(symbol\s+"([^"]+)"', raw)
                if m:
                    sym_name = m.group(1)
                    # Prefix outer symbol name only with "knd_lcsc:"
                    prefixed = f'(symbol "knd_lcsc:{sym_name}"' + raw[m.end():]
                    blocks[sym_name] = prefixed
                i = j
                depth -= 1
                continue
            i += 1
        elif ch == ")":
            depth -= 1
            i += 1
        else:
            i += 1
    return blocks


def load_library_symbols(sym_lib_path: Path) -> Dict[str, SymDef]:
    """Parse knd_lcsc.kicad_sym for exact raw blocks, pins, properties, and bounding boxes."""
    lib_text = sym_lib_path.read_text(encoding="utf-8")
    raw_blocks = extract_symbol_raw_blocks(lib_text)
    tree = vi.parse_sexpr(lib_text)
    lib_node = tree[0]

    sym_defs: Dict[str, SymDef] = {}
    for s in lib_node:
        if not (isinstance(s, list) and s and s[0] == "symbol"):
            continue
        name = str(s[1])
        datasheet = ""
        description = ""
        for prop in s:
            if isinstance(prop, list) and len(prop) >= 3 and prop[0] == "property":
                if prop[1] == "Datasheet":
                    datasheet = str(prop[2])
                elif prop[1] == "Description":
                    description = str(prop[2])

        pins: List[SymPin] = []
        xs: List[float] = []
        ys_sch: List[float] = []  # schematic Y-down = -sym_y

        for sub in s:
            if not (isinstance(sub, list) and sub and sub[0] == "symbol"):
                continue
            for item in sub:
                if not (isinstance(item, list) and item):
                    continue
                tag = item[0]
                if tag == "pin":
                    etype = str(item[1])
                    at_el = vi._find_first(item, "at")
                    len_el = vi._find_first(item, "length")
                    num_el = vi._find_first(item, "number")
                    nm_el = vi._find_first(item, "name")
                    px = float(at_el[1])
                    py = float(at_el[2])
                    pang = float(at_el[3]) if len(at_el) > 3 else 0.0
                    plen = float(len_el[1]) if len_el else 2.54
                    pnum = str(num_el[1])
                    pname = str(nm_el[1]) if nm_el else ""
                    pins.append(SymPin(pnum, pname, etype, px, py, pang, plen))
                    xs.append(px)
                    ys_sch.append(-py)
                    # Also include body end of pin
                    rad = math.radians(pang)
                    bx = px + plen * math.cos(rad)
                    by = py + plen * math.sin(rad)
                    xs.append(bx)
                    ys_sch.append(-by)
                elif tag == "rectangle":
                    st = vi._find_first(item, "start")
                    en = vi._find_first(item, "end")
                    if st and en:
                        xs.extend([float(st[1]), float(en[1])])
                        ys_sch.extend([-float(st[2]), -float(en[2])])
                elif tag == "polyline":
                    pts = vi._find_first(item, "pts")
                    if pts:
                        for xy in vi._find_children(pts, "xy"):
                            xs.append(float(xy[1]))
                            ys_sch.append(-float(xy[2]))
                elif tag == "circle":
                    ct = vi._find_first(item, "center")
                    rd = vi._find_first(item, "radius")
                    if ct and rd:
                        cx, cy, r = float(ct[1]), float(ct[2]), float(rd[1])
                        xs.extend([cx - r, cx + r])
                        ys_sch.extend([-(cy + r), -(cy - r)])

        x_min = min(xs) if xs else -5.08
        x_max = max(xs) if xs else 5.08
        y_min = min(ys_sch) if ys_sch else -5.08
        y_max = max(ys_sch) if ys_sch else 5.08

        # Indent raw block cleanly for (lib_symbols ...)
        indented_raw = "\n".join("\t\t" + line.lstrip("\t") if line.strip() else "" for line in raw_blocks[name].splitlines())
        # Preserve relative indentation inside symbol block properly
        raw_lines = raw_blocks[name].splitlines()
        if raw_lines:
            # Strip 1 leading tab from library indent and add 2 tabs for schematic lib_symbols
            fixed_lines = []
            for idx_l, ln in enumerate(raw_lines):
                if idx_l == 0:
                    fixed_lines.append("\t\t" + ln)
                elif ln.startswith("\t"):
                    fixed_lines.append("\t" + ln)
                else:
                    fixed_lines.append("\t\t" + ln)
            indented_raw = "\n".join(fixed_lines)

        sym_defs[name] = SymDef(
            name=name,
            raw_block=indented_raw,
            pins=pins,
            datasheet=datasheet,
            description=description,
            x_min=x_min,
            x_max=x_max,
            y_min=y_min,
            y_max=y_max,
        )
    return sym_defs


# =============================================================================
# 2. Functional Sheet & Block Partition (All 170 Components)
# =============================================================================


@dataclass(frozen=True)
class BlockSpec:
    title: str
    subtitle: str
    refs: Tuple[str, ...]
    cols: int  # Max items per row inside block
    pwr_flags: Tuple[str, ...] = ()


@dataclass(frozen=True)
class SheetSpec:
    key: str
    filename: str
    title: str
    subtitle: str
    page_num: int
    paper: str
    blocks: Tuple[BlockSpec, ...]
    # Layout grid of blocks: list of columns, each column is list of block indices
    column_layout: Tuple[Tuple[int, ...], ...]
    moat_divider_after_col: Optional[int] = None


SHEETS: Tuple[SheetSpec, ...] = (
    SheetSpec(
        key="key_power_ovp",
        filename="key_power_ovp.kicad_sch",
        title="Key Power & USB-C OVP",
        subtitle="1xAAA 3.28V Boost (TPS61099), 36V USB-C OVP (ETA7014S2G) -> Post-OVP ESD (SRV05-4), Fallback LDO & Dual Ideal-Diode OR",
        page_num=2,
        paper="A2",
        blocks=(
            BlockSpec(
                title="1A. 1xAAA Input, TPS61099DRVR 3.28V Boost & PA6 ADC Sense",
                subtitle="400nA PFM boost | 310k/100k FB chain -> 3.28V | 10k+100nF fault-safe AAA_ADC",
                refs=(
                    "J_AAA", "C_BIN", "L1", "U3", "C_BOUT",
                    "R_FB1", "R_FB2", "R_FB3", "R_FB4", "R_FB5",
                    "R_ADC", "C_ADC",
                ),
                cols=3,
                pwr_flags=("GND", "AAA_VIN"),
            ),
            BlockSpec(
                title="1B. Key USB-C, 36V OVP (5.73V Trip) & Post-OVP +/-15kV ESD",
                subtitle="Trap #7: ETA7014S2G OVP FIRST on raw USB_VBUS_RAW; SRV05-4 VDD ONLY on protected USB_5V",
                refs=(
                    "J1", "R_CC1", "R_CC2", "C_OVP1",
                    "U15", "R_OVP1A", "R_OVP1B", "R_OVP1C", "D2",
                ),
                cols=3,
                pwr_flags=("USB_VBUS_RAW",),
            ),
            BlockSpec(
                title="1C. USB Fallback 3.3V LDO, VBUS Sense & Dual LM66100 Ideal-Diode OR",
                subtitle="Trap #2: U5 & U6 CE tied to GND | R_JMP_V/JP_VAULT uA shunt | 4x22uF holdup",
                refs=(
                    "U4", "C_LDO_IN", "C_LDO1", "R_VS1", "R_VS2",
                    "U5", "U6", "R_JMP_V", "JP_VAULT",
                    "C_H1", "C_H2", "C_H3", "C_H4", "TP_V33", "TP_KGND",
                ),
                cols=3,
                pwr_flags=("VAULT_3V3",),
            ),
        ),
        column_layout=((0, 1), (2,)),
    ),
    SheetSpec(
        key="key_vault_optics",
        filename="key_vault_optics.kicad_sch",
        title="Key Vault MCU & 940nm Optics",
        subtitle="Trusted Vault STM32L431CCT6 (No Radio/No USB), RV-3028-C7 RTC + Exclusive VBACKUP_RTC, ATECC608B SE, UI & Hall-Gated Side-Looking 940nm Optics",
        page_num=3,
        paper="A1",
        blocks=(
            BlockSpec(
                title="2A. Trusted Vault MCU (STM32L431CCT6), Decoupling, SWD & Logic Analyzer",
                subtitle="Trap #4: VBAT & VDDA -> VAULT_3V3 (NEVER VBACKUP_RTC); BOOT0 10k PD; PA9 LOW when idle; PB10 Open-Drain",
                refs=(
                    "U1",
                    "C_M1", "C_M2", "C_M3", "C_M4", "C_NRST", "R_BOOT0",
                    "J_SWD_V", "J_LA_K", "R_LV", "LED_V",
                ),
                cols=4,
            ),
            BlockSpec(
                title="2B. I2C Bus: RV-3028-C7 UTC RTC, ATECC608B Secure Element & Key OLED",
                subtitle="Trap #4: VBACKUP_RTC (4x22uF = ~65+ min AAA swap grace) exclusive to U11 RV-3028-C7",
                refs=(
                    "U11", "C_U11", "C_VB1", "C_VB2", "C_VB3", "C_VB4",
                    "U12", "C_U12", "R_I2C1", "R_I2C2", "J_KOLED", "OLED_FPC",
                ),
                cols=4,
            ),
            BlockSpec(
                title="2C. Vault User Interface Tactile Buttons (1k ESD + 100nF Debounce)",
                subtitle="Active-LOW tactile navigation (UP / SELECT / DOWN) on PA0 / PA1 / PA4",
                refs=(
                    "SW_UP", "R_B1", "C_SW_UP",
                    "SW_SEL", "R_B2", "C_SW_SEL",
                    "SW_DN", "R_B3", "C_SW_DN",
                ),
                cols=3,
            ),
            BlockSpec(
                title="2D. Physical Hall Dock Interlock & Side-Looking 940nm Optical Port",
                subtitle="Trap #6: TLV3201 U14 IN+=KEY_IR_ANA, IN-=KEY_IR_VREF (1.65V) | Q4 Hall-gates IR_PWR | Q5 PB10 OD-gates IR_RX_PWR",
                refs=(
                    "U13", "R_HALL_PU", "Q4", "Q5", "R_IRRX_PU",
                    "R_KIR", "D1", "Q2",
                    "Q1", "R_KLD", "TP_KIRA", "R_KTH1", "R_KTH2", "U14", "C_U14",
                ),
                cols=4,
                pwr_flags=("IR_RX_PWR",),
            ),
        ),
        column_layout=((0, 2), (1, 3)),
    ),
    SheetSpec(
        key="key_moat_comms",
        filename="key_moat_comms.kicad_sch",
        title="Key 1-Way Moat & Comms Bay",
        subtitle="5.0 mm Hardware Isolation Moat (X = 67..72 mm) -> 0.00V Idle Untrusted MDBT50Q-1MV2 (nRF52840) Comms Bay",
        page_num=4,
        paper="A2",
        blocks=(
            BlockSpec(
                title="3A. 1-Way Hardware Isolation Moat (X = 67..72 mm)",
                subtitle="Trap #1: U7/U8 QOD=VOUT (24R active 0.00V QOD) | Trap #6: U9 VCC=COMMS_3V3 1-way Ioff | U10 Hi-Z USB mux",
                refs=(
                    "U7", "R_PD1", "U8", "R_PD2",
                    "R_VTX", "U9", "C_U9", "R_CRX_PD",
                    "Q3", "R_MUX_PU", "U10", "C_U10",
                ),
                cols=3,
            ),
            BlockSpec(
                title="3B. Untrusted Comms Bay — MDBT50Q-1MV2 (nRF52840, 0.00V Idle, DNP Hand-Reflow)",
                subtitle="Trap #3: VDD=VDDH=COMMS_3V3 | ZERO return traces to Vault | UART TX NC",
                refs=(
                    "U2",
                    "R_JMP_C", "JP_COMMS", "C_C1", "C_C2", "R_LC", "LED_C",
                    "J_SWD_C", "J_LA_C", "TP_C33", "TP_CVB", "TP_CGND",
                ),
                cols=3,
                pwr_flags=("COMMS_3V3", "COMMS_VBUS"),
            ),
        ),
        column_layout=((0,), (1,)),
        moat_divider_after_col=0,
    ),
    SheetSpec(
        key="dock_rp2040",
        filename="dock_rp2040.kicad_sch",
        title="Dock RP2040, Optics & Storage",
        subtitle="Standalone Snap-Apart Optical Dock (Y = 55..100 mm, Isolated DOCK_GND): USB-C 36V OVP, Bare RP2040, Top-View 940nm Optics, microSD & CR2032 RTC",
        page_num=5,
        paper="A1",
        blocks=(
            BlockSpec(
                title="4A. Dock USB-C, 36V OVP (5.73V), Post-OVP ESD, 27R Term & 3.3V LDO",
                subtitle="Trap #7: U106 OVP FIRST -> D102 VDD on DOCK_5V ONLY | Trap #5: 27R R104A/B USB | Isolated DOCK_GND",
                refs=(
                    "J101", "R101A", "R101B", "C_OVP2",
                    "U106", "R_OVP2A", "R_OVP2B", "R_OVP2C", "D102",
                    "R104A", "R104B", "U103", "C101A", "C101B",
                ),
                cols=4,
                pwr_flags=("DOCK_GND", "DOCK_VBUS_RAW", "DOCK_3V3"),
            ),
            BlockSpec(
                title="4B. Bare RP2040 MCU, 1.1V Core, W25Q16 QSPI Flash, 12MHz XTAL & SWD/LA",
                subtitle="Trap #5: VREG_VOUT -> DVDD_1/2 (DOCK_1V1 + 1uF + 2x100nF) | BOOTSEL via 1k R_BOOTSEL to QSPI_SS_N",
                refs=(
                    "U101",
                    "C102A", "C102B", "C102C", "C102D", "C_1V1", "C_DVDD1", "C_DVDD2",
                    "Y101", "R_XOUT", "C_X1", "C_X2",
                    "U102", "C_U102", "R_QSPI_PU", "R_BOOTSEL", "SW_BOOT",
                    "J_SWD_D", "J_LA_D",
                ),
                cols=4,
                pwr_flags=("DOCK_1V1",),
            ),
            BlockSpec(
                title="4C. Dock Top-View 940nm Optical Port (15.00 mm Pitch) & Status LED",
                subtitle="Trap #6: TLV3201 U105 IN+=DOCK_IR_ANA, IN-=DOCK_IR_VREF (1.65V) | Zero electrical contact with Key",
                refs=(
                    "R_DIR", "D101", "Q102",
                    "Q101", "R_DLD", "TP_DIRA",
                    "R_DTH1", "R_DTH2", "U105", "C_U105",
                    "R_LD", "LED_D",
                ),
                cols=4,
            ),
            BlockSpec(
                title="4D. Push-Push microSD (SPI1), RV-3028-C7 RTC + CR2032, OLED & Dock Buttons",
                subtitle="10uF+100nF SD bulk caps | 1k R_BT1 CR2032 fault limit | 1k+100nF ESD/debounce on RESTORE & USB_MSC",
                refs=(
                    "J102", "C_SD1", "C_SD2", "R_SDCS_PU", "R_SDMISO_PU",
                    "U104", "C_U104", "R_DI2C1", "R_DI2C2", "BT101", "R_BT1", "J_DOLED",
                    "SW_RST", "R_B101", "C_SW_RST", "SW_MSC", "R_B102", "C_SW_MSC",
                ),
                cols=4,
            ),
        ),
        column_layout=((0, 2), (1, 3)),
    ),
)

ROOT_UUID = det_uuid("sheet:root")
SHEET_INST_UUIDS: Dict[str, str] = {s.key: det_uuid(f"sheet_inst:{s.key}") for s in SHEETS}
SHEET_FILE_UUIDS: Dict[str, str] = {s.key: det_uuid(f"sheet_file:{s.key}") for s in SHEETS}


# =============================================================================
# 3. Component Cell Geometry & Automatic Non-Overlapping Block Layout
# =============================================================================


@dataclass
class CellMetrics:
    ref: str
    comp: spec.ComponentSpec
    sym: SymDef
    # Offsets from symbol origin (0,0) to cell outer edges (left<=0, right>=0, top<=0, bot>=0)
    left: float
    right: float
    top: float
    bottom: float
    has_top_pins: bool
    has_bot_pins: bool

    @property
    def width(self) -> float:
        return self.right - self.left

    @property
    def height(self) -> float:
        return self.bottom - self.top


def compute_cell_metrics(comp: spec.ComponentSpec, sym: SymDef) -> CellMetrics:
    conn = spec.PIN_CONNECTIONS.get(comp.ref, {})
    nc_set = set(spec.EXPLICIT_NC.get(comp.ref, ()))

    left_ext = sym.x_min
    right_ext = sym.x_max
    top_ext = sym.y_min
    bot_ext = sym.y_max
    has_top = False
    has_bot = False

    # Estimate global_label length: ~1.35 mm/char + 4.5 mm flag padding + STUB_LEN
    for pin in sym.pins:
        ex = pin.x
        ey = -pin.y  # schematic Y-down
        if pin.num in nc_set:
            # Small X marker (1.5 mm)
            left_ext = min(left_ext, ex - 2.54)
            right_ext = max(right_ext, ex + 2.54)
            top_ext = min(top_ext, ey - 2.54)
            bot_ext = max(bot_ext, ey + 2.54)
            continue
        net = conn.get(pin.num, "")
        lbl_len = max(6.35, len(net) * 1.45 + 4.5)
        ang = int(round(pin.angle)) % 360
        if ang == 0:  # extends LEFT
            left_ext = min(left_ext, ex - STUB_LEN - lbl_len)
        elif ang == 180:  # extends RIGHT
            right_ext = max(right_ext, ex + STUB_LEN + lbl_len)
        elif ang == 270:  # extends UP (schematic -Y)
            has_top = True
            top_ext = min(top_ext, ey - STUB_LEN - lbl_len)
        elif ang == 90:  # extends DOWN (schematic +Y)
            has_bot = True
            bot_ext = max(bot_ext, ey + STUB_LEN + lbl_len)

    # Reserve room for Reference/Value text
    text_w = max(len(comp.ref), len(comp.value)) * 1.35 + 2.54
    left_ext = min(left_ext, -text_w / 2.0)
    right_ext = max(right_ext, text_w / 2.0)
    top_pad = 6.35 if not has_top else 3.81
    bot_pad = 5.08 if not has_bot else 3.81

    return CellMetrics(
        ref=comp.ref,
        comp=comp,
        sym=sym,
        left=snap(left_ext - 2.54, GRID),
        right=snap(right_ext + 2.54, GRID),
        top=snap(top_ext - top_pad, GRID),
        bottom=snap(bot_ext + bot_pad, GRID),
        has_top_pins=has_top,
        has_bot_pins=has_bot,
    )


@dataclass
class PlacedItem:
    cell: CellMetrics
    sx: float  # Symbol origin X (grid-snapped)
    sy: float  # Symbol origin Y (grid-snapped)

    @property
    def bbox(self) -> Tuple[float, float, float, float]:
        return (
            self.sx + self.cell.left,
            self.sy + self.cell.top,
            self.sx + self.cell.right,
            self.sy + self.cell.bottom,
        )


@dataclass
class PlacedBlock:
    spec: BlockSpec
    x0: float
    y0: float
    x1: float
    y1: float
    items: List[PlacedItem]
    pwr_flag_positions: List[Tuple[str, float, float]]  # (net_name, x, y)


def layout_block(
    block: BlockSpec,
    sym_defs: Dict[str, SymDef],
    origin_x: float,
    origin_y: float,
) -> PlacedBlock:
    """Lay out components in a clean multi-row grid inside a titled block box."""
    pad_x = 5.08
    pad_y = 5.08
    header_h = 12.70  # Room for block title + subtitle
    col_gap = 5.08
    row_gap = 5.08

    cells = [
        compute_cell_metrics(
            spec.COMPONENTS_BY_REF[r],
            sym_defs[spec.COMPONENTS_BY_REF[r].kicad_symbol.split(":", 1)[1]],
        )
        for r in block.refs
    ]

    # Separate very large hero ICs (> 70 mm tall, e.g. U1, U2, U101) onto their own top row
    rows: List[List[CellMetrics]] = []
    cur_row: List[CellMetrics] = []
    for cell in cells:
        is_hero = cell.height > 75.0 or cell.width > 85.0
        if is_hero:
            if cur_row:
                rows.append(cur_row)
                cur_row = []
            rows.append([cell])
        else:
            cur_row.append(cell)
            if len(cur_row) >= block.cols:
                rows.append(cur_row)
                cur_row = []
    if cur_row:
        rows.append(cur_row)

    # Place rows top-to-bottom
    items: List[PlacedItem] = []
    cur_y = snap(origin_y + header_h + pad_y)
    max_x = origin_x + 80.0

    for row in rows:
        row_h = max(c.height for c in row)
        cur_x = snap(origin_x + pad_x)
        for c in row:
            # Align top of cell to cur_y (centered vertically within row for tidy alignment)
            sx = snap(cur_x - c.left)
            sy = snap(cur_y + (row_h - c.height) / 2.0 - c.top)
            items.append(PlacedItem(cell=c, sx=sx, sy=sy))
            cur_x = snap(sx + c.right + col_gap)
        max_x = max(max_x, cur_x - col_gap + pad_x)
        cur_y = snap(cur_y + row_h + row_gap)

    # Optional PWR_FLAG strip along bottom of block
    pwr_positions: List[Tuple[str, float, float]] = []
    if block.pwr_flags:
        pf_y = snap(cur_y + 7.62)
        pf_x = snap(origin_x + pad_x + 5.08)
        for net_name in block.pwr_flags:
            pwr_positions.append((net_name, pf_x, pf_y))
            pf_x = snap(pf_x + max(27.94, len(net_name) * 1.55 + 15.24))
        max_x = max(max_x, pf_x + pad_x)
        cur_y = snap(pf_y + 7.62)

    # Ensure title & subtitle fit inside block width
    title_min_w = max(len(block.title) * 2.1, len(block.subtitle) * 1.25) + 12.7
    x1 = snap(max(max_x, origin_x + title_min_w))
    y1 = snap(cur_y + pad_y)

    return PlacedBlock(
        spec=block,
        x0=origin_x,
        y0=origin_y,
        x1=x1,
        y1=y1,
        items=items,
        pwr_flag_positions=pwr_positions,
    )


# =============================================================================
# 4. KiCad 10 S-Expression Emitters
# =============================================================================


def emit_wire(x1: float, y1: float, x2: float, y2: float, uid: str) -> str:
    return (
        f"\t(wire\n"
        f"\t\t(pts\n"
        f"\t\t\t(xy {fmt_num(x1)} {fmt_num(y1)}) (xy {fmt_num(x2)} {fmt_num(y2)})\n"
        f"\t\t)\n"
        f"\t\t(stroke\n"
        f"\t\t\t(width 0)\n"
        f"\t\t\t(type solid)\n"
        f"\t\t)\n"
        f"\t\t(uuid {qstr(uid)})\n"
        f"\t)"
    )


def emit_no_connect(x: float, y: float, uid: str) -> str:
    return (
        f"\t(no_connect\n"
        f"\t\t(at {fmt_num(x)} {fmt_num(y)})\n"
        f"\t\t(uuid {qstr(uid)})\n"
        f"\t)"
    )


def emit_global_label(
    net_name: str,
    x: float,
    y: float,
    angle: int,
    justify: str,
    uid: str,
    shape: str = "bidirectional",
) -> str:
    return (
        f"\t(global_label {qstr(net_name)}\n"
        f"\t\t(shape {shape})\n"
        f"\t\t(at {fmt_num(x)} {fmt_num(y)} {angle})\n"
        f"\t\t(fields_autoplaced yes)\n"
        f"\t\t(effects\n"
        f"\t\t\t(font\n"
        f"\t\t\t\t(size 1.27 1.27)\n"
        f"\t\t\t)\n"
        f"\t\t\t(justify {justify})\n"
        f"\t\t)\n"
        f"\t\t(uuid {qstr(uid)})\n"
        f"\t\t(property \"Intersheetrefs\" \"${{INTERSHEET_REFS}}\"\n"
        f"\t\t\t(at {fmt_num(x)} {fmt_num(y)} 0)\n"
        f"\t\t\t(show_name no)\n"
        f"\t\t\t(do_not_autoplace no)\n"
        f"\t\t\t(hide yes)\n"
        f"\t\t\t(effects\n"
        f"\t\t\t\t(font\n"
        f"\t\t\t\t\t(size 1.27 1.27)\n"
        f"\t\t\t\t)\n"
        f"\t\t\t)\n"
        f"\t\t)\n"
        f"\t)"
    )


def emit_rect(
    x0: float,
    y0: float,
    x1: float,
    y1: float,
    uid: str,
    width: float = 0.254,
    stroke_type: str = "solid",
    stroke_color: Optional[Tuple[int, int, int, float]] = None,
    fill_color: Optional[Tuple[int, int, int, float]] = None,
) -> str:
    color_line = (
        f"\n\t\t\t(color {stroke_color[0]} {stroke_color[1]} {stroke_color[2]} {stroke_color[3]})"
        if stroke_color
        else ""
    )
    if fill_color:
        fill_block = (
            f"\t\t(fill\n"
            f"\t\t\t(type color)\n"
            f"\t\t\t(color {fill_color[0]} {fill_color[1]} {fill_color[2]} {fill_color[3]})\n"
            f"\t\t)"
        )
    else:
        fill_block = "\t\t(fill\n\t\t\t(type none)\n\t\t)"
    return (
        f"\t(rectangle\n"
        f"\t\t(start {fmt_num(x0)} {fmt_num(y0)})\n"
        f"\t\t(end {fmt_num(x1)} {fmt_num(y1)})\n"
        f"\t\t(stroke\n"
        f"\t\t\t(width {fmt_num(width)})\n"
        f"\t\t\t(type {stroke_type}){color_line}\n"
        f"\t\t)\n"
        f"{fill_block}\n"
        f"\t\t(uuid {qstr(uid)})\n"
        f"\t)"
    )


def emit_polyline(
    pts: Sequence[Tuple[float, float]],
    uid: str,
    width: float = 0.508,
    stroke_type: str = "dash",
    stroke_color: Optional[Tuple[int, int, int, float]] = None,
) -> str:
    pts_str = " ".join(f"(xy {fmt_num(x)} {fmt_num(y)})" for x, y in pts)
    color_line = (
        f"\n\t\t\t(color {stroke_color[0]} {stroke_color[1]} {stroke_color[2]} {stroke_color[3]})"
        if stroke_color
        else ""
    )
    return (
        f"\t(polyline\n"
        f"\t\t(pts\n"
        f"\t\t\t{pts_str}\n"
        f"\t\t)\n"
        f"\t\t(stroke\n"
        f"\t\t\t(width {fmt_num(width)})\n"
        f"\t\t\t(type {stroke_type}){color_line}\n"
        f"\t\t)\n"
        f"\t\t(uuid {qstr(uid)})\n"
        f"\t)"
    )


def emit_text(
    text: str,
    x: float,
    y: float,
    uid: str,
    size: float = 1.524,
    bold: bool = False,
    color: Optional[Tuple[int, int, int, float]] = None,
    justify: Optional[str] = "left top",
    angle: int = 0,
) -> str:
    bold_line = "\n\t\t\t\t(bold yes)" if bold else ""
    color_line = (
        f"\n\t\t\t\t(color {color[0]} {color[1]} {color[2]} {color[3]})"
        if color
        else ""
    )
    just_line = f"\n\t\t\t(justify {justify})" if justify else ""
    return (
        f"\t(text {qstr(text)}\n"
        f"\t\t(exclude_from_sim no)\n"
        f"\t\t(at {fmt_num(x)} {fmt_num(y)} {angle})\n"
        f"\t\t(effects\n"
        f"\t\t\t(font\n"
        f"\t\t\t\t(size {fmt_num(size)} {fmt_num(size)}){bold_line}{color_line}\n"
        f"\t\t\t){just_line}\n"
        f"\t\t)\n"
        f"\t\t(uuid {qstr(uid)})\n"
        f"\t)"
    )


def emit_prop(
    name: str,
    val: str,
    x: float,
    y: float,
    hide: bool = True,
    size: float = 1.27,
    justify: Optional[str] = None,
) -> str:
    hide_line = "\n\t\t\t(hide yes)" if hide else ""
    just_line = f"\n\t\t\t\t(justify {justify})" if justify else ""
    return (
        f"\t\t(property {qstr(name)} {qstr(val)}\n"
        f"\t\t\t(at {fmt_num(x)} {fmt_num(y)} 0)\n"
        f"\t\t\t(show_name no)\n"
        f"\t\t\t(do_not_autoplace no){hide_line}\n"
        f"\t\t\t(effects\n"
        f"\t\t\t\t(font\n"
        f"\t\t\t\t\t(size {fmt_num(size)} {fmt_num(size)})\n"
        f"\t\t\t\t){just_line}\n"
        f"\t\t\t)\n"
        f"\t\t)"
    )


def emit_component_instance(
    item: PlacedItem,
    sheet_path: str,
) -> Tuple[str, List[str]]:
    """Emit symbol instance + exact pin wire stubs + global labels / no_connect markers."""
    comp = item.cell.comp
    sym = item.cell.sym
    sx, sy = item.sx, item.sy

    # Position Reference & Value cleanly clear of top/bottom pins
    if item.cell.has_top_pins:
        # Place Reference/Value near top-left of symbol cell, clear of vertical top stubs
        ref_x = snap(sx + sym.x_min, 1.27)
        ref_y = snap(sy + item.cell.top + 1.27, 1.27)
        val_x = ref_x
        val_y = snap(ref_y + 2.54, 1.27)
        ref_just = "left"
    else:
        ref_x = sx
        ref_y = snap(sy + sym.y_min - 3.81, 1.27)
        val_x = sx
        val_y = snap(sy + sym.y_min - 1.27, 1.27)
        ref_just = None

    in_bom = "no" if (comp.dnp or comp.lcsc == "DNP") else "yes"
    dnp_flag = "yes" if (comp.dnp or comp.lcsc == "DNP") else "no"
    in_pos = "no" if (comp.dnp or comp.lcsc == "DNP") else "yes"
    desc = comp.note if comp.note else sym.description

    pin_lines = []
    # Keep deterministic pin order
    for pin in sym.pins:
        puid = det_uuid(f"pin:{comp.ref}:{pin.num}")
        pin_lines.append(f'\t\t(pin {qstr(pin.num)}\n\t\t\t(uuid {qstr(puid)})\n\t\t)')

    props = [
        emit_prop("Reference", comp.ref, ref_x, ref_y, hide=False, size=1.27, justify=ref_just),
        emit_prop("Value", comp.value, val_x, val_y, hide=False, size=1.143, justify=ref_just),
        emit_prop("Footprint", comp.kicad_footprint, sx, sy, hide=True),
        emit_prop("Datasheet", sym.datasheet, sx, sy, hide=True),
        emit_prop("Description", desc, sx, sy, hide=True),
        emit_prop("LCSC", comp.lcsc, sx, sy, hide=True),
        emit_prop("LCSC Part", comp.lcsc, sx, sy, hide=True),
        emit_prop("Tier", comp.tier, sx, sy, hide=True),
    ]

    sym_uid = det_uuid(f"sym:{comp.ref}")
    sym_sexpr = (
        f"\t(symbol\n"
        f"\t\t(lib_id {qstr(comp.kicad_symbol)})\n"
        f"\t\t(at {fmt_num(sx)} {fmt_num(sy)} 0)\n"
        f"\t\t(unit 1)\n"
        f"\t\t(exclude_from_sim no)\n"
        f"\t\t(in_bom {in_bom})\n"
        f"\t\t(on_board yes)\n"
        f"\t\t(dnp {dnp_flag})\n"
        f"\t\t(in_pos_files {in_pos})\n"
        f"\t\t(fields_autoplaced no)\n"
        f"\t\t(uuid {qstr(sym_uid)})\n"
        + "\n".join(props)
        + "\n"
        + "\n".join(pin_lines)
        + "\n"
        f"\t\t(instances\n"
        f"\t\t\t(project {qstr(PROJECT_NAME)}\n"
        f"\t\t\t\t(path {qstr(sheet_path)}\n"
        f"\t\t\t\t\t(reference {qstr(comp.ref)})\n"
        f"\t\t\t\t\t(unit 1)\n"
        f"\t\t\t\t)\n"
        f"\t\t\t)\n"
        f"\t\t)\n"
        f"\t)"
    )

    # Wire stubs, global labels, and no_connect markers (deduplicated across stacked pins)
    conn = spec.PIN_CONNECTIONS.get(comp.ref, {})
    nc_set = set(spec.EXPLICIT_NC.get(comp.ref, ()))
    extras: List[str] = []

    by_xy: Dict[Tuple[float, float], List[SymPin]] = {}
    for pin in sym.pins:
        ex = round(sx + pin.x, 4)
        ey = round(sy - pin.y, 4)
        by_xy.setdefault((ex, ey), []).append(pin)

    for (ex, ey), stacked_pins in by_xy.items():
        pin_nums = [p.num for p in stacked_pins]
        nets = {conn[n] for n in pin_nums if n in conn}
        ncs = [n for n in pin_nums if n in nc_set]
        if nets and ncs:
            raise ValueError(f"Stacked pins on {comp.ref} mix connected {nets} and NC {ncs} at ({ex},{ey})")
        if len(nets) > 1:
            raise ValueError(f"Stacked pins on {comp.ref} have conflicting nets {nets} at ({ex},{ey})")
        if ncs:
            nc_uid = det_uuid(f"nc:{comp.ref}:{pin_nums[0]}")
            extras.append(emit_no_connect(ex, ey, nc_uid))
            continue
        if not nets:
            raise ValueError(f"Unassigned pin(s) {pin_nums} on {comp.ref}")

        net_name = next(iter(nets))
        ang = int(round(stacked_pins[0].angle)) % 360
        if ang == 0:  # pin on left -> stub left
            wx, wy = round(ex - STUB_LEN, 4), ey
            lbl_ang, lbl_just = 180, "right"
        elif ang == 180:  # pin on right -> stub right
            wx, wy = round(ex + STUB_LEN, 4), ey
            lbl_ang, lbl_just = 0, "left"
        elif ang == 90:  # pin on bottom -> stub down (+Y)
            wx, wy = ex, round(ey + STUB_LEN, 4)
            lbl_ang, lbl_just = 270, "right"
        elif ang == 270:  # pin on top -> stub up (-Y)
            wx, wy = ex, round(ey - STUB_LEN, 4)
            lbl_ang, lbl_just = 90, "left"
        else:
            raise ValueError(f"Unexpected pin angle {ang} on {comp.ref}.{pin_nums[0]}")

        w_uid = det_uuid(f"wire:{comp.ref}:{pin_nums[0]}")
        l_uid = det_uuid(f"glbl:{comp.ref}:{pin_nums[0]}")
        extras.append(emit_wire(ex, ey, wx, wy, w_uid))
        extras.append(emit_global_label(net_name, wx, wy, lbl_ang, lbl_just, l_uid))

    return sym_sexpr, extras


def emit_pwr_flag_instance(
    net_name: str,
    idx: int,
    x: float,
    y: float,
    sheet_path: str,
) -> List[str]:
    """Emit a power:PWR_FLAG symbol connected via short wire to a global_label."""
    ref = f"#FLG{idx:02d}"
    sym_uid = det_uuid(f"pwrflag_sym:{net_name}:{idx}")
    pin_uid = det_uuid(f"pwrflag_pin:{net_name}:{idx}")
    w_uid = det_uuid(f"pwrflag_wire:{net_name}:{idx}")
    l_uid = det_uuid(f"pwrflag_lbl:{net_name}:{idx}")

    # PWR_FLAG pin 1 is at (0, 0) pointing up; attach short horizontal stub right to global_label
    wx = round(x + STUB_LEN, 4)
    wy = y
    sym_sexpr = (
        f"\t(symbol\n"
        f'\t\t(lib_id "power:PWR_FLAG")\n'
        f"\t\t(at {fmt_num(x)} {fmt_num(y)} 0)\n"
        f"\t\t(unit 1)\n"
        f"\t\t(exclude_from_sim no)\n"
        f"\t\t(in_bom no)\n"
        f"\t\t(on_board no)\n"
        f"\t\t(dnp no)\n"
        f"\t\t(in_pos_files no)\n"
        f"\t\t(fields_autoplaced yes)\n"
        f"\t\t(uuid {qstr(sym_uid)})\n"
        + emit_prop("Reference", ref, x, round(y - 1.905, 4), hide=True) + "\n"
        + emit_prop("Value", "PWR_FLAG", x, round(y - 3.81, 4), hide=False, size=1.016) + "\n"
        + emit_prop("Footprint", "", x, y, hide=True) + "\n"
        + emit_prop("Datasheet", "", x, y, hide=True) + "\n"
        + emit_prop("Description", "ERC power source flag", x, y, hide=True) + "\n"
        + f'\t\t(pin "1"\n\t\t\t(uuid {qstr(pin_uid)})\n\t\t)\n'
        + f"\t\t(instances\n"
        f"\t\t\t(project {qstr(PROJECT_NAME)}\n"
        f"\t\t\t\t(path {qstr(sheet_path)}\n"
        f"\t\t\t\t\t(reference {qstr(ref)})\n"
        f"\t\t\t\t\t(unit 1)\n"
        f"\t\t\t\t)\n"
        f"\t\t\t)\n"
        f"\t\t)\n"
        f"\t)"
    )
    return [
        sym_sexpr,
        emit_wire(x, y, wx, wy, w_uid),
        emit_global_label(net_name, wx, wy, 0, "left", l_uid),
    ]


# =============================================================================
# 5. Sub-Sheet & Root Sheet Builders
# =============================================================================


def build_sub_sheet(
    sheet: SheetSpec,
    sym_defs: Dict[str, SymDef],
    pwr_flag_counter: List[int],
) -> Tuple[str, Dict[str, Any]]:
    """Lay out and serialize one hierarchical sub-sheet."""
    paper_w, paper_h = PAPER_DIMS_MM[sheet.paper]
    margin_x = 20.32
    margin_top = 25.40
    col_gap = 15.24
    block_gap = 10.16

    # First lay out blocks in each column
    placed_blocks: List[PlacedBlock] = []
    col_x = margin_x
    col_right_edges: List[float] = []

    for col_idx, block_indices in enumerate(sheet.column_layout):
        cur_y = margin_top
        col_max_x = col_x
        for b_idx in block_indices:
            blk = layout_block(sheet.blocks[b_idx], sym_defs, snap(col_x), snap(cur_y))
            placed_blocks.append(blk)
            col_max_x = max(col_max_x, blk.x1)
            cur_y = snap(blk.y1 + block_gap)
        # Normalize block widths in column for clean visual alignment
        for blk in placed_blocks[-len(block_indices):]:
            blk.x1 = col_max_x
        col_right_edges.append(col_max_x)
        extra_gap = 25.40 if sheet.moat_divider_after_col == col_idx else col_gap
        col_x = snap(col_max_x + extra_gap)

    # Verify bounds & zero component overlaps
    all_items: List[PlacedItem] = [it for blk in placed_blocks for it in blk.items]
    max_used_x = max(blk.x1 for blk in placed_blocks)
    max_used_y = max(blk.y1 for blk in placed_blocks)
    if max_used_x > paper_w - 12.7 or max_used_y > paper_h - 25.4:
        raise RuntimeError(
            f"Sheet {sheet.filename} ({sheet.paper} {paper_w}x{paper_h}) overflow: "
            f"used {max_used_x:.1f} x {max_used_y:.1f} mm"
        )

    for i in range(len(all_items)):
        ax0, ay0, ax1, ay1 = all_items[i].bbox
        for j in range(i + 1, len(all_items)):
            bx0, by0, bx1, by1 = all_items[j].bbox
            if ax0 < bx1 - 0.1 and ax1 > bx0 + 0.1 and ay0 < by1 - 0.1 and ay1 > by0 + 0.1:
                raise RuntimeError(
                    f"Schematic overlap on {sheet.filename}: {all_items[i].cell.ref} vs {all_items[j].cell.ref}"
                )

    # Collect unique library symbols needed by this sheet
    used_sym_names = sorted({
        it.cell.comp.kicad_symbol.split(":", 1)[1] for it in all_items
    })
    uses_pwr_flag = any(blk.pwr_flag_positions for blk in placed_blocks)

    lib_blocks = [sym_defs[name].raw_block for name in used_sym_names]
    if uses_pwr_flag:
        lib_blocks.append(PWR_FLAG_RAW)

    sheet_path = f"/{ROOT_UUID}/{SHEET_INST_UUIDS[sheet.key]}"
    elements: List[str] = []

    # Sheet header banner
    elements.append(
        emit_text(
            f"SHEET {sheet.page_num}: {sheet.title.upper()}",
            margin_x,
            12.70,
            det_uuid(f"banner_title:{sheet.key}"),
            size=3.048,
            bold=True,
            color=(0, 70, 140, 1),
        )
    )
    elements.append(
        emit_text(
            sheet.subtitle,
            margin_x,
            18.542,
            det_uuid(f"banner_sub:{sheet.key}"),
            size=1.524,
            color=(70, 70, 70, 1),
        )
    )

    # Optional vertical 1-Way Isolation Moat visual divider (Sheet 3)
    if sheet.moat_divider_after_col is not None:
        mx = snap(col_right_edges[sheet.moat_divider_after_col] + 12.70)
        y_top = margin_top
        y_bot = max_used_y
        elements.append(
            emit_polyline(
                [(mx, y_top), (mx, y_bot)],
                det_uuid(f"moat_line:{sheet.key}"),
                width=0.762,
                stroke_type="dash",
                stroke_color=(200, 30, 30, 1),
            )
        )
        elements.append(
            emit_text(
                "1-WAY HARDWARE ISOLATION MOAT (X = 67..72 mm)  |  ZERO RETURN TRACES TO VAULT",
                mx - 2.54,
                snap((y_top + y_bot) / 2.0),
                det_uuid(f"moat_label:{sheet.key}"),
                size=2.032,
                bold=True,
                color=(200, 30, 30, 1),
                justify=None,
                angle=90,
            )
        )

    # Emit block frames, headers, components, wires, labels, no_connects, and PWR_FLAGs
    for b_idx, blk in enumerate(placed_blocks):
        elements.append(
            emit_rect(
                blk.x0,
                blk.y0,
                blk.x1,
                blk.y1,
                det_uuid(f"blk_rect:{sheet.key}:{b_idx}"),
                width=0.381,
                stroke_type="solid",
                stroke_color=(60, 100, 150, 1),
                fill_color=(248, 251, 255, 1),
            )
        )
        elements.append(
            emit_text(
                blk.spec.title,
                blk.x0 + 2.54,
                blk.y0 + 2.54,
                det_uuid(f"blk_title:{sheet.key}:{b_idx}"),
                size=2.032,
                bold=True,
                color=(20, 60, 120, 1),
            )
        )
        elements.append(
            emit_text(
                blk.spec.subtitle,
                blk.x0 + 2.54,
                blk.y0 + 6.858,
                det_uuid(f"blk_sub:{sheet.key}:{b_idx}"),
                size=1.27,
                color=(80, 80, 80, 1),
            )
        )

        for it in blk.items:
            sym_sexpr, extras = emit_component_instance(it, sheet_path)
            elements.append(sym_sexpr)
            elements.extend(extras)

        if blk.pwr_flag_positions:
            elements.append(
                emit_text(
                    "ERC Power Source Flags:",
                    blk.x0 + 2.54,
                    blk.pwr_flag_positions[0][2] - 6.35,
                    det_uuid(f"pf_hdr:{sheet.key}:{b_idx}"),
                    size=1.143,
                    bold=True,
                    color=(100, 100, 100, 1),
                )
            )
            for net_name, px, py in blk.pwr_flag_positions:
                pwr_flag_counter[0] += 1
                elements.extend(
                    emit_pwr_flag_instance(net_name, pwr_flag_counter[0], px, py, sheet_path)
                )

    sch_text = (
        f"(kicad_sch\n"
        f"\t(version {KICAD_SCH_VERSION})\n"
        f'\t(generator "eeschema")\n'
        f'\t(generator_version "10.0")\n'
        f"\t(uuid {qstr(SHEET_FILE_UUIDS[sheet.key])})\n"
        f"\t(paper {qstr(sheet.paper)})\n"
        f"\t(title_block\n"
        f'\t\t(title "Key_N_Dock Rev A — {sheet.title}")\n'
        f'\t\t(date "2026-12-05")\n'
        f'\t\t(rev "Rev A (0.3)")\n'
        f'\t\t(company "Key_N_Dock")\n'
        f'\t\t(comment 1 "JLCPCB 4L Economic F.Cu PCBA (150 SMT + 20 DNP, 22 Ext = $66)")\n'
        f'\t\t(comment 2 "Sheet {sheet.page_num}/5 — {sheet.title}")\n'
        f"\t)\n"
        f"\t(lib_symbols\n"
        + "\n".join(lib_blocks)
        + "\n\t)\n"
        + "\n".join(elements)
        + "\n\t(embedded_fonts no)\n)\n"
    )

    stats = {
        "filename": sheet.filename,
        "paper": sheet.paper,
        "components": len(all_items),
        "used_mm": (round(max_used_x, 1), round(max_used_y, 1)),
        "paper_mm": (paper_w, paper_h),
    }
    return sch_text, stats


def build_root_sheet() -> str:
    """Build clean A3 root cover sheet referencing all 4 hierarchical sub-sheets."""
    elements: List[str] = []

    # Cover banner
    elements.append(
        emit_text(
            "KEY_N_DOCK REV A — 100.0 x 100.0 mm SNAP-APART DEV BOARD",
            25.40,
            17.78,
            det_uuid("root:title"),
            size=4.064,
            bold=True,
            color=(15, 55, 115, 1),
        )
    )
    elements.append(
        emit_text(
            "4-Layer JLC04161H-3313  |  Single-Sided F.Cu JLCPCB Economic PCBA (150 SMT + 20 DNP = 170 Parts, 43 LCSC, 22 Extended = $66.00)",
            25.40,
            26.67,
            det_uuid("root:subtitle"),
            size=1.778,
            color=(70, 70, 70, 1),
        )
    )

    # Top half container: Key Dev Half
    elements.append(
        emit_rect(
            25.40, 38.10, 393.70, 134.62,
            det_uuid("root:key_box"),
            width=0.508,
            stroke_color=(30, 90, 160, 1),
            fill_color=(244, 249, 255, 1),
        )
    )
    elements.append(
        emit_text(
            "PART A — KEY DEV HALF (Y = 0..53 mm)  |  1xAAA 3.28V + USB-C OVP  |  TRUSTED VAULT -> 1-WAY MOAT -> 0.00V IDLE COMMS",
            30.48, 41.91,
            det_uuid("root:key_box_lbl"),
            size=2.032, bold=True, color=(20, 70, 140, 1),
        )
    )

    # Snap-apart seam divider
    elements.append(
        emit_polyline(
            [(25.40, 144.78), (393.70, 144.78)],
            det_uuid("root:seam_line"),
            width=0.762,
            stroke_type="dash",
            stroke_color=(200, 35, 35, 1),
        )
    )
    elements.append(
        emit_text(
            "SNAP-APART MOUSE-BITE SEAM (Y = 53..55 mm)  —  ZERO ELECTRICAL CONNECTION BETWEEN KEY & DOCK  —  940 nm OPTICAL LINK ONLY",
            45.72, 138.43,
            det_uuid("root:seam_lbl"),
            size=1.778, bold=True, color=(200, 35, 35, 1),
        )
    )

    # Bottom half container: Dock Dev Half
    elements.append(
        emit_rect(
            25.40, 152.40, 215.90, 236.22,
            det_uuid("root:dock_box"),
            width=0.508,
            stroke_color=(30, 120, 70, 1),
            fill_color=(244, 253, 247, 1),
        )
    )
    elements.append(
        emit_text(
            "PART B — STANDALONE OPTICAL DOCK HALF (Y = 55..100 mm)",
            30.48, 156.21,
            det_uuid("root:dock_box_lbl"),
            size=2.032, bold=True, color=(20, 100, 55, 1),
        )
    )

    # Architecture & Security Invariants summary box (bottom-right, above title block)
    elements.append(
        emit_rect(
            226.06, 152.40, 393.70, 236.22,
            det_uuid("root:notes_box"),
            width=0.381,
            stroke_color=(120, 90, 30, 1),
            fill_color=(255, 252, 240, 1),
        )
    )
    notes_text = (
        "NON-NEGOTIABLE HARDWARE SECURITY INVARIANTS & 7 SCHEMATIC TRAPS:\n"
        "1. TPS22919 (U7, U8): QOD (Pin 5) tied to VOUT (Pin 6) -> 24R active 0.00V QOD.\n"
        "2. LM66100 (U5, U6): CE (Pin 3) tied to GND for automatic ideal-diode OR.\n"
        "3. MDBT50Q-1MV2 (U2): VDD (28) & VDDH (30) -> COMMS_3V3; zero Vault return trace.\n"
        "4. STM32L431 (U1): VBAT & VDDA -> VAULT_3V3; BOOT0 10k PD; VBACKUP_RTC -> U11 ONLY.\n"
        "5. RP2040 (U101): VREG_VOUT -> DVDD_1/2 (DOCK_1V1); 27R USB; BOOTSEL via 1k -> QSPI_SS_N.\n"
        "6. TLV3201 (U14, U105): IN+ = *_IR_ANA, IN- = *_IR_VREF (1.65V); U9 VCC = COMMS_3V3.\n"
        "7. USB-C 36V OVP: ETA7014S2G (U15/U106) FIRST (5.73V trip) -> SRV05-4 VDD post-OVP ONLY.\n"
        "8. Zero-Lithium Key (1xAAA only) | Physical Hall Interlock (U13+Q4) | PB10 Open-Drain (Q5)."
    )
    elements.append(
        emit_text(
            notes_text,
            231.14, 157.48,
            det_uuid("root:notes_txt"),
            size=1.42,
            color=(60, 45, 10, 1),
        )
    )

    # Hierarchical sheet symbol placements
    sheet_boxes: Dict[str, Tuple[float, float, float, float, Tuple[int, int, int, float]]] = {
        "key_power_ovp":    (35.56,  55.88, 104.14, 63.50, (232, 242, 255, 1)),
        "key_vault_optics": (154.94, 55.88, 104.14, 63.50, (232, 242, 255, 1)),
        "key_moat_comms":   (274.32, 55.88, 104.14, 63.50, (255, 238, 238, 1)),
        "dock_rp2040":      (35.56, 170.18, 165.10, 53.34, (232, 248, 238, 1)),
    }

    # Directional flow arrows on Key Half (Power -> Vault -> 1-Way Moat -> Comms)
    elements.append(emit_polyline([(139.70, 87.63), (154.94, 87.63)], det_uuid("root:arr1"), width=0.508, stroke_type="solid", stroke_color=(40, 100, 180, 1)))
    elements.append(emit_polyline([(259.08, 87.63), (274.32, 87.63)], det_uuid("root:arr2"), width=0.508, stroke_type="solid", stroke_color=(200, 40, 40, 1)))

    for s in SHEETS:
        sx, sy, sw, sh, fill_rgba = sheet_boxes[s.key]
        inst_uid = SHEET_INST_UUIDS[s.key]
        elements.append(
            f"\t(sheet\n"
            f"\t\t(at {fmt_num(sx)} {fmt_num(sy)})\n"
            f"\t\t(size {fmt_num(sw)} {fmt_num(sh)})\n"
            f"\t\t(exclude_from_sim no)\n"
            f"\t\t(in_bom yes)\n"
            f"\t\t(on_board yes)\n"
            f"\t\t(dnp no)\n"
            f"\t\t(stroke\n"
            f"\t\t\t(width 0.381)\n"
            f"\t\t\t(type solid)\n"
            f"\t\t)\n"
            f"\t\t(fill\n"
            f"\t\t\t(color {fill_rgba[0]} {fill_rgba[1]} {fill_rgba[2]} {fill_rgba[3]})\n"
            f"\t\t)\n"
            f"\t\t(uuid {qstr(inst_uid)})\n"
            f'\t\t(property "Sheetname" {qstr(s.title)}\n'
            f"\t\t\t(at {fmt_num(sx)} {fmt_num(sy - 1.27)} 0)\n"
            f"\t\t\t(show_name no)\n"
            f"\t\t\t(do_not_autoplace no)\n"
            f"\t\t\t(effects\n"
            f"\t\t\t\t(font\n"
            f"\t\t\t\t\t(size 2.032 2.032)\n"
            f"\t\t\t\t\t(bold yes)\n"
            f"\t\t\t\t)\n"
            f"\t\t\t\t(justify left bottom)\n"
            f"\t\t\t)\n"
            f"\t\t)\n"
            f'\t\t(property "Sheetfile" {qstr(s.filename)}\n'
            f"\t\t\t(at {fmt_num(sx)} {fmt_num(sy + sh + 1.27)} 0)\n"
            f"\t\t\t(show_name no)\n"
            f"\t\t\t(do_not_autoplace no)\n"
            f"\t\t\t(effects\n"
            f"\t\t\t\t(font\n"
            f"\t\t\t\t\t(size 1.524 1.524)\n"
            f"\t\t\t\t)\n"
            f"\t\t\t\t(justify left top)\n"
            f"\t\t\t)\n"
            f"\t\t)\n"
            f"\t\t(instances\n"
            f"\t\t\t(project {qstr(PROJECT_NAME)}\n"
            f"\t\t\t\t(path {qstr('/' + ROOT_UUID)}\n"
            f'\t\t\t\t\t(page "{s.page_num}")\n'
            f"\t\t\t\t)\n"
            f"\t\t\t)\n"
            f"\t\t)\n"
            f"\t)"
        )
        # Descriptive text inside each sheet box
        part_count = sum(len(b.refs) for b in s.blocks)
        blk_lines = [f"Page {s.page_num} ({s.paper}) — {part_count} components:"] + [
            f"  - {b.title}" for b in s.blocks
        ]
        elements.append(
            emit_text(
                "\n".join(blk_lines),
                sx + 2.54,
                sy + 3.81,
                det_uuid(f"root:box_desc:{s.key}"),
                size=1.27,
                color=(40, 40, 40, 1),
            )
        )

    return (
        f"(kicad_sch\n"
        f"\t(version {KICAD_SCH_VERSION})\n"
        f'\t(generator "eeschema")\n'
        f'\t(generator_version "10.0")\n'
        f"\t(uuid {qstr(ROOT_UUID)})\n"
        f'\t(paper "A3")\n'
        f"\t(title_block\n"
        f'\t\t(title "Key_N_Dock Rev A — 100x100mm Snap-Apart Dev Board")\n'
        f'\t\t(date "2026-12-05")\n'
        f'\t\t(rev "Rev A (0.3)")\n'
        f'\t\t(company "Key_N_Dock")\n'
        f'\t\t(comment 1 "JLCPCB 4L Economic F.Cu PCBA (150 SMT + 20 DNP, 22 Ext = $66)")\n'
        f'\t\t(comment 2 "Top: Key (STM32L431 + Moat + nRF52840) | Bot: Dock (RP2040)")\n'
        f"\t)\n"
        f"\t(lib_symbols\n"
        f"\t)\n"
        + "\n".join(elements)
        + "\n\t(sheet_instances\n"
        f'\t\t(path "/"\n'
        f'\t\t\t(page "1")\n'
        f"\t\t)\n"
        f"\t)\n"
        f"\t(embedded_fonts no)\n)\n"
    )


# =============================================================================
# 6. Project Config (.kicad_pro), Library Tables, and JLCPCB BOM Writer
# =============================================================================


def write_lib_tables() -> None:
    sym_table = (
        "(sym_lib_table\n"
        "  (version 7)\n"
        '  (lib (name "knd_lcsc")(type "KiCad")(uri "${KIPRJMOD}/lib/knd_lcsc.kicad_sym")(options "")(descr "Key_N_Dock Rev A Official LCSC + DNP Symbols"))\n'
        '  (lib (name "power")(type "KiCad")(uri "${KICAD10_SYMBOL_DIR}/power.kicad_sym")(options "")(descr "KiCad 10 Built-in Power Symbols (PWR_FLAG)"))\n'
        ")\n"
    )
    fp_table = (
        "(fp_lib_table\n"
        "  (version 7)\n"
        '  (lib (name "knd_lcsc")(type "KiCad")(uri "${KIPRJMOD}/lib/knd_lcsc.pretty")(options "")(descr "Key_N_Dock Rev A Official LCSC + DNP Footprints"))\n'
        ")\n"
    )
    (DEV_BOARD_DIR / "sym-lib-table").write_text(sym_table, encoding="utf-8")
    (DEV_BOARD_DIR / "fp-lib-table").write_text(fp_table, encoding="utf-8")


def build_kicad_pro() -> Dict[str, Any]:
    """Generate KiCad 10 key_n_dock_dev.kicad_pro with 4L JLC04161H-3313 net classes & ERC rules."""
    # Map every non-default net in spec.NET_TO_CLASS cleanly via netclass_patterns
    patterns: List[Dict[str, str]] = []
    for net_name, cls_name in sorted(spec.NET_TO_CLASS.items()):
        if cls_name != "SIGNAL":
            patterns.append({"netclass": cls_name, "pattern": net_name})

    # Standard KiCad 10 ERC 12x12 pin conflict matrix, with:
    # - row/col 6 (Unspecified) set to 0 (OK): factory EasyEDA/LCSC symbols mark IC/passive pins `unspecified`.
    # - (2, 8) / (8, 2) (Bidirectional <-> PowerOut) set to 0 (OK): factory EasyEDA RP2040 marks
    #   IOVDD/DVDD/GND power pins as `bidirectional` instead of `power_in`.
    # All real conflicts (Output-Output, PowerOut-PowerOut, Output-PowerOut, NoConnect) remain strict ERROR (2).
    pin_map = [
        [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2],
        [0, 2, 0, 1, 0, 0, 0, 0, 2, 2, 2, 2],
        [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2],
        [0, 1, 0, 0, 0, 0, 0, 1, 2, 1, 1, 2],
        [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2],
        [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2],
        [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2],
        [0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2],
        [0, 2, 0, 2, 0, 0, 0, 0, 2, 2, 2, 2],
        [0, 2, 0, 1, 0, 0, 0, 0, 2, 0, 0, 2],
        [0, 2, 1, 1, 0, 0, 0, 0, 2, 0, 0, 2],
        [2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2],
    ]

    sheets_meta = [[ROOT_UUID, "Root"]] + [
        [SHEET_INST_UUIDS[s.key], s.title] for s in SHEETS
    ]

    return {
        "board": {
            "3dviewports": [],
            "design_settings": {
                "defaults": {
                    "apply_defaults_to_fp_fields": False,
                    "apply_defaults_to_fp_shapes": False,
                    "apply_defaults_to_fp_text": False,
                    "board_outline_line_width": 0.1,
                    "copper_line_width": 0.2,
                    "copper_text_italic": False,
                    "copper_text_size_h": 1.5,
                    "copper_text_size_v": 1.5,
                    "copper_text_thickness": 0.3,
                    "copper_text_upright": False,
                    "courtyard_line_width": 0.05,
                    "dimension_precision": 4,
                    "dimension_units": 3,
                    "fab_line_width": 0.1,
                    "fab_text_italic": False,
                    "fab_text_size_h": 1.0,
                    "fab_text_size_v": 1.0,
                    "fab_text_thickness": 0.15,
                    "fab_text_upright": False,
                    "other_line_width": 0.1,
                    "other_text_italic": False,
                    "other_text_size_h": 1.0,
                    "other_text_size_v": 1.0,
                    "other_text_thickness": 0.15,
                    "other_text_upright": False,
                    "pads": {"drill": 0.8, "height": 1.5, "width": 1.5},
                    "silk_line_width": 0.15,
                    "silk_text_italic": False,
                    "silk_text_size_h": 1.0,
                    "silk_text_size_v": 1.0,
                    "silk_text_thickness": 0.15,
                    "silk_text_upright": False,
                    "zones": {"min_clearance": 0.2},
                },
                "diff_pair_dimensions": [],
                "drc_exclusions": [],
                "meta": {"version": 2},
                "rule_severities": {
                    "annular_width": "error",
                    "clearance": "error",
                    "connection_width": "warning",
                    "copper_edge_clearance": "error",
                    "copper_sliver": "warning",
                    "courtyards_overlap": "error",
                    "creepage": "error",
                    "diff_pair_gap_out_of_range": "error",
                    "diff_pair_uncoupled_length_too_long": "error",
                    "drill_out_of_range": "error",
                    "duplicate_footprints": "error",
                    "extra_footprint": "warning",
                    "footprint": "error",
                    "footprint_filters_mismatch": "ignore",
                    "footprint_symbol_mismatch": "warning",
                    "footprint_type_mismatch": "ignore",
                    "hole_clearance": "error",
                    "hole_near_hole": "error",
                    "hole_to_hole": "error",
                    "holes_co_located": "warning",
                    "invalid_outline": "error",
                    "isolated_copper": "warning",
                    "item_on_disabled_layer": "error",
                    "items_not_allowed": "error",
                    "length_out_of_range": "error",
                    "lib_footprint_issues": "warning",
                    "lib_footprint_mismatch": "warning",
                    "malformed_courtyard": "error",
                    "microvia_drill_out_of_range": "error",
                    "mirrored_text_on_front_layer": "warning",
                    "missing_courtyard": "ignore",
                    "missing_footprint": "error",
                    "net_conflict": "error",
                    "nonmirrored_text_on_back_layer": "warning",
                    "npth_inside_courtyard": "ignore",
                    "padstack": "warning",
                    "pth_inside_courtyard": "ignore",
                    "shorting_items": "error",
                    "silk_edge_clearance": "warning",
                    "silk_over_copper": "warning",
                    "silk_overlap": "warning",
                    "skew_out_of_range": "error",
                    "solder_mask_bridge": "warning",
                    "starved_thermal": "error",
                    "text_height": "warning",
                    "text_on_edge_cuts": "error",
                    "text_thickness": "warning",
                    "through_hole_pad_without_hole": "error",
                    "too_many_vias": "error",
                    "track_angle": "error",
                    "track_dangling": "warning",
                    "track_segment_length": "error",
                    "track_width": "error",
                    "tracks_crossing": "error",
                    "unconnected_items": "error",
                    "unresolved_variable": "error",
                    "via_dangling": "warning",
                    "zones_intersect": "error",
                },
                "rules": {
                    "max_error": 0.005,
                    "min_clearance": 0.127,
                    "min_connection": 0.0,
                    "min_copper_edge_clearance": 0.3,
                    "min_groove_width": 0.0,
                    "min_hole_clearance": 0.25,
                    "min_hole_to_hole": 0.25,
                    "min_microvia_diameter": 0.2,
                    "min_microvia_drill": 0.1,
                    "min_resolved_spokes": 1,
                    "min_silk_clearance": 0.0,
                    "min_text_height": 0.8,
                    "min_text_thickness": 0.15,
                    "min_through_hole_diameter": 0.3,
                    "min_track_width": 0.127,
                    "min_via_annular_width": 0.1,
                    "min_via_diameter": 0.45,
                    "solder_mask_to_copper_clearance": 0.0,
                    "use_height_for_length_calcs": True,
                },
                "track_widths": [0.0, 0.127, 0.15, 0.2, 0.25, 0.4, 0.5, 0.6],
                "via_dimensions": [
                    {"diameter": 0.0, "drill": 0.0},
                    {"diameter": 0.6, "drill": 0.3},
                    {"diameter": 0.45, "drill": 0.25},
                ],
                "zones_allow_external_fillets": False,
            },
            "layer_pairs": [],
            "layer_presets": [],
            "viewports": [],
        },
        "boards": [],
        "cvpcb": {"equivalence_files": []},
        "erc": {
            "erc_exclusions": [],
            "meta": {"version": 0},
            "pin_map": pin_map,
            "rule_severities": {
                "bus_definition_conflict": "error",
                "bus_entry_needed": "error",
                "bus_to_bus_conflict": "error",
                "bus_to_net_conflict": "error",
                "conflicting_netclasses": "error",
                "different_unit_footprint": "error",
                "different_unit_net": "error",
                "duplicate_reference": "error",
                "duplicate_sheet_names": "error",
                "endpoint_off_grid": "warning",
                "extra_units": "error",
                "footprint_filter": "ignore",
                "footprint_link_issues": "warning",
                "four_way_junction": "ignore",
                "global_label_dangling": "error",
                "hier_label_mismatch": "error",
                "label_dangling": "error",
                "label_multiple_wires": "warning",
                "lib_symbol_issues": "warning",
                "lib_symbol_mismatch": "warning",
                "missing_bidi_pin": "warning",
                "missing_input_pin": "warning",
                "missing_power_pin": "error",
                "missing_unit": "warning",
                "multiple_net_names": "warning",
                "net_not_bus_member": "warning",
                "no_connect_connected": "error",
                "no_connect_dangling": "error",
                "pin_not_connected": "error",
                # Factory easyeda2kicad 0603 resistors, 15pF caps, CR2032 holder & SRV05-4 ESD
                # symbols default their pins to `input` instead of `passive`; pin_not_connected,
                # power_pin_not_driven, wire_dangling, global_label_dangling & pin_to_pin stay ERROR.
                "pin_not_driven": "ignore",
                "pin_to_pin": "error",
                "power_pin_not_driven": "error",
                "same_local_global_label": "warning",
                "similar_label_and_power": "warning",
                "similar_labels": "ignore",
                "similar_power": "warning",
                "simulation_model_issue": "ignore",
                "single_global_label": "ignore",
                "unannotated": "error",
                "unconnected_wire_endpoint": "error",
                "undefined_netclass": "error",
                "unit_value_mismatch": "error",
                "unresolved_variable": "error",
                "wire_dangling": "error",
            },
        },
        "libraries": {"pinned_footprint_libs": [], "pinned_symbol_libs": []},
        "meta": {"filename": f"{PROJECT_NAME}.kicad_pro", "version": 3},
        "net_settings": {
            "classes": [
                {
                    "bus_width": 12,
                    "clearance": 0.15,
                    "diff_pair_gap": 0.15,
                    "diff_pair_via_gap": 0.25,
                    "diff_pair_width": 0.15,
                    "line_style": 0,
                    "microvia_diameter": 0.3,
                    "microvia_drill": 0.1,
                    "name": "Default",
                    "pcb_color": "rgba(0, 0, 0, 0.000)",
                    "priority": 2147483647,
                    "schematic_color": "rgba(0, 0, 0, 0.000)",
                    "track_width": 0.15,
                    "tuning_profile": "",
                    "via_diameter": 0.6,
                    "via_drill": 0.3,
                    "wire_width": 6,
                },
                {
                    "bus_width": 12,
                    "clearance": 0.15,
                    "diff_pair_gap": 0.15,
                    "diff_pair_via_gap": 0.25,
                    "diff_pair_width": 0.127,
                    "line_style": 0,
                    "microvia_diameter": 0.3,
                    "microvia_drill": 0.1,
                    "name": "USB_DIFF_90",
                    "pcb_color": "rgb(0, 180, 0)",
                    "priority": 0,
                    "schematic_color": "rgba(0, 0, 0, 0.000)",
                    "track_width": 0.127,
                    "tuning_profile": "",
                    "via_diameter": 0.6,
                    "via_drill": 0.3,
                    "wire_width": 6,
                },
                {
                    "bus_width": 12,
                    "clearance": 0.2,
                    "diff_pair_gap": 0.25,
                    "diff_pair_via_gap": 0.25,
                    "diff_pair_width": 0.2,
                    "line_style": 0,
                    "microvia_diameter": 0.3,
                    "microvia_drill": 0.1,
                    "name": "BOOST_SW",
                    "pcb_color": "rgb(255, 128, 0)",
                    "priority": 1,
                    "schematic_color": "rgba(0, 0, 0, 0.000)",
                    "track_width": 0.5,
                    "tuning_profile": "",
                    "via_diameter": 0.6,
                    "via_drill": 0.3,
                    "wire_width": 6,
                },
                {
                    "bus_width": 12,
                    "clearance": 0.2,
                    "diff_pair_gap": 0.25,
                    "diff_pair_via_gap": 0.25,
                    "diff_pair_width": 0.2,
                    "line_style": 0,
                    "microvia_diameter": 0.3,
                    "microvia_drill": 0.1,
                    "name": "XTAL_12M",
                    "pcb_color": "rgb(180, 0, 220)",
                    "priority": 2,
                    "schematic_color": "rgba(0, 0, 0, 0.000)",
                    "track_width": 0.2,
                    "tuning_profile": "",
                    "via_diameter": 0.6,
                    "via_drill": 0.3,
                    "wire_width": 6,
                },
                {
                    "bus_width": 12,
                    "clearance": 0.2,
                    "diff_pair_gap": 0.25,
                    "diff_pair_via_gap": 0.25,
                    "diff_pair_width": 0.2,
                    "line_style": 0,
                    "microvia_diameter": 0.3,
                    "microvia_drill": 0.1,
                    "name": "POWER",
                    "pcb_color": "rgb(220, 40, 40)",
                    "priority": 3,
                    "schematic_color": "rgba(0, 0, 0, 0.000)",
                    "track_width": 0.4,
                    "tuning_profile": "",
                    "via_diameter": 0.6,
                    "via_drill": 0.3,
                    "wire_width": 6,
                },
            ],
            "meta": {"version": 5},
            "net_colors": {
                "VAULT_3V3": "rgb(220, 40, 40)",
                "COMMS_3V3": "rgb(255, 140, 0)",
                "DOCK_3V3": "rgb(0, 150, 80)",
                "DOCK_1V1": "rgb(160, 60, 220)",
                "GND": "rgb(100, 100, 100)",
                "DOCK_GND": "rgb(60, 110, 90)",
            },
            "netclass_assignments": None,
            "netclass_patterns": patterns,
        },
        "pcbnew": {"last_paths": {}, "page_layout_descr_file": ""},
        "schematic": {
            "annotate_start_num": 0,
            "connection_grid_size": 50.0,
            "drawing": {
                "default_line_thickness": 6.0,
                "default_text_size": 50.0,
                "intersheets_ref_show": False,
                "junction_size_choice": 3,
                "label_size_ratio": 0.375,
                "overbar_offset_ratio": 1.23,
                "pin_symbol_size": 25.0,
                "text_offset_ratio": 0.15,
            },
            "legacy_lib_dir": "",
            "legacy_lib_list": [],
            "meta": {"version": 1},
            "net_format_name": "",
            "page_layout_descr_file": "",
            "plot_directory": "./",
        },
        "sheets": sheets_meta,
        "text_variables": {},
    }


def write_jlcpcb_bom(bom_path: Path) -> Dict[str, Any]:
    """Write hardware/dev_board/dev_bom_jlc.csv with exact JLCPCB headers for all 150 F.Cu SMT parts."""
    smt = [c for c in spec.COMPONENTS if not c.dnp and c.lcsc != "DNP"]
    # Preserve deterministic order of first appearance grouped by (value, footprint, lcsc)
    groups: Dict[Tuple[str, str, str], List[str]] = {}
    for c in smt:
        key = (c.value, c.footprint, c.lcsc)
        groups.setdefault(key, []).append(c.ref)

    with bom_path.open("w", encoding="utf-8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (comment, fp, lcsc), refs in groups.items():
            writer.writerow([comment, ", ".join(refs), fp, lcsc])

    unique_lcsc = {c.lcsc for c in smt}
    ext_lcsc = {c.lcsc for c in smt if c.tier == "Extended"}
    return {
        "rows": len(groups),
        "smt_parts": len(smt),
        "unique_lcsc": len(unique_lcsc),
        "unique_extended": len(ext_lcsc),
        "extended_fee_usd": len(ext_lcsc) * 3.0,
    }


# =============================================================================
# 7. Main Entrypoint
# =============================================================================


def main() -> int:
    # 1. Verify spec self-test first
    ok, errs = spec.run_self_test()
    if not ok:
        print("ERROR: dev_board_netlist_spec self-test failed:", file=sys.stderr)
        for e in errs:
            print(f"  - {e}", file=sys.stderr)
        return 1

    # 2. Verify exact 170-part partition across the 4 sub-sheets
    placed_refs: List[str] = [
        ref
        for s in SHEETS
        for b in s.blocks
        for ref in b.refs
    ]
    if len(placed_refs) != len(set(placed_refs)):
        dups = sorted({r for r in placed_refs if placed_refs.count(r) > 1})
        raise RuntimeError(f"Duplicate component(s) across sheets: {dups}")
    expected_refs = set(spec.COMPONENTS_BY_REF.keys())
    actual_refs = set(placed_refs)
    if actual_refs != expected_refs:
        raise RuntimeError(
            f"Sheet partition mismatch! missing={sorted(expected_refs - actual_refs)} "
            f"extra={sorted(actual_refs - expected_refs)}"
        )

    # 3. Load official factory symbols from knd_lcsc.kicad_sym
    sym_defs = load_library_symbols(SYM_LIB_PATH)
    print(f"Loaded {len(sym_defs)} symbols from {SYM_LIB_PATH.relative_to(DEV_BOARD_DIR.parent.parent)}")

    # 4. Write sym-lib-table, fp-lib-table, and key_n_dock_dev.kicad_pro
    write_lib_tables()
    pro_path = DEV_BOARD_DIR / f"{PROJECT_NAME}.kicad_pro"
    pro_path.write_text(json.dumps(build_kicad_pro(), indent=2) + "\n", encoding="utf-8")

    # 5. Generate root sheet & 4 hierarchical sub-sheets
    root_path = DEV_BOARD_DIR / f"{PROJECT_NAME}.kicad_sch"
    root_path.write_text(build_root_sheet(), encoding="utf-8")

    pwr_flag_counter = [0]
    sheet_stats = []
    for s in SHEETS:
        sch_text, stats = build_sub_sheet(s, sym_defs, pwr_flag_counter)
        (DEV_BOARD_DIR / s.filename).write_text(sch_text, encoding="utf-8")
        sheet_stats.append(stats)

    # 6. Update dev_bom_jlc.csv
    bom_stats = write_jlcpcb_bom(DEV_BOARD_DIR / "dev_bom_jlc.csv")

    print("=== Key_N_Dock Rev A KiCad 10 Schematic Generation Complete ===")
    print(f"  Project  : {pro_path.name} + sym-lib-table + fp-lib-table")
    print(f"  Root     : {root_path.name} (A3, 4 hierarchical sheets)")
    for st in sheet_stats:
        print(
            f"  Subsheet : {st['filename']:28s} ({st['paper']}, {st['components']:2d} parts, "
            f"used {st['used_mm'][0]:.1f}x{st['used_mm'][1]:.1f} / {st['paper_mm'][0]:.0f}x{st['paper_mm'][1]:.0f} mm)"
        )
    print(f"  PWR_FLAG : {pwr_flag_counter[0]} ERC power source flags placed")
    print(
        f"  BOM CSV  : dev_bom_jlc.csv ({bom_stats['rows']} rows, {bom_stats['smt_parts']} F.Cu SMT parts, "
        f"{bom_stats['unique_lcsc']} unique LCSC, {bom_stats['unique_extended']} Extended = ${bom_stats['extended_fee_usd']:.2f})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
