"""Check a carrier placement for mechanical clashes that the DRC does not see (socket bodies, screw heads, plug-in boards, the isolation gap).

Usage: lceda-pro invoke --session <id> --code-file part_extents.js --args '{"board":"carrier_100x100"}' > extents.json
       py -3.12 -I -X utf8 place_check.py extents.json spec/carrier.json spec/carrier_outline.json [spec/carrier_place.json]
With the fourth argument the extents are moved to the positions in that file, so a new placement can be tried without touching the PCB.
"""
import json, math, sys

raw = open(sys.argv[1], encoding="utf8").read()
ext = {r[0]: r[1] for r in json.loads(raw[raw.index("{"):raw.rindex("}") + 1])["value"]}
spec = {p["des"]: p for p in json.load(open(sys.argv[2], encoding="utf8"))["parts"]}
out = json.load(open(sys.argv[3], encoding="utf8"))
MIN_GAP, SCREW_R = 0.2, 3.2
TALL = ("J_LA_", "JP_", "TP_")          # pin headers that carry probe wires: never under a plug-in board
PLUGIN = {"U1 breakout": ("J_U1L", "J_U1R", 21, 51), "U2 breakout": ("J_U2L", "J_U2R", 21, 51), "Pico": ("J_PICOL", "J_PICOR", 51, 21)}
OLED = {"Key OLED": "J_KOLED", "Dock OLED": "J_DOLED"}   # 27.3 x 27.8 mm module, pin row 1.75 mm below its top edge
bad = []

def centre(*names):
    b = [ext[n] for n in names]
    return (min(q[0] for q in b) + max(q[2] for q in b)) / 2, (min(q[1] for q in b) + max(q[3] for q in b)) / 2

def gap(a, b):
    dx, dy = max(a[0] - b[2], b[0] - a[2]), max(a[1] - b[3], b[1] - a[3])
    return math.hypot(max(dx, 0), max(dy, 0)) if max(dx, dy) > 0 else max(dx, dy)

boards = {}
for n, (l, r, w, h) in PLUGIN.items():
    x, y = centre(l, r); boards[n] = [x - w / 2, y - h / 2, x + w / 2, y + h / 2]
for n, j in OLED.items():
    x, y = centre(j); boards[n] = [x - 13.65, y + 1.75 - 27.8, x + 13.65, y + 1.75]

names = sorted(ext)
for i, a in enumerate(names):
    for b in names[i + 1:]:
        g = gap(ext[a], ext[b])
        if g < MIN_GAP: bad.append(f"{a} / {b}: outlines {g:.2f} mm apart")
for n, e in ext.items():
    for k, (x, y) in enumerate(out["holes"], 1):
        d = math.hypot(max(e[0] - x, 0, x - e[2]), max(e[1] - y, 0, y - e[3]))
        if d < SCREW_R: bad.append(f"{n}: {d:.2f} mm from the centre of screw H{k}")
    if e[1] < 47.7 and e[3] > 44.3: bad.append(f"{n}: reaches into the isolation gap (y {e[1]:.2f}..{e[3]:.2f})")
    if n.startswith(TALL):
        for bn, b in boards.items():
            if gap(e, b) < 0: bad.append(f"{n}: pins under the {bn}")
bn = sorted(boards)
for i, a in enumerate(bn):
    for b in bn[i + 1:]:
        g = gap(boards[a], boards[b])
        if g < 0.3: bad.append(f"{a} / {b}: {g:.2f} mm apart")
missing = sorted(set(spec) - set(ext)); bad += [f"{m}: not on the PCB" for m in missing]
for n, b in boards.items(): print(f"{n:12s} x {b[0]:6.2f}..{b[2]:6.2f}  y {b[1]:6.2f}..{b[3]:6.2f}")
print("\n".join(bad) if bad else "no clashes"); print(f"{len(ext)} parts, {len(bad)} clashes"); sys.exit(bool(bad))
