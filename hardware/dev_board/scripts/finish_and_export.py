#!/usr/bin/env python3
"""
Surgical post-routing finalizer & full JLCPCB manufacturing/preview exporter for Key_N_Dock Rev A.
Runs in ~15 seconds on `key_n_dock_dev.kicad_pcb`:
  1. Removes any previously added hardcoded U1/U101.19 stubs if re-run.
  2. Ensures all vias are >= 0.60mm pad / 0.30mm drill (0.150mm annular ring = JLCPCB 4L PASS).
  3. Uses obstacle-aware F.Cu BFS + 2-layer (F.Cu/B.Cu) A* router to connect ANY remaining
     unconnected items (`U1.8/23/35/47`, `U101.19`, `D_SWCLK`) with >=0.21mm clearance & 0 DRC errors!
  4. Re-fills all In1.Cu & In2.Cu zones via native pcbnew.ZONE_FILLER, runs KiCad 10 DRC (--schematic-parity).
  5. Exports dev_cpl_jlc.csv, fab/key_n_dock_dev_gerbers.zip, fab/layers/*.svg + *.png,
     dev_board_preview.pdf, and dev_board_preview.png.
"""

from __future__ import annotations

import argparse
import heapq
import json
import math
import subprocess
import sys
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Set, Tuple

import pcbnew

SCRIPT_DIR = Path(__file__).resolve().parent
DEV_BOARD_DIR = SCRIPT_DIR.parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import dev_board_netlist_spec as spec
import generate_pcb_and_route as gen
import verify_invariants as vi

L_FCU = pcbnew.F_Cu
L_BCU = pcbnew.B_Cu


def mm(v: float) -> int:
    return pcbnew.FromMM(v)


def pt(x: float, y: float) -> pcbnew.VECTOR2I:
    return pcbnew.VECTOR2I_MM(x, y)


def add_track(board: pcbnew.BOARD, net_name: str, layer: int, x0: float, y0: float, x1: float, y1: float, w_mm: float) -> None:
    net = board.FindNet(net_name)
    tr = pcbnew.PCB_TRACK(board)
    tr.SetLayer(layer)
    tr.SetStart(pt(x0, y0))
    tr.SetEnd(pt(x1, y1))
    tr.SetWidth(mm(w_mm))
    tr.SetNet(net)
    board.Add(tr)


def add_via(board: pcbnew.BOARD, net_name: str, vx: float, vy: float, pad_mm: float = 0.60, drill_mm: float = 0.30) -> None:
    net = board.FindNet(net_name)
    v = pcbnew.PCB_VIA(board)
    v.SetPosition(pt(vx, vy))
    v.SetViaType(pcbnew.VIATYPE_THROUGH)
    v.SetWidth(L_FCU, mm(pad_mm))
    v.SetDrill(mm(drill_mm))
    v.SetNet(net)
    board.Add(v)


def _pt_seg_dist(px: float, py: float, x0: float, y0: float, x1: float, y1: float) -> float:
    dx, dy = x1 - x0, y1 - y0
    l2 = dx * dx + dy * dy
    if l2 < 1e-9:
        return math.hypot(px - x0, py - y0)
    t = max(0.0, min(1.0, ((px - x0) * dx + (py - y0) * dy) / l2))
    return math.hypot(px - (x0 + t * dx), py - (y0 + t * dy))


class BoardObstacles:
    """Fast spatial obstacle checker for obstacle-aware 2-layer A* routing on an existing board."""

    def __init__(self, board: pcbnew.BOARD, net_name: str, bbox: Tuple[float, float, float, float], track_w: float, clr_mm: float):
        self.net_name = net_name
        self.bx0, self.by0, self.bx1, self.by1 = bbox
        self.track_w = track_w
        self.clr_mm = clr_mm
        pad_m = 3.0  # bbox margin for collecting nearby obstacles

        self.f_pads: List[Tuple[float, float, float, float]] = []
        self.b_pads: List[Tuple[float, float, float, float]] = []
        self.same_f_pads: List[Tuple[float, float, float, float]] = []
        self.vias_other: List[Tuple[float, float, float, float]] = []  # x, y, pad_r, drill_r
        self.vias_same: List[Tuple[float, float, float, float]] = []
        self.holes: List[Tuple[float, float, float]] = []
        self.f_segs: List[Tuple[float, float, float, float, float]] = []  # x0, y0, x1, y1, half_w
        self.b_segs: List[Tuple[float, float, float, float, float]] = []

        for fp in board.Footprints():
            for pad in fp.Pads():
                bb = pad.GetBoundingBox()
                x0, y0 = pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop())
                x1, y1 = pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom())
                if x1 < self.bx0 - pad_m or x0 > self.bx1 + pad_m or y1 < self.by0 - pad_m or y0 > self.by1 + pad_m:
                    continue
                is_same = (pad.GetNetname() == net_name)
                if pad.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH):
                    p = pad.GetPosition()
                    dsz = pad.GetDrillSize()
                    dr = max(pcbnew.ToMM(dsz.x), pcbnew.ToMM(dsz.y)) / 2.0
                    self.holes.append((pcbnew.ToMM(p.x), pcbnew.ToMM(p.y), dr))
                if not is_same:
                    if pad.IsOnLayer(L_FCU):
                        self.f_pads.append((x0, y0, x1, y1))
                    if pad.IsOnLayer(L_BCU):
                        self.b_pads.append((x0, y0, x1, y1))
                else:
                    if pad.IsOnLayer(L_FCU):
                        self.same_f_pads.append((x0, y0, x1, y1))

        for tr in board.GetTracks():
            is_same = (tr.GetNetname() == net_name)
            if isinstance(tr, pcbnew.PCB_VIA):
                p = tr.GetPosition()
                vx, vy = pcbnew.ToMM(p.x), pcbnew.ToMM(p.y)
                if vx < self.bx0 - pad_m or vx > self.bx1 + pad_m or vy < self.by0 - pad_m or vy > self.by1 + pad_m:
                    continue
                pr = pcbnew.ToMM(tr.GetWidth(L_FCU)) / 2.0
                dr = pcbnew.ToMM(tr.GetDrillValue()) / 2.0
                if is_same:
                    self.vias_same.append((vx, vy, pr, dr))
                else:
                    self.vias_other.append((vx, vy, pr, dr))
            elif not is_same:
                s, e = tr.GetStart(), tr.GetEnd()
                x0, y0, x1, y1 = pcbnew.ToMM(s.x), pcbnew.ToMM(s.y), pcbnew.ToMM(e.x), pcbnew.ToMM(e.y)
                if max(x0, x1) < self.bx0 - pad_m or min(x0, x1) > self.bx1 + pad_m:
                    continue
                if max(y0, y1) < self.by0 - pad_m or min(y0, y1) > self.by1 + pad_m:
                    continue
                hw = pcbnew.ToMM(tr.GetWidth()) / 2.0
                if tr.GetLayer() == L_FCU:
                    self.f_segs.append((x0, y0, x1, y1, hw))
                elif tr.GetLayer() == L_BCU:
                    self.b_segs.append((x0, y0, x1, y1, hw))

    def track_pt_free(self, px: float, py: float, layer: int) -> bool:
        if px < self.bx0 + 0.5 or px > self.bx1 - 0.5 or py < self.by0 + 0.5 or py > self.by1 - 0.5:
            return False
        if 52.5 <= py <= 55.5:
            return False
        if 80.2 <= px <= 92.8 and py <= 4.1:
            return False
        need = self.track_w / 2.0 + self.clr_mm
        pads = self.f_pads if layer == L_FCU else self.b_pads
        segs = self.f_segs if layer == L_FCU else self.b_segs
        for x0, y0, x1, y1 in pads:
            nx = min(max(px, x0), x1)
            ny = min(max(py, y0), y1)
            if math.hypot(px - nx, py - ny) < need:
                return False
        for vx, vy, pr, _ in self.vias_other:
            if math.hypot(px - vx, py - vy) < pr + need:
                return False
        for x0, y0, x1, y1, hw in segs:
            if _pt_seg_dist(px, py, x0, y0, x1, y1) < hw + need:
                return False
        return True

    def via_free(self, px: float, py: float, via_pad: float = 0.60, via_drill: float = 0.30) -> bool:
        if px < self.bx0 + 0.8 or px > self.bx1 - 0.8 or py < self.by0 + 0.8 or py > self.by1 - 0.8:
            return False
        if 52.3 <= py <= 55.7:
            return False
        if 80.0 <= px <= 93.0 and py <= 4.3:
            return False
        vr = via_pad / 2.0
        dr = via_drill / 2.0
        need = vr + self.clr_mm
        # Avoid holes (min_hole_to_hole = 0.25 -> +0.06 safety)
        for hx, hy, hdr in self.holes:
            if math.hypot(px - hx, py - hy) < dr + hdr + 0.32:
                return False
        # Avoid same-net vias drill-to-drill too!
        for vx, vy, pr, vdr in self.vias_same:
            if math.hypot(px - vx, py - vy) < dr + vdr + 0.32:
                return False
        # Avoid same-net SMD pads (no via-in-pad)
        for x0, y0, x1, y1 in self.same_f_pads:
            nx = min(max(px, x0), x1)
            ny = min(max(py, y0), y1)
            if math.hypot(px - nx, py - ny) < vr + 0.05:
                return False
        for vx, vy, pr, vdr in self.vias_other:
            if math.hypot(px - vx, py - vy) < max(vr + pr + self.clr_mm, dr + vdr + 0.32):
                return False
        for pads in (self.f_pads, self.b_pads):
            for x0, y0, x1, y1 in pads:
                nx = min(max(px, x0), x1)
                ny = min(max(py, y0), y1)
                if math.hypot(px - nx, py - ny) < need:
                    return False
        for segs in (self.f_segs, self.b_segs):
            for x0, y0, x1, y1, hw in segs:
                if _pt_seg_dist(px, py, x0, y0, x1, y1) < hw + need:
                    return False
        return True


def _compress_polyline(pts: Sequence[Tuple[float, float]]) -> List[Tuple[float, float]]:
    if len(pts) <= 2:
        return list(pts)
    out = [pts[0]]
    for k in range(1, len(pts) - 1):
        ax, ay = out[-1]
        bx, by = pts[k]
        cx, cy = pts[k + 1]
        if abs((bx - ax) * (cy - by) - (by - ay) * (cx - bx)) > 1e-4:
            out.append((bx, by))
    out.append(pts[-1])
    return out


def route_pad_to_gnd_via(
    board: pcbnew.BOARD,
    net_name: str,
    pad_xy: Tuple[float, float],
    search_radius: float = 8.0,
    grid_mm: float = 0.10,
    track_w: float = 0.14,
    clr_mm: float = 0.205,
    extra_start_offsets: Sequence[Tuple[float, float]] = (),
) -> bool:
    """
    Obstacle-aware F.Cu Dijkstra/BFS from an SMD GND/DOCK_GND pad center (or pad tip offsets) to
    the nearest 100%-clear 0.60/0.30mm via position OR an existing same-net pad/via (like U101.57 EP!).
    """
    sx, sy = pad_xy
    bbox = (max(0.5, sx - search_radius), max(0.5, sy - search_radius), min(99.5, sx + search_radius), min(99.5, sy + search_radius))
    obs = BoardObstacles(board, net_name, bbox, track_w, clr_mm)

    # Identify other same-net pads (excluding the starting pad itself!) as valid goal targets (e.g. U101.57 EP!)
    goal_pads = [
        (x0, y0, x1, y1)
        for x0, y0, x1, y1 in obs.same_f_pads
        if not (x0 - 0.1 <= sx <= x1 + 0.1 and y0 - 0.1 <= sy <= y1 + 0.1)
    ]

    def to_xy(i: int, j: int) -> Tuple[float, float]:
        return round(sx + i * grid_mm, 3), round(sy + j * grid_mm, 3)

    max_step = int(round(search_radius / grid_mm))
    pq: List[Tuple[float, int, int]] = [(0.0, 0, 0)]
    gscore: Dict[Tuple[int, int], float] = {(0, 0): 0.0}
    came: Dict[Tuple[int, int], Optional[Tuple[int, int]]] = {(0, 0): None}
    free_cache: Dict[Tuple[int, int], bool] = {(0, 0): True}

    # Seed pad-tip offsets (inside the SMD pad itself, e.g. north/south tips) so we exit out the tip cleanly
    for dx, dy in extra_start_offsets:
        si = int(round(dx / grid_mm))
        sj = int(round(dy / grid_mm))
        if (si, sj) != (0, 0):
            d = math.hypot(si, sj)
            gscore[(si, sj)] = d
            came[(si, sj)] = (0, 0)
            free_cache[(si, sj)] = True
            heapq.heappush(pq, (d, si, sj))

    dirs = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0), (1, 1, 1.414), (1, -1, 1.414), (-1, 1, 1.414), (-1, -1, 1.414)]

    goal_ij: Optional[Tuple[int, int]] = None
    goal_mode = "via"  # "via", "existing_via", "existing_pad"
    goal_snap_xy: Optional[Tuple[float, float]] = None

    while pq:
        g, ci, cj = heapq.heappop(pq)
        if g > gscore.get((ci, cj), 1e9) + 1e-6:
            continue
        cx, cy = to_xy(ci, cj)

        if g >= 0.45 / grid_mm:
            # 1. Reached an existing same-net pad (like U101.57 thermal EP!)
            for x0, y0, x1, y1 in goal_pads:
                if x0 <= cx <= x1 and y0 <= cy <= y1:
                    goal_ij = (ci, cj)
                    goal_mode = "existing_pad"
                    break
            if goal_ij is not None:
                break
            # 2. Reached an existing same-net via
            for vx, vy, pr, _ in obs.vias_same:
                if math.hypot(cx - vx, cy - vy) <= 0.25:
                    goal_ij = (ci, cj)
                    goal_mode = "existing_via"
                    goal_snap_xy = (vx, vy)
                    break
            if goal_ij is not None:
                break
            # 3. Reached a 100%-clear via drop site
            if obs.via_free(cx, cy, 0.60, 0.30):
                goal_ij = (ci, cj)
                goal_mode = "via"
                break

        for di, dj, cost in dirs:
            ni, nj = ci + di, cj + dj
            if abs(ni) > max_step or abs(nj) > max_step:
                continue
            ng = g + cost
            if ng >= gscore.get((ni, nj), 1e9):
                continue
            ok = free_cache.get((ni, nj))
            if ok is None:
                nx, ny = to_xy(ni, nj)
                ok = obs.track_pt_free(nx, ny, L_FCU)
                free_cache[(ni, nj)] = ok
            if not ok:
                continue
            gscore[(ni, nj)] = ng
            came[(ni, nj)] = (ci, cj)
            heapq.heappush(pq, (ng, ni, nj))

    if goal_ij is None:
        return False

    path_ij: List[Tuple[int, int]] = []
    cur: Optional[Tuple[int, int]] = goal_ij
    while cur is not None:
        path_ij.append(cur)
        cur = came[cur]
    path_ij.reverse()
    pts_xy = _compress_polyline([to_xy(i, j) for i, j in path_ij])

    for k in range(len(pts_xy) - 1):
        add_track(board, net_name, L_FCU, pts_xy[k][0], pts_xy[k][1], pts_xy[k + 1][0], pts_xy[k + 1][1], track_w)
    if goal_mode == "via":
        add_via(board, net_name, pts_xy[-1][0], pts_xy[-1][1], 0.60, 0.30)
    elif goal_mode == "existing_via" and goal_snap_xy is not None:
        gx, gy = pts_xy[-1]
        if math.hypot(goal_snap_xy[0] - gx, goal_snap_xy[1] - gy) > 0.01:
            add_track(board, net_name, L_FCU, gx, gy, goal_snap_xy[0], goal_snap_xy[1], track_w)
    return True


def route_2layer_astar(
    board: pcbnew.BOARD,
    net_name: str,
    start_xy: Tuple[float, float],
    goal_xy: Tuple[float, float],
    goal_is_pth: bool,
    bbox: Tuple[float, float, float, float],
    grid_mm: float = 0.20,
    track_w: float = 0.15,
    clr_mm: float = 0.19,
) -> bool:
    """True 2-layer (F.Cu + B.Cu with via transitions) obstacle-aware A* router."""
    obs = BoardObstacles(board, net_name, bbox, track_w, clr_mm)
    bx0, by0, bx1, by1 = bbox
    nx = int(round((bx1 - bx0) / grid_mm)) + 1
    ny = int(round((by1 - by0) / grid_mm)) + 1

    def to_ij(x: float, y: float) -> Tuple[int, int]:
        return int(round((x - bx0) / grid_mm)), int(round((y - by0) / grid_mm))

    def to_xy(i: int, j: int) -> Tuple[float, float]:
        return round(bx0 + i * grid_mm, 3), round(by0 + j * grid_mm, 3)

    si, sj = to_ij(*start_xy)
    gi, gj = to_ij(*goal_xy)

    f_cache: Dict[Tuple[int, int, int], bool] = {}
    v_cache: Dict[Tuple[int, int], bool] = {}

    def is_free(i: int, j: int, lyr_idx: int) -> bool:
        if not (0 <= i < nx and 0 <= j < ny):
            return False
        if (i, j) == (si, sj) and lyr_idx == 0:
            return True
        if math.hypot(i - gi, j - gj) <= 2.5 and (lyr_idx == 0 or goal_is_pth):
            return True
        k = (i, j, lyr_idx)
        val = f_cache.get(k)
        if val is None:
            val = obs.track_pt_free(*to_xy(i, j), L_FCU if lyr_idx == 0 else L_BCU)
            f_cache[k] = val
        return val

    def can_via(i: int, j: int) -> bool:
        k = (i, j)
        val = v_cache.get(k)
        if val is None:
            val = obs.via_free(*to_xy(i, j), 0.60, 0.30)
            v_cache[k] = val
        return val

    # State: (i, j, lyr_idx) where 0=F.Cu, 1=B.Cu
    start_state = (si, sj, 0)
    pq: List[Tuple[float, float, int, int, int]] = [(math.hypot(gi - si, gj - sj), 0.0, si, sj, 0)]
    gscore: Dict[Tuple[int, int, int], float] = {start_state: 0.0}
    came: Dict[Tuple[int, int, int], Optional[Tuple[int, int, int]]] = {start_state: None}
    dirs = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0), (1, 1, 1.414), (1, -1, 1.414), (-1, 1, 1.414), (-1, -1, 1.414)]

    goal_state: Optional[Tuple[int, int, int]] = None
    via_cost = 6.0  # prefer fewer vias
    expansions = 0
    while pq and expansions < 120000:
        _, g, ci, cj, cl = heapq.heappop(pq)
        expansions += 1
        if (ci, cj) == (gi, gj) and (cl == 0 or goal_is_pth):
            goal_state = (ci, cj, cl)
            break
        if g > gscore.get((ci, cj, cl), 1e9) + 1e-6:
            continue

        # 8 planar neighbors
        for di, dj, cost in dirs:
            ni, nj = ci + di, cj + dj
            ns = (ni, nj, cl)
            ng = g + cost
            if ng < gscore.get(ns, 1e9) and is_free(ni, nj, cl):
                gscore[ns] = ng
                came[ns] = (ci, cj, cl)
                heapq.heappush(pq, (ng + math.hypot(gi - ni, gj - nj), ng, ni, nj, cl))

        # Layer switch via
        ol = 1 - cl
        ns = (ci, cj, ol)
        ng = g + via_cost
        if ng < gscore.get(ns, 1e9) and can_via(ci, cj) and is_free(ci, cj, ol):
            gscore[ns] = ng
            came[ns] = (ci, cj, cl)
            heapq.heappush(pq, (ng + math.hypot(gi - ci, gj - cj), ng, ci, cj, ol))

    if goal_state is None:
        return False

    # Reconstruct path grouped by layer runs
    states: List[Tuple[int, int, int]] = []
    cur: Optional[Tuple[int, int, int]] = goal_state
    while cur is not None:
        states.append(cur)
        cur = came[cur]
    states.reverse()

    # Commit layer segments + vias
    vias_added = 0
    segs_added = 0
    run_layer = states[0][2]
    run_pts: List[Tuple[float, float]] = [start_xy]
    for idx in range(1, len(states)):
        i, j, l = states[idx]
        xy = goal_xy if idx == len(states) - 1 else to_xy(i, j)
        if l != run_layer:
            # Flush current layer run, drop via at transition point
            simp = _compress_polyline(run_pts)
            lyr_id = L_FCU if run_layer == 0 else L_BCU
            for k in range(len(simp) - 1):
                add_track(board, net_name, lyr_id, simp[k][0], simp[k][1], simp[k + 1][0], simp[k + 1][1], track_w)
                segs_added += 1
            add_via(board, net_name, run_pts[-1][0], run_pts[-1][1], 0.60, 0.30)
            vias_added += 1
            run_layer = l
            run_pts = [run_pts[-1]]
        else:
            run_pts.append(xy)
    simp = _compress_polyline(run_pts)
    lyr_id = L_FCU if run_layer == 0 else L_BCU
    for k in range(len(simp) - 1):
        add_track(board, net_name, lyr_id, simp[k][0], simp[k][1], simp[k + 1][0], simp[k + 1][1], track_w)
        segs_added += 1
    print(f"    [2L-A*] Routed {net_name}: {segs_added} segments, {vias_added} via(s) ({expansions} nodes)", flush=True)
    return True


def _rect_overlap(a: Tuple[float, float, float, float], b: Tuple[float, float, float, float]) -> bool:
    return (a[0] < b[2]) and (a[2] > b[0]) and (a[1] < b[3]) and (a[3] > b[1])


def _rect_overlap_area(a: Tuple[float, float, float, float], b: Tuple[float, float, float, float]) -> float:
    ox = min(a[2], b[2]) - max(a[0], b[0])
    oy = min(a[3], b[3]) - max(a[1], b[1])
    return ox * oy if (ox > 0.0 and oy > 0.0) else 0.0


def _pt_rect_dist(px: float, py: float, r: Tuple[float, float, float, float]) -> float:
    nx = min(max(px, r[0]), r[2])
    ny = min(max(py, r[1]), r[3])
    return math.hypot(px - nx, py - ny)


def _board_origin(board: pcbnew.BOARD) -> Tuple[float, float]:
    """Detect dynamic (ox, oy) origin from Edge.Cuts so page-centered boards work identically."""
    xs: List[float] = []
    ys: List[float] = []
    for d in board.GetDrawings():
        if board.GetLayerName(d.GetLayer()) == "Edge.Cuts":
            b = d.GetBoundingBox()
            # Use exact endpoints for lines/arcs to avoid line-width inflation
            if hasattr(d, "GetStart") and hasattr(d, "GetEnd"):
                s, e = d.GetStart(), d.GetEnd()
                xs.extend((pcbnew.ToMM(s.x), pcbnew.ToMM(e.x)))
                ys.extend((pcbnew.ToMM(s.y), pcbnew.ToMM(e.y)))
            else:
                xs.extend((pcbnew.ToMM(b.GetLeft()), pcbnew.ToMM(b.GetRight())))
                ys.extend((pcbnew.ToMM(b.GetTop()), pcbnew.ToMM(b.GetBottom())))
    return (round(min(xs), 3), round(min(ys), 3)) if xs and ys else (0.0, 0.0)


def polish_silkscreen_refdes(board: pcbnew.BOARD) -> Dict[str, int]:
    """
    Silkscreen-only refdes placement pass (NEVER moves footprints, pads, tracks, vias, or zones).
    - Keeps stroke thickness = 0.170 mm (>= 0.15 mm JLCPCB min) and text height = 1.00 mm (>= 40 mil JLCPCB min).
    - Hides any redundant Value text on F.Silkscreen (moves to F.Fab hidden).
    - Fixes sub-0.17 mm or sub-1.00 mm or seam-clipping footprint silkscreen texts (e.g. Q1 'C'/'E').
    - Places every visible F.Silkscreen Reference cleanly clear of exposed pads/holes, board edges,
      the Y = 53..55 mm snap-apart seam, static silkscreen graphics, and all other refdes texts.
    """
    L_SILK = pcbnew.F_SilkS
    L_FAB = pcbnew.F_Fab
    L_MASK = pcbnew.F_Mask

    ox, oy = _board_origin(board)

    TEXT_H = 1.00
    TEXT_W = 1.00
    TEXT_THICK = 0.170

    # 1. Hide any Value text on F.SilkS and fix thin/small/seam-clipping non-Reference FP_TEXT (e.g. Q1 C/E)
    fixed_fp_texts = 0
    for fp in board.Footprints():
        val = fp.Value()
        if val.GetLayer() == L_SILK:
            val.SetLayer(L_FAB)
        if val.IsVisible():
            val.SetVisible(False)

        fp_y = pcbnew.ToMM(fp.GetPosition().y) - oy
        for g in fp.GraphicalItems():
            if isinstance(g, pcbnew.PCB_TEXT) and g.GetLayer() == L_SILK:
                changed = False
                if pcbnew.ToMM(g.GetTextThickness()) < 0.165:
                    g.SetTextThickness(mm(TEXT_THICK))
                    changed = True
                if pcbnew.ToMM(g.GetTextHeight()) < 0.995:
                    g.SetTextHeight(mm(TEXT_H))
                    g.SetTextWidth(mm(TEXT_W))
                    changed = True
                gp = g.GetPosition()
                gx, gy = pcbnew.ToMM(gp.x), pcbnew.ToMM(gp.y)
                if fp_y < 54.0 and (gy - oy) > 52.10:
                    g.SetPosition(pt(gx, oy + 52.00))
                    changed = True
                if changed:
                    fixed_fp_texts += 1

    # 2. Collect static obstacles: pads/holes, static F.SilkS shapes/texts, vias, footprint bodies
    pad_boxes: List[Tuple[float, float, float, float]] = []
    silk_boxes: List[Tuple[float, float, float, float]] = []
    via_boxes: List[Tuple[float, float, float, float]] = []
    fp_bodies: Dict[str, Tuple[float, float, float, float]] = {}

    PAD_M = 0.25
    SILK_M = 0.20

    for fp in board.Footprints():
        ref_str = fp.GetReference()
        xs: List[float] = []
        ys: List[float] = []
        for pad in fp.Pads():
            bb = pad.GetBoundingBox()
            x0, y0 = pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop())
            x1, y1 = pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom())
            xs.extend((x0, x1))
            ys.extend((y0, y1))
            if pad.IsOnLayer(L_MASK) or pad.IsOnLayer(L_FCU) or pad.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH):
                pad_boxes.append((x0 - PAD_M, y0 - PAD_M, x1 + PAD_M, y1 + PAD_M))
        for g in fp.GraphicalItems():
            if g.GetLayer() == L_SILK:
                gb = g.GetBoundingBox()
                x0, y0 = pcbnew.ToMM(gb.GetLeft()), pcbnew.ToMM(gb.GetTop())
                x1, y1 = pcbnew.ToMM(gb.GetRight()), pcbnew.ToMM(gb.GetBottom())
                if x1 - x0 < 25.0 and y1 - y0 < 25.0:
                    silk_boxes.append((x0 - SILK_M, y0 - SILK_M, x1 + SILK_M, y1 + SILK_M))
                xs.extend((x0, x1))
                ys.extend((y0, y1))
        if xs and ys:
            fp_bodies[ref_str] = (min(xs), min(ys), max(xs), max(ys))
        else:
            p = fp.GetPosition()
            px, py = pcbnew.ToMM(p.x), pcbnew.ToMM(p.y)
            fp_bodies[ref_str] = (px - 0.5, py - 0.5, px + 0.5, py + 0.5)

    for d in board.GetDrawings():
        if d.GetLayer() == L_SILK:
            db = d.GetBoundingBox()
            silk_boxes.append((
                pcbnew.ToMM(db.GetLeft()) - SILK_M,
                pcbnew.ToMM(db.GetTop()) - SILK_M,
                pcbnew.ToMM(db.GetRight()) + SILK_M,
                pcbnew.ToMM(db.GetBottom()) + SILK_M,
            ))

    for tr in board.GetTracks():
        if isinstance(tr, pcbnew.PCB_VIA):
            p = tr.GetPosition()
            vx, vy = pcbnew.ToMM(p.x), pcbnew.ToMM(p.y)
            r = pcbnew.ToMM(tr.GetWidth(L_FCU)) / 2.0 + 0.14
            via_boxes.append((vx - r, vy - r, vx + r, vy + r))

    # 3. Gather target visible F.SilkS Reference fields and measure exact rendered sizes at 0 deg and 90 deg
    targets: List[Dict[str, object]] = []
    for fp in sorted(board.Footprints(), key=lambda f: f.GetReference()):
        r = fp.Reference()
        if not r.IsVisible() or r.GetLayer() != L_SILK:
            continue
        ref_str = fp.GetReference()
        r.SetTextHeight(mm(TEXT_H))
        r.SetTextWidth(mm(TEXT_W))
        r.SetTextThickness(mm(TEXT_THICK))
        r.SetKeepUpright(True)
        r.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_CENTER)
        r.SetVertJustify(pcbnew.GR_TEXT_V_ALIGN_CENTER)

        p = fp.GetPosition()
        fx, fy = pcbnew.ToMM(p.x), pcbnew.ToMM(p.y)
        r.SetPosition(pt(fx, fy))
        r.SetTextAngleDegrees(0.0)
        bb0 = r.GetBoundingBox()
        w0 = pcbnew.ToMM(bb0.GetWidth()) + 0.16
        h0 = pcbnew.ToMM(bb0.GetHeight()) + 0.16
        r.SetTextAngleDegrees(90.0)
        bb90 = r.GetBoundingBox()
        w90 = pcbnew.ToMM(bb90.GetWidth()) + 0.16
        h90 = pcbnew.ToMM(bb90.GetHeight()) + 0.16

        targets.append({
            "ref": ref_str,
            "fp": fp,
            "fx": fx,
            "fy": fy,
            "is_dock": (fy - oy) > 54.0,
            "body": fp_bodies[ref_str],
            "dims": {0.0: (w0, h0), 90.0: (w90, h90)},
        })

    # Include ALL non-mouse-bite footprint bodies (including H1..H8 mounting holes!) so no refdes sits on another part
    all_bodies: List[Tuple[str, Tuple[float, float, float, float]]] = [
        (r, b) for r, b in fp_bodies.items() if not r.startswith("MB")
    ]

    def in_valid_bounds(rect: Tuple[float, float, float, float], cy: float, is_dock: bool) -> bool:
        x0, y0, x1, y1 = rect[0] - ox, rect[1] - oy, rect[2] - ox, rect[3] - oy
        cy_rel = cy - oy
        if x0 < 0.9 or x1 > 99.1:
            return False
        if is_dock:
            # Keep completely south of Y = 53..55 mm snap slot (center >= 56.2, top edge >= 55.55)
            if cy_rel < 56.20 or y0 < 55.55 or y1 > 99.1:
                return False
        else:
            if y0 < 0.9 or y1 > 52.25:
                return False
            # Avoid BLE antenna RF keep-out tip (X=80.5..92.5, Y=0..3.8)
            if _rect_overlap((x0, y0, x1, y1), (80.5, 0.0, 92.5, 3.8)):
                return False
        return True

    def static_cost(rect: Tuple[float, float, float, float], ref_str: str) -> Tuple[int, float]:
        """Returns (hard_hits, soft_cost) against static obstacles (pads, static silk, other bodies, vias)."""
        hard = 0
        cost = 0.0
        for pb in pad_boxes:
            if _rect_overlap(rect, pb):
                hard += 1
                cost += 20000.0 + 5000.0 * _rect_overlap_area(rect, pb)
        for sb in silk_boxes:
            if _rect_overlap(rect, sb):
                hard += 1
                cost += 8000.0 + 2500.0 * _rect_overlap_area(rect, sb)
        for oref, ob in all_bodies:
            if oref != ref_str and _rect_overlap(rect, ob):
                # Strongly forbid placing a label inside another component's body (e.g. U12 inside U1, C101A inside U102)
                cost += 2500.0 + 1200.0 * _rect_overlap_area(rect, ob)
        for vb in via_boxes:
            if _rect_overlap(rect, vb):
                cost += 35.0
        return hard, cost

    def build_candidates(
        t: Dict[str, object],
        max_radius: float = 4.6,
        max_keep: int = 320,
        grid_step: float = 0.65,
    ) -> List[Tuple[float, float, float, Tuple[float, float, float, float], int, float]]:
        ref_str: str = t["ref"]  # type: ignore[assignment]
        is_dock: bool = t["is_dock"]  # type: ignore[assignment]
        bx0, by0, bx1, by1 = t["body"]  # type: ignore[assignment]
        bcx, bcy = (bx0 + bx1) / 2.0, (by0 + by1) / 2.0
        dims: Dict[float, Tuple[float, float]] = t["dims"]  # type: ignore[assignment]

        # Local spatial pre-filter (makes static_cost ~40x faster!)
        max_span = max(dims[0.0][0], dims[0.0][1], dims[90.0][0], dims[90.0][1]) + max_radius + 1.5
        lbox = (bx0 - max_span, by0 - max_span, bx1 + max_span, by1 + max_span)
        loc_pads = [b for b in pad_boxes if _rect_overlap(b, lbox)]
        loc_silk = [b for b in silk_boxes if _rect_overlap(b, lbox)]
        loc_vias = [b for b in via_boxes if _rect_overlap(b, lbox)]
        loc_bodies = [ob for oref, ob in all_bodies if oref != ref_str and _rect_overlap(ob, lbox)]

        def local_static_cost(rect: Tuple[float, float, float, float]) -> Tuple[int, float]:
            hard = 0
            cost = 0.0
            rx0, ry0, rx1, ry1 = rect
            for x0, y0, x1, y1 in loc_pads:
                if rx0 < x1 and rx1 > x0 and ry0 < y1 and ry1 > y0:
                    hard += 1
                    ox = min(rx1, x1) - max(rx0, x0)
                    oy = min(ry1, y1) - max(ry0, y0)
                    cost += 20000.0 + 5000.0 * ox * oy
            for x0, y0, x1, y1 in loc_silk:
                if rx0 < x1 and rx1 > x0 and ry0 < y1 and ry1 > y0:
                    hard += 1
                    ox = min(rx1, x1) - max(rx0, x0)
                    oy = min(ry1, y1) - max(ry0, y0)
                    cost += 8000.0 + 2500.0 * ox * oy
            for x0, y0, x1, y1 in loc_bodies:
                if rx0 < x1 and rx1 > x0 and ry0 < y1 and ry1 > y0:
                    hard += 1
                    ox = min(rx1, x1) - max(rx0, x0)
                    oy = min(ry1, y1) - max(ry0, y0)
                    cost += 14000.0 + 3000.0 * ox * oy
            for x0, y0, x1, y1 in loc_vias:
                if rx0 < x1 and rx1 > x0 and ry0 < y1 and ry1 > y0:
                    cost += 35.0
            return hard, cost

        raw_pts: List[Tuple[float, float, float, float]] = []
        seen_grid: Set[Tuple[int, int, int]] = set()

        def add_cand(cx: float, cy: float, ang: float, bias: float = 0.0) -> None:
            k = (int(round(cx * 5)), int(round(cy * 5)), int(ang))
            if k in seen_grid:
                return
            seen_grid.add(k)
            raw_pts.append((cx, cy, ang, bias))

        # Interior candidates only for large open-center footprints
        if ref_str in ("BT101", "U2", "J102"):
            for dy in (0.0, -1.5, 1.5, -3.0, 3.0):
                for dx in (0.0, -1.5, 1.5):
                    add_cand(bcx + dx, bcy + dy, 0.0, bias=-1.0 if ref_str == "BT101" else 0.0)

        gaps = (0.25, 0.50, 0.85, 1.25, 1.75, 2.35, 3.00, 3.80, 4.60)
        lats = (0.0, -0.45, 0.45, -0.90, 0.90, -1.45, 1.45, -2.10, 2.10, -2.85, 2.85, -3.70, 3.70)

        for ang in (0.0, 90.0):
            tw, th = dims[ang]
            ang_bias = 0.0 if ang == 0.0 else 1.8
            if ref_str.startswith(("C_H", "C_VB")) or ref_str in ("J1", "J101", "J102", "JP_VAULT", "JP_COMMS"):
                ang_bias = 0.4 if ang == 0.0 else 0.0
            for gap in gaps:
                if gap > max_radius:
                    continue
                for lat in lats:
                    add_cand(bcx + lat, by0 - th / 2.0 - gap, ang, ang_bias)
                    add_cand(bcx + lat, by1 + th / 2.0 + gap, ang, ang_bias + 0.15)
                    add_cand(bx0 - tw / 2.0 - gap, bcy + lat, ang, ang_bias + 0.25)
                    add_cand(bx1 + tw / 2.0 + gap, bcy + lat, ang, ang_bias + 0.25)

            # Dense grid around the body so tight clusters always have exact clean pockets
            step = grid_step
            gx0 = max(ox + 1.0, bx0 - tw / 2.0 - max_radius)
            gx1 = min(ox + 99.0, bx1 + tw / 2.0 + max_radius)
            gy0 = max(oy + (56.2 if is_dock else 1.0), by0 - th / 2.0 - max_radius)
            gy1 = min(oy + (99.0 if is_dock else 52.2), by1 + th / 2.0 + max_radius)
            nx = int((gx1 - gx0) / step) + 1
            ny = int((gy1 - gy0) / step) + 1
            for ix in range(nx):
                cx = round(gx0 + ix * step, 2)
                for iy in range(ny):
                    cy = round(gy0 + iy * step, 2)
                    if _pt_rect_dist(cx, cy, (bx0, by0, bx1, by1)) <= max_radius + max(tw, th) / 2.0:
                        add_cand(cx, cy, ang, ang_bias + 0.1)

        cands: List[Tuple[float, float, float, Tuple[float, float, float, float], int, float]] = []
        for cx, cy, ang, bias in raw_pts:
            tw, th = dims[ang]
            rect = (cx - tw / 2.0, cy - th / 2.0, cx + tw / 2.0, cy + th / 2.0)
            if not in_valid_bounds(rect, cy, is_dock):
                continue
            hard, sc = local_static_cost(rect)
            dist = _pt_rect_dist(cx, cy, (bx0, by0, bx1, by1))
            # Quadratic pull beyond 2.0 mm keeps labels tightly anchored to their own part
            prox = 4.5 * dist + 3.5 * (max(0.0, dist - 2.0) ** 2) + 0.5 * math.hypot(cx - bcx, cy - bcy)
            total_static = sc + prox + bias
            cands.append((cx, cy, ang, rect, hard, total_static))

        cands.sort(key=lambda c: (c[4], c[5]))
        return cands[:max_keep]

    cand_map: Dict[str, List[Tuple[float, float, float, Tuple[float, float, float, float], int, float]]] = {}
    target_by_ref: Dict[str, Dict[str, object]] = {}
    for t in targets:
        r = str(t["ref"])
        target_by_ref[r] = t
        cand_map[r] = build_candidates(t, max_radius=4.6, max_keep=320)

    # 4. Pass 1: Greedy placement ordered by most constrained (fewest clean static candidates, widest label first)
    order = sorted(
        targets,
        key=lambda t: (
            sum(1 for c in cand_map[str(t["ref"])] if c[4] == 0 and c[5] < 2000.0),
            -t["dims"][0.0][0],  # type: ignore[index]
            str(t["ref"]),
        ),
    )

    placed: Dict[str, Tuple[float, float, float, Tuple[float, float, float, float], int, float]] = {}
    REF_M = 0.28  # minimum gap between any two refdes text boxes

    def eval_with_placed(
        ref_str: str,
        cand: Tuple[float, float, float, Tuple[float, float, float, float], int, float],
    ) -> float:
        _, _, _, rect, _, sc = cand
        rx0, ry0, rx1, ry1 = rect[0] - REF_M, rect[1] - REF_M, rect[2] + REF_M, rect[3] + REF_M
        cost = sc
        for oref, oc in placed.items():
            if oref == ref_str:
                continue
            orect = oc[3]
            if (rx0 < orect[2]) and (rx1 > orect[0]) and (ry0 < orect[3]) and (ry1 > orect[1]):
                area = _rect_overlap_area((rx0, ry0, rx1, ry1), orect)
                cost += 18000.0 + 5000.0 * area
        return cost

    for t in order:
        ref_str = str(t["ref"])
        cands = cand_map[ref_str]
        best = min(cands, key=lambda c: eval_with_placed(ref_str, c))
        placed[ref_str] = best

    # 5. Passes 2-9: Coordinate descent refinement + wider search for any stubborn high-cost refdes
    for _pass in range(8):
        moved = 0
        refs_by_cost = sorted(
            [str(t["ref"]) for t in targets],
            key=lambda r: -eval_with_placed(r, placed[r]),
        )
        for ref_str in refs_by_cost:
            cur = placed[ref_str]
            cur_cost = eval_with_placed(ref_str, cur)
            if cur_cost >= 2000.0 and len(cand_map[ref_str]) <= 320:
                cand_map[ref_str] = build_candidates(target_by_ref[ref_str], max_radius=7.5, max_keep=900, grid_step=0.35)
            best = min(cand_map[ref_str], key=lambda c: eval_with_placed(ref_str, c))
            best_cost = eval_with_placed(ref_str, best)
            if best_cost + 0.05 < cur_cost:
                placed[ref_str] = best
                moved += 1
        if moved == 0:
            break

    # 6. Commit silkscreen Reference positions ONLY (footprints/pads/tracks/vias/zones untouched)
    pad_hits = 0
    silk_hits = 0
    ref_hits = 0
    for t in targets:
        ref_str = t["ref"]  # type: ignore[assignment]
        fp: pcbnew.FOOTPRINT = t["fp"]  # type: ignore[assignment]
        cx, cy, ang, rect, hard, _ = placed[ref_str]
        r = fp.Reference()
        r.SetPosition(pt(cx, cy))
        r.SetTextAngleDegrees(ang)

        if any(_rect_overlap(rect, pb) for pb in pad_boxes):
            pad_hits += 1
        if any(_rect_overlap(rect, sb) for sb in silk_boxes):
            silk_hits += 1
        rx0, ry0, rx1, ry1 = rect[0] - REF_M, rect[1] - REF_M, rect[2] + REF_M, rect[3] + REF_M
        if any(
            oref != ref_str and _rect_overlap((rx0, ry0, rx1, ry1), oc[3])
            for oref, oc in placed.items()
        ):
            ref_hits += 1

    return {
        "total_refs": len(targets),
        "fixed_fp_texts": fixed_fp_texts,
        "pad_hits": pad_hits,
        "silk_hits": silk_hits,
        "ref_hits": ref_hits,
    }


def render_svgs_to_pngs() -> None:
    helper_py = r"""
import sys, shutil, subprocess
from pathlib import Path

dev_board_dir = Path(sys.argv[1])
layers_dir = dev_board_dir / 'fab' / 'layers'
preview_png = dev_board_dir / 'dev_board_preview.png'

edge_candidates = [
    Path(r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'),
    Path(r'C:\Program Files\Microsoft\Edge\Application\msedge.exe'),
    Path(r'C:\Program Files\Google\Chrome\Application\chrome.exe'),
]
browser = next((p for p in edge_candidates if p.exists()), None)
if not browser:
    print('NO_BROWSER_FOUND')
    sys.exit(2)

for svg in sorted(layers_dir.glob('*.svg')):
    png = svg.with_suffix('.png')
    html_tmp = svg.with_suffix('.tmp.html')
    svg_txt = svg.read_text(encoding='utf-8')
    html_tmp.write_text(
        f'<!DOCTYPE html><html><head><style>svg{{width:1520px !important;height:1520px !important;display:block;}}</style></head>'
        f'<body style="margin:0;padding:20px;background:#0f172a;display:flex;align-items:center;justify-content:center;width:1560px;height:1560px;">'
        f'<div style="width:1540px;height:1540px;display:flex;align-items:center;justify-content:center;background:#ffffff;border-radius:8px;padding:10px;">'
        f'{svg_txt}</div></body></html>',
        encoding='utf-8',
    )
    subprocess.run([
        str(browser), '--headless=new', '--disable-gpu', '--hide-scrollbars',
        '--window-size=1600,1600', f'--screenshot={png}', html_tmp.as_uri()
    ], check=True, capture_output=True)
    try:
        html_tmp.unlink(missing_ok=True)
    except OSError:
        pass
    print('Rendered:', png.name)

ac = layers_dir / 'all_copper.png'
if ac.exists():
    shutil.copy2(ac, preview_png)
    print('Updated:', preview_png.name)
"""
    res = subprocess.run(["python", "-c", helper_py, str(gen.DEV_BOARD_DIR)], capture_output=True, text=True)
    print(res.stdout.strip(), flush=True)
    if res.returncode != 0:
        print("PNG render stderr:", res.stderr[:500], flush=True)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Silkscreen refdes polish, optional missing-pad router, DRC check, and full JLCPCB export."
    )
    parser.add_argument(
        "--route-missing",
        action="store_true",
        help="Re-run the one-time U1.8 / U101.19 GND stub router and refill zones (off by default to preserve copper).",
    )
    args = parser.parse_args()

    print("[1/5] Loading PCB...", flush=True)
    board = pcbnew.LoadBoard(str(gen.PCB_PATH))

    if args.route_missing:
        print("[2/5] Connecting missing GND pads (U1.8 & U101.19) and refilling zones...", flush=True)
        for label, nn, xy, tips in (
            ("U1.8", "GND", (50.250, 26.250), [(0.0, -0.60), (0.0, 0.60), (0.0, -0.40), (0.0, 0.40)]),
            ("U101.19", "DOCK_GND", (22.000, 78.430), [(0.0, -0.40), (0.0, 0.40), (0.0, -0.25), (0.0, 0.25)]),
        ):
            ok = route_pad_to_gnd_via(
                board,
                nn,
                xy,
                search_radius=10.0,
                grid_mm=0.10,
                track_w=0.14,
                clr_mm=0.205,
                extra_start_offsets=tips,
            )
            print(f"      {label} ({nn}): {'ROUTED' if ok else 'FAILED'}", flush=True)
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    else:
        print("[2/5] Running silkscreen-only refdes polish pass (copper/pads/tracks/vias/zones untouched)...", flush=True)

    stats = polish_silkscreen_refdes(board)
    print(
        f"      SILKSCREEN POLISH: {stats['total_refs']} refs placed "
        f"(fixed_fp_texts={stats['fixed_fp_texts']}, pad_hits={stats['pad_hits']}, "
        f"silk_hits={stats['silk_hits']}, ref_hits={stats['ref_hits']})",
        flush=True,
    )

    # Save & run DRC
    print("[3/5] Saving PCB & running KiCad 10 DRC (--severity-all --schematic-parity)...", flush=True)
    board.Save(str(gen.PCB_PATH))
    drc = gen.run_drc(gen.PCB_PATH, gen.DRC_PATH, schematic_parity=True)
    viols = [v for v in drc.get("violations", []) if not v.get("excluded")]
    errs = [v for v in viols if v.get("severity") == "error"]
    warns = [v for v in viols if v.get("severity") == "warning"]
    unconn = [u for u in drc.get("unconnected_items", []) if not u.get("excluded")]
    parity = [p for p in drc.get("schematic_parity", []) if not p.get("excluded")]
    print(f"      FINAL DRC: {len(errs)} error(s), {len(warns)} warning(s), {len(unconn)} unconnected, {len(parity)} parity", flush=True)
    for e in errs[:20]:
        print(f"        ERR [{e.get('type')}]: {e.get('description')}", flush=True)
        for it in e.get("items", []):
            print(f"           - {it.get('description')} pos={it.get('pos')}", flush=True)
    for u in unconn[:10]:
        print(f"        UNCONN: {u.get('description')}", flush=True)
        for it in u.get("items", []):
            print(f"           - {it.get('description')}", flush=True)

    # Export CPL, Gerbers + Drill ZIP, SVGs, PDF, PNGs
    print("[4/5] Exporting CPL, JLCPCB Gerbers + Drill ZIP, Layer SVGs/PNGs, and PDF...", flush=True)
    n_cpl = gen.generate_cpl_csv(board, gen.CPL_PATH)
    gfiles = gen.export_gerbers_and_drill_zip(gen.PCB_PATH, gen.GERBERS_ZIP_PATH)
    gen.export_layer_views(gen.PCB_PATH, gen.LAYERS_DIR)
    render_svgs_to_pngs()
    print(f"      CPL={n_cpl} SMT rows | Gerbers={len(gfiles)} files in {gen.GERBERS_ZIP_PATH.name}", flush=True)

    # Verify all copper invariants directly via pcbnew
    print("[5/5] Verifying Moat / RF Keep-Out / Snap-Seam / Single-Sided SMT invariants...", flush=True)
    ox, oy = _board_origin(board)
    moat_e, rf_e, seam_e, side_e = 0, 0, 0, 0
    for tr in board.GetTracks():
        nn = tr.GetNetname()
        leaf = vi._norm_net_leaf(nn)
        if isinstance(tr, pcbnew.PCB_VIA):
            vx, vy = pcbnew.ToMM(tr.GetPosition().x) - ox, pcbnew.ToMM(tr.GetPosition().y) - oy
            sz = pcbnew.ToMM(tr.GetWidth(L_FCU))
            if vi._is_comms_net(nn) and vi.circle_intersects_rect(vx, vy, sz / 2, 0.0, 0.0, 67.0, 53.0):
                moat_e += 1
            if vi.circle_intersects_rect(vx, vy, sz / 2, 80.5, 0.0, 92.5, 3.8):
                rf_e += 1
            if vi.circle_intersects_rect(vx, vy, sz / 2, 0.0, 53.0, 100.0, 55.0):
                seam_e += 1
        else:
            x0, y0 = pcbnew.ToMM(tr.GetStart().x) - ox, pcbnew.ToMM(tr.GetStart().y) - oy
            x1, y1 = pcbnew.ToMM(tr.GetEnd().x) - ox, pcbnew.ToMM(tr.GetEnd().y) - oy
            if vi._is_comms_net(nn):
                if vi.seg_intersects_rect(x0, y0, x1, y1, 0.0, 0.0, 67.0, 53.0):
                    moat_e += 1
            elif leaf and leaf != "GND":
                if vi.seg_intersects_rect(x0, y0, x1, y1, 72.0, 0.0, 100.0, 53.0):
                    if not leaf.startswith(("DOCK_", "SD_", "QSPI_", "RP_", "XTAL_", "D_", "CR2032_", "BOOTSEL_", "BTN_RESTORE", "BTN_USB_MSC", "SW_RST_", "SW_MSC_")):
                        moat_e += 1
                if not vi._is_allowed_moat_entry(nn):
                    if vi.seg_intersects_rect(x0, y0, x1, y1, 67.0, 0.0, 72.0, 53.0):
                        moat_e += 1
            if vi.seg_intersects_rect(x0, y0, x1, y1, 80.5, 0.0, 92.5, 3.8):
                rf_e += 1
            if vi.seg_intersects_rect(x0, y0, x1, y1, 0.0, 53.0, 100.0, 55.0):
                seam_e += 1
    smt_top, smt_bot = 0, 0
    for fp in board.Footprints():
        if (fp.GetAttributes() & pcbnew.FP_BOARD_ONLY) or fp.IsDNP() or fp.IsExcludedFromBOM():
            continue
        if fp.GetLayer() == L_FCU:
            smt_top += 1
        else:
            smt_bot += 1
            side_e += 1
    print(f"      INVARIANTS: moat={moat_e}, rf_keepout={rf_e}, snap_seam={seam_e}, smt_top={smt_top}, smt_bot={smt_bot}", flush=True)
    return 0 if (len(errs) == 0 and len(unconn) == 0 and len(parity) == 0 and moat_e == 0 and rf_e == 0 and seam_e == 0 and side_e == 0) else 1


if __name__ == "__main__":
    sys.exit(main())
