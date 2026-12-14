#!/usr/bin/env python3
"""Alternative Key housing concepts around the SAME final Key board draft
(hardware/key_pcb_final, 26.6 x 57 mm) and the same inner stack as the v0.2
housing (OLED module in front, AAA behind, 3 side buttons, USB-C on the other
side, IR on the bottom edge, antenna at the top in plastic).

These are concept-level models for comparing looks, size and material. Only
the outside, the openings and the clearance to the board stack are modelled;
ribs, screws, latches and contacts are not. Concept A is the detailed v0.2
housing from ../key_housing.py.

  B  slab     all-nylon (MJF PA12) body + back door, small window, lanyard hole
  B2 slab     same, with a flat back and a board carrier (more detail)
  B3 slab     B2 with two AAA cells side by side (same outside size)
  C  sleeve   one-piece titanium (or CNC aluminium) tube, nylon end plug + cap
  D  swivel   nylon body with a titanium swivel guard that covers the glass

Run:  python concepts.py     (needs cadquery; writes ../out/concepts/)
"""
from __future__ import annotations

import json
import math
import sys
from pathlib import Path

import cadquery as cq

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import key_housing as kh  # noqa: E402

p = kh.P
OUT = HERE.parent / "out" / "concepts"
box, cyl_z, rrect_x, rrect_z = kh.box, kh.cyl_z, kh.rrect_x, kh.rrect_z

OX = p["out_x"]                    # 16.3 outer half-width, same on every concept
Y_BOT = p["ir_face_y"]             # -1.8 bottom (IR) face
GCX = p["glass_off_x"]
GCY = p["mod_y0"] + p["mod_y"] / 2
USB_Z = -p["pcb_t"] - p["usb_h"] / 2


# ----------------------------------------------------------------------------
# Sections (X, Z) and helpers
# ----------------------------------------------------------------------------
def pebble_pts(fz, grow=0.0):
    """v0.2-style section: flat front, rounded back over the AAA cell."""
    ox, f = OX + grow, fz + grow
    fr, br = p["front_r"], p["back_r"]
    pts = []
    for sx in (1, -1):
        pts += kh.circle_pts(sx * (ox - fr), f - fr, fr)
        pts += kh.circle_pts(sx * (ox - br), p["edge_z"] - 1.5 + br - grow, br)
    pts += kh.circle_pts(0, p["aaa_cz"], p["door_r_out"] + grow, 120)
    return kh.hull2d(pts)


def boxy_pts(z0, z1, r, grow=0.0):
    """Rounded rectangle section."""
    ox = OX + grow
    pts = []
    for sx in (1, -1):
        pts += kh.circle_pts(sx * (ox - r), z1 + grow - r, r)
        pts += kh.circle_pts(sx * (ox - r), z0 - grow + r, r)
    return kh.hull2d(pts)


def extrude_y(pts, y0, y1):
    pl = cq.Plane(origin=(0, y0, 0), xDir=(-1, 0, 0), normal=(0, 1, 0))
    return cq.Workplane(pl).polyline(pts).close().extrude(y1 - y0)


def outline_xy(pts, z0=-40, z1=40):
    return cq.Workplane("XY", origin=(0, 0, z0)).polyline(pts).close().extrude(z1 - z0)


def arc(cx, cy, r, a0, a1, n=32):
    return [(round(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)), 4),
             round(cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n)), 4)) for i in range(n + 1)]


def side_cuts(w, btn=True, usb=True, ir=True):
    """Same openings as v0.2: USB-C on -X, three button slots on +X, IR on the bottom."""
    if usb:
        w = w.cut(rrect_x(p["usb_y"], USB_Z, p["usb_hole"][0], p["usb_hole"][1], 1.6, -OX - 1, -OX + 3))
    if btn:
        for y in p["btn_y"]:
            w = w.cut(rrect_x(y, p["btn_z"], p["btn_slot"][0], p["btn_slot"][1], 0.8, OX - 3, OX + 1))
    if ir:
        for sx in (-1, 1):
            w = w.cut(kh.rrect_y(sx * p["ir_x"], p["ir_z"], p["ir_hole"][0], p["ir_hole"][1], 0.8, Y_BOT - 1, 0.5))
            w = w.cut(kh.rrect_y(sx * p["ir_x"], p["ir_z"], p["ir_cb"][0] + 0.1, p["ir_cb"][1] + 0.1, 1.2, Y_BOT - 1, Y_BOT + p["ir_cb_d"]))
    return w


def window(w, wx, wy, z0, z1, r=2.0):
    return w.cut(rrect_z(GCX, GCY, wx, wy, r, z0, z1))


def common_small(parts):
    """Button caps and IR windows are the v0.2 parts (same wall positions)."""
    for i, w in enumerate(kh.make_ir_windows()):
        parts[f"clear__ir_window_{i + 1}"] = (w, (0, -0.6, 0))
    for i, w in enumerate(kh.make_button_caps()):
        parts[f"btn__button_cap_{i + 1}"] = (w, (0.6, 0, 0))


# ----------------------------------------------------------------------------
# B  Slab: all nylon
# ----------------------------------------------------------------------------
def concept_b():
    fz, top = p["front_z"], 66.0
    outer = extrude_y(pebble_pts(fz), Y_BOT, top).intersect(rrect_z(0, (Y_BOT + top) / 2, 2 * OX, top - Y_BOT, 5.0, -40, 40))
    cavity = extrude_y(pebble_pts(fz, -1.5), -0.3, 57.6).intersect(box(-20, 20, -1, 58, -30, 4.1))
    shell = outer.cut(cavity)
    shell = window(shell, 23.0, 31.0, 4.5, fz + 1)                      # lens pocket
    shell = window(shell, p["glass_x"] + 0.8, p["glass_y"] + 0.8, 3.5, 5.0, 1.0)   # OLED glass opening
    shell = shell.cut(cyl_z(-10.0, 61.8, 2.4, -40, 40))                 # lanyard hole, in plastic
    shell = side_cuts(shell)
    door_zone = box(-20, 20, Y_BOT - 1, 51.0, -40, p["edge_z"])
    parts = {
        "nylon__body": (shell.cut(door_zone), (0, 0, 0)),
        "nylon2__door": (shell.intersect(door_zone), (0, 0, -1)),
        "glass__lens": (rrect_z(GCX, GCY, 22.7, 30.7, 1.9, 4.5, fz), (0, 0, 0.8)),
    }
    common_small(parts)
    return parts, dict(metal_to_antenna_mm=None, note="no metal in the housing")


# ----------------------------------------------------------------------------
# C  Sleeve: one-piece metal tube, plastic ends
# ----------------------------------------------------------------------------
def concept_c():
    fz, wall, top = 6.3, 1.8, 66.0       # front 0.6 higher so the OLED glass slides in under the tube
    y_s0, y_s1 = -0.2, p["frame_y_top"]
    sleeve = extrude_y(pebble_pts(fz), y_s0, y_s1).cut(extrude_y(pebble_pts(fz, -wall), y_s0 - 1, y_s1 + 1))
    sleeve = window(sleeve, 21.0, 28.5, 3.0, fz + 1, 2.5)
    sleeve = side_cuts(sleeve, ir=False)
    plug = side_cuts(extrude_y(pebble_pts(fz), Y_BOT, y_s0), btn=False, usb=False)
    top_pts = [(-OX, 40.0), (OX, 40.0)] + arc(OX - 9, top - 9, 9, 0, 90) + arc(-(OX - 9), top - 9, 9, 90, 180)
    cap = extrude_y(pebble_pts(fz), y_s1, top).intersect(outline_xy(top_pts))
    cap = cap.cut(extrude_y(pebble_pts(fz, -1.5), y_s1 - 1, 57.6))
    cap = cap.cut(kh.rrect_z(0, 62.0, 12.0, 4.0, 1.9, -40, 40))            # lanyard slot, in plastic
    tray = box(-13.0, 13.0, 0.5, y_s1 + 6, p["floor_z0"], p["floor_z1"])    # board carrier (schematic)
    tray = tray.cut(box(-14.0, -5.0, p["usb_y"] - 6, p["usb_y"] + 6, -30, 0))   # clear of the USB-C shell
    parts = {
        "ti__sleeve": (sleeve, (0, 0, 0)),
        "nylon__end_plug": (plug, (0, -1, 0)),
        "nylon__cap": (cap.union(tray), (0, 1.6, 0)),
        "glass__lens": (rrect_z(GCX, GCY, 20.7, 28.2, 2.4, 4.6, fz), (0, 0, 0.8)),
    }
    common_small(parts)
    return parts, dict(metal_to_antenna_mm=round(p["ant_y0"] - y_s1, 2))


# ----------------------------------------------------------------------------
# D  Swivel guard
# ----------------------------------------------------------------------------
D_PIVOT = (0.0, 65.0)


def concept_d():
    fz, z0 = p["front_z"], p["back_z"]
    top_c, r_top = 54.0, OX                               # semicircular top, 70 mm long
    out_pts = arc(OX - 7, Y_BOT + 7, 7, -90, 0, 16) + arc(0, top_c, r_top, 0, 180, 64) + arc(-(OX - 7), Y_BOT + 7, 7, 180, 270, 16)
    outer = extrude_y(boxy_pts(z0, fz, 3.0), Y_BOT, top_c + r_top).intersect(outline_xy(out_pts))
    cavity = extrude_y(boxy_pts(z0, fz, 3.0, -1.5), -0.3, 57.6).intersect(box(-20, 20, -1, 58, -30, 4.1))
    shell = outer.cut(cavity)
    shell = window(shell, 23.0, 31.0, 4.5, fz + 1)
    shell = window(shell, p["glass_x"] + 0.8, p["glass_y"] + 0.8, 3.5, 5.0, 1.0)
    shell = shell.cut(cyl_z(D_PIVOT[0], D_PIVOT[1], 2.1, -40, 40))
    shell = side_cuts(shell)
    door_zone = box(-20, 20, Y_BOT - 1, 51.0, -40, p["edge_z"])

    gap, t = 0.5, 1.5
    px, py = D_PIVOT
    plate_pts = kh.hull2d([(-15.0, -5.5), (15.0, -5.5), (-15.0, 40.0), (15.0, 40.0)] + kh.circle_pts(px, py, 5.0))
    plate_pts = [(a, b) for a, b in plate_pts]
    front = outline_xy(plate_pts, fz + gap, fz + gap + t)
    back = outline_xy(plate_pts, z0 - gap - t, z0 - gap)
    bridge = box(-15.0, 15.0, -5.5, -4.0, z0 - gap - t, fz + gap + t)
    lug = rrect_z(0, -8.0, 12.0, 8.0, 3.9, -7.5, -4.0).cut(rrect_z(0, -8.6, 6.0, 3.0, 1.4, -40, 40))
    guard = front.union(back).union(bridge).union(lug.cut(box(-20, 20, -4.0, 10, -40, 40)).union(box(-6, 6, -5.5, -4.0, -7.5, -4.0)))
    guard = guard.cut(rrect_z(0, 23.6, 5.0, 16.0, 2.4, fz, fz + 5))            # finger slot / peek at the screen
    pin = cyl_z(px, py, 1.9, z0 - gap - t, fz + gap + t)
    parts = {
        "nylon__body": (shell.cut(door_zone), (0, 0, 0)),
        "nylon2__door": (shell.intersect(door_zone), (0, 0, -1)),
        "glass__lens": (rrect_z(GCX, GCY, 22.7, 30.7, 1.9, 4.5, fz), (0, 0, 0.8)),
        "ti__guard": (guard, (0, 0, 0)),
        "ti__pivot_pin": (pin, (0, 0, 0)),
    }
    common_small(parts)
    return parts, dict(metal_to_antenna_mm_open=round(py - 5.0 - p["pcb_l"], 2), swivel=["ti__guard"], pivot=list(D_PIVOT),
                       note="guard closed covers the antenna end: Bluetooth only with the guard swung open")


# ----------------------------------------------------------------------------
# B2  Slab with a flat back (Roshan 2026-12-14): the back is squared off to the
# depth of the AAA dome, so the Key lies flat on both faces. More inside detail
# than B: board carrier with battery bay, shallow flat battery door.
# ----------------------------------------------------------------------------
def concept_b2(cells=1):
    fz, z0, top, r = p["front_z"], p["back_z"], 66.0, 3.0
    wall, seam = 1.5, p["back_z"] + 3.0                      # door seam where the back edge rounding ends
    outer = extrude_y(boxy_pts(z0, fz, r), Y_BOT, top).intersect(rrect_z(0, (Y_BOT + top) / 2, 2 * OX, top - Y_BOT, 5.0, -40, 40))
    cavity = extrude_y(boxy_pts(z0, fz, r, -wall), -0.3, 57.6).intersect(box(-20, 20, -1, 58, -30, 4.1))
    shell = outer.cut(cavity)
    shell = window(shell, 23.0, 31.0, 4.5, fz + 1)
    shell = window(shell, p["glass_x"] + 0.8, p["glass_y"] + 0.8, 3.5, 5.0, 1.0)
    shell = shell.cut(cyl_z(-10.0, 61.8, 2.4, -40, 40))                 # lanyard hole, in plastic
    shell = side_cuts(shell)
    door_zone = box(-20, 20, Y_BOT - 1, 51.0, -40, seam)
    door = shell.intersect(door_zone)
    for y in (40.0, 42.5, 45.0):                                        # thumb grip
        door = door.cut(kh.rrect_z(0, y, 12.0, 1.2, 0.55, z0 - 1, z0 + 0.5))

    # Board carrier: floor behind the B.Cu parts, battery bay, hollow side boxes in the new corners
    ix, zc = OX - wall - 0.2, z0 + wall + 0.2                           # 14.6, -15.9
    sled = box(-ix, ix, 0.2, 57.2, p["floor_z0"], p["floor_z1"])
    sled = sled.cut(box(-20, -5.0, p["usb_y"] - 6, p["usb_y"] + 6, -30, 0))        # USB-C shell
    extra = {}
    if cells == 1:
        for sx in (-1, 1):
            x0, x1 = (5.9, ix) if sx > 0 else (-ix, -5.9)
            blk = box(x0, x1, 0.2, 50.5, zc, p["floor_z0"])
            px0, px1 = (x0 + 1.2, x1 - 1.2)
            blk = blk.cut(box(px0, px1, 3.0, 47.5, zc - 1, p["floor_z0"] - 1.5))   # open toward the door
            sled = sled.union(blk)
        sled = sled.union(box(-5.9, 5.9, 0.2, 1.4, zc, p["floor_z0"]))             # spring (-) end wall
        sled = sled.union(box(-5.9, 5.9, p["aaa_y1"], 50.5, zc, p["floor_z0"]))    # + contact wall
    else:
        # Two AAA cells side by side, same depth: bays at X = +/-B2_CELL_X with a 1 mm rib between them
        blk = box(-ix, ix, 0.2, 50.5, zc, p["floor_z0"])
        for sx in (-1, 1):
            cx = sx * B2_CELL_X
            blk = blk.cut(kh.cyl_y(cx, p["aaa_cz"], p["bay_r"], 1.4, p["aaa_y1"]))
            blk = blk.cut(box(cx - p["bay_r"], cx + p["bay_r"], 1.4, p["aaa_y1"], zc - 1, p["aaa_cz"]))   # drop-in from the back
            extra[f"aaa__cell_{1 if sx < 0 else 2}"] = (kh.cyl_y(cx, p["aaa_cz"], p["aaa_r"], 2.6, 2.6 + p["aaa_len"]), (0, 0, -0.5))
        sled = sled.union(blk)
    sled = sled.intersect(extrude_y(boxy_pts(z0, fz, r, -wall - 0.2), 0.2, 57.2))    # 0.2 clear of the shell all round
    parts = {
        "nylon__body": (shell.cut(door_zone), (0, 0, 0)),
        "nylon2__door": (door, (0, 0, -1.4)),
        "nylon3__carrier": (sled, (0, 0, -0.6)),
        "glass__lens": (rrect_z(GCX, GCY, 22.7, 30.7, 1.9, 4.5, fz), (0, 0, 0.8)),
        **extra,
    }
    common_small(parts)
    info = dict(metal_to_antenna_mm=None, note="no metal in the housing; flat back, same 23.3 mm depth as B")
    if cells == 1:
        info["corner_pockets_mm"] = [round(ix - 5.9 - 2.4, 1), 44.5, round(p["floor_z0"] - 1.5 - zc, 1)]
    else:
        info.update(hide_refs=["ref_aaa"], cell_pitch_mm=2 * B2_CELL_X, rib_between_cells_mm=round(2 * (B2_CELL_X - p["bay_r"]), 2),
                    wall_outside_cells_mm=round(ix - B2_CELL_X - p["bay_r"], 2))
    return parts, info


B2_CELL_X = 6.25


def concept_b3():
    return concept_b2(cells=2)


CONCEPTS = {"B": ("Slab, all nylon", concept_b), "B2": ("Slab, flat back", concept_b2), "B3": ("Slab, flat back, two AAA", concept_b3), "C": ("Sleeve, metal tube", concept_c), "D": ("Swivel guard", concept_d)}
DENSITY = dict(ti=4.43, nylon=1.01, nylon2=1.01, nylon3=1.01, aaa=0.0, glass=1.18, clear=1.18, btn=1.18)   # g/cm3


def main():
    refs = kh.ref_bodies()
    flat = {}
    for k, v in refs.items():
        for i, w in enumerate(v if isinstance(v, list) else [v]):
            flat[f"{k}{i + 1}"] = w
    report, meta = {}, {}
    for cid, (title, fn) in CONCEPTS.items():
        parts, info = fn()
        d = OUT / cid
        d.mkdir(parents=True, exist_ok=True)
        allp, mass, hits = None, {}, {}
        meta[cid] = dict(title=title, parts={}, **{k: info[k] for k in ("swivel", "pivot", "hide_refs") if k in info})
        for n, (w, ex) in parts.items():
            cq.exporters.export(w, str(d / f"{n}.stl"), tolerance=0.03, angularTolerance=0.2)
            cq.exporters.export(w, str(d / f"{n}.step"))
            meta[cid]["parts"][n] = dict(explode=list(ex))
            allp = w if allp is None else allp.union(w)
            mat = n.split("__")[0]
            mass[mat] = mass.get(mat, 0) + kh.volume(w) / 1000 * DENSITY[mat]
            for rn, r in flat.items():
                if rn.startswith('aaa') and 'hide_refs' in info:
                    continue
                v = kh.inter_vol(w, r)
                if v > 1e-3:
                    hits[f"{n} x {rn}"] = round(v, 3)
        bb = kh.bbox(allp)
        report[cid] = dict(title=title, size_mm=[round(bb[1] - bb[0], 1), round(bb[3] - bb[2], 1), round(bb[5] - bb[4], 1)],
                           mass_g={k: round(v, 1) for k, v in mass.items()}, housing_mass_g=round(sum(mass.values()), 1),
                           overlaps_with_board_stack=hits, **{k: v for k, v in info.items() if k not in ("swivel", "pivot", "hide_refs")})
        pn = list(parts)
        report[cid]["part_overlaps"] = {f"{a} x {b}": round(kh.inter_vol(parts[a][0], parts[b][0]), 3) for i, a in enumerate(pn) for b in pn[i + 1:] if kh.inter_vol(parts[a][0], parts[b][0]) > 1e-3}
    (OUT / "meta.json").write_text(json.dumps(meta, indent=1))
    (OUT / "report.json").write_text(json.dumps(report, indent=1))
    print(json.dumps(report, indent=1))


if __name__ == "__main__":
    main()
