"""Pin names and other text for the two chip boards -> spec/<k>_labels.json, input for label_place.py.
Usage: py -3.12 -I mk_breakout_labels.py u1|u2 copper.json   (copper_dump.js output, for the pad positions)
Front: short names (A0 = PA0, 03 = P0.03), only where no part is in the way. Back: all 40 names, plus the debug and port headers."""
import json
import sys

k = sys.argv[1]
t = open(sys.argv[2], encoding="utf8").read()
pads = {p[0]: p for p in json.loads(t[t.index("{"):t.rindex("}") + 1])["value"]["pads"]}
xy = lambda des, pin: pads[f"{des}.{pin}"][3:5]
spec = json.load(open(f"spec/{k}_breakout.json", encoding="utf8"))
nets = {p["des"]: p.get("nets", {}) for p in spec["parts"]}
text = []
SHORT = {"NRST": "RST", "VBUS": "5V", "USB_DM": "D-", "USB_DP": "D+", "SWDIO": "DIO", "SWDCLK": "CLK"}


def short(n):
    if n in SHORT:
        return SHORT[n]
    return n[3:] if n.startswith("P0.") else n[1:] if n[0] == "P" and n[1] in "ABCH" else n


def T(s, x, y, h=1.0, rot=0, align=5, layer=3, **kw):
    text.append({"t": s, "x": round(x, 3), "y": round(y, 3), "h": h, "w": round(max(.15, h * .15), 2), "rot": rot, "align": align, "layer": layer, **kw})


grow = lambda side, layer: (2 if side > 0 else 8) if layer == 3 else (8 if side > 0 else 2)   # bottom text is mirrored
NUDGE = {("u2", "J2", "1"): -.4}   # (board, header, pin): move the front name up or down past a part
for des, side in (("J1", 1), ("J2", -1)):
    for pin, n in nets[des].items():
        x, y = xy(des, pin)
        tight = n[2:] if n == "PC14" else None   # beside the SWD plug there is only room for "14"
        T(short(n), x + side * 1.01, y + NUDGE.get((k, des, pin), 0), align=grow(side, 3), optional=True, alt=tight)
        T(n, x + side * 1.5, y, align=grow(side, 4), layer=4, alt=tight or short(n))
if k == "u1":
    for pin, s in enumerate(("3V3", "DIO", "CLK", "RST", "GND"), 1):
        T(s, xy("J3", pin)[0] + {1: .1, 5: -.4}.get(pin, 0), 48.56)
        T(s, xy("J3", pin)[0] + {5: -.12}.get(pin, 0), 48.1, layer=4)
    T("SWD", 10.5, 44.55); T("SWD", 10.5, 45, layer=4)
    T("BOOT0", 11.6, 42.6); T("BOOT0", 11.6, 42.4, layer=4)
    T("RESET", 10.5, 6.6)
    T("KND STM32L431", 10.5, 5, 1.1); T("A0 = PA0", 10.5, 3.4); T("v2 2026-12", 10.5, 1.8)
    T("KND STM32L431 v2", 10.5, 26, 1.2, rot=90, layer=4)
else:
    for y, s in ((4.2, "SWD PINS"), (2.8, "3V3 DIO CLK"), (1.4, "RST GND")):
        T(s, 9.9, y, layer=4)
    for pin, s in enumerate(("3V3", "DIO", "CLK", "RST", "GND"), 1):
        T(s, 13.84, xy("J4", pin)[1], rot=90)
    T("SWD", 15.93, 15.1); T("P1 PORT", 14.1, 24.6, rot=90); T("RESET", 6.0, 7.2)
    for pin, n in nets["J3"].items():
        x, y = xy("J3", pin)
        side = 1 if int(pin) % 2 else -1
        T(n[1:], x + side * 1.1, y, align=grow(side, 4), layer=4)
    T("KND nRF52840", 5.4, 17.2, rot=90)
    T("v2 03=P0.03", 6.9, 17.2, rot=90)
    T("KND nRF52840", 10.5, 33, layer=4); T("v2 2026-12", 10.5, 31.4, layer=4)
json.dump({"board": spec["board"], "text": text, "silk": [], "below": ["J1", "J2"], "hide": ["J1", "J2"], "at": {}, "clear": ["text", "silk"]}, open(f"spec/{k}_labels.json", "w", newline="\n"), indent=0)
