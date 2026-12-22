"""Hand-drawn copper of both Dock boards: critical tracks, plus one via for every ground and 3.3 V pad. Checked offline before it is drawn.
hand_copper.py <main.epcb2,ui.epcb2> <out folder>   writes hand_dock_main.json / hand_dock_ui.json (grid_route.py adds the signals and writes pre_*.json). mm, y up."""
import json, math, pathlib, sys
from place_model import PLACE, SPEC, SIZE, CASE, Part, load
def seg_pt(p, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]; l = dx * dx + dy * dy; t = 0 if l == 0 else max(0, min(1, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l)); return math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy)
def cross(a, b, c, d):
    f = lambda p, q, r: (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0]); return f(a, b, c) * f(a, b, d) < 0 and f(c, d, a) * f(c, d, b) < 0
def seg_seg(a, b, c, d): return 0 if cross(a, b, c, d) else min(seg_pt(a, c, d), seg_pt(b, c, d), seg_pt(c, a, b), seg_pt(d, a, b))
def inside(p, q):
    r = False
    for i in range(len(q)):
        a, b = q[i], q[i - 1]
        if (a[1] > p[1]) != (b[1] > p[1]) and p[0] < (b[0] - a[0]) * (p[1] - a[1]) / (b[1] - a[1]) + a[0]: r = not r
    return r
def poly_seg(q, a, b): return 0 if inside(a, q) or inside(b, q) else min(seg_seg(a, b, q[i], q[i - 1]) for i in range(len(q)))
class Shape:      # capsule (track, via) or polygon (pad); L = set of copper layers
    def __init__(s, net, L, r, a=None, b=None, poly=None, name="", hole=0): s.net, s.L, s.r, s.a, s.b, s.poly, s.name, s.hole = net, set(L), r, a, b or a, poly, name, hole
    def gap(s, o):
        if s.poly and o.poly: return min(poly_seg(s.poly, o.poly[i], o.poly[i - 1]) for i in range(len(o.poly)))
        if s.poly: return poly_seg(s.poly, o.a, o.b) - o.r
        if o.poly: return poly_seg(o.poly, s.a, s.b) - s.r
        return seg_seg(s.a, s.b, o.a, o.b) - s.r - o.r
class Board:
    def __init__(s, name, F):
        s.name = name; s.parts = {d: Part(d, SPEC[name][d], F, at) for d, at in PLACE[name].items()}; s.tracks, s.vias, s.hand, s.free = [], [], [], []; s.pads = []; s.CL = [1, 2, 15, 16] if name == "dock_main" else [1, 2]
        for p in s.parts.values():
            for q, n, th in p.pads: s.pads.append(Shape(p.net(n), s.CL if th else [p.layer], 0, poly=q, name=f"{p.d}.{n}", hole=1 if th else 0))
    def P(s, k):
        d, n = k.split("."); q = next(q for q, m, _ in s.parts[d].pads if m == n); X, Y = [v[0] for v in q], [v[1] for v in q]; return (min(X) + max(X)) / 2, (min(Y) + max(Y)) / 2
    def T(s, net, w, *pts, layer=1, open_end=False):
        pts = [s.P(p) if isinstance(p, str) else p for p in pts]; s.free += [pts[-1]] if open_end else []; s.tracks.append(dict(net=net, layer=layer, w=w, pts=[[round(v, 3) for v in p] for p in pts])); s.hand += [Shape(net, [layer], w / 2, a, b, name=f"{net} track {a[0]:.2f},{a[1]:.2f}") for a, b in zip(pts, pts[1:])]
    def V(s, net, *at, dia=0.5, hole=0.3): s.vias.append(dict(net=net, hole=hole, dia=dia, at=[[round(v, 3) for v in p] for p in at])); s.hand += [Shape(net, s.CL, dia / 2, p, name=f"{net} via {p[0]:.2f},{p[1]:.2f}", hole=hole) for p in at]
    def check(s, lim=0.1):
        bad = []; W, H = SIZE[s.name]; holes = CASE["main" if s.name == "dock_main" else "front"]["holes_d2_4"]; R = 3.2 if s.name == "dock_main" else 2.6
        for i, h in enumerate(s.hand):
            for o in s.pads + s.hand[:i]:
                if h.net != o.net and h.L & o.L and h.gap(o) < lim - 1e-6: bad.append(f"{h.name} - {o.name} ({o.net}) {h.gap(o):.3f}")
                if h.hole and o.hole and o.a and math.dist(h.a, o.a) - (h.hole + o.hole) / 2 < 0.2 and h is not o: bad.append(f"holes {h.name} - {o.name} {math.dist(h.a, o.a):.2f}")
            for c in holes:
                if seg_pt(c, h.a, h.b) - h.r < R: bad.append(f"{h.name} too close to screw hole {c}")
            if min(h.a[0], h.b[0], h.a[1], h.b[1], W - h.a[0], W - h.b[0], H - h.a[1], H - h.b[1]) - h.r < 0.25: bad.append(f"{h.name} at the board edge")
        # every hand track end must sit on copper of its own net
        for t in s.tracks:
            for p in (t["pts"][0], t["pts"][-1]):
                if any(math.dist(p, q) < .01 for q in s.free): continue
                me = [h for h in s.hand if h.net == t["net"] and t["layer"] in h.L and not (seg_pt(p, h.a, h.b) < 1e-3 and any(math.dist(p, q) < 1e-3 for q in (h.a, h.b)) and any(math.dist(h.a, x) < 1e-3 and math.dist(h.b, y) < 1e-3 for x, y in zip(t["pts"], t["pts"][1:])))]
                if not any(o.net == t["net"] and t["layer"] in o.L and (inside(p, o.poly) or poly_seg(o.poly, p, p) < .05) for o in s.pads) and not any(seg_pt(p, h.a, h.b) <= h.r for h in me): bad.append(f"loose end {t['net']} {p}")
        return bad
    def stitch(s, net, skip=(), dia=0.5, wmax=0.4, clear=0.15, reach=2.2, keep=(), ok=()):
        """one via next to every pad of the net that has none on hand copper yet"""
        miss = []; W, H = SIZE[s.name]; holes = CASE["main" if s.name == "dock_main" else "front"]["holes_d2_4"]
        for o in [o for o in s.pads if o.net == net and not o.hole and o.name.split(".")[0] not in skip and o.name not in ok]:
            if any(h.net == net and h.hole and h.gap(o) < 0.7 and any(t.net == net and not t.hole and o.L & t.L and t.gap(o) < 0 and seg_pt(h.a, t.a, t.b) < 0.05 for t in s.hand) for h in s.hand): continue
            X, Y = [p[0] for p in o.poly], [p[1] for p in o.poly]; c = ((min(X) + max(X)) / 2, (min(Y) + max(Y)) / 2); w = min(wmax, max(X) - min(X), max(Y) - min(Y)); best = None
            nP = [q for q in s.pads if q.gap(o) < reach + 1]; nH = [h for h in s.hand if h.gap(o) < reach + 1]
            L = next(iter(o.L)); part = s.parts[o.name.split(".")[0]]
            for k in range(6, int(reach / .05)):
                for j in range(72):
                    a = j * math.pi / 36; v = (round(c[0] + k * .1 * math.cos(a), 2), round(c[1] + k * .1 * math.sin(a), 2)); V = Shape(net, s.CL, dia / 2, v, hole=.3); t = Shape(net, [L], w / 2, c, v)
                    if V.gap(o) < .12 or min(v[0], v[1], W - v[0], H - v[1]) - V.r < .3 or any(math.dist(v, q) - V.r < 3.25 for q in holes) or any(math.dist(v, q[:2]) - V.r < q[2] for q in keep): continue
                    if any(((q.net != net and (V.gap(q) < clear or (q.L & t.L and t.gap(q) < clear))) or (q.net == net and V.gap(q) < (.2 if q.hole else .1))) for q in nP): continue
                    if any((h.net != net and (V.gap(h) < clear or (h.L & t.L and t.gap(h) < clear))) or (h.hole and math.dist(h.a, v) < .55) for h in nH): continue
                    inbody = part.box[0] < v[0] < part.box[2] and part.box[1] < v[1] < part.box[3]; cost = k + (3 if inbody else 0) + min(abs(math.sin(2 * a)), 1)
                    if best is None or cost < best[0]: best = (cost, v)
                if best and k > best[0] + 4: break
            if not best: miss.append(o.name); continue
            s.T(net, round(w, 2), c, best[1], layer=L); s.V(net, best[1], dia=dia)
        return miss
def main_board(F):
    b = Board("dock_main", F); T, V, P = b.T, b.V, b.P; cx, cy = PLACE["dock_main"]["U101"][:2]; c = lambda x, y: (cx + x, cy + y); G, V3, V1, V5, RAW = "DOCK_GND", "DOCK_3V3", "DOCK_1V1", "DOCK_5V", "DOCK_VBUS_RAW"
    # 1. core regulator, as in Raspberry Pi's drawing
    T("VREG_LX", .2, "U101.48", c(2.0, 4.1), c(2.2, 4.35), c(2.2, 4.5)); T("VREG_LX", .3, c(2.2, 4.5), c(2.2, 7.2), c(2.6, 7.6), "L101.1")
    T(V3, .2, "U101.49", c(1.6, 4.8)); T(V3, .2, "U101.49", c(1.6, 2.6)); V(V3, c(1.6, 2.6))
    T(G, .2, "U101.47", c(2.4, 4.0), c(2.75, 4.6)); T(G, .6, "C_VIN.2", "C_VOUT.2"); T(G, .4, "C_VIN.2", c(3.65, 4.95)); T(G, .4, "C_VOUT.2", c(3.65, 6.1)); V(G, c(3.65, 4.95), c(3.65, 5.52), c(3.65, 6.1)); T(G, .4, c(3.65, 4.95), c(3.65, 6.1))
    T(V1, .6, "C_VOUT.1", c(1.4, 7.0), "L101.2"); T(V1, .5, "L101.2", c(1.2, 8.85)); T(V1, .4, c(1.2, 8.85), c(1.9, 8.85)); V(V1, c(1.2, 8.85), c(1.9, 8.85))
    T(V1, .15, "U101.50", c(1.2, 4.0), c(.88, 4.32), c(.88, 5.7), c(1.2, 6.02))
    T("VREG_AVDD", .15, "U101.46", c(2.8, 4.1), c(4.3, 4.1), "C_AVDD.1"); T("VREG_AVDD", .2, "C_AVDD.1", "R_AVDD.2")
    # 1.1 V to the three core pins: one track on the bottom to pin 39, then a ring on top between the pad row and the ground pad
    V(V1, c(2.62, .4)); T(V1, .4, c(1.2, 8.85), c(2.25, 7.8), c(2.25, .77), c(2.62, .4), layer=2)
    T(V1, .2, "U101.39", c(2.62, .4)); T(V1, .25, c(2.62, .4), c(2.0, .4), c(2.0, 2.0), c(-2.0, 2.0), c(-2.0, .8)); T(V1, .2, c(-2.0, .8), "U101.6"); T(V1, .25, c(2.0, .4), c(2.0, -2.0), c(0, -2.0)); T(V1, .2, c(0, -2.0), "U101.23")
    # 2. supply pins to their capacitors
    T(V3, .2, "U101.1", c(-4.3, 2.8), c(-4.7, 3.15)); T(V1, .2, "U101.6", c(-4.7, .85)); T(V3, .2, "U101.11", c(-4.7, -1.25)); T(V3, .2, "U101.20", c(-1.2, -4.2), c(-1.7, -4.7))
    T(V1, .2, "U101.23", c(0, -4.3), c(.3, -4.7)); T(V3, .2, "U101.30", c(2.8, -3.9), c(4.6, -4.2)); T(V3, .2, "U101.38", c(4.0, 0), c(4.6, -.2)); T(V1, .2, "U101.39", c(4.0, .4), c(4.6, .85))
    T(V3, .2, "U101.45", c(4.7, 2.7)); T(V3, .2, "U101.44", c(4.7, 2.45)); T(V3, .2, "U101.53", c(0, 4.0), c(-.1, 4.65)); T(V3, .2, "U101.54", c(-.4, 4.0), c(-.4, 4.65))
    V(G, *[c(x, y) for x in (-1.15, 0, 1.15) for y in (-1.15, 0, 1.15)])
    # 3. crystal
    T("XIN", .15, "U101.21", c(-.8, -5.35), c(-1.17, -5.72), c(-2.0, -5.72), c(-2.3, -6.1)); T("XIN", .15, "C_X1.1", c(-3.0, -6.5)); T("XOUT", .15, "U101.22", c(-.4, -5.42), c(-.1, -5.72), c(.35, -5.95), "R_XO.1"); T("XOUT_R", .15, "R_XO.2", c(-.4, -8.7)); T("XOUT_R", .15, "R_XO.2", "C_X2.1")
    # signals of the chip, led out of the pin rows and past the capacitors; the router goes on from there
    N = lambda p: b.parts["U101"].net(str(p)); S = lambda p, *q: T(N(p), .15, f"U101.{p}", *[c(*x) for x in q], open_end=True)
    S(2, (-7.0, 2.4)); S(3, (-7.0, 2.0)); S(7, (-4.1, .4), (-4.3, .22), (-6.9, .22), (-7.0, .3)); S(8, (-4.1, 0), (-4.25, -.15), (-6.9, -.15), (-7.0, -.2)); S(14, (-4.15, -2.4), (-4.45, -2.7), (-7.0, -2.7)); S(15, (-4.15, -2.8), (-4.4, -3.05), (-6.9, -3.05), (-7.0, -3.1))
    S(16, (-2.8, -3.9), (-2.92, -4.02), (-4.4, -4.02), (-4.6, -3.8)); S(17, (-2.4, -4.1), (-2.6, -4.3), (-4.4, -4.3), (-4.6, -4.5))
    for p, x, q in ((18, -2.0, (-2.0, -2.65)), (24, .4, (.46, -2.55)), (25, .8, (1.11, -2.55)), (26, 1.2, (1.76, -2.65)), (28, 2.0, (2.4, -2.65))): S(p, (x, -3.05), q); V(N(p), c(*q))
    T(V3, .2, "U101.20", c(-1.2, -2.65)); V(V3, c(-1.2, -2.65))
    S(29, (2.4, -5.6)); S(31, (4.1, -2.8), (4.15, -2.85), (6.8, -2.85), (6.9, -2.8), (7.2, -2.8)); S(32, (4.1, -2.4), (4.25, -2.55), (6.8, -2.55), (6.95, -2.4), (7.2, -2.4)); S(33, (4.1, -2.0), (4.35, -2.25), (6.7, -2.25), (6.95, -2.0), (7.2, -2.0)); S(34, (4.1, -1.6), (4.45, -1.95), (6.6, -1.95), (6.95, -1.6), (7.2, -1.6)); S(37, (4.2, -.4), (4.2, -1.3), (4.52, -1.62), (6.45, -1.62), (6.87, -1.2), (7.2, -1.2))
    # 4. USB pair
    T("RP_USB_DM", .15, "U101.51", c(.8, 3.97), c(.58, 4.19), c(.58, 5.95), c(.3, 6.23), "R104B.1"); T("RP_USB_DP", .15, "U101.52", c(.4, 3.97), c(.28, 4.09), c(.28, 5.5), c(.11, 5.67), c(-.85, 5.67), c(-1.1, 5.92), "R104A.1")
    DP, DM = "DOCK_USB_DP", "DOCK_USB_DM"; bp = P("J101.B6"); ap = P("J101.A6"); am = P("J101.A7"); bm = P("J101.B7")
    T(DP, .15, bp, (bp[0], 33.85), (ap[0], 33.85), ap); T(DM, .15, bm, (bm[0], 32.0), (bm[0] - .2, 31.8), (am[0], 31.8))
    T(DP, .18, bp, (bp[0], 31.32)); T(DP, .13, (bp[0], 31.32), (30.025, 31.1), (30.025, 28.4), (29.75, 28.0), "D102.1"); T(DM, .18, am, (am[0], 31.32)); T(DM, .13, (am[0], 31.32), (30.975, 31.1), (30.975, 28.4), (31.25, 28.0), "D102.3")
    T(DP, .18, "D102.1", (29.55, 26.6), (30.6, 25.55), (41.97, 25.55), (43.67, 23.85), (43.67, 19.5), (43.3, 19.13), "R104A.2"); T(DM, .18, "D102.3", (31.45, 26.4), (31.97, 25.88), (42.11, 25.88), (44.0, 23.99), (44.0, 19.5), (44.4, 19.1), "R104B.2")
    T("DOCK_USB_CC1", .2, "J101.A5", (32.25, 31.55), (32.6, 31.05), "R101A.1"); T("DOCK_USB_CC2", .2, "J101.B5", (29.25, 31.45), (28.6, 30.75), "R101B.1")
    V(V5, (30.5, 29.3)); T(V5, .3, "D102.5", (30.5, 29.3)); V(G, (30.5, 28.5)); T(G, .3, "D102.2", (30.5, 28.5))
    # 5. raw VBUS, only between J101, U106, its divider and C_OVP2
    T(RAW, .5, "J101.A4B9", (33.4, 31.8), (34.0, 31.2)); T(RAW, .8, (34.0, 31.2), (36.8, 31.2)); T(RAW, .5, (36.7, 31.2), "C_OVP2.1"); T(RAW, .5, "U106.4", "U106.5"); T(RAW, .3, "U106.5", "U106.2"); T(RAW, .25, (34.6, 31.2), (34.6, 28.5), "R_OVP2A.1")
    T(RAW, .5, "J101.B4A9", (28.45, 31.6), (27.75, 31.6)); V(RAW, (28.4, 31.6), (27.75, 31.6), (34.2, 31.2), (34.95, 31.2)); T(RAW, .8, (27.75, 31.6), (33.8, 31.6), (34.2, 31.2), (34.95, 31.2), layer=2)
    T("DOCK_OVP_MID", .2, "R_OVP2A.2", "R_OVP2B.1"); T("DOCK_OVP_FB", .2, "R_OVP2B.2", "U106.1"); T("DOCK_OVP_FB", .2, "R_OVP2B.2", "R_OVP2C.1")
    T(G, .5, "J101.A1B12", (35.1, 33.3)); T(G, .5, "J101.B1A12", (26.9, 33.3))      # ground pads to the shell posts
    # 6. 5 V and the 3.3 V regulator
    T(V5, .8, (39.45, 31.3), (39.45, 33.3), (40.0, 33.85)); T(V5, .5, "U106.3", (39.45, 31.3)); T(V5, .8, "C101A.1", (41.0, 33.9)); T(V5, .5, (41.0, 33.9), (41.15, 34.05), (41.15, 35.95), (41.4, 36.15), "U103.1"); T(V5, .5, (41.0, 33.9), (41.6, 34.15), "U103.3")
    V(V5, (39.45, 32.3)); T(V5, .3, (39.45, 32.3), (39.45, 29.9), (38.85, 29.3), (30.5, 29.3), layer=2)
    T(V3, .8, (44.5, 36.15), (46.4, 36.15)); T(V3, .5, "U103.5", (44.5, 36.15)); T(V3, .8, "C101B.1", (47.9, 36.15)); V(V3, (47.4, 36.15), (48.0, 36.15), (47.4, 36.75), (48.0, 36.75)); T(V3, .5, (47.4, 36.15), (47.4, 36.75), (48.0, 36.75), (48.0, 36.15))
    # 7. infrared
    A, R = "DOCK_IR_ANA", "DOCK_IR_VREF"; T(A, .25, "Q101.1", "U105.3"); T(A, .25, "R_DLD.2", (23.4, 14.6)); T(A, .2, "R_DLD.2", "R_DHYS.2"); T(R, .2, "U105.4", "R_DTH1.2"); T(R, .2, "R_DTH1.2", "R_DTH2.1"); T(V3, .25, "U105.5", "C_U105.1")
    T("DOCK_IR_LED_K", .4, "D101.2", (38.5, 16.3), (37.0, 14.8), (36.0, 14.4), "Q102.3"); T("DOCK_IR_LED_A", .4, "R_DIR.2", (39.25, 22.4), (38.6, 21.6), "D101.1")
    # 8. clock supply
    B = "DOCK_VBACKUP"; T(B, .25, "C_U104.1", "U104.2"); T(B, .25, "U104.3", (7.6, 27.0), (7.2, 26.6), (6.9, 26.6)); T(B, .25, "C_U104.1", (6.9, 24.7), "D104.1"); T(B, .25, (6.9, 24.7), (11.5, 24.7)); T(B, .25, "C_VBAT.1", (11.5, 24.7), "D103.1"); T(B, .25, "C_VBAT.1", (11.3, 26.3), (12.05, 27.1), (12.9, 27.1), (13.15, 27.5), "U107.6")
    # 9. one via per ground and 3.3 V pad
    lens = [(23.5, 19.5, 1.6), (38.5, 19.5, 1.6)]; m = b.stitch(G, skip=("U101",), keep=lens, ok=("J101.A1B12", "J101.B1A12")) + b.stitch(V3, skip=("U101",), keep=lens, ok=("C_VIN.1", "C_IO3.1"))
    return b, m
def ui_board(F):
    b = Board("dock_ui", F); V3 = "DOCK_3V3"      # 3.3 V leaves the cable plug as a thin stub, the router widens it
    b.T(V3, .25, "J201.2", (8.7, 2.2), layer=2, open_end=True); b.T(V3, .25, "J201.11", (13.3, 2.2), layer=2, open_end=True)
    return b, b.stitch("DOCK_GND", dia=.6, wmax=.5, reach=3)
if __name__ == "__main__":
    F = {k: v for f in sys.argv[1].split(",") for k, v in load(f).items()}; out = pathlib.Path(sys.argv[2]); n = 0
    for f in (main_board, ui_board):
        b, miss = f(F); bad = b.check(); n += len(bad) + len(miss); print(b.name, len(b.tracks), "tracks,", sum(len(v["at"]) for v in b.vias), "vias,", len(bad), "breaches; pads without a via:", miss); [print("  ", x) for x in bad]
        (out / f"hand_{b.name}.json").write_text(json.dumps(dict(board=b.name, tracks=b.tracks, vias=b.vias)))
    sys.exit(n > 0)
