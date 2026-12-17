"""Printed holder for the two cabled IR boards (ir_key_module, ir_dock_module; #7): STL files, collision check, pictures.

Usage: py -3.12 gen_ir_frame.py [stl] [check] [render]      (no argument = all three; needs numpy, render also needs pillow)
Writes mechanical/printed/stl/ir_frame/*.stl and mechanical/printed/preview/ir_frame_*.png. No OpenSCAD needed.

Every part is a stack of flat shapes (straight walls only), so nothing needs supports. All sizes in mm.
World axes: X along the board edge (0..40 = board x), Y from the Dock to the Key (0 = front face of the Dock board), Z up (0 = top of
the base plate). The Dock board stands upright with its cable edge up, the Key board lies flat; the optical axis is at Z = AXIS.
"""
import math
import struct
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]

# ---- measured from the datasheets and the board files -------------------------------------------------------------------------------
W, H, T = 40, 26, 1.6            # IR boards
DOME = 2.77                      # VSMY2940GX01 / VEMT2020X01: lens tip above the Dock board
KEY_AXIS = 1.15                  # VSMB2943SLX01 / VEMT2023SLX01: optical axis above the Key board (body 2.3 high)
LED3_AXIS = 2.0                  # 3 mm parts lying on the board: the rim is 4.0 mm in diameter
TOP_LED = 2.0                    # XYC-IR26C-LX4: lens tip above the board
DOCK_OPT_Y = 17                  # optics row on the Dock board
KEY_OPT_Y = 1.8                  # optics row on the Key board
# ---- the holder ---------------------------------------------------------------------------------------------------------------------
C = .25                          # clearance around a board
UNDER = 3.0                      # room under a board for solder joints
LID = 2.4                        # top plates; must stay below DOME, or the Key cannot reach gap 0
AXIS = 29.25 - DOCK_OPT_Y        # the Dock tray stands on its edge y = 29.25
KF = AXIS - KEY_AXIS - T - UNDER # floor of the Key tray
SET = 6.0                        # the Key tray starts this far behind the Key board's edge
BAR0 = 1.5                       # a gap bar is this much thicker than the gap
STOP = DOME + SET - BAR0         # Y of the stop the gap bars lean on
CH = (-14, 54)                   # channel between the rails
GAPS = (0, 1, 2, 3, 5, 8)
TILT_GAP = 5.0
X0, X1 = -7, 47                  # outside of the trays
SX = (-3.6, 43.6)                # screw columns
BOSS = 4.5                       # the Dock plates are this thick around the screws, which come from the back and grip here
DY = (4, 24)                     # their rows; the lower ones sit below the Key board, so that it can come close and move sideways


# ---- solids made of stacked convex shapes -------------------------------------------------------------------------------------------
def rect(x0, y0, x1, y1): return np.array([[x0, y0], [x1, y0], [x1, y1], [x0, y1]], float)
def disc(x, y, d, n=32):
    r = d / 2 / math.cos(math.pi / n)                # polygon around the circle, so that holes are never too small
    return np.array([[x + r * math.cos(2 * math.pi * (i + .5) / n), y + r * math.sin(2 * math.pi * (i + .5) / n)] for i in range(n)])


SEG = {"0": "abcdef", "1": "bc", "2": "abged", "3": "abgcd", "4": "fgbc", "5": "afgcd", "6": "afgedc", "7": "abc", "8": "abcdefg", "9": "abcfgd", "-": "g"}


class Part:
    def __init__(s, name): s.name, s.ops = name, []
    def add(s, p, z0, z1): s.ops.append((1, np.asarray(p, float), z0, z1)); return s
    def cut(s, p, z0, z1): s.ops.append((0, np.asarray(p, float), z0, z1)); return s
    def label(s, t, x, y, z0, z1, h=4.0, b=.8):
        """Engraved seven-segment digits, x/y = left bottom."""
        w = h * .55
        for ch in t:
            if ch == ".": s.cut(rect(x, y, x + b, y + b), z0, z1); x += 2 * b; continue
            q = {"a": (0, h - b, w, h), "g": (0, h / 2 - b / 2, w, h / 2 + b / 2), "d": (0, 0, w, b), "f": (0, h / 2, b, h), "b": (w - b, h / 2, w, h), "e": (0, 0, b, h / 2), "c": (w - b, 0, w, h / 2)}
            for k in SEG[ch]: s.cut(rect(x + q[k][0], y + q[k][1], x + q[k][2], y + q[k][3]), z0, z1)
            x += w + b
        return s

    def inside(s, P):
        r = np.zeros(len(P), bool)
        for sign, poly, z0, z1 in s.ops:
            m = (P[:, 2] > z0) & (P[:, 2] < z1)
            for a, b in zip(poly, np.roll(poly, -1, 0)): m &= (b[0] - a[0]) * (P[:, 1] - a[1]) - (b[1] - a[1]) * (P[:, 0] - a[0]) > 0
            r[m] = bool(sign)
        return r

    def box(s):
        a = [o for o in s.ops if o[0]]; p = np.vstack([o[1] for o in a])
        return np.array([*p.min(0), min(o[2] for o in a)]), np.array([*p.max(0), max(o[3] for o in a)])

    def mesh(s):
        """Triangles (n, 3, 3). The plane is cut into convex cells along every shape's edges; each cell is filled or empty per layer."""
        lo, hi = s.box(); cells = [rect(lo[0], lo[1], hi[0], hi[1])]
        def halves(c, a, b):
            d = (b[0] - a[0]) * (c[:, 1] - a[1]) - (b[1] - a[1]) * (c[:, 0] - a[0]); d /= math.hypot(*(b - a)); L, R = [], []
            for i in range(len(c)):
                j = (i + 1) % len(c)
                if d[i] > -1e-7: L.append(c[i])
                if d[i] < 1e-7: R.append(c[i])
                if d[i] * d[j] < 0 and min(abs(d[i]), abs(d[j])) > 1e-7: p = c[i] + (c[j] - c[i]) * d[i] / (d[i] - d[j]); L.append(p); R.append(p)
            ok = lambda q: len(q) > 2 and area(np.array(q)) > 1e-6
            return (np.array(L) if ok(L) else None), (np.array(R) if ok(R) else None)
        for _, poly, _, _ in s.ops:
            out = []
            for c in cells:
                if (c.max(0) <= poly.min(0) + 1e-9).any() or (c.min(0) >= poly.max(0) - 1e-9).any(): out.append(c); continue
                rest, parts = c, []
                for a, b in zip(poly, np.roll(poly, -1, 0)):
                    rest, o = halves(rest, a, b)
                    if o is not None: parts.append(o)
                    if rest is None: break
                out += [c] if rest is None else parts + [rest]
            cells = out
        V, look = [], {}
        def vid(p):
            k = (round(p[0] * 1e4), round(p[1] * 1e4))
            for dx in (0, -1, 1):
                for dy in (0, -1, 1):
                    i = look.get((k[0] + dx, k[1] + dy))
                    if i is not None: return i
            look[k] = len(V); V.append(p); return look[k]
        ring = []
        for c in cells:
            q = [vid(p) for p in c]; q = [v for i, v in enumerate(q) if v != q[i - 1]]
            if len(q) > 2: ring.append(q)
        V = np.array(V); full = []
        for q in ring:                                   # put every corner that lies on an edge into that edge, so neighbours match
            n = []
            for a, b in zip(q, q[1:] + q[:1]):
                d = V[b] - V[a]; L = math.hypot(*d); t = (V - V[a]) @ d / L; off = np.abs((V[:, 0] - V[a][0]) * d[1] - (V[:, 1] - V[a][1]) * d[0]) / L
                on = [i for i in np.where((off < 2e-4) & (t > 1e-4) & (t < L - 1e-4))[0]]
                n += [a] + sorted(on, key=lambda i: t[i])
            full.append(n)
        mid = np.array([V[q].mean(0) for q in full]); zs = sorted({z for _, _, a, b in s.ops for z in (a, b)}); K = len(zs) - 1
        fill = np.array([s.inside(np.column_stack([mid, np.full(len(mid), (zs[k] + zs[k + 1]) / 2)])) for k in range(K)]).T
        owner = {(a, b): i for i, q in enumerate(full) for a, b in zip(q, q[1:] + q[:1])}; tri = []
        P = lambda v, z: (*V[v], z)
        for i, q in enumerate(full):
            m = mid[i]
            for k in range(K):
                if not fill[i, k]: continue
                up, dn = k + 1 == K or not fill[i, k + 1], k == 0 or not fill[i, k - 1]
                for a, b in zip(q, q[1:] + q[:1]):
                    if up: tri.append((P(a, zs[k + 1]), P(b, zs[k + 1]), (*m, zs[k + 1])))
                    if dn: tri.append((P(b, zs[k]), P(a, zs[k]), (*m, zs[k])))
                    j = owner.get((b, a))
                    if j is None or not fill[j, k]:
                        tri += [(P(a, zs[k]), P(b, zs[k]), P(b, zs[k + 1])), (P(a, zs[k]), P(b, zs[k + 1]), P(a, zs[k + 1]))]
        return np.array(tri)


def area(p): return .5 * abs(np.dot(p[:, 0], np.roll(p[:, 1], -1)) - np.dot(p[:, 1], np.roll(p[:, 0], -1)))


# ---- the parts, each in its print position --------------------------------------------------------------------------------------------
def tray(p, floor, y0, y1, pin, holes, blind=0, d=2.7):
    """Three walls, two ledges under the CLAMP strips, a locating pin for the notch in the board edge. The walls end .25 below the board's
    top face, so the top plate presses on the board whatever its exact thickness is."""
    top = floor + UNDER + T - .25
    p.add(rect(X0, y0, X1, y1), 0, top)
    p.cut(rect(-C, max(y0, -C) if y0 < 0 else y0 - 1, W + C, H + C), floor + UNDER, top + 1)         # board
    p.cut(rect(5, max(y0, -C) if y0 < 0 else y0 - 1, 35, H + C), floor, top + 1)                     # room for the solder joints
    side, y = pin
    p.add(rect(-C - .01, y - 1.2, 1.5, y + 1.2) if side == "left" else rect(W - 1.5, y - 1.2, W + C + .01, y + 1.2), floor, top)
    for x in SX:
        for yy in holes: p.cut(disc(x, yy, d), blind, top + 1)
    return p


def flanges(p, y0, y1): return p.add(rect(X0 - 3.5, y0, X0 + .01, y1), 0, 3).add(rect(X1 - .01, y0, X1 + 3.5, y1), 0, 3)


def dock_tray(): return flanges(tray(Part("dock_tray"), 2.0, -3.25, 29.25, ("right", 10), DY, d=3.4), -3.25, 29.25)


def dock_plate(p):
    p.add(rect(X0, -3.25, X1, 29.25), 0, LID).cut(rect(13.5, -4, 26.5, 10), -1, LID + 1)               # plug and cable
    for x in SX:
        a = X0 if x < 0 else W + .6
        for y in DY: p.add(rect(a, y - 3, a + 6.4, y + 3.6), 0, BOSS).cut(disc(x, y, 2.7), -1, 9)
    return p


def dock_lid():
    p = dock_plate(Part("dock_lid")); p.cut(rect(8, 12, 18.5, 22), -1, 9).cut(rect(21.5, 12, 32, 22), -1, 9); return p


def dock_lid_window():
    """Same, with a pocket for one or two lens coupons (21.7 x 12.2, or two 10.1 halves) just above the lens tips."""
    p = dock_plate(Part("dock_lid_window")); seat, y = 3.0, DOCK_OPT_Y
    p.add(rect(7, y - 8, 33, y + 8), 0, seat + 1.2).cut(rect(13.5, 8, 26.5, 10), -1, 9)
    p.cut(rect(20 - 11, y - 6.25, 20 + 11, y + 6.25), seat, 9)
    p.cut(rect(20 - 9.85, y - 5.1, 18.5, y + 5.1), -1, 9).cut(rect(21.5, y - 5.1, 20 + 9.85, y + 5.1), -1, 9)
    return p.cut(rect(9.4, y - 1.2, 18.5, y + 1.2), -1, 1.4).cut(rect(21.5, y - 1.2, 30.6, y + 1.2), -1, 1.4)   # the legs of the optics


def key_tray():
    p = Part("key_tray"); p.add(rect(5, 29, 35, 50), 0, KF); return tray(p, KF, SET, 29.25, ("left", 16), (10, 25), 2.0)


def key_lid():
    p = Part("key_lid")
    p.add(rect(X0, SET, X1, 29.25), 0, LID).cut(rect(8, SET - 1, 32, 30), -1, 9).add(rect(7.9, 4.5, 32.1, 7.5), 0, LID).add(rect(18.5, .4, 21.5, 4.6), 0, LID)
    for x in SX:
        for y in (10, 25): p.cut(disc(x, y, 3.4), -1, 9)
    return p


def key_lid_3mm():
    """Holds the 3 mm LED and receiver flat and square; printed upside down, so z is measured from the outer face."""
    t, deep = 5.4, 4.15; p = Part("key_lid_3mm")
    p.add(rect(X0, SET, X1, 29.25), 0, t).cut(rect(8, SET - 1, 32, 30), -1, 9).add(rect(7.9, .5, 32.1, 11.5), 0, t)
    for x in (12.5, 27.5): p.cut(rect(x - 1.65, 0, x + 1.65, 5.3), t - deep, 9).cut(rect(x - 2.2, 5.2, x + 2.2, 12), t - deep, 9)
    for x in SX:
        for y in (10, 25): p.cut(disc(x, y, 3.4), -1, 9)
    return p


def key_upright():
    """Holds the Key board upright for the LED with its lens on top (XYC-IR26C-LX4). Takes key_lid."""
    return flanges(tray(Part("key_upright"), 4.65, -(AXIS - KEY_OPT_Y - KF), 29.25, ("left", 16), (10, 25), 2.0), -(AXIS - KEY_OPT_Y - KF), 29.25)


def key_carriage():
    """Slides in the channel like the Key tray and holds key_upright in two grooves. y = 0 is its front."""
    p = Part("key_carriage"); a, b = CH[0] + .2, CH[1] - .2
    p.add(rect(a, 0, b, 9), 0, KF).add(rect(5, 8.9, 35, 44), 0, KF).add(rect(a, 0, X0 - C, 9), 0, KF + 24).add(rect(X1 + C, 0, b, 9), 0, KF + 24)
    return p.cut(rect(X0 - 3.75, 2.1, X0, 5.4), KF, 99).cut(rect(X1, 2.1, X1 + 3.75, 5.4), KF, 99)


def base():
    p = Part("base"); p.add(rect(-22, -12, 62, 57), -5, 0)
    for s in (0, 1):
        m = lambda x0, x1: (x0, x1) if not s else (W - x1, W - x0)
        a, b = m(-22, CH[0]); p.add(rect(a, STOP - 2, b, 57), -5, 6)                                    # rails
        a, b = m(-15, X0 - C); p.add(rect(a, -10, b, 1.5), -5, 27).add(rect(a, 1.4, b, STOP), -5, 6)      # towers
        a, b = m(X0 - 3.75, X0); p.cut(rect(a, -6.75, b, -3.45), 0, 99)                                # card grooves
        p.cut(disc(-18 if not s else 58, 47, 2.7), -9, 99)
    return p.add(rect(*[CH[0] - 1, STOP - 2, CH[1] + 1, STOP]), -5, 6)                                 # stop for the gap bars


def clamp_bar(): return Part("clamp_bar").add(rect(-22, 42, 62, 52), 0, 4).cut(disc(-18, 47, 3.4), -1, 9).cut(disc(58, 47, 3.4), -1, 9)


def gap_bars():
    """Printed flat, the thickness is the measurement. Stand them on edge between the stop and the Key tray."""
    p = Part("gap_bars")
    for i, g in enumerate(GAPS):
        y, t = i * 9, BAR0 + g; p.add(rect(0, y, 67.5, y + 6), 0, t).label(str(g), 32, y + 1, t - .4, t + 1)
    return p


def side_strips():
    """Centre the Key tray or move it sideways: left + right = 14 mm."""
    p = Part("side_strips")
    for i, t in enumerate((5, 6, 6.5, 6.9, 6.9, 7.5, 8, 9)):
        y = i * 9; p.add(rect(0, y, 24, y + 6), 0, t - (.1 if t != 6.9 else 0)).label({6.9: "7"}.get(t, f"{t:g}"), 8, y + 1, t - .5, t + 1)
    return p


def rot(a): a = math.radians(a); return np.array([[math.cos(a), -math.sin(a)], [math.sin(a), math.cos(a)]])


def tilt_bar(deg):
    """Turns the Key tray around the middle of the Key board's edge at a gap of 5 mm there. Upside down it turns the other way."""
    piv = np.array([20, DOME + TILT_GAP]); f = lambda x, y: rot(deg) @ np.array([x - 20, y]) + piv - [0, STOP]; a, b = CH[0] + .2, CH[1] - .2
    p = Part(f"tilt_bar_{deg}"); l, r = f(X0 - .2, SET), f(X1 + .2, SET)
    p.add(np.array([[l[0], 0], [r[0], 0], r, l]), 0, 6).add(np.array([[a, 0], [l[0] + .01, 0], l, f(X0 - 4, SET), [a, f(X0 - 4, SET)[1]]]), 0, 6)
    p.add(np.array([[r[0] - .01, 0], [b, 0], [b, f(X1 + 3, SET)[1]], f(X1 + 3, SET), r]), 0, 6)
    for x0, x1 in ((X0 - 4, X0 - .2), (X1 + .2, X1 + 3)): p.add(np.array([f(x0, SET - .4), f(x1, SET - .4), f(x1, SET + 5), f(x0, SET + 5)]), 0, 6)
    return p.label(str(deg), 18, 1.2 if deg > 5 else 1.4, 5.6, 9, 3.4, .7).label(str(deg), 18, 1.4, -1, .4, 3.4, .7)


def dock_shim(): return Part("dock_shim_3mm").add(rect(-6.8, 0, 46.8, 5.8), 0, LED3_AXIS - KEY_AXIS)


PARTS = [base, dock_tray, dock_lid, dock_lid_window, key_tray, key_lid, key_lid_3mm, key_upright, key_carriage, clamp_bar, gap_bars, side_strips, lambda: tilt_bar(5), lambda: tilt_bar(10), dock_shim,
         lambda: test_board(key_board(), "ir_key_board_test"), lambda: test_board(dock_board(), "ir_dock_board_test")]


# ---- boards with their parts, for the check and the pictures ----------------------------------------------------------------------------
def board(name, side, y):
    p = Part(name).add(rect(0, 0, W, H), 0, T); x = 0 if side == "left" else W; s = 1 if side == "left" else -1
    p.cut(rect(min(x, x + s), y - 1.5, max(x, x + s), y + 1.5), -1, 9).cut(disc(x + s, y, 3), -1, 9)
    for a in (3.5, 36.5):
        for b in (3.5, 22.5): p.cut(disc(a, b, 3.2), -1, 9)
    return p


def plug(p, y, d):          # S4B-PH-K-S with the cable plug in it; d = direction of the cable
    a, b = sorted((y - 1.35 * d, y + 6.25 * d)); p.add(rect(15.05, a, 24.95, b), T, T + 4.8)
    a, b = sorted((y + 6.2 * d, y + 8.3 * d)); p.add(rect(15.6, a, 24.4, b), T + .4, T + 4.4)
    for x in (17, 19, 21, 23): p.add(rect(x - .8, y - .8, x + .8, y + .8), -2.2, 0)
    return p


def key_board(kind="smd"):
    p = plug(board("key_board", "left", 16), 19.3, 1)
    for x in (12.5, 27.5):
        if kind == "3mm": p.add(rect(x - 2, 5.25, x + 2, 6.2), T, T + 4).add(rect(x - 1.5, 1, x + 1.5, 5.3), T + .5, T + 3.5).add(rect(x - 1.6, 6.2, x + 1.6, 9.8), T, T + 2.4).add(rect(x - 2, 8.2, x + 2, 9.8), -2.2, 0)
        elif kind == "top" and x < 20: p.add(rect(x - 1.6, 1, x + 1.6, 2.6), T, T + .5).add(disc(x, 1.8, 1.5), T, T + TOP_LED)
        else: p.add(rect(x - 1.15, 1.375, x + 1.15, 2.975), T, T + 2.3).add(rect(x - .9, .43, x + .9, 1.4), T + .25, T + 2.05).add(rect(x - 2.1, 1.2, x + 2.1, 2.4), T, T + .8)
    return p


def dock_board():
    p = plug(board("dock_board", "right", 10), 6.7, -1)
    for x in (12.5, 27.5): p.add(rect(x - 1.15, 15.85, x + 1.15, 18.15), T, T + 1.6).add(disc(x, 17, 1.8), T, T + DOME).add(rect(x - 2.6, 16.6, x + 2.6, 17.4), T, T + .8)
    return p


def test_board(p, name):
    """A board to print for a test fit: flat underside, so without the solder joints and without the cable's plug that sticks out past the edge."""
    q = Part(name)
    for sign, poly, z0, z1 in p.ops:
        if sign and (z1 <= 0 or z0 >= T and (poly[:, 1].min() < 0 or poly[:, 1].max() > H)): continue
        q.ops.append((sign, poly, T if sign and z0 > T else z0, z1))
    return q


def heads(name, cols, rows, l=8):    # M3 pan heads, z = 0 on the plate
    p = Part(name)
    for x in cols:
        for y in rows: p.add(disc(x, y, 5.6), 0, 2.4).add(disc(x, y, 2.6), -l, 0)
    return p


# a placed body = part, 3x3 matrix, offset (world = M p + o)
I = np.eye(3)
DOCK = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], float)      # board x -> X, board y -> -Z, face -> +Y
UP = np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0]], float)        # board x -> X, board y -> +Z, face -> -Y
FLIP = np.diag([1., -1., -1.])
FLIP_X = np.diag([1., 1., -1.])                                   # only for round things: turns screws around


def dock_side(raise_by=0., window=False):
    f = lambda z: np.array([0, z, 29.25 + raise_by])
    b = [(dock_tray(), DOCK, f(-(2 + UNDER + T))), (dock_board(), DOCK, f(-T)), (dock_lid_window() if window else dock_lid(), DOCK, f(0)), (heads("dock_screws", SX, DY, 12), DOCK @ FLIP_X, f(-(2 + UNDER + T)))]
    return b + ([(dock_shim(), I, np.array([0, -6.4, 0]))] if raise_by else [])


def key_side(gap, kind="smd", dx=0., tilt=0):
    """Key parts for a gap; with tilt the board turns around the middle of its edge."""
    M = np.eye(3); M[:2, :2] = rot(tilt); e = np.array([20 + dx, DOME + gap, 0])
    at = lambda z: e + M @ np.array([-20, 0, z])
    zb = KF + UNDER; b = [(key_tray(), M, at(0)), (key_board(kind), M, at(zb))]
    if kind == "3mm": b += [(key_lid_3mm(), M @ FLIP @ np.diag([1., -1, 1]) @ np.diag([1., 1, 1]), at(zb + T + 5.4))]
    else: b += [(key_lid(), M, at(zb + T))]
    b += [(heads("key_screws", SX, (10, 25), 8 if kind != "3mm" else 12), M, at(zb + T + (5.4 if kind == "3mm" else LID))), (clamp_bar(), I, np.array([0, 0, KF])), (heads("bar_screws", (-18, 58), (47,), 12), I, np.array([0, 0, KF + 4]))]
    if tilt: b += [(tilt_bar(abs(tilt)), I if tilt > 0 else np.diag([-1., 1, -1]), np.array([0, STOP, 0]) if tilt > 0 else np.array([40, STOP, 6.]))]
    else: b += [(Part("gap_bar").add(rect(-13.75, STOP, 53.75, STOP + BAR0 + gap), 0, 6), I, np.zeros(3))]
    return b


def key_side_up(gap):
    yf = DOME + gap + TOP_LED; z0 = AXIS - KEY_OPT_Y; f = lambda d: np.array([0, yf + d, z0])
    return [(key_carriage(), I, np.array([0, yf + 4, 0])), (key_upright(), UP, f(4.65 + UNDER + T)), (key_board("top"), UP, f(T)), (key_lid(), UP, f(0)), (heads("key_screws", SX, (10, 25)), UP, f(-LID)),
            (clamp_bar(), I, np.array([0, 0, KF])), (heads("bar_screws", (-18, 58), (47,), 12), I, np.array([0, 0, KF + 4])), (Part("gap_bar").add(rect(-13.75, STOP, 53.75, STOP + BAR0 + gap), 0, 6), I, np.zeros(3))]


def world_box(b):
    p, M, o = b; lo, hi = p.box(); q = np.array([[(lo, hi)[i][0], (lo, hi)[j][1], (lo, hi)[k][2]] for i in (0, 1) for j in (0, 1) for k in (0, 1)]) @ M.T + o
    return q.min(0), q.max(0)


SCREW_OK = {("bar_screws", "base"), ("dock_screws", "dock_lid"), ("dock_screws", "dock_lid_window"), ("key_screws", "key_tray"), ("key_screws", "key_upright")}


def overlap(a, b, step=.3):
    """Shared volume in mm3, on a point grid."""
    (l1, h1), (l2, h2) = world_box(a), world_box(b); lo, hi = np.maximum(l1, l2), np.minimum(h1, h2)
    if (hi - lo <= 1e-6).any(): return 0.
    ax = [np.linspace(l, h, max(2, int((h - l) / step)) + 1) for l, h in zip(lo, hi)]; ax = [(v[1:] + v[:-1]) / 2 for v in ax]
    vol = np.prod([v[1] - v[0] if len(v) > 1 else h - l for v, l, h in zip(ax, lo, hi)]); n = 0
    gy, gz = np.meshgrid(ax[1], ax[2], indexing="ij")
    for x in np.array_split(ax[0], max(1, len(ax[0]) * gy.size // 400000)):
        P = np.column_stack([np.repeat(x, gy.size), np.tile(gy.ravel(), len(x)), np.tile(gz.ravel(), len(x))])
        m = a[0].inside((P - a[2]) @ a[1]); n += b[0].inside((P[m] - b[2]) @ b[1]).sum() if m.any() else 0
    return n * vol


def axis_height(bodies, name, local): p, M, o = next(b for b in bodies if b[0].name == name); return M @ np.array(local, float) + o


def check():
    bad = 0; B = [(base(), I, np.zeros(3))]
    runs = [(f"gap {g}", dock_side() + key_side(g), "smd") for g in GAPS]
    runs += [(f"gap 1, {d:+} mm sideways", dock_side() + key_side(1, dx=d), "smd") for d in (-2, 2)] + [("gap 0, +2 mm sideways", dock_side() + key_side(0, dx=2), "smd")] + [(f"tilt {t:+}", dock_side() + key_side(TILT_GAP, tilt=t), "smd") for t in (5, 10, -5, -10)]
    runs += [(f"lens window, gap {g}", dock_side(window=True) + key_side(g), "smd") for g in (2, 3)]
    runs += [(f"3 mm parts, gap {g}", dock_side(LED3_AXIS - KEY_AXIS) + key_side(g, "3mm"), "3mm") for g in (0, 3, 8)]
    runs += [(f"3 mm parts, gap 0, {d:+} mm sideways", dock_side(LED3_AXIS - KEY_AXIS) + key_side(0, "3mm", dx=d), "3mm") for d in (-2, 2)]
    runs += [("lens window, gap 2, +2 mm sideways", dock_side(window=True) + key_side(2, dx=2), "smd")]
    runs += [(f"LED with lens on top, gap {g}", dock_side() + key_side_up(g), "top") for g in (5, 8)]      # below 5 the two cable plugs touch
    for name, bodies, kind in runs:
        bodies = B + bodies; hits = []
        for i, a in enumerate(bodies):
            for b in bodies[i + 1:]:
                if {(a[0].name, b[0].name), (b[0].name, a[0].name)} & SCREW_OK: continue
                v = overlap(a, b)
                if v > .05: hits.append(f"{a[0].name} / {b[0].name} {v:.2f} mm3")
        # the two optical axes: same height, 15 mm apart, LED opposite receiver
        d = axis_height(bodies, "dock_board", (12.5, DOCK_OPT_Y, T + DOME))
        k = axis_height(bodies, "key_board", {"smd": (12.5, 0, T + KEY_AXIS), "3mm": (12.5, 0, T + LED3_AXIS), "top": (12.5, KEY_OPT_Y, T + TOP_LED)}[kind])
        aim = "" if "tilt" in name or "sideways" in name else f"   aim off by {k[0] - d[0]:+.2f} / {k[2] - d[2]:+.2f}, distance {k[1] - d[1]:.2f}"
        if aim and (abs(k[0] - d[0]) > .01 or abs(k[2] - d[2]) > .01 or abs(k[1] - d[1] - float(name.split()[-1])) > .01): hits.append("optics do not line up")
        bad += bool(hits); print(("ok   " if not hits else "CLASH"), name + aim, "; ".join(hits))
    print("no clashes" if not bad else f"{bad} runs with clashes"); return bad


def stl():
    out = ROOT / "stl/ir_frame"; out.mkdir(parents=True, exist_ok=True); bad = 0
    for f in PARTS:
        p = f(); t = p.mesh(); lo, hi = t.reshape(-1, 3).min(0), t.reshape(-1, 3).max(0); t = t - [*((lo + hi) / 2)[:2], lo[2]]
        key = np.round(t, 4); e = {}
        for q in key:
            for a, b in ((0, 1), (1, 2), (2, 0)): k = (tuple(q[a]), tuple(q[b])); e[k] = e.get(k, 0) + 1
        open_edges = sum(1 for (a, b), n in e.items() if e.get((b, a), 0) != n); many = sum(1 for n in e.values() if n > 1)
        vol = np.einsum("ij,ij->i", t[:, 0], np.cross(t[:, 1], t[:, 2])).sum() / 6; bad += bool(open_edges)
        n = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]); n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        r = np.zeros(len(t), dtype=[("n", "<f4", 3), ("v", "<f4", (3, 3)), ("a", "<u2")]); r["n"], r["v"] = n, t
        (out / f"{p.name}.stl").write_bytes(b"KEY_N_DOCK ir_frame".ljust(80, b" ") + struct.pack("<I", len(t)) + r.tobytes())
        print(f"{p.name:16s} {hi[0] - lo[0]:6.1f} x {hi[1] - lo[1]:5.1f} x {hi[2] - lo[2]:5.2f} mm  {vol / 1000:6.1f} cm3  {len(t):6d} triangles  {'closed' if not open_edges else f'{open_edges} OPEN EDGES'}{f', {many} shared' if many else ''}")
    return bad


COLOR = {"base": (96, 106, 122), "dock_tray": (70, 130, 180), "dock_lid": (120, 180, 220), "dock_lid_window": (120, 180, 220), "key_tray": (205, 120, 60), "key_lid": (240, 170, 100), "key_lid_3mm": (240, 170, 100), "key_upright": (205, 120, 60),
         "key_carriage": (170, 95, 50), "clamp_bar": (150, 160, 175), "gap_bar": (235, 205, 70), "tilt_bar_10": (235, 205, 70), "tilt_bar_5": (235, 205, 70), "key_board": (60, 135, 90), "dock_board": (60, 135, 90), "optics": (215, 60, 60), "plug": (240, 236, 220), "dock_shim_3mm": (235, 205, 70)}


def dress(bodies):
    """Optics and cable plugs as bodies of their own, a hair larger than on the board, only to give them a colour."""
    out = []; g = .04
    for p, M, o in bodies:
        out.append((p, M, o))
        if not p.name.endswith("_board"): continue
        opt, plg = Part("optics"), Part("plug")
        for sign, q, z0, z1 in p.ops:
            if sign and z0 >= T: m = q.mean(0); (plg if abs(m[0] - 20) < 2 else opt).add(m + (q - m) * (1 + 2 * g / np.ptp(q[:, 0])), z0, z1 + g)
        out += [(opt, M, o), (plg, M, o)]
    return out


def render(bodies, file, size=(1500, 1000), az=-50, el=32, pull=None, notes=()):
    """Plain shaded picture. az = direction we look from (0 = from +X), el = height above the horizon. notes: (text, point in world mm, x, y in the picture)."""
    from PIL import Image, ImageDraw, ImageFont
    pull = {**pull, "optics": None, "plug": None} if pull else None; last = (0, 0, 0); bodies = dress(bodies)
    S = 2; w, h = size[0] * S, size[1] * S; a, e = math.radians(az), math.radians(el)
    fwd = -np.array([math.cos(e) * math.cos(a), math.cos(e) * math.sin(a), math.sin(e)]); right = np.cross(fwd, [0, 0, 1]); right /= np.linalg.norm(right); up = np.cross(right, fwd)
    tris, cols = [], []
    for p, M, o in bodies:
        last = (pull.get(p.name, (0, 0, 0)) or last) if pull else last          # optics and plugs go with their board
        t = p.mesh() @ M.T + o + np.array(last)
        if np.linalg.det(M) < 0: t = t[:, ::-1]
        n = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]); n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        light = .42 + .38 * np.clip(n @ np.array([.35, -.45, .82]), 0, 1) + .2 * np.clip(n @ -fwd, 0, 1); tris.append(t); cols.append(light[:, None] * np.array(COLOR.get(p.name, (190, 190, 195))))
    t, c = np.vstack(tris), np.vstack(cols); uv = np.stack([t @ right, t @ up, t @ fwd], -1)
    lo, hi = uv.reshape(-1, 3).min(0), uv.reshape(-1, 3).max(0); k = min(w * .94 / (hi[0] - lo[0]), h * .94 / (hi[1] - lo[1]))
    px = (uv[..., 0] - (lo[0] + hi[0]) / 2) * k + w / 2; py = h / 2 - (uv[..., 1] - (lo[1] + hi[1]) / 2) * k
    img = np.full((h, w, 3), 246, np.float32); zb = np.full((h, w), np.inf, np.float32)
    for i in range(len(t)):
        x, y, z = px[i], py[i], uv[i, :, 2]; d = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])
        if d >= -1e-9: continue                        # facing away
        x0, x1, y0, y1 = max(int(x.min()), 0), min(int(x.max()) + 2, w), max(int(y.min()), 0), min(int(y.max()) + 2, h)
        if x0 >= x1 or y0 >= y1: continue
        X, Y = np.meshgrid(np.arange(x0, x1) + .5, np.arange(y0, y1) + .5)
        b1 = ((X - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (Y - y[0])) / d; b2 = ((x[1] - x[0]) * (Y - y[0]) - (X - x[0]) * (y[1] - y[0])) / d
        m = (b1 >= -1e-6) & (b2 >= -1e-6) & (b1 + b2 <= 1 + 1e-6); Z = z[0] + b1 * (z[1] - z[0]) + b2 * (z[2] - z[0]); m &= Z < zb[y0:y1, x0:x1] - 1e-4
        zb[y0:y1, x0:x1][m] = Z[m]; img[y0:y1, x0:x1][m] = c[i]
    f = np.where(np.isinf(zb), 1e4, zb); edge = np.zeros_like(f, bool)    # dark line where the depth jumps
    edge[:, 1:] |= np.abs(f[:, 1:] - f[:, :-1]) > .9; edge[1:] |= np.abs(f[1:] - f[:-1]) > .9; img[edge] *= .35
    im = Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).resize(size, Image.LANCZOS); d = ImageDraw.Draw(im); font = ImageFont.load_default(26)
    for text, q, x, y in notes:
        q = np.array(q, float); u = ((q @ right - (lo[0] + hi[0]) / 2) * k + w / 2) / S, (h / 2 - (q @ up - (lo[1] + hi[1]) / 2) * k) / S
        b = d.textbbox((x, y), text, font=font, anchor="mm"); d.line([(x, min(max(u[1], b[1]), b[3])), u], fill=(20, 20, 20), width=2); d.ellipse([u[0] - 5, u[1] - 5, u[0] + 5, u[1] + 5], fill=(20, 20, 20))
        d.rectangle([b[0] - 8, b[1] - 6, b[2] + 8, b[3] + 6], fill=(255, 255, 255), outline=(20, 20, 20)); d.text((x, y), text, font=font, fill=(20, 20, 20), anchor="mm")
    im.save(file); print("wrote", file)


def pictures():
    out = ROOT / "preview"; B = [(base(), I, np.zeros(3))]; z = KF + UNDER + T
    render(B + dock_side() + key_side(3), out / "ir_frame_gap3.png", (1500, 1100), az=38, el=38, notes=(
        ("Dock board, upright", (12, 0, 27), 1080, 60), ("Key board, flat", (14, 13, z), 1120, 215), ("3 mm gap", (27.5, 4.3, AXIS), 330, 200), ("gap bar", (50, 9, 6), 220, 880), ("clamps the Key holder", (-6, 47, KF + 4), 1330, 330)))
    render(B + dock_side() + key_side(3), out / "ir_frame_exploded.png", (1500, 1300), az=40, el=30, pull={"dock_tray": (0, -12, 34), "dock_board": (0, 2, 34), "dock_lid": (0, 16, 34), "dock_screws": (0, -28, 34), "key_tray": (0, 34, 8), "key_board": (0, 34, 26),
           "key_lid": (0, 34, 42), "key_screws": (0, 34, 56), "clamp_bar": (0, 62, 8), "bar_screws": (0, 62, 18), "gap_bar": (0, 10, 8)})
    render(B + dock_side() + key_side_up(5), out / "ir_frame_upright.png", az=30, el=42)
    render(B + dock_side() + key_side(TILT_GAP, tilt=10), out / "ir_frame_tilt10.png", az=90, el=75)


if __name__ == "__main__":
    todo = sys.argv[1:] or ["stl", "check", "render"]; bad = 0
    if "stl" in todo: bad += stl()
    if "check" in todo: bad += check()
    if "render" in todo: pictures()
    sys.exit(bool(bad))
