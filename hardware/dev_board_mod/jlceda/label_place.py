"""Find a free spot for every part name, around the hand-placed labels, and write the pcb_draw.js spec.

Usage: py -3.12 -I label_place.py extents.json copper.json labels.json outline.json out_draw.json
extents.json: part_extents.js output. copper.json: copper_dump.js output (pads). labels.json:
  {board, h, text:[{t,x,y,h?,w?,rot?,align?,layer?,alt?,optional?}], silk:[{w,layer,pts}], hide:[names], at:{NAME:[x,y,rot]}, bottom:[names], below:[names]}
Hand-placed text is checked too. "bottom" names are printed on the bottom side as well, next to the pads.
"below" lists the parts that sit on the bottom side (the headers of the chip boards). mm, origin bottom-left.
A text that is blocked is replaced by its shorter "alt"; an "optional" one is left out and listed.
Every text box must keep 0.15 mm from pads, 0.05 mm from part outlines, 0.3 mm from other text, and stay off screw heads and board edges.
outline.json may list "keep": [[x,y,radius]], circles on the top side without any new print (the IR lenses of the Dock).
"""
import json
import random
import sys


def load(p):
    t = open(p, encoding="utf8").read()
    return json.loads(t[t.index("{"):t.rindex("}") + 1])


ext, cu, lab, outl = load(sys.argv[1])["value"], load(sys.argv[2])["value"], load(sys.argv[3]), load(sys.argv[4])
W, H = outl["size"]
# Character widths of JLC EDA's default board font at height 1 (fitted to silk_dump.js boxes of 273 texts, error < 0.04)
WIDE = {" ": .593, "+": .754, "-": .754, ".": .323, ":": .333, "<": .694, ">": .694, "/": .65, "_": .754, "1": .411, "4": .676, "6": .621, "9": .621, "A": .705, "C": .675,
        "E": .623, "F": .623, "G": .678, "I": .278, "J": .542, "L": .597, "M": .706, "O": .703, "Q": .704, "V": .704, "W": .809, "Y": .703, "c": .514, "i": .514, "m": .862, "n": .566, "o": .514, "r": .514, "v": .601}


def width(t, h):
    return (sum(WIDE.get(c, .65) for c in t) - .128) * h


def box(t, x, y, h, rot=0, align=5, layer=3):
    w = width(t, h)
    dx = {2: w / 2, 5: 0, 8: -w / 2}[align]
    if layer == 4 and rot % 180 == 0:
        dx = -dx  # bottom text is mirrored: "left" is the right end seen from the top
    if rot % 180 == 0:
        return (x + dx - w / 2, y - h / 2, x + dx + w / 2, y + h / 2)
    return (x - h / 2, y + dx - w / 2, x + h / 2, y + dx + w / 2)


def hit(a, b, g=0.0):
    return a[0] < b[2] + g and b[0] < a[2] + g and a[1] < b[3] + g and b[1] < a[3] + g


def gap(a, b):
    dx, dy = max(a[0] - b[2], b[0] - a[2], 0), max(a[1] - b[3], b[1] - a[3], 0)
    return (dx * dx + dy * dy) ** .5


parts = {r[0]: r[1] for r in ext}
pads = []
for name, net, layer, x, y, sh, rot, hole in cu["pads"]:
    w, hh = (0.6, 0.6) if sh[0] == "POLYGON" else (sh[1], sh[2])
    if round(rot) % 180 == 90:
        w, hh = hh, w
    pads.append((layer, (x - w / 2, y - hh / 2, x + w / 2, y + hh / 2), name))
vias = [(v[1], v[2]) for v in cu["vias"]]


def blocked(b, layer, own=None, texts=()):
    """What a text box collides with, or None."""
    if b[0] < .25 or b[1] < .25 or b[2] > W - .25 or b[3] > H - .25:
        return "board edge"
    for hx, hy in outl["holes"]:
        nx, ny = min(max(hx, b[0]), b[2]), min(max(hy, b[1]), b[3])
        if (nx - hx) ** 2 + (ny - hy) ** 2 < 3.1 ** 2:
            return "screw head"
    for kx, ky, kr in outl.get("keep", []) if layer == 3 else []:
        if (min(max(kx, b[0]), b[2]) - kx) ** 2 + (min(max(ky, b[1]), b[3]) - ky) ** 2 < kr ** 2:
            return "print-free circle"
    for L, p, n in pads:
        if L in (12, layer == 3 and 1 or 2) and hit(b, p, .15):
            return "pad " + n
    for n, p in parts.items():
        if (n in lab.get("below", [])) == (layer == 4) and hit(b, p, .05):
            return "part " + n
    for tb, t in texts:
        if hit(b, tb, .3):
            return "text " + t
    return None


hard, bad = {3: [], 4: []}, []
H0 = lab.get("h", 1.0)
kept, dropped = [], []
for t in lab.get("text", []):
    L, over, alt, opt = t.get("layer", 3), t.pop("over", []), t.pop("alt", None), t.pop("optional", False)
    for s in [t["t"]] + ([alt] if alt else []):
        b = box(s, t["x"], t["y"], t.get("h", 1.0), t.get("rot", 0), t.get("align", 5), L)
        why = blocked(b, L, texts=hard[L])
        if not why or why.split(" ", 1)[1] in over:
            break
    else:
        if opt:
            dropped.append(f"{t['t']} ({'top' if L == 3 else 'bottom'}: {why})")
            continue
        bad.append(f"label '{s}' at {t['x']},{t['y']} (layer {L}): {why}")
    t["t"] = s
    kept.append(t)
    hard[L].append((b, s))
for des, (x, y, *r) in lab.get("at", {}).items():
    b = box(des, x, y, H0, r[0] if r else 0)
    why = blocked(b, 3, texts=hard[3])
    if why:
        bad.append(f"name {des} at {x},{y}: {why}")
    hard[3].append((b, des))

todo = [d for d in parts if d not in lab.get("hide", []) and d not in lab.get("at", {})]


def padbox(des):
    q = [p for _, p, n in pads if n.split(".")[0] == des]
    return (min(p[0] for p in q), min(p[1] for p in q), max(p[2] for p in q), max(p[3] for p in q))


def spots(des, layer=3):
    own = parts[des] if layer == 3 else padbox(des)
    others = {n: p for n, p in parts.items() if n != des} if layer == 3 else {n: padbox(n) for n in lab.get("bottom", []) if n != des}
    x0, y0, x1, y1 = own
    cx, cy, w, out = (x0 + x1) / 2, (y0 + y1) / 2, width(des, H0), []
    for side, rot, base in (("t", 0, 0), ("b", 0, .15), ("r", 0, .5), ("l", 0, .5), ("r", 90, .7), ("l", 90, .7), ("t", 90, 1.2), ("b", 90, 1.2)):
        tw, th = (w, H0) if rot == 0 else (H0, w)
        for off in (.1, .35, .7, 1.1):
            for k in range(-16, 17):
                s = k * .25
                if side in "tb":
                    if abs(s) > (x1 - x0) / 2 + tw / 2 - .4:
                        continue
                    x, y = cx + s, (y1 + off + th / 2 if side == "t" else y0 - off - th / 2)
                else:
                    if abs(s) > (y1 - y0) / 2 + th / 2 - .4:
                        continue
                    x, y = (x1 + off + tw / 2 if side == "r" else x0 - off - tw / 2), cy + s
                b = (x - tw / 2, y - th / 2, x + tw / 2, y + th / 2)
                if blocked(b, layer, des, hard[layer]):
                    continue
                d_own = gap(b, own)
                near = min((gap(b, p) for p in others.values()), default=9)
                on_via = sum(b[0] - .3 < vx < b[2] + .3 and b[1] - .3 < vy < b[3] + .3 for vx, vy in vias)
                cost = base + off * .6 + abs(s) * .35 + on_via * .35 + (max(0, d_own + .25 - near) * 2.5)
                out.append((cost, b, (round(x, 2), round(y, 2), rot)))
    return sorted(out, key=lambda q: q[0])


def solve(todo, layer):
    S, best, rnd = {d: spots(d, layer) for d in todo}, None, random.Random(1)
    for attempt in range(400):
        order = sorted(todo, key=lambda d: (len(S[d]) * rnd.uniform(.4, 1.6)))
        if best and best[1]:
            order = list(best[1]) + [d for d in order if d not in best[1]]
            if attempt % 3 == 0:
                rnd.shuffle(order)
        used, got, total, miss = [], {}, 0, []
        for d in order:
            for cost, b, pos in S[d]:
                if not any(hit(b, u, .3) for u in used):
                    used.append(b)
                    got[d] = pos
                    total += cost
                    break
            else:
                miss.append(d)
        key = len(miss) * 100 + total
        if best is None or key < best[0]:
            best = (key, miss, got)
    return best[1:]


miss, got = solve(todo, 3)
missb, gotb = solve(lab.get("bottom", []), 4)
for b in bad:
    print("CLASH", b)
print(f"top: {len(got)} names placed, {len(miss)} have no free spot: {miss}; bottom: {len(gotb)} placed, without a spot: {missb}")
if dropped:
    print("left out:", "; ".join(dropped))
names = {d: [*p, H0] for d, p in got.items()}
names.update({d: [p[0], p[1], p[2] if len(p) > 2 else 0, H0] for d, p in lab.get("at", {}).items()})
names.update({d: None for d in list(lab.get("hide", [])) + miss if d in parts})
draw = {"board": lab["board"], "clear": lab.get("clear", ["text", "silk"]), "names": names, "text": kept + [{"t": d, "x": p[0], "y": p[1], "h": H0, "w": .15, "rot": p[2], "align": 5, "layer": 4} for d, p in gotb.items()], "silk": lab.get("silk", [])}
for k in ("tracks", "vias"):
    if k in lab:
        draw[k] = lab[k]
with open(sys.argv[5], "w", encoding="utf8", newline="\n") as f:
    f.write("{\n" + ",\n".join(f' {json.dumps(k)}: ' + (json.dumps(v) if not isinstance(v, (list, dict)) or k == "clear" else ("[\n  " + ",\n  ".join(json.dumps(q) for q in v) + "\n ]") if isinstance(v, list) else "{\n  " + ",\n  ".join(f"{json.dumps(a)}: {json.dumps(q)}" for a, q in v.items()) + "\n }") for k, v in draw.items()) + "\n}\n")
sys.exit(1 if bad or miss or missb else 0)
