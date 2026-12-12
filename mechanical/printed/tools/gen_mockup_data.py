#!/usr/bin/env python3
"""Generate OpenSCAD data files for the printed PCB mock-ups.

Reads the real board files, so a re-run picks up layout changes:
  * Rev A dev board:   hardware/dev_board/key_n_dock_dev.kicad_pcb
  * Modular carrier:   hardware/dev_board_mod/jlceda/spec/carrier_outline.json
                       + exports/carrier/carrier_100x100_cpl.csv (EasyEDA CPL)
  * U1 / U2 breakouts: exports/u1|u2/*_cpl.csv (21 x 51 mm boards)

Each output (scad/data/<board>.scad) holds, in board coordinates with the
origin at the board's bottom-left corner and Y up (EasyEDA convention):
  <b>_size     = [w, h]
  <b>_outline  = polygon points of the outer edge
  <b>_cutouts  = list of closed polygons cut out of the board (seam slots)
  <b>_holes    = [[x, y, d], ...] drilled holes (mounting, mouse bites, THT)
  <b>_parts    = [["REF", x0, y0, x1, y1, height, side], ...]
                 side = 1 top (F.Cu), -1 bottom (B.Cu)

Part heights come from HEIGHTS below (datasheet nominal or a safe estimate);
part footprints from the pad + courtyard extents in the KiCad library.

Usage: python3 gen_mockup_data.py   (run from anywhere)
"""
import csv, io, json, math, re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
HW = ROOT / "hardware"
OUT = Path(__file__).resolve().parents[1] / "scad" / "data"
LIB = HW / "dev_board" / "lib" / "knd_lcsc.pretty"

# Height above the board surface (mm), first regex match wins.
HEIGHTS = [
    (r"^R0603|^C0603", 0.55),
    (r"^C0805", 0.9),
    (r"^LED-SMD_L1\.6", 0.7),
    (r"^LED-SMD_L3\.2-W1\.6", 1.6),            # D1 XYC-IR26C side-looking IR LED
    (r"VEMT2023SLX01", 1.8),                    # Q1 side-looking phototransistor
    (r"^LED-SMD_L2\.3", 2.8),                   # D101 VSMY2940 / Q101 VEMT2020 (top view, dome)
    (r"^SOT-23|^AO3401A", 1.15),
    (r"^SC-70", 1.0),
    (r"^DFN|^UDFN|^UQFN|^WSON", 0.8),
    (r"^LQFP", 1.6),
    (r"^LQFN", 0.9),
    (r"^SOIC", 1.8),
    (r"^OSC|^CRYSTAL", 0.9),
    (r"^IND", 1.2),
    (r"^SW-SMD.*H1\.5", 1.5),
    (r"^USB-C", 3.3),
    (r"^TF-SMD", 1.9),
    (r"^BAT-TH_CR2032", 5.4),
    (r"^JST_PH|CONN-TH_B2B-PH", 6.0),
    (r"^TestPoint", 4.0),                       # PTH test loop/post, varies by part
    (r"^MDBT50Q", 2.2),
    (r"^OLED_FPC", 0.0),                        # bare pad strip, nothing fitted
    (r"^PinHeader|^HDR-TH_.*-M", 8.5),          # 2.5 plastic + 6 mm pins
    (r"^HDR-TH_.*-F", 8.5),                     # 8.5 mm female socket
    (r"^MountingHole|^MouseBite", 0.0),
]

def height_for(fp):
    for pat, h in HEIGHTS:
        if re.search(pat, fp):
            return h
    raise SystemExit(f"no height for footprint {fp}")

# ---------------------------------------------------------------- s-expressions
def parse_sexpr(text):
    tok = re.compile(r'\(|\)|"(?:\\.|[^"\\])*"|[^\s()]+')
    stack, cur = [], []
    for m in tok.finditer(text):
        t = m.group(0)
        if t == "(":
            stack.append(cur); cur = []
        elif t == ")":
            done = cur; cur = stack.pop(); cur.append(done)
        else:
            cur.append(t[1:-1] if t.startswith('"') else t)
    return cur[0]

def kids(node, name):
    return [n for n in node if isinstance(n, list) and n and n[0] == name]

def kid(node, name):
    k = kids(node, name)
    return k[0] if k else None

def fnum(x):
    return float(x)

# ---------------------------------------------------------------- footprint extents
def fp_local_extent(fp):
    """Bounding box of pads + courtyard in footprint-local coords (KiCad, y down)."""
    xs, ys = [], []
    for pad in kids(fp, "pad"):
        at, size = kid(pad, "at"), kid(pad, "size")
        if not at or not size:
            continue
        px, py = fnum(at[1]), fnum(at[2])
        pr = fnum(at[3]) if len(at) > 3 else 0.0
        w, h = fnum(size[1]), fnum(size[2])
        if round(pr) % 180 == 90:
            w, h = h, w
        xs += [px - w / 2, px + w / 2]; ys += [py - h / 2, py + h / 2]
    for kind in ("fp_line", "fp_rect", "fp_circle", "fp_arc", "fp_poly"):
        for g in kids(fp, kind):
            lay = kid(g, "layer")
            if not lay or "CrtYd" not in lay[1]:
                continue
            for key in ("start", "end", "mid", "center"):
                p = kid(g, key)
                if p:
                    xs.append(fnum(p[1])); ys.append(fnum(p[2]))
            pts = kid(g, "pts")
            if pts:
                for xy in kids(pts, "xy"):
                    xs.append(fnum(xy[1])); ys.append(fnum(xy[2]))
    if not xs:
        return None
    return min(xs), min(ys), max(xs), max(ys)

def fp_drills(fp):
    out = []
    for pad in kids(fp, "pad"):
        dr, at = kid(pad, "drill"), kid(pad, "at")
        if dr and at:
            d = [x for x in dr[1:] if not isinstance(x, list) and x != "oval"]
            if d:
                out.append((fnum(at[1]), fnum(at[2]), fnum(d[0])))
    return out

def rot_pt(u, v, deg):
    """KiCad local (u right, v down) rotated by deg (KiCad, CCW on screen)."""
    a = math.radians(deg)
    return (u * math.cos(a) + v * math.sin(a), -u * math.sin(a) + v * math.cos(a))

_lib_cache = {}
def lib_extent(name):
    if name not in _lib_cache:
        f = LIB / f"{name}.kicad_mod"
        _lib_cache[name] = fp_local_extent(parse_sexpr(f.read_text())) if f.exists() else None
    return _lib_cache[name]

def header_extent(name):
    m = re.match(r"HDR-TH_(\d+)P-P2\.54", name)
    n = int(m.group(1))
    if "-R2-" in name:          # 2 x (n/2) header
        return (-1.27, -1.27, (n // 2 - 1) * 2.54 + 1.27, 2.54 + 1.27), n // 2
    # EasyEDA headers are centred on the footprint origin
    L = n * 2.54
    return (-L / 2, -1.27, L / 2, 1.27), n

# ---------------------------------------------------------------- Rev A (KiCad)
def chain_loops(segs):
    """segs: list of point lists (lines/arcs as polylines). Returns closed loops."""
    segs = [list(s) for s in segs]
    loops = []
    key = lambda p: (round(p[0], 3), round(p[1], 3))
    while segs:
        loop = segs.pop(0)
        changed = True
        while changed and key(loop[0]) != key(loop[-1]):
            changed = False
            for i, s in enumerate(segs):
                if key(s[0]) == key(loop[-1]):
                    loop += s[1:]; segs.pop(i); changed = True; break
                if key(s[-1]) == key(loop[-1]):
                    loop += s[::-1][1:]; segs.pop(i); changed = True; break
        loops.append(loop[:-1] if key(loop[0]) == key(loop[-1]) else loop)
    return loops

def arc_pts(s, m, e, n=12):
    (x1, y1), (x2, y2), (x3, y3) = s, m, e
    d = 2 * (x1 * (y2 - y3) + x2 * (y3 - y1) + x3 * (y1 - y2))
    ux = ((x1**2 + y1**2) * (y2 - y3) + (x2**2 + y2**2) * (y3 - y1) + (x3**2 + y3**2) * (y1 - y2)) / d
    uy = ((x1**2 + y1**2) * (x3 - x2) + (x2**2 + y2**2) * (x1 - x3) + (x3**2 + y3**2) * (x2 - x1)) / d
    r = math.hypot(x1 - ux, y1 - uy)
    a1, a2, a3 = (math.atan2(p[1] - uy, p[0] - ux) for p in (s, m, e))
    def norm(a): return (a - a1) % (2 * math.pi)
    sweep = norm(a3)
    if norm(a2) > sweep:
        sweep -= 2 * math.pi
    return [(ux + r * math.cos(a1 + sweep * i / n), uy + r * math.sin(a1 + sweep * i / n)) for i in range(n + 1)]

def kicad_board(pcb_path):
    root = parse_sexpr(Path(pcb_path).read_text())
    segs = []
    for g in root:
        if not isinstance(g, list) or g[0] not in ("gr_line", "gr_arc", "gr_rect"):
            continue
        lay = kid(g, "layer")
        if not lay or lay[1] != "Edge.Cuts":
            continue
        p = lambda k: (fnum(kid(g, k)[1]), fnum(kid(g, k)[2]))
        if g[0] == "gr_line":
            segs.append([p("start"), p("end")])
        elif g[0] == "gr_arc":
            segs.append(arc_pts(p("start"), p("mid"), p("end")))
        else:
            (x0, y0), (x1, y1) = p("start"), p("end")
            segs.append([(x0, y0), (x1, y0), (x1, y1), (x0, y1), (x0, y0)])
    loops = chain_loops(segs)
    allpts = [q for l in loops for q in l]
    xmin, ymax = min(q[0] for q in allpts), max(q[1] for q in allpts)
    xmax, ymin = max(q[0] for q in allpts), min(q[1] for q in allpts)
    tr = lambda x, y: (round(x - xmin, 3), round(ymax - y, 3))
    loops = [[tr(*q) for q in l] for l in loops]
    area = lambda l: abs(sum(l[i][0] * l[i - 1][1] - l[i - 1][0] * l[i][1] for i in range(len(l)))) / 2
    loops.sort(key=area, reverse=True)
    outline, cutouts = loops[0], loops[1:]

    parts, holes, headers = [], [], []
    for fp in kids(root, "footprint"):
        name = fp[1].split(":")[-1]
        at = kid(fp, "at")
        x, y = fnum(at[1]), fnum(at[2])
        r = fnum(at[3]) if len(at) > 3 else 0.0
        layer = kid(fp, "layer")[1]
        ref = None
        for pr in kids(fp, "property"):
            if pr[1] == "Reference":
                ref = pr[2]
        if ref is None:
            t = [k for k in kids(fp, "fp_text") if k[1] == "reference"]
            ref = t[0][2] if t else "?"
        pins = []
        for (u, v, d) in fp_drills(fp):
            du, dv = rot_pt(u, v, r)
            holes.append((*tr(x + du, y + dv), d))
            pins.append(tr(x + du, y + dv))
        h = height_for(name)
        hk = header_kind(name)
        if hk is not None and pins:
            headers.append((ref, hk, pins))
        ext = fp_local_extent(fp)
        if h <= 0 or not ext:
            continue
        cs = [rot_pt(u, v, r) for u in (ext[0], ext[2]) for v in (ext[1], ext[3])]
        bx = [tr(x + c[0], y + c[1]) for c in cs]
        side = 1 if layer.startswith("F") else -1
        parts.append((ref, min(p[0] for p in bx), min(p[1] for p in bx),
                      max(p[0] for p in bx), max(p[1] for p in bx), h, side))
    return (round(xmax - xmin, 3), round(ymax - ymin, 3)), outline, cutouts, holes, parts, headers

# ---------------------------------------------------------------- EasyEDA CPL boards
def read_cpl(path):
    raw = Path(path).read_bytes()
    text = raw.decode("utf-16") if raw[:2] in (b"\xff\xfe", b"\xfe\xff") else raw.decode()
    rows = list(csv.DictReader(io.StringIO(text), delimiter="\t"))
    mm = lambda s: float(s.replace("mm", ""))
    return [dict(ref=r["Designator"], fp=r["Footprint"], x=mm(r["Mid X"]), y=mm(r["Mid Y"]),
                 rot=float(r["Rotation"]), side=1 if r["Layer"] == "T" else -1) for r in rows]

ALIASES = {"CONN-TH_B2B-PH-K-S": "JST_PH_2P", "AO3401A_SOT-23-3": "SOT-23-3_L2.9-W1.3-P1.90-LS2.4-BR",
           "COMM-SMD_MDBT50Q-1MV2-1": "MDBT50Q-1MV2", "OSC-SMD_L3.2-W1.5": "OSC-SMD_8P-L3.2-W1.5-P0.90-BL",
           "HDR-TH_16P-P2.54-V-M-R2-C8-S2.54": None}

def cpl_parts(cpl, extra_ext=None):
    parts, holes, headers = [], [], []
    for p in cpl:
        fp = p["fp"]
        if fp.startswith("HDR-TH_"):
            ext, n = header_extent(fp)
            # header pins: drill 1.0 at 2.54 pitch along local x
            if "-R2-" in fp:
                pins = [(i * 2.54, j * 2.54) for j in (0, 1) for i in range(n)]
            else:
                pins = [(-(n - 1) * 1.27 + i * 2.54, 0) for i in range(n)]
        else:
            name = ALIASES.get(fp, fp)
            ext = lib_extent(name) if name else None
            if ext:  # KiCad local is y-down; flip v into the y-up EasyEDA frame
                ext = (ext[0], -ext[3], ext[2], -ext[1])
            pins = []
        if ext is None:
            if extra_ext and fp in extra_ext:
                ext = extra_ext[fp]
            else:
                raise SystemExit(f"no extent for {fp}")
        a = math.radians(p["rot"])
        rot = lambda u, v: (u * math.cos(a) - v * math.sin(a), u * math.sin(a) + v * math.cos(a))
        cs = [rot(u, v) for u in (ext[0], ext[2]) for v in (ext[1], ext[3])]
        xs = [p["x"] + c[0] for c in cs]; ys = [p["y"] + c[1] for c in cs]
        h = height_for(ALIASES.get(fp) or fp)
        if h > 0:
            parts.append((p["ref"], min(xs), min(ys), max(xs), max(ys), h, p["side"]))
        hp = []
        for (u, v) in pins:
            du, dv = rot(u, v)
            hp.append((round(p["x"] + du, 3), round(p["y"] + dv, 3)))
            holes.append((*hp[-1], 1.0))
        hk = header_kind(fp)
        if hk == 2:   # JST PH 2P: pins at 0 / 2.0 mm (EasyEDA origin centred)
            hp = [(round(p["x"] + c[0], 3), round(p["y"] + c[1], 3)) for c in (rot(-1.0, 0), rot(1.0, 0))]
            holes += [(*q, 0.7) for q in hp]
        if hk is not None and hp:
            headers.append((p["ref"], hk, hp, p["side"]))
    return parts, holes, headers

def header_kind(fp):
    """0 = male pin header (2.5 mm plastic), 1 = 8.5 mm female socket, 2 = JST PH (6 mm body)."""
    if re.match(r"PinHeader|HDR-TH_.*-M", fp):
        return 0
    if re.match(r"HDR-TH_.*-F", fp):
        return 1
    if re.match(r"JST_PH|CONN-TH_B2B-PH", fp):
        return 2
    return None

def rect(w, h):
    return [(0, 0), (w, 0), (w, h), (0, h)]

def carrier():
    spec = json.loads((HW / "dev_board_mod/jlceda/spec/carrier_outline.json").read_text())
    W = H = 100.0
    # Same seam as Rev A: 2 mm slots at y 45..47 with R1 ends, tabs at x 16-20, 48-52, 80-84.
    def slot(x0, x1, y0=45.0, y1=47.0, n=8):
        r = (y1 - y0) / 2; cy = y0 + r
        pts = [(x0 + r + r * math.cos(math.pi / 2 + math.pi * i / n), cy + r * math.sin(math.pi / 2 + math.pi * i / n)) for i in range(n + 1)]
        pts += [(x1 - r + r * math.cos(-math.pi / 2 + math.pi * i / n), cy + r * math.sin(-math.pi / 2 + math.pi * i / n)) for i in range(n + 1)]
        return [(round(a, 3), round(b, 3)) for a, b in pts]
    cutouts = [slot(-5, 15), slot(21, 47), slot(53, 79), slot(85, 105)]
    holes = [(x, y, 3.2) for x, y in spec["holes"]] + [(x, y, 0.55) for x, y in spec["bites"]]
    parts, ph, hd = cpl_parts(read_cpl(HW / "dev_board_mod/exports/carrier/carrier_100x100_cpl.csv"))
    return (W, H), rect(W, H), cutouts, holes + ph, parts, hd

def breakout(name):
    parts, ph, hd = cpl_parts(read_cpl(next((HW / f"dev_board_mod/exports/{name}").glob("*_cpl.csv"))),
                              extra_ext={"HDR-TH_16P-P2.54-V-M-R2-C8-S2.54": (-1.27, -1.27, 8.89, 3.81)})
    return (21.0, 51.0), rect(21.0, 51.0), [], ph, parts, hd

# ---------------------------------------------------------------- writer
def fmt_pts(pts):
    return "[" + ", ".join(f"[{x:.3f}, {y:.3f}]" for x, y in pts) + "]"

def write(tag, board, src):
    (w, h), outline, cutouts, holes, parts, headers = board
    lines = [f"// Generated by mechanical/printed/tools/gen_mockup_data.py from {src}. Do not edit.",
             f"{tag}_size = [{w:.3f}, {h:.3f}];",
             f"{tag}_outline = {fmt_pts(outline)};",
             f"{tag}_cutouts = [" + ",\n  ".join(fmt_pts(c) for c in cutouts) + "];",
             f"{tag}_holes = [" + ", ".join(f"[{x:.3f}, {y:.3f}, {d:.2f}]" for x, y, d in holes) + "];",
             f"{tag}_parts = ["]
    lines += [f'  ["{r}", {x0:.2f}, {y0:.2f}, {x1:.2f}, {y1:.2f}, {hh:.2f}, {s}],' for r, x0, y0, x1, y1, hh, s in parts]
    lines.append("];")
    lines.append(f"// [ref, kind (0 male, 1 female 8.5 mm, 2 JST PH), side (1 top, -1 bottom), pins [[x, y], ...]]")
    lines.append(f"{tag}_headers = [")
    for hd in headers:
        ref, kind, pins = hd[0], hd[1], hd[2]
        side = hd[3] if len(hd) > 3 else 1
        lines.append(f'  ["{ref}", {kind}, {side}, {fmt_pts(pins)}],')
    lines.append("];")
    (OUT / f"{tag}.scad").write_text("\n".join(lines) + "\n")
    print(f"{tag}: {w} x {h} mm, {len(parts)} parts, {len(holes)} holes, {len(cutouts)} cutouts")

if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    write("reva", kicad_board(HW / "dev_board/key_n_dock_dev.kicad_pcb"), "hardware/dev_board/key_n_dock_dev.kicad_pcb")
    write("carrier", carrier(), "hardware/dev_board_mod (carrier outline spec + CPL)")
    write("u1", breakout("u1"), "hardware/dev_board_mod/exports/u1 CPL")
    write("u2", breakout("u2"), "hardware/dev_board_mod/exports/u2 CPL")
