"""Draw a board preview from its exported Gerber zip (what the fab gets, not the editor's view).

Usage: py -3.12 gerber_preview.py <gerber.zip> <out.png> [top|bottom|both] [px_per_mm]

Black solder mask, white silkscreen, bare-copper pads. "both" puts the bottom view (mirrored, as you would see it
with the board turned over left-to-right) to the right of the top view. Standard library only; headless Chrome makes the PNG.
Covers the Gerber features JLC EDA writes (C/R/O apertures, aperture macros, regions, arcs, G85 slots) and stops on anything else.
"""
import math
import pathlib
import re
import subprocess
import sys
import tempfile
import zipfile

CHROME = r"C:\Program Files\Google\Chrome\Application\chrome.exe"
MASK, UNDER, COPPER, LAMINATE, SILK, HOLE, PAGE = "#111413", "#2a302e", "#d08c60", "#a08d5c", "#f4f4f0", "#e9edf0", "#e9edf0"


def num(expr, args):
    """Evaluate an aperture-macro expression such as 0-$2 or $1x0.5 (arithmetic characters only)."""
    s = re.sub(r"\$(\d+)", lambda m: f"({args[int(m.group(1)) - 1]})", expr).replace("x", "*").replace("X", "*")
    if not re.fullmatch(r"[0-9.eE+\-*/() ]+", s):
        raise ValueError(f"macro expression {expr!r}")
    return float(eval(s, {"__builtins__": {}}))


def poly(pts):
    return "M" + "L".join(f"{x:.4f},{y:.4f}" for x, y in pts) + "Z"


def stroke(x1, y1, x2, y2, w, cap="round"):
    return f'<path d="M{x1:.4f},{y1:.4f}L{x2:.4f},{y2:.4f}" stroke="currentColor" stroke-width="{w:.4f}" stroke-linecap="{cap}" fill="none"/>'


def macro_svg(body, args):
    out = []
    for prim in body:
        f = prim.split(",")
        if f[0].startswith("0 ") or not prim.strip():
            continue
        code, v = int(f[0]), [num(e, args) for e in f[1:]]
        if v[0] == 0:
            raise ValueError("macro with exposure off")
        rot = 0
        if code == 1:
            rot = v[4] if len(v) > 4 else 0
            g = f'<circle cx="{v[2]:.4f}" cy="{v[3]:.4f}" r="{v[1] / 2:.4f}"/>'
        elif code == 20:
            rot = v[6]
            g = stroke(v[2], v[3], v[4], v[5], v[1], "butt") if (v[2], v[3]) != (v[4], v[5]) else ""
        elif code == 21:
            rot = v[5]
            g = f'<rect x="{v[3] - v[1] / 2:.4f}" y="{v[4] - v[2] / 2:.4f}" width="{v[1]:.4f}" height="{v[2]:.4f}"/>'
        elif code == 4:
            n = int(v[1])
            rot = v[2 + 2 * (n + 1)]
            g = f'<path d="{poly([(v[2 + 2 * i], v[3 + 2 * i]) for i in range(n + 1)])}"/>'
        elif code == 5:
            n, r = int(v[1]), v[4] / 2
            rot = v[5]
            g = f'<path d="{poly([(v[2] + r * math.cos(2 * math.pi * i / n), v[3] + r * math.sin(2 * math.pi * i / n)) for i in range(n)])}"/>'
        else:
            raise ValueError(f"macro primitive {code}")
        out.append(f'<g transform="rotate({rot})">{g}</g>' if rot else g)
    return "".join(out)


def aperture(kind, p, macros):
    """Return (svg at the origin, line width used when the aperture draws)."""
    if kind == "C":
        return f'<circle r="{p[0] / 2:.4f}"/>', p[0]
    if kind in "RO" and len(kind) == 1:
        rx = min(p[0], p[1]) / 2 if kind == "O" else 0
        return f'<rect x="{-p[0] / 2:.4f}" y="{-p[1] / 2:.4f}" width="{p[0]:.4f}" height="{p[1]:.4f}" rx="{rx:.4f}"/>', min(p[0], p[1])
    return macro_svg(macros[kind], p), None


def arc(x0, y0, x1, y1, i, j, cw):
    cx, cy, r = x0 + i, y0 + j, math.hypot(i, j)
    a0, a1 = math.atan2(y0 - cy, x0 - cx), math.atan2(y1 - cy, x1 - cx)
    sweep = a1 - a0
    if cw and sweep >= -1e-9:
        sweep -= 2 * math.pi
    if not cw and sweep <= 1e-9:
        sweep += 2 * math.pi
    n = max(2, int(abs(sweep) / 0.1))
    return [(cx + r * math.cos(a0 + sweep * k / n), cy + r * math.sin(a0 + sweep * k / n)) for k in range(1, n)] + [(x1, y1)]


def gerber(text):
    """Gerber layer -> (list of svg fragments, list of drawn paths as point lists)."""
    macros, ap, out, paths = {}, {}, [], []
    div, x, y, cur, mode, region, pts = 1e5, 0.0, 0.0, None, 1, False, []
    for m in re.finditer(r"%(.*?)%|([^*%]+)\*", text, re.S):
        if m.group(1) is not None:
            ext = m.group(1).replace("\n", "").replace("\r", "")
            if ext.startswith("FS"):
                div = 10.0 ** int(re.search(r"X\d(\d)", ext).group(1))
            elif ext.startswith("MO"):
                assert ext.startswith("MOMM"), ext
            elif ext.startswith("AM"):
                name, *body = ext[2:].rstrip("*").split("*")
                macros[name] = body
            elif ext.startswith("AD"):
                d, kind, par = re.match(r"ADD(\d+)([A-Za-z_][\w.]*)(?:,(.*?))?\*?$", ext).groups()
                ap[int(d)] = aperture(kind, [float(v) for v in par.split("X")] if par else [], macros)
            elif ext.startswith("LP"):
                assert ext.startswith("LPD"), "clear polarity is not handled"
            elif ext[:2] not in ("TF", "TA", "TO", "TD", "IP", "OF", "LN", "IN"):
                raise ValueError(f"gerber extended command {ext[:20]}")
            continue
        w = m.group(2).strip().replace("\n", "").replace("\r", "")
        if not w or w.startswith("G04") or w in ("M02", "M00", "G75", "G90", "G71"):
            continue
        g = re.match(r"G0*(\d+)", w)
        if g and int(g.group(1)) in (36, 37):
            if int(g.group(1)) == 36:
                region, pts = True, []
            else:
                out.append(f'<path fill-rule="evenodd" d="{"".join(poly(q) for q in pts if len(q) > 2)}"/>')
                region = False
            continue
        if g and int(g.group(1)) in (1, 2, 3):
            mode = int(g.group(1))
        sel = re.fullmatch(r"(?:G54)?D(\d+)", w)
        if sel and int(sel.group(1)) >= 10:
            cur = ap[int(sel.group(1))]
            continue
        c = {k: int(v) / div for k, v in re.findall(r"([XYIJ])([+-]?\d+)", w)}
        op = re.search(r"D0?([123])$", w)
        if not op:
            if c:
                raise ValueError(f"gerber word {w}")
            continue
        nx, ny, op = c.get("X", x), c.get("Y", y), int(op.group(1))
        if op == 1:
            seg = [(nx, ny)] if mode == 1 else arc(x, y, nx, ny, c.get("I", 0), c.get("J", 0), mode == 2)
            if region:
                pts[-1] += seg
            else:
                q = [(x, y)] + seg
                d = "M" + "L".join(f"{a:.4f},{b:.4f}" for a, b in q)
                if cur[1] is None:
                    raise ValueError("drawing with a macro aperture")
                out.append(f'<path d="{d}" stroke="currentColor" stroke-width="{cur[1]:.4f}" stroke-linecap="round" stroke-linejoin="round" fill="none"/>')
                if paths and paths[-1][-1] == (x, y):
                    paths[-1] += seg
                else:
                    paths.append(q)
        elif op == 2:
            if region:
                pts.append([(nx, ny)])
        else:
            out.append(f'<g transform="translate({nx:.4f},{ny:.4f})">{cur[0]}</g>')
        x, y = nx, ny
    return out, paths


def drill(text):
    """Excellon -> list of svg fragments (holes and G85 slots), mm with explicit decimals."""
    tools, cur, out = {}, None, []
    for ln in text.splitlines():
        ln = ln.strip()
        if m := re.fullmatch(r"T(\d+)C([\d.]+)", ln):
            tools[m.group(1)] = float(m.group(2))
        elif m := re.fullmatch(r"T(\d+)", ln):
            cur = tools.get(m.group(1), cur)
        elif m := re.fullmatch(r"X(-?[\d.]+)Y(-?[\d.]+)(?:G85X(-?[\d.]+)Y(-?[\d.]+))?", ln):
            a, b, c, d = (float(v) if v else None for v in m.groups())
            out.append(f'<circle cx="{a}" cy="{b}" r="{cur / 2}"/>' if c is None else stroke(a, b, c, d, cur))
    return out


def main(zip_path, png, side="both", scale="20"):
    z = zipfile.ZipFile(zip_path)
    txt = {n.rsplit("/", 1)[-1]: z.read(n).decode("utf8", "replace") for n in z.namelist() if n.upper().endswith((".GTL", ".GBL", ".GTS", ".GBS", ".GTO", ".GBO", ".GKO", ".DRL"))}
    layer = lambda ext: next((t for n, t in txt.items() if n.upper().endswith(ext)), "")
    _, loops = gerber(layer(".GKO"))
    xs, ys = [p[0] for q in loops for p in q], [p[1] for q in loops for p in q]
    x0, y0, w, h = min(xs), min(ys), max(xs) - min(xs), max(ys) - min(ys)
    board = "".join(poly(q) for q in loops if len(q) > 2)
    holes = "".join(f for n, t in txt.items() if n.upper().endswith(".DRL") and "VIA" not in n.upper() for f in drill(t))
    vias = "".join(f for n, t in txt.items() if n.upper().endswith(".DRL") and "VIA" in n.upper() for f in drill(t))
    s, m = float(scale), 2.0
    defs = views = ""
    sides = ["top", "bottom"] if side == "both" else [side]
    for k, sd in enumerate(sides):
        t = sd == "top"
        cu, ms, sk = ("".join(gerber(layer(e))[0]) for e in ((".GTL", ".GTS", ".GTO") if t else (".GBL", ".GBS", ".GBO")))
        defs += f'<g id="cu{k}">{cu}</g><mask id="ms{k}" maskUnits="userSpaceOnUse" x="{x0 - 5}" y="{y0 - 5}" width="{w + 10}" height="{h + 10}"><g fill="#fff" color="#fff">{ms}</g></mask><clipPath id="bd{k}"><path clip-rule="evenodd" d="{board}"/></clipPath>'
        ox = k * (w + 2 * m)
        flip = f"translate({ox + m - x0:.4f},{h + m + y0:.4f}) scale(1,-1)" if t else f"translate({ox + m + x0 + w:.4f},{h + m + y0:.4f}) scale(-1,-1)"
        views += (f'<g transform="{flip}"><path fill-rule="evenodd" d="{board}" fill="{MASK}"/><g clip-path="url(#bd{k})">'
                  f'<use href="#cu{k}" fill="{UNDER}" color="{UNDER}"/><g fill="{MASK}" color="{MASK}" opacity="0.75">{vias}</g>'
                  f'<g fill="{SILK}" color="{SILK}">{sk}</g>'
                  f'<g mask="url(#ms{k})"><path d="{board}" fill="{LAMINATE}"/><use href="#cu{k}" fill="{COPPER}" color="{COPPER}"/></g>'
                  f'<g fill="{HOLE}" color="{HOLE}">{holes}</g></g></g>')
    W, H = (w + 2 * m) * len(sides), h + 2 * m
    pw, ph = round(W * s), round(H * s)
    svg = f'<svg xmlns="http://www.w3.org/2000/svg" width="{pw}" height="{ph}" viewBox="0 0 {W} {H}"><rect width="100%" height="100%" fill="{PAGE}"/><defs>{defs}</defs>{views}</svg>'
    with tempfile.TemporaryDirectory() as td:
        f = pathlib.Path(td) / "b.html"
        f.write_text(f'<!doctype html><body style="margin:0">{svg}</body>', encoding="utf8")
        out = pathlib.Path(png).resolve()
        out.unlink(missing_ok=True)
        subprocess.run([CHROME, "--headless", "--disable-gpu", "--hide-scrollbars", f"--screenshot={out}", f"--window-size={pw},{ph}", f.as_uri()], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=180, check=False)
    if not out.exists():
        sys.exit("Chrome made no PNG")
    print(f"{out} {pw}x{ph}px, board {w:.2f} x {h:.2f} mm, {holes.count('<')} holes/slots, {vias.count('<')} vias")


if __name__ == "__main__":
    main(*sys.argv[1:])
