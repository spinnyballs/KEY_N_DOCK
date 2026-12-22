"""Compare the real pads and part bodies on the boards with ../placement.json. fixed_check.py <geo_main.json> <geo_ui.json> <main.epcb2>
geo files come from geo_dump.js. Body outlines come from the footprints (layer 48), turned with the angle found from the real pads."""
import json, math, pathlib, sys
from fp_read import footprints
H = pathlib.Path(__file__).parent; P = json.loads((H.parent / "placement.json").read_text()); G = {**json.load(open(sys.argv[1], encoding="utf8")), **json.load(open(sys.argv[2], encoding="utf8"))}
F = footprints(sys.argv[3]); fp = lambda s: next(v for k, v in F.items() if k and s in k)
FP = dict(J101="TYPE-C-31", J102="503398", J103="FH12", J201="FH12", BT101="CR2032", Q101="VEMT", D101="LED-SMD_L2.3-W2.3-P2.8", **{f"SW20{i}": "SW-SMD" for i in range(1, 6)}, LED_D=None)
def T(d, p):
    c = G[d]; x, y = p; y = -y if c["layer"] == 2 else y; a = math.radians(c["rot"]); return c["at"][0] + x * math.cos(a) - y * math.sin(a), c["at"][1] + x * math.sin(a) + y * math.cos(a)
bad = 0
def chk(what, got, want, tol=0.02):
    global bad; ok = all(abs(g - w) <= tol for g, w in zip(got, want)); bad += not ok; print("ok " if ok else "OFF", what, [round(g, 3) for g in got], "want", list(want))
def model(d):
    """the turned footprint must sit on the pads the editor reports; returns the body box in board coordinates"""
    f = fp(FP[d]); e = 0
    for s, n in f["pad"]:
        q = T(d, ((s[0][0] + s[2][0]) / 2, (s[0][1] + s[2][1]) / 2)); e = max(e, min(math.hypot(q[0] - r[2], q[1] - r[3]) for r in G[d]["pads"] if r[0] == n))
    pts = [T(d, p) for s, _ in f[48] for p in s]; b = min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts)
    if e > 0.02: print("OFF", d, "model and editor disagree by", round(e, 3)); globals().__setitem__("bad", bad + 1)
    return b
pad = lambda d, n: next(r[2:4] for r in G[d]["pads"] if r[0] == n)
mid = lambda b: ((b[0] + b[2]) / 2, (b[1] + b[3]) / 2)
def edge(d, W, Hh):
    e = 99
    for r in G[d]["pads"]:
        w, h = [float(v) for v in r[5].split()[1:3]] if "NaN" not in r[5] else (0.6, 1.3); a = math.radians(r[4]); ww, hh = abs(w * math.cos(a)) + abs(h * math.sin(a)), abs(w * math.sin(a)) + abs(h * math.cos(a))
        e = min(e, r[2] - ww / 2, r[3] - hh / 2, W - r[2] - ww / 2, Hh - r[3] - hh / 2)
    return round(e, 3)
m, f = P["main"], P["front"]
b = model("J101"); chk("J101 centre x, mouth y (0.5 past the top edge)", (mid(b)[0], b[3]), (31.0, 40.5)); assert pad("J101", "A6")[1] < G["J101"]["at"][1]
b = model("J102"); chk("J102 centre y", (mid(b)[1],), (26.1,), 0.03); chk("J102 mouth x (0.3 past the right edge)", (b[2],), (62.3,)); print("    J102 pads to the board edge", edge("J102", 62, 40), "contacts at x", pad("J102", "4")[0])
b = model("J103"); chk("J103 body centre", mid(b), m["J103_cable"]["at"], 0.2); print("    J103 body y", round(b[1], 2), "to mouth", round(b[3], 2), "contacts at y", pad("J103", "1")[1], "pads to the board edge", edge("J103", 62, 40)); assert pad("J103", "1")[1] < G["J103"]["at"][1]
q, d = mid(model("Q101")), mid(model("D101")); chk("Q101 lens", q, m["Q101_receiver"]); chk("D101 lens", d, m["D101_ir_led"]); chk("lens distance", (math.dist(q, d),), (15.0,), 0.005)
chk("BT101 body centre, bottom", mid(model("BT101")), m["BT101_coin_cell_bottom"], 0.03); assert G["BT101"]["layer"] == 2; print("    BT101 + at x", pad("BT101", "1")[0], "- at x", pad("BT101", "2")[0])
b = model("J201"); chk("J201 body centre", mid(b), f["J201_cable_back_side"]["at"], 0.03); assert G["J201"]["layer"] == 2 and pad("J201", "1")[1] < G["J201"]["at"][1]
for i, w in enumerate(f["J202_oled_pins"]): chk(f"J202 pin {i + 1}", pad("J202", str(i + 1)), w)
for k, w in f["dpad_buttons"].items():
    d = k.split("_")[0]; chk(k + " centre", mid(model(d)), w["at"]); a, c = pad(d, "1"), pad(d, "2"); assert ("x" if abs(a[0] - c[0]) > abs(a[1] - c[1]) else "y") == w["pads_along"], d
a, c = pad("LED_D", "1"), pad("LED_D", "2"); chk("LED_D centre", ((a[0] + c[0]) / 2, (a[1] + c[1]) / 2), f["LED_D"])
# the cable is straight, contacts on the same side: a wire keeps its x from J103 to J201
sig = lambda d: sorted((r[2], r[0], r[1]) for r in G[d]["pads"] if int(r[0]) <= 12)
print("cable, x: J103 pin net = J201 pin net")
for (x, p, n), (y, q, k) in zip(sig("J103"), sig("J201")):
    ok = n == k and abs(x - y) < 0.05; bad += not ok; print("   ", x, p, n, "=" if ok else "!=", q, k)
print("not as wanted:", bad)
