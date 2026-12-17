"""Compare a joined board with its two single boards, from the exported order files only.

Usage: py -3.12 -X utf8 pair_check.py <exports folder> <pair_chips|pair_ir> [folder for difference pictures]
Every Gerber layer is drawn for the joined board and for the two single boards at their places; the two drawings must be the same except
next to the break-off tabs. Holes, BOM and placement are compared as numbers. Exit code 1 on any difference.
"""
import csv
import pathlib
import re
import subprocess
import sys
import tempfile
import zipfile

from PIL import Image

from gerber_preview import CHROME, drill, gerber

PAIR = {"pair_chips": dict(size=(44, 51), parts=[("u1", "u1_stm32l431_breakout", "S_", 0, 0), ("u2", "u2_mdbt50q_breakout", "N_", 23, 0)], tabs=[(19.4, 2.2, 24.7, 8.8), (19.4, 42.2, 24.7, 48.8)], vias=[(27.7, 13.5), (27.7, 22.9)]),
        "pair_ir": dict(size=(40, 54), parts=[("ir_key", "ir_key_module", "K_", 0, 0), ("ir_dock", "ir_dock_module", "D_", 0, 28)], tabs=[(5.7, 25.2, 12.3, 28.8), (27.7, 25.2, 34.3, 28.8)], vias=[])}
ex, name = pathlib.Path(sys.argv[1]), sys.argv[2]; c = PAIR[name]; W, H = c["size"]; S = 40; bad = []
pics = pathlib.Path(sys.argv[3]) if len(sys.argv) > 3 and sys.argv[3] else None


def layers(f):
    z = zipfile.ZipFile(f); return {n.rsplit("/", 1)[-1]: z.read(n).decode("utf8", "replace") for n in z.namelist()}


def say(what, ok, detail=""):
    print(("ok    " if ok else "DIFF  ") + what + (f"  {detail}" if detail else ""), flush=True)
    if not ok: bad.append(what)


def rows(f):
    b = open(f, "rb").read(); return list(csv.DictReader(b.decode("utf-16" if b[:2] in (b"\xff\xfe", b"\xfe\xff") else "utf-8-sig").splitlines(), delimiter="\t"))


joined = layers(ex / name / f"{name}_gerber.zip"); single = [(layers(ex / d / f"{n}_gerber.zip"), dx, dy) for d, n, _, dx, dy in c["parts"]]
for layer in sorted(n for n in joined if re.search(r"\.(GTL|GBL|GTS|GBS|GTO|GBO|GTP|GBP|G\d+)$", n, re.I)):
    a = "".join(gerber(joined[layer])[0]); b = ""; only = []
    for s, dx, dy in single:
        if layer in s: b += f'<g transform="translate({dx},{dy})">{"".join(gerber(s[layer])[0])}</g>'
        else: only.append((dx, dy))
    g = lambda x, st="": f'<g transform="translate(0,{H}) scale(1,-1)" fill="#fff" color="#fff" style="{st}">{x}</g>'
    with tempfile.TemporaryDirectory() as t:
        out = []
        for k, body in (("a", g(a)), ("b", g(b))):       # two drawings, compared below
            h = pathlib.Path(t) / f"{k}.html"; p = pathlib.Path(t) / f"{k}.png"
            h.write_text(f'<body style="margin:0;background:#000"><svg width="{W * S}" height="{H * S}" viewBox="0 0 {W} {H}" style="display:block">{body}</svg>', "utf8")
            subprocess.run([CHROME, "--headless=new", "--disable-gpu", "--hide-scrollbars", f"--window-size={W * S},{H * S}", f"--user-data-dir={t}/prof", f"--screenshot={p}", h.as_uri()], check=True, capture_output=True)
            out.append(Image.open(p).convert("L").point(lambda v: 255 if v > 127 else 0))
    from PIL import ImageChops, ImageFilter
    d = ImageChops.difference(*out).filter(ImageFilter.MinFilter(3))                       # ignore one-pixel (0.025 mm) edges
    for x0, y0, x1, y1 in c["tabs"]: d.paste(0, (int(x0 * S), int((H - y1) * S), int(x1 * S), int((H - y0) * S)))
    for x, y in c["vias"]: d.paste(0, (int((x - .8) * S), int((H - y - .8) * S), int((x + .8) * S), int((H - y + .8) * S)))
    for dx, dy in only: d.paste(0, (int(dx * S), 0, int((dx + 21) * S), H * S))            # this half has no such layer on its own
    n = d.histogram()[255]; area = n / S / S
    say(f"{layer}", area < .02, f"{area:.3f} mm2 different" + (f", {d.getbbox()}" if n else "") + (", inner ground added to the 2-layer half" if only else ""))
    if pics and n: d.save(pics / f"{name}_{layer}.png")


def holes(txt, dx=0, dy=0):
    out = []
    for n, t in txt.items():
        if n.upper().endswith(".DRL"):
            for f in drill(t):
                kind = "NPTH" if "NPTH" in n.upper() else "VIA" if "VIA" in n.upper() else "PTH"
                v = [float(x) for x in re.findall(r"-?\d+\.?\d*(?:e-\d+)?", re.sub(r"stroke-linecap.*", "", f))]
                out.append((kind, *[round(x + (dx if i % 2 == 0 else dy) if i < len(v) - 1 else x, 2) for i, x in enumerate(v)]))
    return sorted(out)


a, b = holes(joined), sorted(h for s, dx, dy in single for h in holes(s, dx, dy))
extra = list(a); miss = []
for h in b:
    m = next((e for e in extra if e[0] == h[0] and len(e) == len(h) and all(abs(p - q) < .02 for p, q in zip(e[1:], h[1:]))), None)
    if m: extra.remove(m)
    else: miss.append(h)
stamp = [h for h in extra if h[0] == "NPTH" and abs(h[-1] - .3) < .011]; gnd = [h for h in extra if h[1:3] in c["vias"]]    # JLC EDA lists every via in two drill files
say(f"{len(b)} holes of the single boards", not miss, str(miss[:5]) if miss else "")
say(f"{len(stamp)} stamp holes and {len(gnd) // 2} ground vias added, nothing else", len(stamp) == 20 and len(gnd) == 2 * len(c["vias"]) and len(extra) == len(stamp) + len(gnd), str([h for h in extra if h not in stamp + gnd][:5] or ""))

parts = lambda f, pre="": {pre + d: r["Supplier Part"] for r in rows(f) for d in r["Designator"].split(",")}
want = {k: v for d, n, pre, _, _ in c["parts"] for k, v in parts(ex / d / f"{n}_bom.csv", pre).items()}; got = parts(ex / name / f"{name}_bom.csv")
say(f"BOM: {len(want)} parts, all with an LCSC number", want == got and all(re.fullmatch(r"C\d+", v) for v in got.values()), "" if want == got else str(set(want.items()) ^ set(got.items())))
mm = lambda v: float(v.replace("mm", "")); pos = lambda f, pre="", dx=0, dy=0: {pre + r["Designator"]: (round(mm(r["Mid X"]) + dx, 2), round(mm(r["Mid Y"]) + dy, 2), r["Layer"], float(r["Rotation"]) % 360) for r in rows(f)}
want = {k: v for d, n, pre, dx, dy in c["parts"] for k, v in pos(ex / d / f"{n}_cpl.csv", pre, dx, dy).items()}; got = pos(ex / name / f"{name}_cpl.csv")
off = [k for k in want if k not in got or any(abs(p - q) > .011 for p, q in zip(want[k][:2], got[k][:2])) or want[k][2:] != got[k][2:]]
say(f"placement: {len(want)} positions", not off and len(want) == len(got), str([(k, want[k], got.get(k)) for k in off[:5]] or ""))
print("SAME AS THE SINGLE BOARDS" if not bad else f"{len(bad)} DIFFERENCES"); sys.exit(bool(bad))
