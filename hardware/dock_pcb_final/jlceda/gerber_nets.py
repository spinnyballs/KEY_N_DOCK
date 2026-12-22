"""Are all pads of a net joined, and no two nets? Read from the exported Gerber zip only, not from the editor's rule check.
gerber_nets.py <gerber.zip> <copper.json from copper_dump.js> <spec.json> [px per mm]
Every copper layer is drawn as black and white pixels, touching copper gets one number, and drilled plated holes join the layers. Then every pad is looked up by position.
Also checks that every pad carries the net the spec asks for."""
import json, pathlib, re, subprocess, sys, tempfile, zipfile
import numpy as np
from PIL import Image
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "dev_board_mod" / "jlceda")); import gerber_preview as gp
Image.MAX_IMAGE_PIXELS = None; Z = zipfile.ZipFile(sys.argv[1]); PX = int(sys.argv[4]) if len(sys.argv) > 4 else 50
txt = {n.rsplit("/", 1)[-1]: Z.read(n).decode("utf8", "replace") for n in Z.namelist()}; pick = lambda e: next((t for n, t in txt.items() if n.upper().endswith(e)), None)
t = open(sys.argv[2], encoding="utf8").read(); cu = json.loads(t[t.index("{"):t.rindex("}") + 1]); cu = cu.get("value", cu); spec = json.loads(open(sys.argv[3], encoding="utf8").read())
_, loops = gp.gerber(pick(".GKO")); xs, ys = [p[0] for q in loops for p in q], [p[1] for q in loops for p in q]; x0, y0, W, H = min(xs), min(ys), max(xs) - min(xs), max(ys) - min(ys); w, h = round(W * PX), round(H * PX)
def raster(frags):
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d); (d / "a.html").write_text(f'<body style="margin:0;background:#fff"><svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {W} {H}" shape-rendering="crispEdges"><g transform="translate({-x0},{H + y0}) scale(1,-1)" fill="#000" color="#000">{"".join(frags)}</g></svg>', "utf8")
        subprocess.run([gp.CHROME, "--headless=new", "--disable-gpu", "--force-device-scale-factor=1", f"--user-data-dir={d / 'p'}", f"--window-size={w},{h}", f"--screenshot={d / 'a.png'}", (d / "a.html").as_uri()], check=True, capture_output=True)
        return np.asarray(Image.open(d / "a.png").convert("L")).copy() < 128
par = []
def find(a):
    while par[a] != a: par[a] = par[par[a]]; a = par[a]
    return a
def label(m):
    L = np.zeros(m.shape, np.int32) - 1; prev = []
    for y in range(m.shape[0]):
        d = np.flatnonzero(np.diff(np.concatenate(([0], m[y].view(np.int8), [0])))); runs = []; j = 0
        for a, b in zip(d[::2], d[1::2]):
            me = len(par); par.append(me)
            while j < len(prev) and prev[j][1] <= a: j += 1
            k = j
            while k < len(prev) and prev[k][0] < b: par[find(prev[k][2])] = find(me); k += 1
            runs.append((a, b, me)); L[y, a:b] = me
        prev = runs
    return L
exts = [(1, ".GTL"), (15, ".G1"), (16, ".G2"), (2, ".GBL")]; layers = {}
for i, e in exts:
    g = pick(e)
    if g: layers[i] = label(raster(gp.gerber(g)[0]))
print("copper layers in the Gerber:", list(layers))
at = lambda x, y: (min(h - 1, max(0, int((H - (y - y0)) * PX))), min(w - 1, max(0, int((x - x0) * PX))))
def ring(L, x, y, r):
    """copper around a drilled hole: the hole itself may be open in the drawing"""
    return {int(L[at(x + r * np.cos(a), y + r * np.sin(a))]) for a in np.linspace(0, 6.2832, 16, endpoint=False)} - {-1}
holes = {}
for name, d in txt.items():
    if not name.upper().endswith(".DRL") or "NPTH" in name.upper(): continue
    for f in gp.drill(d):
        m = re.match(r'<circle cx="([-\d.]+)" cy="([-\d.]+)" r="([-\d.]+)"', f)
        if m: x, y, r = map(float, m.groups())
        else: q = [float(v) for v in re.findall(r"[-\d.]+", f.split('"')[1])]; x, y, r = (q[0] + q[2]) / 2, (q[1] + q[3]) / 2, float(re.search(r'width="([\d.]+)', f).group(1)) / 2
        got = [v for L in layers.values() for v in ring(L, x, y, r + .04)]; holes[round(x, 2), round(y, 2)] = r
        for v in got[1:]: par[find(v)] = find(got[0])
print(len(holes), "plated holes")
want = {f"{p['des']}.{k}": v or "" for p in spec["parts"] for k, v in p.get("nets", {}).items()}; have = {}; nets = {}; off = []
for name, net, layer, x, y, sh, rot, hole in cu["pads"]:
    have.setdefault(name, set()).add(net or ""); L = [layer] if layer in (1, 2) else [1, 2]; ids = {int(layers[l][at(x, y)]) for l in L} - {-1}
    if not ids: ids = {v for l in L for v in ring(layers[l], x, y, (min(v for v in sh[1:3] if isinstance(v, (int, float))) / 2 - .03) if sh[0] != "POLYGON" else .1)}
    if not ids: off.append(name); continue
    nets.setdefault(net or f"(open) {name}", {}).setdefault(find(ids.pop()), []).append(name)
bad = [f"{k}: {have.get(k)} instead of {v}" for k, v in want.items() if have.get(k) != {v}]; print(f"pad nets against the spec: {len(want)} pads, {len(bad)} wrong", bad[:10])
opened = {k: list(v.values()) for k, v in nets.items() if len(v) > 1}; owner = {}; short = []
for k, v in nets.items():
    for i in v:
        if i in owner and owner[i] != k: short.append((owner[i], k))
        owner[i] = k
print(f"{sum(not k.startswith('(open)') for k in nets)} nets; not joined: {len(opened)}; touching another net: {len(short)}; pads without copper: {off}")
for k, v in opened.items(): print("  open", k, [g[:6] for g in v])
for s in short[:20]: print("  short", s)
sys.exit(1 if bad or opened or short or off else 0)
