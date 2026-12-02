#!/usr/bin/env python3
"""
Key_N_Dock Rev A Unified 100.0 x 100.0 mm Snap-Apart Dev Board Generator.

Generates:
  - hardware/dev_board/key_n_dock_dev.kicad_sch  (KiCad 8 schematic w/ full LCSC properties)
  - hardware/dev_board/key_n_dock_dev.kicad_pcb  (4-layer 100x100mm 1-side F.Cu Economic PCBA)
  - hardware/dev_board/dev_bom_jlc.csv           (JLCPCB Economic PCBA upload BOM)
  - hardware/dev_board/dev_cpl_jlc.csv           (JLCPCB Economic PCBA upload CPL)
  - hardware/dev_board/dev_preview.html          (High-res true-to-scale SVG preview)

Key Dev Half  (Y = 0..53 mm, 100 x 53 mm) + Mouse-Bite Seam (Y = 53..55 mm)
Dock Dev Half (Y = 55..100 mm, 100 x 45 mm)
100% JLCPCB Economic Single-Sided SMT on F.Cu (0603/0805 rework-friendly Basic passives).
"""

from __future__ import annotations

import csv
import uuid
from dataclasses import dataclass, field
from pathlib import Path

OUT_DIR = Path(r"c:\Users\spinn\Desktop\Key_N_Dock\hardware\dev_board")
BOARD_W = 100.0
BOARD_H = 100.0
SEAM_Y0 = 53.0
SEAM_Y1 = 55.0


@dataclass
class Pad:
    num: str
    x: float
    y: float
    w: float
    h: float
    shape: str = "rect"
    thru: bool = False
    drill: float = 0.0
    net: int = 0


@dataclass
class Comp:
    ref: str
    val: str
    lcsc: str
    tier: str      # Basic, Preferred, Extended, DNP
    pkg: str
    x: float
    y: float
    w: float
    h: float
    rot: float = 0.0
    dnp: bool = False
    kind: str = "ic"
    section: str = "KEY"  # KEY or DOCK
    note: str = ""
    pins: int = 2
    net_hint: int = 1


def make_pads(c: Comp) -> list[Pad]:
    pads: list[Pad] = []
    if c.kind in ("cap", "res", "led", "ind"):
        if c.w >= c.h:
            dx = c.w * 0.40
            pw, ph = max(0.55, c.w * 0.34), max(0.75, c.h * 0.95)
            pads = [Pad("1", -dx, 0, pw, ph), Pad("2", dx, 0, pw, ph)]
        else:
            dy = c.h * 0.40
            pw, ph = max(0.75, c.w * 0.95), max(0.55, c.h * 0.34)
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
        for i in range(12):
            yy = -3.4 + i * 0.95
            pads.append(Pad(str(i + 1), -4.6, yy, 0.85, 0.45))
            pads.append(Pad(str(20 + i), 4.6, yy, 0.85, 0.45))
        for i in range(8):
            xx = -3.5 + i * 1.0
            pads.append(Pad(str(35 + i), xx, 7.1, 0.45, 0.85))
    elif c.kind == "usbc":
        # Mounted flush on Left Edge (X=0), opening facing -X
        for i in range(8):
            yy = -2.8 + i * 0.8
            pads.append(Pad(f"A{i+1}", 2.8, yy, 1.1, 0.35))
        for sy in (-4.1, 4.1):
            pads.append(Pad("S1", -1.5, sy, 1.6, 0.9))
            pads.append(Pad("S2", 2.0, sy, 1.6, 0.9))
    elif c.kind == "tact":
        # TS-1187A-B-A-B 5.1x5.1mm 4-pad Basic tactile switch
        for idx, (px, py) in enumerate([(-2.8, -1.8), (2.8, -1.8), (-2.8, 1.8), (2.8, 1.8)], start=1):
            pads.append(Pad(str(idx), px, py, 1.2, 1.0))
    elif c.kind == "sot23_3":
        pads = [Pad("1", -0.95, -0.95, 0.65, 0.75), Pad("2", 0.95, -0.95, 0.65, 0.75), Pad("3", 0.0, 0.95, 0.65, 0.75)]
    elif c.kind == "sot23_6":
        for i in range(3):
            xx = -0.95 + i * 0.95
            pads.append(Pad(str(i + 1), xx, -1.25, 0.55, 0.95))
            pads.append(Pad(str(6 - i), xx, 1.25, 0.55, 0.95))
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
            yy = -1.905 + i * 1.27
            pads.append(Pad(str(i + 1), -2.7, yy, 1.5, 0.6))
            pads.append(Pad(str(8 - i), 2.7, yy, 1.5, 0.6))
    elif c.kind == "rtc":
        for i in range(4):
            xx = -1.05 + i * 0.7
            pads.append(Pad(str(i + 1), xx, -0.65, 0.4, 0.55))
            pads.append(Pad(str(8 - i), xx, 0.65, 0.4, 0.55))
    elif c.kind == "xtal":
        for idx, (sx, sy) in enumerate([(-1.1, -0.8), (1.1, -0.8), (1.1, 0.8), (-1.1, 0.8)], start=1):
            pads.append(Pad(str(idx), sx, sy, 0.95, 0.75))
    elif c.kind == "ir":
        pads = [Pad("1", -c.w * 0.35, 0, 0.85, 1.2), Pad("2", c.w * 0.35, 0, 0.85, 1.2)]
    elif c.kind == "sd":
        # Push-push microSD flush on Right Edge (X=100), card inserts from +X
        for i in range(8):
            yy = -3.85 + i * 1.1
            pads.append(Pad(str(i + 1), -4.9, yy, 1.4, 0.65))
        for sx in (-4.8, 4.8):
            for sy in (-5.3, 5.3):
                pads.append(Pad("SH", sx, sy, 1.6, 1.2))
    elif c.kind == "batt":
        pads = [
            Pad("+", -9.8, 0, 2.8, 3.8),
            Pad("+", 9.8, 0, 2.8, 3.8),
            Pad("-", 0, 0, 6.0, 6.0, shape="circle"),
        ]
    elif c.kind == "hdr_h":
        n = c.pins
        for i in range(n):
            xx = (-(n - 1) / 2.0 + i) * 2.54
            pads.append(Pad(str(i + 1), xx, 0, 1.7, 1.7, shape="rect" if i == 0 else "circle", thru=True, drill=1.0))
    elif c.kind == "hdr_v":
        n = c.pins
        for i in range(n):
            yy = (-(n - 1) / 2.0 + i) * 2.54
            pads.append(Pad(str(i + 1), 0, yy, 1.7, 1.7, shape="rect" if i == 0 else "circle", thru=True, drill=1.0))
    elif c.kind == "tp":
        pads = [Pad("1", 0, 0, 1.8, 1.8, shape="circle", thru=True, drill=1.0)]
    elif c.kind == "fpc":
        for i in range(14):
            xx = (-6.5 + i) * 0.70
            pads.append(Pad(str(i + 1), xx, 0, 0.42, 2.4))
    else:
        pads = [Pad("1", -0.8, 0, 0.7, 0.7), Pad("2", 0.8, 0, 0.7, 0.7)]
    return pads


def build_components() -> list[Comp]:
    comps: list[Comp] = [
        # =====================================================================
        # TOP HALF (Y = 0..53 mm): POCKET KEY DEV BOARD (100% F.Cu SMT)
        # =====================================================================
        # --- Power & Current-Measure Bay (X = 4..34 mm) ---
        Comp("J_AAA", "JST_PH2_AAA", "DNP", "DNP", "PinHeader_1x2_2.54", 12.0, 7.0, 5.1, 2.54, dnp=True, kind="hdr_h", pins=2, section="KEY", note="Polarized 1xAAA / PSU"),
        Comp("U3", "TPS61099DRVR", "C2842395", "Extended", "WSON-6_2x2", 16.0, 15.0, 2.2, 2.2, kind="wson6", section="KEY", note="1xAAA 3.28V 400nA boost"),
        Comp("L1", "2.2uH", "C42455341", "Extended", "L_1008", 11.0, 15.0, 2.5, 2.0, kind="ind", section="KEY", note="Boost inductor"),
        Comp("C_BIN", "10uF", "C19702", "Basic", "C_0603", 11.0, 11.5, 1.6, 0.8, kind="cap", section="KEY"),
        Comp("C_BOUT", "10uF", "C19702", "Basic", "C_0603", 20.5, 15.0, 1.6, 0.8, kind="cap", section="KEY"),
        Comp("R_ADC", "10k", "C25804", "Basic", "R_0603", 21.0, 11.5, 1.6, 0.8, kind="res", section="KEY", note="PA6 AAA_VIN fault R"),
        # TPS61099 3.28V FB divider (3x100k + 10k / 100k = 3.28V using 0603 Basic)
        Comp("R_FB1", "100k", "C25803", "Basic", "R_0603", 16.0, 19.0, 1.6, 0.8, kind="res", section="KEY"),
        Comp("R_FB2", "100k", "C25803", "Basic", "R_0603", 19.0, 19.0, 1.6, 0.8, kind="res", section="KEY"),
        Comp("R_FB3", "100k", "C25803", "Basic", "R_0603", 22.0, 19.0, 1.6, 0.8, kind="res", section="KEY"),
        Comp("R_FB4", "10k", "C25804", "Basic", "R_0603", 25.0, 19.0, 1.6, 0.8, kind="res", section="KEY"),
        Comp("R_FB5", "100k", "C25803", "Basic", "R_0603", 28.0, 19.0, 1.6, 0.8, kind="res", section="KEY"),

        # USB-C Left Edge + 36V OVP Cutoff (ETA7014) + ESD Array (SRV05-4) + Fallback LDO + Dual Ideal-Diode OR
        Comp("J1", "TYPE-C-31-M-12", "C165948", "Extended", "USB_C_16P", 3.7, 36.0, 7.35, 8.94, rot=90, kind="usbc", section="KEY", note="Key USB-C"),
        Comp("U15", "ETA7014S2G", "C7465500", "Extended", "SOT-23-6", 10.5, 28.0, 2.9, 2.8, kind="sot23_6", section="KEY", note="Key USB 36V OVP (5.73V)"),
        Comp("C_OVP1", "100nF", "C14663", "Basic", "C_0603", 6.2, 28.0, 1.6, 0.8, kind="cap", section="KEY", note="50V VBUS ESD/OVP cap"),
        Comp("R_OVP1A", "5.1k", "C23186", "Basic", "R_0603", 10.5, 24.0, 1.6, 0.8, kind="res", section="KEY"),
        Comp("R_OVP1B", "2k", "C22975", "Basic", "R_0603", 13.5, 24.0, 1.6, 0.8, kind="res", section="KEY"),
        Comp("R_OVP1C", "2k", "C22975", "Basic", "R_0603", 16.5, 24.0, 1.6, 0.8, kind="res", section="KEY"),
        Comp("D2", "SRV05-4-P-T7", "C85364", "Preferred", "SOT-23-6", 10.5, 40.0, 2.9, 2.8, kind="sot23_6", section="KEY", note="Key USB +/-15kV ESD"),
        Comp("R_CC1", "5.1k", "C23186", "Basic", "R_0603", 10.5, 34.0, 1.6, 0.8, kind="res", section="KEY"),
        Comp("R_CC2", "5.1k", "C23186", "Basic", "R_0603", 10.5, 36.5, 1.6, 0.8, kind="res", section="KEY"),
        Comp("U4", "XC6206P332MR", "C5446", "Basic", "SOT-23-3", 16.0, 35.0, 2.9, 2.4, kind="sot23_3", section="KEY", note="USB 3.3V Basic LDO"),
        Comp("C_LDO1", "1uF", "C15849", "Basic", "C_0603", 16.0, 39.0, 1.6, 0.8, kind="cap", section="KEY"),
        Comp("U5", "LM66100DCKR", "C2869734", "Extended", "SC70-6", 24.0, 25.0, 2.2, 2.2, kind="sc70_6", section="KEY", note="Ideal Diode #1 (AAA)"),
        Comp("U6", "LM66100DCKR", "C2869734", "Extended", "SC70-6", 24.0, 31.0, 2.2, 2.2, kind="sc70_6", section="KEY", note="Ideal Diode #2 (USB)"),
        Comp("JP_VAULT", "VAULT_I_JMP", "DNP", "DNP", "PinHeader_1x2_2.54", 31.0, 28.0, 2.54, 5.1, dnp=True, kind="hdr_v", pins=2, section="KEY", note="Pop to measure uA sleep"),
        Comp("R_JMP_V", "0R", "C21189", "Basic", "R_0603", 28.0, 28.0, 0.8, 1.6, kind="res", section="KEY", note="Remove to use JP_VAULT"),

        # 4x 22uF 0805 Basic VAULT_3V3 Hold-Up Bank (88uF) + Probe Loops
        Comp("C_H1", "22uF", "C45783", "Basic", "C_0805", 20.0, 44.0, 2.0, 1.25, kind="cap", section="KEY"),
        Comp("C_H2", "22uF", "C45783", "Basic", "C_0805", 23.5, 44.0, 2.0, 1.25, kind="cap", section="KEY"),
        Comp("C_H3", "22uF", "C45783", "Basic", "C_0805", 27.0, 44.0, 2.0, 1.25, kind="cap", section="KEY"),
        Comp("C_H4", "22uF", "C45783", "Basic", "C_0805", 30.5, 44.0, 2.0, 1.25, kind="cap", section="KEY"),
        Comp("TP_V33", "TP_VAULT_3V3", "DNP", "DNP", "TestPoint_1.8mm", 11.2, 44.0, 2.0, 2.0, dnp=True, kind="tp", section="KEY"),
        Comp("TP_KGND", "TP_GND", "DNP", "DNP", "TestPoint_1.8mm", 16.2, 44.0, 2.0, 2.0, dnp=True, kind="tp", section="KEY"),

        # --- Center Trusted Vault Core (X = 36..65 mm) ---
        Comp("U1", "STM32L431CCT6", "C486681", "Extended", "LQFP-48_7x7", 49.5, 22.0, 9.2, 9.2, kind="lqfp48", section="KEY", note="Trusted Vault MCU (NO USB)"),
        Comp("C_M1", "100nF", "C14663", "Basic", "C_0603", 42.5, 19.0, 1.6, 0.8, kind="cap", section="KEY"),
        Comp("C_M2", "100nF", "C14663", "Basic", "C_0603", 42.5, 22.0, 1.6, 0.8, kind="cap", section="KEY"),
        Comp("C_M3", "100nF", "C14663", "Basic", "C_0603", 42.5, 25.0, 1.6, 0.8, kind="cap", section="KEY"),
        Comp("C_M4", "1uF", "C15849", "Basic", "C_0603", 56.5, 22.0, 1.6, 0.8, kind="cap", section="KEY"),

        # OLED 4-Pin Header + Optional Bare OLED_FPC + SWD Vault + Logic Analyzer Header
        Comp("J_KOLED", "KEY_OLED_I2C", "DNP", "DNP", "PinHeader_1x4_2.54", 47.0, 5.5, 10.2, 2.54, dnp=True, kind="hdr_h", pins=4, section="KEY", note="0.96in I2C OLED header"),
        Comp("J_SWD_V", "SWD_VAULT", "DNP", "DNP", "PinHeader_1x5_2.54", 30.0, 5.5, 12.7, 2.54, dnp=True, kind="hdr_h", pins=5, section="KEY", note="STM32 SWD 1x5"),
        Comp("J_LA_K", "LA_KEY_8P", "DNP", "DNP", "PinHeader_1x8_2.54", 49.5, 11.5, 20.32, 2.54, dnp=True, kind="hdr_h", pins=8, section="KEY", note="TX,CEN,UEN,SCL,SDA,ITX,ICMP,GND"),
        Comp("OLED_FPC", "OLED_FPC_OPT", "DNP", "DNP", "FPC_14P_0.7mm", 60.0, 5.5, 9.6, 2.6, dnp=True, kind="fpc", section="KEY", note="Optional bare OLED FPC test"),

        # RTC RV-3028 + 4x22uF VBACKUP + ATECC608B + I2C Pull-Ups
        Comp("U11", "RV-3028-C7", "C3019759", "Extended", "SMD3215-8P", 42.0, 31.0, 3.2, 1.6, kind="rtc", section="KEY", note="1ppm 45nA UTC RTC"),
        Comp("U12", "ATECC608B", "C17561150", "Extended", "UDFN-8", 50.0, 31.0, 2.2, 3.0, kind="udfn8", section="KEY", note="HW Secure Element"),
        Comp("R_I2C1", "4.7k", "C23162", "Basic", "R_0603", 55.5, 29.8, 1.6, 0.8, kind="res", section="KEY"),
        Comp("R_I2C2", "4.7k", "C23162", "Basic", "R_0603", 55.5, 32.2, 1.6, 0.8, kind="res", section="KEY"),
        Comp("C_VB1", "22uF", "C45783", "Basic", "C_0805", 38.0, 35.5, 2.0, 1.25, kind="cap", section="KEY"),
        Comp("C_VB2", "22uF", "C45783", "Basic", "C_0805", 41.5, 35.5, 2.0, 1.25, kind="cap", section="KEY"),
        Comp("C_VB3", "22uF", "C45783", "Basic", "C_0805", 45.0, 35.5, 2.0, 1.25, kind="cap", section="KEY"),
        Comp("C_VB4", "22uF", "C45783", "Basic", "C_0805", 48.5, 35.5, 2.0, 1.25, kind="cap", section="KEY"),

        # 3x Key UI Buttons (UP / SEL / DN) + 1k ESD Series Resistors (ALL Basic $0!) + Vault LED
        Comp("SW_UP", "UP", "C318884", "Basic", "SW_TS1187A", 39.5, 42.0, 5.1, 5.1, kind="tact", section="KEY"),
        Comp("SW_SEL", "SELECT", "C318884", "Basic", "SW_TS1187A", 47.0, 42.0, 5.1, 5.1, kind="tact", section="KEY"),
        Comp("SW_DN", "DOWN", "C318884", "Basic", "SW_TS1187A", 54.5, 42.0, 5.1, 5.1, kind="tact", section="KEY"),
        Comp("R_B1", "1k", "C21190", "Basic", "R_0603", 39.5, 38.0, 1.6, 0.8, kind="res", section="KEY", note="SW_UP ESD R"),
        Comp("R_B2", "1k", "C21190", "Basic", "R_0603", 47.0, 38.0, 1.6, 0.8, kind="res", section="KEY", note="SW_SEL ESD R"),
        Comp("R_B3", "1k", "C21190", "Basic", "R_0603", 54.5, 38.0, 1.6, 0.8, kind="res", section="KEY", note="SW_DN ESD R"),
        Comp("LED_V", "KT-0603R", "C2286", "Basic", "LED_0603", 60.5, 22.0, 1.6, 0.8, kind="led", section="KEY"),
        Comp("R_LV", "1k", "C21190", "Basic", "R_0603", 60.5, 25.0, 1.6, 0.8, kind="res", section="KEY"),

        # --- Key Bottom 15.00 mm Optical IR Port (Centered at X=50.0, facing seam Y=53) ---
        Comp("D1", "XYC-IR26C-LX4", "C2693592", "Extended", "IR_1206_Side", 42.5, 51.6, 3.2, 1.6, kind="ir", section="KEY", note="Key IR_TX (-7.5mm)"),
        Comp("U13", "DRV5032", "C140921", "Extended", "SOT-23-3", 50.0, 48.5, 2.9, 2.4, kind="sot23_3", section="KEY", note="Hall Dock Interlock"),
        Comp("Q1", "VEMT2023SLX01", "C2843576", "Extended", "VEMT_SideLook", 57.5, 51.2, 2.3, 2.55, kind="ir", section="KEY", note="Key IR_RX (+7.5mm)"),
        Comp("Q2", "BSS138", "C7420339", "Preferred", "SOT-23-3", 36.5, 49.0, 2.9, 2.4, kind="sot23_3", section="KEY", note="Key IR_TX drv"),
        Comp("R_KIR", "100R", "C22775", "Basic", "R_0603", 36.5, 45.8, 1.6, 0.8, kind="res", section="KEY"),
        Comp("Q4", "AO3401A", "C15127", "Basic", "SOT-23-3", 55.0, 35.5, 2.9, 2.4, kind="sot23_3", section="KEY", note="Hall IR_PWR gate"),
        Comp("Q5", "AO3401A", "C15127", "Basic", "SOT-23-3", 61.0, 35.5, 2.9, 2.4, kind="sot23_3", section="KEY", note="Vault IR_RX_EN"),
        Comp("U14", "TLV3201", "C130037", "Extended", "SC70-5", 62.5, 42.5, 2.2, 2.2, kind="sc70_6", section="KEY", note="Key IR comparator"),
        Comp("R_KTH1", "10k", "C25804", "Basic", "R_0603", 62.5, 46.2, 1.6, 0.8, kind="res", section="KEY", note="Swap to tune IR thresh"),
        Comp("R_KTH2", "10k", "C25804", "Basic", "R_0603", 62.5, 48.4, 1.6, 0.8, kind="res", section="KEY", note="Swap to tune IR thresh"),
        Comp("R_KLD", "2k", "C22975", "Basic", "R_0603", 62.5, 50.6, 1.6, 0.8, kind="res", section="KEY", note="PT load R"),
        Comp("TP_KIRA", "TP_KIR_ANA", "DNP", "DNP", "TestPoint_1.8mm", 59.0, 46.5, 2.0, 2.0, dnp=True, kind="tp", section="KEY", note="Scope raw Key IR"),

        # --- Vertical 5.0 mm 1-Way Isolation Moat (X = 67..72 mm) ---
        Comp("U7", "TPS22919DCKR", "C2149796", "Extended", "SC70-6", 69.5, 14.0, 2.2, 2.2, kind="sc70_6", section="KEY", note="COMMS_3V3 24R QOD"),
        Comp("U8", "TPS22919DCKR", "C2149796", "Extended", "SC70-6", 69.5, 21.0, 2.2, 2.2, kind="sc70_6", section="KEY", note="COMMS_VBUS 24R QOD"),
        Comp("U10", "TS3USB221ERSER", "C129313", "Extended", "UQFN-10", 69.5, 28.0, 2.2, 2.0, kind="qfn10", section="KEY", note="USB D+/D- Ioff mux"),
        Comp("U9", "SN74LVC1G125", "C7598677", "Extended", "DFN-6", 69.5, 34.5, 1.8, 1.4, kind="wson6", section="KEY", note="1-Way Ioff data diode"),
        Comp("Q3", "BSS138", "C7420339", "Preferred", "SOT-23-3", 69.5, 41.0, 2.9, 2.4, kind="sot23_3", section="KEY", note="USB_EN OE# inv"),
        Comp("R_PD1", "100k", "C25803", "Basic", "R_0603", 69.5, 45.5, 1.6, 0.8, kind="res", section="KEY"),
        Comp("R_PD2", "100k", "C25803", "Basic", "R_0603", 69.5, 48.0, 1.6, 0.8, kind="res", section="KEY"),

        # --- Untrusted Comms Bay (X = 75..98 mm, 0.00 V Idle) ---
        Comp("U2", "MDBT50Q-1MV2", "DNP", "DNP", "Raytac_MDBT50Q", 86.5, 7.8, 10.5, 15.5, dnp=True, kind="module", section="KEY", note="Hand-reflow nRF52840 (top 3.8mm RF keepout)"),
        Comp("JP_COMMS", "COMMS_I_JMP", "DNP", "DNP", "PinHeader_1x2_2.54", 77.0, 14.0, 2.54, 5.1, dnp=True, kind="hdr_v", pins=2, section="KEY", note="Verify 0.00V & uA"),
        Comp("R_JMP_C", "0R", "C21189", "Basic", "R_0603", 74.2, 14.0, 0.8, 1.6, kind="res", section="KEY"),
        Comp("C_C1", "1uF", "C15849", "Basic", "C_0603", 77.0, 21.0, 1.6, 0.8, kind="cap", section="KEY"),
        Comp("C_C2", "100nF", "C14663", "Basic", "C_0603", 77.0, 24.0, 1.6, 0.8, kind="cap", section="KEY"),
        Comp("LED_C", "KT-0603R", "C2286", "Basic", "LED_0603", 82.0, 21.0, 1.6, 0.8, kind="led", section="KEY"),
        Comp("R_LC", "1k", "C21190", "Basic", "R_0603", 82.0, 24.0, 1.6, 0.8, kind="res", section="KEY"),
        Comp("J_SWD_C", "SWD_COMMS", "DNP", "DNP", "PinHeader_1x5_2.54", 86.5, 31.5, 12.7, 2.54, dnp=True, kind="hdr_h", pins=5, section="KEY", note="nRF52840 SWD 1x5"),
        Comp("J_LA_C", "LA_COMMS_4P", "DNP", "DNP", "PinHeader_1x4_2.54", 86.5, 39.0, 10.2, 2.54, dnp=True, kind="hdr_h", pins=4, section="KEY", note="C3V3,CVBUS,CRX,GND"),
        Comp("TP_C33", "TP_COMMS_3V3", "DNP", "DNP", "TestPoint_1.8mm", 78.0, 46.5, 2.0, 2.0, dnp=True, kind="tp", section="KEY"),
        Comp("TP_CVB", "TP_COMMS_VBUS", "DNP", "DNP", "TestPoint_1.8mm", 84.0, 46.5, 2.0, 2.0, dnp=True, kind="tp", section="KEY"),
        Comp("TP_CGND", "TP_CGND", "DNP", "DNP", "TestPoint_1.8mm", 90.0, 46.5, 2.0, 2.0, dnp=True, kind="tp", section="KEY"),

        # =====================================================================
        # BOTTOM HALF (Y = 55..100 mm): STANDALONE OPTICAL DOCK DEV BOARD
        # =====================================================================
        # --- Left RP2040 + USB-C (36V OVP + ESD) + QSPI Flash + Crystal (X = 0..35 mm) ---
        Comp("J101", "TYPE-C-31-M-12", "C165948", "Extended", "USB_C_16P", 3.7, 73.0, 7.35, 8.94, rot=90, kind="usbc", section="DOCK", note="Dock USB-C"),
        Comp("U106", "ETA7014S2G", "C7465500", "Extended", "SOT-23-6", 5.2, 65.5, 2.9, 2.8, kind="sot23_6", section="DOCK", note="Dock USB 36V OVP (5.73V)"),
        Comp("C_OVP2", "100nF", "C14663", "Basic", "C_0603", 10.5, 67.2, 1.6, 0.8, kind="cap", section="DOCK", note="50V VBUS ESD/OVP cap"),
        Comp("R_OVP2A", "5.1k", "C23186", "Basic", "R_0603", 10.5, 58.2, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("R_OVP2B", "2k", "C22975", "Basic", "R_0603", 13.5, 58.2, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("R_OVP2C", "2k", "C22975", "Basic", "R_0603", 16.5, 58.2, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("D102", "SRV05-4-P-T7", "C85364", "Preferred", "SOT-23-6", 5.2, 80.5, 2.9, 2.8, kind="sot23_6", section="DOCK", note="Dock USB +/-15kV ESD"),
        Comp("R101A", "5.1k", "C23186", "Basic", "R_0603", 10.5, 69.5, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("R101B", "5.1k", "C23186", "Basic", "R_0603", 10.5, 72.0, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("R104A", "27R", "C25190", "Preferred", "R_0603", 10.5, 74.5, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("R104B", "27R", "C25190", "Preferred", "R_0603", 10.5, 77.0, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("U103", "AP2112K-3.3", "C23380830", "Extended", "SOT-23-5", 10.5, 63.0, 2.9, 2.4, kind="sc70_6", section="DOCK", note="3.3V 600mA Dock LDO"),
        Comp("C101A", "10uF", "C19702", "Basic", "C_0603", 15.5, 61.5, 1.6, 0.8, kind="cap", section="DOCK"),
        Comp("C101B", "10uF", "C19702", "Basic", "C_0603", 15.5, 64.5, 1.6, 0.8, kind="cap", section="DOCK"),

        Comp("U101", "RP2040", "C2040", "Extended", "LQFN-56_7x7", 23.0, 75.0, 8.0, 8.0, kind="qfn56", section="DOCK", note="Bare RP2040 Dock MCU"),
        Comp("U102", "W25Q16JVSSIQ", "C82317", "Extended", "SOIC-8", 23.0, 62.5, 6.2, 5.4, kind="soic8", section="DOCK", note="2MB 3.3V QSPI Flash ($0.60)"),
        Comp("Y101", "12MHz", "C9002", "Basic", "XTAL_3225", 23.0, 85.0, 3.2, 2.5, kind="xtal", section="DOCK", note="Basic $0 12MHz"),
        Comp("C_X1", "15pF", "C1644", "Basic", "C_0603", 18.5, 85.0, 1.6, 0.8, kind="cap", section="DOCK"),
        Comp("C_X2", "15pF", "C1644", "Basic", "C_0603", 27.5, 85.0, 1.6, 0.8, kind="cap", section="DOCK"),
        Comp("C102A", "100nF", "C14663", "Basic", "C_0603", 15.5, 73.0, 1.6, 0.8, kind="cap", section="DOCK"),
        Comp("C102B", "100nF", "C14663", "Basic", "C_0603", 15.5, 76.0, 1.6, 0.8, kind="cap", section="DOCK"),
        Comp("C102C", "100nF", "C14663", "Basic", "C_0603", 30.5, 73.0, 1.6, 0.8, kind="cap", section="DOCK"),
        Comp("C102D", "100nF", "C14663", "Basic", "C_0603", 30.5, 76.0, 1.6, 0.8, kind="cap", section="DOCK"),
        Comp("SW_BOOT", "BOOTSEL", "C318884", "Basic", "SW_TS1187A", 11.5, 86.0, 5.1, 5.1, kind="tact", section="DOCK", note="RP2040 UF2 flash"),
        Comp("J_SWD_D", "SWD_DOCK", "DNP", "DNP", "PinHeader_1x3_2.54", 11.5, 94.5, 7.62, 2.54, dnp=True, kind="hdr_h", pins=3, section="DOCK", note="RP2040 SWD"),
        Comp("J_LA_D", "LA_DOCK_8P", "DNP", "DNP", "PinHeader_1x8_2.54", 31.0, 94.5, 20.32, 2.54, dnp=True, kind="hdr_h", pins=8, section="DOCK", note="IRTX,IRCMP,SCK,MOSI,MISO,CS,SCL,GND"),

        # --- Center 15.00 mm Top-View Optical Baffle Zone (X = 42.5 & 57.5, Y = 71.0) ---
        Comp("Q101", "VEMT2020X01", "C129153", "Extended", "VEMT_TopView", 42.5, 71.0, 2.3, 2.3, kind="ir", section="DOCK", note="Dock IR_RX (-7.5mm)"),
        Comp("D101", "VSMY2940GX01", "C3202699", "Extended", "VSMY_TopView", 57.5, 71.0, 2.3, 2.3, kind="ir", section="DOCK", note="Dock IR_TX (+7.5mm)"),
        Comp("U105", "TLV3201", "C130037", "Extended", "SC70-5", 42.5, 80.5, 2.2, 2.2, kind="sc70_6", section="DOCK", note="Dock IR comparator"),
        Comp("R_DTH1", "10k", "C25804", "Basic", "R_0603", 46.5, 80.5, 1.6, 0.8, kind="res", section="DOCK", note="Swap to tune Dock IR"),
        Comp("R_DTH2", "10k", "C25804", "Basic", "R_0603", 46.5, 83.0, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("R_DLD", "2k", "C22975", "Basic", "R_0603", 38.5, 80.5, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("TP_DIRA", "TP_DIR_ANA", "DNP", "DNP", "TestPoint_1.8mm", 38.5, 84.5, 2.0, 2.0, dnp=True, kind="tp", section="DOCK", note="Scope raw Dock IR"),
        Comp("Q102", "BSS138", "C7420339", "Preferred", "SOT-23-3", 57.5, 80.5, 2.9, 2.4, kind="sot23_3", section="DOCK", note="Dock IR_TX drv"),
        Comp("R_DIR", "100R", "C22775", "Basic", "R_0603", 57.5, 84.5, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("LED_D", "KT-0603R", "C2286", "Basic", "LED_0603", 51.5, 80.5, 1.6, 0.8, kind="led", section="DOCK"),
        Comp("R_LD", "1k", "C21190", "Basic", "R_0603", 51.5, 83.0, 1.6, 0.8, kind="res", section="DOCK"),

        # --- Right Storage, RTC, CR2032, OLED & Buttons (X = 66..100 mm) ---
        Comp("J102", "Molex_503398", "C428492", "Extended", "microSD_PushPush", 94.0, 68.2, 11.0, 11.5, rot=90, kind="sd", section="DOCK", note="Right-edge push-push SD"),
        Comp("C_SD1", "10uF", "C19702", "Basic", "C_0603", 85.0, 66.5, 1.6, 0.8, kind="cap", section="DOCK", note="SD hot-plug bulk cap"),
        Comp("C_SD2", "100nF", "C14663", "Basic", "C_0603", 85.0, 69.0, 1.6, 0.8, kind="cap", section="DOCK", note="SD VDD decoupling"),
        Comp("U104", "RV-3028-C7", "C3019759", "Extended", "SMD3215-8P", 73.0, 63.0, 3.2, 1.6, kind="rtc", section="DOCK", note="Dock 1ppm UTC RTC"),
        Comp("R_DI2C1", "4.7k", "C23162", "Basic", "R_0603", 73.0, 66.5, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("R_DI2C2", "4.7k", "C23162", "Basic", "R_0603", 73.0, 69.0, 1.6, 0.8, kind="res", section="DOCK"),
        Comp("R_BT1", "1k", "C21190", "Basic", "R_0603", 77.5, 69.0, 1.6, 0.8, kind="res", section="DOCK", note="CR2032 fault-limit R"),
        Comp("BT101", "CR2032-BS-6", "C22363833", "Extended", "CR2032_SMD", 84.5, 84.5, 20.0, 20.0, kind="batt", section="DOCK", note="10yr RTC coin cell"),
        Comp("SW_RST", "RESTORE", "C318884", "Basic", "SW_TS1187A", 67.5, 83.0, 5.1, 5.1, kind="tact", section="DOCK"),
        Comp("SW_MSC", "USB_MSC", "C318884", "Basic", "SW_TS1187A", 67.5, 91.5, 5.1, 5.1, kind="tact", section="DOCK"),
        Comp("R_B101", "1k", "C21190", "Basic", "R_0603", 62.5, 83.0, 1.6, 0.8, kind="res", section="DOCK", note="SW_RST ESD R"),
        Comp("R_B102", "1k", "C21190", "Basic", "R_0603", 62.5, 91.5, 1.6, 0.8, kind="res", section="DOCK", note="SW_MSC ESD R"),
        Comp("J_DOLED", "DOCK_OLED_I2C", "DNP", "DNP", "PinHeader_1x4_2.54", 54.5, 94.5, 10.2, 2.54, dnp=True, kind="hdr_h", pins=4, section="DOCK", note="Dock 0.96in I2C OLED"),
    ]
    return comps


def check_collisions(comps: list[Comp], margin: float = 0.30) -> None:
    issues: list[str] = []
    for c in comps:
        x0, x1 = c.x - c.w / 2, c.x + c.w / 2
        y0, y1 = c.y - c.h / 2, c.y + c.h / 2
        if x0 < -0.2 or x1 > BOARD_W + 0.2 or y0 < -0.2 or y1 > BOARD_H + 0.2:
            issues.append(f"{c.ref} outside 100x100 board: X=[{x0:.2f},{x1:.2f}] Y=[{y0:.2f},{y1:.2f}]")
        # Ensure nothing crosses the snap-apart seam Y = 53..55
        if y0 < SEAM_Y1 and y1 > SEAM_Y0:
            issues.append(f"{c.ref} crosses snap-apart seam Y=[53,55]: Y=[{y0:.2f},{y1:.2f}]")
    for i in range(len(comps)):
        for j in range(i + 1, len(comps)):
            a, b = comps[i], comps[j]
            dx = abs(a.x - b.x)
            dy = abs(a.y - b.y)
            if dx < (a.w + b.w) / 2 + margin and dy < (a.h + b.h) / 2 + margin:
                issues.append(f"OVERLAP: {a.ref} ({a.x},{a.y}) vs {b.ref} ({b.x},{b.y})")
    if issues:
        raise RuntimeError("Dev Board collision check FAILED:\n  " + "\n  ".join(issues))
    print(f"[DEV_BOARD] Courtyard collision check PASSED ({len(comps)} parts, 0 overlaps, seam clear)")


def write_kicad_sch(path: Path, comps: list[Comp]) -> None:
    """Emit a clean, valid KiCad 8 schematic containing every component & LCSC property."""
    lines = [
        '(kicad_sch (version 20231120) (generator "key_n_dock_dev_gen")',
        f'  (uuid "{uuid.uuid4()}")',
        '  (paper "A3")',
        '  (title_block',
        '    (title "Key_N_Dock Rev A — 100x100mm Snap-Apart Dev Board")',
        '    (rev "Rev A (0.3)")',
        '    (comment 1 "Single-Sided JLCPCB Economic PCBA (F.Cu Only, 0603/0805 Basic Passives)")',
        '    (comment 2 "Top Half: Key Dev (STM32L431 + 1-Way Moat + nRF52840) | Bottom Half: Dock Dev (RP2040)")',
        '  )',
        '  (lib_symbols',
        '    (symbol "knd:Generic" (in_bom yes) (on_board yes)',
        '      (property "Reference" "U" (at 0 2.54 0) (effects (font (size 1.27 1.27))))',
        '      (property "Value" "Generic" (at 0 -2.54 0) (effects (font (size 1.27 1.27))))',
        '      (symbol "Generic_0_1" (rectangle (start -5.08 2.54) (end 5.08 -2.54) (stroke (width 0.254) (type default)) (fill (type background))))',
        '    )',
        '  )',
    ]
    # Place symbols in tidy schematic columns by section (KEY left, DOCK right)
    key_idx, dock_idx = 0, 0
    for c in comps:
        if c.section == "KEY":
            col = key_idx // 16
            row = key_idx % 16
            sx = 30.48 + col * 50.8
            sy = 25.4 + row * 12.7
            key_idx += 1
        else:
            col = dock_idx // 16
            row = dock_idx % 16
            sx = 254.0 + col * 50.8
            sy = 25.4 + row * 12.7
            dock_idx += 1
        dnp_flag = "yes" if c.dnp else "no"
        lines.extend([
            f'  (symbol (lib_id "knd:Generic") (at {sx:.2f} {sy:.2f} 0) (unit 1) (in_bom yes) (on_board yes) (dnp {dnp_flag}) (uuid "{uuid.uuid4()}")',
            f'    (property "Reference" "{c.ref}" (at {sx:.2f} {sy-3.2:.2f} 0) (effects (font (size 1.27 1.27))))',
            f'    (property "Value" "{c.val}" (at {sx:.2f} {sy+3.2:.2f} 0) (effects (font (size 1.27 1.27))))',
            f'    (property "Footprint" "knd:{c.pkg}" (at {sx:.2f} {sy:.2f} 0) (effects (font (size 1.0 1.0)) hide))',
            f'    (property "LCSC" "{c.lcsc}" (at {sx:.2f} {sy:.2f} 0) (effects (font (size 1.0 1.0)) hide))',
            f'    (property "Notes" "{c.note}" (at {sx:.2f} {sy:.2f} 0) (effects (font (size 1.0 1.0)) hide))',
            '  )',
        ])
    lines.append(")")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Wrote KiCad Schematic: {path}")


def write_kicad_pcb(
    path: Path,
    comps: list[Comp],
    traces: list[tuple[float, float, float, float, float, str, int]],
    vias: list[tuple[float, float, float, float]],
    mounting_holes: list[tuple[float, float]],
    mouse_bites: list[tuple[float, float]],
) -> None:
    lines = [
        '(kicad_pcb (version 20240108) (generator "key_n_dock_dev_gen")',
        '  (general (thickness 1.6))',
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
        '  (net 7 "DOCK_3V3")',
        '  (net 8 "IR_SIG")',
        # Outer 100x100 board outline
        f'  (gr_rect (start 0 0) (end {BOARD_W:.2f} {BOARD_H:.2f}) (stroke (width 0.15) (type solid)) (layer "Edge.Cuts"))',
        # Snap-apart routed slots along Y=53..55 (leaving 3x 6mm mouse-bite bridges at X=18, 50, 82)
        '  (gr_rect (start 0.00 53.00) (end 15.00 55.00) (stroke (width 0.15) (type solid)) (layer "Edge.Cuts"))',
        '  (gr_rect (start 21.00 53.00) (end 47.00 55.00) (stroke (width 0.15) (type solid)) (layer "Edge.Cuts"))',
        '  (gr_rect (start 53.00 53.00) (end 79.00 55.00) (stroke (width 0.15) (type solid)) (layer "Edge.Cuts"))',
        '  (gr_rect (start 85.00 53.00) (end 100.00 55.00) (stroke (width 0.15) (type solid)) (layer "Edge.Cuts"))',
        # All-layer RF Keep-Out under MDBT50Q top 3.8mm ceramic antenna
        f'  (zone (net 0) (net_name "") (layers "F.Cu" "In1.Cu" "In2.Cu" "B.Cu") (uuid "{uuid.uuid4()}")'
        ' (keepout (tracks not_allowed) (vias not_allowed) (pads not_allowed) (copperpour not_allowed) (footprints allowed))'
        ' (polygon (pts (xy 80.50 0.00) (xy 92.50 0.00) (xy 92.50 3.80) (xy 80.50 3.80))))',
    ]

    # M3 mounting holes + mouse-bite NPTH drills (board_only so DFM ignores them as SMT parts)
    for idx, (mx, my) in enumerate(mounting_holes, start=1):
        lines.append(
            f'  (footprint "knd:MountingHole_M3" (layer "F.Cu") (at {mx:.2f} {my:.2f}) (attr board_only exclude_from_pos_files exclude_from_bom)'
            f' (pad "" np_thru_hole circle (at 0 0) (size 3.20 3.20) (drill 3.20) (layers "*.Cu" "*.Mask")))'
        )
    mb_pads = " ".join(
        f'(pad "" np_thru_hole circle (at {bx:.2f} {by:.2f}) (size 0.55 0.55) (drill 0.55) (layers "*.Cu" "*.Mask"))'
        for bx, by in mouse_bites
    )
    lines.append(f'  (footprint "knd:MouseBites_Seam" (layer "F.Cu") (at 0 0) (attr board_only exclude_from_pos_files exclude_from_bom) {mb_pads})')

    for c in comps:
        pads = make_pads(c)
        attr = " (attr smd exclude_from_pos_files exclude_from_bom)" if c.dnp else " (attr smd)"
        lines.append(f'  (footprint "knd:{c.pkg}" (layer "F.Cu") (at {c.x:.2f} {c.y:.2f} {c.rot:.0f}){attr}')
        lines.append(f'    (fp_text reference "{c.ref}" (at 0 {-c.h/2 - 0.8:.2f}) (layer "F.SilkS") (effects (font (size 0.9 0.9) (thickness 0.16))))')
        lines.append(f'    (fp_text value "{c.val}" (at 0 {c.h/2 + 0.8:.2f}) (layer "F.SilkS") (effects (font (size 0.7 0.7) (thickness 0.16))))')
        lines.append(f'    (fp_rect (start {-c.w/2:.2f} {-c.h/2:.2f}) (end {c.w/2:.2f} {c.h/2:.2f}) (stroke (width 0.16) (type solid)) (layer "F.SilkS"))')
        for p in pads:
            if p.thru:
                lines.append(f'    (pad "{p.num}" thru_hole {p.shape} (at {p.x:.2f} {p.y:.2f}) (size {p.w:.2f} {p.h:.2f}) (drill {p.drill:.2f}) (layers "*.Cu" "*.Mask"))')
            else:
                lines.append(f'    (pad "{p.num}" smd {p.shape} (at {p.x:.2f} {p.y:.2f}) (size {p.w:.2f} {p.h:.2f}) (layers "F.Cu" "F.Paste" "F.Mask"))')
        lines.append("  )")

    for x0, y0, x1, y1, width, layer, net in traces:
        lines.append(f'  (segment (start {x0:.2f} {y0:.2f}) (end {x1:.2f} {y1:.2f}) (width {width:.3f}) (layer "{layer}") (net {net}))')

    for vx, vy, size, drill in vias:
        lines.append(f'  (via (at {vx:.2f} {vy:.2f}) (size {size:.2f}) (drill {drill:.2f}) (layers "F.Cu" "B.Cu") (net 1))')

    lines.append(")")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Wrote KiCad PCB: {path}")


def write_jlc_files(comps: list[Comp]) -> tuple[int, int, int]:
    groups: dict[tuple[str, str, str], list[str]] = {}
    ext_lcsc: set[str] = set()
    basic_lcsc: set[str] = set()
    smt_count = 0

    for c in comps:
        if c.dnp or c.lcsc == "DNP":
            continue
        smt_count += 1
        key = (c.val, c.pkg, c.lcsc)
        groups.setdefault(key, []).append(c.ref)
        if c.tier == "Extended":
            ext_lcsc.add(c.lcsc)
        else:
            basic_lcsc.add(c.lcsc)

    bom_path = OUT_DIR / "dev_bom_jlc.csv"
    with open(bom_path, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (val, pkg, lcsc), refs in groups.items():
            w.writerow([val, ", ".join(refs), pkg, lcsc])

    cpl_path = OUT_DIR / "dev_cpl_jlc.csv"
    with open(cpl_path, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for c in comps:
            if c.dnp or c.lcsc == "DNP":
                continue
            w.writerow([c.ref, f"{c.x:.2f}mm", f"{c.y:.2f}mm", "Top", f"{int(c.rot)}"])

    print(f"Wrote JLCPCB BOM/CPL: {smt_count} SMT parts | {len(basic_lcsc)} Basic/Pref ($0) | {len(ext_lcsc)} unique Extended (${len(ext_lcsc)*3:.2f} feeder fees)")
    return smt_count, len(basic_lcsc), len(ext_lcsc)


def render_preview_html(
    comps: list[Comp],
    traces: list[tuple[float, float, float, float, float, str, int]],
    vias: list[tuple[float, float, float, float]],
    mounting_holes: list[tuple[float, float]],
    mouse_bites: list[tuple[float, float]],
    smt_count: int,
    n_basic: int,
    n_ext: int,
) -> None:
    scale = 7.4  # 100mm -> 740px crisp true-to-scale render
    pl, pt, pr, pb = 38, 36, 24, 30
    sw = BOARD_W * scale + pl + pr
    sh = BOARD_H * scale + pt + pb

    def tx(x: float) -> float:
        return pl + x * scale

    def ty(y: float) -> float:
        return pt + y * scale

    out = [
        f'<svg viewBox="0 0 {sw:.1f} {sh:.1f}" width="{sw:.0f}" height="{sh:.0f}" xmlns="http://www.w3.org/2000/svg">',
        '<defs>',
        '<pattern id="rfh" width="6" height="6" patternTransform="rotate(45 0 0)" patternUnits="userSpaceOnUse"><line x1="0" y1="0" x2="0" y2="6" stroke="#ef4444" stroke-width="1.4"/></pattern>',
        '<pattern id="moath" width="6" height="6" patternTransform="rotate(-45 0 0)" patternUnits="userSpaceOnUse"><line x1="0" y1="0" x2="0" y2="6" stroke="#f59e0b" stroke-width="1.0" opacity="0.65"/></pattern>',
        '</defs>',
        # Outer 100x100 matte-black PCB
        f'<rect x="{pl}" y="{pt}" width="{BOARD_W*scale:.1f}" height="{BOARD_H*scale:.1f}" rx="8" fill="#141b23" stroke="#eab308" stroke-width="2.0"/>',
    ]

    # 10 mm subtle grid + rulers
    for g in range(10, 100, 10):
        out.append(f'<line x1="{tx(g):.1f}" y1="{pt}" x2="{tx(g):.1f}" y2="{pt+BOARD_H*scale:.1f}" stroke="#1f2a37" stroke-width="0.7"/>')
        out.append(f'<line x1="{pl}" y1="{ty(g):.1f}" x2="{pl+BOARD_W*scale:.1f}" y2="{ty(g):.1f}" stroke="#1f2a37" stroke-width="0.7"/>')
    for g in range(0, 101, 10):
        out.append(f'<text x="{tx(g):.1f}" y="{pt+BOARD_H*scale+15:.1f}" text-anchor="middle" class="tr">{g}</text>')
        out.append(f'<text x="{pl-8:.1f}" y="{ty(g)+3:.1f}" text-anchor="end" class="tr">{g}</text>')
    out.append(f'<text x="{pl+BOARD_W*scale/2:.1f}" y="{sh-4:.1f}" text-anchor="middle" class="td">100.0 mm (X) — Single JLCPCB 4-Layer Base Price Tier</text>')
    out.append(f'<text x="12" y="{pt+BOARD_H*scale/2:.1f}" text-anchor="middle" transform="rotate(-90 12 {pt+BOARD_H*scale/2:.1f})" class="td">100.0 mm (Y) — Key Half (53 mm) + Snap Seam + Dock Half (45 mm)</text>')

    # Zone labels
    out.append(f'<text x="{tx(19):.1f}" y="{ty(2.6):.1f}" text-anchor="middle" class="tz">KEY POWER &amp; IDEAL-DIODE OR</text>')
    out.append(f'<text x="{tx(49.5):.1f}" y="{ty(2.6):.1f}" text-anchor="middle" class="tz">KEY TRUSTED VAULT (STM32L431)</text>')
    out.append(f'<text x="{tx(82.5):.1f}" y="{ty(51.2):.1f}" text-anchor="middle" class="tz-a">UNTRUSTED COMMS (0.00V IDLE)</text>')
    out.append(f'<text x="{tx(20):.1f}" y="{ty(58.0):.1f}" text-anchor="middle" class="tz-g">DOCK MCU (BARE RP2040)</text>')
    out.append(f'<text x="{tx(50):.1f}" y="{ty(58.0):.1f}" text-anchor="middle" class="tz-g">15.0 mm OPTICAL BAFFLE ZONE</text>')
    out.append(f'<text x="{tx(82):.1f}" y="{ty(58.0):.1f}" text-anchor="middle" class="tz-g">DOCK STORAGE, RTC &amp; UI</text>')

    # Vertical 5mm 1-Way Isolation Moat on Key Half (X=66.5..72.5, Y=0.5..52.5)
    out.append(f'<rect x="{tx(66.5):.1f}" y="{ty(0.5):.1f}" width="{6.0*scale:.1f}" height="{52.0*scale:.1f}" fill="url(#moath)" stroke="#f59e0b" stroke-width="1.2" stroke-dasharray="4 3"/>')
    out.append(f'<text x="{tx(69.5):.1f}" y="{ty(7.5):.1f}" text-anchor="middle" class="tmoat">1-WAY</text>')
    out.append(f'<text x="{tx(69.5):.1f}" y="{ty(9.8):.1f}" text-anchor="middle" class="tmoat">MOAT</text>')

    # RF Keep-Out on Top-Right under MDBT50Q antenna (X=80.5..92.5, Y=0..3.8)
    out.append(f'<rect x="{tx(80.5):.1f}" y="{ty(0.0):.1f}" width="{12.0*scale:.1f}" height="{3.8*scale:.1f}" fill="url(#rfh)" stroke="#ef4444" stroke-width="1.3"/>')
    out.append(f'<text x="{tx(86.5):.1f}" y="{ty(2.4):.1f}" text-anchor="middle" class="trf">RF KEEP-OUT (0 Cu)</text>')

    # Snap-apart routed slots along Y=53..55
    for sx0, sx1 in [(0.0, 15.0), (21.0, 47.0), (53.0, 79.0), (85.0, 100.0)]:
        out.append(f'<rect x="{tx(sx0):.1f}" y="{ty(53.0):.1f}" width="{(sx1-sx0)*scale:.1f}" height="{2.0*scale:.1f}" fill="#090d14" stroke="#94a3b8" stroke-width="1.0" stroke-dasharray="3 2"/>')
    out.append(f'<text x="{tx(34):.1f}" y="{ty(54.4):.1f}" text-anchor="middle" class="tseam">✂ SNAP-APART MOUSE-BITE SEAM (STAND KEY HALF OVER DOCK 15.0 mm BAFFLES)</text>')
    for bx, by in mouse_bites:
        out.append(f'<circle cx="{tx(bx):.1f}" cy="{ty(by):.1f}" r="{0.35*scale:.1f}" fill="#090d14" stroke="#cbd5e1" stroke-width="0.7"/>')

    # Dock 15mm optical baffle rings + alignment dashed lines from Key D1/Q1 down to Dock Q101/D101
    for ox in (42.5, 57.5):
        out.append(f'<circle cx="{tx(ox):.1f}" cy="{ty(71.0):.1f}" r="{4.0*scale:.1f}" fill="rgba(56,189,248,0.09)" stroke="#38bdf8" stroke-width="1.3" stroke-dasharray="4 2"/>')
        out.append(f'<line x1="{tx(ox):.1f}" y1="{ty(52.5):.1f}" x2="{tx(ox):.1f}" y2="{ty(67.0):.1f}" stroke="#38bdf8" stroke-width="1.0" stroke-dasharray="3 3" opacity="0.65"/>')

    # M3 Mounting Holes
    for mx, my in mounting_holes:
        out.append(f'<circle cx="{tx(mx):.1f}" cy="{ty(my):.1f}" r="{2.4*scale:.1f}" fill="#334155" stroke="#eab308" stroke-width="1.0"/>')
        out.append(f'<circle cx="{tx(mx):.1f}" cy="{ty(my):.1f}" r="{1.6*scale:.1f}" fill="#090d14"/>')

    # Preview routed traces
    net_cols = {2: "#ef4444", 3: "#f59e0b", 4: "#a855f7", 5: "#38bdf8", 6: "#38bdf8", 7: "#22c55e", 8: "#fb7185"}
    for x0, y0, x1, y1, width, layer, net in traces:
        col = net_cols.get(net, "#38bdf8")
        out.append(f'<line x1="{tx(x0):.1f}" y1="{ty(y0):.1f}" x2="{tx(x1):.1f}" y2="{ty(y1):.1f}" stroke="{col}" stroke-width="{max(1.3, width*scale):.1f}" stroke-linecap="round" opacity="0.78"/>')

    for vx, vy, size, drill in vias:
        out.append(f'<circle cx="{tx(vx):.1f}" cy="{ty(vy):.1f}" r="{size*scale/2:.1f}" fill="#eab308"/>')
        out.append(f'<circle cx="{tx(vx):.1f}" cy="{ty(vy):.1f}" r="{drill*scale/2:.1f}" fill="#090d14"/>')

    body_cols = {
        "lqfp48": ("#262c36", "#e2e8f0"),
        "qfn56": ("#262c36", "#e2e8f0"),
        "module": ("#cbd5e1", "#475569"),
        "usbc": ("#94a3b8", "#f8fafc"),
        "sd": ("#94a3b8", "#f8fafc"),
        "batt": ("#cbd5e1", "#64748b"),
        "tact": ("#334155", "#f8fafc"),
        "ir": ("#450a0a", "#f87171"),
        "cap": ("#92400e", "#fde68a"),
        "res": ("#1e293b", "#94a3b8"),
        "ind": ("#3f3f46", "#d4d4d8"),
        "led": ("#14532d", "#4ade80"),
        "rtc": ("#78716c", "#f5f5f4"),
        "xtal": ("#a8a29e", "#f5f5f4"),
        "soic8": ("#262c36", "#cbd5e1"),
        "hdr_h": ("#0f172a", "#38bdf8"),
        "hdr_v": ("#0f172a", "#38bdf8"),
        "tp": ("none", "#eab308"),
        "fpc": ("none", "#eab308"),
    }

    for c in comps:
        cx, cy = tx(c.x), ty(c.y)
        bw, bh = c.w * scale, c.h * scale
        fill, stroke = body_cols.get(c.kind, ("#2b323c", "#94a3b8"))

        # Pads
        for p in make_pads(c):
            px, py = cx + p.x * scale, cy + p.y * scale
            pw, ph = p.w * scale, p.h * scale
            if p.thru:
                if p.shape == "rect":
                    out.append(f'<rect x="{px-pw/2:.1f}" y="{py-ph/2:.1f}" width="{pw:.1f}" height="{ph:.1f}" rx="1.2" fill="#facc15" stroke="#a16207" stroke-width="0.6"/>')
                else:
                    out.append(f'<circle cx="{px:.1f}" cy="{py:.1f}" r="{pw/2:.1f}" fill="#facc15" stroke="#a16207" stroke-width="0.6"/>')
                out.append(f'<circle cx="{px:.1f}" cy="{py:.1f}" r="{p.drill*scale/2:.1f}" fill="#090d14"/>')
            elif p.shape == "circle":
                out.append(f'<circle cx="{px:.1f}" cy="{py:.1f}" r="{pw/2:.1f}" fill="#facc15" stroke="#a16207" stroke-width="0.5"/>')
            else:
                out.append(f'<rect x="{px-pw/2:.1f}" y="{py-ph/2:.1f}" width="{pw:.1f}" height="{ph:.1f}" rx="0.8" fill="#facc15" stroke="#a16207" stroke-width="0.4"/>')

        if c.kind == "module":
            ant_h = 3.8 * scale
            out.append(f'<rect x="{cx-bw/2:.1f}" y="{cy-bh/2:.1f}" width="{bw:.1f}" height="{bh:.1f}" rx="2" fill="#1e293b" stroke="#f8fafc" stroke-width="1.1"/>')
            out.append(f'<rect x="{cx-bw/2+1.5:.1f}" y="{cy-bh/2+ant_h:.1f}" width="{bw-3:.1f}" height="{bh-ant_h-1.5:.1f}" rx="1.5" fill="#cbd5e1" stroke="#475569"/>')
            out.append(f'<rect x="{cx-bw/4:.1f}" y="{cy-bh/2+3:.1f}" width="{bw/2:.1f}" height="{ant_h-6:.1f}" rx="1" fill="#f8fafc" stroke="#dc2626"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy+10:.1f}" text-anchor="middle" fill="#0f172a" font-size="9" font-weight="700">MDBT50Q</text>')
            out.append(f'<text x="{cx:.1f}" y="{cy+21:.1f}" text-anchor="middle" fill="#334155" font-size="7.2">nRF52840 (DNP)</text>')
        elif c.kind == "batt":
            out.append(f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{bw/2:.1f}" fill="rgba(203,213,225,0.18)" stroke="#e2e8f0" stroke-width="1.4" stroke-dasharray="4 2"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy-2:.1f}" text-anchor="middle" fill="#f8fafc" font-size="10" font-weight="700">CR2032</text>')
            out.append(f'<text x="{cx:.1f}" y="{cy+10:.1f}" text-anchor="middle" fill="#cbd5e1" font-size="7.5">10yr UTC RTC</text>')
        elif c.kind in ("hdr_h", "hdr_v"):
            out.append(f'<rect x="{cx-bw/2-1:.1f}" y="{cy-bh/2-1:.1f}" width="{bw+2:.1f}" height="{bh+2:.1f}" rx="2" fill="none" stroke="#38bdf8" stroke-width="1.1"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy-bh/2-3.5:.1f}" text-anchor="middle" class="ts-b">{c.ref}</text>')
        elif c.kind in ("tp", "fpc"):
            out.append(f'<text x="{cx:.1f}" y="{cy-bh/2-3.0:.1f}" text-anchor="middle" class="ts-y">{c.ref}</text>')
        elif c.kind == "tact":
            out.append(f'<rect x="{cx-bw/2:.1f}" y="{cy-bh/2:.1f}" width="{bw:.1f}" height="{bh:.1f}" rx="2" fill="#334155" stroke="#f8fafc" stroke-width="1.0"/>')
            out.append(f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{bw*0.26:.1f}" fill="#0f172a" stroke="#94a3b8" stroke-width="0.9"/>')
            out.append(f'<text x="{cx:.1f}" y="{cy-bh/2-2.5:.1f}" text-anchor="middle" class="ts">{c.ref}</text>')
        else:
            dw = (7.0 * scale) if c.kind in ("lqfp48", "qfn56") else bw * 0.92
            dh = (7.0 * scale) if c.kind in ("lqfp48", "qfn56") else bh * 0.92
            out.append(f'<rect x="{cx-dw/2:.1f}" y="{cy-dh/2:.1f}" width="{dw:.1f}" height="{dh:.1f}" rx="1.2" fill="{fill}" stroke="{stroke}" stroke-width="0.9"/>')
            if c.kind in ("lqfp48", "qfn56", "wson6", "qfn10", "soic8", "udfn8", "rtc", "sc70_6"):
                out.append(f'<circle cx="{cx-dw/2+3:.1f}" cy="{cy-dh/2+3:.1f}" r="1.4" fill="#f8fafc"/>')
            if dw >= 24 and dh >= 16:
                out.append(f'<text x="{cx:.1f}" y="{cy+2:.1f}" text-anchor="middle" class="tic">{c.ref}</text>')
                if dh >= 30:
                    out.append(f'<text x="{cx:.1f}" y="{cy+12:.1f}" text-anchor="middle" class="tics">{c.val[:12]}</text>')
            elif c.kind not in ("cap", "res") or c.ref.startswith(("R_KTH", "R_DTH", "R_JMP")):
                out.append(f'<text x="{cx:.1f}" y="{cy-dh/2-2.2:.1f}" text-anchor="middle" class="ts">{c.ref}</text>')

    out.append("</svg>")
    svg_str = "\n".join(out)

    html = f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Key_N_Dock Rev A — 100×100 mm Snap-Apart Dev Board Preview</title>
<style>
  @page {{ size: A4 portrait; margin: 10mm; }}
  * {{ box-sizing: border-box; }}
  body {{
    font-family: "Segoe UI", Arial, sans-serif;
    background: #0b1120;
    color: #f8fafc;
    margin: 0;
    padding: 14px 18px;
    -webkit-print-color-adjust: exact;
    print-color-adjust: exact;
  }}
  .hdr {{
    display: flex;
    justify-content: space-between;
    align-items: baseline;
    border-bottom: 2px solid #334155;
    padding-bottom: 8px;
    margin-bottom: 12px;
  }}
  h1 {{ margin: 0; font-size: 16pt; }}
  .sub {{ color: #94a3b8; font-size: 8.8pt; }}
  .kpis {{
    display: grid;
    grid-template-columns: repeat(4, 1fr);
    gap: 10px;
    margin-bottom: 12px;
  }}
  .kpi {{
    background: #1e293b;
    border: 1px solid #334155;
    border-radius: 6px;
    padding: 7px 10px;
    text-align: center;
  }}
  .kv {{ font-size: 13pt; font-weight: 700; color: #38bdf8; }}
  .kl {{ font-size: 7.5pt; color: #94a3b8; text-transform: uppercase; }}
  .wrap {{
    display: flex;
    justify-content: center;
    background: #1e293b;
    border: 1px solid #334155;
    border-radius: 8px;
    padding: 10px;
  }}
  .legend {{
    display: flex;
    gap: 14px;
    flex-wrap: wrap;
    margin-top: 10px;
    font-size: 8pt;
    color: #cbd5e1;
    background: #1e293b;
    border: 1px solid #334155;
    border-radius: 6px;
    padding: 8px 12px;
  }}
  .dot {{ display: inline-block; width: 10px; height: 10px; border-radius: 2px; margin-right: 5px; vertical-align: middle; }}
  .tr {{ font-size: 8px; fill: #64748b; }}
  .td {{ font-size: 9px; font-weight: 700; fill: #cbd5e1; }}
  .tz {{ font-size: 8.5px; font-weight: 700; fill: #93c5fd; letter-spacing: 0.4px; }}
  .tz-a {{ font-size: 8.5px; font-weight: 700; fill: #fcd34d; letter-spacing: 0.4px; }}
  .tz-g {{ font-size: 8.5px; font-weight: 700; fill: #86efac; letter-spacing: 0.4px; }}
  .tmoat {{ font-size: 8px; font-weight: 700; fill: #fbbf24; }}
  .trf {{ font-size: 7.5px; font-weight: 700; fill: #fca5a5; }}
  .tseam {{ font-size: 7.5px; font-weight: 700; fill: #e2e8f0; letter-spacing: 0.4px; }}
  .ts {{ font-size: 6.8px; font-weight: 600; fill: #f8fafc; }}
  .ts-b {{ font-size: 7.2px; font-weight: 700; fill: #7dd3fc; }}
  .ts-y {{ font-size: 6.8px; font-weight: 700; fill: #fde047; }}
  .tic {{ font-size: 8.5px; font-weight: 700; fill: #f8fafc; }}
  .tics {{ font-size: 6.8px; fill: #94a3b8; }}
</style>
</head>
<body>
  <div class="hdr">
    <div>
      <h1>Key_N_Dock Rev A — Unified 100×100 mm Snap-Apart Dev Board</h1>
      <div class="sub">100% Single-Sided JLCPCB Economic PCBA (F.Cu Only) · Rework-Friendly 0603/0805 Basic Passives · Shared Feeder Fees</div>
    </div>
    <div class="sub">4-Layer JLC04161H-3313 · 1.6 mm FR4</div>
  </div>
  <div class="kpis">
    <div class="kpi"><div class="kv">100 × 100 mm</div><div class="kl">Single $7 4L Base Tier</div></div>
    <div class="kpi"><div class="kv">{smt_count} SMT (Top)</div><div class="kl">1-Side Economic PCBA</div></div>
    <div class="kpi"><div class="kv">{n_basic} Basic · {n_ext} Ext</div><div class="kl">Shared Across Key + Dock</div></div>
    <div class="kpi"><div class="kv">${n_ext*3:.2f}</div><div class="kl">Combined Feeder Fees</div></div>
  </div>
  <div class="wrap">{svg_str}</div>
  <div class="legend">
    <span><span class="dot" style="background:#ef4444"></span>VAULT_3V3 / Power</span>
    <span><span class="dot" style="background:#f59e0b"></span>COMMS_3V3 (0.00V Idle) / Moat</span>
    <span><span class="dot" style="background:#a855f7"></span>1-Way TX → RX Data Diode</span>
    <span><span class="dot" style="background:#38bdf8"></span>USB D+/D- / 2.54mm Headers</span>
    <span><span class="dot" style="background:#22c55e"></span>Dock 3.3V / SPI</span>
    <span><span class="dot" style="background:#fb7185"></span>940 nm IR Signal (15.0 mm Pitch)</span>
    <span><span class="dot" style="background:#fde047"></span>Test Points &amp; Bare FPC Pads</span>
  </div>
</body>
</html>
"""
    (OUT_DIR / "dev_preview.html").write_text(html, encoding="utf-8")
    print(f"Wrote preview HTML: {OUT_DIR / 'dev_preview.html'}")


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    comps = build_components()
    check_collisions(comps, margin=0.25)

    mounting_holes = [
        (4.5, 4.5), (95.5, 4.5), (4.5, 48.5), (95.5, 48.5),
        (4.5, 59.5), (84.0, 59.5), (4.5, 95.5), (95.5, 95.5),
    ]
    mouse_bites = []
    for bx_center in (18.0, 50.0, 82.0):
        for dx in (-2.0, -1.0, 0.0, 1.0, 2.0):
            mouse_bites.append((bx_center + dx, 53.0))
            mouse_bites.append((bx_center + dx, 55.0))

    # Representative routed buses (power, 1-way TX, USB diff, IR, Dock SPI/I2C)
    traces = [
        # Key AAA -> L1 -> TPS61099 -> LM66100 -> JP_VAULT -> STM32
        (12.0, 7.0, 11.0, 15.0, 0.50, "F.Cu", 2),
        (11.0, 15.0, 16.0, 15.0, 0.50, "F.Cu", 2),
        (16.0, 15.0, 24.0, 25.0, 0.45, "F.Cu", 2),
        (7.4, 35.0, 16.0, 35.0, 0.45, "F.Cu", 2),
        (16.0, 35.0, 24.0, 31.0, 0.45, "F.Cu", 2),
        (24.0, 25.0, 28.0, 28.0, 0.50, "F.Cu", 2),
        (24.0, 31.0, 28.0, 28.0, 0.50, "F.Cu", 2),
        (31.0, 28.0, 44.5, 22.0, 0.40, "F.Cu", 2),
        # Vault -> 1-Way Isolation Moat -> Comms
        (54.2, 22.0, 69.5, 34.5, 0.20, "F.Cu", 4),
        (69.5, 34.5, 81.5, 13.0, 0.20, "F.Cu", 4),
        # COMMS_3V3 through U7 + JP_COMMS -> MDBT50Q
        (54.2, 18.0, 69.5, 14.0, 0.35, "F.Cu", 3),
        (69.5, 14.0, 77.0, 14.0, 0.35, "F.Cu", 3),
        (77.0, 14.0, 81.5, 11.0, 0.35, "F.Cu", 3),
        # USB D+/D- 90ohm diff pair J1 -> U10 -> MDBT50Q
        (7.4, 36.2, 69.5, 28.0, 0.16, "F.Cu", 5),
        (7.4, 36.7, 69.5, 28.5, 0.16, "F.Cu", 6),
        (69.5, 28.0, 81.5, 14.2, 0.16, "F.Cu", 5),
        (69.5, 28.5, 81.5, 14.7, 0.16, "F.Cu", 6),
        # Key IR TX/RX
        (36.5, 49.0, 42.5, 51.6, 0.25, "F.Cu", 8),
        (57.5, 51.2, 62.5, 42.5, 0.20, "F.Cu", 8),
        (62.5, 42.5, 54.2, 26.0, 0.20, "F.Cu", 8),
        # Dock USB -> LDO -> RP2040 -> Flash/Xtal/SD/IR
        (7.4, 73.0, 10.5, 63.0, 0.45, "F.Cu", 7),
        (10.5, 63.0, 23.0, 75.0, 0.40, "F.Cu", 7),
        (23.0, 71.0, 23.0, 65.5, 0.20, "F.Cu", 7),
        (23.0, 79.0, 23.0, 84.0, 0.20, "F.Cu", 7),
        (27.0, 75.0, 42.5, 80.5, 0.20, "F.Cu", 8),
        (42.5, 71.0, 42.5, 80.5, 0.20, "F.Cu", 8),
        (57.5, 71.0, 57.5, 80.5, 0.25, "F.Cu", 8),
        (27.0, 71.0, 89.0, 66.0, 0.20, "F.Cu", 7),
        (73.0, 63.0, 84.5, 74.5, 0.30, "F.Cu", 7),
    ]
    vias = [
        (16.0, 12.8, 0.60, 0.30), (24.0, 28.0, 0.60, 0.30), (49.5, 22.0, 0.60, 0.30),
        (50.0, 46.2, 0.60, 0.30), (69.5, 17.5, 0.60, 0.30), (77.0, 18.0, 0.60, 0.30),
        (23.0, 75.0, 0.60, 0.30), (42.5, 76.0, 0.60, 0.30), (57.5, 76.0, 0.60, 0.30),
        (84.5, 72.0, 0.60, 0.30),
    ]

    write_kicad_sch(OUT_DIR / "key_n_dock_dev.kicad_sch", comps)
    write_kicad_pcb(OUT_DIR / "key_n_dock_dev.kicad_pcb", comps, traces, vias, mounting_holes, mouse_bites)
    smt_count, n_basic, n_ext = write_jlc_files(comps)
    render_preview_html(comps, traces, vias, mounting_holes, mouse_bites, smt_count, n_basic, n_ext)


if __name__ == "__main__":
    main()
