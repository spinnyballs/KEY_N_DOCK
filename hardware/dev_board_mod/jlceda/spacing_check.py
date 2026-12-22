"""Gaps between neighbouring parts, with the real bodies (header plastic, plug shells, switches), not only the pads. Offline.

Usage: py -3.12 -I -X utf8 spacing_check.py <spec name: carrier|u1_breakout|u2_breakout|ir_key|ir_dock|rtc_adapter> copper.json
copper.json: copper_dump.js output. Reads spec/<name>.json and spec/dnp.json.
Rules (mm): 0.18 chip to chip, 0.2 chip to SOT, 0.5 chip to QFP (JLC "Minimum spacing for SMD components", 2026-09); JLC asks 1.0 around
QFN/DFN, which a booster or a USB switch with its capacitor next to it cannot keep, so those are listed as notes.
HAND: a part that is soldered by hand (dnp.json, all of the IR boards and of the RTC adapter) wants 0.8 to its neighbours, and 0.5 between bodies that only stand side by side.
On the RTC adapter J1 and TP_INT are bare holes for wires (no header is fitted), so they are measured from their pads.
Exit code 1 if a rule is broken.
"""
import json, math, sys
name, cu_file = sys.argv[1:3]
load = lambda p: (lambda t: json.loads(t[t.index("{"):t.rindex("}") + 1]))(open(p, encoding="utf8").read())
spec, dnp, cu = load(f"spec/{name}.json"), load("spec/dnp.json"), load(cu_file)["value"]
bare = spec["board"].startswith("ir_") or spec["board"] == "rtc_adapter"
holes = {"J1", "TP_INT"} if spec["board"] == "rtc_adapter" else set()     # wire holes, no plastic body
part = {p["des"]: p for p in spec["parts"]}
hand = set(part) if bare else set(dnp[spec["board"]])
below = {"J1", "J2"} if name.startswith("u") else set()      # headers on the bottom side: only pins and solder on top
pads = {}
for pin, net, layer, x, y, s, rot, hole in cu["pads"]:
    if s[0] == "POLYGON":                                    # cut corners (RX8900) or double pads (USB-C): the outline on the board, in mil
        q = [v * .0254 for v in s[1] if v != "L"]; pads.setdefault(pin.split(".")[0], []).append((min(q[::2]), min(q[1::2]), max(q[::2]), max(q[1::2]), layer, x, y)); continue
    w, h = s[1], s[2]
    a = math.radians(rot); W, H = abs(w * math.cos(a)) + abs(h * math.sin(a)), abs(w * math.sin(a)) + abs(h * math.cos(a))
    pads.setdefault(pin.split(".")[0], []).append((x - W / 2, y - H / 2, x + W / 2, y + H / 2, layer, x, y))
def body(d):
    """Plastic or metal body (box on the board side it stands on), None where the pads already are the widest part."""
    p = pads[d]; xs, ys = [q[5] for q in p], [q[6] for q in p]
    b = lambda dx, dy: (min(xs) - dx, min(ys) - dy, max(xs) + dx, max(ys) + dy)
    if d in holes: return None
    c = part[d]["lcsc"]; cx, cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
    if c in ("C22465880", "C22373906", "C5116530", "C492400", "C492401", "C492404", "C492407", "C2691448", "C492420", "C492425"): return b(1.27, 1.27)
    if c in ("C131334", "C131337"): return b(1.95, 2.8) if max(xs) - min(xs) > max(ys) - min(ys) else b(2.8, 1.95)      # JST-PH upright, 4.5 deep
    if c == "C318884": return (cx - 2.6, cy - 2.6, cx + 2.6, cy + 2.6)
    if c == "C165948": return b(.4, .9)                      # USB-C shell with its side tabs
    if c in ("C98863", "C5133"): return (cx - 1.95, cy - 1.95, cx + 1.95, cy + 1.95)
    return None
def gap(a, b):
    dx, dy = max(a[0] - b[2], b[0] - a[2]), max(a[1] - b[3], b[1] - a[3])
    return math.hypot(max(dx, 0), max(dy, 0)) if max(dx, dy) > 0 else max(dx, dy)
def kind(d):
    v = part[d].get("value", ""); n = len(pads[d])
    if body(d): return "BODY"
    return "QFP" if "STM32" in v or n == 48 else "MODULE" if n > 40 else "CHIP" if n == 2 else "SOT/QFN"
def limit(a, b):
    k = {kind(a), kind(b)}
    if a in hand or b in hand: return .8 if k != {"BODY"} else .5
    return .5 if "QFP" in k or "MODULE" in k else .2 if "SOT/QFN" in k else .18
rows, bad, N = [], 0, sorted(pads)
for i, a in enumerate(N):
    for b in N[i + 1:]:
        if "ALT" in a + b or (bare and {a[:2], b[:2]} <= {"D1", "Q1"} and a[:2] == b[:2]): continue
        A, B = list(pads[a]), list(pads[b])
        for L, d in ((A, a), (B, b)):
            if body(d): L.append((*body(d), 2 if d in below else 1))
        g = min(((gap(p, q)) for p in A for q in B if p[4] == q[4] or 12 in (p[4], q[4])), default=9)
        if g < 1.0: rows.append((g - limit(a, b), g, a, b, limit(a, b), kind(a), kind(b)))
for m, g, a, b, l, ka, kb in sorted(rows):
    bad += m < -.005
    print(f"{'TOO CLOSE' if m < -.005 else 'ok       '} {g:5.2f} (want {l:.2f})  {a} - {b}  {ka}/{kb}{'  HAND' if a in hand or b in hand else ''}")
print(f"{spec['board']}: {bad} too close"); sys.exit(bad > 0)
