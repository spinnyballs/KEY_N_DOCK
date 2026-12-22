#!/usr/bin/env python3
"""Parametric draft of the final Dock case and cradle (#15) and the fixed
positions its two boards need (#13). Draft v0.1, 2026-12-22.

The Key stands upright in a pocket, screen toward the user. Its IR edge sits a
fixed gap above the Dock's IR parts, which look straight up from the main board.
The screen and a flat D-pad (five small buttons) sit on a second, small board behind
the sloped front.

Coordinates (mm):
  X left to right as the user sees it, 0 = centre line
  Y front to back, 0 = front edge of the case
  Z up, 0 = table
On the sloped front:  u = X,  s = up along the slope,  d = depth below its face.

Parts (exported to out/ as STEP + STL):
  shell       MJF PA12 black   body, pocket, IR tubes, front panel
  base        MJF PA12 black   bottom plate with the posts that hold the main board
  hatch       MJF PA12 black   coin cell door in the bottom
  dpad        MJF PA12 black   cross for up/down/left/right, rests on four buttons
  dpad_ok     MJF PA12 black   separate middle button

The Key comes straight from ../key_housing/key_housing.py, so a change of its
shape changes the pocket too.

Run:  python dock_housing.py            (needs cadquery)
"""
from __future__ import annotations

import json
import math
import sys
from pathlib import Path

import cadquery as cq

HERE = Path(__file__).resolve().parent
OUT = HERE / "out"
sys.path.insert(0, str(HERE.parent / "key_housing"))
import key_housing as kh  # noqa: E402

P = dict(
    # Outside
    width=68.0, depth=62.5, corner_r=9.0, wall=2.2,
    front_h=7.5,            # straight front edge before the slope starts
    slope_deg=40.0,         # tilt of the screen from the table
    seat_z=28.7,            # top of the pocket's front lip and of both sides
    seat_y1=44.5,           # behind this the back rest rises
    back_top=48.0, back_corner_r=14.0,

    # Main board (#13): 62.0 x 40.0, lies flat, IR parts look up
    pcb_w=62.0, pcb_l=40.0, pcb_t=1.6, pcb_y0=19.5, pcb_z0=9.0,
    pcb_holes=((-27.5, 35.0), (27.5, 35.0), (-27.5, 56.0), (27.5, 56.0)),   # front pair behind the front board's way in
    ir_pitch=15.0,          # never change: the Key has the same 15.00
    ir_part_h=2.8,          # height of the IR LED / receiver above the board
    ir_gap=3.0,             # Key's bottom face to the top of the IR parts (final value from the bench)
    usb_x=0.0, usb_body=(8.94, 7.35, 3.26), usb_hole=(10.0, 4.2), usb_recess=(13.0, 7.6), usb_recess_d=1.0,
    sd_y=45.6, sd_body=(13.8, 13.0, 1.5), sd_slot=(12.4, 2.2), sd_card=(11.0, 15.0, 0.75),
    sd_mouth=-0.49,         # socket mouth to the board's right edge (as drawn: its pads need JLC's distance to the edge)
    sd_card_out=1.3,        # locked card's end past the mouth: measure it on the dev board, which has the same socket
    sd_finger_d=7.5, sd_dip=1.8,   # round finger hole in the slot (narrower than the 11 mm card) and depth of the dip
    cell_x=0.0, cell_y=41.0, cell_body=(33.0, 16.2, 5.5), cell_d=20.0, cell_t=3.2,

    # Shallow dip across both sides so a fingertip reaches the Key's lowest button
    dip_r=14.0, dip_z=26.7,

    # Pocket
    key_clear=0.5,          # all round the Key
    key_front_y=31.5,       # Key front face
    tub_wall=2.0, floor_t=2.0,
    ir_hole_d=4.6, ir_win_d=9.0, ir_win_t=1.0, ir_tube_d=8.4, ir_tube_air=0.4,
    mag_d=5.0, mag_t=2.0, mag_clear=0.15, mag_skin=0.6, mag_dy=3.25,   # two magnets, front and back of the IR line

    # Front board (screen + joystick), depths measured from the sloped face
    panel_t=2.0,
    glass=(26.7, 19.26, 1.5), glass_d=1.0,                # glass sits in a 1 mm deep pocket
    module=(27.3, 27.8, 1.0), module_s0=2.5,
    glass_off=3.3, active=(21.74, 10.86), active_off=2.1, # measure your module
    header_h=2.5, ui_t=1.6, ui_w=62.0, ui_s=(2.4, 31.0),
    ui_holes=((-28.4, 4.9), (28.4, 4.9), (-21.6, 28.2), (21.6, 28.2)),   # upper pair where a screwdriver gets past
    # Flat D-pad (Roshan, 2026-12-22) over five TS-1187A: 5.1 mm square, 1.5 mm high, 7.0 mm over the pads
    pad_x=22.6, sw_body=5.1, sw_pads=7.0, sw_h=1.5, sw_dx=5.4, sw_dy=6.4,
    pad_arm=7.5, pad_half=(6.6, 7.4), pad_up=1.2, pad_air=0.4, pad_flange=(1.7, 2.7), pad_lip=1.0, pad_room=0.4,
    ok_d=5.0, ok_hole=5.8, ok_up=0.7,
    # Flat cable between the boards: 12 x 0.5 mm, 100 mm, contacts on the SAME side at both ends, 3.5 mm in each plug.
    # Main plug opens toward the back, front plug opens up the slope, so the cable makes one wide loop.
    ffc_x=-20.0, ffc_len=100.0, ffc_in=3.5, ffc_w=6.5, ffc_body=(11.5, 5.5, 2.0), ffc_y0=20.5, ffc_s0=6.0,
    led_x=-22.6,

    # Bottom
    base_t=3.0, base_clear=0.25, post_d=6.0, screw_d=2.4, head_d=4.6, head_t=1.6, pilot_d=1.7,
    hatch=(38.0, 23.0), hatch_t=1.8, foot_d=8.0, foot_t=0.6,
    ballast=(9.0, 14.0, 4.0),
)
p = P
TH = math.radians(p["slope_deg"])
p["pcb_z1"] = p["pcb_z0"] + p["pcb_t"]
p["floor_z"] = round(p["pcb_z1"] + p["ir_part_h"] + p["ir_gap"], 3)     # the Key's bottom face
p["key_y0"] = p["key_front_y"] + kh.P["front_z"]                         # Y of the Key's Z = 0
p["ir_y"] = round(p["key_y0"] - kh.P["ir_z"], 3)                         # IR line
p["module_d1"] = p["glass_d"] + p["glass"][2] + p["module"][2]           # back of the module board
p["ui_d0"] = p["module_d1"] + p["header_h"]                              # front of the front board
p["slope_len"] = (p["seat_z"] - p["front_h"]) / math.sin(TH)
p["active_s"] = p["module_s0"] + p["module"][1] / 2 - p["glass_off"] + p["active_off"]
p["glass_s"] = p["module_s0"] + p["module"][1] / 2 - p["glass_off"]
FACE = cq.Plane(origin=(0, 0, p["front_h"]), xDir=(1, 0, 0), normal=(0, -math.sin(TH), math.cos(TH)))

box, cyl_z, rrect_y, rrect_z = kh.box, kh.cyl_z, kh.rrect_y, kh.rrect_z


# ----------------------------------------------------------------------------
# Helpers
# ----------------------------------------------------------------------------
# the five buttons: offset from the middle of the D-pad, and whether the pads point along the slope
SWITCHES = ((0, 0, True), (0, P["sw_dy"], False), (0, -P["sw_dy"], False), (-P["sw_dx"], 0, True), (P["sw_dx"], 0, True))


def cross(grow, d0, d1, r=1.5):
    """Cross outline of the D-pad, grown by `grow`, between two depths."""
    a, (hx, hy) = p["pad_arm"] / 2 + grow, p["pad_half"]
    x, s = p["pad_x"], p["active_s"]
    c = fbox(x - hx - grow, x + hx + grow, s - a, s + a, d0, d1, r + grow)
    return c.union(fbox(x - a, x + a, s - hy - grow, s + hy + grow, d0, d1, r + grow))


def on_face(d0, d1):
    """Workplane on the slope at depth d1; extrude (d1 - d0) comes back up to d0."""
    return cq.Workplane(FACE).workplane(offset=-d1)


def fbox(u0, u1, s0, s1, d0, d1, r=0.0):
    b = on_face(d0, d1).center((u0 + u1) / 2, (s0 + s1) / 2).rect(u1 - u0, s1 - s0).extrude(d1 - d0)
    if r:
        n = FACE.zDir
        b = b.edges(cq.selectors.ParallelDirSelector(n)).fillet(r)
    return b


def fcyl(u, s, dia, d0, d1):
    return on_face(d0, d1).center(u, s).circle(dia / 2).extrude(d1 - d0)


def face_xyz(u, s, d):
    v = FACE.toWorldCoords((u, s, -d))
    return [round(v.x, 3), round(v.y, 3), round(v.z, 3)]


def to_dock(w):
    """Key coordinates -> Key standing in the Dock."""
    return w.rotate((0, 0, 0), (1, 0, 0), 90).translate((0, p["key_y0"], p["floor_z"] - kh.P["ir_face_y"]))


def key_solid(grow=0.0, up=0.0):
    """The Key's outer shape (no loop), grown by a clearance, optionally stretched upward."""
    y0, y1 = kh.P["ir_face_y"], kh.P["out_top_y"]
    e = kh.envelope(y0 - grow, y1 + grow, grow)
    return to_dock(e).translate((0, 0, up))


def cyl_x(y, z, dia, x0, x1):
    return cq.Workplane("YZ", origin=(x0, 0, 0)).center(y, z).circle(dia / 2).extrude(x1 - x0)


def side_profile(inset=0.0):
    """Side view (Y, Z): a wedge as in the render, with a seat cut across it so that
    fingers reach the Key's buttons while it is docked."""
    i, t = inset, math.tan(TH)
    c = i / math.cos(TH)                                     # the slope moved in by i
    y0, y1 = i, p["depth"] - i
    zf = p["front_h"] + i * t - c                            # height of the slope line at y = i
    sz = p["seat_z"] - i
    ys = (sz - (p["front_h"] - c)) / t                       # slope meets the seat
    sy1, top = p["seat_y1"] + i, p["back_top"] - i
    z0 = 0.0 if not i else -5.0
    r = 7.0 if not i else 7.0 - i * 0.4
    w = (cq.Workplane("YZ").moveTo(y0, z0).lineTo(y0, max(zf, z0 + 0.5)).lineTo(ys, sz).lineTo(sy1 - 1.0, sz)
         .tangentArcPoint((sy1 - 1.0 + r, sz + r), relative=False)
         .lineTo(sy1 + r + 1.2, top - 3.0)
         .tangentArcPoint((sy1 + r + 4.2, top), relative=False)
         .lineTo(y1 - 3.0, top).threePointArc((y1 - 0.88 - 0.1, top - 0.88), (y1 - 0.15, top - 3.0)).lineTo(y1, z0).close())
    return w


def body(inset=0.0):
    """Outer shape (inset 0) or the space inside the walls."""
    W = p["width"] - 2 * inset
    b = side_profile(inset).extrude(W).translate((-W / 2, 0, 0))
    plan = rrect_z(0, p["depth"] / 2, W, p["depth"] - 2 * inset, max(p["corner_r"] - inset, 1), -10, 80)
    # rounded top corners of the back rest, seen from the front
    top = p["back_top"] - inset
    r = p["back_corner_r"] - inset
    front = rrect_y(0, top - 50, W, 100, r, -10, p["depth"] + 10)
    yb = p["key_y0"] - kh.P["btn_z"]
    b = b.intersect(plan).intersect(front)
    return b.cut(cyl_x(yb, p["dip_z"] + p["dip_r"], 2 * (p["dip_r"] + inset), -60, 60))


# ----------------------------------------------------------------------------
# Reference bodies (boards, parts, cell, Key)
# ----------------------------------------------------------------------------
def cable_path():
    """Loop of the flat cable in the Y-Z plane, plug mouth to plug mouth, and its length."""
    a = math.radians(p["slope_deg"])
    o = face_xyz(0, p["ffc_s0"] + p["ffc_body"][1], p["ui_d0"] + p["ui_t"] + 0.9)
    pts = [(o[1], o[2])]

    def go(n):
        pts.append((pts[-1][0] + n * math.cos(go.h), pts[-1][1] + n * math.sin(go.h)))

    def turn(radius, to):
        n = 12
        step = (to - go.h) / n
        for _ in range(n):
            go.h += step / 2
            go(abs(2 * radius * math.sin(step / 2)))
            go.h += step / 2
    go.h = a
    go(9.7)
    turn(8.0, 0.0)                        # stays under the pocket's side (Z 17.3)
    go(57.0 - pts[-1][0])
    low = p["pcb_z1"] + 1.8
    turn((pts[-1][1] - low) / 2, -math.pi)
    y1 = p["ffc_y0"] + p["ffc_body"][1]
    go(pts[-1][0] - (y1 + 6.0))
    pts.extend([(y1 + 3.0, p["pcb_z1"] + 0.95), (y1 + 0.05, p["pcb_z1"] + 0.9)])
    return pts, sum(math.dist(q, w) for q, w in zip(pts, pts[1:]))


def ref_bodies():
    z0, z1 = p["pcb_z0"], p["pcb_z1"]
    hw = p["pcb_w"] / 2
    pcb = box(-hw, hw, p["pcb_y0"], p["pcb_y0"] + p["pcb_l"], z0, z1).edges("|Z").fillet(1.5)
    for (x, y) in p["pcb_holes"]:
        pcb = pcb.cut(cyl_z(x, y, 1.2, z0 - 1, z1 + 1))
    back = p["pcb_y0"] + p["pcb_l"]
    ub = p["usb_body"]
    usb = box(p["usb_x"] - ub[0] / 2, p["usb_x"] + ub[0] / 2, back + 0.5 - ub[1], back + 0.5, z1, z1 + ub[2])
    sb = p["sd_body"]
    mx = hw + p["sd_mouth"]
    sd = box(mx - sb[0], mx, p["sd_y"] - sb[1] / 2, p["sd_y"] + sb[1] / 2, z1, z1 + sb[2])
    sc = p["sd_card"]
    cx = mx + p["sd_card_out"]
    card = box(cx - sc[1], cx, p["sd_y"] - sc[0] / 2, p["sd_y"] + sc[0] / 2, z1 + 0.35, z1 + 0.35 + sc[2])
    ir = [box(s * p["ir_pitch"] / 2 - 1.15, s * p["ir_pitch"] / 2 + 1.15, p["ir_y"] - 1.15, p["ir_y"] + 1.15,
              z1, z1 + p["ir_part_h"]) for s in (-1, 1)]
    cb = p["cell_body"]
    holder = box(p["cell_x"] - cb[0] / 2, p["cell_x"] + cb[0] / 2, p["cell_y"] - cb[1] / 2, p["cell_y"] + cb[1] / 2, z0 - 1.2, z0)
    cell = cyl_z(p["cell_x"], p["cell_y"], p["cell_d"] / 2, z0 - 1.4 - p["cell_t"], z0 - 1.4)
    chip = box(-24.0, -17.0, 38.0, 45.0, z1, z1 + 0.9)
    fx, (fw, fl, fh) = p["ffc_x"], p["ffc_body"]
    ffc = [box(fx - fw / 2, fx + fw / 2, p["ffc_y0"], p["ffc_y0"] + fl, z1, z1 + fh)]
    bl = p["ballast"]
    ballast = [box(s * 25.5 - bl[0] / 2, s * 25.5 + bl[0] / 2, 45.5 - bl[1] / 2, 45.5 + bl[1] / 2, p["base_t"], p["base_t"] + bl[2])
               for s in (-1, 1)]
    # sloped front
    m, g = p["module"], p["glass"]
    module = fbox(-m[0] / 2, m[0] / 2, p["module_s0"], p["module_s0"] + m[1], p["module_d1"] - m[2], p["module_d1"])
    glass = fbox(-g[0] / 2, g[0] / 2, p["glass_s"] - g[1] / 2, p["glass_s"] + g[1] / 2, p["glass_d"], p["glass_d"] + g[2])
    u0 = p["ui_d0"]
    ui = fbox(-p["ui_w"] / 2, p["ui_w"] / 2, p["ui_s"][0], p["ui_s"][1], u0, u0 + p["ui_t"])
    for (x, s) in p["ui_holes"]:
        ui = ui.cut(fcyl(x, s, 2.4, u0 - 1, u0 + 3))
    hdr = fbox(-5.1, 5.1, p["module_s0"] + m[1] - 2.6, p["module_s0"] + m[1] - 0.1, p["module_d1"], u0 + p["ui_t"] + 1.2)
    cx, cs, u1 = p["pad_x"], p["active_s"], u0 - p["sw_h"]
    sw = []
    for (dx, dy, along_s) in SWITCHES:
        q, l = p["sw_body"] / 2, p["sw_pads"] / 2
        x, y = cx + dx, cs + dy
        w = fbox(x - q, x + q, y - q, y + q, u0 - 1.0, u0)
        w = w.union(fbox(x - (1.9 if along_s else l), x + (1.9 if along_s else l), y - (l if along_s else 1.9), y + (l if along_s else 1.9), u0 - 0.3, u0))
        sw.append(w.union(fcyl(x, y, 2.56, u1, u0 - 0.9)))
    ffc.append(fbox(fx - fw / 2, fx + fw / 2, p["ffc_s0"], p["ffc_s0"] + fl, u0 + p["ui_t"], u0 + p["ui_t"] + fh))
    path, _ = cable_path()
    cable = cq.Workplane("YZ", origin=(fx - p["ffc_w"] / 2, 0, 0)).polyline(path).offset2D(0.15).extrude(p["ffc_w"])
    key = {k: to_dock(w) for k, w in kh.build().items()}
    return dict(pcb=pcb, usb=usb, sd=sd, card=card, ir=ir, holder=holder, cell=cell, chip=chip, ffc=ffc, ballast=ballast,
                module=module, glass=glass, ui=ui, header=hdr, switch=sw, cable=cable), key


# ----------------------------------------------------------------------------
# Printed parts
# ----------------------------------------------------------------------------
def pocket_cut():
    """The Key plus clearance, open upward (it widens on the way up, so the Key slides in)."""
    k = key_solid(p["key_clear"])
    lo = k.intersect(box(-60, 60, -20, 100, 0, p["floor_z"] + 14))
    lo = lo.intersect(box(-60, 60, -20, 100, p["floor_z"], 200))       # flat floor, exactly at the Key's face
    mid = k.intersect(box(-60, 60, -20, 100, p["floor_z"] + 13.9, p["floor_z"] + 45))
    return lo.union(mid)


def soften(s, rad=1.5):
    """Round the outer edges one chain at a time and keep the ones OpenCascade manages."""
    def key(e):
        c = e.Center()
        return (round(c.x, 2), round(c.y, 2), round(c.z, 2))
    left = 0
    for k in [key(e) for e in s.edges().vals() if e.BoundingBox().zmin > 1]:
        es = [e for e in s.edges().vals() if key(e) == k]
        if not es:
            continue
        try:
            t = cq.Workplane(obj=s.val().fillet(rad, es))
            if t.val().isValid() and len(t.solids().vals()) == 1:
                s = t
                continue
        except Exception:
            pass
        left += 1
    if left:
        print(f"{left} outer edges stay sharp", file=sys.stderr)
    return s


def make_shell():
    fz = p["floor_z"]
    s = soften(body())
    cav = body(p["wall"])
    # the front panel is thinner than the side walls
    s = s.cut(cav)
    # tub round the Key
    g = p["key_clear"] + p["tub_wall"]
    tub = key_solid(g).intersect(box(-60, 60, 0, 70, fz - p["floor_t"], 70)).intersect(body(0.3))
    s = s.union(tub)
    # IR tubes down to the main board, magnet bosses
    tz = p["pcb_z1"] + p["ir_tube_air"]
    for sx in (-1, 1):
        s = s.union(cyl_z(sx * p["ir_pitch"] / 2, p["ir_y"], p["ir_tube_d"] / 2, tz, fz - 0.5))
    mz = fz - p["mag_skin"] - p["mag_t"]
    for sy in (-1, 1):
        s = s.union(cyl_z(0, p["ir_y"] + sy * p["mag_dy"], p["mag_d"] / 2 + 1.2, mz, fz - 0.3))
    # bosses that press the main board onto the base posts
    for (x, y) in p["pcb_holes"]:
        b = box(x - 3.2, x + 3.2, y - 3.2, y + 3.2, p["pcb_z1"], 60)
        b = b.union(box(x if x > 0 else -p["width"] / 2, p["width"] / 2 if x > 0 else x, y - 3.2, y + 3.2, p["pcb_z1"] + 0.0, 60)
                    .cut(box(-p["pcb_w"] / 2 - 0.4, p["pcb_w"] / 2 + 0.4, 0, 70, 0, p["pcb_z1"])))
        zt = 24.0
        s = s.union(b.intersect(box(-60, 60, 0, 70, 0, zt)).intersect(body(0.3)).cut(front_space()))
    # front board bosses
    for (x, ss) in p["ui_holes"]:
        s = s.union(fcyl(x, ss, 5.0, 0.6, p["ui_d0"]).intersect(body(0.3)))
    # cut: pocket, light path, windows, magnets
    s = s.cut(pocket_cut())
    for sx in (-1, 1):
        x = sx * p["ir_pitch"] / 2
        s = s.cut(cyl_z(x, p["ir_y"], p["ir_hole_d"] / 2, tz - 1, fz + 1))
        s = s.cut(cyl_z(x, p["ir_y"], p["ir_win_d"] / 2, fz - p["ir_win_t"], fz + 0.5))
        # room for the IR part's legs
        s = s.cut(box(x - 3.0, x + 3.0, p["ir_y"] - 1.6, p["ir_y"] + 1.6, tz - 1, p["pcb_z1"] + 1.4))
    for sy in (-1, 1):
        s = s.cut(cyl_z(0, p["ir_y"] + sy * p["mag_dy"], p["mag_d"] / 2 + p["mag_clear"], mz - 5, fz - p["mag_skin"]))
    # screen window: glass pocket from behind, opening with a sloped edge
    g_, a = p["glass"], p["active"]
    s = s.cut(fbox(-g_[0] / 2 - 0.3, g_[0] / 2 + 0.3, p["glass_s"] - g_[1] / 2 - 0.3, p["glass_s"] + g_[1] / 2 + 0.3, p["glass_d"], 3.0))
    s = s.cut(fbox(-p["module"][0] / 2 - 0.4, p["module"][0] / 2 + 0.4, p["module_s0"] - 0.4, p["module_s0"] + p["module"][1] + 0.4,
                   p["glass_d"] + g_[2] - 0.4, 8.0))
    s = s.cut(fbox(-a[0] / 2 - 0.8, a[0] / 2 + 0.8, p["active_s"] - a[1] / 2 - 0.8, p["active_s"] + a[1] / 2 + 0.8, 0, p["glass_d"] + 0.1))
    win = on_face(-0.5, 0.5).center(0, p["active_s"]).rect(a[0] + 1.6, a[1] + 1.6).workplane(offset=1.0)
    s = s.cut(win.rect(a[0] + 4.6, a[1] + 4.6).loft(combine=True))
    # D-pad: cross-shaped opening, wider room behind it for the pad's flange
    ss = p["active_s"]
    s = s.cut(cross(p["pad_air"], -1, 6))
    s = s.cut(cross(p["pad_lip"] + p["pad_room"], p["pad_flange"][0] - 0.6, 6))
    # status light: 2 mm light guide hole
    s = s.cut(fcyl(p["led_x"], ss, 2.0, -1, 6))
    # front board, its parts and screws
    s = s.cut(fbox(-p["ui_w"] / 2 - 0.3, p["ui_w"] / 2 + 0.3, p["ui_s"][0] - 0.3, p["ui_s"][1] + 0.3, p["ui_d0"], p["ui_d0"] + p["ui_t"] + 2.3)
              .intersect(body(1.6)))
    for (x, ss_) in p["ui_holes"]:
        s = s.cut(fcyl(x, ss_, p["pilot_d"], 1.6, p["ui_d0"] + 1))
    # main board screws into the bosses
    for (x, y) in p["pcb_holes"]:
        s = s.cut(cyl_z(x, y, p["pilot_d"] / 2, p["pcb_z1"] - 1, p["pcb_z1"] + 7.0))
    # keep the main board's own space free
    s = s.cut(box(-p["pcb_w"] / 2 - 0.4, p["pcb_w"] / 2 + 0.4, p["pcb_y0"] - 0.4, p["pcb_y0"] + p["pcb_l"] + 0.4, -1, p["pcb_z1"]))
    # USB-C at the back
    uz = p["pcb_z1"] + p["usb_body"][2] / 2
    y1 = p["depth"]
    s = s.cut(rrect_y(p["usb_x"], uz, *p["usb_hole"], 1.9, y1 - 6, y1 + 1))
    s = s.cut(rrect_y(p["usb_x"], uz, *p["usb_recess"], 3.4, y1 - p["usb_recess_d"], y1 + 1))
    # microSD on the right: slot, dip, and a round hole so a fingertip can push the card in to release it. The hole is narrower
    # than the card, so a card can only enter through the slot and never slides over the socket into the case.
    cz = p["pcb_z1"] + 0.35 + p["sd_card"][2] / 2
    s = s.cut(kh.rrect_x(p["sd_y"], cz, *p["sd_slot"], 0.6, 28, 40))
    dip = cq.Workplane("XY").sphere(12.0).translate((p["width"] / 2 + 12.0 - p["sd_dip"], p["sd_y"], cz))
    s = s.cut(dip)
    s = s.cut(kh.rrect_x(p["sd_y"], cz, p["sd_finger_d"], p["sd_finger_d"], p["sd_finger_d"] / 2 - 0.01, p["pcb_w"] / 2 + 0.4, 40))
    # the base plate drops in from below
    s = s.cut(base_outline(p["base_clear"], -1, p["base_t"]))
    # two slots in the front wall for the base plate's tongues
    for sx in (-1, 1):
        s = s.cut(box(sx * 18 - 5.3, sx * 18 + 5.3, 0.9, 5, p["base_t"] - 0.01, p["base_t"] + 1.7))
    return s


def front_space():
    """Room taken by the front board and the parts on its back."""
    return fbox(-p["ui_w"] / 2 - 0.3, p["ui_w"] / 2 + 0.3, p["ui_s"][0] - 0.3, p["ui_s"][1] + 0.3, p["ui_d0"], p["ui_d0"] + p["ui_t"] + 2.3)


def base_outline(grow, z0, z1):
    i = 1.6 - grow
    return rrect_z(0, p["depth"] / 2, p["width"] - 2 * i, p["depth"] - 2 * i, p["corner_r"] - i, z0, z1)


def hatch_shape(grow, z0, z1):
    w, h = p["hatch"]
    return rrect_z(p["cell_x"], p["cell_y"], w + 2 * grow, h + 2 * grow, 3 + grow, z0, z1)


def make_base():
    t = p["base_t"]
    b = base_outline(0.0, 0, t)
    for (x, y) in p["pcb_holes"]:
        b = b.union(cyl_z(x, y, p["post_d"] / 2, t - 0.1, p["pcb_z0"]))
    # tongues into the front wall
    for sx in (-1, 1):
        b = b.union(box(sx * 18 - 5, sx * 18 + 5, 1.2, 6.0, t, t + 1.5).union(box(sx * 18 - 5, sx * 18 + 5, 2.6, 6.0, t - 0.5, t + 0.1)))
    # coin cell opening with a 1.2 mm ledge, hatch flush with the bottom
    b = b.cut(hatch_shape(-1.6, -1, t + 1))
    b = b.cut(hatch_shape(0.2, -1, p["hatch_t"]))
    # catch for the hatch: a slot at the back, a screw at the front
    h, cx = p["hatch"][1] / 2, p["cell_x"]
    b = b.cut(box(cx - 4.2, cx + 4.2, p["cell_y"] + h - 0.1, p["cell_y"] + h + 1.6, 0.7, p["hatch_t"]))
    b = b.union(cyl_z(cx, p["cell_y"] - h - 2.4, 2.6, t - 0.1, t + 3.5))
    b = b.cut(cyl_z(cx, p["cell_y"] - h - 2.4, p["pilot_d"] / 2, -1, t + 3.0))
    b = b.cut(box(cx - 3.2, cx + 3.2, p["cell_y"] - h - 5.4, p["cell_y"] - h + 0.1, -1, p["hatch_t"]))
    # relief for the front board's lower edge
    b = b.cut(front_space().intersect(box(-60, 60, 0, 20, p["base_t"] - 0.8, 20)))
    # screws, rubber feet
    for (x, y) in p["pcb_holes"]:
        b = b.cut(cyl_z(x, y, p["screw_d"] / 2, -1, 20)).cut(cyl_z(x, y, p["head_d"] / 2, -1, p["head_t"]))
    for (x, y) in ((-25, 9), (25, 9), (-18, 57), (18, 57)):
        b = b.cut(cyl_z(x, y, p["foot_d"] / 2, -1, p["foot_t"]))
    return b


def make_hatch():
    hh, cx, t = p["hatch"][1] / 2, p["cell_x"], p["hatch_t"] - 0.05
    h = hatch_shape(0.0, 0, t)
    h = h.union(box(cx - 4, cx + 4, p["cell_y"] + hh - 0.5, p["cell_y"] + hh + 1.4, 0.75, t))
    h = h.union(box(cx - 3.0, cx + 3.0, p["cell_y"] - hh - 5.2, p["cell_y"] - hh + 0.5, 0, t))
    ys = p["cell_y"] - hh - 2.4
    h = h.cut(cyl_z(cx, ys, 1.2, -1, 5)).cut(cyl_z(cx, ys, 2.1, -1, 0.7))
    # low ribs that keep the cell in its holder
    for sx in (-1, 1):
        h = h.union(box(sx * 5 - 0.6, sx * 5 + 0.6, p["cell_y"] - 6, p["cell_y"] + 6, p["hatch_t"] - 0.1, p["pcb_z0"] - 1.4 - p["cell_t"] - 0.4))
    return h


def make_dpad():
    x, s, top = p["pad_x"], p["active_s"], p["ui_d0"] - p["sw_h"]           # top = depth of the buttons' tops
    c = cross(0.0, -p["pad_up"], p["pad_flange"][0] + 0.1)
    try:
        c = c.faces(cq.selectors.DirectionMinMaxSelector(FACE.zDir, True)).edges().fillet(0.8)
    except Exception:
        pass
    # shallow dish for the thumb
    c = c.cut(cq.Workplane("XY").sphere(30.0).translate(tuple(face_xyz(x, s, -p["pad_up"] - 30.0 + 0.7))))
    c = c.union(cross(p["pad_lip"], *p["pad_flange"]))
    for (dx, dy, _) in SWITCHES[1:]:
        c = c.union(fcyl(x + dx, s + dy, 2.6, p["pad_flange"][1] - 0.1, top))
    return c.cut(fcyl(x, s, p["ok_hole"], -5, 6))


def make_dpad_ok():
    x, s, top = p["pad_x"], p["active_s"], p["ui_d0"] - p["sw_h"]
    c = fcyl(x, s, p["ok_d"], -p["ok_up"], top)
    try:
        c = c.faces(cq.selectors.DirectionMinMaxSelector(FACE.zDir, True)).edges().fillet(0.6)
    except Exception:
        pass
    return c.union(fcyl(x, s, 7.0, p["pad_flange"][1] + 0.5, top - 0.1))


# ----------------------------------------------------------------------------
# Build, check, export
# ----------------------------------------------------------------------------
def vol(w):
    try:
        return sum(x.Volume() for x in w.vals())
    except Exception:
        return 0.0


def inter(a, b):
    try:
        return vol(a.intersect(b))
    except Exception:
        return 0.0


def bbox(w):
    bb = w.val().BoundingBox()
    return [round(v, 2) for v in (bb.xmin, bb.xmax, bb.ymin, bb.ymax, bb.zmin, bb.zmax)]


def flat(refs):
    out = {}
    for k, v in refs.items():
        for i, w in enumerate(v if isinstance(v, list) else [v]):
            out[k + (str(i + 1) if isinstance(v, list) else "")] = w
    return out


def hall_field():
    """Field of the two magnets at the Key's Hall chip, in mT, along its sensing axis (front to back)."""
    import numpy as np
    kz = p["floor_z"] - kh.P["ir_face_y"] + 2.2                            # U13: 2.2 mm above the Key board's bottom edge
    zc = p["floor_z"] - p["mag_skin"] - p["mag_t"] / 2
    r, t, br = p["mag_d"] / 2, p["mag_t"], 1.43

    def disc(cy, z, q, pt):
        n, tot = 30, np.zeros(3)
        for i in range(n):
            ri = (i + 0.5) * r / n
            a = np.linspace(0, 2 * math.pi, 72, endpoint=False)
            src = np.stack([ri * np.cos(a), cy + ri * np.sin(a), np.full(72, z)], 1)
            d = pt - src
            tot += (d / np.linalg.norm(d, axis=1)[:, None] ** 3).sum(0) * (ri * r / n * 2 * math.pi / 72)
        return q * br / (4 * math.pi) * tot * 1000
    res = {}
    for name, dz, dy in (("seated", 0, 0), ("1 mm up", 1, 0), ("5 mm up", 5, 0), ("10 mm up", 10, 0), ("20 mm up", 20, 0)):
        # Hall die on the back of the Key's board, about 0.6 mm behind it
        pt = np.array([0.0, p["key_y0"] + kh.P["pcb_t"] + 0.6 + dy, kz + dz])
        b = sum(disc(p["ir_y"] + sy * p["mag_dy"], zc + sz * t / 2, sy * sz, pt) for sy in (-1, 1) for sz in (-1, 1))
        res[name] = round(abs(float(b[1])), 1)
    return res


def checks(parts, refs, key):
    fr = flat(refs)
    res = dict(part_part={}, part_ref={}, part_key={})
    names = list(parts)
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            v = inter(parts[a], parts[b])
            if v > 1e-3:
                res["part_part"][f"{a} x {b}"] = round(v, 3)
        for rn, r in fr.items():
            v = inter(parts[a], r)
            if v > 1e-3:
                res["part_ref"][f"{a} x {rn}"] = round(v, 3)
        for kn, k in key.items():
            v = inter(parts[a], k)
            if v > 1e-3:
                res["part_key"][f"{a} x key {kn}"] = round(v, 3)
    rn = list(fr)
    res["ref_ref"] = {f"{a} x {b}": round(v, 3) for i, a in enumerate(rn) for b in rn[i + 1:]
                      if {a, b} not in ({"holder", "cell"}, {"sd", "card"}, {"ui", "header"}, {"module", "header"}, {"ffc1", "cable"}, {"ffc2", "cable"})
                      and (v := inter(fr[a], fr[b])) > 1e-3}
    # lifting the Key straight out must not catch
    res["key_lift_mm3"] = {f"{h} mm": round(inter(parts["shell"], key_solid(0, h)), 3) for h in (0.0, 3.0, 8.0, 15.0, 30.0)}
    # light path from each IR part to the Key's window, and the wall between them
    fz = p["floor_z"]
    res["light_path_blocked_mm3"] = [round(inter(parts["shell"], cyl_z(s * p["ir_pitch"] / 2, p["ir_y"], 2.0,
                                                                      p["pcb_z1"] + p["ir_part_h"], fz)), 3) for s in (-1, 1)]
    ht = p["ir_pitch"] / 2
    res["plastic_between_ir_parts_mm"] = {}
    for dz in (0.2, 0.6, 1.0, 1.8, 2.7, 3.5, 5.0):
        line = box(-ht, ht, p["ir_y"] - 0.05, p["ir_y"] + 0.05, p["pcb_z1"] + dz, p["pcb_z1"] + dz + 0.1)
        res["plastic_between_ir_parts_mm"][f"{dz} above the board"] = round(inter(parts["shell"], line) / 0.01, 2)
    res["ir_x_key_vs_dock"] = [kh.P["ir_x"] * 2, p["ir_pitch"]]
    # fingers: a 12 mm fingertip on each Key button, and the Key's screen seen over the lip
    kz0 = fz - kh.P["ir_face_y"]
    by = p["key_y0"] - kh.P["btn_z"]
    res["finger_on_button_mm3"] = {f"button at Key Y {y:g}": round(inter(parts["shell"], cyl_x(by, kz0 + y, 11.0, 17.5, 40)), 2)
                                   for y in kh.P["btn_y"]}
    # a 4 mm screwdriver from below onto the front board's screws
    res["screwdriver_blocked_mm3"] = [round(inter(parts["shell"], fcyl(u, ss, 4.0, p["ui_d0"] + p["ui_t"] + 0.1, 45)), 2)
                                      for (u, ss) in p["ui_holes"]]
    n = cable_path()[1]
    res["cable_mm"] = dict(loop_drawn=round(n, 1), free_length=p["ffc_len"] - 2 * p["ffc_in"],
                           slack=round(p["ffc_len"] - 2 * p["ffc_in"] - n, 1))
    # pressing one arm of the D-pad 0.3 mm down: does the cross touch the case or the other parts?
    res["dpad_pressed_mm3"] = {}
    top = p["ui_d0"] - p["sw_h"]
    for (dx, dy, _), name in zip(SWITCHES[1:], ("up", "down", "left", "right")):
        far = FACE.toWorldCoords((p["pad_x"] - dx, p["active_s"] - dy, -top))
        axis = FACE.toWorldCoords((p["pad_x"] - dx - (1 if dy else 0), p["active_s"] - dy - (0 if dy else 1), -top))
        ang = math.degrees(0.3 / (2 * max(abs(dx), abs(dy))))
        near = FACE.toWorldCoords((p["pad_x"] + dx, p["active_s"] + dy, -top))
        best = None
        for a in (ang, -ang):
            m = parts["dpad"].rotate(far.toTuple(), axis.toTuple(), a)
            t = cq.Workplane("XY").sphere(0.01).translate(near.toTuple()).rotate(far.toTuple(), axis.toTuple(), a).val().Center()
            if FACE.toLocalCoords(cq.Vector(t.x, t.y, t.z)).z < -top:                  # the way that moves this arm inward
                best = m
        res["dpad_pressed_mm3"][name] = round(inter(best, parts["shell"]) + inter(best, parts["dpad_ok"]), 3)
    # the flanges have to hold both parts in: pulled 1.5 mm outward and pushed fully to one side they must still catch
    res["dpad_held_mm3"] = {}
    o = FACE.toWorldCoords((0, 0, 0))
    for name, (du, ds) in dict(up=(0, 1), down=(0, -1), left=(-1, 0), right=(1, 0)).items():
        room = min(p["pad_room"], p["pad_air"])
        play = (p["ok_hole"] - p["ok_d"]) / 2
        v = FACE.toWorldCoords((du * room, ds * room, 1.5)) - o
        w = FACE.toWorldCoords((du * play, ds * play, 1.5)) - o
        res["dpad_held_mm3"][name] = [round(inter(parts["dpad"].translate(v.toTuple()), parts["shell"]), 2),
                                      round(inter(parts["dpad_ok"].translate(w.toTuple()), parts["dpad"]), 2)]
    lip_key_y = p["seat_z"] - kz0
    scr = kh.P["mod_y0"] + (kh.P["mod_y"] - kh.P["active_y"]) / 2
    res["lip_top_in_key_Y"] = round(lip_key_y, 2)
    res["key_screen_starts_at_key_Y"] = round(scr, 2)
    res["hall_field_mT"] = hall_field()
    return res


def stability(parts):
    """Rough: PA12 1.01 g/cm3, steel weights 7.8, boards and screws guessed, Key 65 g."""
    items = []
    for n, w in parts.items():
        c = cq.Shape.centerOfMass(w.val()) if len(w.vals()) == 1 else w.val().Center()
        items.append((vol(w) * 1.01e-3, c.y, c.z))
    bl = p["ballast"]
    items += [(2 * bl[0] * bl[1] * bl[2] * 7.8e-3, 45.5, p["base_t"] + bl[2] / 2)]
    items += [(12.0, 39.5, p["pcb_z0"]), (10.0, 15.0, 15.0)]
    dock = sum(i[0] for i in items)
    key = (65.0, p["key_y0"] + 5.0, p["floor_z"] + 33.0)
    out = {}
    for name, it in (("empty", items), ("with Key", items + [key])):
        m = sum(i[0] for i in it)
        y, z = sum(i[0] * i[1] for i in it) / m, sum(i[0] * i[2] for i in it) / m
        # tips backward over the rear feet (Y 57 + 4), forward over the front feet (Y 9 - 4)
        out[name] = dict(mass_g=round(m), cg_y=round(y, 1), cg_z=round(z, 1),
                         tips_back_deg=round(math.degrees(math.atan((61 - y) / z)), 1),
                         tips_forward_deg=round(math.degrees(math.atan((y - 5) / z)), 1))
    return out


def placement():
    """Fixed positions for the boards. Main board: origin = its front left corner seen from above,
    x right, y toward the USB-C. Front board: origin = its lower left corner seen from the user."""
    hw = p["pcb_w"] / 2
    m = lambda x, y: [round(x + hw, 2), round(y - p["pcb_y0"], 2)]  # noqa: E731
    f = lambda u, s: [round(u + p["ui_w"] / 2, 2), round(s - p["ui_s"][0], 2)]  # noqa: E731
    h = p["ir_pitch"] / 2
    return dict(
        main=dict(size=[p["pcb_w"], p["pcb_l"], p["pcb_t"]], holes_d2_4=[m(*q) for q in p["pcb_holes"]],
                  Q101_receiver=m(-h, p["ir_y"]), D101_ir_led=m(h, p["ir_y"]),
                  J101_usb_c=dict(at=m(p["usb_x"], p["pcb_y0"] + p["pcb_l"]), mouth="0.5 past the back edge"),
                  J102_microsd=dict(at=m(hw, p["sd_y"]), mouth=f"{-p['sd_mouth']} inside the right edge"),
                  BT101_coin_cell_bottom=m(p["cell_x"], p["cell_y"]),
                  J103_cable=dict(at=m(p["ffc_x"], p["ffc_y0"] + p["ffc_body"][1] / 2), opens_toward="back edge (+y)"),
                  keepout=[dict(what="IR tube foot, no part above 0.3 mm except the IR part itself", at=m(s * h, p["ir_y"]), d=p["ir_tube_d"]) for s in (-1, 1)]
                  + [dict(what="under the pocket: parts up to 3.4 mm", x=[m(-19, 0)[0], m(19, 0)[0]], y=[m(0, 29)[1], m(0, 57)[1]]),
                     dict(what="under the magnets: parts up to 2.8 mm", at=m(0, p["ir_y"]), d=14.0),
                     dict(what="under the cable: parts up to 1.5 mm", x=[m(p["ffc_x"] - 3.5, 0)[0], m(p["ffc_x"] + 3.5, 0)[0]], y=[m(0, 26)[1], p["pcb_l"]])]),
        front=dict(size=[p["ui_w"], round(p["ui_s"][1] - p["ui_s"][0], 2), p["ui_t"]], holes_d2_4=[f(*q) for q in p["ui_holes"]],
                   J202_oled_pins=[f(-3.81 + 2.54 * i, p["module_s0"] + p["module"][1] - 1.35) for i in range(4)],
                   dpad_buttons={n: dict(at=f(p["pad_x"] + dx, p["active_s"] + dy), pads_along="y" if al else "x")
                                 for n, (dx, dy, al) in zip(("SW201_press", "SW202_up", "SW203_down", "SW204_left", "SW205_right"), SWITCHES)},
                   LED_D=f(p["led_x"], p["active_s"]), J201_cable_back_side=dict(at=f(p["ffc_x"], p["ffc_s0"] + p["ffc_body"][1] / 2), opens_toward="top edge (+y)")))


def build():
    return dict(shell=make_shell(), base=make_base(), hatch=make_hatch(), dpad=make_dpad(), dpad_ok=make_dpad_ok())


def export(parts, refs, key):
    for d in ("step", "stl", "stl_ref"):
        (OUT / d).mkdir(parents=True, exist_ok=True)
    for n, w in parts.items():
        cq.exporters.export(w, str(OUT / "step" / f"{n}.step"))
        cq.exporters.export(w, str(OUT / "stl" / f"{n}.stl"), tolerance=0.02, angularTolerance=0.15)
    for n, w in {**{f"ref_{k}": v for k, v in flat(refs).items()}, **{f"key_{k}": v for k, v in key.items()}}.items():
        cq.exporters.export(w, str(OUT / "stl_ref" / f"{n}.stl"), tolerance=0.05, angularTolerance=0.25)
    asm = cq.Assembly(name="dock_housing_v0_1")
    for n, w in parts.items():
        asm.add(w, name=n, color=cq.Color(0.13, 0.13, 0.14))
    for n, w in flat(refs).items():
        asm.add(w, name=f"ref_{n}", color=cq.Color(0.2, 0.5, 0.2))
    asm.save(str(OUT / "dock_housing_assembly.step"))


def main():
    parts = build()
    refs, key = ref_bodies()
    info = dict(params=dict(P), bbox={n: bbox(w) for n, w in parts.items()},
                solids={n: len(w.solids().vals()) for n, w in parts.items()},
                volume_cm3={n: round(vol(w) / 1000, 2) for n, w in parts.items()},
                checks=checks(parts, refs, key), stability=stability(parts), placement=placement())
    if "--no-export" not in sys.argv:
        export(parts, refs, key)
    OUT.mkdir(exist_ok=True)
    (OUT / "report.json").write_text(json.dumps(info, indent=1, default=str))
    (HERE.parents[1] / "hardware" / "dock_pcb_final" / "placement.json").write_text(json.dumps(info["placement"], indent=1) + "\n")
    print(json.dumps({k: info[k] for k in ("bbox", "solids", "volume_cm3", "checks", "stability")}, indent=1))


if __name__ == "__main__":
    main()
