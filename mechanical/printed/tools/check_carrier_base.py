#!/usr/bin/env python3
"""Check the carrier base plate (scad/carrier_base.scad) against the real board.

Reads the numbers out of the .scad file and compares them with the carrier's
Gerber export (hardware/dev_board_mod/exports/carrier/carrier_100x100_gerber.zip):

  * the board outline is the size the plate assumes
  * every 3.2 mm mounting hole has a screw post, and every screw post a hole
  * no post touches a soldered through-hole joint (plated holes of 0.8 mm and up,
    USB-C shell slots included)
  * every post stays inside the board edge
  * an M3 x 8 screw neither bottoms out nor comes through the floor
  * the posts are taller than the longest solder tail

Usage: python3 check_carrier_base.py   (run from anywhere; exit code 1 on a failure)
"""
import math
import re
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SCAD = Path(__file__).resolve().parents[1] / "scad" / "carrier_base.scad"
GERBER = ROOT / "hardware" / "dev_board_mod" / "exports" / "carrier" / "carrier_100x100_gerber.zip"

JOINT_ANNULUS = 0.45   # solder fillet radius beyond the drilled hole (pads here are hole + 0.7 to 0.9 mm)
MIN_GAP = 0.5          # post to solder fillet, measured at the post top
TAIL_MAX = 2.0         # longest lead below the board: JST PH 3.4 mm tail - 1.6 mm board, rounded up
SCREW_LEN = 8.0


def scad_value(text, name):
    m = re.search(rf"^{name}\s*=\s*(.+?);", text, re.M | re.S)
    if not m:
        sys.exit(f"{name} not found in {SCAD.name}")
    return eval(re.sub(r"//.*", "", m.group(1)), {"__builtins__": {}})


def drill_hits(text):
    """[(x, y, d)] for every hit; a G85 slot gives both of its ends."""
    tools, cur, out = {}, None, []
    for line in text.splitlines():
        m = re.match(r"T(\d+)C([\d.]+)", line)
        if m:
            tools[m[1]] = float(m[2])
            continue
        m = re.match(r"T(\d+)$", line)
        if m:
            cur = tools[m[1]]
            continue
        for x, y in re.findall(r"X(-?[\d.]+)Y(-?[\d.]+)", line):
            out.append((float(x), float(y), cur))
    return out


def main():
    scad = SCAD.read_text()
    board = scad_value(scad, "board")
    holes = scad_value(scad, "holes")
    rests = scad_value(scad, "rests")
    v = {n: scad_value(scad, n) for n in
         ("pcb_t", "floor_t", "post_h", "post_d", "screw_depth", "rest_d", "rim_h")}

    with zipfile.ZipFile(GERBER) as z:
        npth = drill_hits(z.read("Drill_NPTH_Through.DRL").decode())
        pth = drill_hits(z.read("Drill_PTH_Through.DRL").decode())
        gko = z.read("Gerber_BoardOutlineLayer.GKO").decode()

    fails = []

    def check(ok, msg):
        print(("ok    " if ok else "FAIL  ") + msg)
        if not ok:
            fails.append(msg)

    pts = [(int(x) / 1e5, int(y) / 1e5) for x, y in re.findall(r"X(-?\d+)Y(-?\d+)D0[12]", gko)]
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    size = [max(xs) - min(xs), max(ys) - min(ys)]
    check(min(xs) == 0 and min(ys) == 0 and size == board, f"board outline {size[0]:g} x {size[1]:g} mm, origin at the corner")

    mount = sorted((x, y) for x, y, d in npth if abs(d - 3.2) < 0.01)
    check(mount == sorted(map(tuple, holes)), f"{len(mount)} mounting holes in the drill file = {len(holes)} screw posts")

    joints = [(x, y, d) for x, y, d in pth if d >= 0.8]
    for kind, plist, dia in (("screw post", holes, v["post_d"]), ("rest post", rests, v["rest_d"])):
        for px, py in plist:
            gap, at = min((math.hypot(px - x, py - y) - dia / 2 - d / 2 - JOINT_ANNULUS, (x, y)) for x, y, d in joints)
            check(gap >= MIN_GAP, f"{kind} ({px:g}, {py:g}): {gap:.2f} mm to the nearest solder joint at ({at[0]:.2f}, {at[1]:.2f})")
            edge = min(px, py, board[0] - px, board[1] - py) - dia / 2
            check(edge >= 0, f"{kind} ({px:g}, {py:g}): {edge:.2f} mm inside the board edge")

    in_plastic = SCREW_LEN - v["pcb_t"]
    check(in_plastic <= v["screw_depth"] - 0.5, f"M3 x {SCREW_LEN:g}: {in_plastic:g} mm in the post, hole is {v['screw_depth']:g} mm deep")
    skin = v["floor_t"] + v["post_h"] - v["screw_depth"]
    check(skin >= 0.6, f"{skin:.1f} mm of closed floor under each screw hole")
    check(v["post_h"] >= TAIL_MAX + 2, f"{v['post_h'] - TAIL_MAX:g} mm between the longest solder tail and the floor")
    check(v["post_h"] - v["rim_h"] >= 3, f"rim top is {v['post_h'] - v['rim_h']:g} mm below the board")

    print(f"\n{'FAILED: ' + str(len(fails)) if fails else 'all checks passed'}")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
