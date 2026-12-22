"""Read the footprint drawings stored inside a board file (.epcb2) and draw or measure them. mm, origin of the footprint, y up.
fp_read.py <board.epcb2> [name filter] [out.png]   prints the box of every layer; layers: 3 silk, 13 drawing notes, 48 part body, 49 pin 1 mark, 50 solder ends, 51 leads."""
import json, math, re, sys
MM = 0.0254
def docs(path):
    out, cur = [], None
    for l in open(path, encoding="utf8").read().split("\n"):
        if not l: continue
        p = l.split("||"); h = json.loads(p[0]); b = json.loads(p[1].rstrip("|") or "{}") if len(p) > 1 else {}
        if h["type"] == "DOCHEAD": cur = (b, []); out.append(cur)
        else: cur[1].append((h, b))
    return out
def arc(p0, p1, ang):
    """points of an arc from p0 to p1 that turns by ang degrees"""
    a = math.radians(ang); dx, dy = p1[0] - p0[0], p1[1] - p0[1]
    if abs(a) < 1e-6: return [p1]
    k = 1 / math.tan(a / 2) / 2; cx, cy = p0[0] + dx / 2 - dy * k, p0[1] + dy / 2 + dx * k
    s = math.atan2(p0[1] - cy, p0[0] - cx); r = math.hypot(p0[0] - cx, p0[1] - cy); n = max(4, int(abs(ang) / 10))
    return [(cx + r * math.cos(s + a * i / n), cy + r * math.sin(s + a * i / n)) for i in range(1, n + 1)]
def path(q):
    """one polygon source (list) to points"""
    if q and isinstance(q[0], list): return [x for s in q for x in path(s)]
    if q[0] == "CIRCLE": return [[(q[1] + q[3] * math.cos(t * math.pi / 18), q[2] + q[3] * math.sin(t * math.pi / 18)) for t in range(37)]]
    if q[0] == "R":
        x, y, w, h = q[1:5]; t = math.radians(q[5] if len(q) > 5 else 0); c, s = math.cos(t), math.sin(t)
        return [[(x + u * c - v * s, y + u * s + v * c) for u, v in ((0, 0), (w, 0), (w, -h), (0, -h), (0, 0))]]
    pts, i, mode = [(q[0], q[1])], 2, "L"
    while i < len(q):
        if isinstance(q[i], str): mode = q[i]; i += 1; continue
        if mode == "L": pts.append((q[i], q[i + 1])); i += 2
        elif mode in ("ARC", "CARC"): ang = q[i]; pts += arc(pts[-1], (q[i + 1], q[i + 2]), ang); i += 3
        else: raise ValueError(q)
    return [pts]
def footprints(file):
    out = {}
    for head, items in docs(file):
        if head.get("docType") != "FOOTPRINT": continue
        name = next((b.get("title") for h, b in items if h["type"] == "META"), None); lay = {}
        for h, b in items:
            if h["type"] in ("FILL", "POLY"):
                for pts in path(b["path"]): lay.setdefault(b["layerId"], []).append(([(x * MM, y * MM) for x, y in pts], h["type"]))
            elif h["type"] == "PAD":
                p = b.get("defaultPad") or {}; w, ht = p.get("width", 0), p.get("height", 0); t = math.radians(b.get("padAngle") or 0); c, s = math.cos(t), math.sin(t)
                q = [(b["centerX"] + u * c - v * s, b["centerY"] + u * s + v * c) for u, v in ((-w/2, -ht/2), (w/2, -ht/2), (w/2, ht/2), (-w/2, ht/2), (-w/2, -ht/2))]
                lay.setdefault("pad", []).append(([(x * MM, y * MM) for x, y in q], str(b.get("num"))))
        out[name] = lay
    return out
def box(shapes): X = [p[0] for s, _ in shapes for p in s]; Y = [p[1] for s, _ in shapes for p in s]; return [round(v, 2) for v in (min(X), min(Y), max(X), max(Y))]
if __name__ == "__main__":
    F = footprints(sys.argv[1]); pat = sys.argv[2] if len(sys.argv) > 2 else "."
    sel = {k: v for k, v in F.items() if k and re.search(pat, k)}
    for k, v in sel.items(): print(k, {l: box(s) for l, s in v.items()})
    if len(sys.argv) > 3:
        from PIL import Image, ImageDraw
        S, ims = 60, []
        col = {3: "white", 13: "yellow", 48: "cyan", 49: "red", 50: "orange", 51: "magenta", 7: "gray", 12: "green"}
        for k, v in sel.items():
            b = box([s for l in v.values() for s in l]); w, h = int((b[2] - b[0] + 1) * S), int((b[3] - b[1] + 1) * S) + 20
            im = Image.new("RGB", (w, h), "#113322"); d = ImageDraw.Draw(im); T = lambda p: ((p[0] - b[0] + .5) * S, h - (p[1] - b[1] + .5) * S)
            for s, n in v.get("pad", []): d.polygon([T(p) for p in s], fill="#a07020"); d.text(T(((s[0][0] + s[2][0]) / 2 - .1, (s[0][1] + s[2][1]) / 2)), n, fill="black")
            for l in (7, 50, 51, 12, 13, 3, 48, 49):
                for s, t in v.get(l, []): d.line([T(p) for p in s], fill=col[l], width=2)
            d.line([T((-.5, 0)), T((.5, 0))], fill="lime"); d.line([T((0, -.5)), T((0, .5))], fill="lime"); d.text((4, 2), k, fill="white"); ims.append(im)
        W, H = sum(i.width for i in ims) + 10 * len(ims), max(i.height for i in ims); im = Image.new("RGB", (W, H)); x = 0
        for i in ims: im.paste(i, (x, 0)); x += i.width + 10
        im.save(sys.argv[3])
