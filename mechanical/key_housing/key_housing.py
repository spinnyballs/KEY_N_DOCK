#!/usr/bin/env python3
"""Parametric draft of the final Pocket Key housing (#14) and the final Key
PCB envelope it needs (#12). Draft v0.1, 2026-12-12.

Decisions (Roshan, 2026-12-12):
  * outer shell: SLM titanium TC4 (Ti6Al4V), JLC3DP
  * antenna:     the metal frame stops ~8 mm below the nRF52840 antenna; the
                 top cap with the keyring bail is MJF PA12 (plastic)
  * OLED:        off-the-shelf 0.96" 4-pin I2C module, portrait, held on
                 4 straight header pins over the Key PCB's F side

Coordinates (mm), shared with docs/key_housing_draft.md:
  X across the Key, 0 = centre line, +X = button side, -X = USB-C side
  Y along the Key,  0 = PCB bottom edge (IR edge, goes into the Dock),
                    +Y toward the antenna / keyring end
  Z through,        0 = PCB front face (F.Cu, OLED side), +Z = front

Parts (exported to out/ as STEP + STL):
  frame       SLM Ti TC4   front bezel + side walls + bottom (IR) wall
  sled        MJF PA12     PCB carrier, battery bay, heel, antenna-side floor
  cap         MJF PA12     antenna end + keyring bail, slides on from the top
  door        MJF PA12     pebble back battery door (hooks into cap, latch in heel)
  lens        clear SLA    front window over the OLED + status LEDs
  ir_window   clear SLA    x2, glued into the bottom wall over IR TX / RX
  button_cap  SLA black    x3, flanged plungers for the side switches

Run:  python key_housing.py            (needs cadquery, matplotlib, trimesh)
"""
from __future__ import annotations

import json
import math
import sys
from pathlib import Path

import cadquery as cq

HERE = Path(__file__).resolve().parent
OUT = HERE / "out"

# ----------------------------------------------------------------------------
# Parameters
# ----------------------------------------------------------------------------
P = dict(
    # Final Key PCB (draft): wider than Rev 0.3 (22.5) because the OLED module
    # sets the inside width anyway; buttons and USB-C then sit at the walls.
    pcb_w=26.6, pcb_l=52.0, pcb_t=1.0,
    # PCB notches that clear the four titanium screw ears
    notch_x=10.5, notch_bot_y=4.0, notch_top_y0=35.9, notch_top_y1=40.4,

    # OLED module (measure yours! common size 27.3 x 27.8 x ~1.0 PCB)
    mod_x=27.8,            # across the Key (module "height" in landscape)
    mod_y=27.3,            # along the Key
    mod_y0=10.0,           # module bottom edge, Key Y
    mod_gap=1.5,           # Key PCB front -> module PCB back (pin standoff)
    mod_pcb_t=1.0,
    glass_x=19.26, glass_y=26.7, glass_t=1.5,   # glass incl. tape
    glass_off_x=3.3,       # glass centre offset from module centre, away from pins (+X)
    active_x=10.86, active_y=21.74,             # 128x64 active area (portrait)
    pin_x=-12.4,           # module header pins, 2.54 mm pitch, on the -X side

    # Z stack (front)
    lens_air=0.2, lens_t=1.2, lens_recess=0.3,

    # Z stack (back)
    b_parts_h=2.05,        # tallest B.Cu part except USB-C (MDBT50Q)
    usb_h=3.26,
    floor_gap=0.35, floor_t=1.5,      # sled floor behind the B.Cu parts
    aaa_d=10.5, aaa_clear=0.25, aaa_len=44.5, bay_len=48.0,
    aaa_y0=-5.8,           # bay bottom (spring end); + end at aaa_y0 + bay_len
    door_t=1.5,

    # Titanium frame
    wall=1.8,              # SLM Ti: >=1.5 mm, 1.8 nominal (AGENTS.md)
    in_clear=0.5,          # module/PCB to Ti wall (SLM assembled clearance 0.5)
    frame_y_top=40.0,      # metal stops here (antenna keep-out ends Y 48.2)
    edge_z=-9.0,           # frame back edge; door + heel below this
    front_r=2.5,           # front edge rounding
    back_r=2.0,

    # Antenna: MDBT50Q top 3.8 mm is the all-layer RF keep-out
    ant_y0=52.0 - 3.8,

    # Heel / cap
    heel_y=-7.3,           # heel bottom face (battery spring end)
    ir_face_y=-1.8,        # bottom (IR) face of the titanium frame
    frame_bot_z=-4.0,      # titanium bottom wall ends here (heel below)
    cap_top_y=62.0,
    bail_hole=(4.0, 6.0),  # keyring slot through the cap (X width, Y length)
    bail_y=57.0,           # slot centre; leaves a 2 mm bar at the top

    # Side features
    usb_y=9.8, usb_body=(8.94, 7.35), usb_overhang=0.77,
    usb_hole=(10.0, 4.2), usb_recess=(12.8, 7.2), usb_recess_d=1.0,
    btn_y=(14.0, 22.0, 30.0), btn_slot=(4.0, 2.4), btn_z=-1.7,
    ir_x=7.5, ir_hole=(4.0, 2.0), ir_cb=(6.0, 3.0), ir_cb_d=1.0, ir_z=-1.8,

    # Screws: M2 from the back through the sled floor into the Ti ears
    ear_x0=10.8, ear_bot=(0.0, 3.7), ear_top=(36.3, 40.0), ear_z=(-3.4, -1.2),
    screw_x=12.3, pilot_d=1.6, clear_d=2.4,

    # Battery wires: contact -> hole in the sled floor -> PAD_BATT on the PCB's B side.
    # PAD_BATT+ must sit south of the isolation moat (vault side, CAD Y < 33.5).
    batt_plus_pad=(-9.0, 31.0), batt_minus_pad=(4.2, 5.5),
    # Status LEDs (reverse-mount on B.Cu, shining through a PCB hole to the front)
    led_vault=(0.0, 7.0),     # seen through the lens below the OLED module
    led_comms=(8.0, 42.0),    # north of the moat, seen through a light hole in the cap
    # Isolation moat (Rev 0.3 KiCad Y 15.5..18.5 -> CAD Y 33.5..36.5)
    moat_y=(33.5, 36.5),
    # Sled rest pads under the PCB's B side (2 x 2 mm, no parts there on the PCB)
    sled_pads=((-3.5, 2.5), (3.5, 2.5), (-12.0, 16.5), (12.0, 18.0), (-12.0, 34.0), (12.0, 34.0),
               (-7.5, 50.0), (7.5, 50.0)),
)
p = P
p["in_x"] = p["mod_x"] / 2 + p["in_clear"] - 0.1            # 14.3 inside half-width
p["out_x"] = p["in_x"] + p["wall"]                           # 16.1 outer half-width
p["glass_z0"] = p["mod_gap"] + p["mod_pcb_t"]                # 2.5
p["glass_z1"] = p["glass_z0"] + p["glass_t"]                 # 4.0
p["lens_z0"] = p["glass_z1"] + p["lens_air"]                 # 4.2
p["lens_z1"] = p["lens_z0"] + p["lens_t"]                    # 5.4
p["front_z"] = p["lens_z1"] + p["lens_recess"]               # 5.7
p["front_plate_z0"] = p["front_z"] - p["wall"]               # 3.9
p["floor_z1"] = -p["pcb_t"] - p["b_parts_h"] - p["floor_gap"]  # -3.4
p["floor_z0"] = p["floor_z1"] - p["floor_t"]                 # -4.9
p["aaa_r"] = p["aaa_d"] / 2
p["aaa_cz"] = p["floor_z0"] - 0.15 - p["aaa_r"]              # -10.3
p["bay_r"] = p["aaa_r"] + p["aaa_clear"]
p["door_r_out"] = p["bay_r"] + 0.3 + p["door_t"]             # dome outer radius
p["back_z"] = p["aaa_cz"] - p["door_r_out"]                  # rearmost Z
p["aaa_y1"] = p["aaa_y0"] + p["bay_len"]                     # + contact face
p["door_y"] = (p["aaa_y0"], p["aaa_y1"] + 2.1)               # door span


# ----------------------------------------------------------------------------
# Helpers
# ----------------------------------------------------------------------------
def box(x0, x1, y0, y1, z0, z1):
    return cq.Workplane("XY").box(x1 - x0, y1 - y0, z1 - z0, centered=False).translate((x0, y0, z0))


def cyl_y(cx, cz, r, y0, y1):
    """Cylinder along +Y."""
    return cq.Workplane("XZ", origin=(0, y0, 0)).center(cx, cz).circle(r).extrude(-(y1 - y0))


def cyl_z(cx, cy, r, z0, z1):
    return cq.Workplane("XY", origin=(0, 0, z0)).center(cx, cy).circle(r).extrude(z1 - z0)


def cyl_x(cy, cz, r, x0, x1):
    return cq.Workplane("YZ", origin=(x0, 0, 0)).center(cy, cz).circle(r).extrude(x1 - x0)


def rrect_x(cy, cz, wy, hz, r, x0, x1):
    """Rounded rectangle (in YZ) cut along X."""
    return (cq.Workplane("YZ", origin=(x0, 0, 0)).center(cy, cz)
            .rect(wy, hz).extrude(x1 - x0).edges("|X").fillet(min(r, wy / 2 - 0.01, hz / 2 - 0.01)))


def rrect_y(cx, cz, wx, hz, r, y0, y1):
    s = cq.Workplane("XZ", origin=(0, y0, 0)).center(cx, cz).rect(wx, hz).extrude(-(y1 - y0))
    return s.edges("|Y").fillet(min(r, wx / 2 - 0.01, hz / 2 - 0.01))


def hull2d(pts):
    pts = sorted(set(pts))
    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
    lo, hi = [], []
    for q in pts:
        while len(lo) >= 2 and cross(lo[-2], lo[-1], q) <= 0:
            lo.pop()
        lo.append(q)
    for q in reversed(pts):
        while len(hi) >= 2 and cross(hi[-2], hi[-1], q) <= 0:
            hi.pop()
        hi.append(q)
    return lo[:-1] + hi[:-1]


def circle_pts(cx, cz, r, n=72):
    return [(round(cx + r * math.cos(2 * math.pi * i / n), 4), round(cz + r * math.sin(2 * math.pi * i / n), 4))
            for i in range(n)]


def section_pts(grow=0.0):
    """Outer cross-section (X, Z): flat front with rounded corners, straight
    sides to the frame edge, pebble back over the AAA cell."""
    ox, fz = p["out_x"] + grow, p["front_z"] + grow
    fr, br = p["front_r"], p["back_r"]
    pts = []
    pts += circle_pts(ox - fr, fz - fr, fr)
    pts += circle_pts(-(ox - fr), fz - fr, fr)
    pts += circle_pts(ox - br, p["edge_z"] - 1.5 + br - grow, br)
    pts += circle_pts(-(ox - br), p["edge_z"] - 1.5 + br - grow, br)
    pts += circle_pts(0, p["aaa_cz"], p["door_r_out"] + grow, 120)
    return hull2d(pts)


def envelope(y0, y1, grow=0.0):
    pts = section_pts(grow)
    # Plane with local x = -X (section is symmetric), local y = +Z, normal +Y
    pl = cq.Plane(origin=(0, y0, 0), xDir=(-1, 0, 0), normal=(0, 1, 0))
    return cq.Workplane(pl).polyline(pts).close().extrude(y1 - y0)


# ----------------------------------------------------------------------------
# Reference (non-printed) bodies for checks and renders
# ----------------------------------------------------------------------------
def ref_bodies():
    hw = p["pcb_w"] / 2
    pcb = box(-hw, hw, 0, p["pcb_l"], -p["pcb_t"], 0)
    nx = p["notch_x"]
    for sx in (-1, 1):
        x0, x1 = (nx, hw + 1) if sx > 0 else (-hw - 1, -nx)
        pcb = pcb.cut(box(x0, x1, -1, p["notch_bot_y"], -2, 1))
        pcb = pcb.cut(box(x0, x1, p["notch_top_y0"], p["notch_top_y1"], -2, 1))
    mx, my, y0 = p["mod_x"] / 2, p["mod_y"], p["mod_y0"]
    module = box(-mx, mx, y0, y0 + my, p["mod_gap"], p["mod_gap"] + p["mod_pcb_t"])
    gcx, gcy = p["glass_off_x"], y0 + my / 2
    glass = box(gcx - p["glass_x"] / 2, gcx + p["glass_x"] / 2, gcy - p["glass_y"] / 2, gcy + p["glass_y"] / 2,
                p["glass_z0"], p["glass_z1"])
    # module back-side parts (regulator, caps) live inside the 1.5 mm pin gap
    mdbt = box(-5.25, 5.25, p["pcb_l"] - 15.5, p["pcb_l"], -p["pcb_t"] - 2.05, -p["pcb_t"])
    ux, uy = p["usb_body"]
    usb = box(-hw - p["usb_overhang"], -hw - p["usb_overhang"] + ux, p["usb_y"] - uy / 2, p["usb_y"] + uy / 2,
              -p["pcb_t"] - p["usb_h"], -p["pcb_t"])
    sws = [box(hw - 3.55, hw, y - 1.75, y + 1.75, -p["pcb_t"] - 1.35, -p["pcb_t"]) for y in p["btn_y"]]
    ir = [box(-p["ir_x"] - 1.6, -p["ir_x"] + 1.6, 0, 1.6, -p["pcb_t"] - 1.6, -p["pcb_t"]),     # D1 IR LED
          box(p["ir_x"] - 1.3, p["ir_x"] + 1.3, 0, 2.3, -p["pcb_t"] - 2.3, -p["pcb_t"])]       # Q1 receiver
    vault = box(-9, 9, 15, 36, -p["pcb_t"] - 1.6, -p["pcb_t"])   # LQFP + small parts (max 1.6)
    aaa = cyl_y(0, p["aaa_cz"], p["aaa_r"], p["aaa_y0"] + 2.6, p["aaa_y0"] + 2.6 + p["aaa_len"])
    return dict(pcb=pcb, module=module, glass=glass, mdbt=mdbt, usb=usb, switches=sws, ir=ir,
                vault=vault, aaa=aaa)


# ----------------------------------------------------------------------------
# Printed parts
# ----------------------------------------------------------------------------
def make_frame():
    ix, ox = p["in_x"], p["out_x"]
    y0, y1 = p["ir_face_y"], p["frame_y_top"]
    f = envelope(y0, y1).intersect(box(-50, 50, y0, y1, p["edge_z"], 50))
    # hollow: open back and open top
    f = f.cut(box(-ix, ix, 0, y1 + 1, -50, p["front_plate_z0"]))
    # bottom (IR) wall only reaches frame_bot_z; the sled heel is below it
    f = f.cut(box(-50, 50, y0 - 1, 0, -50, p["frame_bot_z"]))
    # side walls continue down to edge_z at the bottom corners
    for sx in (-1, 1):
        f = f.union(box(min(sx * ix, sx * ox), max(sx * ix, sx * ox), y0, 0, p["edge_z"], p["frame_bot_z"]))
    f = f.intersect(envelope(y0, y1).intersect(box(-50, 50, y0, y1, p["edge_z"], 50)))

    # Lens pocket (from the front) and through-window
    lens_w, lens_y0, lens_y1 = 27.0, 3.0, 38.5
    f = f.cut(rrect_z(0, (lens_y0 + lens_y1) / 2, lens_w + 0.6, lens_y1 - lens_y0 + 0.6, 2.3,
                      p["lens_z0"], p["front_z"] + 1))
    gx0 = p["glass_off_x"] - p["glass_x"] / 2 - 0.4
    gx1 = min(p["glass_off_x"] + p["glass_x"] / 2 + 0.4, ix - 1.0)
    win_x0 = min(gx0, -(ix - 2.2))
    f = f.cut(box(win_x0, gx1, 4.5, p["mod_y0"] + p["mod_y"], p["glass_z0"] + 0.2, p["lens_z0"] + 0.01))
    # Ledge under the lens rim: hangs below the 1.8 mm plate to 1.5 mm thick
    # (lens_z0 - 1.5 = 2.7), clear of the module PCB (2.5) and the glass.
    ledge = box(-ix, ix, 3.0, 38.8, p["lens_z0"] - 1.5, p["front_plate_z0"] + 0.01)
    ledge = ledge.cut(box(win_x0, gx1, 4.5, p["mod_y0"] + p["mod_y"], -5, 10))
    f = f.union(ledge)
    # Front clamp ribs (hold the PCB front face below the module, Y 4..9.5)
    for sx in (-1, 1):
        x0, x1 = sorted((sx * (p["pcb_w"] / 2 - 0.3), sx * ix))
        f = f.union(box(x0, x1, p["notch_bot_y"] + 0.1, p["mod_y0"] - 0.5, 0.0, p["front_plate_z0"] + 0.01))

    # Screw ears (M2, pilot for hand tap or glued nut)
    ez0, ez1 = p["ear_z"]
    for (ya, yb) in (p["ear_bot"], p["ear_top"]):
        for sx in (-1, 1):
            x0, x1 = sorted((sx * p["ear_x0"], sx * ix))
            ear = box(x0, x1, ya, yb, ez0, ez1)
            f = f.union(ear)
            f = f.cut(cyl_z(sx * p["screw_x"], (ya + yb) / 2, p["pilot_d"] / 2, ez0 - 1, ez1 - 0.4))

    # USB-C (-X wall): through hole + outside recess for the cable overmold
    ox_ = -p["out_x"]
    uz = -p["pcb_t"] - p["usb_h"] / 2
    f = f.cut(rrect_x(p["usb_y"], uz, p["usb_hole"][0], p["usb_hole"][1], 1.8, ox_ - 1, -ix + 0.5))
    f = f.cut(rrect_x(p["usb_y"], uz, p["usb_recess"][0], p["usb_recess"][1], 3.2, ox_ - 1, ox_ + p["usb_recess_d"]))
    # Buttons (+X wall)
    for y in p["btn_y"]:
        f = f.cut(rrect_x(y, p["btn_z"], p["btn_slot"][0], p["btn_slot"][1], 0.8, ix - 0.5, p["out_x"] + 1))
    # IR windows (bottom wall): through hole + outside counterbore for the clear plug
    for sx in (-1, 1):
        f = f.cut(rrect_y(sx * p["ir_x"], p["ir_z"], p["ir_hole"][0], p["ir_hole"][1], 0.6, p["ir_face_y"] - 1, 0.5))
        f = f.cut(rrect_y(sx * p["ir_x"], p["ir_z"], p["ir_cb"][0], p["ir_cb"][1], 0.8,
                          p["ir_face_y"] - 1, p["ir_face_y"] + p["ir_cb_d"]))
    return f


def rrect_z(cx, cy, wx, wy, r, z0, z1):
    return (cq.Workplane("XY", origin=(0, 0, z0)).center(cx, cy).rect(wx, wy).extrude(z1 - z0)
            .edges("|Z").fillet(min(r, wx / 2 - 0.01, wy / 2 - 0.01)))


def make_sled():
    ix = p["in_x"] - 0.3                       # 0.3 mm to the Ti wall (+ SLM tolerance)
    fz0, fz1 = p["floor_z0"], p["floor_z1"]
    # floor plate behind the B.Cu parts, runs on under the antenna into the cap
    s = box(-ix, ix, 0.3, p["pcb_l"] + 0.2, fz0, fz1)
    # PCB rest pads (B.Cu keep-outs on the PCB: 2 x 2 mm, no parts)
    for (x, y) in p["sled_pads"]:
        s = s.union(box(x - 1, x + 1, y - 1, y + 1, fz1 - 0.01, -p["pcb_t"]))
    # USB-C body cut-out
    hw = p["pcb_w"] / 2
    s = s.cut(box(-ix - 1, -hw - p["usb_overhang"] + p["usb_body"][0] + 0.35,
                  p["usb_y"] - p["usb_body"][1] / 2 - 0.35, p["usb_y"] + p["usb_body"][1] / 2 + 0.35, fz0 - 1, 0))
    # Heel: full section below the frame's bottom wall, battery spring end
    heel = envelope(p["heel_y"], p["ir_face_y"]).intersect(box(-50, 50, p["heel_y"], p["ir_face_y"], -50, p["frame_bot_z"]))
    # the door covers the back of the heel above the spring wall
    heel = heel.cut(envelope(p["door_y"][0], p["ir_face_y"] + 0.01).intersect(
        box(-50, 50, p["door_y"][0], p["ir_face_y"] + 0.01, -50, p["edge_z"])))
    s = s.union(heel)
    # heel link under the titanium bottom wall (inside the frame walls)
    s = s.union(box(-ix, ix, p["ir_face_y"] - 0.01, 0.31, p["edge_z"], p["frame_bot_z"] - 0.3))
    # battery cradle ribs and + contact wall
    for sx in (-1, 1):
        x0, x1 = sorted((sx * (p["bay_r"] + 0.05), sx * (p["bay_r"] + 1.45)))
        s = s.union(box(x0, x1, 1.0, p["frame_y_top"], p["aaa_cz"], fz0 + 0.01))
    s = s.union(box(-6.0, 6.0, p["aaa_y1"], p["aaa_y1"] + 1.5, p["aaa_cz"] - p["bay_r"] + 0.3, fz0 + 0.01))
    # battery cavity
    s = s.cut(cyl_y(0, p["aaa_cz"], p["bay_r"], p["aaa_y0"], p["aaa_y1"]))
    # contact plate slots (0.6 mm sheet contacts, 8 mm wide)
    s = s.cut(box(-4.2, 4.2, p["aaa_y0"] - 0.6, p["aaa_y0"] + 0.01, p["aaa_cz"] - 4.5, p["aaa_cz"] + 4.5))
    s = s.cut(box(-4.2, 4.2, p["aaa_y1"] - 0.01, p["aaa_y1"] + 0.6, p["aaa_cz"] - 4.5, p["aaa_cz"] + 4.5))
    # wire holes from the contacts to PAD_BATT+/- through the floor
    for (x, y) in (p["batt_plus_pad"], p["batt_minus_pad"]):
        s = s.cut(cyl_z(x, y, 0.8, fz0 - 6, fz1 + 1))
    # screw holes to the titanium ears (M2 x 4, head on the battery side)
    for (ya, yb) in (p["ear_bot"], p["ear_top"]):
        for sx in (-1, 1):
            s = s.cut(cyl_z(sx * p["screw_x"], (ya + yb) / 2, p["clear_d"] / 2, fz0 - 5, fz1 + 1))
    # cap screw holes (M2 self-tapping into PA12, pilot 1.7)
    for sx in (-1, 1):
        s = s.cut(cyl_z(sx * 9.0, 48.0, 0.85, fz0 - 1, fz1 + 1))
    # keep everything below the frame edge inside the door's inner surface
    keep = (box(-50, 50, -50, 100, p["edge_z"], 50)
            .union(envelope(p["heel_y"] - 1, p["cap_top_y"], grow=-(p["door_t"] + 0.3)))
            .union(box(-50, 50, -50, p["door_y"][0], -50, 50)))
    s = s.intersect(keep)
    # door latch recess in the heel (bump on the door clicks in here)
    s = s.cut(box(-3.0, 3.0, p["door_y"][0] - 0.9, p["door_y"][0] + 0.01, p["edge_z"] - 2.2, p["edge_z"] - 1.0))
    return s


def make_cap():
    y0, y1 = p["frame_y_top"], p["cap_top_y"]
    c = envelope(y0, y1)
    # round the top end in the front view
    r = p["out_x"]
    cy = y1 - r
    c = c.intersect(box(-50, 50, y0, cy, -50, 50).union(cyl_z(0, cy, r, -50, 50)))
    # door overlaps the cap's back for the first few mm
    c = c.cut(envelope(y0 - 0.01, p["door_y"][1]).intersect(box(-50, 50, y0 - 0.01, p["door_y"][1], -50, p["edge_z"])))
    # inside pocket: PCB top end + MDBT50Q + sled floor slide in from -Y
    ix = p["in_x"]
    c = c.cut(box(-ix, ix, y0 - 1, p["pcb_l"] + 0.5, p["floor_z0"] - 0.05, 0.4))
    # space for the battery + contact wall
    c = c.cut(box(-6.3, 6.3, y0 - 1, p["door_y"][1] + 0.01, -50, p["floor_z0"]))
    # slots for the door's two top tabs
    for sx in (-1, 1):
        c = c.cut(box(sx * 9 - 2.2, sx * 9 + 2.2, p["door_y"][1] - 0.01, p["door_y"][1] + 2.4,
                      p["edge_z"] - 1.9, p["edge_z"] - 0.4))
    # light hole for the Comms status LED (fill with clear epoxy or a 1.5 mm light pipe)
    c = c.cut(cyl_z(p["led_comms"][0], p["led_comms"][1], 0.75, 0.0, 50))
    # keyring slot through Z
    bw, bl = p["bail_hole"]
    c = c.cut(rrect_z(0, p["bail_y"], bw, bl, bw / 2 - 0.01, -50, 50))
    # two M2 screws from the back into the sled floor (counterbored)
    for sx in (-1, 1):
        c = c.cut(cyl_z(sx * 9.0, 48.0, 1.2, -50, p["floor_z0"] + 0.01))
        c = c.cut(cyl_z(sx * 9.0, 48.0, 2.1, -50, p["floor_z0"] - 6.0))
    return c


def make_door():
    y0, y1 = p["door_y"]
    outer = envelope(y0, y1).intersect(box(-50, 50, y0, y1, -50, p["edge_z"]))
    inner = envelope(y0 - 1, y1 + 1, grow=-p["door_t"]).intersect(box(-50, 50, y0 - 1, y1 + 1, -50, p["edge_z"] + 1))
    d = outer.cut(inner)
    # locating lip inside the frame walls
    ix = p["in_x"] - 0.4
    lip = box(-ix, ix, y0 + 6.5, p["frame_y_top"] - 0.5, p["edge_z"] - 0.01, p["edge_z"] + 1.0)
    lip = lip.cut(box(-ix + 1.0, ix - 1.0, y0, y1, -50, 50))
    d = d.union(lip)
    # top tabs into the cap
    for sx in (-1, 1):
        d = d.union(box(sx * 9 - 2.0, sx * 9 + 2.0, y1 - 1.0, y1 + 2.0, p["edge_z"] - 1.7, p["edge_z"] - 0.6))
    # latch bump at the heel end
    d = d.union(box(-2.8, 2.8, y0 - 0.8, y0 + 0.5, p["edge_z"] - 2.0, p["edge_z"] - 1.2))
    # keep clear of the battery
    d = d.cut(cyl_y(0, p["aaa_cz"], p["bay_r"] + 0.25, y0 - 2, y1 + 2))
    return d


def make_lens():
    return rrect_z(0, (3.0 + 38.5) / 2, 27.0, 35.5, 2.0, p["lens_z0"], p["lens_z1"])


def make_ir_windows():
    out = []
    w, h = p["ir_cb"]
    for sx in (-1, 1):
        out.append(rrect_y(sx * p["ir_x"], p["ir_z"], w - 0.3, h - 0.3, 0.65,
                           p["ir_face_y"], p["ir_face_y"] + p["ir_cb_d"]))
    return out


def make_button_caps():
    out = []
    ix = p["in_x"]
    sw, sh = p["btn_slot"]
    for y in p["btn_y"]:
        stem = rrect_x(y, p["btn_z"], sw - 0.6, sh - 0.6, 0.5, ix - 0.1, p["out_x"] + 0.5)
        flange = rrect_x(y, p["btn_z"], sw + 1.6, sh + 0.9, 0.8, p["pcb_w"] / 2 + 0.1, ix - 0.1)
        out.append(stem.union(flange))
    return out


# ----------------------------------------------------------------------------
# Build, check, export
# ----------------------------------------------------------------------------
def volume(w):
    try:
        return w.val().Volume()
    except Exception:
        return 0.0


def inter_vol(a, b):
    try:
        return a.intersect(b).val().Volume()
    except Exception:
        return 0.0


def bbox(w):
    bb = w.val().BoundingBox()
    return [round(bb.xmin, 2), round(bb.xmax, 2), round(bb.ymin, 2), round(bb.ymax, 2), round(bb.zmin, 2), round(bb.zmax, 2)]


def build():
    parts = dict(frame=make_frame(), sled=make_sled(), cap=make_cap(), door=make_door(), lens=make_lens())
    for i, w in enumerate(make_ir_windows()):
        parts[f"ir_window_{'tx' if i == 0 else 'rx'}"] = w
    for i, w in enumerate(make_button_caps()):
        parts[f"button_cap_{i + 1}"] = w
    return parts


def checks(parts, refs):
    flat_refs = {}
    for k, v in refs.items():
        if isinstance(v, list):
            for i, w in enumerate(v):
                flat_refs[f"{k}{i + 1}"] = w
        else:
            flat_refs[k] = v
    names = list(parts)
    res = {"part_part": {}, "part_ref": {}}
    for i in range(len(names)):
        for j in range(i + 1, len(names)):
            v = inter_vol(parts[names[i]], parts[names[j]])
            if v > 1e-3:
                res["part_part"][f"{names[i]} x {names[j]}"] = round(v, 3)
    for n, w in parts.items():
        for rn, r in flat_refs.items():
            v = inter_vol(w, r)
            if v > 1e-3:
                res["part_ref"][f"{n} x {rn}"] = round(v, 3)
    # RF: nearest titanium to the antenna keep-out
    res["metal_stop_to_antenna_mm"] = round(p["ant_y0"] - p["frame_y_top"], 2)
    res["battery_plus_to_antenna_mm"] = round(p["ant_y0"] - p["aaa_y1"], 2)
    return res


def export(parts, refs):
    OUT.mkdir(exist_ok=True)
    (OUT / "step").mkdir(exist_ok=True)
    (OUT / "stl").mkdir(exist_ok=True)
    for n, w in parts.items():
        cq.exporters.export(w, str(OUT / "step" / f"{n}.step"))
        cq.exporters.export(w, str(OUT / "stl" / f"{n}.stl"), tolerance=0.02, angularTolerance=0.15)
    asm = cq.Assembly(name="key_housing_v0_1")
    colors = dict(frame=(0.45, 0.45, 0.48), sled=(0.1, 0.1, 0.1), cap=(0.12, 0.12, 0.12), door=(0.15, 0.15, 0.15),
                  lens=(0.6, 0.8, 0.9, 0.4))
    for n, w in parts.items():
        c = colors.get(n, (0.7, 0.85, 0.95, 0.5) if n.startswith("ir") else (0.05, 0.05, 0.05))
        asm.add(w, name=n, color=cq.Color(*c))
    for n, w in refs.items():
        if isinstance(w, list):
            for i, x in enumerate(w):
                asm.add(x, name=f"ref_{n}{i + 1}", color=cq.Color(0.2, 0.5, 0.2))
        else:
            asm.add(w, name=f"ref_{n}", color=cq.Color(0.2, 0.5, 0.2))
    asm.save(str(OUT / "key_housing_assembly.step"))


def main():
    parts = build()
    refs = ref_bodies()
    info = {"params": {k: v for k, v in P.items()}, "bbox": {n: bbox(w) for n, w in parts.items()},
            "volume_mm3": {n: round(volume(w), 1) for n, w in parts.items()}}
    allp = None
    for w in parts.values():
        allp = w if allp is None else allp.union(w)
    info["overall_bbox"] = bbox(allp)
    info["checks"] = checks(parts, refs)
    if "--no-export" not in sys.argv:
        export(parts, refs)
    OUT.mkdir(exist_ok=True)
    (OUT / "report.json").write_text(json.dumps(info, indent=1, default=str))
    print(json.dumps({k: info[k] for k in ("overall_bbox", "checks", "volume_mm3")}, indent=1))


if __name__ == "__main__":
    main()
