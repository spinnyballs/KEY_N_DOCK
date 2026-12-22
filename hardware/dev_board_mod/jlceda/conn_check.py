"""Are the pads of every net really joined? An independent check from the copper dump, beside the editor's own rule check. Offline.

Usage: py -3.12 -I -X utf8 conn_check.py copper.json          (copper.json: copper_dump.js output)
For boards whose copper is all drawn by hand from a spec (the RTC adapter). A track end counts as joined to a pad when it lies at least
0.1 mm inside the pad, to a via or another track when the via or the track end lies on its middle line. Signal nets: all pads must be in one group.
GND: every pad must reach a via or a through hole by tracks, because the bottom layer is one ground fill that joins those.
Exit code 1 if a net is open.
"""
import collections, json, sys
t = open(sys.argv[1], encoding="utf8").read(); v = json.loads(t[t.index("{"):t.rindex("}") + 1])["value"]
par = {}
def find(a):
    par.setdefault(a, a)
    while par[a] != a: par[a] = par[par[a]]; a = par[a]
    return a
def join(a, b): par[find(a)] = find(b)
pads = [(p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]) for p in v["pads"]]
def touch(net, layer, x, y, me):
    for n, pn, pl, px, py, shape, rot, hole in pads:
        if shape[0] == "POLYGON":           # cut corners: the outline on the board, in mil
            q = [c * .0254 for c in shape[1] if c != "L"]; w, h = max(q[::2]) - min(q[::2]), max(q[1::2]) - min(q[1::2])
        else:
            w, h = (shape[1], shape[2]) if len(shape) > 2 and isinstance(shape[2], (int, float)) else (shape[1], shape[1])
            if round(rot or 0) % 180 == 90: w, h = h, w
        if pn == net and (hole or pl == layer) and abs(x - px) <= w / 2 - .1 and abs(y - py) <= h / 2 - .1: join(me, "pad " + n)
    for vn, vx, vy, *_ in v["vias"]:
        if vn == net and abs(x - vx) < .02 and abs(y - vy) < .02: join(me, f"via {vx},{vy}")
ends = collections.defaultdict(list)
for i, (net, layer, x0, y0, x1, y1, *_) in enumerate(v["tracks"]):
    for x, y in ((x0, y0), (x1, y1)):
        touch(net, layer, x, y, f"trk{i}"); ends[(net, layer, round(x, 2), round(y, 2))].append(f"trk{i}")
for l in ends.values():
    for m in l[1:]: join(l[0], m)
def on(x, y, x0, y0, x1, y1):       # the point lies on the middle line of the track (the editor merges tracks in line, so a via can sit mid-track)
    L2 = (x1 - x0) ** 2 + (y1 - y0) ** 2 or 1e-9; u = max(0, min(1, ((x - x0) * (x1 - x0) + (y - y0) * (y1 - y0)) / L2))
    return ((x0 + u * (x1 - x0) - x) ** 2 + (y0 + u * (y1 - y0) - y) ** 2) ** .5 < .02
for i, (net, layer, x0, y0, x1, y1, *_) in enumerate(v["tracks"]):
    for vn, vx, vy, *_ in v["vias"]:
        if vn == net and on(vx, vy, x0, y0, x1, y1): join(f"trk{i}", f"via {vx},{vy}")
    for j, (n2, l2, a0, b0, a1, b1, *_) in enumerate(v["tracks"]):
        if j != i and n2 == net and l2 == layer and (on(a0, b0, x0, y0, x1, y1) or on(a1, b1, x0, y0, x1, y1)): join(f"trk{i}", f"trk{j}")
members = collections.defaultdict(list)
for k in list(par): members[find(k)].append(k)
bynet = collections.defaultdict(list)
for p in pads: bynet[p[1]].append(p)
bad = 0
for net, ps in sorted(bynet.items()):
    if not net: print(f"(no net): {len(ps)} pad, left open on purpose: {', '.join(p[0] for p in ps)}"); continue
    if net == "GND":
        lone = [p[0] for p in ps if not p[7] and not any(m.startswith("via ") or (m.startswith("pad ") and next(q[7] for q in pads if q[0] == m[4:])) for m in members[find("pad " + p[0])])]
        bad += bool(lone); print(f"GND: {len(ps)} pads, " + ("each reaches a via or a through hole by a track" if not lone else "NO TRACK TO A VIA: " + ", ".join(lone))); continue
    groups = collections.defaultdict(list)
    for p in ps: groups[find("pad " + p[0])].append(p[0])
    bad += len(groups) > 1
    print(f"{net}: {len(ps)} pads " + ("joined" if len(groups) == 1 else "NOT JOINED " + str(list(groups.values()))))
print("connectivity:", "OK, every net joined" if not bad else f"{bad} nets open"); sys.exit(1 if bad else 0)
