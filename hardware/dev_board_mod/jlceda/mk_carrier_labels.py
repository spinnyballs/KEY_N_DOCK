"""Hand-placed text for the carrier (function names, pin names) -> spec/carrier_labels.json, input for label_place.py.
Usage: py -3.12 -I mk_carrier_labels.py copper.json   (copper_dump.js output, for the pad positions)"""
import json
import math
import sys

t = open(sys.argv[1], encoding="utf8").read()
pads = {p[0]: p for p in json.loads(t[t.index("{"):t.rindex("}") + 1])["value"]["pads"]}
xy = lambda des, pin: (pads[f"{des}.{pin}"][3], pads[f"{des}.{pin}"][4])
top, bot, silk = [], [], []


def T(s, x, y, h=1.0, rot=0, align=5, layer=3, w=None):
    (top if layer == 3 else bot).append({"t": s, "x": round(x, 3), "y": round(y, 3), "h": h, "w": w or round(max(.15, h * .15), 2), "rot": rot, "align": align, "layer": layer})


# Gap between the halves: no copper here, so it carries the board name and the two side names.
for x0, x1 in ((1, 31), (45.5, 99)):
    silk.append({"w": .2, "layer": 3, "pts": [[x0, 46], [x1, 46]]})
silk.append({"w": .2, "layer": 4, "pts": [[1, 46], [99, 46]]})
for L in (3, 4):
    T("KEY SIDE", 8, 46.95, 1.2, layer=L)
    T("DOCK SIDE", 8, 45.05, 1.2, layer=L)
    T("ISOLATION GAP: NO WIRES ACROSS", 24 if L == 3 else 50, 45.05, 1.0, layer=L)
T("KND CARRIER v2  2026-12", 72, 46.95, 1.2)
T("KND CARRIER v2  2026-12", 72, 46.95, 1.2, layer=4)

# Key, left side
T("AAA 1.5V", 10.8, 97.1, 1.2)
T("-", 9.8, 90.35, 1.2); T("+", 11.8, 90.35, 1.2)
T("KEY USB", 3.2, 70.1, 1.1)
T("KEY OLED", 18.9, 98, 1.2)
for p, s in enumerate(("GND", "VCC", "SCL", "SDA"), 1):
    T(s, xy("J_KOLED", p)[0], 95.85)
for p, s in enumerate(("V_TX", "C_EN", "U_EN", "SCL", "SDA", "IR_TX", "IR_RX", "GND"), 1):
    T(s, 41.75, xy("J_LA_K", p)[1], align=8)
T("LOGIC", 43.1, 96.6)
for x, s in ((11.8, "UP"), (19.4, "SELECT"), (26.9, "DOWN")):
    T(s, x, 57.45, 1.1)
# IR plug: letters as on the IR board
for p, s in enumerate("SGKA", 1):
    T(s, xy("J_KIR", p)[0], 47.3)
    T(s, xy("J_DIR", p)[0], 31.5)
T("KEY IR BOARD: J_KIR", 24.2, 47.3)
T("DOCK IR BOARD: J_DIR", 47, 25.4)
T("GND", 40.4, 56.57); T("IR S", 43.4, 56.57)
T("GND", 47, 36.05); T("IR S", 44, 36.05)
T("3V3", 32.4, 59.65); T("GND", 35.4, 59.65)
T("VAULT mA", 36, 64.2, rot=90)
T("VAULT", 34.6, 71, .9)   # one line higher than before: C_U13 and its name sit below it
T("MAGNET", 30.73, 66.75, .9)
T("OLED ON", 41.35, 69.2, rot=90)
# OLED bus selector: a shunt per row from the middle pin to the I2C1 end (shared bus, as before) or to the I2C2 end (PB13/PB14)
T("I2C1", xy("JP_OI2C", 1)[0], xy("JP_OI2C", 2)[1] + 2.18); T("I2C2", xy("JP_OI2C", 5)[0], xy("JP_OI2C", 2)[1] + 2.18)
T("OVP open 5.7V", 4.6, 83.6); T("closed 5.5V", 4.6, 82.2)

# Sockets: orientation and the warning that matters (a USB-powered Pico here would put 5 V on the 3.3 V pin 40)
for cx, name, end in ((55.6, "U1 STM32", "SWD PLUG THIS END"), (83.3, "U2 nRF52840", "ANTENNA THIS END")):
    T(end, cx, 98.3); T(name, cx, 95.6, 2.0, w=.3)
    T("KND BOARD ONLY", cx, 93, 1.2); T("NEVER A PICO", cx, 91.2, 1.2)
    for s, dx, y in (("1", -7.1, 98.13), ("40", 6.6, 98.13), ("20", -6.6, 49.87), ("21", 6.6, 49.87)):
        T(s, cx + dx, y)
T("DOCK: RASPBERRY PI PICO", 34.5, 15, 2.0, w=.3)
T("< USB THIS END", 20.5, 11.5, 1.5)
for s, x, y in (("1", 10.4, 5.75), ("20", 58.4, 5.75), ("21", 58.4, 19.25), ("40", 10.6, 19.25)):
    T(s, x, y)

# Comms strip
T("COMMS", 95.6, 56.3, rot=90)
for y, s in ((63.4, "GND"), (66.4, "5V"), (69.4, "3V3")):
    T(s, 94.68, y)
for p, s in enumerate(("3V3", "5V", "RX", "GND"), 1):
    T(s, 94.68, xy("J_LA_C", p)[1])
T("COMMS mA", 95.15, 85, rot=90)

# Dock
for p, s in enumerate(("IR_TX", "IR_RX", "SCK", "MOSI", "MISO", "CS", "SCL", "GND"), 1):
    T(s, xy("J_LA_D", p)[0], 39.9, rot=90, align=8)
T("LOGIC", 43, 41.5)
for p, s in enumerate(("GND", "VCC", "SCL", "SDA"), 1):
    T(s, xy("J_DOLED", p)[0], 39.85)
T("DOCK OLED", 91.4, 42, 1.2)
T("DOCK mA", 10, 41.1)
T("SD PULL-UPS", 54, 42.75)
T("DOCK", 63.3, 29.1)
T("RESTORE", 66.5, 7.05); T("USB DRIVE", 75, 7.05)
T("CR2032 3V", 82.5, 15.9, 1.5); top[-1]["over"] = ["BT101"]
T("microSD", 92, 39.35, 1.1)

# Bottom: no parts there, so it gets the full names of everything with pins, next to the joints you can probe with all boards plugged in.
NET = json.load(open("spec/carrier.json", encoding="utf8"))["parts"]
NET = {p["des"]: p["nets"] for p in NET}
short = {"VAULT_3V3": "V_3V3", "COMMS_3V3": "C_3V3", "COMMS_VBUS": "C_VBUS", "DOCK_GND": "GND", "KEY_IR_RX_CMP": "IR_RX", "KEY_IR_TX_G": "IR_TX", "DOCK_IR_RX_CMP": "IR_RX", "DOCK_IR_TX_G": "IR_TX",
         "VAULT_LED_N": "LED", "COMMS_LED_N": "LED", "COMMS_USB_DM": "USB_DM", "COMMS_USB_DP": "USB_DP", "HALL_DOCK_N": "HALL", "K_I2C_SCL": "SCL", "K_I2C_SDA": "SDA", "D_I2C_SCL": "SCL", "D_I2C_SDA": "SDA",
         "DOCK_LED_N": "LED", "PICO_3V3": "PICO_3V3", "IR_RX_EN_N": "RX_EN_N", "OLED_SCL2": "SCL2", "OLED_SDA2": "SDA2"}
for des, side in (("J_U1L", 1), ("J_U1R", -1), ("J_U2L", 1), ("J_U2R", -1)):
    for pin in range(1, 21):
        n = NET[des].get(str(pin)) or ""
        x, y = xy(des, pin)
        if n:
            T(short.get(n, n), x + side * 1.2, y, align=8 if side > 0 else 2, layer=4)
for des, side in (("J_PICOL", 1), ("J_PICOR", -1)):
    for pin in range(1, 21):
        n = NET[des].get(str(pin)) or ""
        x, y = xy(des, pin)
        if n:
            T(short.get(n, n), x, y + side * 1.2, rot=90, align=2 if side > 0 else 8, layer=4)
for cx, cy, s in ((55.6, 94, "U1 SOCKET"), (83.3, 94, "U2 SOCKET"), (34.5, 12.5, "PICO SOCKET")):
    T(s, cx, cy, 1.5, layer=4)
for p, s in enumerate(("GND", "VCC", "SCL", "SDA"), 1):
    T(s, xy("J_KOLED", p)[0], 95.95, layer=4); T(s, xy("J_DOLED", p)[0], 39.95, layer=4)
for p, s in enumerate("SGKA", 1):
    T(s, xy("J_KIR", p)[0], 52, layer=4); T(s, xy("J_DIR", p)[0], 31, layer=4)
T("-", 9.8, 91, 1.2, layer=4); T("+", 11.8, 91, 1.2, layer=4)
for pin, n in NET["J_LA_K"].items():
    T(short.get(n, n), xy("J_LA_K", pin)[0] - 1.2, xy("J_LA_K", pin)[1], align=2, layer=4)
for p, s in enumerate(("3V3", "5V", "RX", "GND"), 1):
    T(s, xy("J_LA_C", p)[0] - 1.2, xy("J_LA_C", p)[1], align=2, layer=4)
for pin, n in NET["J_LA_D"].items():
    T(short.get(n, n), xy("J_LA_D", pin)[0], xy("J_LA_D", pin)[1] - 1.2, rot=90, align=8, layer=4)
for pin, name in ((1, "I2C1"), (3, "OLED"), (5, "I2C2")):
    T(name, xy("JP_OI2C", pin)[0], xy("JP_OI2C", 2)[1] + 2.03, .9, layer=4)
T("SCL", xy("JP_OI2C", 1)[0] - 1.2, xy("JP_OI2C", 1)[1], align=2, layer=4); T("SDA", xy("JP_OI2C", 2)[0] - 1.2, xy("JP_OI2C", 2)[1], align=2, layer=4)
# Hall sensor: a 5 mm magnet can go on either side of the board
mx, my = 30.6, 69.2
silk.append({"w": .2, "layer": 4, "pts": [[round(mx + 2.6 * math.cos(math.radians(a)), 3), round(my + 2.6 * math.sin(math.radians(a)), 3)] for a in range(0, 361, 15)]})
T("MAGNET", mx, my + 3.4, layer=4)
json.dump({"board": "carrier_100x100", "text": top + bot, "silk": silk,
           "hide": ["J_U1L", "J_U1R", "J_U2L", "J_U2R", "J_PICOL", "J_PICOR", "SW_UP", "SW_SEL", "SW_DN", "TP_KIRA", "TP_KGND_IR", "TP_KGND", "TP_V33", "TP_CGND", "TP_CVB", "TP_C33", "TP_DIRA", "TP_DGND_IR", "J_KIR", "J_DIR"],
           "at": {"D2": [8.35, 60, 0], "C_U14": [38.85, 60.94, 90]},   # C_U14: beside the name of R_KHYS, which needs the left half of this strip
           "bottom": ["J1", "J_AAA", "J_KOLED", "J_LA_K", "JP_KOLED", "JP_VAULT", "TP_V33", "TP_KGND", "TP_KGND_IR", "TP_KIRA", "J_KIR", "J_LA_C", "JP_COMMS", "TP_C33", "TP_CVB", "TP_CGND",
                      "JP_DOCK", "J_LA_D", "TP_DIRA", "TP_DGND_IR", "J_DIR", "J_DOLED", "JP_OI2C", "JP_OVP", "JP_SDPU"]},
          open("spec/carrier_labels.json", "w", newline="\n"), indent=0)
