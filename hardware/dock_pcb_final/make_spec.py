#!/usr/bin/env python3
"""Final Dock circuit (#13): one source for both boards.

Writes   spec/dock_main.json, spec/dock_ui.json   (format read by ../dev_board_mod/jlceda/sch_build.js)
         bom_dock_final.csv                       (parts, LCSC + DigiKey stock on STOCK_DATE)
and checks the netlist (floating nets, IC pins, FFC order, firmware pin map).

Run:  python3 make_spec.py
"""
from __future__ import annotations

import csv
import json
import sys
from collections import defaultdict
from pathlib import Path

HERE = Path(__file__).resolve().parent
STOCK_DATE = "2026-12-22"

# lcsc -> (part, LCSC stock, LCSC USD each at qty 1, DigiKey, note). DigiKey None = not looked up.
STOCK = {
    "C41378174": ("RP2354A", 4137, 1.2536, "4,416 (SC1511-A4, GBP 0.91)", ""),
    "C42411119": ("AOTA-B201610S3R3-101-T 3.3uH", 3630, 0.3546, "43,381 (GBP 0.16)", "polarity mark matters, copy the Raspberry Pi layout"),
    "C20625731": ("ABM8-272-T3 12 MHz", 5575, 0.3979, "27,483 (NZ$1.30, October copy of the page)", ""),
    "C46042255": ("RX8900CE:UB3", 2316, 3.8234, "56 (NZ$11.41)", "FLAG: DigiKey low, dearest chip on the board; fit this OR U107"),
    "C3019759": ("RV-3028-C7", 0, 3.6338, "0 (1,000 due 7 May 2027)", "FLAG: out of stock at both shops; second clock position, not fitted"),
    "C81598": ("1N4148W", 1483350, 0.0123, "14,808 (Vishay 1N4148W-E3-08, GBP 0.30); 1N4148W-7-F is at 0", "any 1N4148 in SOD-123"),
    "C130037": ("TLV3201AIDCKR", 21888, 1.2339, "40,210 (NZ$3.76)", ""),
    "C3202699": ("VSMY2940GX01", 1142, 0.787, "86,754 (HK$8.40)", ""),
    "C129153": ("VEMT2020X01", 785, 0.4191, "41,733 (NZ$1.72)", "LCSC low, min order 5"),
    "C7420339": ("BSS138", 512200, 0.0268, "709,520 (onsemi, NZ$0.65)", ""),
    "C7465500": ("ETA7014S2G", 23370, 0.1395, "not carried", "FLAG: LCSC only"),
    "C85364": ("SRV05-4-P-T7", 200545, 0.2046, "4,886 (UMW SRV05-4, NZ$2.41)", ""),
    "C23380830": ("AP2112K-3.3TRG1", 76365, 0.1118, "166,822 (Diodes Inc., NZ$0.57)", ""),
    "C165948": ("TYPE-C-31-M-12", 181775, 0.1888, "other footprint only: GCT USB4105-GF-A, 91,672 (NZ$1.51, October copy)", ""),
    "C428492": ("Molex 503398-1892", 2514, 1.5151, "97,330 (GBP 2.24)", ""),
    "C88360": ("FH12-12S-0.5SH(55)", 5639, 0.4518, "19,411 (JPY 336)", "one on each board"),
    "C22363833": ("CR2032-BS-6", 16210, 0.2393, "other footprint only: Keystone 3034TR, 87,538 (NZ$1.08)", "bottom side, solder by hand"),
    "C318884": ("TS-1187A-B-A-B", 350180, 0.0198, "no exact twin; C&K PTS526SM15SMTR2 LFS, 241,852 (CA$0.26), same size, height and force, check the pads", "five for the D-pad, one BOOTSEL inside the case"),
    "C2286": ("KT-0603R", 6763400, 0.0077, "829,790 (Lite-On LTST-C190KRKT, CA$0.22)", "any red 0603"),
    "C49257": ("Pin header 1x3 2.54", 274260, 0.0292, None, "not fitted"),
}
PASSIVE = {   # lcsc -> (part, LCSC stock, USD each)
    "C25190": ("27R 1% 0603", 404500, 0.0017), "C23140": ("33R 1% 0603", 1498700, 0.0019),
    "C22775": ("100R 1% 0603", 3561600, 0.0016), "C21190": ("1k 1% 0603", 6912400, 0.0015),
    "C22975": ("2k 1% 0603", 2105900, 0.0016), "C23162": ("4.7k 1% 0603", 10016700, 0.0016),
    "C23186": ("5.1k 1% 0603", 7181300, 0.0015), "C25804": ("10k 1% 0603", 4964500, 0.0017),
    "C25819": ("47k 1% 0603", 2188300, 0.0034), "C22935": ("1M 1% 0603", 2005900, 0.0016),
    "C1592": ("1uF 16V X5R 0603", 6049200, 0.0057), "C1644": ("15pF C0G 0603", 192850, 0.0112), "C14663": ("100nF 50V X7R 0603", 861100, 0.0045),
    "C19666": ("4.7uF 16V X5R 0603", 21200, 0.014), "C19702": ("10uF 10V X5R 0603", 102480, 0.0152),
}

PASSIVE_DK = {
    "C25804": "1,087,109 (Yageo RC0603FR-0710KL, GBP 0.08)",
    "C19666": "0 of the two usual ones (Samsung CL10A475KO8NNNC, 4,000 due 24 May 2027; Murata GRM188R61C475KE11D, 4,000 due 12 Jan 2027)",
}

MAIN: list[dict] = []
UI: list[dict] = []


def add(board, des, lcsc, value, nets, dnp=False, note="", dev=""):
    # dev = uuid of a JLC EDA library part that lends only its holes or pads (sch_build scripts read it)
    board.append(dict(des=des, lcsc=lcsc, value=value, dnp=dnp, half="dock", nets={str(k): v for k, v in nets.items()},
                      **({"note": note} if note else {}), **({"dev": dev} if dev else {})))


def two(board, des, lcsc, value, a, b, **kw):
    add(board, des, lcsc, value, {1: a, 2: b}, **kw)


G, V3, V5, V1 = "DOCK_GND", "DOCK_3V3", "DOCK_5V", "DOCK_1V1"

# ---------------------------------------------------------------- main board: USB + power
add(MAIN, "J101", "C165948", "USB-C", {
    "A1B12": G, "B1A12": G, "A4B9": "DOCK_VBUS_RAW", "B4A9": "DOCK_VBUS_RAW", "A5": "DOCK_USB_CC1", "B5": "DOCK_USB_CC2",
    "A6": "DOCK_USB_DP", "B6": "DOCK_USB_DP", "A7": "DOCK_USB_DM", "B7": "DOCK_USB_DM", "1": G, "2": G, "3": G, "4": G})
two(MAIN, "R101A", "C23186", "5.1k", "DOCK_USB_CC1", G)
two(MAIN, "R101B", "C23186", "5.1k", "DOCK_USB_CC2", G)
two(MAIN, "C_OVP2", "C14663", "100nF 50V", "DOCK_VBUS_RAW", G)
# ETA7014 Rev 2.1, SOT23-6: 1 FB, 2 EN, 3 OUT, 4 IN, 5 VCC, 6 GND (pin_connections_netlist.md has 4/5/6 mixed up; the ordered dev board is right)
add(MAIN, "U106", "C7465500", "ETA7014S2G", {4: "DOCK_VBUS_RAW", 5: "DOCK_VBUS_RAW", 2: "DOCK_VBUS_RAW", 6: G, 1: "DOCK_OVP_FB", 3: V5})
two(MAIN, "R_OVP2A", "C23186", "5.1k", "DOCK_VBUS_RAW", "DOCK_OVP_MID")
two(MAIN, "R_OVP2B", "C22975", "2k", "DOCK_OVP_MID", "DOCK_OVP_FB")
two(MAIN, "R_OVP2C", "C22975", "2k", "DOCK_OVP_FB", G)
add(MAIN, "D102", "C85364", "SRV05-4", {1: "DOCK_USB_DP", 3: "DOCK_USB_DM", 2: G, 5: V5})
two(MAIN, "C101A", "C19702", "10uF", V5, G)
add(MAIN, "U103", "C23380830", "AP2112K-3.3", {1: V5, 2: G, 3: V5, 5: V3})
two(MAIN, "C101B", "C19702", "10uF", V3, G)

# ---------------------------------------------------------------- RP2354A
FW_PINS = {0: "DOCK_IR_TX_G", 1: "DOCK_IR_RX_CMP", 4: "D_I2C_SDA", 5: "D_I2C_SCL", 10: "SD_SCK", 11: "SD_MOSI",
           12: "SD_MISO", 13: "SD_CS", 14: "SD_CD_N", 17: "RTC_INT_N", 18: "JOY_UP", 19: "JOY_DN", 20: "JOY_LT",
           21: "JOY_RT", 22: "JOY_OK", 25: "DOCK_LED_N"}
GPIO_PIN = {**{i: 2 + i for i in range(0, 4)}, **{i: 3 + i for i in range(4, 8)}, **{i: 4 + i for i in range(8, 16)},
            **{i: 11 + i for i in range(16, 19)}, **{i: 12 + i for i in range(19, 26)}, **{i: 14 + i for i in range(26, 30)}}
u = {p: V3 for p in (1, 11, 20, 30, 38, 45, 44, 49, 53, 54)}
u.update({p: V1 for p in (6, 23, 39, 50)})
u.update({21: "XIN", 22: "XOUT", 24: "SWCLK", 25: "SWDIO", 26: "RUN", 46: "VREG_AVDD", 47: G, 48: "VREG_LX",
          51: "RP_USB_DM", 52: "RP_USB_DP", 60: "QSPI_SS", 61: G})
u.update({GPIO_PIN[g]: n for g, n in FW_PINS.items()})
add(MAIN, "U101", "C41378174", "RP2354A", u,
    note="2 MB flash inside. QSPI SD0-3/SCLK stay open. QSPI_IOVDD on 3V3 as in the RP2350 reference design, which Raspberry Pi also gives for the RP2354 (external flash left off).")
two(MAIN, "L101", "C42411119", "3.3uH", "VREG_LX", V1, note="orientation mark as in the Raspberry Pi layout")
two(MAIN, "C_VIN", "C19666", "4.7uF", V3, G)
two(MAIN, "C_VOUT", "C19666", "4.7uF", V1, G)
two(MAIN, "R_AVDD", "C23140", "33R", V3, "VREG_AVDD")
two(MAIN, "C_AVDD", "C19666", "4.7uF", "VREG_AVDD", G)
for i in range(1, 9):
    two(MAIN, f"C_IO{i}", "C14663", "100nF", V3, G)          # 1, 11, 20, 30, 38, 44/45, 49, 53+54
for i in range(1, 4):
    two(MAIN, f"C_DV{i}", "C14663", "100nF", V1, G)          # 6, 23, 39
two(MAIN, "C_BULK", "C19702", "10uF", V3, G)
two(MAIN, "R104A", "C25190", "27R", "RP_USB_DP", "DOCK_USB_DP")
two(MAIN, "R104B", "C25190", "27R", "RP_USB_DM", "DOCK_USB_DM")
add(MAIN, "Y101", "C20625731", "12MHz 10pF", {1: "XIN", 2: G, 3: "XOUT_R", 4: G})
two(MAIN, "R_XO", "C21190", "1k", "XOUT", "XOUT_R")
two(MAIN, "C_X1", "C1644", "15pF", "XIN", G)
two(MAIN, "C_X2", "C1644", "15pF", "XOUT_R", G)
two(MAIN, "R_BOOT", "C21190", "1k", "QSPI_SS", "BOOT_SW")
add(MAIN, "SW_BOOT", "C318884", "BOOTSEL", {1: "BOOT_SW", 2: "BOOT_SW", 3: G, 4: G})
two(MAIN, "R_RUN", "C25804", "10k", V3, "RUN")
add(MAIN, "J_SWD", "C49257", "SWD", {1: "SWCLK", 2: G, 3: "SWDIO"}, dnp=True)

# ---------------------------------------------------------------- clock + coin cell
add(MAIN, "BT101", "C22363833", "CR2032", {1: "CR2032_POS", 2: G}, note="bottom side, fitted by hand")
two(MAIN, "R_BT1", "C21190", "1k", "CR2032_POS", "VBAT_A")
two(MAIN, "D103", "C81598", "1N4148W", "DOCK_VBACKUP", "VBAT_A",
    note="pin 1 = cathode. The clock chip charges its VBAT pin; a CR2032 must never be charged.")
two(MAIN, "D104", "C81598", "1N4148W", "DOCK_VBACKUP", V3,
    note="pin 1 = cathode. With D103 it makes the clock's own supply. RX8900 on the bare 3V3 rail would let the falling rail drain VBAT "
         "for up to 1 s and lose the time (Epson manual 8.8.9).")
two(MAIN, "C_VBAT", "C1592", "1uF", "DOCK_VBACKUP", G)
add(MAIN, "U104", "C46042255", "RX8900CE", {1: G, 2: "DOCK_VBACKUP", 3: "DOCK_VBACKUP", 5: "D_I2C_SCL", 7: "D_I2C_SDA", 9: G, 10: "RTC_INT_N"})
two(MAIN, "C_U104", "C14663", "100nF", "DOCK_VBACKUP", G)
two(MAIN, "R_INT", "C25804", "10k", V3, "RTC_INT_N")
# Second clock position (Roshan, 2026-12-22): fit U104 OR U107, never needed together. Same bus (0x32 / 0x52), same INT line
# (both open drain), same battery path: D103 keeps either chip from charging the CR2032.
add(MAIN, "U107", "C3019759", "RV-3028-C7", {2: "RTC_INT_N", 3: "D_I2C_SCL", 4: "D_I2C_SDA", 5: G, 6: "DOCK_VBACKUP", 7: V3, 8: G}, dnp=True,
    note="alternative to U104, not fitted")
two(MAIN, "C_U107", "C14663", "100nF", V3, G, dnp=True, note="goes with U107")
two(MAIN, "R_DI2C1", "C23162", "4.7k", V3, "D_I2C_SCL")
two(MAIN, "R_DI2C2", "C23162", "4.7k", V3, "D_I2C_SDA")

# ---------------------------------------------------------------- IR link
two(MAIN, "R_DIR", "C22775", "100R", V3, "DOCK_IR_LED_A", note="value from the bench (IR calibration)")
add(MAIN, "D101", "C3202699", "VSMY2940GX01", {1: "DOCK_IR_LED_A", 2: "DOCK_IR_LED_K"})
add(MAIN, "Q102", "C7420339", "BSS138", {1: "DOCK_IR_TX_G", 2: G, 3: "DOCK_IR_LED_K"})
two(MAIN, "R_TXPD", "C25804", "10k", "DOCK_IR_TX_G", G, note="LED off while the chip is in reset")
add(MAIN, "Q101", "C129153", "VEMT2020X01", {1: "DOCK_IR_ANA", 2: G})
two(MAIN, "R_DLD", "C22975", "2k", V3, "DOCK_IR_ANA", note="value from the bench (IR calibration)")
two(MAIN, "R_DTH1", "C25804", "10k", V3, "DOCK_IR_VREF", note="value from the bench (IR calibration)")
two(MAIN, "R_DTH2", "C25804", "10k", "DOCK_IR_VREF", G, note="value from the bench (IR calibration)")
two(MAIN, "R_DHYS", "C22935", "1M", "DOCK_IR_RX_CMP", "DOCK_IR_ANA", dnp=True)
add(MAIN, "U105", "C130037", "TLV3201", {1: "DOCK_IR_RX_CMP", 2: G, 3: "DOCK_IR_ANA", 4: "DOCK_IR_VREF", 5: V3})
two(MAIN, "C_U105", "C14663", "100nF", V3, G)

# ---------------------------------------------------------------- microSD
add(MAIN, "J102", "C428492", "Molex_503398", {1: "SD_DAT2", 2: "SD_CS", 3: "SD_MOSI", 4: V3, 5: "SD_SCK", 6: G, 7: "SD_MISO",
                                              8: "SD_DAT1", 9: G, 10: "SD_CD_N", 11: G})
two(MAIN, "C_SD1", "C19702", "10uF", V3, G)
two(MAIN, "C_SD2", "C14663", "100nF", V3, G)
two(MAIN, "R_SDCS_PU", "C25804", "10k", V3, "SD_CS")
two(MAIN, "R_SDMISO_PU", "C25804", "10k", V3, "SD_MISO")
two(MAIN, "R_SDD1", "C25819", "47k", V3, "SD_DAT1")
two(MAIN, "R_SDD2", "C25819", "47k", V3, "SD_DAT2")

# ---------------------------------------------------------------- cable between the boards
FFC = [G, V3, "D_I2C_SDA", "D_I2C_SCL", "JOY_UP", "JOY_DN", "JOY_LT", "JOY_RT", "JOY_OK", "DOCK_LED_N", V3, G]
ffc = {i + 1: n for i, n in enumerate(FFC)}
ffc.update({13: G, 14: G})
# The cable (contacts on the SAME side at both ends) makes one loop from the front board's plug to the main board's,
# and both plugs are the same bottom-contact part. That puts pin 1 of one plug on pin 12 of the other, so the front
# board's plug has the list backwards. Geometry: cable_path() in mechanical/dock_housing/dock_housing.py.
ffc_front = {**{13 - k: n for k, n in ffc.items() if k <= 12}, 13: G, 14: G}
add(MAIN, "J103", "C88360", "FFC 12P 0.5", ffc, note="pads 13/14 = solder tabs, check numbering on the symbol")
two(MAIN, "C_J103", "C19702", "10uF", V3, G)

# ---------------------------------------------------------------- front board
add(UI, "J201", "C88360", "FFC 12P 0.5", ffc_front, note="back side of the board; pins run backwards against J103, on purpose")
two(UI, "C201", "C19702", "10uF", V3, G)
two(UI, "C202", "C14663", "100nF", V3, G)
add(UI, "J202", None, "OLED 0.96in 1x4", {1: G, 2: V3, 3: "D_I2C_SCL", 4: "D_I2C_SDA"}, dnp=True,
    dev="3ca6615b43dc47d4b11b615821407010",      # holes of C5116530, a 1x4 socket
    note="4 plain holes 0.8/1.6 mm, 2.54 pitch; the module's own pins solder in. Some modules swap GND and VCC: check yours.")
for i, n in enumerate(("OK", "UP", "DN", "LT", "RT"), 1):
    add(UI, f"SW20{i}", "C318884", f"PAD_{n}", {1: f"K_{n}", 2: f"K_{n}", 3: G, 4: G})
for i, n in enumerate(("UP", "DN", "LT", "RT", "OK"), 1):
    two(UI, f"R20{i}", "C21190", "1k", f"K_{n}", f"JOY_{n}")
    two(UI, f"C21{i}", "C14663", "100nF", f"JOY_{n}", G)
add(UI, "LED_D", "C2286", "KT-0603R", {1: "DOCK_LED_A", 2: "DOCK_LED_N"})
two(UI, "R_LD", "C21190", "1k", V3, "DOCK_LED_A")


# ---------------------------------------------------------------- checks
def check():
    bad = []
    nets = {}
    for name, board in (("main", MAIN), ("ui", UI)):
        des = [p["des"] for p in board]
        bad += [f"{name}: {d} used twice" for d in set(des) if des.count(d) > 1]
        n = defaultdict(list)
        for p in board:
            for pin, net in p["nets"].items():
                n[net].append(f"{p['des']}.{pin}")
        nets[name] = n
        bad += [f"{name}: net {k} has one pin ({v[0]})" for k, v in n.items() if len(v) < 2]
        for p in board:
            if p["lcsc"] and p["lcsc"] not in STOCK and p["lcsc"] not in PASSIVE:
                bad.append(f"{p['des']}: {p['lcsc']} has no stock entry")
    # chip: every supply pin tied, no pin number given twice by the GPIO map
    if len(set(GPIO_PIN.values())) != 30 or set(GPIO_PIN.values()) & {1, 6, 11, 20, 21, 22, 23, 24, 25, 26, 30, 38, 39, 44, 45}:
        bad.append("GPIO pin map collides with a supply pin")
    # raw VBUS may only touch the connector, the OVP chip, its divider and its capacitor (AGENTS.md trap 7)
    raw = {x.split(".")[0] for x in nets["main"]["DOCK_VBUS_RAW"]}
    if raw != {"J101", "U106", "C_OVP2", "R_OVP2A"}:
        bad.append(f"raw VBUS touches {raw}")
    if "D102.5" not in nets["main"][V5]:
        bad.append("SRV05-4 VDD must sit on DOCK_5V")
    # the OVP chip the right way round: raw VBUS on IN and VCC, ground on GND
    if {"U106.4", "U106.5"} - set(nets["main"]["DOCK_VBUS_RAW"]) or "U106.6" not in nets["main"][G]:
        bad.append("ETA7014: IN is pin 4, VCC pin 5, GND pin 6")
    # the coin cell may only feed the clock through D103, and nothing but the two cathodes may feed the clock
    if sorted(nets["main"]["VBAT_A"]) != ["D103.2", "R_BT1.2"] or {x for x in nets["main"]["DOCK_VBACKUP"] if x[0] == "D"} != {"D103.1", "D104.1"}:
        bad.append("coin cell path: a diode is missing or turned round")
    if {"U104.2", "U104.3"} - set(nets["main"]["DOCK_VBACKUP"]):
        bad.append("RX8900 VDD and VBAT must both sit behind the diodes")
    # comparator polarity (trap 6)
    if "U105.3" not in nets["main"]["DOCK_IR_ANA"] or "U105.4" not in nets["main"]["DOCK_IR_VREF"]:
        bad.append("TLV3201 inputs swapped")
    # pin k of J103 reaches pin 13-k of J201: every wire must carry the same net at both ends
    pins = {p["des"]: p["nets"] for b in (MAIN, UI) for p in b}
    bad += [f"cable wire {k}: {pins['J103'][str(k)]} / {pins['J201'][str(13 - k)]}" for k in range(1, 13)
            if pins["J103"][str(k)] != pins["J201"][str(13 - k)]]
    # the wrong cable (contacts on opposite sides) must not put 3V3 on GND
    for i, a in enumerate(FFC):
        b = FFC[11 - i]
        if {a, b} == {G, V3} or ({a, b} & {G, V3} and a != b):
            bad.append(f"FFC pin {i + 1}: {a} meets {b} when reversed")
    return bad


def digikey(l):
    return STOCK[l][3] if STOCK[l][3] else "not looked up"


def main():
    (HERE / "spec").mkdir(exist_ok=True)
    for fn, page, board in (("dock_main", "main", MAIN), ("dock_ui", "front", UI)):   # one schematic per board
        (HERE / "spec" / f"{fn}.json").write_text(json.dumps(
            {"board": fn, "schematic": f"{fn}_sch", "page": page, "generatedFrom": "hardware/dock_pcb_final/make_spec.py",
             "parts": board}, indent=1) + "\n")
    rows = defaultdict(lambda: [[], 0, 0])
    for name, board in (("main", MAIN), ("front", UI)):
        for p in board:
            r = rows[(p["lcsc"] or "none", p["dnp"])]
            r[0].append(p["des"]); r[1 if name == "main" else 2] += 1
    cost = 0.0
    with open(HERE / "bom_dock_final.csv", "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["LCSC", "Part", "Fitted", "Main board", "Front board", "Refs", f"LCSC stock {STOCK_DATE}", "LCSC USD each",
                    f"DigiKey stock {STOCK_DATE}", "Note"])
        for (l, dnp), (des, nm, nu) in sorted(rows.items(), key=lambda k: (k[0][0] not in STOCK, k[0][0])):
            if l in STOCK:
                part, st, usd, _, note = STOCK[l]
                dk = digikey(l)
                cost += 0 if dnp else usd * (nm + nu)
            elif l in PASSIVE:
                part, st, usd = PASSIVE[l]
                dk, note = PASSIVE_DK.get(l, "not looked up (common value, many makers)"), ""
                cost += 0 if dnp else usd * (nm + nu)
            else:
                part, st, usd, dk, note = "OLED module holes", "", "", "", "no part"
            w.writerow([l, part, "no" if dnp else "yes", nm, nu, " ".join(des), st, usd, dk, note])
        w.writerow(["C5151956", "Flat cable 12P 0.5 mm, 100 mm, contacts on the SAME side (JS05A-12P-100-3-4)", "between the boards", "", "", "", 1450, 0.102,
                    "3,988 (Wurth 687612100002, GBP 2.40)", "not the 'reverse' kind"])
    bad = check()
    fitted = [sum(not p["dnp"] for p in b) for b in (MAIN, UI)]
    print(f"main {len(MAIN)} parts ({fitted[0]} fitted), front {len(UI)} ({fitted[1]} fitted), "
          f"about US${cost:.2f} of parts per Dock at LCSC (no OLED, cable or cell)")
    print("\n".join(bad) if bad else "netlist checks: all passed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
