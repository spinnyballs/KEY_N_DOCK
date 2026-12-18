"""Joined boards for one order: two finished boards side by side in one PCB, held by tabs with stamp holes (mouse bites).

Usage: py -3.12 -X utf8 mk_pair.py "<JLC EDA project folder>"      with the project CLOSED in JLC EDA; then pair.js (pours, DRC, files); make_pairs.sh runs all of it
Writes pcb/pair_chips.epcb2 (STM32 + nRF board, 4 layers) and pcb/pair_ir.epcb2 (Key + Dock IR board, 2 layers) from the finished
single boards. Both PCBs must exist in the project already. Nothing on the single boards changes; run this again after changing one.

Each half keeps its copper, holes and print exactly. Nets and part names get a prefix (S_ N_ K_ D_), because both halves have a C1
and a GND of their own; the print on the board still shows the plain names. Stamp holes follow JLC's page 邮票孔拼板制作规范
(2026-09-30): 5 to 8 holes of 0.60 mm, 0.35-0.4 mm between hole edges, centred on the board edge, 2 mm gap, at least two groups.
"""
import json
import math
import pathlib
import secrets
import sys

MM = 1 / .0254
GAP, HOLE, PITCH, N, HALF = 2.0, .6, 1.0, 5, 3.25     # HALF: from the middle of a tab to where the slot's round end starts
PAIRS = {   # new PCB: base file, then (file, prefix, shift in mm); joint axis, the two board edges, tab positions along the joint
    "pair_chips": dict(parts=[("u1_pcb", "S_", (0, 0)), ("u2_pcb", "N_", (21 + GAP, 0))], base="u2_pcb", axis="x", edges=(21, 21 + GAP), tabs=(5.5, 45.5), inner=("u1_pcb", (15, 16)), rules="u1_pcb",
                       vias=[("N_GND", 27.7, 13.5), ("N_GND", 27.7, 22.9)]),     # the lower tab cuts the thin neck that fed the ground area under J1
    "pair_ir": dict(parts=[("irk_pcb", "K_", (0, 0)), ("ird_pcb", "D_", (0, 26 + GAP))], base="irk_pcb", axis="y", edges=(26, 26 + GAP), tabs=(9, 31), inner=None, rules=None, vias=[]),
}
COPY = {"PAD_NET", "COMPONENT", "ATTR", "POLY", "LINE", "VIA", "POUR", "REGION", "STRING", "PAD", "FILL", "ARC", "NET", "RULE_SELECTOR"}
DROP = {"DOCHEAD", "META", "POURED"}                  # POURED = calculated copper fill, the editor makes it again
proj = pathlib.Path(sys.argv[1])


def read(name):
    """[(docType, uuid, [(head, body)])], deleted records left out."""
    docs = []
    for line in (proj / f"pcb/{name}.epcb2").read_text("utf8").splitlines():
        a, _, b = line.partition("||"); h, b = json.loads(a), b.rstrip()
        b = json.loads(b[:-1] if b.endswith("|") else b) if len(b) > 1 else None
        if h["type"] == "DOCHEAD": docs.append((b["docType"], b["uuid"], []))
        if b is not None: docs[-1][2].append((h, b))
    return docs


def path(p, dx, dy):
    """Shift a path: numbers and the commands L, ARC (angle x y), CARC, C, R (x y w h ...), CIRCLE (x y r)."""
    if p and isinstance(p[0], list): return [path(q, dx, dy) for q in p]
    out, i, mode = [], 0, "L"
    while i < len(p):
        v = p[i]
        if isinstance(v, str):
            mode = v; out.append(v); i += 1
            if v in ("ARC", "CARC"): out.append(p[i]); i += 1
            elif v in ("R", "CIRCLE"): out += [p[i] + dx, p[i + 1] + dy, *p[i + 2:]]; break
            elif v not in ("L", "C"): raise SystemExit(f"unknown path command {v}")
            continue
        out += [v + dx, p[i + 1] + dy]; i += 2
        if mode in ("ARC", "CARC") and i < len(p) and not isinstance(p[i], str): out.append(p[i]); i += 1
    return out


def joined(a, b, axis, e, tabs):
    """Outer outline of both boards with the tabs, and the closed slot between the tabs. a, b = outlines (list of points, mm)."""
    k = 0 if axis == "x" else 1; sw = (lambda s, t: (s, t)) if k == 0 else (lambda s, t: (t, s))   # s across the joint, t along it
    def ring(p, at):
        p = p[:-1] if p[0] == p[-1] else p
        if sum(x0 * y1 - x1 * y0 for (x0, y0), (x1, y1) in zip(p, p[1:] + p[:1])) < 0: p = p[::-1]       # counter-clockwise
        i = next(i for i in range(len(p)) if abs(p[i][k] - at) < 1e-3 and abs(p[(i + 1) % len(p)][k] - at) < 1e-3)
        return p[i + 1:] + p[:i + 1]                                  # starts after the joint edge, ends where the joint edge starts
    A, B = ring(a, e[0]), ring(b, e[1]); m, r = sum(e) / 2, (e[1] - e[0]) / 2
    def bow(t, way, up):                                              # round slot end at t, bulging towards `way`, from one board to the other
        q = [(m - r * math.cos(i * math.pi / 12), t + way * r * math.sin(i * math.pi / 12)) for i in range(13)]
        return [sw(*x) for x in (q if up else q[::-1])]
    d = 1 if A[-1][1 - k] < A[0][1 - k] else -1                       # the joint edge of board a runs towards +t or -t
    first, last = (tabs[0], tabs[-1]) if d > 0 else (tabs[-1], tabs[0])
    outer = A + bow(first - d * HALF, d, True) + B + bow(last + d * HALF, -d, False)
    slots = [bow(t1 - HALF, 1, True) + bow(t0 + HALF, -1, False) for t0, t1 in zip(tabs, tabs[1:])]
    return [p + p[:1] for p in [outer] + slots]


def build(name, c):
    src = {f: read(f) for f, _, _ in c["parts"]}; lib, seen = [], set()
    for docs in src.values():
        for t, u, r in docs:
            if t != "PCB" and u not in seen: seen.add(u); lib.append(r)
    pcb = {f: next(r for t, _, r in d if t == "PCB") for f, d in src.items()}
    old = next(r for t, _, r in read(name) if t == "PCB"); head, meta = old[0], next(x for x in old if x[0]["type"] == "META")
    body = [x for x in pcb[c["base"]] if x[0]["type"] not in COPY | DROP]       # layers, stack-up and rules of the base board
    outlines, used = [], set()
    add = lambda t, b, i=None: body.append(({"type": t, "id": i or secrets.token_hex(8)}, b))
    for f, pre, (mx, my) in c["parts"]:
        dx, dy = mx * MM, my * MM; net = lambda n: pre + n if n else n
        for h, b in pcb[f]:
            t = h["type"]
            if t not in COPY: continue
            h, b = dict(h), json.loads(json.dumps(b)); i = h["id"]
            if t in ("NET", "RULE_SELECTOR"):
                q = json.loads(i)
                if t == "NET": q[1] = net(q[1])
                elif q[1][0] == "NET": q[1][1] = net(q[1][1])
                else: raise SystemExit(f"rule selector {i}")
                i = json.dumps(q, separators=(",", ":"), ensure_ascii=False)
                if i in used: continue
            for key in ("netName", "padNet"):
                if key in b: b[key] = net(b[key])
            if b.get("differentialName"): b["differentialName"] = pre + b["differentialName"]
            for key, d in (("x", dx), ("y", dy), ("startX", dx), ("endX", dx), ("startY", dy), ("endY", dy), ("centerX", dx), ("centerY", dy)):
                if isinstance(b.get(key), (int, float)): b[key] += d
            if "path" in b: b["path"] = path(b["path"], dx, dy)
            if t == "POLY" and b["layerId"] == 11:
                p = b["path"]; assert p[2] == "L" and not any(isinstance(v, str) for v in p[3:]), "outline with arcs"
                v = p[:2] + p[3:]; outlines.append([(x / MM, y / MM) for x, y in zip(v[::2], v[1::2])]); continue
            if t == "COMPONENT" and b["attrs"].get("Unique ID"): b["attrs"]["Unique ID"] = pre + b["attrs"]["Unique ID"]
            if t == "PAD" and b.get("num"): b["num"] = pre + b["num"]
            if t == "POUR": b["name"] = pre + b["name"]
            if t == "ATTR" and b["key"] == "Designator":              # real name with prefix, print without it
                if b["valueVisible"]:
                    add("STRING", {"partitionId": "", "groupId": 0, "layerId": b["layerId"], "x": b["x"], "y": b["y"], "text": b["value"], **{q: b[q] for q in ("fontFamily", "fontSize", "strokeWidth", "bold", "italic", "origin", "angle", "reverse", "expansion", "mirror")}, "locked": False, "zIndex": -1, "specialColor": None})
                b["value"], b["valueVisible"] = pre + b["value"], False
            assert i not in used, f"{i} twice"
            used.add(i); h["id"] = i; body.append((h, b))
            if t == "POUR" and c["inner"] and f == c["inner"][0] and b["layerId"] == 1:      # ground on the inner layers of the 2-layer board too, for even copper
                for n, lay in enumerate(c["inner"][1], 1): add("POUR", {**json.loads(json.dumps(b)), "layerId": lay, "name": f"{pre}GND_IN{n}"})
    if c["rules"]:                                    # the 2-layer half keeps its own, wider clearances
        pre = next(q for f, q, _ in c["parts"] if f == c["rules"]); ctx = next(b for h, b in pcb[c["rules"]] if h.get("id") == '["RULE","SAFE","copperThickness1oz"]')
        body.append(({"type": "RULE", "id": '["RULE","SAFE","half_%s"]' % pre}, {**ctx, "ruleState": "NORMAL"}))
        for n in sorted(json.loads(i)[1] for i in used if i.startswith('["NET","' + pre)):
            body.append(({"type": "RULE_SELECTOR", "id": json.dumps(["RULE_SELECTOR", ["NET", n]], separators=(",", ":"))}, {"ruleOrder": 4, "ruleKeyValue": {"SAFE": f"half_{pre}"}, "copperValue": {}, "innerPlaneValue": {}, "parent": None}))
    for n, x, y in c["vias"]:
        add("VIA", {"partitionId": "", "groupId": 0, "netName": n, "ruleName": "", "centerX": x * MM, "centerY": y * MM, "holeDiameter": 11.811, "viaDiameter": 23.622, "viaType": "NORMAL", "topSolderExpansion": None, "bottomSolderExpansion": None, "locked": False, "unusedInnerLayers": [], "propagationDelay": 0})
    flat = lambda p: [v * MM for q in p[:1] for v in q] + ["L"] + [v * MM for q in p[1:] for v in q]
    for p in joined(*outlines, c["axis"], c["edges"], c["tabs"]):
        add("POLY", {"partitionId": "", "groupId": 0, "netName": "", "layerId": 11, "width": 10, "path": flat(p), "locked": False, "zIndex": -1, "specialColor": None, "polyType": "NORMAL"})
    k = c["axis"] == "x"; n = 0; w = (N - 1) / 2 * PITCH + HOLE / 2 + .25
    like = next(b for h, b in pcb["irk_pcb"] if h["type"] == "PAD") if "irk_pcb" in pcb else next(b for t, _, r in read("irk_pcb") if t == "PCB" for h, b in r if h["type"] == "PAD")
    for t in c["tabs"]:
        for s in c["edges"]:
            for j in range(N):
                n += 1; u = t + (j - (N - 1) / 2) * PITCH; x, y = (s, u) if k else (u, s); D = HOLE * MM
                add("PAD", {**json.loads(json.dumps(like)), "num": f"MB{n}", "centerX": x * MM, "centerY": y * MM, "hole": {**like["hole"], "width": D, "height": D}, "defaultPad": {**like["defaultPad"], "width": D, "height": D}})
        a, b = c["edges"][0] - .55, c["edges"][1] + .55                  # no fill near the stamp holes
        q = [(a, t - w), (b, t - w), (b, t + w), (a, t + w), (a, t - w)]
        add("REGION", {"partitionId": "", "groupId": 0, "layerId": 12, "width": .2, "prohibitType": ["COPPER", "FILL"], "path": [flat([p if k else p[::-1] for p in q])], "locked": False, "name": f"TAB{t:g}", "regionType": "PROHIBIT"})
    lines, tick = [], 1
    for r in lib: lines += [json.dumps(h, ensure_ascii=False, separators=(",", ":")) + "||" + json.dumps(b, ensure_ascii=False, separators=(",", ":")) + "|" for h, b in r]
    meta[1]["title"] = name
    for h, b in [head, meta] + body:
        tick += 1; h = {"type": h["type"], "ticket": tick, **({"id": h["id"]} if "id" in h else {})}
        if h["type"] == "DOCHEAD": h["ticket"] = len(body) + 10
        lines.append(json.dumps(h, ensure_ascii=False, separators=(",", ":")) + "||" + json.dumps(b, ensure_ascii=False, separators=(",", ":")) + "|")
    (proj / f"pcb/{name}.epcb2").write_text("\n".join(lines)[:-1], "utf8", newline="")      # the last record has no closing |
    print(name, len(body), "records,", n, "stamp holes,", len(lib), "library parts")


for name, c in PAIRS.items(): build(name, c)
