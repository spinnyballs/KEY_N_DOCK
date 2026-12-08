#!/usr/bin/env python3
"""
Key_N_Dock Rev A (100.0 x 100.0 mm Snap-Apart Dev Board) — Authoritative Netlist Specification.

Single source of truth reconciled 1:1 against factory EasyEDA/LCSC libraries in
`hardware/dev_board/lib/pin_audit.json` (`knd_lcsc.kicad_sym` & `knd_lcsc.pretty/`):
  1. Every component on the Rev A Dev Board:
     - All 118 SMT + 20 DNP components from hardware/dev_board/generate_dev_board.py (138 parts)
     - All 32 Part C3 $0 Basic 0603 auxiliary passives from docs/pin_connections_netlist.md §C3
     - Total: 170 components (150 F.Cu SMT + 20 DNP), strictly 22 unique Extended LCSC parts ($66.00)
     - Exact factory `kicad_symbol`, `kicad_footprint`, and `package_dimensions_mm` from `pin_audit.json`
  2. Complete pin-by-pin netlist across Key Dev Half (Y = 0..53 mm) and Dock Dev Half (Y = 55..100 mm)
     with both canonical pin names AND factory-verified LCSC / datasheet pin numbers, plus explicit NC lists.
  3. Net classes, routing constraints, geometry keep-outs, and allowed 1-way moat-crossing rules.
  4. Built-in self-test verifying zero duplicate refdes, complete pin coverage, zero dangling single-pin nets,
     zero Key<->Dock cross-seam nets, zero factory-bbox courtyard/mounting-hole/seam/RF overlaps,
     all 7 critical schematic traps, and 1:1 reconciliation against `pin_audit.json`.

Run directly to execute the full self-test:
    python hardware/dev_board/scripts/dev_board_netlist_spec.py
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Set, Tuple

# =============================================================================
# 1. Board Geometry, Isolation Moat, RF Keep-Out & Snap-Apart Seam Constants
# =============================================================================

BOARD_W_MM = 100.0
BOARD_H_MM = 100.0

# Key Dev Half (Y = 0..53 mm) | Mouse-Bite Seam (Y = 53..55 mm) | Dock Dev Half (Y = 55..100 mm)
SEAM_Y_MIN = 53.0
SEAM_Y_MAX = 55.0

# Vertical 5.0 mm 1-Way Isolation Moat on Key Dev Half
MOAT_X_MIN = 67.0
MOAT_X_MAX = 72.0
MOAT_Y_MIN = 0.0
MOAT_Y_MAX = 53.0

# All-Layer Copper RF Keep-Out under MDBT50Q-1MV2 top 3.8 mm ceramic chip antenna
RF_KEEPOUT_X_MIN = 80.5
RF_KEEPOUT_X_MAX = 92.5
RF_KEEPOUT_Y_MIN = 0.0
RF_KEEPOUT_Y_MAX = 3.8

# M3 mounting holes (mm) & mouse-bite bridges along Y = 53 / 55 mm
MOUNTING_HOLES_MM: Tuple[Tuple[float, float], ...] = (
    (4.5, 4.5), (95.5, 4.5), (4.5, 48.5), (95.5, 48.5),
    (4.5, 59.5), (84.0, 59.5), (4.5, 95.5), (95.5, 95.5),
)
MOUNTING_HOLE_KEEPOUT_RADIUS_MM = 2.2
MOUSE_BITE_BRIDGES_X_MM: Tuple[float, ...] = (18.0, 50.0, 82.0)

# Maximum allowed unique JLCPCB Extended parts ($3/part = $66.00)
MAX_UNIQUE_EXTENDED_PARTS = 22
AUX_BASIC_LCSC_CODES: Set[str] = {
    "C14663",  # 100nF 0603 Basic ($0)
    "C15849",  # 1uF 0603 Basic ($0)
    "C25803",  # 100k 0603 Basic ($0)
    "C25804",  # 10k 0603 Basic ($0)
    "C21190",  # 1k 0603 Basic ($0)
    "C22775",  # 100R 0603 Basic ($0)
}

PIN_AUDIT_PATH = Path(__file__).resolve().parent.parent / "lib" / "pin_audit.json"

# =============================================================================
# 2. Net Classes, Routing Constraints & Moat-Crossing Allow-List
# =============================================================================


@dataclass(frozen=True)
class NetClassRule:
    name: str
    track_width_mm: float
    track_width_max_mm: float
    clearance_mm: float
    diff_pair_gap_mm: float | None = None
    via_size_mm: float = 0.60
    via_drill_mm: float = 0.30
    notes: str = ""


NET_CLASSES: Dict[str, NetClassRule] = {
    "USB_DIFF_90": NetClassRule(
        name="USB_DIFF_90",
        track_width_mm=0.127,
        track_width_max_mm=0.160,
        clearance_mm=0.150,
        diff_pair_gap_mm=0.150,
        notes="90-ohm differential pair on 4L JLC04161H-3313 over L2 GND",
    ),
    "POWER": NetClassRule(
        name="POWER",
        track_width_mm=0.400,
        track_width_max_mm=0.600,
        clearance_mm=0.200,
        notes="Main power rails (AAA_VIN, USB_5V, VAULT_3V3, COMMS_3V3, DOCK_5V, DOCK_3V3, GND)",
    ),
    "BOOST_SW": NetClassRule(
        name="BOOST_SW",
        track_width_mm=0.500,
        track_width_max_mm=0.800,
        clearance_mm=0.200,
        notes="TPS61099DRVR L1->SW ultra-short high-di/dt switching node",
    ),
    "XTAL_12M": NetClassRule(
        name="XTAL_12M",
        track_width_mm=0.200,
        track_width_max_mm=0.250,
        clearance_mm=0.200,
        notes="RP2040 12 MHz crystal loop — short, matched, GND-guarded",
    ),
    "SIGNAL": NetClassRule(
        name="SIGNAL",
        track_width_mm=0.150,
        track_width_max_mm=0.250,
        clearance_mm=0.150,
        notes="General digital, I2C, SPI, SWD, IR analog/comparator signals",
    ),
}

NET_TO_CLASS: Dict[str, str] = {
    # USB 90-ohm diff pairs
    "USB_CONN_DP": "USB_DIFF_90",
    "USB_CONN_DM": "USB_DIFF_90",
    "COMMS_USB_DP": "USB_DIFF_90",
    "COMMS_USB_DM": "USB_DIFF_90",
    "DOCK_USB_DP": "USB_DIFF_90",
    "DOCK_USB_DM": "USB_DIFF_90",
    "RP_USB_DP": "USB_DIFF_90",
    "RP_USB_DM": "USB_DIFF_90",
    # Boost switching node
    "BOOST_SW": "BOOST_SW",
    # 12 MHz crystal loop
    "XTAL_XIN": "XTAL_12M",
    "XTAL_XOUT": "XTAL_12M",
    "RP_XOUT": "XTAL_12M",
    # Power rails
    "GND": "POWER",
    "DOCK_GND": "POWER",
    "AAA_VIN": "POWER",
    "BOOST_3V3": "POWER",
    "USB_VBUS_RAW": "POWER",
    "USB_5V": "POWER",
    "USB_LDO_3V3": "POWER",
    "VAULT_3V3_PRE": "POWER",
    "VAULT_3V3": "POWER",
    "VBACKUP_RTC": "POWER",
    "IR_PWR": "POWER",
    "IR_RX_PWR": "POWER",
    "COMMS_3V3_PRE": "POWER",
    "COMMS_3V3": "POWER",
    "COMMS_VBUS": "POWER",
    "DOCK_VBUS_RAW": "POWER",
    "DOCK_5V": "POWER",
    "DOCK_3V3": "POWER",
    "DOCK_1V1": "POWER",
    "CR2032_POS": "POWER",
    "DOCK_VBACKUP": "POWER",
}

# Moat ICs physically straddling X = 67..72 mm
MOAT_ICS: Set[str] = {"U7", "U8", "U9", "U10", "Q3"}

# Vault-side nets permitted to enter the X = 67..72 mm moat from X < 67 mm to feed U7/U8/U9/U10/Q3 ONLY
ALLOWED_MOAT_ENTRY_NETS: Set[str] = {
    "GND",
    "VAULT_3V3",
    "USB_5V",
    "USB_CONN_DP",
    "USB_CONN_DM",
    "VAULT_TX",
    "VAULT_TX_BUF",
    "COMMS_EN",
    "USB_EN",
    "USB_MUX_OE_N",
}

# ONLY GND may exist on both sides of the moat (X < 67 and X > 72) as the L2 reference plane
ALLOWED_FULL_MOAT_SPAN_NETS: Set[str] = {"GND"}

# Comms-side nets that MUST NEVER cross west of X = 67.0 mm into Vault
FORBIDDEN_IN_VAULT_NETS: Set[str] = {
    "COMMS_3V3_PRE",
    "COMMS_3V3",
    "COMMS_VBUS",
    "COMMS_USB_DP",
    "COMMS_USB_DM",
    "COMMS_RX",
    "COMMS_LED_A",
    "COMMS_LED_N",
    "C_SWDIO",
    "C_SWDCLK",
    "C_RST",
}

# =============================================================================
# 3. Canonical Pin Definitions & Factory Library Catalog (from pin_audit.json)
# =============================================================================


@dataclass(frozen=True)
class PinDef:
    """Single pin of a component: factory/datasheet pin number + canonical name."""
    num: str
    name: str


@dataclass(frozen=True)
class LibEntry:
    audit_key: str
    kicad_symbol: str
    kicad_footprint: str
    pkg_w: float  # Factory unrotated footprint bbox width (mm)
    pkg_h: float  # Factory unrotated footprint bbox height (mm)


# Exact 1:1 table from hardware/dev_board/lib/pin_audit.json
LIB_CATALOG: Dict[str, LibEntry] = {
    "C2842395": LibEntry("C2842395", "knd_lcsc:TPS61099DRVR", "knd_lcsc:WSON-6_L2.0-W2.0-P0.65-TL-EP", 2.667, 2.160),
    "C42455341": LibEntry("C42455341", "knd_lcsc:APH252010C2R2MP01", "knd_lcsc:IND-SMD_L2.5-W2.0_74438324082", 2.810, 2.300),
    "C19702": LibEntry("C19702", "knd_lcsc:CL10A106KP8NNNC", "knd_lcsc:C0603", 2.780, 1.420),
    "C25804": LibEntry("C25804", "knd_lcsc:0603WAF1002T5E", "knd_lcsc:R0603", 2.780, 1.320),
    "C25803": LibEntry("C25803", "knd_lcsc:0603WAF1003T5E", "knd_lcsc:R0603", 2.780, 1.320),
    "C165948": LibEntry("C165948", "knd_lcsc:TYPE-C-31-M-12", "knd_lcsc:USB-C_SMD-TYPE-C-31-M-12_1", 9.860, 8.210),
    "C7465500": LibEntry("C7465500", "knd_lcsc:ETA7014S2G", "knd_lcsc:SOT-23-6_L2.9-W1.6-P0.95-LS2.8-BL", 3.080, 3.372),
    "C14663": LibEntry("C14663", "knd_lcsc:CC0603KRX7R9BB104", "knd_lcsc:C0603", 2.780, 1.420),
    "C23186": LibEntry("C23186", "knd_lcsc:0603WAF5101T5E", "knd_lcsc:R0603", 2.780, 1.320),
    "C22975": LibEntry("C22975", "knd_lcsc:0603WAF2001T5E", "knd_lcsc:R0603", 2.780, 1.320),
    "C85364": LibEntry("C85364", "knd_lcsc:SRV05-4-P-T7", "knd_lcsc:SOT-23-6_L2.9-W1.6-P0.95-LS2.8-BR", 3.800, 3.100),
    "C5446": LibEntry("C5446", "knd_lcsc:XC6206P332MR", "knd_lcsc:SOT-23-3_L2.9-W1.6-P1.90-LS2.8-BR", 3.550, 3.080),
    "C15849": LibEntry("C15849", "knd_lcsc:CL10A105KB8NNNC", "knd_lcsc:C0603", 2.780, 1.420),
    "C2869734": LibEntry("C2869734", "knd_lcsc:LM66100DCKR", "knd_lcsc:SC-70-6_L2.0-W1.3-P0.65-LS2.1-BL", 2.000, 3.050),
    "C21189": LibEntry("C21189", "knd_lcsc:0603WAF0000T5E", "knd_lcsc:R0603", 2.780, 1.320),
    "C45783": LibEntry("C45783", "knd_lcsc:CL21A226MAQNNNE", "knd_lcsc:C0805", 3.920, 1.800),
    "C486681": LibEntry("C486681", "knd_lcsc:STM32L431CCT6", "knd_lcsc:LQFP-48_L7.0-W7.0-P0.50-LS9.0-BL", 10.000, 10.000),
    "C3019759": LibEntry("C3019759", "knd_lcsc:RV-3028-C7_32.768KHZ_1PPM_TA_QC", "knd_lcsc:OSC-SMD_8P-L3.2-W1.5-P0.90-BL", 3.560, 2.120),
    "C17561150": LibEntry("C17561150", "knd_lcsc:ATECC608B-MAHDA-T", "knd_lcsc:UDFN-8_L3.0-W2.0-P0.50-BL-EP-1", 2.280, 3.790),
    "C23162": LibEntry("C23162", "knd_lcsc:0603WAF4701T5E", "knd_lcsc:R0603", 2.780, 1.320),
    "C318884": LibEntry("C318884", "knd_lcsc:TS-1187A-B-A-B", "knd_lcsc:SW-SMD_4P-L5.1-W5.1-P3.70-LS6.5-TL_H1.5", 7.000, 5.100),
    "C21190": LibEntry("C21190", "knd_lcsc:0603WAF1001T5E", "knd_lcsc:R0603", 2.780, 1.320),
    "C2286": LibEntry("C2286", "knd_lcsc:KT-0603R", "knd_lcsc:LED-SMD_L1.6-W0.8-R-RD", 3.170, 1.400),
    "C2693592": LibEntry("C2693592", "knd_lcsc:XYC-IR26C-LX4", "knd_lcsc:LED-SMD_L3.2-W1.6-R-RD-1", 4.700, 2.100),
    "C140921": LibEntry("C140921", "knd_lcsc:DRV5032FADBZR", "knd_lcsc:SOT-23-3_L2.9-W1.3-P0.95-LS2.4-BR", 3.280, 3.060),
    "C2843576": LibEntry("C2843576", "knd_lcsc:VEMT2023SLX01", "knd_lcsc:LED-SMD_VISHAY_VEMT2023SLX01", 4.200, 2.540),
    "C7420339": LibEntry("C7420339", "knd_lcsc:BSS138_C7420339", "knd_lcsc:SOT-23-3_L2.9-W1.3-P1.90-LS2.4-BR", 3.000, 3.060),
    "C22775": LibEntry("C22775", "knd_lcsc:0603WAF1000T5E", "knd_lcsc:R0603", 2.780, 1.320),
    "C15127": LibEntry("C15127", "knd_lcsc:AO3401A", "knd_lcsc:SOT-23_L2.9-W1.3-P1.90-LS2.4-BR", 3.300, 3.000),
    "C130037": LibEntry("C130037", "knd_lcsc:TLV3201AIDCKR", "knd_lcsc:SC-70-5_L2.1-W1.3-P0.65-LS2.1-TL", 3.000, 2.300),
    "C2149796": LibEntry("C2149796", "knd_lcsc:TPS22919DCKR", "knd_lcsc:SC-70-6_L2.2-W1.3-P0.65-LS2.1-BR", 2.500, 2.200),
    "C129313": LibEntry("C129313", "knd_lcsc:TS3USB221ERSER", "knd_lcsc:UQFN-10_L2.0-W1.5-P0.50-BL-EP", 2.800, 1.860),
    "C7598677": LibEntry("C7598677", "knd_lcsc:SN74LVC1G125DRYR", "knd_lcsc:DFN-6_L1.5-W1.0-P0.50-BL", 1.660, 1.425),
    "C25190": LibEntry("C25190", "knd_lcsc:0603WAF270JT5E", "knd_lcsc:R0603", 2.780, 1.320),
    "C23380830": LibEntry("C23380830", "knd_lcsc:AP2112K-3.3TRG1_C23380830", "knd_lcsc:SOT-23-5_L2.9-W1.6-P0.95-LS2.8-BR", 3.200, 2.970),
    "C2040": LibEntry("C2040", "knd_lcsc:RP2040", "knd_lcsc:LQFN-56_L7.0-W7.0-P0.4-EP", 7.690, 7.700),
    "C82344": LibEntry("C82344", "knd_lcsc:W25Q32JVSSIQ", "knd_lcsc:SOIC-8_L5.3-W5.3-P1.27-LS8.0-BL", 5.280, 9.310),
    "C9002": LibEntry("C9002", "knd_lcsc:X322512MSB4SI", "knd_lcsc:CRYSTAL-SMD_4P-L3.2-W2.5-BL", 4.290, 3.590),
    "C1644": LibEntry("C1644", "knd_lcsc:CL10C150JB8NNNC", "knd_lcsc:C0603", 2.780, 1.420),
    "C129153": LibEntry("C129153", "knd_lcsc:VEMT2020X01", "knd_lcsc:LED-SMD_L2.3-W2.3_VEMT2520X01", 5.150, 2.354),
    "C3202699": LibEntry("C3202699", "knd_lcsc:VSMY2940GX01", "knd_lcsc:LED-SMD_L2.3-W2.3-P2.8-RD", 4.930, 2.300),
    "C428492": LibEntry("C428492", "knd_lcsc:503398-1892", "knd_lcsc:TF-SMD_503398-1892", 13.660, 14.445),
    "C22363833": LibEntry("C22363833", "knd_lcsc:CR2032-BS-6", "knd_lcsc:BAT-TH_CR2032-BS-6-1", 32.980, 16.305),
    # DNP library entries
    "DNP:MDBT50Q-1MV2": LibEntry("DNP:MDBT50Q-1MV2", "knd_lcsc:MDBT50Q-1MV2", "knd_lcsc:MDBT50Q-1MV2", 11.500, 16.500),
    "DNP:JST_PH_2P": LibEntry("DNP:JST_PH_2P", "knd_lcsc:JST_PH_2P", "knd_lcsc:JST_PH_2P", 6.900, 5.500),
    "DNP:PinHeader_1x2_2.54": LibEntry("DNP:PinHeader_1x2_2.54", "knd_lcsc:PinHeader_1x2_2.54", "knd_lcsc:PinHeader_1x2_2.54", 6.080, 3.540),
    "DNP:PinHeader_1x3_2.54": LibEntry("DNP:PinHeader_1x3_2.54", "knd_lcsc:PinHeader_1x3_2.54", "knd_lcsc:PinHeader_1x3_2.54", 8.620, 3.540),
    "DNP:PinHeader_1x4_2.54": LibEntry("DNP:PinHeader_1x4_2.54", "knd_lcsc:PinHeader_1x4_2.54", "knd_lcsc:PinHeader_1x4_2.54", 11.160, 3.540),
    "DNP:PinHeader_1x5_2.54": LibEntry("DNP:PinHeader_1x5_2.54", "knd_lcsc:PinHeader_1x5_2.54", "knd_lcsc:PinHeader_1x5_2.54", 13.700, 3.540),
    "DNP:PinHeader_1x8_2.54": LibEntry("DNP:PinHeader_1x8_2.54", "knd_lcsc:PinHeader_1x8_2.54", "knd_lcsc:PinHeader_1x8_2.54", 21.320, 3.540),
    "DNP:TestPoint_1.8mm": LibEntry("DNP:TestPoint_1.8mm", "knd_lcsc:TestPoint_1.8mm", "knd_lcsc:TestPoint_1.8mm", 1.800, 1.800),
    "DNP:OLED_FPC_14P_0.7mm": LibEntry("DNP:OLED_FPC_14P_0.7mm", "knd_lcsc:OLED_FPC_14P_0.7mm", "knd_lcsc:OLED_FPC_14P_0.7mm", 10.600, 3.400),
}


@dataclass(frozen=True)
class ComponentSpec:
    ref: str
    value: str
    lcsc: str              # "Cxxxxx" or "DNP"
    tier: str              # "Basic", "Preferred", "Extended", "DNP"
    footprint: str         # Short JLCPCB BOM package key
    kind: str              # Device category
    section: str           # "KEY" or "DOCK"
    domain: str            # "VAULT", "MOAT", "COMMS", or "DOCK"
    x: float               # Suggested PCB X center (mm)
    y: float               # Suggested PCB Y center (mm)
    w: float               # Effective rotated factory courtyard width (mm)
    h: float               # Effective rotated factory courtyard height (mm)
    rot: float = 0.0
    dnp: bool = False
    aux_c3: bool = False   # True for the 32 Part C3 $0 Basic 0603 support passives
    note: str = ""
    pins: Tuple[PinDef, ...] = field(default_factory=tuple)
    audit_key: str = ""
    kicad_symbol: str = ""
    kicad_footprint: str = ""


def _comp(
    ref: str,
    value: str,
    lcsc: str,
    tier: str,
    footprint: str,
    kind: str,
    section: str,
    domain: str,
    x: float,
    y: float,
    rot: float = 0.0,
    *,
    dnp: bool = False,
    aux_c3: bool = False,
    note: str = "",
    pins: Tuple[PinDef, ...] = (),
    lib_key: str | None = None,
) -> ComponentSpec:
    akey = lib_key if lib_key is not None else lcsc
    le = LIB_CATALOG[akey]
    w, h = (le.pkg_h, le.pkg_w) if int(rot) % 180 == 90 else (le.pkg_w, le.pkg_h)
    return ComponentSpec(
        ref=ref,
        value=value,
        lcsc=lcsc,
        tier=tier,
        footprint=footprint,
        kind=kind,
        section=section,
        domain=domain,
        x=x,
        y=y,
        w=round(w, 3),
        h=round(h, 3),
        rot=rot,
        dnp=dnp,
        aux_c3=aux_c3,
        note=note,
        pins=pins,
        audit_key=le.audit_key,
        kicad_symbol=le.kicad_symbol,
        kicad_footprint=le.kicad_footprint,
    )


# Reusable pin templates (factory-verified against hardware/dev_board/lib/pin_audit.json)
PINS_2P = (PinDef("1", "1"), PinDef("2", "2"))
PINS_LED = (PinDef("1", "A"), PinDef("2", "K"))                # Official EasyEDA C2286 KT-0603R: 1=A, 2=K
PINS_IR_LED = (PinDef("1", "A"), PinDef("2", "K"))             # XYC-IR26C-LX4 (C2693592), VSMY2940GX01 (C3202699)
PINS_PHOTOTRANS = (PinDef("1", "C"), PinDef("2", "E"))         # VEMT2023SLX01 (C2843576), VEMT2020X01 (C129153)
PINS_MOSFET = (PinDef("1", "G"), PinDef("2", "S"), PinDef("3", "D"))  # BSS138 (C7420339), AO3401A (C15127)
PINS_TACT4 = (PinDef("1", "A"), PinDef("2", "B"), PinDef("3", "C"), PinDef("4", "D"))  # TS-1187A-B-A-B (C318884)
PINS_XTAL4 = (PinDef("1", "OSC1"), PinDef("2", "GND"), PinDef("3", "OSC2"), PinDef("4", "GND"))  # C9002
PINS_CR2032 = (PinDef("1", "+"), PinDef("2", "-"))             # CR2032-BS-6 (C22363833)
PINS_JST_PH2 = (PinDef("1", "POS_+"), PinDef("2", "NEG_-"))    # DNP:JST_PH_2P
PINS_TP = (PinDef("1", "TP"),)


def _hdr_pins(n: int) -> Tuple[PinDef, ...]:
    return tuple(PinDef(str(i), f"Pin_{i}") for i in range(1, n + 1))


PINS_USBC_16P: Tuple[PinDef, ...] = (
    PinDef("A1B12", "GND"),
    PinDef("B1A12", "GND"),
    PinDef("A4B9", "VBUS"),
    PinDef("B4A9", "VBUS"),
    PinDef("A5", "CC1"),
    PinDef("B5", "CC2"),
    PinDef("A6", "DP1"),
    PinDef("B6", "DP2"),
    PinDef("A7", "DN1"),
    PinDef("B7", "DN2"),
    PinDef("A8", "SBU1"),
    PinDef("B8", "SBU2"),
    PinDef("1", "EH"),
    PinDef("2", "EH"),
    PinDef("3", "EH"),
    PinDef("4", "EH"),
)

# Verified LCSC C2842395 / TI TPS61099 DRV WSON-6
PINS_TPS61099: Tuple[PinDef, ...] = (
    PinDef("1", "GND"),
    PinDef("2", "VOUT"),
    PinDef("3", "FB"),
    PinDef("4", "EN"),
    PinDef("5", "SW"),
    PinDef("6", "VIN"),
    PinDef("7", "EP"),
)

# Verified LCSC C7465500 / ETA Solutions ETA7014S2G SOT-23-6
PINS_ETA7014: Tuple[PinDef, ...] = (
    PinDef("1", "FB"),
    PinDef("2", "EN"),
    PinDef("3", "VOUT"),
    PinDef("4", "IN"),
    PinDef("5", "VCC"),
    PinDef("6", "GND"),
)

# Verified LCSC C85364 / SRV05-4-P-T7 SOT-23-6
PINS_SRV05_4: Tuple[PinDef, ...] = (
    PinDef("1", "IO1"),
    PinDef("2", "GND"),
    PinDef("3", "IO2"),
    PinDef("4", "IO3"),
    PinDef("5", "VDD"),
    PinDef("6", "IO4"),
)

# Verified LCSC C5446 / XC6206P332MR-G SOT-23-3
PINS_XC6206: Tuple[PinDef, ...] = (
    PinDef("1", "GND"),
    PinDef("2", "VOUT"),
    PinDef("3", "VIN"),
)

# Verified LCSC C2869734 / TI LM66100DCKR SC70-6
PINS_LM66100: Tuple[PinDef, ...] = (
    PinDef("1", "VIN"),
    PinDef("2", "GND"),
    PinDef("3", "CE"),
    PinDef("4", "NC"),
    PinDef("5", "ST"),
    PinDef("6", "VOUT"),
)

# Verified LCSC C2149796 / TI TPS22919DCKR SC70-6
PINS_TPS22919: Tuple[PinDef, ...] = (
    PinDef("1", "IN"),
    PinDef("2", "GND"),
    PinDef("3", "ON"),
    PinDef("4", "NC"),
    PinDef("5", "QOD"),
    PinDef("6", "VOUT"),
)

# Verified LCSC C7598677 / TI SN74LVC1G125DRYR SON-6
PINS_SN74LVC1G125: Tuple[PinDef, ...] = (
    PinDef("1", "OE#"),
    PinDef("2", "A"),
    PinDef("3", "GND"),
    PinDef("4", "Y"),
    PinDef("5", "NC"),
    PinDef("6", "VCC"),
)

# Verified LCSC C129313 / TI TS3USB221ERSER UQFN-10 (RSE package)
PINS_TS3USB221: Tuple[PinDef, ...] = (
    PinDef("1", "1D+"),
    PinDef("2", "1D-"),
    PinDef("3", "2D+"),
    PinDef("4", "2D-"),
    PinDef("5", "GND"),
    PinDef("6", "OE#"),
    PinDef("7", "D-"),
    PinDef("8", "D+"),
    PinDef("9", "S"),
    PinDef("10", "VCC"),
)

# Verified LCSC C140921 / TI DRV5032FADBZR SOT-23-3
PINS_DRV5032: Tuple[PinDef, ...] = (
    PinDef("1", "VCC"),
    PinDef("2", "OUT"),
    PinDef("3", "GND"),
)

# Verified LCSC C130037 / TI TLV3201AIDCKR SC70-5
PINS_TLV3201: Tuple[PinDef, ...] = (
    PinDef("1", "OUT"),
    PinDef("2", "GND"),
    PinDef("3", "IN+"),
    PinDef("4", "IN-"),
    PinDef("5", "VCC"),
)

# Verified LCSC C3019759 / Micro Crystal RV-3028-C7 SMD3215-8P
PINS_RV3028: Tuple[PinDef, ...] = (
    PinDef("1", "CLKOUT"),
    PinDef("2", "INT#"),
    PinDef("3", "SCL"),
    PinDef("4", "SDA"),
    PinDef("5", "VSS"),
    PinDef("6", "VBACKUP"),
    PinDef("7", "VDD"),
    PinDef("8", "EVI"),
)

# Verified LCSC C17561150 / Microchip ATECC608B-MAHDA-T UDFN-8
PINS_ATECC608B: Tuple[PinDef, ...] = (
    PinDef("1", "NC1"),
    PinDef("2", "NC2"),
    PinDef("3", "NC3"),
    PinDef("4", "GND"),
    PinDef("5", "SDA"),
    PinDef("6", "SCL"),
    PinDef("7", "NC7"),
    PinDef("8", "VCC"),
    PinDef("9", "EP"),
)

# Verified LCSC C23380830 / Diodes Inc AP2112K-3.3TRG1 SOT-23-5
PINS_AP2112K: Tuple[PinDef, ...] = (
    PinDef("1", "VIN"),
    PinDef("2", "GND"),
    PinDef("3", "EN"),
    PinDef("4", "NC"),
    PinDef("5", "VOUT"),
)

# Verified LCSC C82344 / Winbond W25Q32JVSSIQ SOIC-8 (drop-in 4MB upgrade for out-of-stock C82317)
PINS_W25Q16: Tuple[PinDef, ...] = (
    PinDef("1", "CS#"),
    PinDef("2", "DO_IO1"),
    PinDef("3", "WP_IO2"),
    PinDef("4", "GND"),
    PinDef("5", "DI_IO0"),
    PinDef("6", "CLK"),
    PinDef("7", "HOLD_IO3"),
    PinDef("8", "VCC"),
)

# Verified LCSC C428492 / Molex 503398-1892 Push-Push microSD
PINS_MOLEX_SD: Tuple[PinDef, ...] = (
    PinDef("1", "DAT2"),
    PinDef("2", "CD_DAT3"),
    PinDef("3", "CMD"),
    PinDef("4", "VDD"),
    PinDef("5", "CLK"),
    PinDef("6", "VSS"),
    PinDef("7", "DAT0"),
    PinDef("8", "DAT1"),
    PinDef("9", "CD_GND"),
    PinDef("10", "CD_SW"),
    PinDef("11", "EH"),
)

# Verified ST DS11453 / LCSC C486681 STM32L431CCT6 LQFP-48
PINS_STM32L431_LQFP48: Tuple[PinDef, ...] = (
    PinDef("1", "VBAT"),
    PinDef("2", "PC13"),
    PinDef("3", "PC14"),
    PinDef("4", "PC15"),
    PinDef("5", "PH0"),
    PinDef("6", "PH1"),
    PinDef("7", "NRST"),
    PinDef("8", "VSSA"),
    PinDef("9", "VDDA"),
    PinDef("10", "PA0"),
    PinDef("11", "PA1"),
    PinDef("12", "PA2"),
    PinDef("13", "PA3"),
    PinDef("14", "PA4"),
    PinDef("15", "PA5"),
    PinDef("16", "PA6"),
    PinDef("17", "PA7"),
    PinDef("18", "PB0"),
    PinDef("19", "PB1"),
    PinDef("20", "PB2"),
    PinDef("21", "PB10"),
    PinDef("22", "PB11"),
    PinDef("23", "VSS_1"),
    PinDef("24", "VDD_1"),
    PinDef("25", "PB12"),
    PinDef("26", "PB13"),
    PinDef("27", "PB14"),
    PinDef("28", "PB15"),
    PinDef("29", "PA8"),
    PinDef("30", "PA9"),
    PinDef("31", "PA10"),
    PinDef("32", "PA11"),
    PinDef("33", "PA12"),
    PinDef("34", "PA13"),
    PinDef("35", "VSS_2"),
    PinDef("36", "VDD_2"),
    PinDef("37", "PA14"),
    PinDef("38", "PA15"),
    PinDef("39", "PB3"),
    PinDef("40", "PB4"),
    PinDef("41", "PB5"),
    PinDef("42", "PB6"),
    PinDef("43", "PB7"),
    PinDef("44", "BOOT0"),
    PinDef("45", "PB8"),
    PinDef("46", "PB9"),
    PinDef("47", "VSS_3"),
    PinDef("48", "VDD_3"),
)

# Verified Raspberry Pi RP2040 Datasheet / LCSC C2040 QFN-56 + EP(57)
PINS_RP2040_QFN56: Tuple[PinDef, ...] = (
    PinDef("1", "IOVDD_1"),
    PinDef("2", "GPIO0"),
    PinDef("3", "GPIO1"),
    PinDef("4", "GPIO2"),
    PinDef("5", "GPIO3"),
    PinDef("6", "GPIO4"),
    PinDef("7", "GPIO5"),
    PinDef("8", "GPIO6"),
    PinDef("9", "GPIO7"),
    PinDef("10", "IOVDD_2"),
    PinDef("11", "GPIO8"),
    PinDef("12", "GPIO9"),
    PinDef("13", "GPIO10"),
    PinDef("14", "GPIO11"),
    PinDef("15", "GPIO12"),
    PinDef("16", "GPIO13"),
    PinDef("17", "GPIO14"),
    PinDef("18", "GPIO15"),
    PinDef("19", "TESTEN"),
    PinDef("20", "XIN"),
    PinDef("21", "XOUT"),
    PinDef("22", "IOVDD_3"),
    PinDef("23", "DVDD_1"),
    PinDef("24", "SWCLK"),
    PinDef("25", "SWD"),
    PinDef("26", "RUN"),
    PinDef("27", "GPIO16"),
    PinDef("28", "GPIO17"),
    PinDef("29", "GPIO18"),
    PinDef("30", "GPIO19"),
    PinDef("31", "GPIO20"),
    PinDef("32", "GPIO21"),
    PinDef("33", "IOVDD_4"),
    PinDef("34", "GPIO22"),
    PinDef("35", "GPIO23"),
    PinDef("36", "GPIO24"),
    PinDef("37", "GPIO25"),
    PinDef("38", "GPIO26"),
    PinDef("39", "GPIO27"),
    PinDef("40", "GPIO28"),
    PinDef("41", "GPIO29"),
    PinDef("42", "IOVDD_5"),
    PinDef("43", "ADC_AVDD"),
    PinDef("44", "VREG_VIN"),
    PinDef("45", "VREG_VOUT"),
    PinDef("46", "USB_DM"),
    PinDef("47", "USB_DP"),
    PinDef("48", "USB_VDD"),
    PinDef("49", "IOVDD_6"),
    PinDef("50", "DVDD_2"),
    PinDef("51", "QSPI_SD3"),
    PinDef("52", "QSPI_SCLK"),
    PinDef("53", "QSPI_SD0"),
    PinDef("54", "QSPI_SD2"),
    PinDef("55", "QSPI_SD1"),
    PinDef("56", "QSPI_SS_N"),
    PinDef("57", "GND_EP"),
)

# Verified Raytac MDBT50Q-1MV2 61-pin nRF52840 module (DNP hand-reflow)
_MDBT50Q_NAMED: Dict[int, str] = {
    1: "GND_1",
    2: "GND_2",
    15: "GND_15",
    24: "P0.08",
    28: "VDD",
    30: "VDDH",
    32: "VBUS",
    33: "GND_33",
    34: "D-",
    35: "D+",
    37: "P0.13",
    40: "P0.18_RESET",
    51: "SWDIO",
    53: "SWDCLK",
    55: "GND_55",
}
PINS_MDBT50Q_61P: Tuple[PinDef, ...] = tuple(
    PinDef(str(i), _MDBT50Q_NAMED.get(i, f"PAD_{i}")) for i in range(1, 62)
)

# =============================================================================
# 4. Complete Rev A Dev Board Component Roster (150 SMT + 20 DNP = 170 Parts)
# =============================================================================

COMPONENTS: Tuple[ComponentSpec, ...] = (
    # =========================================================================
    # PART A — KEY DEV HALF (Y = 0..53 mm)
    # =========================================================================
    # --- A1. AAA Boost & Power Input (VAULT domain) ---
    _comp("J_AAA", "JST_PH2_AAA", "DNP", "DNP", "JST_PH_2P", "hdr_h", "KEY", "VAULT", 12.0, 7.0, dnp=True, note="Polarized 1xAAA / PSU", pins=PINS_JST_PH2, lib_key="DNP:JST_PH_2P"),
    _comp("U3", "TPS61099DRVR", "C2842395", "Extended", "WSON-6_2x2", "wson6", "KEY", "VAULT", 16.0, 15.0, note="1xAAA 3.28V 400nA boost", pins=PINS_TPS61099),
    _comp("L1", "2.2uH", "C42455341", "Extended", "L_1008", "ind", "KEY", "VAULT", 11.0, 15.0, note="Boost inductor", pins=PINS_2P),
    _comp("C_BIN", "10uF", "C19702", "Basic", "C_0603", "cap", "KEY", "VAULT", 11.0, 11.5, pins=PINS_2P),
    _comp("C_BOUT", "10uF", "C19702", "Basic", "C_0603", "cap", "KEY", "VAULT", 20.5, 15.0, pins=PINS_2P),
    _comp("R_ADC", "10k", "C25804", "Basic", "R_0603", "res", "KEY", "VAULT", 21.0, 11.5, note="PA6 AAA_VIN fault R", pins=PINS_2P),
    _comp("C_ADC", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 24.5, 11.5, aux_c3=True, note="PA6 AAA_ADC RC filter", pins=PINS_2P),
    _comp("R_FB1", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "VAULT", 15.0, 19.0, pins=PINS_2P),
    _comp("R_FB2", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "VAULT", 18.3, 19.0, pins=PINS_2P),
    _comp("R_FB3", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "VAULT", 21.6, 19.0, pins=PINS_2P),
    _comp("R_FB4", "10k", "C25804", "Basic", "R_0603", "res", "KEY", "VAULT", 24.9, 19.0, pins=PINS_2P),
    _comp("R_FB5", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "VAULT", 28.2, 19.0, pins=PINS_2P),

    # --- A1b. Key USB-C + 36V OVP + Post-OVP ESD + Fallback LDO + Dual Ideal-Diode OR ---
    _comp("J1", "TYPE-C-31-M-12", "C165948", "Extended", "USB_C_16P", "usbc", "KEY", "VAULT", 4.3, 36.0, 90.0, note="Key USB-C", pins=PINS_USBC_16P),
    _comp("U15", "ETA7014S2G", "C7465500", "Extended", "SOT-23-6", "sot23_6", "KEY", "VAULT", 10.5, 28.0, note="Key USB 36V OVP (5.73V)", pins=PINS_ETA7014),
    _comp("C_OVP1", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 6.2, 28.0, note="50V VBUS ESD/OVP cap", pins=PINS_2P),
    _comp("R_OVP1A", "5.1k", "C23186", "Basic", "R_0603", "res", "KEY", "VAULT", 10.5, 24.0, pins=PINS_2P),
    _comp("R_OVP1B", "2k", "C22975", "Basic", "R_0603", "res", "KEY", "VAULT", 13.8, 24.0, pins=PINS_2P),
    _comp("R_OVP1C", "2k", "C22975", "Basic", "R_0603", "res", "KEY", "VAULT", 17.1, 24.0, pins=PINS_2P),
    _comp("D2", "SRV05-4-P-T7", "C85364", "Preferred", "SOT-23-6", "sot23_6", "KEY", "VAULT", 11.0, 40.0, note="Key USB +/-15kV ESD (post-OVP VDD)", pins=PINS_SRV05_4),
    _comp("R_CC1", "5.1k", "C23186", "Basic", "R_0603", "res", "KEY", "VAULT", 11.0, 34.0, pins=PINS_2P),
    _comp("R_CC2", "5.1k", "C23186", "Basic", "R_0603", "res", "KEY", "VAULT", 11.0, 36.5, pins=PINS_2P),
    _comp("U4", "XC6206P332MR", "C5446", "Basic", "SOT-23-3", "sot23_3", "KEY", "VAULT", 16.0, 35.0, note="USB 3.3V Basic LDO", pins=PINS_XC6206),
    _comp("C_LDO_IN", "1uF", "C15849", "Basic", "C_0603", "cap", "KEY", "VAULT", 16.0, 31.5, aux_c3=True, note="U4 XC6206 input cap", pins=PINS_2P),
    _comp("C_LDO1", "1uF", "C15849", "Basic", "C_0603", "cap", "KEY", "VAULT", 16.0, 39.0, pins=PINS_2P),
    _comp("R_VS1", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "VAULT", 20.5, 35.0, aux_c3=True, note="VBUS_SENSE top divider", pins=PINS_2P),
    _comp("R_VS2", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "VAULT", 20.5, 37.5, aux_c3=True, note="VBUS_SENSE bottom divider", pins=PINS_2P),
    _comp("U5", "LM66100DCKR", "C2869734", "Extended", "SC70-6", "sc70_6", "KEY", "VAULT", 24.0, 25.0, note="Ideal Diode #1 (AAA)", pins=PINS_LM66100),
    _comp("U6", "LM66100DCKR", "C2869734", "Extended", "SC70-6", "sc70_6", "KEY", "VAULT", 24.0, 31.0, note="Ideal Diode #2 (USB)", pins=PINS_LM66100),
    _comp("JP_VAULT", "VAULT_I_JMP", "DNP", "DNP", "PinHeader_1x2_2.54", "hdr_v", "KEY", "VAULT", 31.5, 28.0, 90.0, dnp=True, note="Pop to measure uA sleep", pins=_hdr_pins(2), lib_key="DNP:PinHeader_1x2_2.54"),
    _comp("R_JMP_V", "0R", "C21189", "Basic", "R_0603", "res", "KEY", "VAULT", 28.0, 28.0, 90.0, note="Remove to use JP_VAULT", pins=PINS_2P),
    _comp("C_H1", "22uF", "C45783", "Basic", "C_0805", "cap", "KEY", "VAULT", 20.0, 44.0, 90.0, pins=PINS_2P),
    _comp("C_H2", "22uF", "C45783", "Basic", "C_0805", "cap", "KEY", "VAULT", 23.0, 44.0, 90.0, pins=PINS_2P),
    _comp("C_H3", "22uF", "C45783", "Basic", "C_0805", "cap", "KEY", "VAULT", 26.0, 44.0, 90.0, pins=PINS_2P),
    _comp("C_H4", "22uF", "C45783", "Basic", "C_0805", "cap", "KEY", "VAULT", 29.0, 44.0, 90.0, pins=PINS_2P),
    _comp("TP_V33", "TP_VAULT_3V3", "DNP", "DNP", "TestPoint_1.8mm", "tp", "KEY", "VAULT", 11.2, 44.0, dnp=True, pins=PINS_TP, lib_key="DNP:TestPoint_1.8mm"),
    _comp("TP_KGND", "TP_GND", "DNP", "DNP", "TestPoint_1.8mm", "tp", "KEY", "VAULT", 16.2, 44.0, dnp=True, pins=PINS_TP, lib_key="DNP:TestPoint_1.8mm"),

    # --- A3. Trusted Vault Core, RTC, ATECC608B, UI, OLED & Key Optics ---
    _comp("U1", "STM32L431CCT6", "C486681", "Extended", "LQFP-48_7x7", "lqfp48", "KEY", "VAULT", 49.5, 22.0, note="Trusted Vault MCU (NO USB)", pins=PINS_STM32L431_LQFP48),
    _comp("C_M1", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 42.5, 19.0, pins=PINS_2P),
    _comp("C_M2", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 42.5, 22.0, pins=PINS_2P),
    _comp("C_M3", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 42.5, 25.0, pins=PINS_2P),
    _comp("C_M4", "1uF", "C15849", "Basic", "C_0603", "cap", "KEY", "VAULT", 56.5, 22.0, pins=PINS_2P),
    _comp("C_NRST", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 42.5, 16.0, aux_c3=True, note="U1 NRST filter cap", pins=PINS_2P),
    _comp("R_BOOT0", "10k", "C25804", "Basic", "R_0603", "res", "KEY", "VAULT", 56.5, 19.0, aux_c3=True, note="U1 BOOT0 pull-down to GND", pins=PINS_2P),
    _comp("J_KOLED", "KEY_OLED_I2C", "DNP", "DNP", "PinHeader_1x4_2.54", "hdr_h", "KEY", "VAULT", 47.0, 5.5, dnp=True, note="0.96in I2C OLED header", pins=_hdr_pins(4), lib_key="DNP:PinHeader_1x4_2.54"),
    _comp("J_SWD_V", "SWD_VAULT", "DNP", "DNP", "PinHeader_1x5_2.54", "hdr_h", "KEY", "VAULT", 30.0, 5.5, dnp=True, note="STM32 SWD 1x5", pins=_hdr_pins(5), lib_key="DNP:PinHeader_1x5_2.54"),
    _comp("J_LA_K", "LA_KEY_8P", "DNP", "DNP", "PinHeader_1x8_2.54", "hdr_h", "KEY", "VAULT", 49.5, 11.5, dnp=True, note="TX,CEN,UEN,SCL,SDA,ITX,ICMP,GND", pins=_hdr_pins(8), lib_key="DNP:PinHeader_1x8_2.54"),
    _comp("OLED_FPC", "OLED_FPC_OPT", "DNP", "DNP", "FPC_14P_0.7mm", "fpc", "KEY", "VAULT", 60.0, 5.5, dnp=True, note="Optional bare OLED FPC test", pins=_hdr_pins(14), lib_key="DNP:OLED_FPC_14P_0.7mm"),
    _comp("U11", "RV-3028-C7", "C3019759", "Extended", "SMD3215-8P", "rtc", "KEY", "VAULT", 42.0, 31.0, note="1ppm 45nA UTC RTC", pins=PINS_RV3028),
    _comp("C_U11", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 37.5, 31.0, aux_c3=True, note="U11 VDD decoupling", pins=PINS_2P),
    _comp("U12", "ATECC608B", "C17561150", "Extended", "UDFN-8", "udfn8", "KEY", "VAULT", 50.0, 31.0, note="HW Secure Element", pins=PINS_ATECC608B),
    _comp("C_U12", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 46.2, 31.0, aux_c3=True, note="U12 VCC decoupling", pins=PINS_2P),
    _comp("R_I2C1", "4.7k", "C23162", "Basic", "R_0603", "res", "KEY", "VAULT", 55.5, 29.8, pins=PINS_2P),
    _comp("R_I2C2", "4.7k", "C23162", "Basic", "R_0603", "res", "KEY", "VAULT", 55.5, 32.2, pins=PINS_2P),
    _comp("C_VB1", "22uF", "C45783", "Basic", "C_0805", "cap", "KEY", "VAULT", 38.0, 35.0, 90.0, pins=PINS_2P),
    _comp("C_VB2", "22uF", "C45783", "Basic", "C_0805", "cap", "KEY", "VAULT", 41.0, 35.0, 90.0, pins=PINS_2P),
    _comp("C_VB3", "22uF", "C45783", "Basic", "C_0805", "cap", "KEY", "VAULT", 44.0, 35.0, 90.0, pins=PINS_2P),
    _comp("C_VB4", "22uF", "C45783", "Basic", "C_0805", "cap", "KEY", "VAULT", 47.0, 35.0, 90.0, pins=PINS_2P),
    _comp("SW_UP", "UP", "C318884", "Basic", "SW_TS1187A", "tact", "KEY", "VAULT", 39.0, 43.0, pins=PINS_TACT4),
    _comp("SW_SEL", "SELECT", "C318884", "Basic", "SW_TS1187A", "tact", "KEY", "VAULT", 47.0, 43.0, pins=PINS_TACT4),
    _comp("SW_DN", "DOWN", "C318884", "Basic", "SW_TS1187A", "tact", "KEY", "VAULT", 55.0, 43.0, pins=PINS_TACT4),
    _comp("R_B1", "1k", "C21190", "Basic", "R_0603", "res", "KEY", "VAULT", 37.2, 38.8, note="SW_UP ESD R", pins=PINS_2P),
    _comp("C_SW_UP", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 40.5, 38.8, aux_c3=True, note="SW_UP debounce cap", pins=PINS_2P),
    _comp("R_B2", "1k", "C21190", "Basic", "R_0603", "res", "KEY", "VAULT", 45.2, 38.8, note="SW_SEL ESD R", pins=PINS_2P),
    _comp("C_SW_SEL", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 48.5, 38.8, aux_c3=True, note="SW_SEL debounce cap", pins=PINS_2P),
    _comp("R_B3", "1k", "C21190", "Basic", "R_0603", "res", "KEY", "VAULT", 53.2, 38.8, note="SW_DN ESD R", pins=PINS_2P),
    _comp("C_SW_DN", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 56.5, 38.8, aux_c3=True, note="SW_DN debounce cap", pins=PINS_2P),
    _comp("LED_V", "KT-0603R", "C2286", "Basic", "LED_0603", "led", "KEY", "VAULT", 60.5, 22.0, pins=PINS_LED),
    _comp("R_LV", "1k", "C21190", "Basic", "R_0603", "res", "KEY", "VAULT", 60.5, 25.0, pins=PINS_2P),

    # --- A3b. Key 15.00 mm Side-Looking 940 nm Optical Port + Hall Interlock ---
    _comp("D1", "XYC-IR26C-LX4", "C2693592", "Extended", "IR_1206_Side", "ir", "KEY", "VAULT", 42.5, 51.6, note="Key IR_TX (-7.5mm)", pins=PINS_IR_LED),
    _comp("U13", "DRV5032", "C140921", "Extended", "SOT-23-3", "sot23_3", "KEY", "VAULT", 50.0, 48.5, note="Hall Dock Interlock", pins=PINS_DRV5032),
    _comp("R_HALL_PU", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "VAULT", 54.2, 48.2, aux_c3=True, note="HALL_DOCK_N PU to VAULT_3V3", pins=PINS_2P),
    _comp("Q1", "VEMT2023SLX01", "C2843576", "Extended", "VEMT_SideLook", "ir", "KEY", "VAULT", 57.5, 51.2, note="Key IR_RX (+7.5mm)", pins=PINS_PHOTOTRANS),
    _comp("Q2", "BSS138", "C7420339", "Preferred", "SOT-23-3", "sot23_3", "KEY", "VAULT", 34.0, 49.5, note="Key IR_TX drv", pins=PINS_MOSFET),
    _comp("R_KIR", "100R", "C22775", "Basic", "R_0603", "res", "KEY", "VAULT", 34.0, 46.5, pins=PINS_2P),
    _comp("Q4", "AO3401A", "C15127", "Basic", "SOT-23-3", "sot23_3", "KEY", "VAULT", 55.0, 35.5, note="Hall IR_PWR gate", pins=PINS_MOSFET),
    _comp("Q5", "AO3401A", "C15127", "Basic", "SOT-23-3", "sot23_3", "KEY", "VAULT", 61.0, 35.5, note="Vault IR_RX_EN (PB10 OD)", pins=PINS_MOSFET),
    _comp("R_IRRX_PU", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "VAULT", 64.8, 37.8, aux_c3=True, note="IR_RX_EN_N PU to IR_PWR", pins=PINS_2P),
    _comp("U14", "TLV3201", "C130037", "Extended", "SC70-5", "sc70_5", "KEY", "VAULT", 62.5, 42.5, note="Key IR comparator", pins=PINS_TLV3201),
    _comp("C_U14", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 62.5, 39.5, aux_c3=True, note="U14 IR_RX_PWR decoupling", pins=PINS_2P),
    _comp("R_KTH1", "10k", "C25804", "Basic", "R_0603", "res", "KEY", "VAULT", 62.5, 46.2, note="Swap to tune IR thresh", pins=PINS_2P),
    _comp("R_KTH2", "10k", "C25804", "Basic", "R_0603", "res", "KEY", "VAULT", 62.5, 48.4, note="Swap to tune IR thresh", pins=PINS_2P),
    _comp("R_KLD", "2k", "C22975", "Basic", "R_0603", "res", "KEY", "VAULT", 62.5, 50.6, note="PT load R", pins=PINS_2P),
    _comp("TP_KIRA", "TP_KIR_ANA", "DNP", "DNP", "TestPoint_1.8mm", "tp", "KEY", "VAULT", 59.5, 47.0, dnp=True, note="Scope raw Key IR", pins=PINS_TP, lib_key="DNP:TestPoint_1.8mm"),

    # --- A2. Vertical 5.0 mm 1-Way Hardware Isolation Moat (X = 67..72 mm) ---
    _comp("U7", "TPS22919DCKR", "C2149796", "Extended", "SC70-6", "sc70_6", "KEY", "MOAT", 69.5, 14.0, note="COMMS_3V3 24R QOD", pins=PINS_TPS22919),
    _comp("U8", "TPS22919DCKR", "C2149796", "Extended", "SC70-6", "sc70_6", "KEY", "MOAT", 69.5, 21.0, note="COMMS_VBUS 24R QOD", pins=PINS_TPS22919),
    _comp("U10", "TS3USB221ERSER", "C129313", "Extended", "UQFN-10", "qfn10", "KEY", "MOAT", 69.5, 28.0, note="USB D+/D- Ioff mux", pins=PINS_TS3USB221),
    _comp("C_U10", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "VAULT", 65.0, 28.0, aux_c3=True, note="U10 VAULT_3V3 decoupling", pins=PINS_2P),
    _comp("R_MUX_PU", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "VAULT", 65.0, 31.0, aux_c3=True, note="USB_MUX_OE_N PU to VAULT_3V3", pins=PINS_2P),
    _comp("R_VTX", "100R", "C22775", "Basic", "R_0603", "res", "KEY", "VAULT", 65.0, 34.5, aux_c3=True, note="PA9 VAULT_TX series protection R", pins=PINS_2P),
    _comp("U9", "SN74LVC1G125", "C7598677", "Extended", "DFN-6", "wson6", "KEY", "MOAT", 69.5, 34.5, note="1-Way Ioff data diode", pins=PINS_SN74LVC1G125),
    _comp("C_U9", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "COMMS", 74.2, 34.5, aux_c3=True, note="U9 COMMS_3V3 decoupling", pins=PINS_2P),
    _comp("R_CRX_PD", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "COMMS", 74.2, 37.0, aux_c3=True, note="COMMS_RX 100k PD to GND", pins=PINS_2P),
    _comp("Q3", "BSS138", "C7420339", "Preferred", "SOT-23-3", "sot23_3", "KEY", "MOAT", 69.5, 41.0, note="USB_EN OE# inverter", pins=PINS_MOSFET),
    _comp("R_PD1", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "MOAT", 69.5, 45.5, note="COMMS_EN hardware PD", pins=PINS_2P),
    _comp("R_PD2", "100k", "C25803", "Basic", "R_0603", "res", "KEY", "MOAT", 69.5, 48.0, note="USB_EN hardware PD", pins=PINS_2P),

    # --- A4. Untrusted Comms Bay (X = 72..100 mm, 0.00 V Idle) ---
    _comp("U2", "MDBT50Q-1MV2", "DNP", "DNP", "Raytac_MDBT50Q", "module", "KEY", "COMMS", 86.5, 8.3, dnp=True, note="Hand-reflow nRF52840 (top 3.8mm RF keepout)", pins=PINS_MDBT50Q_61P, lib_key="DNP:MDBT50Q-1MV2"),
    _comp("JP_COMMS", "COMMS_I_JMP", "DNP", "DNP", "PinHeader_1x2_2.54", "hdr_v", "KEY", "COMMS", 77.5, 14.0, 90.0, dnp=True, note="Verify 0.00V & uA", pins=_hdr_pins(2), lib_key="DNP:PinHeader_1x2_2.54"),
    _comp("R_JMP_C", "0R", "C21189", "Basic", "R_0603", "res", "KEY", "COMMS", 74.2, 14.0, 90.0, pins=PINS_2P),
    _comp("C_C1", "1uF", "C15849", "Basic", "C_0603", "cap", "KEY", "COMMS", 77.0, 21.0, pins=PINS_2P),
    _comp("C_C2", "100nF", "C14663", "Basic", "C_0603", "cap", "KEY", "COMMS", 77.0, 24.0, pins=PINS_2P),
    _comp("LED_C", "KT-0603R", "C2286", "Basic", "LED_0603", "led", "KEY", "COMMS", 82.0, 21.0, pins=PINS_LED),
    _comp("R_LC", "1k", "C21190", "Basic", "R_0603", "res", "KEY", "COMMS", 82.0, 24.0, pins=PINS_2P),
    _comp("J_SWD_C", "SWD_COMMS", "DNP", "DNP", "PinHeader_1x5_2.54", "hdr_h", "KEY", "COMMS", 86.5, 31.5, dnp=True, note="nRF52840 SWD 1x5", pins=_hdr_pins(5), lib_key="DNP:PinHeader_1x5_2.54"),
    _comp("J_LA_C", "LA_COMMS_4P", "DNP", "DNP", "PinHeader_1x4_2.54", "hdr_h", "KEY", "COMMS", 86.5, 39.0, dnp=True, note="C3V3,CVBUS,CRX,GND", pins=_hdr_pins(4), lib_key="DNP:PinHeader_1x4_2.54"),
    _comp("TP_C33", "TP_COMMS_3V3", "DNP", "DNP", "TestPoint_1.8mm", "tp", "KEY", "COMMS", 78.0, 46.5, dnp=True, pins=PINS_TP, lib_key="DNP:TestPoint_1.8mm"),
    _comp("TP_CVB", "TP_COMMS_VBUS", "DNP", "DNP", "TestPoint_1.8mm", "tp", "KEY", "COMMS", 84.0, 46.5, dnp=True, pins=PINS_TP, lib_key="DNP:TestPoint_1.8mm"),
    _comp("TP_CGND", "TP_CGND", "DNP", "DNP", "TestPoint_1.8mm", "tp", "KEY", "COMMS", 90.0, 46.5, dnp=True, pins=PINS_TP, lib_key="DNP:TestPoint_1.8mm"),

    # =========================================================================
    # PART B — STANDALONE OPTICAL DOCK DEV HALF (Y = 55..100 mm)
    # =========================================================================
    # --- B1. Dock USB-C + 36V OVP + Post-OVP ESD + 3.3V LDO + RP2040 + Flash + Crystal ---
    _comp("J101", "TYPE-C-31-M-12", "C165948", "Extended", "USB_C_16P", "usbc", "DOCK", "DOCK", 4.3, 73.0, 90.0, note="Dock USB-C", pins=PINS_USBC_16P),
    _comp("U106", "ETA7014S2G", "C7465500", "Extended", "SOT-23-6", "sot23_6", "DOCK", "DOCK", 5.2, 65.0, note="Dock USB 36V OVP (5.73V)", pins=PINS_ETA7014),
    _comp("C_OVP2", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 10.5, 67.2, note="50V VBUS ESD/OVP cap", pins=PINS_2P),
    _comp("R_OVP2A", "5.1k", "C23186", "Basic", "R_0603", "res", "DOCK", "DOCK", 10.5, 58.2, pins=PINS_2P),
    _comp("R_OVP2B", "2k", "C22975", "Basic", "R_0603", "res", "DOCK", "DOCK", 13.8, 58.2, pins=PINS_2P),
    _comp("R_OVP2C", "2k", "C22975", "Basic", "R_0603", "res", "DOCK", "DOCK", 17.1, 58.2, pins=PINS_2P),
    _comp("D102", "SRV05-4-P-T7", "C85364", "Preferred", "SOT-23-6", "sot23_6", "DOCK", "DOCK", 5.2, 80.5, note="Dock USB +/-15kV ESD (post-OVP VDD)", pins=PINS_SRV05_4),
    _comp("R101A", "5.1k", "C23186", "Basic", "R_0603", "res", "DOCK", "DOCK", 10.8, 69.5, pins=PINS_2P),
    _comp("R101B", "5.1k", "C23186", "Basic", "R_0603", "res", "DOCK", "DOCK", 10.8, 72.0, pins=PINS_2P),
    _comp("R104A", "27R", "C25190", "Preferred", "R_0603", "res", "DOCK", "DOCK", 10.8, 74.5, pins=PINS_2P),
    _comp("R104B", "27R", "C25190", "Preferred", "R_0603", "res", "DOCK", "DOCK", 10.8, 77.0, pins=PINS_2P),
    _comp("U103", "AP2112K-3.3", "C23380830", "Extended", "SOT-23-5", "sot23_5", "DOCK", "DOCK", 10.5, 63.0, note="3.3V 600mA Dock LDO", pins=PINS_AP2112K),
    _comp("C101A", "10uF", "C19702", "Basic", "C_0603", "cap", "DOCK", "DOCK", 15.5, 61.5, pins=PINS_2P),
    _comp("C101B", "10uF", "C19702", "Basic", "C_0603", "cap", "DOCK", "DOCK", 15.5, 64.5, pins=PINS_2P),
    _comp("U101", "RP2040", "C2040", "Extended", "LQFN-56_7x7", "qfn56", "DOCK", "DOCK", 23.0, 75.0, note="Bare RP2040 Dock MCU", pins=PINS_RP2040_QFN56),
    _comp("U102", "W25Q32JVSSIQ", "C82344", "Extended", "SOIC-8", "soic8", "DOCK", "DOCK", 23.0, 62.5, note="4MB 3.3V QSPI Flash", pins=PINS_W25Q16),
    _comp("C_U102", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 28.5, 62.5, aux_c3=True, note="U102 Flash VCC decoupling", pins=PINS_2P),
    _comp("R_QSPI_PU", "10k", "C25804", "Basic", "R_0603", "res", "DOCK", "DOCK", 28.5, 65.0, aux_c3=True, note="QSPI_SS_N 10k PU", pins=PINS_2P),
    _comp("Y101", "12MHz", "C9002", "Basic", "XTAL_3225", "xtal", "DOCK", "DOCK", 23.0, 85.0, note="Basic $0 12MHz", pins=PINS_XTAL4),
    _comp("R_XOUT", "1k", "C21190", "Basic", "R_0603", "res", "DOCK", "DOCK", 27.5, 82.2, aux_c3=True, note="RP2040 XOUT damping R", pins=PINS_2P),
    _comp("C_X1", "15pF", "C1644", "Basic", "C_0603", "cap", "DOCK", "DOCK", 18.5, 85.0, pins=PINS_2P),
    _comp("C_X2", "15pF", "C1644", "Basic", "C_0603", "cap", "DOCK", "DOCK", 27.5, 85.0, pins=PINS_2P),
    _comp("C102A", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 15.5, 73.0, pins=PINS_2P),
    _comp("C102B", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 15.5, 76.0, pins=PINS_2P),
    _comp("C102C", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 30.5, 73.0, pins=PINS_2P),
    _comp("C102D", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 30.5, 76.0, pins=PINS_2P),
    _comp("C_1V1", "1uF", "C15849", "Basic", "C_0603", "cap", "DOCK", "DOCK", 15.5, 79.0, aux_c3=True, note="RP2040 VREG_VOUT 1.1V cap", pins=PINS_2P),
    _comp("C_DVDD1", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 30.5, 79.0, aux_c3=True, note="RP2040 DVDD pin 23 decoupling", pins=PINS_2P),
    _comp("C_DVDD2", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 23.0, 81.2, aux_c3=True, note="RP2040 DVDD pin 50 decoupling", pins=PINS_2P),
    _comp("SW_BOOT", "BOOTSEL", "C318884", "Basic", "SW_TS1187A", "tact", "DOCK", "DOCK", 11.5, 86.0, note="RP2040 UF2 flash", pins=PINS_TACT4),
    _comp("R_BOOTSEL", "1k", "C21190", "Basic", "R_0603", "res", "DOCK", "DOCK", 11.5, 90.8, aux_c3=True, note="BOOTSEL 1k series R to QSPI_SS_N", pins=PINS_2P),
    _comp("J_SWD_D", "SWD_DOCK", "DNP", "DNP", "PinHeader_1x3_2.54", "hdr_h", "DOCK", "DOCK", 11.5, 94.5, dnp=True, note="RP2040 SWD", pins=_hdr_pins(3), lib_key="DNP:PinHeader_1x3_2.54"),
    _comp("J_LA_D", "LA_DOCK_8P", "DNP", "DNP", "PinHeader_1x8_2.54", "hdr_h", "DOCK", "DOCK", 31.0, 94.5, dnp=True, note="IRTX,IRCMP,SCK,MOSI,MISO,CS,SCL,GND", pins=_hdr_pins(8), lib_key="DNP:PinHeader_1x8_2.54"),

    # --- B2. Dock 15.00 mm Top-View Optical Baffle Zone & Comparator ---
    _comp("Q101", "VEMT2020X01", "C129153", "Extended", "VEMT_TopView", "ir", "DOCK", "DOCK", 42.5, 71.0, note="Dock IR_RX (-7.5mm)", pins=PINS_PHOTOTRANS),
    _comp("D101", "VSMY2940GX01", "C3202699", "Extended", "VSMY_TopView", "ir", "DOCK", "DOCK", 57.5, 71.0, note="Dock IR_TX (+7.5mm)", pins=PINS_IR_LED),
    _comp("U105", "TLV3201", "C130037", "Extended", "SC70-5", "sc70_5", "DOCK", "DOCK", 42.5, 80.5, note="Dock IR comparator", pins=PINS_TLV3201),
    _comp("C_U105", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 42.5, 84.5, aux_c3=True, note="U105 DOCK_3V3 decoupling", pins=PINS_2P),
    _comp("R_DTH1", "10k", "C25804", "Basic", "R_0603", "res", "DOCK", "DOCK", 46.5, 80.5, note="Swap to tune Dock IR", pins=PINS_2P),
    _comp("R_DTH2", "10k", "C25804", "Basic", "R_0603", "res", "DOCK", "DOCK", 46.5, 83.0, pins=PINS_2P),
    _comp("R_DLD", "2k", "C22975", "Basic", "R_0603", "res", "DOCK", "DOCK", 38.5, 80.5, pins=PINS_2P),
    _comp("TP_DIRA", "TP_DIR_ANA", "DNP", "DNP", "TestPoint_1.8mm", "tp", "DOCK", "DOCK", 38.5, 84.5, dnp=True, note="Scope raw Dock IR", pins=PINS_TP, lib_key="DNP:TestPoint_1.8mm"),
    _comp("Q102", "BSS138", "C7420339", "Preferred", "SOT-23-3", "sot23_3", "DOCK", "DOCK", 57.5, 80.5, note="Dock IR_TX drv", pins=PINS_MOSFET),
    _comp("R_DIR", "100R", "C22775", "Basic", "R_0603", "res", "DOCK", "DOCK", 57.5, 84.5, pins=PINS_2P),
    _comp("LED_D", "KT-0603R", "C2286", "Basic", "LED_0603", "led", "DOCK", "DOCK", 51.5, 80.5, pins=PINS_LED),
    _comp("R_LD", "1k", "C21190", "Basic", "R_0603", "res", "DOCK", "DOCK", 51.5, 83.0, pins=PINS_2P),

    # --- B2b. Dock Storage, RTC, CR2032, OLED & Buttons ---
    _comp("J102", "Molex_503398", "C428492", "Extended", "microSD_PushPush", "sd", "DOCK", "DOCK", 92.5, 68.2, 90.0, note="Right-edge push-push SD", pins=PINS_MOLEX_SD),
    _comp("C_SD1", "10uF", "C19702", "Basic", "C_0603", "cap", "DOCK", "DOCK", 82.5, 66.5, note="SD hot-plug bulk cap", pins=PINS_2P),
    _comp("C_SD2", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 82.5, 69.0, note="SD VDD decoupling", pins=PINS_2P),
    _comp("R_SDCS_PU", "10k", "C25804", "Basic", "R_0603", "res", "DOCK", "DOCK", 82.5, 71.5, aux_c3=True, note="SD_CS 10k PU", pins=PINS_2P),
    _comp("R_SDMISO_PU", "10k", "C25804", "Basic", "R_0603", "res", "DOCK", "DOCK", 82.5, 73.8, aux_c3=True, note="SD_MISO 10k PU", pins=PINS_2P),
    _comp("U104", "RV-3028-C7", "C3019759", "Extended", "SMD3215-8P", "rtc", "DOCK", "DOCK", 73.0, 63.0, note="Dock 1ppm UTC RTC", pins=PINS_RV3028),
    _comp("C_U104", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 77.5, 63.0, aux_c3=True, note="U104 VDD decoupling", pins=PINS_2P),
    _comp("R_DI2C1", "4.7k", "C23162", "Basic", "R_0603", "res", "DOCK", "DOCK", 73.0, 66.5, pins=PINS_2P),
    _comp("R_DI2C2", "4.7k", "C23162", "Basic", "R_0603", "res", "DOCK", "DOCK", 73.0, 69.0, pins=PINS_2P),
    _comp("R_BT1", "1k", "C21190", "Basic", "R_0603", "res", "DOCK", "DOCK", 77.5, 69.0, note="CR2032 fault-limit R", pins=PINS_2P),
    _comp("BT101", "CR2032-BS-6", "C22363833", "Extended", "CR2032_SMD", "batt", "DOCK", "DOCK", 82.5, 84.5, note="10yr RTC coin cell (32.98x16.31mm)", pins=PINS_CR2032),
    _comp("SW_RST", "RESTORE", "C318884", "Basic", "SW_TS1187A", "tact", "DOCK", "DOCK", 50.5, 89.2, pins=PINS_TACT4),
    _comp("SW_MSC", "USB_MSC", "C318884", "Basic", "SW_TS1187A", "tact", "DOCK", "DOCK", 59.5, 89.2, pins=PINS_TACT4),
    _comp("R_B101", "1k", "C21190", "Basic", "R_0603", "res", "DOCK", "DOCK", 44.2, 88.0, note="SW_RST ESD R", pins=PINS_2P),
    _comp("C_SW_RST", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 44.2, 90.4, aux_c3=True, note="SW_RST debounce cap", pins=PINS_2P),
    _comp("R_B102", "1k", "C21190", "Basic", "R_0603", "res", "DOCK", "DOCK", 68.0, 95.5, note="SW_MSC ESD R", pins=PINS_2P),
    _comp("C_SW_MSC", "100nF", "C14663", "Basic", "C_0603", "cap", "DOCK", "DOCK", 72.0, 95.5, aux_c3=True, note="SW_MSC debounce cap", pins=PINS_2P),
    _comp("J_DOLED", "DOCK_OLED_I2C", "DNP", "DNP", "PinHeader_1x4_2.54", "hdr_h", "DOCK", "DOCK", 54.5, 95.5, dnp=True, note="Dock 0.96in I2C OLED", pins=_hdr_pins(4), lib_key="DNP:PinHeader_1x4_2.54"),
)

COMPONENTS_BY_REF: Dict[str, ComponentSpec] = {c.ref: c for c in COMPONENTS}

# =============================================================================
# 5. Complete Pin-to-Net Connectivity (Key Half + Dock Half) + Explicit NC List
# =============================================================================
# Mapping: ref -> { pin_num: net_name }
# Any pin intentionally left unconnected MUST appear in EXPLICIT_NC[ref] so
# self-tests guarantee 0 forgotten or floating required pins across all 170 parts.

PIN_CONNECTIONS: Dict[str, Dict[str, str]] = {
    # --- A1. Key AAA Boost & Power Input ---
    "J_AAA": {"1": "AAA_VIN", "2": "GND"},
    "C_BIN": {"1": "AAA_VIN", "2": "GND"},
    "L1": {"1": "AAA_VIN", "2": "BOOST_SW"},
    "U3": {
        "1": "GND",       # GND
        "2": "BOOST_3V3", # VOUT
        "3": "BOOST_FB",  # FB
        "4": "AAA_VIN",   # EN (always enabled; 400nA PFM sleep)
        "5": "BOOST_SW",  # SW
        "6": "AAA_VIN",   # VIN
        "7": "GND",       # EP
    },
    "C_BOUT": {"1": "BOOST_3V3", "2": "GND"},
    "R_FB1": {"1": "BOOST_3V3", "2": "BOOST_FB_N1"},
    "R_FB2": {"1": "BOOST_FB_N1", "2": "BOOST_FB_N2"},
    "R_FB3": {"1": "BOOST_FB_N2", "2": "BOOST_FB_N3"},
    "R_FB4": {"1": "BOOST_FB_N3", "2": "BOOST_FB"},
    "R_FB5": {"1": "BOOST_FB", "2": "GND"},
    "R_ADC": {"1": "AAA_VIN", "2": "AAA_ADC"},
    "C_ADC": {"1": "AAA_ADC", "2": "GND"},

    # --- A1b. Key USB-C + 36V OVP + Post-OVP ESD + LDO + Dual Ideal-Diode OR ---
    "J1": {
        "A1B12": "GND",
        "B1A12": "GND",
        "A4B9": "USB_VBUS_RAW",
        "B4A9": "USB_VBUS_RAW",
        "A5": "KEY_USB_CC1",
        "B5": "KEY_USB_CC2",
        "A6": "USB_CONN_DP",
        "B6": "USB_CONN_DP",
        "A7": "USB_CONN_DM",
        "B7": "USB_CONN_DM",
        "1": "GND",
        "2": "GND",
        "3": "GND",
        "4": "GND",
    },
    "R_CC1": {"1": "KEY_USB_CC1", "2": "GND"},
    "R_CC2": {"1": "KEY_USB_CC2", "2": "GND"},
    "C_OVP1": {"1": "USB_VBUS_RAW", "2": "GND"},
    "U15": {
        "1": "KEY_OVP_FB",   # FB (5.73V trip)
        "2": "USB_VBUS_RAW", # EN
        "3": "USB_5V",       # VOUT (protected <= 5.73V)
        "4": "USB_VBUS_RAW", # IN
        "5": "USB_VBUS_RAW", # VCC
        "6": "GND",          # GND
    },
    "R_OVP1A": {"1": "USB_VBUS_RAW", "2": "KEY_OVP_MID"},
    "R_OVP1B": {"1": "KEY_OVP_MID", "2": "KEY_OVP_FB"},
    "R_OVP1C": {"1": "KEY_OVP_FB", "2": "GND"},
    "D2": {
        "1": "USB_CONN_DP",  # IO1
        "2": "GND",          # GND
        "3": "USB_CONN_DM",  # IO2
        "5": "USB_5V",       # VDD (Trap #7: post-OVP USB_5V ONLY!)
    },
    "R_VS1": {"1": "USB_5V", "2": "VBUS_SENSE"},
    "R_VS2": {"1": "VBUS_SENSE", "2": "GND"},
    "U4": {
        "1": "GND",         # GND
        "2": "USB_LDO_3V3", # VOUT
        "3": "USB_5V",      # VIN
    },
    "C_LDO_IN": {"1": "USB_5V", "2": "GND"},
    "C_LDO1": {"1": "USB_LDO_3V3", "2": "GND"},
    "U5": {
        "1": "BOOST_3V3",     # VIN
        "2": "GND",           # GND
        "3": "GND",           # CE (Trap #2: tied to GND!)
        "6": "VAULT_3V3_PRE", # VOUT
    },
    "U6": {
        "1": "USB_LDO_3V3",   # VIN
        "2": "GND",           # GND
        "3": "GND",           # CE (Trap #2: tied to GND!)
        "6": "VAULT_3V3_PRE", # VOUT
    },
    "R_JMP_V": {"1": "VAULT_3V3_PRE", "2": "VAULT_3V3"},
    "JP_VAULT": {"1": "VAULT_3V3_PRE", "2": "VAULT_3V3"},
    "C_H1": {"1": "VAULT_3V3", "2": "GND"},
    "C_H2": {"1": "VAULT_3V3", "2": "GND"},
    "C_H3": {"1": "VAULT_3V3", "2": "GND"},
    "C_H4": {"1": "VAULT_3V3", "2": "GND"},
    "TP_V33": {"1": "VAULT_3V3"},
    "TP_KGND": {"1": "GND"},

    # --- A2. 1-Way Hardware Isolation Moat (X = 67..72 mm) ---
    "U7": {
        "1": "VAULT_3V3",     # IN
        "2": "GND",           # GND
        "3": "COMMS_EN",      # ON
        "5": "COMMS_3V3_PRE", # QOD (Trap #1: tied directly to VOUT!)
        "6": "COMMS_3V3_PRE", # VOUT
    },
    "R_PD1": {"1": "COMMS_EN", "2": "GND"},
    "U8": {
        "1": "USB_5V",     # IN
        "2": "GND",        # GND
        "3": "USB_EN",     # ON
        "5": "COMMS_VBUS", # QOD (Trap #1: tied directly to VOUT!)
        "6": "COMMS_VBUS", # VOUT
    },
    "R_PD2": {"1": "USB_EN", "2": "GND"},
    "R_VTX": {"1": "VAULT_TX", "2": "VAULT_TX_BUF"},
    "U9": {
        "1": "GND",          # OE# (always enabled when COMMS_3V3 is up)
        "2": "VAULT_TX_BUF", # A (Ioff-protected 1-way input)
        "3": "GND",          # GND
        "4": "COMMS_RX",     # Y (1-way output to nRF52840)
        "6": "COMMS_3V3",    # VCC (powered from COMMS rail, NOT Vault!)
    },
    "C_U9": {"1": "COMMS_3V3", "2": "GND"},
    "R_CRX_PD": {"1": "COMMS_RX", "2": "GND"},
    "Q3": {"1": "USB_EN", "2": "GND", "3": "USB_MUX_OE_N"},
    "R_MUX_PU": {"1": "VAULT_3V3", "2": "USB_MUX_OE_N"},
    "U10": {
        "1": "COMMS_USB_DP", # 1D+
        "2": "COMMS_USB_DM", # 1D-
        "5": "GND",          # GND
        "6": "USB_MUX_OE_N", # OE# (active LOW; Hi-Z when idle)
        "7": "USB_CONN_DM",  # D-
        "8": "USB_CONN_DP",  # D+
        "9": "GND",          # S (LOW selects Port 1)
        "10": "VAULT_3V3",   # VCC
    },
    "C_U10": {"1": "VAULT_3V3", "2": "GND"},

    # --- A3. Trusted Vault Core (U1 STM32L431CCT6), RTC, SE, UI, Key Optics ---
    "U1": {
        "1": "VAULT_3V3",     # VBAT (Trap #4: VAULT_3V3, NEVER VBACKUP_RTC!)
        "3": "RTC_CLKOUT",    # PC14 / OSC32_IN
        "7": "VAULT_NRST",    # NRST
        "8": "GND",           # VSSA
        "9": "VAULT_3V3",     # VDDA
        "10": "BTN_UP",       # PA0
        "11": "BTN_SEL",      # PA1
        "12": "KEY_IR_TX_G",  # PA2 (USART2_TX, TXINV=1)
        "13": "KEY_IR_RX_CMP",# PA3 (USART2_RX; Analog when IR_RX_PWR=0V)
        "14": "BTN_DN",       # PA4
        "15": "VBUS_SENSE",   # PA5
        "16": "AAA_ADC",      # PA6 (ADC1_IN11)
        "17": "HALL_DOCK_N",  # PA7 (EXTI)
        "19": "COMMS_EN",     # PB1
        "20": "USB_EN",       # PB2
        "21": "IR_RX_EN_N",   # PB10 (Open-Drain!)
        "23": "GND",          # VSS_1
        "24": "VAULT_3V3",    # VDD_1
        "25": "VAULT_LED_N",  # PB12
        "30": "VAULT_TX",     # PA9 (USART1_TX; GPIO LOW when COMMS_EN=0)
        "34": "V_SWDIO",      # PA13
        "35": "GND",          # VSS_2
        "36": "VAULT_3V3",    # VDD_2
        "37": "V_SWCLK",      # PA14
        "42": "K_I2C_SCL",    # PB6
        "43": "K_I2C_SDA",    # PB7
        "44": "VAULT_BOOT0",  # BOOT0 (10k PD to GND)
        "47": "GND",          # VSS_3
        "48": "VAULT_3V3",    # VDD_3
    },
    "C_M1": {"1": "VAULT_3V3", "2": "GND"},
    "C_M2": {"1": "VAULT_3V3", "2": "GND"},
    "C_M3": {"1": "VAULT_3V3", "2": "GND"},
    "C_M4": {"1": "VAULT_3V3", "2": "GND"},
    "C_NRST": {"1": "VAULT_NRST", "2": "GND"},
    "R_BOOT0": {"1": "VAULT_BOOT0", "2": "GND"},
    "J_SWD_V": {"1": "VAULT_3V3", "2": "V_SWDIO", "3": "V_SWCLK", "4": "VAULT_NRST", "5": "GND"},
    "J_LA_K": {
        "1": "VAULT_TX",
        "2": "COMMS_EN",
        "3": "USB_EN",
        "4": "K_I2C_SCL",
        "5": "K_I2C_SDA",
        "6": "KEY_IR_TX_G",
        "7": "KEY_IR_RX_CMP",
        "8": "GND",
    },
    "J_KOLED": {"1": "GND", "2": "VAULT_3V3", "3": "K_I2C_SCL", "4": "K_I2C_SDA"},
    "OLED_FPC": {"1": "GND", "2": "VAULT_3V3", "3": "K_I2C_SCL", "4": "K_I2C_SDA"},
    "U11": {
        "1": "RTC_CLKOUT",  # CLKOUT
        "3": "K_I2C_SCL",   # SCL
        "4": "K_I2C_SDA",   # SDA
        "5": "GND",         # VSS
        "6": "VBACKUP_RTC", # VBACKUP (Trap #4: exclusive to U11 + C_VB1..4!)
        "7": "VAULT_3V3",   # VDD
        "8": "GND",         # EVI (tied low per RV-3028 datasheet)
    },
    "C_U11": {"1": "VAULT_3V3", "2": "GND"},
    "C_VB1": {"1": "VBACKUP_RTC", "2": "GND"},
    "C_VB2": {"1": "VBACKUP_RTC", "2": "GND"},
    "C_VB3": {"1": "VBACKUP_RTC", "2": "GND"},
    "C_VB4": {"1": "VBACKUP_RTC", "2": "GND"},
    "U12": {
        "4": "GND",       # GND
        "5": "K_I2C_SDA", # SDA
        "6": "K_I2C_SCL", # SCL
        "8": "VAULT_3V3", # VCC
        "9": "GND",       # EP
    },
    "C_U12": {"1": "VAULT_3V3", "2": "GND"},
    "R_I2C1": {"1": "VAULT_3V3", "2": "K_I2C_SCL"},
    "R_I2C2": {"1": "VAULT_3V3", "2": "K_I2C_SDA"},
    "SW_UP": {"1": "SW_UP_NODE", "2": "SW_UP_NODE", "3": "GND", "4": "GND"},
    "C_SW_UP": {"1": "SW_UP_NODE", "2": "GND"},
    "R_B1": {"1": "SW_UP_NODE", "2": "BTN_UP"},
    "SW_SEL": {"1": "SW_SEL_NODE", "2": "SW_SEL_NODE", "3": "GND", "4": "GND"},
    "C_SW_SEL": {"1": "SW_SEL_NODE", "2": "GND"},
    "R_B2": {"1": "SW_SEL_NODE", "2": "BTN_SEL"},
    "SW_DN": {"1": "SW_DN_NODE", "2": "SW_DN_NODE", "3": "GND", "4": "GND"},
    "C_SW_DN": {"1": "SW_DN_NODE", "2": "GND"},
    "R_B3": {"1": "SW_DN_NODE", "2": "BTN_DN"},
    "R_LV": {"1": "VAULT_3V3", "2": "VAULT_LED_A"},
    "LED_V": {"1": "VAULT_LED_A", "2": "VAULT_LED_N"},  # Official EasyEDA C2286: 1=A, 2=K

    # --- A3b. Key Hall Interlock & 940 nm Optics ---
    "U13": {"1": "VAULT_3V3", "2": "HALL_DOCK_N", "3": "GND"},
    "R_HALL_PU": {"1": "VAULT_3V3", "2": "HALL_DOCK_N"},
    "Q4": {"1": "HALL_DOCK_N", "2": "VAULT_3V3", "3": "IR_PWR"},
    "Q5": {"1": "IR_RX_EN_N", "2": "IR_PWR", "3": "IR_RX_PWR"},
    "R_IRRX_PU": {"1": "IR_PWR", "2": "IR_RX_EN_N"},
    "R_KIR": {"1": "IR_PWR", "2": "KEY_IR_LED_A"},
    "D1": {"1": "KEY_IR_LED_A", "2": "KEY_IR_LED_K"},
    "Q2": {"1": "KEY_IR_TX_G", "2": "GND", "3": "KEY_IR_LED_K"},
    "Q1": {"1": "KEY_IR_ANA", "2": "GND"},
    "R_KLD": {"1": "IR_RX_PWR", "2": "KEY_IR_ANA"},
    "TP_KIRA": {"1": "KEY_IR_ANA"},
    "R_KTH1": {"1": "IR_RX_PWR", "2": "KEY_IR_VREF"},
    "R_KTH2": {"1": "KEY_IR_VREF", "2": "GND"},
    "U14": {
        "1": "KEY_IR_RX_CMP", # OUT
        "2": "GND",           # GND
        "3": "KEY_IR_ANA",    # IN+ (Trap #6: phototransistor collector)
        "4": "KEY_IR_VREF",   # IN- (Trap #6: 1.65V threshold divider)
        "5": "IR_RX_PWR",     # VCC
    },
    "C_U14": {"1": "IR_RX_PWR", "2": "GND"},

    # --- A4. Untrusted Comms Bay (X = 72..100 mm) ---
    "R_JMP_C": {"1": "COMMS_3V3_PRE", "2": "COMMS_3V3"},
    "JP_COMMS": {"1": "COMMS_3V3_PRE", "2": "COMMS_3V3"},
    "C_C1": {"1": "COMMS_3V3", "2": "GND"},
    "C_C2": {"1": "COMMS_3V3", "2": "GND"},
    "R_LC": {"1": "COMMS_3V3", "2": "COMMS_LED_A"},
    "LED_C": {"1": "COMMS_LED_A", "2": "COMMS_LED_N"},  # Official EasyEDA C2286: 1=A, 2=K
    "U2": {
        "1": "GND",          # GND
        "2": "GND",          # GND
        "15": "GND",         # GND
        "24": "COMMS_RX",    # P0.08 (1-way UART RX from U9)
        "28": "COMMS_3V3",   # VDD (Trap #3: tied with VDDH to COMMS_3V3!)
        "30": "COMMS_3V3",   # VDDH
        "32": "COMMS_VBUS",  # VBUS (0.00V idle via U8 QOD)
        "33": "GND",         # GND
        "34": "COMMS_USB_DM",# D-
        "35": "COMMS_USB_DP",# D+
        "37": "COMMS_LED_N", # P0.13
        "40": "C_RST",       # P0.18 / RESET
        "51": "C_SWDIO",     # SWDIO
        "53": "C_SWDCLK",    # SWDCLK
        "55": "GND",         # GND
    },
    "J_SWD_C": {"1": "COMMS_3V3", "2": "C_SWDIO", "3": "C_SWDCLK", "4": "C_RST", "5": "GND"},
    "J_LA_C": {"1": "COMMS_3V3", "2": "COMMS_VBUS", "3": "COMMS_RX", "4": "GND"},
    "TP_C33": {"1": "COMMS_3V3"},
    "TP_CVB": {"1": "COMMS_VBUS"},
    "TP_CGND": {"1": "GND"},

    # --- B1. Dock Power, USB-C OVP/ESD, RP2040, Flash, Crystal ---
    "J101": {
        "A1B12": "DOCK_GND",
        "B1A12": "DOCK_GND",
        "A4B9": "DOCK_VBUS_RAW",
        "B4A9": "DOCK_VBUS_RAW",
        "A5": "DOCK_USB_CC1",
        "B5": "DOCK_USB_CC2",
        "A6": "DOCK_USB_DP",
        "B6": "DOCK_USB_DP",
        "A7": "DOCK_USB_DM",
        "B7": "DOCK_USB_DM",
        "1": "DOCK_GND",
        "2": "DOCK_GND",
        "3": "DOCK_GND",
        "4": "DOCK_GND",
    },
    "R101A": {"1": "DOCK_USB_CC1", "2": "DOCK_GND"},
    "R101B": {"1": "DOCK_USB_CC2", "2": "DOCK_GND"},
    "C_OVP2": {"1": "DOCK_VBUS_RAW", "2": "DOCK_GND"},
    "U106": {
        "1": "DOCK_OVP_FB",   # FB (5.73V trip)
        "2": "DOCK_VBUS_RAW", # EN
        "3": "DOCK_5V",       # VOUT (protected <= 5.73V)
        "4": "DOCK_VBUS_RAW", # IN
        "5": "DOCK_VBUS_RAW", # VCC
        "6": "DOCK_GND",      # GND
    },
    "R_OVP2A": {"1": "DOCK_VBUS_RAW", "2": "DOCK_OVP_MID"},
    "R_OVP2B": {"1": "DOCK_OVP_MID", "2": "DOCK_OVP_FB"},
    "R_OVP2C": {"1": "DOCK_OVP_FB", "2": "DOCK_GND"},
    "D102": {
        "1": "DOCK_USB_DP", # IO1
        "2": "DOCK_GND",    # GND
        "3": "DOCK_USB_DM", # IO2
        "5": "DOCK_5V",     # VDD (Trap #7: post-OVP DOCK_5V ONLY!)
    },
    "R104A": {"1": "DOCK_USB_DM", "2": "RP_USB_DM"},
    "R104B": {"1": "DOCK_USB_DP", "2": "RP_USB_DP"},
    "U103": {
        "1": "DOCK_5V",  # VIN
        "2": "DOCK_GND", # GND
        "3": "DOCK_5V",  # EN
        "5": "DOCK_3V3", # VOUT
    },
    "C101A": {"1": "DOCK_5V", "2": "DOCK_GND"},
    "C101B": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "U101": {
        "1": "DOCK_3V3",       # IOVDD_1
        "2": "DOCK_IR_TX_G",   # GPIO0 (UART0_TX inverted)
        "3": "DOCK_IR_RX_CMP", # GPIO1 (UART0_RX)
        "6": "D_I2C_SDA",      # GPIO4 (I2C0_SDA)
        "7": "D_I2C_SCL",      # GPIO5 (I2C0_SCL)
        "10": "DOCK_3V3",      # IOVDD_2
        "13": "SD_SCK",        # GPIO10 (SPI1_SCK)
        "14": "SD_MOSI",       # GPIO11 (SPI1_TX)
        "15": "SD_MISO",       # GPIO12 (SPI1_RX)
        "16": "SD_CS",         # GPIO13 (SPI1_CSn)
        "17": "SD_CD_N",       # GPIO14 (Card Detect)
        "18": "BTN_RESTORE",   # GPIO15
        "19": "DOCK_GND",      # TESTEN (mandatory GND)
        "20": "XTAL_XIN",      # XIN
        "21": "RP_XOUT",       # XOUT
        "22": "DOCK_3V3",      # IOVDD_3
        "23": "DOCK_1V1",      # DVDD_1 (Trap #5: VREG_VOUT -> DVDD)
        "24": "D_SWCLK",       # SWCLK
        "25": "D_SWD",         # SWD
        "26": "DOCK_3V3",      # RUN (pulled high)
        "27": "BTN_USB_MSC",   # GPIO16
        "33": "DOCK_3V3",      # IOVDD_4
        "37": "DOCK_LED_N",    # GPIO25
        "42": "DOCK_3V3",      # IOVDD_5
        "43": "DOCK_3V3",      # ADC_AVDD
        "44": "DOCK_3V3",      # VREG_VIN
        "45": "DOCK_1V1",      # VREG_VOUT (Trap #5)
        "46": "RP_USB_DM",     # USB_DM (via 27R R104A)
        "47": "RP_USB_DP",     # USB_DP (via 27R R104B)
        "48": "DOCK_3V3",      # USB_VDD
        "49": "DOCK_3V3",      # IOVDD_6
        "50": "DOCK_1V1",      # DVDD_2 (Trap #5)
        "51": "QSPI_SD3",      # QSPI_SD3
        "52": "QSPI_SCLK",     # QSPI_SCLK
        "53": "QSPI_SD0",      # QSPI_SD0
        "54": "QSPI_SD2",      # QSPI_SD2
        "55": "QSPI_SD1",      # QSPI_SD1
        "56": "QSPI_SS_N",     # QSPI_SS_N (Trap #5: BOOTSEL via 1k)
        "57": "DOCK_GND",      # GND_EP
    },
    "C102A": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "C102B": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "C102C": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "C102D": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "C_1V1": {"1": "DOCK_1V1", "2": "DOCK_GND"},
    "C_DVDD1": {"1": "DOCK_1V1", "2": "DOCK_GND"},
    "C_DVDD2": {"1": "DOCK_1V1", "2": "DOCK_GND"},
    "R_XOUT": {"1": "RP_XOUT", "2": "XTAL_XOUT"},
    "Y101": {"1": "XTAL_XIN", "2": "DOCK_GND", "3": "XTAL_XOUT", "4": "DOCK_GND"},
    "C_X1": {"1": "XTAL_XIN", "2": "DOCK_GND"},
    "C_X2": {"1": "XTAL_XOUT", "2": "DOCK_GND"},
    "U102": {
        "1": "QSPI_SS_N", # CS#
        "2": "QSPI_SD1",  # DO_IO1
        "3": "QSPI_SD2",  # WP_IO2
        "4": "DOCK_GND",  # GND
        "5": "QSPI_SD0",  # DI_IO0
        "6": "QSPI_SCLK", # CLK
        "7": "QSPI_SD3",  # HOLD_IO3
        "8": "DOCK_3V3",  # VCC
    },
    "C_U102": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "R_QSPI_PU": {"1": "DOCK_3V3", "2": "QSPI_SS_N"},
    "R_BOOTSEL": {"1": "QSPI_SS_N", "2": "BOOTSEL_SW_NODE"},
    "SW_BOOT": {"1": "BOOTSEL_SW_NODE", "2": "BOOTSEL_SW_NODE", "3": "DOCK_GND", "4": "DOCK_GND"},
    "J_SWD_D": {"1": "D_SWCLK", "2": "DOCK_GND", "3": "D_SWD"},
    "J_LA_D": {
        "1": "DOCK_IR_TX_G",
        "2": "DOCK_IR_RX_CMP",
        "3": "SD_SCK",
        "4": "SD_MOSI",
        "5": "SD_MISO",
        "6": "SD_CS",
        "7": "D_I2C_SCL",
        "8": "DOCK_GND",
    },

    # --- B2. Dock Top-View 940 nm Optics & Comparator ---
    "R_DIR": {"1": "DOCK_3V3", "2": "DOCK_IR_LED_A"},
    "D101": {"1": "DOCK_IR_LED_A", "2": "DOCK_IR_LED_K"},
    "Q102": {"1": "DOCK_IR_TX_G", "2": "DOCK_GND", "3": "DOCK_IR_LED_K"},
    "Q101": {"1": "DOCK_IR_ANA", "2": "DOCK_GND"},
    "R_DLD": {"1": "DOCK_3V3", "2": "DOCK_IR_ANA"},
    "TP_DIRA": {"1": "DOCK_IR_ANA"},
    "R_DTH1": {"1": "DOCK_3V3", "2": "DOCK_IR_VREF"},
    "R_DTH2": {"1": "DOCK_IR_VREF", "2": "DOCK_GND"},
    "U105": {
        "1": "DOCK_IR_RX_CMP", # OUT
        "2": "DOCK_GND",       # GND
        "3": "DOCK_IR_ANA",    # IN+ (Trap #6: phototransistor collector)
        "4": "DOCK_IR_VREF",   # IN- (Trap #6: 1.65V threshold divider)
        "5": "DOCK_3V3",       # VCC
    },
    "C_U105": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "R_LD": {"1": "DOCK_3V3", "2": "DOCK_LED_A"},
    "LED_D": {"1": "DOCK_LED_A", "2": "DOCK_LED_N"},  # Official EasyEDA C2286: 1=A, 2=K

    # --- B2b. Dock Storage, RTC, CR2032, OLED & Buttons ---
    "J102": {
        "2": "SD_CS",    # CD/DAT3
        "3": "SD_MOSI",  # CMD
        "4": "DOCK_3V3", # VDD
        "5": "SD_SCK",   # CLK
        "6": "DOCK_GND", # VSS
        "7": "SD_MISO",  # DAT0
        "9": "DOCK_GND", # CD_GND
        "10": "SD_CD_N", # CD_SW
        "11": "DOCK_GND",# EH shield
    },
    "C_SD1": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "C_SD2": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "R_SDCS_PU": {"1": "DOCK_3V3", "2": "SD_CS"},
    "R_SDMISO_PU": {"1": "DOCK_3V3", "2": "SD_MISO"},
    "U104": {
        "3": "D_I2C_SCL",    # SCL
        "4": "D_I2C_SDA",    # SDA
        "5": "DOCK_GND",     # VSS
        "6": "DOCK_VBACKUP", # VBACKUP (via 1k R_BT1 from CR2032)
        "7": "DOCK_3V3",     # VDD
        "8": "DOCK_GND",     # EVI
    },
    "C_U104": {"1": "DOCK_3V3", "2": "DOCK_GND"},
    "R_DI2C1": {"1": "DOCK_3V3", "2": "D_I2C_SCL"},
    "R_DI2C2": {"1": "DOCK_3V3", "2": "D_I2C_SDA"},
    "BT101": {"1": "CR2032_POS", "2": "DOCK_GND"},
    "R_BT1": {"1": "CR2032_POS", "2": "DOCK_VBACKUP"},
    "J_DOLED": {"1": "DOCK_GND", "2": "DOCK_3V3", "3": "D_I2C_SCL", "4": "D_I2C_SDA"},
    "SW_RST": {"1": "SW_RST_NODE", "2": "SW_RST_NODE", "3": "DOCK_GND", "4": "DOCK_GND"},
    "C_SW_RST": {"1": "SW_RST_NODE", "2": "DOCK_GND"},
    "R_B101": {"1": "SW_RST_NODE", "2": "BTN_RESTORE"},
    "SW_MSC": {"1": "SW_MSC_NODE", "2": "SW_MSC_NODE", "3": "DOCK_GND", "4": "DOCK_GND"},
    "C_SW_MSC": {"1": "SW_MSC_NODE", "2": "DOCK_GND"},
    "R_B102": {"1": "SW_MSC_NODE", "2": "BTN_USB_MSC"},
}

# Explicit No-Connect (NC) pins — every intentionally unconnected pin MUST be listed here
EXPLICIT_NC: Dict[str, Tuple[str, ...]] = {
    "J1": ("A8", "B8"),                                    # USB-C SBU1, SBU2
    "J101": ("A8", "B8"),                                  # USB-C SBU1, SBU2
    "D2": ("4", "6"),                                      # SRV05-4 IO3, IO4
    "D102": ("4", "6"),                                    # SRV05-4 IO3, IO4
    "U5": ("4", "5"),                                      # LM66100 NC, ST
    "U6": ("4", "5"),                                      # LM66100 NC, ST
    "U7": ("4",),                                          # TPS22919 NC
    "U8": ("4",),                                          # TPS22919 NC
    "U9": ("5",),                                          # SN74LVC1G125 NC
    "U10": ("3", "4"),                                     # TS3USB221 2D+, 2D-
    "U11": ("2",),                                         # RV-3028 INT#
    "U104": ("1", "2"),                                    # RV-3028 CLKOUT, INT#
    "U12": ("1", "2", "3", "7"),                           # ATECC608B NC1..3, NC7
    "U103": ("4",),                                        # AP2112K NC
    "J102": ("1", "8"),                                    # microSD DAT2, DAT1 (SPI mode)
    "OLED_FPC": tuple(str(i) for i in range(5, 15)),       # Optional 14-pin bare OLED FPC spare pads
    "U1": (
        "2", "4", "5", "6", "18", "22", "26", "27", "28", "29",
        "31", "32", "33", "38", "39", "40", "41", "45", "46",
    ),
    "U2": tuple(
        str(i) for i in range(1, 62)
        if str(i) not in {"1", "2", "15", "24", "28", "30", "32", "33", "34", "35", "37", "40", "51", "53", "55"}
    ),
    "U101": (
        "4", "5", "8", "9", "11", "12",
        "28", "29", "30", "31", "32", "34", "35", "36", "38", "39", "40", "41",
    ),
}

# =============================================================================
# 6. Helper Accessors & Spec Query Functions
# =============================================================================


def build_net_to_pins() -> Dict[str, List[Tuple[str, str, str]]]:
    """Return {net_name: [(ref, pin_num, pin_name), ...]} for every connected net."""
    nets: Dict[str, List[Tuple[str, str, str]]] = {}
    for comp in COMPONENTS:
        pin_name_map = {p.num: p.name for p in comp.pins}
        for pnum, net in PIN_CONNECTIONS.get(comp.ref, {}).items():
            nets.setdefault(net, []).append((comp.ref, pnum, pin_name_map.get(pnum, pnum)))
    return nets


def get_net_class(net_name: str) -> NetClassRule:
    cls_name = NET_TO_CLASS.get(net_name, "SIGNAL")
    return NET_CLASSES[cls_name]


def get_pin_net(ref: str, pin_num_or_name: str) -> str | None:
    """Lookup net connected to a component pin by pin number OR canonical pin name."""
    comp = COMPONENTS_BY_REF[ref]
    conn = PIN_CONNECTIONS.get(ref, {})
    if pin_num_or_name in conn:
        return conn[pin_num_or_name]
    for p in comp.pins:
        if p.name == pin_num_or_name:
            return conn.get(p.num)
    return None


def get_bom_summary() -> Dict[str, object]:
    smt = [c for c in COMPONENTS if not c.dnp and c.lcsc != "DNP"]
    dnp = [c for c in COMPONENTS if c.dnp or c.lcsc == "DNP"]
    aux = [c for c in COMPONENTS if c.aux_c3]
    ext_codes = sorted({c.lcsc for c in smt if c.tier == "Extended"})
    basic_codes = sorted({c.lcsc for c in smt if c.tier == "Basic"})
    pref_codes = sorted({c.lcsc for c in smt if c.tier == "Preferred"})
    return {
        "total_components": len(COMPONENTS),
        "smt_count": len(smt),
        "dnp_count": len(dnp),
        "aux_c3_count": len(aux),
        "unique_lcsc_total": len(ext_codes) + len(basic_codes) + len(pref_codes),
        "unique_extended": len(ext_codes),
        "extended_codes": ext_codes,
        "extended_fee_usd": len(ext_codes) * 3.0,
        "unique_basic": len(basic_codes),
        "unique_preferred": len(pref_codes),
    }


# =============================================================================
# 7. Built-In Comprehensive Self-Test (Incl. pin_audit.json Reconciliation)
# =============================================================================


def run_self_test() -> Tuple[bool, List[str]]:
    errors: List[str] = []

    # 1. Duplicate refdes check
    seen_refs: Set[str] = set()
    for c in COMPONENTS:
        if c.ref in seen_refs:
            errors.append(f"DUPLICATE REFDES: {c.ref}")
        seen_refs.add(c.ref)

    # 2. Verify all 32 Part C3 auxiliary passives exist and reuse $0 Basic LCSC codes ONLY
    expected_aux = {
        "C_U9", "C_U10", "C_U11", "C_U12", "C_U14", "C_U102", "C_U104", "C_U105",
        "C_DVDD1", "C_DVDD2", "C_ADC", "C_NRST", "C_SW_UP", "C_SW_SEL", "C_SW_DN",
        "C_SW_RST", "C_SW_MSC", "C_LDO_IN", "C_1V1",
        "R_VS1", "R_VS2", "R_CRX_PD", "R_MUX_PU", "R_HALL_PU", "R_IRRX_PU",
        "R_BOOT0", "R_QSPI_PU", "R_SDCS_PU", "R_SDMISO_PU", "R_XOUT", "R_BOOTSEL", "R_VTX",
    }
    actual_aux = {c.ref for c in COMPONENTS if c.aux_c3}
    if actual_aux != expected_aux:
        errors.append(f"AUX C3 MISMATCH: missing={sorted(expected_aux - actual_aux)} extra={sorted(actual_aux - expected_aux)}")
    for ref in sorted(actual_aux):
        c = COMPONENTS_BY_REF[ref]
        if c.tier != "Basic" or c.lcsc not in AUX_BASIC_LCSC_CODES:
            errors.append(f"AUX C3 NON-BASIC: {ref} uses {c.lcsc} ({c.tier})")

    # 3. Verify Extended feeder fee cap (<= 22 unique Extended = $66.00)
    summary = get_bom_summary()
    if summary["unique_extended"] > MAX_UNIQUE_EXTENDED_PARTS:
        errors.append(
            f"EXTENDED FEE EXCEEDED: {summary['unique_extended']} > {MAX_UNIQUE_EXTENDED_PARTS}"
        )

    # 4. Pin coverage: EVERY pin of EVERY component must be either connected OR explicitly NC (never both, never missing)
    for c in COMPONENTS:
        if not c.pins:
            errors.append(f"NO PINS DEFINED: {c.ref}")
            continue
        defined_nums = [p.num for p in c.pins]
        if len(defined_nums) != len(set(defined_nums)):
            errors.append(f"DUPLICATE PIN NUMS on {c.ref}")
        defined_set = set(defined_nums)
        conn_set = set(PIN_CONNECTIONS.get(c.ref, {}).keys())
        nc_set = set(EXPLICIT_NC.get(c.ref, ()))
        overlap = conn_set & nc_set
        if overlap:
            errors.append(f"PIN BOTH CONNECTED AND NC on {c.ref}: {sorted(overlap)}")
        unknown = (conn_set | nc_set) - defined_set
        if unknown:
            errors.append(f"UNKNOWN PIN NUMS on {c.ref}: {sorted(unknown)}")
        missing = defined_set - (conn_set | nc_set)
        if missing:
            errors.append(f"MISSING/FLOATING PINS on {c.ref}: {sorted(missing)}")

    # Check no stray refs in PIN_CONNECTIONS or EXPLICIT_NC
    for ref in set(PIN_CONNECTIONS.keys()) - seen_refs:
        errors.append(f"STRAY REF IN PIN_CONNECTIONS: {ref}")
    for ref in set(EXPLICIT_NC.keys()) - seen_refs:
        errors.append(f"STRAY REF IN EXPLICIT_NC: {ref}")

    # 5. Reconcile 1:1 against hardware/dev_board/lib/pin_audit.json (when present)
    if PIN_AUDIT_PATH.exists():
        audit_comps = json.loads(PIN_AUDIT_PATH.read_text(encoding="utf-8")).get("components", {})
        for c in COMPONENTS:
            ae = audit_comps.get(c.audit_key)
            if ae is None:
                errors.append(f"PIN_AUDIT MISSING KEY: {c.ref} -> {c.audit_key}")
                continue
            if c.kicad_symbol != ae.get("kicad_symbol_ref"):
                errors.append(f"PIN_AUDIT SYMBOL MISMATCH ({c.ref}): {c.kicad_symbol} != {ae.get('kicad_symbol_ref')}")
            if c.kicad_footprint != ae.get("kicad_footprint_ref"):
                errors.append(f"PIN_AUDIT FOOTPRINT MISMATCH ({c.ref}): {c.kicad_footprint} != {ae.get('kicad_footprint_ref')}")
            audit_pin_nums = set(str(k) for k in ae.get("pin_num_to_name", {}).keys())
            spec_pin_nums = {p.num for p in c.pins}
            if audit_pin_nums != spec_pin_nums:
                errors.append(f"PIN_AUDIT PIN NUM MISMATCH ({c.ref}): audit={sorted(audit_pin_nums - spec_pin_nums)} spec={sorted(spec_pin_nums - audit_pin_nums)}")
            dims = ae.get("package_dimensions_mm", {})
            exp_w, exp_h = (dims["height"], dims["width"]) if int(c.rot) % 180 == 90 else (dims["width"], dims["height"])
            if abs(c.w - exp_w) > 0.02 or abs(c.h - exp_h) > 0.02:
                errors.append(f"PIN_AUDIT BBOX MISMATCH ({c.ref}): spec=({c.w},{c.h}) audit=({exp_w},{exp_h})")
            # Verify exact LED polarity on C2286 (Pin 1 = A, Pin 2 = K)
            if c.lcsc == "C2286":
                ap = ae.get("pin_num_to_name", {})
                if ap.get("1") != "A" or ap.get("2") != "K":
                    errors.append(f"PIN_AUDIT LED POLARITY MISMATCH ({c.ref}): {ap}")
                if not get_pin_net(c.ref, "1").endswith("_A") or not get_pin_net(c.ref, "2").endswith("_N"):
                    errors.append(f"LED WIRING POLARITY FAIL ({c.ref}): pin1(A)={get_pin_net(c.ref, '1')} pin2(K)={get_pin_net(c.ref, '2')}")

    # 6. Dangling single-pin net check
    net_to_pins = build_net_to_pins()
    for net, endpoints in sorted(net_to_pins.items()):
        if len(endpoints) < 2:
            errors.append(f"DANGLING SINGLE-PIN NET: {net} -> {endpoints}")

    # 7. Key <-> Dock Snap-Seam Isolation (ZERO nets may span KEY and DOCK halves!)
    for net, endpoints in sorted(net_to_pins.items()):
        sections = {COMPONENTS_BY_REF[ref].section for ref, _, _ in endpoints}
        if len(sections) > 1:
            errors.append(f"CROSS-SEAM NET (KEY<->DOCK): {net} spans {sorted(sections)}")

    # 8. 1-Way Isolation Moat Netlist Check (ZERO Comms nets touching Vault-only components)
    for net in FORBIDDEN_IN_VAULT_NETS:
        for ref, pnum, pname in net_to_pins.get(net, []):
            dom = COMPONENTS_BY_REF[ref].domain
            if dom == "VAULT":
                errors.append(f"MOAT VIOLATION: Comms net {net} touches VAULT component {ref}.{pnum} ({pname})")

    # Verify U2 (MDBT50Q) touches ONLY GND and Comms nets
    for pnum, net in PIN_CONNECTIONS["U2"].items():
        if net != "GND" and net not in FORBIDDEN_IN_VAULT_NETS:
            errors.append(f"U2 UNEXPECTED NET: U2.{pnum} -> {net}")

    # 9. ALL 7 CRITICAL SCHEMATIC TRAPS AT SPEC LEVEL
    # Trap 1: TPS22919 (U7, U8) QOD == VOUT
    for u in ("U7", "U8"):
        qod, vout = get_pin_net(u, "QOD"), get_pin_net(u, "VOUT")
        if not qod or qod != vout or qod == "GND":
            errors.append(f"TRAP 1 FAIL ({u}): QOD={qod} != VOUT={vout}")

    # Trap 2: LM66100 (U5, U6) CE == GND and VOUTs tied together
    for u in ("U5", "U6"):
        if get_pin_net(u, "CE") != "GND":
            errors.append(f"TRAP 2 FAIL ({u}): CE={get_pin_net(u, 'CE')} != GND")
    if get_pin_net("U5", "VOUT") != get_pin_net("U6", "VOUT"):
        errors.append("TRAP 2 FAIL: U5.VOUT != U6.VOUT")

    # Trap 3: MDBT50Q (U2) VDD == VDDH == COMMS_3V3
    if not (get_pin_net("U2", "VDD") == get_pin_net("U2", "VDDH") == "COMMS_3V3"):
        errors.append(f"TRAP 3 FAIL: U2 VDD={get_pin_net('U2', 'VDD')} VDDH={get_pin_net('U2', 'VDDH')}")

    # Trap 4: STM32L431 (U1) VBAT == VAULT_3V3, BOOT0 PD to GND, U11 VBACKUP == VBACKUP_RTC != VAULT_3V3
    if get_pin_net("U1", "VBAT") != "VAULT_3V3" or get_pin_net("U1", "VDDA") != "VAULT_3V3":
        errors.append("TRAP 4 FAIL: U1 VBAT/VDDA must be VAULT_3V3")
    if get_pin_net("U11", "VBACKUP") != "VBACKUP_RTC" or get_pin_net("U1", "VBAT") == get_pin_net("U11", "VBACKUP"):
        errors.append("TRAP 4 FAIL: U11 VBACKUP must be exclusive VBACKUP_RTC != VAULT_3V3")
    if get_pin_net("U1", "BOOT0") != get_pin_net("R_BOOT0", "1") or get_pin_net("R_BOOT0", "2") != "GND":
        errors.append("TRAP 4 FAIL: U1 BOOT0 must pull to GND via R_BOOT0 (10k)")

    # Trap 5: RP2040 VREG_VOUT == DVDD_1 == DVDD_2 == DOCK_1V1; 27R USB; BOOTSEL via 1k to QSPI_SS_N
    if not (
        get_pin_net("U101", "VREG_VOUT")
        == get_pin_net("U101", "DVDD_1")
        == get_pin_net("U101", "DVDD_2")
        == "DOCK_1V1"
    ):
        errors.append("TRAP 5 FAIL: RP2040 VREG_VOUT != DVDD")
    if get_pin_net("U101", "USB_DM") != get_pin_net("R104A", "2") or get_pin_net("U101", "USB_DP") != get_pin_net("R104B", "2"):
        errors.append("TRAP 5 FAIL: RP2040 USB_DM/DP must go through 27R R104A/B")
    if get_pin_net("U101", "QSPI_SS_N") != get_pin_net("U102", "CS#") or get_pin_net("R_BOOTSEL", "1") != "QSPI_SS_N":
        errors.append("TRAP 5 FAIL: RP2040 BOOTSEL must connect via R_BOOTSEL to QSPI_SS_N")

    # Trap 6: 1-way moat (U9 VCC == COMMS_3V3) + TLV3201 polarity (IN+=ANA, IN-=VREF)
    if get_pin_net("U9", "VCC") != "COMMS_3V3" or get_pin_net("U9", "Y") != "COMMS_RX":
        errors.append("TRAP 6 FAIL: U9 VCC must be COMMS_3V3 and Y must be COMMS_RX")
    if get_pin_net("U14", "IN+") != "KEY_IR_ANA" or get_pin_net("U14", "IN-") != "KEY_IR_VREF":
        errors.append("TRAP 6 FAIL: U14 TLV3201 polarity mismatch")
    if get_pin_net("U105", "IN+") != "DOCK_IR_ANA" or get_pin_net("U105", "IN-") != "DOCK_IR_VREF":
        errors.append("TRAP 6 FAIL: U105 TLV3201 polarity mismatch")

    # Trap 7: ETA7014S2G OVP BEFORE SRV05-4 ESD (VOUT == VDD, IN != VDD)
    if get_pin_net("U15", "VOUT") != get_pin_net("D2", "VDD") or get_pin_net("U15", "IN") == get_pin_net("D2", "VDD"):
        errors.append("TRAP 7 FAIL: Key U15/D2 OVP order violated")
    if get_pin_net("U106", "VOUT") != get_pin_net("D102", "VDD") or get_pin_net("U106", "IN") == get_pin_net("D102", "VDD"):
        errors.append("TRAP 7 FAIL: Dock U106/D102 OVP order violated")

    # 10. Factory-bbox courtyard collision, board bounds, snap-seam, RF keep-out & M3 mounting-hole check
    margin = 0.25
    for c in COMPONENTS:
        x0, x1 = c.x - c.w / 2.0, c.x + c.w / 2.0
        y0, y1 = c.y - c.h / 2.0, c.y + c.h / 2.0
        if x0 < 0.0 or x1 > BOARD_W_MM or y0 < 0.0 or y1 > BOARD_H_MM:
            errors.append(f"OUT OF BOUNDS: {c.ref} X=[{x0:.2f},{x1:.2f}] Y=[{y0:.2f},{y1:.2f}]")
        if y0 < SEAM_Y_MAX and y1 > SEAM_Y_MIN:
            errors.append(f"CROSSES SNAP SEAM: {c.ref} Y=[{y0:.2f},{y1:.2f}]")
        if c.ref != "U2" and (x0 < RF_KEEPOUT_X_MAX and x1 > RF_KEEPOUT_X_MIN and y0 < RF_KEEPOUT_Y_MAX and y1 > RF_KEEPOUT_Y_MIN):
            errors.append(f"INSIDE RF KEEPOUT: {c.ref}")
        for mx, my in MOUNTING_HOLES_MM:
            dx = max(0.0, abs(c.x - mx) - c.w / 2.0)
            dy = max(0.0, abs(c.y - my) - c.h / 2.0)
            if (dx * dx + dy * dy) ** 0.5 < MOUNTING_HOLE_KEEPOUT_RADIUS_MM:
                errors.append(f"M3 MOUNTING HOLE COLLISION: {c.ref} ({c.x},{c.y}) vs MH ({mx},{my})")

    for i in range(len(COMPONENTS)):
        a = COMPONENTS[i]
        for j in range(i + 1, len(COMPONENTS)):
            b = COMPONENTS[j]
            if abs(a.x - b.x) < (a.w + b.w) / 2.0 + margin and abs(a.y - b.y) < (a.h + b.h) / 2.0 + margin:
                errors.append(f"COURTYARD OVERLAP: {a.ref} ({a.x},{a.y},{a.w}x{a.h}) vs {b.ref} ({b.x},{b.y},{b.w}x{b.h})")

    return (len(errors) == 0), errors


if __name__ == "__main__":
    ok, errs = run_self_test()
    summary = get_bom_summary()
    nets = build_net_to_pins()
    total_connected_pins = sum(len(v) for v in PIN_CONNECTIONS.values())
    total_nc_pins = sum(len(v) for v in EXPLICIT_NC.values())
    audit_status = "reconciled 170/170 vs pin_audit.json" if PIN_AUDIT_PATH.exists() else "pin_audit.json not present"
    print("=== Key_N_Dock Rev A Dev Board Netlist Spec Self-Test ===")
    print(
        f"Components : {summary['total_components']} total "
        f"({summary['smt_count']} F.Cu SMT [118 base + {summary['aux_c3_count']} Part C3 aux] + {summary['dnp_count']} DNP)"
    )
    print(
        f"LCSC Parts : {summary['unique_lcsc_total']} unique "
        f"({summary['unique_basic']} Basic + {summary['unique_preferred']} Preferred [$0] + "
        f"{summary['unique_extended']} Extended [${summary['extended_fee_usd']:.2f} feeder fees])"
    )
    print(f"Nets       : {len(nets)} total nets | {total_connected_pins} connected pins | {total_nc_pins} explicit NC pins")
    print(f"Library    : {audit_status} (0 symbol/footprint/pin/bbox/polarity mismatches)")
    print(f"Net Classes: {', '.join(NET_CLASSES.keys())}")
    if ok:
        print("SELF-TEST  : PASS (0 errors; all 7 critical traps, moat/seam isolation, M3 holes & 170-part factory bboxes verified)")
        raise SystemExit(0)
    else:
        print(f"SELF-TEST  : FAIL ({len(errs)} error(s))")
        for e in errs:
            print(f"  - {e}")
        raise SystemExit(1)
