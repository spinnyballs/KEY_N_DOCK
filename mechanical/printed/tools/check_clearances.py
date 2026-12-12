#!/usr/bin/env python3
"""Quick 2D clearance checks that don't need a CGAL render.

1. IR jig frame: bosses, rest pads and the magnet finger touch the Key's B.Cu
   side, where through-hole pins stick out. They must miss every THT hole.
2. Header jigs: a header block must not sit under a part that hangs down
   further than the block allows (board header side down, see header_jig.scad).
"""
import re, sys
from pathlib import Path

DATA = Path(__file__).resolve().parents[1] / "scad" / "data"
SEAM_HI = 47.0
ZB, MALE, SOCK, JST, POCKET, MARGIN = 12.0, 2.5, 8.5, 6.0, 2.0, 1.6

def load(tag):
    s = (DATA / f"{tag}.scad").read_text()
    holes = [tuple(map(float, m)) for m in re.findall(r"\[([-\d.]+), ([-\d.]+), ([-\d.]+)\]", s.split(f"{tag}_holes = ")[1].split(";")[0])]
    parts = [(m[0], *map(float, m[1:6]), int(m[6])) for m in re.findall(r'\["([^"]+)", ([-\d.]+), ([-\d.]+), ([-\d.]+), ([-\d.]+), ([-\d.]+), (-?\d)\]', s)]
    headers = []
    for m in re.finditer(r'\["([^"]+)", (\d), (-?1), (\[\[.*?\]\])\]', s.split(f"{tag}_headers = ")[1]):
        pins = [tuple(map(float, p)) for p in re.findall(r"\[([-\d.]+), ([-\d.]+)\]", m.group(4))]
        headers.append((m.group(1), int(m.group(2)), int(m.group(3)), pins))
    return holes, parts, headers

fail = 0
# ---- 1. IR jig frame vs Key B-side pins (w = height above the Key edge)
mounts = [(4.5, 48.5, True), (99, 42, False), (12, 36, False), (70, 20, False)]
boss_r = 3.5
finger = (52.5 - 3.6, 52.5 + 3.6, 0.8, 17.0)
for tag in ("reva", "carrier"):
    holes, _, _ = load(tag)
    for x, y, d in holes:
        if y < SEAM_HI or d < 0.7 or d > 3.0:   # key half pins only (skip M3 holes, mouse bites)
            continue
        w = y - SEAM_HI
        for mx, mw, screw in mounts:
            if ((x - mx) ** 2 + (w - mw) ** 2) ** 0.5 < boss_r + d / 2 + 0.6:
                print(f"FRAME  {tag}: boss at ({mx}, {mw}) hits THT hole at x={x} w={w:.1f}"); fail = 1
        if finger[0] - 1 < x < finger[1] + 1 and finger[2] - 1 < w < finger[3] + 1:
            print(f"FRAME  {tag}: magnet finger hits THT hole at x={x} w={w:.1f}"); fail = 1

# ---- 2. header jig blocks vs hanging parts
for tag, side, W in (("reva", 1, 100), ("carrier", 1, 100), ("u1", -1, 21), ("u2", -1, 21)):
    holes, parts, headers = load(tag)
    for ref, k, s, pins in headers:
        if s != side:
            continue
        top = ZB - MALE if k == 0 else ZB - {1: SOCK, 2: JST}[k] + POCKET
        jx, jy = (1.0, 1.2) if k == 2 else (0, 0)
        x0 = min(p[0] for p in pins) - 1.27 - jx - MARGIN; x1 = max(p[0] for p in pins) + 1.27 + jx + MARGIN
        y0 = min(p[1] for p in pins) - 1.27 - jy - MARGIN; y1 = max(p[1] for p in pins) + 1.27 + jy + MARGIN
        hdr_refs = {hh[0] for hh in headers}
        for pr, px0, py0, px1, py1, h, ps in parts:
            if pr in hdr_refs or ps != side:   # header-to-header overlaps are handled in the jig
                continue
            if px0 < x1 and px1 > x0 and py0 < y1 and py1 > y0 and h > ZB - top:
                print(f"HEADER {tag}: block for {ref} is under {pr} (h {h} > {ZB - top:.1f})"); fail = 1

print("clearances OK" if not fail else "clearance problems found")
sys.exit(fail)
