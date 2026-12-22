#!/usr/bin/env python3
"""Checks on the exported STLs that the CAD kernel can't answer. Run after dock_housing.py.

  python mesh_check.py walls      watertight, volume, wall thickness by ray casting
  python mesh_check.py assembly   can the front board get in and out through the open bottom?

Results go to out/mesh_check.json.
"""
from __future__ import annotations

import heapq
import json
import sys
from pathlib import Path

import numpy as np
import trimesh
from shapely import affinity, prepared
from shapely.ops import unary_union

HERE = Path(__file__).resolve().parent
OUT = HERE / "out"


def walls():
    res = {}
    rng = np.random.default_rng(1)
    for f in sorted((OUT / "stl").glob("*.stl")):
        m = trimesh.load(f)
        pts, fi = trimesh.sample.sample_surface(m, 6000, seed=1)
        n = m.face_normals[fi]
        org = pts - n * 1e-3
        loc, ri, _ = m.ray.intersects_location(org, -n, multiple_hits=False)
        t = np.full(len(pts), np.inf)
        t[ri] = np.linalg.norm(loc - org[ri], axis=1)
        thin = t < 1.0
        res[f.stem] = dict(watertight=bool(m.is_watertight), bodies=int(m.body_count), volume_mm3=round(float(m.volume), 1),
                           thinner_than_1mm_percent=round(100 * float(thin.mean()), 2),
                           p1_wall_mm=round(float(np.percentile(t[np.isfinite(t)], 1)), 2),
                           thin_spots=[[round(float(v), 1) for v in q] + [round(float(w), 2)]
                                       for q, w in sorted(zip(pts[thin], t[thin]), key=lambda x: x[1])[:: max(1, int(thin.sum() // 12))]][:12])
    del rng
    return res


def section(mesh, x):
    s = mesh.section(plane_origin=[x, 0, 0], plane_normal=[1, 0, 0])
    if s is None:
        return None
    polys = []
    loops = [np.asarray(d)[:, 1:] for d in s.discrete]
    from shapely.geometry import Polygon
    shape = None
    for lp in sorted((Polygon(q).buffer(0) for q in loops if len(q) > 3), key=lambda q: -q.area):
        shape = lp if shape is None else shape.symmetric_difference(lp)
        polys.append(lp)
    return shape


def assembly():
    """Search over (y, z, tilt) for a collision-free way out, on several cuts across the width at once."""
    shell = trimesh.load(OUT / "stl" / "shell.stl")
    moving = [trimesh.load(OUT / "stl_ref" / f"ref_{n}.stl") for n in ("ui", "module", "glass", "header", "ffc2", *(f"switch{i}" for i in range(1, 6)))]
    cuts = []
    for x in (-30.0, -28.0, -25.5, -23.0, -18.0, -13.0, -6.0, 0.0, 6.0, 13.0, 17.0, 22.6, 26.0, 28.0, 30.0):
        a = section(shell, x + 0.01)
        b = [q for q in (section(m, x + 0.01) for m in moving) if q is not None]
        if a is not None and b:
            cuts.append((prepared.prep(a.buffer(-0.05)), unary_union(b).simplify(0.02)))
    piv = (24.0, 22.0)
    DY, DZ, DA = 0.5, 0.5, 2.0

    def free(st):
        y, z, a = st[0] * DY, st[1] * DZ, st[2] * DA
        for fixed, mv in cuts:
            q = affinity.translate(affinity.rotate(mv, a, origin=piv), y, z)
            if fixed.intersects(q):
                return False
        return True
    start = (0, 0, 0)
    if not free(start):
        return dict(front_board_way_out="touches the case in its final place")
    # best-first: always continue from the lowest pose reached so far
    seen, prev, n = {start: True}, {}, 0
    heap = [(0.0, start)]
    while heap and n < 40000:
        _, st = heapq.heappop(heap)
        n += 1
        if st[1] * DZ < -34:
            path = [st]
            while path[-1] in prev:
                path.append(prev[path[-1]])
            path = path[::-1]
            tilt = [q[2] * DA for q in path]
            return dict(front_board_way_out="yes", steps=len(path), tilt_deg=[min(tilt), max(tilt)], searched=n,
                        path_yzt=[[q[0] * DY, q[1] * DZ, q[2] * DA] for q in path[:: max(1, len(path) // 12)]])
        for d in ((0, -1, 0), (0, 0, 1), (0, 0, -1), (1, 0, 0), (-1, 0, 0), (0, 1, 0), (1, -1, 0), (-1, -1, 0)):
            q = (st[0] + d[0], st[1] + d[1], st[2] + d[2])
            if q in seen or abs(q[0] * DY) > 25 or q[1] * DZ > 3 or abs(q[2] * DA) > 60:
                continue
            seen[q] = free(q)
            if seen[q]:
                prev[q] = st
                heapq.heappush(heap, (q[1] * DZ + 0.02 * abs(q[2] * DA) + 0.05 * abs(q[0] * DY), q))
    return dict(front_board_way_out="none found", searched=n, lowest_z_reached=min(k[1] * DZ for k, v in seen.items() if v))


if __name__ == "__main__":
    which = sys.argv[1:] or ["walls", "assembly"]
    f = OUT / "mesh_check.json"
    for w in which:
        r = {"walls": walls, "assembly": assembly}[w]()
        cur = json.loads(f.read_text()) if f.exists() else {}
        cur[w] = r
        f.write_text(json.dumps(cur, indent=1))
        print(w, json.dumps(r, indent=1))
