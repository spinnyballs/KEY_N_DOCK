"""Routes the nets that hand_copper.py leaves open: two signal layers, 0.1 mm grid, 45 degree steps, negotiated rip-up. Works on the same model, so every clearance is known before drawing.
grid_route.py <main.epcb2,ui.epcb2> <out folder> dock_main|dock_ui    writes pre_<board>.json (hand copper + routed copper) for route_dock.py"""
import heapq, json, math, pathlib, sys, time
import numpy as np
from hand_copper import Board, Shape, main_board, ui_board, load, SIZE, CASE, inside, poly_seg
G, CLR, VD, VH = 0.1, 0.15, 0.5, 0.3
class Router:
    def __init__(s, b, widths, skip, avoid=()):
        s.b, s.w, s.skip = b, widths, set(skip); W, H = SIZE[b.name]; s.nx, s.ny = int(round(W / G)) + 1, int(round(H / G)) + 1; s.n = s.nx * s.ny; s.X, s.Y = np.meshgrid(np.arange(s.nx) * G, np.arange(s.ny) * G); s.holes = CASE["main" if b.name == "dock_main" else "front"]["holes_d2_4"]; s.R = 3.2 if b.name == "dock_main" else 2.6
        s.fixed = [(o, *s.field(o)) for o in b.pads + b.hand]; s.avoid = avoid; s.hist = np.zeros((2, s.ny, s.nx)); s.paths = {}
    def field(s, o, reach=0.75):
        """distance from the copper of a shape to the grid points around it"""
        P = o.poly or [o.a, o.b]; r = o.r + reach; x0, x1 = (max(0, int((f(p[0] for p in P) + d) / G)) for f, d in ((min, -r), (max, r))); y0, y1 = (max(0, int((f(p[1] for p in P) + d) / G)) for f, d in ((min, -r), (max, r))); sl = (slice(y0, y1 + 2), slice(x0, x1 + 2)); X, Y = s.X[sl], s.Y[sl]; D = np.full(X.shape, 9.0)
        for a, c in ([(P[i], P[i - 1]) for i in range(len(P))] if o.poly else [(o.a, o.b)]):
            dx, dy = c[0] - a[0], c[1] - a[1]; l = dx * dx + dy * dy; t = np.clip(((X - a[0]) * dx + (Y - a[1]) * dy) / l, 0, 1) if l else 0; D = np.minimum(D, np.hypot(X - a[0] - t * dx, Y - a[1] - t * dy))
        if o.poly:
            ins = np.zeros(X.shape, bool)
            for i in range(len(P)):
                a, c = P[i], P[i - 1]
                if a[1] != c[1]: ins ^= ((a[1] > Y) != (c[1] > Y)) & (X < (c[0] - a[0]) * (Y - a[1]) / (c[1] - a[1]) + a[0])
            D = np.where(ins, 0, D)
        return sl, D - o.r
    def hard(s, net, w):
        T = np.zeros((2, s.ny, s.nx), bool); V = np.zeros((s.ny, s.nx), bool); W, H = SIZE[s.b.name]; e = 0.3 + w / 2; ed = (s.X < e) | (s.Y < e) | (s.X > W - e) | (s.Y > H - e); T |= ed; e = .3 + VD / 2; V |= (s.X < e) | (s.Y < e) | (s.X > W - e) | (s.Y > H - e)
        for h in s.holes: d = np.hypot(s.X - h[0], s.Y - h[1]); T |= d < s.R + w / 2 + .03; V |= d < s.R + VD / 2 + .03
        for o, sl, D in s.fixed:
            if o.net != net:
                for i, L in enumerate((1, 2)):
                    if L in o.L: T[i][sl] |= D < w / 2 + CLR - 1e-6
                V[sl] |= D < VD / 2 + CLR - 1e-6
            else: V[sl] |= D < VD / 2 + .1 if o.poly else False
            if o.hole: V[sl] |= D < (.25 if o.poly else .5 - o.r)
        for x0, y0, x1, y1, L in s.avoid: m = (s.X > x0) & (s.X < x1) & (s.Y > y0) & (s.Y < y1); [T[L - 1].__ior__(m)]; V |= m
        return T, V
    def terminals(s, net):
        """groups of already joined copper of a net: list of (shapes, [(point, layers)])"""
        S = [o for o in s.b.pads + s.b.hand if o.net == net]; par = list(range(len(S)))
        def f(i):
            while par[i] != i: i = par[i]
            return i
        for i in range(len(S)):
            for j in range(i):
                if S[i].L & S[j].L and S[i].gap(S[j]) < -.02 or (S[i].poly and S[j].poly and S[i].name == S[j].name and 0): par[f(i)] = f(j)
        g = {}
        for i, o in enumerate(S):
            pts = [((min(p[0] for p in o.poly) + max(p[0] for p in o.poly)) / 2, (min(p[1] for p in o.poly) + max(p[1] for p in o.poly)) / 2)] if o.poly else [o.a, o.b]; g.setdefault(f(i), []).extend((p, sorted(o.L & {1, 2})) for p in pts)
        return list(g.values())
    def route(s, net, pres):
        w = s.w.get(net, .15); T, V = s.hard(net, w); occ = np.zeros((2, s.ny, s.nx)); ov = np.zeros((s.ny, s.nx))
        for m, P in s.paths.items():
            if m == net: continue
            for o, sl, D in P["f"]:
                for i, L in enumerate((1, 2)):
                    if L in o.L: occ[i][sl] += D < w / 2 + CLR - 1e-6
                ov[sl] += D < VD / 2 + CLR - 1e-6
                if o.hole: ov[sl] += 3 * (D < .5 - o.r)
        C = np.where(T, 1e9, 1 + s.hist + pres * occ).reshape(2, -1); CV = np.where(V, 1e9, 14 + pres * ov * 2 + s.hist.sum(0)).ravel(); c = [C[0].tolist(), C[1].tolist()]; cv = CV.tolist(); nx, n = s.nx, s.n
        groups = s.terminals(net); idx = lambda p: int(round(p[1] / G)) * nx + int(round(p[0] / G)); segs, vias, cost = [], [], 0; ex = {}
        def nodes(g):
            r = {}
            for p, L in g:
                for l in L: r.setdefault((l - 1) * n + idx(p), p)
            return r
        groups = [nodes(g) for g in groups]; cur = groups.pop(0)
        while groups:
            tgt = {k: i for i, g in enumerate(groups) for k in g}; tx = [k % n % nx for k in tgt]; ty = [k % n // nx for k in tgt]; bx0, bx1, by0, by1 = min(tx), max(tx), min(ty), max(ty)
            def h(k):
                x, y = k % n % nx, k % n // nx; dx = max(bx0 - x, 0, x - bx1); dy = max(by0 - y, 0, y - by1); return max(dx, dy) + .414 * min(dx, dy)
            dist = {k: 0.0 for k in cur}; prev = {}; q = [(h(k), k) for k in cur]; heapq.heapify(q); done = set(); hit = None
            while q:
                _, k = heapq.heappop(q)
                if k in done: continue
                done.add(k)
                if k in tgt: hit = k; break
                l, i = divmod(k, n); d0 = dist[k]; cl = c[l]
                for st, base in ((1, 1.0 if l == 0 else 1.25), (-1, 1.0 if l == 0 else 1.25), (nx, 1.25 if l == 0 else 1.0), (-nx, 1.25 if l == 0 else 1.0), (nx + 1, 1.5), (nx - 1, 1.5), (-nx + 1, 1.5), (-nx - 1, 1.5)):
                    j = i + st
                    if 0 <= j < n:
                        kk = l * n + j; e = cl[j]
                        if e >= 1e8 and kk not in tgt: continue
                        nd = d0 + base * min(e, 400)
                        if nd < dist.get(kk, 1e18): dist[kk] = nd; prev[kk] = k; heapq.heappush(q, (nd + h(kk), kk))
                kk = (1 - l) * n + i
                if cv[i] < 1e8 and d0 + cv[i] < dist.get(kk, 1e18): dist[kk] = d0 + cv[i]; prev[kk] = k; heapq.heappush(q, (dist[kk] + h(kk), kk))
            if hit is None: return None
            P = [hit]
            while P[-1] in prev: P.append(prev[P[-1]])
            cost += dist[hit]; pt = lambda k: (round(k % n % nx * G, 3), round(k % n // nx * G, 3)); g = groups.pop(tgt[hit]); run = [P[0]]
            def flush(run):
                if len(run) < 2: return
                L = run[0] // n + 1; q = [pt(run[0])]
                for a, m, z in zip(run, run[1:], run[2:]):
                    if m - a != z - m: q.append(pt(m))
                q.append(pt(run[-1])); segs.append((L, q))
            for a, z in zip(P, P[1:]):
                if a // n != z // n: flush(run); vias.append(pt(a)); run = [z]
                else: run.append(z)
            flush(run)
            for k, src in ((P[0], g), (P[-1], cur)):      # tie the grid point to the exact pad centre or track end
                if math.dist(pt(k), src[k]) > 1e-3: segs.append((k // n + 1, [src[k], pt(k)]))
            cur = {**cur, **g, **{k: pt(k) for k in P}}
        f = [Shape(net, [L], w / 2, a, z, name=f"{net} routed {a}") for L, q in segs for a, z in zip(q, q[1:])] + [Shape(net, s.b.CL, VD / 2, v, name=f"{net} routed via {v}", hole=VH) for v in vias]
        return dict(segs=segs, vias=vias, f=[(o, *s.field(o)) for o in f], w=w, cost=cost)
    def clash(s):
        bad = {}; N = list(s.paths)
        for i, a in enumerate(N):
            for m in N[:i]:
                for o, *_ in s.paths[a]["f"]:
                    for u, *_ in s.paths[m]["f"]:
                        if (o.L & u.L and o.gap(u) < CLR - .012) or (o.hole and u.hole and math.dist(o.a, u.a) < .5): bad.setdefault(a, set()).add(m); bad.setdefault(m, set()).add(a); p = ((o.a[0] + o.b[0]) / 2, (o.a[1] + o.b[1]) / 2); s.hits.append((p, o.L & u.L))
        return bad
    def run(s, passes=40):
        open_ = [k for k in {p.net for p in s.b.pads if p.net} - s.skip if len(s.terminals(k)) > 1]
        size = lambda k: (lambda P: max(p[0] for p in P) - min(p[0] for p in P) + max(p[1] for p in P) - min(p[1] for p in P))([p for g in s.terminals(k) for p, _ in g]); open_.sort(key=size); print(len(open_), "open nets:", " ".join(open_)); todo = open_; pres = 0.5
        for it in range(passes):
            t0 = time.time()
            for k in todo:
                s.paths.pop(k, None); r = s.route(k, pres)
                if r is None: print("no way at all for", k); s.dead = k; return False
                s.paths[k] = r
            s.hits = []; bad = s.clash(); print(f"pass {it}: rerouted {len(todo)}, nets in conflict {len(bad)}, vias {sum(len(p['vias']) for p in s.paths.values())}, {time.time() - t0:.0f} s", flush=True)
            if not bad: return True
            for (x, y), L in s.hits:
                for l in L & {1, 2}: iy, ix = int(round(y / G)), int(round(x / G)); s.hist[l - 1][max(0, iy - 2):iy + 3, max(0, ix - 2):ix + 3] += 0.6 if it < 8 else 4.0
            pres = min(pres * 1.6, 40); todo = [k for k in open_ if k in bad]
        return False
def finish(b, r, out):
    for k, p in r.paths.items():
        for L, q in p["segs"]: b.T(k, p["w"], *q, layer=L)
        if p["vias"]: b.V(k, *dict.fromkeys(p["vias"]))
    b.free = [q for t in b.tracks for q in (t["pts"][0], t["pts"][-1])]; bad = b.check(0.1); print("check of all copper at 0.1 mm (routed tracks keep 0.14):", len(bad)); [print("  ", x) for x in bad[:20]]
    left = [k for k in {p.net for p in b.pads if p.net} - r.skip if len(r.terminals(k)) > 1]; print("signal nets still open:", left)
    (out / f"pre_{b.name}.json").write_text(json.dumps(dict(board=b.name, tracks=b.tracks, vias=b.vias))); return len(bad) + len(left)
if __name__ == "__main__":
    F = {k: v for f in sys.argv[1].split(",") for k, v in load(f).items()}; out = pathlib.Path(sys.argv[2]); B = sys.argv[3]
    if B == "dock_main":
        b, m = main_board(F); assert not m and not b.check(), "hand copper is not clean"; cx, cy = b.parts["U101"].x, b.parts["U101"].y
        r = Router(b, dict(CR2032_POS=.25, VBAT_A=.25), ("DOCK_GND", "DOCK_3V3"), avoid=[(cx - 3.2, cy - 3.2, cx + 3.2, cy + 3.2, 1), (cx - 5.3, 0, cx + 3.4, cy - 5.6, 1), (cx - 3.4, 0, cx - .1, cy - 5.6, 2), (21, 15.3, 26, 23.7, 1), (21, 11.5, 24, 15.3, 2)])
    else:
        b, m = ui_board(F); assert not m and not b.check(); r = Router(b, {**{p.net: .2 for p in b.pads}, "DOCK_3V3": .4}, ("DOCK_GND",))
    ok = r.run(); sys.exit(finish(b, r, out) + (not ok))
