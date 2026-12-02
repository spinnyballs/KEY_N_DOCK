#!/usr/bin/env python3
"""
Generates rough, dimensionally accurate KiCad 8 (.kicad_pcb) layouts,
JLCPCB-ready BOM/CPL CSVs, realistic SVG/HTML PCB layout previews, and
headless-Chrome PNG + landscape A4 PDF exports for Key_N_Dock Rev 0.3:
  - Pocket Key PCB: 22.5 x 52.0 mm main board (+ 8.5 mm split left-edge
    snap-off 2.54 mm SWD debug tabs at X=-8.5..0.0), 4L JLC04101H-3313, ENIG,
    100% single-sided soldering on B.Cu (JLCPCB Economic SMT + hand-reflow U2
    MDBT50Q-1MV2 with 138C Sn42/Bi58 paste; flat empty F.Cu with bare ENIG
    OLED_FPC pads only).
  - Optical Dock PCB: 62.0 x 40.0 mm, 4L, ENIG, 100% Economic 1-side SMT on F.Cu.

Includes an automated 2D courtyard & board-region collision checker covering
the main board AND both breakaway SWD tabs (0 overlaps).
"""

from __future__ import annotations

import csv
import shutil
import subprocess
import tempfile
import uuid
from dataclasses import dataclass, field
from pathlib import Path

REPO = Path(r"c:\Users\spinn\Desktop\Key_N_Dock")
HW_DIR = REPO / "hardware"
KEY_DIR = HW_DIR / "key_pcb"
DOCK_DIR = HW_DIR / "dock_pcb"
OUT_HTML = Path(__file__).resolve().parent / "pcb_preview.html"
OUT_PNG = HW_DIR / "pcb_layout_preview.png"
OUT_PDF = HW_DIR / "pcb_layout_preview.pdf"


@dataclass
class Pad:
    num: str
    x: float  # relative to component center (mm)
    y: float
    w: float
    h: float
    shape: str = "rect"
    pad_type: str = "smd"  # "smd", "thru_hole", "np_thru_hole"
    drill: float = 0.0
    paste: bool = True


@dataclass
class Comp:
    ref: str
    val: str
    lcsc: str
    pkg: str
    x: float       # board mm (origin top-left of main board)
    y: float
    w: float       # body/courtyard X size (mm, after rotation)
    h: float       # body/courtyard Y size (mm, after rotation)
    layer: str     # "F.Cu" or "B.Cu"
    rot: float = 0.0
    dnp: bool = False
    kind: str = "ic"  # ic, lqfp48, qfn56, module, oled, oled_fpc, batt_pad, swd_th, usbc, switch, ir, cap, res, ind, led, batt, xtal, pads4
    note: str = ""
    through_hole: bool = False
    board_only: bool = False
    pin_labels: list[str] = field(default_factory=list)
    pads: list[Pad] = field(default_factory=list)


def make_pads(c: Comp) -> list[Pad]:
    """Generate realistic SMD / TH / bare-copper pad geometry for KiCad + SVG preview."""
    if c.pads:
        return c.pads
    pads: list[Pad] = []
    if c.kind in ("cap", "res", "led", "ind"):
        if c.w >= c.h:
            dx = c.w * 0.38
            pw, ph = max(0.32, c.w * 0.30), max(0.42, c.h * 0.92)
            pads = [Pad("1", -dx, 0, pw, ph), Pad("2", dx, 0, pw, ph)]
        else:
            dy = c.h * 0.38
            pw, ph = max(0.42, c.w * 0.92), max(0.32, c.h * 0.30)
            pads = [Pad("1", 0, -dy, pw, ph), Pad("2", 0, dy, pw, ph)]
    elif c.kind == "lqfp48":
        for i in range(12):
            off = -2.75 + i * 0.5
            pads.append(Pad(str(i + 1), -4.15, off, 1.1, 0.28))
            pads.append(Pad(str(13 + i), off, 4.15, 0.28, 1.1))
            pads.append(Pad(str(25 + i), 4.15, -off, 1.1, 0.28))
            pads.append(Pad(str(37 + i), -off, -4.15, 0.28, 1.1))
    elif c.kind == "qfn56":
        for i in range(14):
            off = -2.6 + i * 0.4
            pads.append(Pad(str(i + 1), -3.55, off, 0.75, 0.22))
            pads.append(Pad(str(15 + i), off, 3.55, 0.22, 0.75))
            pads.append(Pad(str(29 + i), 3.55, -off, 0.75, 0.22))
            pads.append(Pad(str(43 + i), -off, -3.55, 0.22, 0.75))
        pads.append(Pad("57", 0, 0, 3.2, 3.2))
    elif c.kind == "module":
        # MDBT50Q-1MV2 perimeter LGA pads strictly below the 3.8 mm top RF keep-out
        for i in range(12):
            yy = -3.4 + i * 0.95
            pads.append(Pad(str(i + 1), -4.6, yy, 0.85, 0.45))
            pads.append(Pad(str(20 + i), 4.6, yy, 0.85, 0.45))
        for i in range(8):
            xx = -3.5 + i * 1.0
            pads.append(Pad(str(35 + i), xx, 7.1, 0.45, 0.85))
    elif c.kind == "usbc":
        if c.h > c.w:  # vertical along left edge (Key)
            for i in range(8):
                yy = -2.8 + i * 0.8
                pads.append(Pad(f"A{i+1}", 2.8, yy, 1.1, 0.35))
            for sy in (-4.1, 4.1):
                pads.append(Pad("S1", -1.5, sy, 1.6, 0.9))
                pads.append(Pad("S2", 2.0, sy, 1.6, 0.9))
        else:  # horizontal along rear edge (Dock)
            for i in range(8):
                xx = -2.8 + i * 0.8
                pads.append(Pad(f"A{i+1}", xx, 2.8, 0.35, 1.1))
            for sx in (-4.1, 4.1):
                pads.append(Pad("S1", sx, -1.5, 0.9, 1.6))
                pads.append(Pad("S2", sx, 2.0, 0.9, 1.6))
    elif c.kind == "switch":
        pads = [
            Pad("1", -1.2, -1.4, 0.9, 0.7),
            Pad("2", -1.2, 1.4, 0.9, 0.7),
            Pad("G1", 0.6, -1.5, 1.2, 0.6),
            Pad("G2", 0.6, 1.5, 1.2, 0.6),
        ]
    elif c.kind == "sot23_3":
        pads = [Pad("1", -0.95, -0.95, 0.6, 0.7), Pad("2", 0.95, -0.95, 0.6, 0.7), Pad("3", 0.0, 0.95, 0.6, 0.7)]
    elif c.kind == "sc70_6":
        for i in range(3):
            xx = -0.65 + i * 0.65
            pads.append(Pad(str(i + 1), xx, -0.9, 0.38, 0.65))
            pads.append(Pad(str(6 - i), xx, 0.9, 0.38, 0.65))
    elif c.kind == "wson6":
        for i in range(3):
            yy = -0.65 + i * 0.65
            pads.append(Pad(str(i + 1), -0.9, yy, 0.6, 0.32))
            pads.append(Pad(str(6 - i), 0.9, yy, 0.6, 0.32))
        pads.append(Pad("7", 0, 0, 0.7, 1.4))
    elif c.kind == "qfn10":
        for i in range(4):
            yy = -0.6 + i * 0.4
            pads.append(Pad(str(i + 1), -0.85, yy, 0.45, 0.22))
            pads.append(Pad(str(9 - i), 0.85, yy, 0.45, 0.22))
        pads.append(Pad("5", 0, 0.95, 0.24, 0.45))
        pads.append(Pad("10", 0, -0.95, 0.24, 0.45))
    elif c.kind == "udfn8":
        for i in range(4):
            yy = -0.75 + i * 0.5
            pads.append(Pad(str(i + 1), -0.95, yy, 0.55, 0.25))
            pads.append(Pad(str(8 - i), 0.95, yy, 0.55, 0.25))
        pads.append(Pad("9", 0, 0, 0.8, 1.5))
    elif c.kind == "soic8":
        for i in range(4):
            yy = -1.9 + i * 1.27
            pads.append(Pad(str(i + 1), -c.w * 0.44, yy, 1.2, 0.6))
            pads.append(Pad(str(8 - i), c.w * 0.44, yy, 1.2, 0.6))
    elif c.kind == "rtc":
        for i in range(4):
            xx = -1.05 + i * 0.7
            pads.append(Pad(str(i + 1), xx, -0.65, 0.4, 0.55))
            pads.append(Pad(str(8 - i), xx, 0.65, 0.4, 0.55))
    elif c.kind == "swd_th":
        # 1x5 vertical 2.54 mm standard through-hole debug header
        for i in range(5):
            yy = -5.08 + i * 2.54
            shape = "rect" if i == 0 else "oval"
            pads.append(Pad(str(i + 1), 0.0, yy, 1.60, 1.40, shape=shape, pad_type="thru_hole", drill=0.95, paste=False))
    elif c.kind == "oled_fpc":
        # 14 flat bare-copper ENIG direct-solder pads on 0.70 mm pitch (F.Cu, no paste)
        for i in range(14):
            xx = -4.55 + i * 0.70
            pads.append(Pad(str(i + 1), xx, 0.0, 0.42, 2.50, shape="rect", pad_type="smd", paste=False))
    elif c.kind == "batt_pad":
        # Stout 3.0 x 2.5 mm bare ENIG solder pad on B.Cu for rear AAA battery tray
        pads = [Pad("1", 0.0, 0.0, c.w, c.h, shape="rect", pad_type="smd", paste=False)]
    elif c.kind == "pads4":
        # 1x4 horizontal 2.54 mm header (Dock front OLED cable)
        for i in range(4):
            xx = -3.81 + i * 2.54
            shape = "rect" if i == 0 else "oval"
            pads.append(Pad(str(i + 1), xx, 0.0, 1.65, 1.65, shape=shape, pad_type="thru_hole", drill=1.00, paste=False))
    elif c.kind == "ir":
        pads = [Pad("1", -c.w * 0.35, 0, 0.8, 1.2), Pad("2", c.w * 0.35, 0, 0.8, 1.2)]
    elif c.kind == "sd":
        for i in range(8):
            xx = -3.85 + i * 1.1
            pads.append(Pad(str(i + 1), xx, c.h * 0.44, 0.65, 1.4))
        for sx in (-5.3, 5.3):
            for sy in (-4.8, 4.8):
                pads.append(Pad("SH", sx, sy, 1.2, 1.6))
    elif c.kind == "batt":
        pads = [Pad("+", -9.8, 0, 2.8, 3.8), Pad("+", 9.8, 0, 2.8, 3.8), Pad("-", 0, 0, 6.0, 6.0, shape="circle")]
    elif c.kind == "xtal":
        for sx in (-1.1, 1.1):
            for sy in (-0.8, 0.8):
                pads.append(Pad("1", sx, sy, 0.9, 0.7))
    elif c.kind == "oled":
        pads = []  # mechanical bare glass outline on F.Cu
    else:
        pads = [Pad("1", -c.w * 0.35, 0, 0.6, 0.6), Pad("2", c.w * 0.35, 0, 0.6, 0.6)]
    return pads


def build_key_outline() -> list[tuple[float, float]]:
    """Closed 20-vertex Edge.Cuts polygon for 22.5x52.0 mm Key PCB + split left-edge SWD tabs."""
    return [
        (0.0, 0.0),
        (22.5, 0.0),
        (22.5, 52.0),
        (0.0, 52.0),
        (0.0, 28.5),    # bottom of Bridge #2 (Vault SWD)
        (-2.0, 28.5),
        (-2.0, 31.5),   # inner edge of Lower Tab
        (-8.5, 31.5),   # bottom-left of Lower Tab
        (-8.5, 19.5),   # top-left of Lower Tab (south edge of moat separation slot)
        (-2.0, 19.5),
        (-2.0, 22.5),   # top of Bridge #2
        (0.0, 22.5),
        (0.0, 13.5),    # main left edge across 3.0mm moat up to bottom of Bridge #1
        (-2.0, 13.5),
        (-2.0, 16.5),   # bottom edge of Upper Tab (north edge of moat separation slot)
        (-8.5, 16.5),
        (-8.5, 4.5),    # top-left of Upper Tab (below 3.8mm BLE RF keepout)
        (-2.0, 4.5),
        (-2.0, 7.5),    # top of Bridge #1 (Comms SWD)
        (0.0, 7.5),
    ]


def build_key_mousebites() -> list[tuple[str, float, list[float], float]]:
    """5x 0.50 mm NPTH mouse-bite drills on 1.00 mm pitch along X=0.0 for each SWD bridge."""
    return [
        ("MB_COMMS", 0.0, [8.5, 9.5, 10.5, 11.5, 12.5], 0.50),
        ("MB_VAULT", 0.0, [23.5, 24.5, 25.5, 26.5, 27.5], 0.50),
    ]


def build_key_components() -> list[Comp]:
    # Key PCB Rev 0.3: 22.5 x 52.0 mm main board + split left-edge snap-off SWD tabs (X=-8.5..0.0)
    # 100% single-sided soldering on B.Cu; flat empty F.Cu (0 SMT parts) for safe hot-plate reflow!
    comps = [
        # --- TOP LAYER (F.Cu): 0 SMT Parts! Bare OLED glass outline + flat bare-Cu ENIG FPC pads only ---
        Comp("DISP1", "OLED-096-128x64", "DNP", "OLED_096_BareGlass", 11.25, 31.80, 19.26, 26.70, "F.Cu", 0,
             dnp=True, board_only=True, kind="oled", note="Portrait 0.96in bare OLED glass (Y=18.45..45.15)"),
        Comp("OLED_FPC", "FPC_14P_0.7mm", "DNP", "OLED_FPC_14P_0.7mm_ENIG", 11.25, 48.15, 10.20, 2.70, "F.Cu", 0,
             dnp=True, board_only=True, kind="oled_fpc", note="Flat bare-Cu ENIG direct-solder OLED FPC strip (0 SMT)"),

        # --- SPLIT LEFT-EDGE SNAP-OFF 2.54 mm SWD DEBUG TABS (X=-8.5..-2.0, DNP Through-Hole) ---
        Comp("J_SWD_COMMS", "SWD_COMMS_1x5", "DNP", "PinHeader_1x5_P2.54mm", -4.60, 10.50, 2.54, 11.60, "B.Cu", 0,
             dnp=True, through_hole=True, kind="swd_th",
             pin_labels=["3V3", "DIO", "CLK", "RST", "GND"],
             note="Upper snap-off Comms SWD tab (north of moat, Bridge #1)"),
        Comp("J_SWD_VAULT", "SWD_VAULT_1x5", "DNP", "PinHeader_1x5_P2.54mm", -4.60, 25.50, 2.54, 11.60, "B.Cu", 0,
             dnp=True, through_hole=True, kind="swd_th",
             pin_labels=["3V3", "DIO", "CLK", "NRST", "GND"],
             note="Lower snap-off Vault SWD tab (south of moat, Bridge #2)"),

        # --- BOTTOM LAYER (B.Cu): 100% Single-Sided Soldering (JLCPCB Economic SMT + Hand-Reflow U2) ---
        # U2 MDBT50Q-1MV2 moved to B.Cu at (11.25, 7.75); top 3.8 mm (Y=0..3.8) stays all-layer RF keep-out
        Comp("U2", "MDBT50Q-1MV2", "DNP", "Raytac_MDBT50Q", 11.25, 7.75, 10.5, 15.5, "B.Cu", 0,
             dnp=True, kind="module", note="BLE5+USB module hand-reflow on B.Cu (138C Sn42/Bi58)"),

        # Comms passives relocated cleanly into the 6.0 mm corridors flanking U2 (strictly north of Y=15.5 moat)
        # Left corridor (X=0.0..6.0, centered at X=3.8 for 3.0mm mouse-bite clearance & 1.4mm U2 clearance)
        Comp("C1", "10uF", "C19702", "C_0603", 3.8, 5.8, 1.6, 0.8, "B.Cu", 0, kind="cap"),
        Comp("C2", "1uF", "C52923", "C_0402", 3.8, 8.8, 1.0, 0.5, "B.Cu", 0, kind="cap"),
        Comp("C3", "100nF", "C1525", "C_0402", 3.8, 11.8, 1.0, 0.5, "B.Cu", 0, kind="cap"),
        # Right corridor (X=16.5..22.5, centered at X=19.3)
        Comp("LED2", "KT-0603R", "C2286", "LED_0603", 19.3, 6.2, 1.6, 0.8, "B.Cu", 0, kind="led", note="Comms LED"),
        Comp("R2", "1k", "C11702", "R_0402", 19.3, 9.2, 1.0, 0.5, "B.Cu", 0, kind="res"),
        Comp("R1", "100k", "C25741", "R_0402", 19.3, 12.2, 1.0, 0.5, "B.Cu", 0, kind="res"),

        # 3.0 mm Isolation Moat (Y = 15.5..18.5 mm — clean physical barrier row!)
        Comp("U7", "TPS22919DCKR", "C2149796", "SC70-6", 3.0, 17.0, 2.0, 2.0, "B.Cu", 0, kind="sc70_6", note="COMMS_3V3 QOD"),
        Comp("U8", "TPS22919DCKR", "C2149796", "SC70-6", 6.5, 17.0, 2.0, 2.0, "B.Cu", 0, kind="sc70_6", note="COMMS_VBUS QOD"),
        Comp("U10", "TS3USB221ERSER", "C129313", "UQFN-10", 10.2, 17.0, 2.0, 1.6, "B.Cu", 0, kind="qfn10", note="USB D+/D- mux"),
        Comp("U9", "SN74LVC1G125", "C7598677", "DFN-6", 13.5, 17.0, 1.5, 1.0, "B.Cu", 0, kind="wson6", note="1-Way Ioff diode"),
        Comp("Q3", "BSS138", "C7420339", "SOT-23-3", 17.5, 17.0, 2.9, 2.2, "B.Cu", 0, kind="sot23_3", note="USB_EN inv"),

        # Stout ENIG Rear AAA Battery Solder Pad (+) — strictly south of moat, right at L1/U3 boost input
        Comp("PAD_BATT+", "BATT+", "DNP", "SolderPad_3.0x2.5mm_ENIG", 2.8, 20.1, 3.0, 2.5, "B.Cu", 0,
             dnp=True, board_only=True, kind="batt_pad", note="AAA Positive ENIG solder pad"),

        # Left Power Tree Strip (AAA Boost + Ideal-Diode OR + USB LDO)
        Comp("L1", "2.2uH", "C42455341", "L_1008", 2.4, 23.0, 2.5, 2.0, "B.Cu", 0, kind="ind"),
        Comp("U3", "TPS61099DRVR", "C2842395", "WSON-6_2x2", 2.4, 25.8, 2.0, 2.0, "B.Cu", 0, kind="wson6", note="AAA 3.28V boost"),
        Comp("U5", "LM66100DCKR", "C2869734", "SC70-6", 2.4, 28.6, 2.0, 2.0, "B.Cu", 0, kind="sc70_6", note="Ideal Diode #1"),
        Comp("U6", "LM66100DCKR", "C2869734", "SC70-6", 2.4, 31.4, 2.0, 2.0, "B.Cu", 0, kind="sc70_6", note="Ideal Diode #2"),
        Comp("U4", "XC6206P332MR", "C5446", "SOT-23-3", 2.6, 34.8, 2.9, 2.2, "B.Cu", 0, kind="sot23_3", note="USB 3.3V Basic LDO"),

        # Hold-Up 4x 22uF Basic MLCC Bank + Boost bulk cap
        Comp("C4", "10uF", "C19702", "C_0603", 6.0, 20.4, 1.6, 0.8, "B.Cu", 0, kind="cap"),
        Comp("C5", "22uF", "C45783", "C_0805", 5.8, 22.8, 2.0, 1.25, "B.Cu", 0, kind="cap"),
        Comp("C6", "22uF", "C45783", "C_0805", 5.8, 24.8, 2.0, 1.25, "B.Cu", 0, kind="cap"),
        Comp("C7", "22uF", "C45783", "C_0805", 5.8, 26.8, 2.0, 1.25, "B.Cu", 0, kind="cap"),
        Comp("C8", "22uF", "C45783", "C_0805", 5.8, 28.8, 2.0, 1.25, "B.Cu", 0, kind="cap"),

        # Vault Core: STM32L431CCT6 (LQFP-48, 9.0x9.0mm pad outer envelope)
        Comp("U1", "STM32L431CCT6", "C486681", "LQFP-48_7x7", 12.6, 25.2, 9.0, 9.0, "B.Cu", 0, kind="lqfp48", note="Trusted Vault MCU"),

        # Right-Edge 3x IP67 Tactile Switches (8.0 mm pitch)
        Comp("SW1", "EVQP7C01P", "C388883", "SW_EVQP7", 20.5, 22.0, 3.5, 3.55, "B.Cu", 0, kind="switch", note="UP"),
        Comp("SW2", "EVQP7C01P", "C388883", "SW_EVQP7", 20.5, 30.0, 3.5, 3.55, "B.Cu", 0, kind="switch", note="SELECT"),
        Comp("SW3", "EVQP7C01P", "C388883", "SW_EVQP7", 20.5, 38.0, 3.5, 3.55, "B.Cu", 0, kind="switch", note="DOWN"),

        # Vault Status LED + decoupling + feedback resistors
        Comp("LED1", "KT-0603R", "C2286", "LED_0603", 10.2, 19.5, 1.6, 0.8, "B.Cu", 0, kind="led", note="Vault LED"),
        Comp("R3", "1k", "C11702", "R_0402", 13.2, 19.5, 1.0, 0.5, "B.Cu", 0, kind="res"),
        Comp("R4", "100k", "C25741", "R_0402", 5.8, 31.2, 1.0, 0.5, "B.Cu", 0, kind="res"),
        Comp("R5", "100k", "C25741", "R_0402", 5.8, 32.4, 1.0, 0.5, "B.Cu", 0, kind="res"),
        Comp("R6", "100k", "C25741", "R_0402", 5.8, 33.6, 1.0, 0.5, "B.Cu", 0, kind="res"),
        Comp("R7", "10k", "C25744", "R_0402", 5.8, 34.8, 1.0, 0.5, "B.Cu", 0, kind="res"),
        Comp("R8", "100k", "C25741", "R_0402", 5.8, 36.0, 1.0, 0.5, "B.Cu", 0, kind="res"),

        # RTC (RV-3028-C7) + 4x 22uF VBACKUP Bank + Populated Secure Element (ATECC608B)
        Comp("U11", "RV-3028-C7", "C3019759", "SMD3215-8P", 9.6, 32.2, 3.2, 1.6, "B.Cu", 0, kind="rtc", note="1ppm 45nA RTC"),
        Comp("U12", "ATECC608B", "C17561150", "UDFN-8", 13.8, 32.4, 2.0, 3.0, "B.Cu", 0, kind="udfn8", note="HW Secure Elem"),
        Comp("C9", "22uF", "C45783", "C_0805", 9.0, 36.0, 2.0, 1.25, "B.Cu", 0, kind="cap"),
        Comp("C10", "22uF", "C45783", "C_0805", 11.6, 36.0, 2.0, 1.25, "B.Cu", 0, kind="cap"),
        Comp("C11", "22uF", "C45783", "C_0805", 14.2, 36.0, 2.0, 1.25, "B.Cu", 0, kind="cap"),
        Comp("C12", "22uF", "C45783", "C_0805", 16.8, 36.0, 2.0, 1.25, "B.Cu", 0, kind="cap"),

        # Switch debounce & STM32 bypass 0402s
        Comp("C13", "100nF", "C1525", "C_0402", 18.0, 24.8, 1.0, 0.5, "B.Cu", 0, kind="cap"),
        Comp("C14", "100nF", "C1525", "C_0402", 18.0, 26.2, 1.0, 0.5, "B.Cu", 0, kind="cap"),
        Comp("C15", "100nF", "C1525", "C_0402", 18.0, 27.6, 1.0, 0.5, "B.Cu", 0, kind="cap"),
        Comp("R9", "10k", "C25744", "R_0402", 16.8, 31.8, 1.0, 0.5, "B.Cu", 0, kind="res"),
        Comp("R10", "10k", "C25744", "R_0402", 16.8, 33.0, 1.0, 0.5, "B.Cu", 0, kind="res"),

        # Lower-Left USB-C 16-Pin Receptacle + IR Gating Stage (J_OLED ZIF removed!)
        Comp("J1", "TYPE-C-31-M-12", "C165948", "USB_C_16P", 3.7, 42.2, 7.35, 8.94, "B.Cu", 90, kind="usbc", note="Left lower USB-C"),
        Comp("R11", "5.1k", "C25905", "R_0402", 8.6, 39.2, 1.0, 0.5, "B.Cu", 0, kind="res", note="CC1"),
        Comp("R12", "5.1k", "C25905", "R_0402", 8.6, 40.6, 1.0, 0.5, "B.Cu", 0, kind="res", note="CC2"),
        Comp("Q4", "AO3401A", "C15127", "SOT-23-3", 11.4, 41.2, 2.9, 2.2, "B.Cu", 0, kind="sot23_3", note="Hall IR_PWR"),
        Comp("Q5", "AO3401A", "C15127", "SOT-23-3", 15.2, 41.2, 2.9, 2.2, "B.Cu", 0, kind="sot23_3", note="IR_RX_EN"),
        Comp("Q2", "BSS138", "C7420339", "SOT-23-3", 19.2, 42.5, 2.9, 2.2, "B.Cu", 0, kind="sot23_3", note="IR_TX drv"),

        # Stout ENIG Rear AAA Battery Solder Pad (-) — south of OLED glass (Y=45.15), centered on AAA spring
        Comp("PAD_BATT-", "BATT-", "DNP", "SolderPad_3.0x2.5mm_ENIG", 11.25, 46.5, 3.0, 2.5, "B.Cu", 0,
             dnp=True, board_only=True, kind="batt_pad", note="AAA Negative ENIG solder pad"),
        Comp("U14", "TLV3201", "C130037", "SC70-5", 18.4, 46.2, 2.0, 2.0, "B.Cu", 0, kind="sc70_6", note="IR comparator"),

        # Bottom 940 nm Side-Looking Optical Port (EXACT 15.00 mm pitch!) + Hall Switch
        Comp("D1", "XYC-IR26C-LX4", "C2693592", "IR_1206_Side", 3.75, 50.6, 3.2, 1.6, "B.Cu", 0, kind="ir", note="IR_TX (-7.5mm)"),
        Comp("U13", "DRV5032", "C140921", "SOT-23-3", 11.25, 49.8, 2.92, 2.2, "B.Cu", 0, kind="sot23_3", note="Hall interlock"),
        Comp("Q1", "VEMT2023SLX01", "C2843576", "VEMT_SideLook", 18.75, 50.2, 2.3, 2.55, "B.Cu", 0, kind="ir", note="IR_RX (+7.5mm)"),
    ]
    return comps


def build_dock_components() -> list[Comp]:
    # Dock PCB: 62.0 x 40.0 mm (X: 0..62.0, Y: 0..40.0, Y=0 Rear I/O, Y=40 Front OLED)
    # 100% Economic Single-Sided SMT on TOP (F.Cu) — bare RP2040 + W25Q64JV + 12 MHz xtal!
    comps = [
        # Rear I/O Edge (Y=0)
        Comp("J101", "TYPE-C-31-M-12", "C165948", "USB_C_16P", 24.0, 3.7, 8.94, 7.35, "F.Cu", 0, kind="usbc", note="Rear USB-C"),
        Comp("J102", "Molex_503398", "C428492", "microSD_PushPush", 40.5, 5.8, 11.5, 11.0, "F.Cu", 0, kind="sd", note="microSD SPI"),
        Comp("SW101", "PTS810", "C116501", "SW_PTS810", 52.0, 4.0, 4.2, 3.2, "F.Cu", 0, kind="switch", note="Restore"),
        Comp("SW102", "PTS810", "C116501", "SW_PTS810", 57.5, 4.0, 4.2, 3.2, "F.Cu", 0, kind="switch", note="USB-MSC"),

        # RP2040 Core + 3.3V QSPI Flash + 12 MHz Basic Crystal + 3.3V LDO
        Comp("U101", "RP2040", "C2040", "LQFN-56_7x7", 10.5, 22.0, 7.6, 7.6, "F.Cu", 0, kind="qfn56", note="Dock MCU"),
        Comp("U102", "W25Q64JVZEIQ", "C571262", "WSON-8_6x8", 10.5, 9.5, 6.0, 8.0, "F.Cu", 0, kind="soic8", note="8MB QSPI Flash"),
        Comp("Y101", "12MHz", "C9002", "XTAL_3225", 10.5, 30.2, 3.2, 2.5, "F.Cu", 0, kind="xtal", note="Basic $0 12MHz"),
        Comp("U103", "AP2112K-3.3", "C23380830", "SOT-23-5", 17.5, 10.8, 2.9, 2.4, "F.Cu", 0, kind="sc70_6", note="3.3V 600mA LDO"),
        Comp("C101A", "10uF", "C19702", "C_0603", 17.5, 6.8, 1.6, 0.8, "F.Cu", 0, kind="cap"),
        Comp("C101B", "10uF", "C19702", "C_0603", 17.5, 14.2, 1.6, 0.8, "F.Cu", 0, kind="cap"),
        Comp("R101A", "5.1k", "C25905", "R_0402", 21.0, 9.5, 1.0, 0.5, "F.Cu", 0, kind="res"),
        Comp("R101B", "5.1k", "C25905", "R_0402", 23.0, 9.5, 1.0, 0.5, "F.Cu", 0, kind="res"),
        Comp("R104A", "27R", "C25190", "R_0402", 25.0, 9.5, 1.0, 0.5, "F.Cu", 0, kind="res"),
        Comp("R104B", "27R", "C25190", "R_0402", 27.0, 9.5, 1.0, 0.5, "F.Cu", 0, kind="res"),

        # Center 940 nm Top-View Optical Baffle Zone (EXACT 15.00 mm pitch around X=31.0!)
        Comp("Q101", "VEMT2020X01", "C129153", "VEMT_TopView", 23.5, 21.0, 2.3, 2.3, "F.Cu", 0, kind="ir", note="Dock IR_RX (-7.5mm)"),
        Comp("D101", "VSMY2940GX01", "C3202699", "VSMY_TopView", 38.5, 21.0, 2.3, 2.3, "F.Cu", 0, kind="ir", note="Dock IR_TX (+7.5mm)"),
        Comp("U105", "TLV3201", "C130037", "SC70-5", 23.5, 28.5, 2.0, 2.0, "F.Cu", 0, kind="sc70_6", note="IR comparator"),
        Comp("Q102", "BSS138", "C7420339", "SOT-23-3", 35.8, 28.8, 2.9, 2.2, "F.Cu", 0, kind="sot23_3", note="IR_TX driver"),
        Comp("LED101", "KT-0603R", "C2286", "LED_0603", 29.8, 29.0, 1.6, 0.8, "F.Cu", 0, kind="led", note="Status LED"),
        Comp("R103A", "1k", "C11702", "R_0402", 29.8, 31.2, 1.0, 0.5, "F.Cu", 0, kind="res"),

        # RTC + CR2032 10-Year UTC Backup (Right Side, clear of Ø7mm optical baffles)
        Comp("U104", "RV-3028-C7", "C3019759", "SMD3215-8P", 51.0, 11.8, 3.2, 1.6, "F.Cu", 0, kind="rtc", note="1ppm UTC RTC"),
        Comp("BT101", "CR2032-BS-6", "C22363833", "CR2032_SMD", 51.2, 26.8, 20.0, 20.0, "F.Cu", 0, kind="batt", note="10yr RTC coin cell"),

        # Front OLED 4-pin Cable Header (Y=36.2) + Decoupling
        Comp("J_DOLED", "OLED_4P_I2C", "DNP", "PinHeader_1x4", 28.0, 36.2, 10.2, 2.5, "F.Cu", 0,
             dnp=True, through_hole=True, kind="pads4", note="Front OLED 4-pin cable"),
        Comp("C102A", "100nF", "C1525", "C_0402", 16.5, 20.0, 1.0, 0.5, "F.Cu", 0, kind="cap"),
        Comp("C102B", "100nF", "C1525", "C_0402", 16.5, 22.0, 1.0, 0.5, "F.Cu", 0, kind="cap"),
        Comp("C102C", "100nF", "C1525", "C_0402", 16.5, 24.0, 1.0, 0.5, "F.Cu", 0, kind="cap"),
        Comp("R102A", "10k", "C25744", "R_0402", 20.5, 34.0, 1.0, 0.5, "F.Cu", 0, kind="res"),
        Comp("R102B", "10k", "C25744", "R_0402", 20.5, 35.5, 1.0, 0.5, "F.Cu", 0, kind="res"),
    ]
    return comps


def check_collisions(
    name: str,
    regions: list[tuple[str, float, float, float, float]],
    comps: list[Comp],
    margin: float = 0.20,
    key_invariants: bool = False,
) -> None:
    issues: list[str] = []
    for c in comps:
        x0, x1 = c.x - c.w / 2, c.x + c.w / 2
        y0, y1 = c.y - c.h / 2, c.y + c.h / 2
        in_region = False
        for _, rx0, ry0, rx1, ry1 in regions:
            tol = 0.5 if c.kind in ("usbc", "switch", "sd", "ir", "module") else 0.05
            if x0 >= rx0 - tol and x1 <= rx1 + tol and y0 >= ry0 - tol and y1 <= ry1 + tol:
                in_region = True
                break
        if not in_region:
            issues.append(f"{c.ref} outside valid board/tab regions: X=[{x0:.2f},{x1:.2f}] Y=[{y0:.2f},{y1:.2f}]")

    for i in range(len(comps)):
        for j in range(i + 1, len(comps)):
            a, b = comps[i], comps[j]
            # Through-hole parts collide against BOTH copper layers
            same_plane = (a.layer == b.layer) or a.through_hole or b.through_hole
            if not same_plane:
                continue
            dx = abs(a.x - b.x)
            dy = abs(a.y - b.y)
            if dx < (a.w + b.w) / 2 + margin and dy < (a.h + b.h) / 2 + margin:
                issues.append(
                    f"OVERLAP ({a.layer}/{b.layer}): {a.ref} ({a.x:.2f},{a.y:.2f}) vs {b.ref} ({b.x:.2f},{b.y:.2f})"
                )

    if key_invariants:
        by_ref = {c.ref: c for c in comps}
        # 1. Zero populated SMT components on F.Cu
        fcu_pop = [c.ref for c in comps if c.layer == "F.Cu" and not c.dnp]
        if fcu_pop:
            issues.append(f"F.Cu must have 0 populated SMT parts, found: {fcu_pop}")
        # 2. U2 on B.Cu at (11.25, 7.75)
        u2 = by_ref["U2"]
        if u2.layer != "B.Cu" or abs(u2.x - 11.25) > 0.01 or abs(u2.y - 7.75) > 0.01:
            issues.append(f"U2 must sit on B.Cu at (11.25, 7.75), got {u2.layer} ({u2.x}, {u2.y})")
        # 3. Comms passives strictly north of Y=15.5 moat and outside Y=0..3.8 RF keepout
        for ref in ("C1", "C2", "C3", "R1", "R2", "LED2"):
            cp = by_ref[ref]
            if cp.y + cp.h / 2 > 15.5 or cp.y - cp.h / 2 < 3.8:
                issues.append(f"Comms passive {ref} out of safe band [3.8, 15.5]: Y=[{cp.y-cp.h/2:.2f},{cp.y+cp.h/2:.2f}]")
        # 4. Exact 15.00 mm optical pitch
        pitch = abs(by_ref["Q1"].x - by_ref["D1"].x)
        if abs(pitch - 15.0) > 0.01:
            issues.append(f"Key IR optical pitch must be 15.00 mm, got {pitch:.2f} mm")
        # 5. PAD_BATT+ south of moat, PAD_BATT- south of OLED glass
        bp = by_ref["PAD_BATT+"]
        bm = by_ref["PAD_BATT-"]
        oled = by_ref["DISP1"]
        if bp.y - bp.h / 2 < 18.5:
            issues.append(f"PAD_BATT+ enters moat: Y0={bp.y - bp.h/2:.2f}")
        if bm.y - bm.h / 2 < oled.y + oled.h / 2:
            issues.append(f"PAD_BATT- not south of OLED glass ({oled.y + oled.h/2:.2f}): Y0={bm.y - bm.h/2:.2f}")

    if issues:
        raise RuntimeError(f"[{name}] Courtyard collision/invariant check FAILED:\n  " + "\n  ".join(issues))
    pop_top = sum(1 for c in comps if c.layer == "F.Cu" and not c.dnp)
    pop_bot = sum(1 for c in comps if c.layer == "B.Cu" and not c.dnp)
    dnp_cnt = sum(1 for c in comps if c.dnp)
    print(f"[{name}] Courtyard check PASSED ({len(comps)} footprints: TopSMT={pop_top}, BotSMT={pop_bot}, DNP={dnp_cnt}; 0 overlaps)")


def write_kicad_pcb(
    path: Path,
    w: float,
    h: float,
    comps: list[Comp],
    traces: list[tuple[float, float, float, float, float, str]],
    vias: list[tuple[float, float, float, float]],
    keepout: tuple[float, float, float, float] | None = None,
    outline_pts: list[tuple[float, float]] | None = None,
    mousebites: list[tuple[str, float, list[float], float]] | None = None,
) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        '(kicad_pcb (version 20240108) (generator "key_n_dock_rev03_layout")',
        '  (general (thickness 1.0))',
        '  (paper "A4")',
        '  (layers',
        '    (0 "F.Cu" signal)',
        '    (1 "In1.Cu" signal)',
        '    (2 "In2.Cu" signal)',
        '    (31 "B.Cu" signal)',
        '    (36 "B.SilkS" user "B.Silkscreen")',
        '    (37 "F.SilkS" user "F.Silkscreen")',
        '    (38 "B.Mask" user)',
        '    (39 "F.Mask" user)',
        '    (44 "Edge.Cuts" user)',
        '  )',
        '  (net 0 "")',
        '  (net 1 "GND")',
        '  (net 2 "VAULT_3V3")',
        '  (net 3 "COMMS_3V3")',
        '  (net 4 "VAULT_TX_1WAY")',
        '  (net 5 "USB_DP")',
        '  (net 6 "USB_DM")',
    ]

    if outline_pts:
        n = len(outline_pts)
        for i in range(n):
            x0, y0 = outline_pts[i]
            x1, y1 = outline_pts[(i + 1) % n]
            lines.append(
                f'  (gr_line (start {x0:.2f} {y0:.2f}) (end {x1:.2f} {y1:.2f}) '
                f'(width 0.15) (layer "Edge.Cuts"))'
            )
    else:
        lines.append(
            f'  (gr_rect (start 0 0) (end {w:.2f} {h:.2f}) (width 0.15) (layer "Edge.Cuts"))'
        )

    if keepout:
        kx0, ky0, kx1, ky1 = keepout
        lines.append(
            f'  (zone (net 0) (net_name "") (layers "F.Cu" "In1.Cu" "In2.Cu" "B.Cu") (uuid "{uuid.uuid4()}")'
            f' (keepout (tracks not_allowed) (vias not_allowed) (pads not_allowed) (copperpour not_allowed) (footprints allowed))'
            f' (polygon (pts (xy {kx0:.2f} {ky0:.2f}) (xy {kx1:.2f} {ky0:.2f}) (xy {kx1:.2f} {ky1:.2f}) (xy {kx0:.2f} {ky1:.2f}))))'
        )

    # Mouse-bite NPTH perforation footprints
    if mousebites:
        for mb_name, mb_x, ys, drill in mousebites:
            cy = sum(ys) / len(ys)
            lines.append(
                f'  (footprint "knd:MouseBite_5x0.5mm" (layer "F.Cu") (at {mb_x:.2f} {cy:.2f} 0)'
                f' (attr board_only exclude_from_pos_files exclude_from_bom)'
            )
            lines.append(
                f'    (fp_text reference "{mb_name}" (at -1.0 0) (layer "F.SilkS") '
                f'(effects (font (size 0.8 0.8) (thickness 0.16))))'
            )
            for yy in ys:
                lines.append(
                    f'    (pad "" np_thru_hole circle (at 0.00 {yy - cy:.2f}) '
                    f'(size {drill:.2f} {drill:.2f}) (drill {drill:.2f}) (layers "*.Cu" "*.Mask"))'
                )
            lines.append("  )")

    for c in comps:
        pads = make_pads(c)
        silk = "F.SilkS" if c.layer == "F.Cu" else "B.SilkS"
        mask = "F.Mask" if c.layer == "F.Cu" else "B.Mask"
        paste = "F.Paste" if c.layer == "F.Cu" else "B.Paste"
        if c.board_only:
            attr = " (attr board_only exclude_from_pos_files exclude_from_bom)"
        elif c.through_hole:
            attr = " (attr through_hole exclude_from_pos_files exclude_from_bom)" if c.dnp else " (attr through_hole)"
        elif c.dnp:
            attr = " (attr smd exclude_from_pos_files exclude_from_bom)"
        else:
            attr = " (attr smd)"
        lines.append(f'  (footprint "knd:{c.pkg}" (layer "{c.layer}") (at {c.x:.2f} {c.y:.2f} {c.rot:.0f}){attr}')
        lines.append(f'    (fp_text reference "{c.ref}" (at 0 {-c.h/2 - 0.6:.2f}) (layer "{silk}") (effects (font (size 0.8 0.8) (thickness 0.16))))')
        lines.append(f'    (fp_text value "{c.val}" (at 0 {c.h/2 + 0.6:.2f}) (layer "{silk}") (effects (font (size 0.7 0.7) (thickness 0.16))))')
        lines.append(f'    (fp_rect (start {-c.w/2:.2f} {-c.h/2:.2f}) (end {c.w/2:.2f} {c.h/2:.2f}) (stroke (width 0.16) (type solid)) (layer "{silk}"))')
        for p in pads:
            if p.pad_type == "thru_hole":
                lines.append(
                    f'    (pad "{p.num}" thru_hole {p.shape} (at {p.x:.2f} {p.y:.2f}) '
                    f'(size {p.w:.2f} {p.h:.2f}) (drill {p.drill:.2f}) (layers "*.Cu" "*.Mask"))'
                )
            elif p.paste:
                lines.append(
                    f'    (pad "{p.num}" smd {p.shape} (at {p.x:.2f} {p.y:.2f}) '
                    f'(size {p.w:.2f} {p.h:.2f}) (layers "{c.layer}" "{paste}" "{mask}"))'
                )
            else:
                lines.append(
                    f'    (pad "{p.num}" smd {p.shape} (at {p.x:.2f} {p.y:.2f}) '
                    f'(size {p.w:.2f} {p.h:.2f}) (layers "{c.layer}" "{mask}"))'
                )
        lines.append("  )")

    for x0, y0, x1, y1, width, layer in traces:
        lines.append(f'  (segment (start {x0:.2f} {y0:.2f}) (end {x1:.2f} {y1:.2f}) (width {width:.3f}) (layer "{layer}") (net 2))')

    for vx, vy, size, drill in vias:
        lines.append(f'  (via (at {vx:.2f} {vy:.2f}) (size {size:.2f}) (drill {drill:.2f}) (layers "F.Cu" "B.Cu") (net 1))')

    lines.append(")")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Wrote KiCad PCB: {path}")


def write_jlc_bom_cpl(dir_path: Path, prefix: str, comps: list[Comp]) -> None:
    groups: dict[tuple[str, str, str], list[str]] = {}
    for c in comps:
        if c.dnp or c.lcsc == "DNP":
            continue
        key = (c.val, c.pkg, c.lcsc)
        groups.setdefault(key, []).append(c.ref)

    bom_path = dir_path / f"{prefix}_bom_jlc.csv"
    with open(bom_path, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (val, pkg, lcsc), refs in groups.items():
            w.writerow([val, ", ".join(refs), pkg, lcsc])

    cpl_path = dir_path / f"{prefix}_cpl_jlc.csv"
    with open(cpl_path, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for c in comps:
            if c.dnp or c.lcsc == "DNP":
                continue
            side = "Top" if c.layer == "F.Cu" else "Bottom"
            w.writerow([c.ref, f"{c.x:.2f}mm", f"{c.y:.2f}mm", side, f"{int(c.rot)}"])
    print(f"Wrote JLCPCB BOM/CPL: {bom_path.name}, {cpl_path.name}")


def render_pcb_svg(
    title: str,
    subtitle: str,
    x_min: float,
    w_main: float,
    h: float,
    comps: list[Comp],
    traces: list[tuple[float, float, float, float, float, str]],
    vias: list[tuple[float, float, float, float]],
    show_layer: str,
    scale: float,
    keepout: tuple[float, float, float, float] | None = None,
    moat_y: tuple[float, float] | None = None,
    aaa_ghost: tuple[float, float, float, float] | None = None,
    baffles: list[tuple[float, float, float]] | None = None,
    outline_pts: list[tuple[float, float]] | None = None,
    mousebites: list[tuple[str, float, list[float], float]] | None = None,
    extra_note: str | None = None,
) -> str:
    w_total = w_main - x_min
    pad_l, pad_t, pad_r, pad_b = 34, 42, 18, 30
    svg_w = w_total * scale + pad_l + pad_r
    svg_h = h * scale + pad_t + pad_b

    def tx(x_mm: float) -> float:
        return pad_l + (x_mm - x_min) * scale

    def ty(y_mm: float) -> float:
        return pad_t + y_mm * scale

    pid = show_layer.replace(".", "_") + f"_{int(w_main)}"
    out = [
        f'<svg viewBox="0 0 {svg_w:.1f} {svg_h:.1f}" width="{svg_w:.0f}" height="{svg_h:.0f}" xmlns="http://www.w3.org/2000/svg" class="pcb-svg">',
        '<defs>',
        f'<pattern id="rfhatch_{pid}" width="6" height="6" patternTransform="rotate(45 0 0)" patternUnits="userSpaceOnUse"><line x1="0" y1="0" x2="0" y2="6" stroke="#ef4444" stroke-width="1.2"/></pattern>',
        f'<pattern id="moathatch_{pid}" width="6" height="6" patternTransform="rotate(-45 0 0)" patternUnits="userSpaceOnUse"><line x1="0" y1="0" x2="0" y2="6" stroke="#f59e0b" stroke-width="0.9" opacity="0.55"/></pattern>',
        '</defs>',
        f'<text x="{pad_l + (w_total*scale)/2:.1f}" y="15" text-anchor="middle" class="t-title">{title}</text>',
        f'<text x="{pad_l + (w_total*scale)/2:.1f}" y="28" text-anchor="middle" class="t-sub">{subtitle}</text>',
    ]

    # PCB substrate (polygon with breakaway tabs OR rectangle)
    if outline_pts:
        pts_str = " ".join(f"{tx(px):.1f},{ty(py):.1f}" for px, py in outline_pts)
        out.append(f'<polygon points="{pts_str}" fill="#171e26" stroke="#eab308" stroke-width="1.7" stroke-linejoin="round"/>')
        # Subtle dashed separation line along X=0.0 across bridges so snap-off boundary is unmistakable
        out.append(f'<line x1="{tx(0):.1f}" y1="{ty(7.5):.1f}" x2="{tx(0):.1f}" y2="{ty(13.5):.1f}" stroke="#fbbf24" stroke-width="1.0" stroke-dasharray="2.5 2"/>')
        out.append(f'<line x1="{tx(0):.1f}" y1="{ty(22.5):.1f}" x2="{tx(0):.1f}" y2="{ty(28.5):.1f}" stroke="#fbbf24" stroke-width="1.0" stroke-dasharray="2.5 2"/>')
        # Label the routed empty separation slot (Y=16.5..19.5)
        out.append(f'<text x="{tx(-5.25):.1f}" y="{ty(18.2):.1f}" text-anchor="middle" class="t-slot">ROUTED SLOT</text>')
    else:
        out.append(f'<rect x="{tx(0):.1f}" y="{ty(0):.1f}" width="{w_main*scale:.1f}" height="{h*scale:.1f}" rx="6" fill="#171e26" stroke="#eab308" stroke-width="1.7"/>')

    # Subtle 5 mm coordinate grid inside main board
    for gx in range(5, int(w_main), 5):
        px = tx(gx)
        out.append(f'<line x1="{px:.1f}" y1="{ty(0):.1f}" x2="{px:.1f}" y2="{ty(h):.1f}" stroke="#27323f" stroke-width="0.6"/>')
    for gy in range(5, int(h), 5):
        py = ty(gy)
        out.append(f'<line x1="{tx(0):.1f}" y1="{py:.1f}" x2="{tx(w_main):.1f}" y2="{py:.1f}" stroke="#27323f" stroke-width="0.6"/>')

    # Ruler ticks
    if x_min < 0:
        out.append(f'<text x="{tx(x_min):.1f}" y="{ty(h)+13:.1f}" text-anchor="middle" class="t-ruler">{x_min:g}</text>')
    for gx in range(0, int(w_main) + 1, 10):
        px = tx(gx)
        out.append(f'<text x="{px:.1f}" y="{ty(h)+13:.1f}" text-anchor="middle" class="t-ruler">{gx}</text>')
    for gy in range(0, int(h) + 1, 10):
        py = ty(gy)
        out.append(f'<text x="{pad_l-6:.1f}" y="{py+3:.1f}" text-anchor="end" class="t-ruler">{gy}</text>')

    dim_label = f"{w_main:.1f} mm (+{abs(x_min):.1f} mm SWD Tabs)" if x_min < 0 else f"{w_main:.1f} mm (X)"
    out.append(f'<text x="{pad_l + (w_total*scale)/2:.1f}" y="{svg_h-4:.1f}" text-anchor="middle" class="t-dim">{dim_label}</text>')
    out.append(f'<text x="11" y="{pad_t + (h*scale)/2:.1f}" text-anchor="middle" transform="rotate(-90 11 {pad_t + (h*scale)/2:.1f})" class="t-dim">{h:.1f} mm (Y)</text>')

    # Optional AAA battery ghost outline (behind PCB, label neatly in upper open area)
    if aaa_ghost:
        ax0, ay0, ax1, ay1 = aaa_ghost
        out.append(
            f'<rect x="{tx(ax0):.1f}" y="{ty(ay0):.1f}" width="{(ax1-ax0)*scale:.1f}" height="{(ay1-ay0)*scale:.1f}" rx="9" '
            f'fill="rgba(148,163,184,0.08)" stroke="#94a3b8" stroke-width="1.1" stroke-dasharray="4 3"/>'
        )
        out.append(f'<text x="{tx((ax0+ax1)/2):.1f}" y="{ty(ay0)+11:.1f}" text-anchor="middle" class="t-ghost">AAA Rear Bay</text>')
        out.append(f'<text x="{tx((ax0+ax1)/2):.1f}" y="{ty(ay0)+20:.1f}" text-anchor="middle" class="t-ghost">Ø10.5 × 44.5 mm</text>')

    if extra_note:
        out.append(f'<text x="{tx(w_main/2):.1f}" y="{ty(12.8):.1f}" text-anchor="middle" class="t-flat">{extra_note}</text>')
        out.append(f'<text x="{tx(w_main/2):.1f}" y="{ty(14.5):.1f}" text-anchor="middle" class="t-ghost">(U2 MDBT50Q on B.Cu)</text>')

    # Optional Isolation Moat highlight (main board only)
    if moat_y:
        my0, my1 = moat_y
        out.append(
            f'<rect x="{tx(0)+1:.1f}" y="{ty(my0):.1f}" width="{w_main*scale-2:.1f}" height="{(my1-my0)*scale:.1f}" '
            f'fill="url(#moathatch_{pid})" stroke="#f59e0b" stroke-width="1" stroke-dasharray="3 2"/>'
        )
        out.append(f'<text x="{tx(19.5):.1f}" y="{ty(my0)-2.8:.1f}" text-anchor="middle" class="t-moat">1-WAY MOAT</text>')

    # Optional RF Keep-Out zone
    if keepout:
        kx0, ky0, kx1, ky1 = keepout
        out.append(
            f'<rect x="{tx(kx0):.1f}" y="{ty(ky0):.1f}" width="{(kx1-kx0)*scale:.1f}" height="{(ky1-ky0)*scale:.1f}" '
            f'fill="url(#rfhatch_{pid})" stroke="#ef4444" stroke-width="1.1"/>'
        )
        out.append(f'<text x="{tx((kx0+kx1)/2):.1f}" y="{ty(ky0)+10:.1f}" text-anchor="middle" class="t-rf">RF KEEP-OUT (0 Cu)</text>')

    # Optional Dock circular optical baffle rings
    if baffles:
        for bx, by, br in baffles:
            out.append(f'<circle cx="{tx(bx):.1f}" cy="{ty(by):.1f}" r="{br*scale:.1f}" fill="rgba(56,189,248,0.08)" stroke="#38bdf8" stroke-width="1.2" stroke-dasharray="3 2"/>')

    # Copper traces on this layer
    for x0, y0, x1, y1, width, layer in traces:
        if layer != show_layer:
            continue
        col = "#38bdf8" if layer == "B.Cu" else "#ef4444"
        out.append(f'<line x1="{tx(x0):.1f}" y1="{ty(y0):.1f}" x2="{tx(x1):.1f}" y2="{ty(y1):.1f}" stroke="{col}" stroke-width="{max(1.0, width*scale):.1f}" stroke-linecap="round" opacity="0.76"/>')

    # Vias (gold ring + dark drill)
    for vx, vy, size, drill in vias:
        out.append(f'<circle cx="{tx(vx):.1f}" cy="{ty(vy):.1f}" r="{size*scale/2:.1f}" fill="#eab308"/>')
        out.append(f'<circle cx="{tx(vx):.1f}" cy="{ty(vy):.1f}" r="{drill*scale/2:.1f}" fill="#0b0f14"/>')

    # Mouse-bite NPTH perforation drills (visible on both sides!)
    if mousebites:
        for _, mb_x, ys, drill in mousebites:
            for yy in ys:
                out.append(
                    f'<circle cx="{tx(mb_x):.1f}" cy="{ty(yy):.1f}" r="{max(1.8, drill*scale/2):.1f}" '
                    f'fill="#0b0f14" stroke="#f8fafc" stroke-width="0.65"/>'
                )

    # Components on this layer (+ through-hole headers visible on both layers)
    body_colors = {
        "lqfp48": ("#262c36", "#cbd5e1"),
        "qfn56": ("#262c36", "#cbd5e1"),
        "module": ("#b8c2cc", "#475569"),
        "oled": ("#0b1120", "#38bdf8"),
        "usbc": ("#94a3b8", "#e2e8f0"),
        "sd": ("#94a3b8", "#e2e8f0"),
        "batt": ("#cbd5e1", "#64748b"),
        "switch": ("#334155", "#f8fafc"),
        "ir": ("#450a0a", "#f87171"),
        "cap": ("#92400e", "#fde68a"),
        "res": ("#1e293b", "#94a3b8"),
        "ind": ("#3f3f46", "#d4d4d8"),
        "led": ("#14532d", "#4ade80"),
        "rtc": ("#78716c", "#f5f5f4"),
        "xtal": ("#a8a29e", "#f5f5f4"),
    }

    for c in comps:
        if c.layer != show_layer and not c.through_hole:
            continue
        cx, cy = tx(c.x), ty(c.y)
        bw, bh = c.w * scale, c.h * scale
        fill, stroke = body_colors.get(c.kind, ("#2b323c", "#94a3b8"))

        # ENIG gold pads first
        for idx, p in enumerate(make_pads(c)):
            px = cx + p.x * scale
            py = cy + p.y * scale
            pw, ph = p.w * scale, p.h * scale
            if p.shape == "circle":
                out.append(f'<circle cx="{px:.1f}" cy="{py:.1f}" r="{pw/2:.1f}" fill="#facc15" stroke="#a16207" stroke-width="0.5"/>')
            else:
                rx = min(pw, ph) * 0.45 if p.shape == "oval" else 0.8
                out.append(f'<rect x="{px-pw/2:.1f}" y="{py-ph/2:.1f}" width="{pw:.1f}" height="{ph:.1f}" rx="{rx:.1f}" fill="#facc15" stroke="#a16207" stroke-width="0.45"/>')
            if p.pad_type == "thru_hole" and p.drill > 0:
                out.append(f'<circle cx="{px:.1f}" cy="{py:.1f}" r="{p.drill*scale/2:.1f}" fill="#0b0f14" stroke="#713f12" stroke-width="0.4"/>')
            if c.kind == "swd_th" and idx < len(c.pin_labels):
                out.append(f'<text x="{px - pw/2 - 2.2:.1f}" y="{py + 2.0:.1f}" text-anchor="end" class="t-pin">{c.pin_labels[idx]}</text>')

        # Component body & crisp silkscreen
        if c.kind == "oled":
            out.append(f'<rect x="{cx-bw/2:.1f}" y="{cy-bh/2:.1f}" width="{bw:.1f}" height="{bh:.1f}" rx="2" fill="#0f172a" stroke="#38bdf8" stroke-width="1.3"/>')
            aw, ah = 11.2 * scale, 21.74 * scale
            out.append(f'<rect x="{cx-aw/2:.1f}" y="{cy-ah/2-1.5:.1f}" width="{aw:.1f}" height="{ah:.1f}" fill="#020617" stroke="#0ea5e9" stroke-width="0.9"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy-7:.1f}" text-anchor="middle" fill="#38bdf8" font-size="9.5" font-weight="700">KEY_N_DOCK</text>')
            out.append(f'<text x="{cx:.1f}" y="{cy+5:.1f}" text-anchor="middle" fill="#bae6fd" font-size="7.8">0.96" 128×64</text>')
            out.append(f'<text x="{cx:.1f}" y="{cy+16:.1f}" text-anchor="middle" fill="#64748b" font-size="6.8">19.26 × 26.70 mm</text>')
        elif c.kind == "oled_fpc":
            out.append(f'<rect x="{cx-bw/2-1.5:.1f}" y="{cy-bh/2-1:.1f}" width="{bw+3:.1f}" height="{bh+2:.1f}" rx="1.5" fill="none" stroke="#eab308" stroke-width="0.9" stroke-dasharray="2.5 2"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy+bh/2+9.5:.1f}" text-anchor="middle" class="t-enig">OLED_FPC (14P 0.7mm ENIG)</text>')
        elif c.kind == "batt_pad":
            out.append(f'<rect x="{cx-bw/2-1.2:.1f}" y="{cy-bh/2-1.2:.1f}" width="{bw+2.4:.1f}" height="{bh+2.4:.1f}" rx="1.5" fill="none" stroke="#f8fafc" stroke-width="0.9"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy+2.5:.1f}" text-anchor="middle" class="t-pad-dark">{c.val}</text>')
        elif c.kind == "swd_th":
            out.append(f'<rect x="{cx-bw/2:.1f}" y="{cy-bh/2:.1f}" width="{bw:.1f}" height="{bh:.1f}" rx="1.2" fill="none" stroke="#cbd5e1" stroke-width="0.8" stroke-dasharray="2 1.5"/>')
            short_lbl = "COMMS SWD" if "COMMS" in c.ref else "VAULT SWD"
            lbl_y = ty(4.5) - 3.0 if "COMMS" in c.ref else ty(31.5) + 8.5
            out.append(f'<text x="{tx(-5.25):.1f}" y="{lbl_y:.1f}" text-anchor="middle" class="t-tab">{short_lbl}</text>')
        elif c.kind == "pads4":
            out.append(f'<rect x="{cx-bw/2-1:.1f}" y="{cy-bh/2-1:.1f}" width="{bw+2:.1f}" height="{bh+2:.1f}" rx="1.5" fill="none" stroke="#eab308" stroke-width="0.9" stroke-dasharray="2 2"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy-bh/2-3.5:.1f}" text-anchor="middle" class="t-silk">{c.ref}</text>')
        elif c.kind == "module":
            ant_h = 3.8 * scale
            out.append(f'<rect x="{cx-bw/2:.1f}" y="{cy-bh/2:.1f}" width="{bw:.1f}" height="{bh:.1f}" rx="1.5" fill="#1e293b" stroke="#f8fafc" stroke-width="1"/>')
            out.append(f'<rect x="{cx-bw/2+1.5:.1f}" y="{cy-bh/2+ant_h:.1f}" width="{bw-3:.1f}" height="{bh-ant_h-1.5:.1f}" rx="1.5" fill="#cbd5e1" stroke="#475569" stroke-width="0.9"/>')
            out.append(f'<rect x="{cx-bw/4:.1f}" y="{cy-bh/2+2.5:.1f}" width="{bw/2:.1f}" height="{ant_h-5:.1f}" rx="1" fill="#f8fafc" stroke="#dc2626" stroke-width="0.8"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy+8:.1f}" text-anchor="middle" fill="#0f172a" font-size="8.0" font-weight="700">U2 MDBT50Q</text>')
            out.append(f'<text x="{cx:.1f}" y="{cy+17:.1f}" text-anchor="middle" fill="#334155" font-size="6.4">nRF52840 (B.Cu DNP)</text>')
            out.append(f'<text x="{cx:.1f}" y="{cy+25:.1f}" text-anchor="middle" fill="#475569" font-size="5.8">138°C Sn42/Bi58</text>')
        elif c.kind == "batt":
            out.append(f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{bw/2:.1f}" fill="rgba(203,213,225,0.20)" stroke="#e2e8f0" stroke-width="1.3" stroke-dasharray="4 2"/>')
            out.append(f'<rect x="{cx-26:.1f}" y="{cy-12:.1f}" width="52" height="23" rx="3" fill="rgba(15,23,42,0.82)"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy-2:.1f}" text-anchor="middle" fill="#f8fafc" font-size="8.5" font-weight="700">CR2032</text>')
            out.append(f'<text x="{cx:.1f}" y="{cy+8:.1f}" text-anchor="middle" fill="#fde68a" font-size="6.8">10yr UTC RTC</text>')
        else:
            dw = (7.0 * scale) if c.kind in ("lqfp48", "qfn56") else bw * 0.92
            dh = (7.0 * scale) if c.kind in ("lqfp48", "qfn56") else bh * 0.92
            out.append(f'<rect x="{cx-dw/2:.1f}" y="{cy-dh/2:.1f}" width="{dw:.1f}" height="{dh:.1f}" rx="1.2" fill="{fill}" stroke="{stroke}" stroke-width="0.9"/>')
            if c.kind in ("lqfp48", "qfn56", "wson6", "qfn10", "soic8", "rtc", "sc70_6", "udfn8"):
                out.append(f'<circle cx="{cx-dw/2+2.6:.1f}" cy="{cy-dh/2+2.6:.1f}" r="1.2" fill="#f8fafc"/>')
            # Smart label placement to avoid visual clutter
            if dw >= 22 and dh >= 14:
                out.append(f'<text x="{cx:.1f}" y="{cy+2.2:.1f}" text-anchor="middle" class="t-ic">{c.ref}</text>')
                if dh >= 28:
                    out.append(f'<text x="{cx:.1f}" y="{cy+11:.1f}" text-anchor="middle" class="t-ic-s">{c.val[:11]}</text>')
            elif c.ref in ("U7", "U8", "U10", "U9", "Q3", "L1", "U3", "U5", "U6", "U4", "U13", "U14", "Q4", "Q5", "Q2", "D1", "Q1", "U11", "U12", "U103", "U104", "U105", "Q102", "Q101", "D101"):
                out.append(f'<text x="{cx:.1f}" y="{cy+2.0:.1f}" text-anchor="middle" class="t-ic-xs">{c.ref}</text>')
            elif c.ref in ("C5", "C6", "C7", "C8", "C9", "C10", "C11", "C12"):
                out.append(f'<text x="{cx:.1f}" y="{cy+2.0:.1f}" text-anchor="middle" class="t-ic-xs">{c.ref}</text>')
            elif c.ref in ("C1", "C2", "C3", "LED2", "R2", "R1"):
                out.append(f'<text x="{cx:.1f}" y="{cy-dh/2-2.2:.1f}" text-anchor="middle" class="t-silk">{c.ref}</text>')
            elif c.ref == "LED1":
                out.append(f'<text x="{cx-bw/2-2.5:.1f}" y="{cy+2.0:.1f}" text-anchor="end" class="t-silk">{c.ref}</text>')
            elif c.kind not in ("cap", "res") or bw >= 11:
                out.append(f'<text x="{cx:.1f}" y="{cy-dh/2-2.0:.1f}" text-anchor="middle" class="t-silk">{c.ref}</text>')

    out.append("</svg>")
    return "\n".join(out)


def find_chrome() -> Path | None:
    for candidate in (
        Path(r"C:\Program Files\Google\Chrome\Application\chrome.exe"),
        Path(r"C:\Program Files (x86)\Google\Chrome\Application\chrome.exe"),
        Path(r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"),
    ):
        if candidate.is_file():
            return candidate
    for name in ("chrome", "google-chrome", "chromium", "msedge"):
        found = shutil.which(name)
        if found:
            return Path(found)
    return None


def export_chrome_previews(html_path: Path, png_path: Path, pdf_path: Path) -> None:
    chrome = find_chrome()
    if not chrome:
        raise RuntimeError("Headless Chrome/Edge not found; cannot export PNG/PDF previews.")
    url = html_path.resolve().as_uri()
    with tempfile.TemporaryDirectory(prefix="knd_chrome_") as tmpdir:
        common = [
            str(chrome),
            "--headless=new",
            "--disable-gpu",
            "--no-sandbox",
            "--hide-scrollbars",
            f"--user-data-dir={tmpdir}",
        ]
        # Crisp high-DPI PNG screenshot
        subprocess.run(
            common + [
                "--window-size=1520,860",
                "--force-device-scale-factor=2",
                f"--screenshot={png_path}",
                url,
            ],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        # Single-page landscape A4 PDF without browser header/footer
        subprocess.run(
            common + [
                "--no-pdf-header-footer",
                f"--print-to-pdf={pdf_path}",
                url,
            ],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
    print(f"Exported Chrome previews: {png_path.name} ({png_path.stat().st_size:,} B), {pdf_path.name} ({pdf_path.stat().st_size:,} B)")


def main() -> None:
    key_comps = build_key_components()
    dock_comps = build_dock_components()
    key_outline = build_key_outline()
    key_mousebites = build_key_mousebites()

    key_regions = [
        ("MAIN", 0.0, 0.0, 22.5, 52.0),
        ("SWD_COMMS_TAB", -8.5, 4.5, -2.0, 16.5),
        ("SWD_VAULT_TAB", -8.5, 19.5, -2.0, 31.5),
    ]
    dock_regions = [("MAIN", 0.0, 0.0, 62.0, 40.0)]

    check_collisions("KEY_PCB", key_regions, key_comps, margin=0.20, key_invariants=True)
    check_collisions("DOCK_PCB", dock_regions, dock_comps, margin=0.25)

    # Representative preview routing traces
    key_traces = [
        # PAD_BATT+ -> L1 -> U3 -> U5 -> Hold-up Bank (B.Cu)
        (2.8, 21.3, 2.4, 22.0, 0.40, "B.Cu"),
        (2.4, 24.0, 2.4, 24.8, 0.35, "B.Cu"),
        (2.4, 26.8, 2.4, 27.6, 0.35, "B.Cu"),
        (3.4, 28.6, 5.8, 28.6, 0.35, "B.Cu"),
        (3.4, 31.4, 5.8, 28.8, 0.35, "B.Cu"),
        (3.7, 37.7, 3.7, 35.9, 0.35, "B.Cu"),
        # 1-Way TX (STM32 -> SN74LVC1G125 -> directly into B.Cu MDBT50Q bottom LGA pad!)
        (13.5, 20.7, 13.5, 17.5, 0.15, "B.Cu"),
        (13.5, 16.4, 13.5, 14.8, 0.15, "B.Cu"),
        # USB 90ohm diff pair (J1 -> TS3USB221 -> directly into B.Cu MDBT50Q!)
        (7.4, 41.2, 10.0, 17.8, 0.13, "B.Cu"),
        (7.4, 41.6, 10.4, 17.8, 0.13, "B.Cu"),
        (10.0, 16.1, 10.0, 14.8, 0.13, "B.Cu"),
        (10.4, 16.1, 10.4, 14.8, 0.13, "B.Cu"),
        # Comms SWD traces across Mouse-Bite Bridge #1 (J_SWD_COMMS -> U2 left LGA pads)
        (-3.8, 7.96, -2.4, 9.0, 0.15, "B.Cu"),
        (-2.4, 9.0, 6.2, 9.0, 0.15, "B.Cu"),
        (-3.8, 10.50, 6.2, 10.50, 0.15, "B.Cu"),
        (-3.8, 13.04, -2.4, 12.0, 0.15, "B.Cu"),
        (-2.4, 12.0, 6.2, 12.0, 0.15, "B.Cu"),
        # Vault SWD traces across Mouse-Bite Bridge #2 (J_SWD_VAULT -> U1 STM32)
        (-3.8, 22.96, -2.4, 24.0, 0.15, "B.Cu"),
        (-2.4, 24.0, 0.9, 24.0, 0.15, "B.Cu"),
        (-3.8, 25.50, 0.9, 25.50, 0.15, "B.Cu"),
        (-3.8, 28.04, -2.4, 27.0, 0.15, "B.Cu"),
        (-2.4, 27.0, 0.9, 27.0, 0.15, "B.Cu"),
        # IR_TX / IR_RX / Hall bottom traces + PAD_BATT- GND feed
        (11.4, 42.3, 3.75, 50.0, 0.20, "B.Cu"),
        (15.2, 42.3, 18.75, 49.5, 0.20, "B.Cu"),
        (18.4, 47.2, 18.75, 49.0, 0.15, "B.Cu"),
        (11.25, 45.2, 11.25, 43.8, 0.35, "B.Cu"),
        # I2C to RTC & via-fed F.Cu OLED_FPC direct-solder strip
        (11.6, 29.7, 9.6, 31.4, 0.15, "B.Cu"),
        (13.0, 29.7, 13.0, 44.2, 0.15, "B.Cu"),
        (10.0, 44.2, 10.0, 46.9, 0.15, "F.Cu"),
        (11.25, 44.2, 11.25, 46.9, 0.15, "F.Cu"),
        (12.5, 44.2, 12.5, 46.9, 0.15, "F.Cu"),
    ]
    key_vias = [
        (0.9, 24.0, 0.55, 0.25), (0.9, 25.5, 0.55, 0.25), (0.9, 27.0, 0.55, 0.25),
        (11.8, 19.5, 0.95, 0.60), (21.2, 6.2, 1.10, 0.70),  # LED1 & LED2 lightpipe apertures (clear of labels!)
        (4.5, 25.8, 0.55, 0.25), (4.5, 28.6, 0.55, 0.25), (12.6, 25.2, 0.55, 0.25),
        (11.25, 43.8, 0.60, 0.30),  # PAD_BATT- GND stitching via
        (10.0, 44.2, 0.55, 0.25), (11.25, 44.2, 0.55, 0.25), (12.5, 44.2, 0.55, 0.25),  # OLED_FPC vias
        (17.2, 47.4, 0.55, 0.25),
    ]

    dock_traces = [
        (24.0, 7.4, 18.8, 10.8, 0.35, "F.Cu"),
        (10.5, 13.5, 10.5, 18.2, 0.15, "F.Cu"),
        (10.5, 25.8, 10.5, 28.9, 0.15, "F.Cu"),
        (14.3, 21.0, 22.3, 21.0, 0.15, "F.Cu"),
        (14.3, 25.0, 23.5, 28.5, 0.15, "F.Cu"),
        (38.5, 22.2, 38.5, 27.4, 0.20, "F.Cu"),
        (14.3, 19.0, 35.0, 11.3, 0.15, "F.Cu"),
        (49.5, 12.8, 49.5, 16.5, 0.25, "F.Cu"),
    ]
    dock_vias = [
        (10.5, 22.0, 0.55, 0.25), (19.0, 14.0, 0.55, 0.25),
        (27.0, 14.0, 0.55, 0.25), (34.5, 14.0, 0.55, 0.25),
        (44.0, 14.0, 0.55, 0.25), (28.0, 33.5, 0.55, 0.25),
    ]

    write_kicad_pcb(
        KEY_DIR / "key_pcb.kicad_pcb", 22.5, 52.0, key_comps, key_traces, key_vias,
        keepout=(5.5, 0.0, 17.0, 3.8), outline_pts=key_outline, mousebites=key_mousebites,
    )
    write_jlc_bom_cpl(KEY_DIR, "key", key_comps)

    write_kicad_pcb(DOCK_DIR / "dock_pcb.kicad_pcb", 62.0, 40.0, dock_comps, dock_traces, dock_vias)
    write_jlc_bom_cpl(DOCK_DIR, "dock", dock_comps)

    # Render realistic side-by-side HTML preview for Chrome PNG & landscape A4 PDF export
    key_top_svg = render_pcb_svg(
        "POCKET KEY — TOP (F.Cu)",
        "0 SMT Parts · Flat ENIG OLED_FPC Pads + Bare Glass",
        -8.5, 22.5, 52.0, key_comps, key_traces, key_vias,
        show_layer="F.Cu", scale=7.2,
        keepout=(5.5, 0.0, 17.0, 3.8),
        aaa_ghost=(6.5, 5.5, 17.0, 50.0),
        outline_pts=key_outline,
        mousebites=key_mousebites,
        extra_note="FLAT EMPTY F.Cu",
    )
    key_bot_svg = render_pcb_svg(
        "POCKET KEY — BOTTOM (B.Cu)",
        "100% Single-Sided: Economic SMT + Hand-Reflow U2",
        -8.5, 22.5, 52.0, key_comps, key_traces, key_vias,
        show_layer="B.Cu", scale=7.2,
        keepout=(5.5, 0.0, 17.0, 3.8),
        moat_y=(15.5, 18.5),
        outline_pts=key_outline,
        mousebites=key_mousebites,
    )
    dock_top_svg = render_pcb_svg(
        "STANDALONE OPTICAL DOCK — TOP (F.Cu · 62.0 × 40.0 mm)",
        "100% JLCPCB Economic 1-Side SMT · Bare RP2040 + 15.0 mm Top-View Baffles",
        0.0, 62.0, 40.0, dock_comps, dock_traces, dock_vias,
        show_layer="F.Cu", scale=7.2,
        baffles=[(23.5, 21.0, 3.6), (38.5, 21.0, 3.6)],
    )

    html_doc = f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Key_N_Dock — Rev 0.3 PCB Layout Preview</title>
<style>
  @page {{ size: A4 landscape; margin: 8mm; }}
  * {{ box-sizing: border-box; }}
  html, body {{
    margin: 0;
    padding: 0;
    overflow: hidden;
    background: #0f172a;
    color: #f8fafc;
    font-family: "Segoe UI", Arial, sans-serif;
    -webkit-print-color-adjust: exact;
    print-color-adjust: exact;
  }}
  .wrap {{
    padding: 14px 18px;
    max-width: 1500px;
    margin: 0 auto;
  }}
  .hdr {{
    display: flex;
    justify-content: space-between;
    align-items: baseline;
    border-bottom: 2px solid #334155;
    padding-bottom: 7px;
    margin-bottom: 12px;
  }}
  h1 {{ margin: 0; font-size: 15.5pt; color: #f8fafc; }}
  .sub {{ color: #94a3b8; font-size: 8.5pt; }}
  .grid {{
    display: flex;
    gap: 12px;
    align-items: flex-start;
    justify-content: space-between;
  }}
  .card {{
    background: #1e293b;
    border: 1px solid #334155;
    border-radius: 8px;
    padding: 8px 10px;
    flex: 0 1 auto;
  }}
  .card-key {{ width: 27.2%; }}
  .card-dock {{ width: 43.2%; }}
  .pcb-svg {{
    width: 100%;
    height: auto;
    display: block;
  }}
  .legend {{
    display: flex;
    gap: 14px;
    flex-wrap: wrap;
    margin-top: 10px;
    font-size: 7.8pt;
    color: #cbd5e1;
    background: #1e293b;
    border: 1px solid #334155;
    border-radius: 6px;
    padding: 7px 12px;
  }}
  .dot {{
    display: inline-block;
    width: 9px; height: 9px;
    border-radius: 2px;
    margin-right: 4px;
    vertical-align: middle;
  }}
  .t-title {{ font-size: 10px; font-weight: 700; fill: #f8fafc; }}
  .t-sub {{ font-size: 7.4px; fill: #94a3b8; }}
  .t-ruler {{ font-size: 7px; fill: #64748b; }}
  .t-dim {{ font-size: 7.8px; font-weight: 700; fill: #cbd5e1; }}
  .t-ghost {{ font-size: 6.5px; fill: #94a3b8; }}
  .t-flat {{ font-size: 7.2px; font-weight: 700; fill: #38bdf8; }}
  .t-moat {{ font-size: 6.4px; font-weight: 700; fill: #fbbf24; }}
  .t-rf {{ font-size: 6.4px; font-weight: 700; fill: #fca5a5; }}
  .t-silk {{ font-size: 6.0px; font-weight: 600; fill: #f8fafc; }}
  .t-ic {{ font-size: 7.4px; font-weight: 700; fill: #f8fafc; }}
  .t-ic-s {{ font-size: 5.8px; fill: #94a3b8; }}
  .t-ic-xs {{ font-size: 5.2px; font-weight: 700; fill: #f8fafc; }}
  .t-enig {{ font-size: 6.2px; font-weight: 700; fill: #fde047; }}
  .t-pad-dark {{ font-size: 6.4px; font-weight: 800; fill: #0f172a; }}
  .t-pin {{ font-size: 5.4px; font-weight: 700; fill: #cbd5e1; }}
  .t-tab {{ font-size: 6.2px; font-weight: 700; fill: #fde68a; }}
  .t-slot {{ font-size: 5.6px; font-weight: 700; fill: #f59e0b; }}
  @media print {{
    .wrap {{ padding: 4px 6px; max-width: none; }}
    h1 {{ font-size: 13.5pt; }}
    .sub {{ font-size: 7.5pt; }}
    .legend {{ font-size: 7pt; padding: 5px 8px; gap: 10px; }}
  }}
</style>
</head>
<body>
<div class="wrap">
  <div class="hdr">
    <div>
      <h1>Key_N_Dock — Rev 0.3 PCB Placement &amp; Routing Preview (True-to-Scale)</h1>
      <div class="sub">Single-Sided Key B.Cu (53 SMT + Hand-Reflow U2) · Split Snap-Off 2.54 mm SWD Tabs · Flat ENIG OLED_FPC · Bare RP2040 Dock (27 SMT)</div>
    </div>
    <div class="sub">Key: 22.5 × 52.0 mm (+8.5 mm SWD Tabs) &nbsp;|&nbsp; Dock: 62.0 × 40.0 mm &nbsp;|&nbsp; 4L ENIG Matte Black</div>
  </div>
  <div class="grid">
    <div class="card card-key">{key_top_svg}</div>
    <div class="card card-key">{key_bot_svg}</div>
    <div class="card card-dock">{dock_top_svg}</div>
  </div>
  <div class="legend">
    <span><span class="dot" style="background:#facc15"></span>ENIG Gold Pads, OLED_FPC &amp; BATT+/−</span>
    <span><span class="dot" style="background:#38bdf8"></span>Bottom (B.Cu) Preview Traces</span>
    <span><span class="dot" style="background:#ef4444"></span>Top (F.Cu) Traces / RF Keep-Out</span>
    <span><span class="dot" style="background:#f59e0b"></span>3.0 mm 1-Way Moat &amp; Routed Tab Slot</span>
    <span><span class="dot" style="background:#92400e"></span>Basic MLCC Caps ($0)</span>
    <span><span class="dot" style="background:#450a0a;border:1px solid #f87171"></span>940 nm IR Optics (15.0 mm Exact Pitch)</span>
    <span><strong>Note:</strong> Bottom view shown un-mirrored (looking through board from top) so X coordinates match Top view &amp; report table. Snap SWD tabs off flush at X=0 before assembly.</span>
  </div>
</div>
</body>
</html>
"""
    OUT_HTML.write_text(html_doc, encoding="utf-8")
    print(f"Wrote preview HTML: {OUT_HTML}")
    export_chrome_previews(OUT_HTML, OUT_PNG, OUT_PDF)


if __name__ == "__main__":
    main()
