#!/usr/bin/env python3
"""Parametric draft of the final Pocket Key housing (#14) and the final Key
PCB envelope it needs (#12). Draft v0.2, 2026-12-12.

v0.2 follows Roshan's render (pill-shaped fob, titanium side rails, full-height
black glass front, metal keyring loop on top).

Decisions (Roshan, 2026-12-12):
  * outer shell: SLM titanium TC4 (Ti6Al4V), JLC3DP
  * antenna:     the titanium frame stops 8 mm below the nRF52840 antenna; the
                 antenna end is a nylon (MJF PA12) cap
  * keyring:     a metal (Ti) loop is fine as long as the antenna area itself
                 is plastic; it sits in a channel on top of the nylon cap
  * OLED:        off-the-shelf 0.96" 4-pin I2C module, portrait, on 4 wires

Coordinates (mm), shared with docs/key_housing_draft.md:
  X across the Key, 0 = centre line, +X = button side, -X = USB-C side
  Y along the Key,  0 = PCB bottom edge (IR edge, goes into the Dock),
                    +Y toward the antenna / keyring end
  Z through,        0 = PCB front face (F.Cu, OLED side), +Z = front

Parts (exported to out/ as STEP + STL):
  frame       SLM Ti TC4   side rails + bottom (IR) wall + thin lip round the glass
  bail        SLM Ti TC4   keyring loop, bonded into the cap's top channel
  sled        MJF PA12     PCB carrier, battery bay + bottom end block
  cap         MJF PA12     antenna end, slides on from the top under the glass
  door        MJF PA12     pebble back battery door (hooks into cap, latch in sled)
  lens        clear SLA    full-height front glass (smoked + masked on the inside)
  ir_window   clear SLA    x2, glued into the bottom wall over IR TX / RX
  button_cap  SLA black    x3, flanged plungers for the side switches

Run:  python key_housing.py            (needs cadquery)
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
    # Final Key PCB (draft): 26.6 wide (the OLED module sets the inside width),
    # 57 long so the antenna sits 5 mm further from the battery than Rev 0.3.
    pcb_w=26.6, pcb_l=57.0, pcb_t=1.0, pcb_top_r=8.0,
    # PCB notches that clear the four titanium screw ears
    notch_x=9.2, notch_bot_y=6.0, notch_top_y0=41.1, notch_top_y1=45.6,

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
    aaa_y0=0.0,            # bay bottom (spring end); + end at aaa_y0 + bay_len
    door_t=1.5,

    # Outline in the front view: a pill with different end radii
    r_bot=7.0, r_top=12.0, out_top_y=64.5,
    # Titanium frame
    wall=1.8,              # SLM Ti: >=1.5 mm, 1.8 nominal (AGENTS.md)
    in_clear=0.6,          # module to Ti wall
    frame_y_top=45.2,      # metal stops here (antenna keep-out starts Y 53.2)
    edge_z=-9.0,           # frame back edge; door below this
    front_r=3.0,           # front edge rounding (rails curve into the glass)
    back_r=4.0,            # back edge rounding
    lens_inset=3.0,        # glass outline = outer outline inset by this

    # Antenna: MDBT50Q top 3.8 mm is the all-layer RF keep-out
    ant_y0=57.0 - 3.8,

    # Bottom / cap
    ir_face_y=-1.8,        # bottom (IR) face; sled end block below frame_bot_z
    frame_bot_z=-4.0,      # titanium bottom wall ends here
    # Keyring loop (Ti): ring in the XY plane, lower bar sits in a channel in the cap
    bail_outer=(22.0, 11.5, 5.5),   # width, height, corner radius
    bail_bar=3.0,                   # ring section in the XY plane
    bail_t=3.5, bail_z=-4.0,        # thickness in Z and its centre
    bail_y0=61.5,                   # bottom of the ring (4.5 mm above the PCB top)

    # Side features
    usb_y=11.0, usb_body=(7.35, 8.94), usb_overhang=0.77,   # body: depth (X), mouth width (Y)
    usb_hole=(10.0, 4.2), usb_recess=(12.8, 7.2), usb_recess_d=1.0,
    btn_y=(14.0, 22.0, 30.0), btn_slot=(4.0, 2.4), btn_z=-1.7,
    ir_x=7.5, ir_hole=(4.0, 2.0), ir_cb=(6.0, 3.0), ir_cb_d=1.0, ir_z=-1.8,

    # Screws: M2 from the back through the sled floor into the Ti ears
    # (ear y0, y1, inner x, screw x)
    ears=((2.2, 5.6, 9.5, 11.5), (41.5, 45.2, 10.8, 12.3)),
    ear_z=(-3.4, -1.2), pilot_d=1.6, clear_d=2.4,
    cap_screws=((-9.0, 53.0), (9.0, 53.0)),

    # Battery wires: contact -> hole in the sled floor -> PAD_BATT on the PCB's B side.
    # PAD_BATT+ must sit south of the isolation moat (vault side).
    batt_plus_pad=(-9.0, 31.0), batt_minus_pad=(4.2, 5.5),
    # Status LEDs (reverse-mount on B.Cu, shining through a PCB hole to the front)
    led_vault=(0.0, 7.0),     # below the OLED module, behind the glass
    led_comms=(8.0, 47.0),    # north of the moat, through a light hole in the cap, behind the glass
    # Isolation moat (same KiCad Y 15.5..18.5 as Rev 0.3)
    moat_y=(38.5, 41.5),
    # Sled rest pads under the PCB's B side (2 x 2 mm, no parts there on the PCB)
    sled_pads=((-3.5, 2.5), (3.5, 2.5), (-12.0, 17.6), (12.0, 18.0), (-12.0, 34.0), (12.0, 34.0),
               (-7.5, 55.0), (7.5, 55.0)),
)
p = P
p["in_x"] = p["mod_x"] / 2 + p["in_clear"]                   # 14.5 inside half-width
p["out_x"] = p["in_x"] + p["wall"]                           # 16.3 outer half-width
p["glass_z0"] = p["mod_gap"] + p["mod_pcb_t"]                # 2.5
p["glass_z1"] = p["glass_z0"] + p["glass_t"]                 # 4.0
p["lens_z0"] = p["glass_z1"] + p["lens_air"]                 # 4.2
p["lens_z1"] = p["lens_z0"] + p["lens_t"]                    # 5.4
p["front_z"] = p["lens_z1"] + p["lens_recess"]               # 5.7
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


def rrect_x(cy, cz, wy, hz, r, x0, x1):
    """Rounded rectangle (in YZ) cut along X."""
    return (cq.Workplane("YZ", origin=(x0, 0, 0)).center(cy, cz)
            .rect(wy, hz).extrude(x1 - x0).edges("|X").fillet(min(r, wy / 2 - 0.01, hz / 2 - 0.01)))


def rrect_y(cx, cz, wx, hz, r, y0, y1):
    s = cq.Workplane("XZ", origin=(0, y0, 0)).center(cx, cz).rect(wx, hz).extrude(-(y1 - y0))
    return s.edges("|Y").fillet(min(r, wx / 2 - 0.01, hz / 2 - 0.01))


def rrect_z(cx, cy, wx, wy, r, z0, z1):
    return (cq.Workplane("XY", origin=(0, 0, z0)).center(cx, cy).rect(wx, wy).extrude(z1 - z0)
            .edges("|Z").fillet(min(r, wx / 2 - 0.01, wy / 2 - 0.01)))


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
    """Cross-section (X, Z): flat front with rounded rails, sides down to the
    frame edge, rounded back edges, pebble back over the AAA cell."""
    ox, fz = p["out_x"] + grow, p["front_z"] + grow
    fr, br = p["front_r"], p["back_r"]
    pts = []
    pts += circle_pts(ox - fr, fz - fr, fr)
    pts += circle_pts(-(ox - fr), fz - fr, fr)
    pts += circle_pts(ox - br, p["edge_z"] - 1.5 + br - grow, br)
    pts += circle_pts(-(ox - br), p["edge_z"] - 1.5 + br - grow, br)
    pts += circle_pts(0, p["aaa_cz"], p["door_r_out"] + grow, 120)
    return hull2d(pts)


def pill_pts(inset=0.0, n=40):
    """Front-view outline (X, Y): straight sides, bottom corners r_bot, top corners r_top."""
    ox = p["out_x"] - inset
    yb, yt = p["ir_face_y"] + inset, p["out_top_y"] - inset
    rb, rt = max(p["r_bot"] - inset, 0.3), max(p["r_top"] - inset, 0.3)
    pts = []
    for (cx, cy, r, a0) in ((ox - rb, yb + rb, rb, -90), (ox - rt, yt - rt, rt, 0),
                            (-(ox - rt), yt - rt, rt, 90), (-(ox - rb), yb + rb, rb, 180)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n)
            pts.append((round(cx + r * math.cos(a), 4), round(cy + r * math.sin(a), 4)))
    return pts


def pill(inset=0.0, z0=-50, z1=50):
    return cq.Workplane("XY", origin=(0, 0, z0)).polyline(pill_pts(inset)).close().extrude(z1 - z0)


def pcb_shape_pts(grow=0.0, n=24):
    """Final Key PCB outline (no notches): rectangle with rounded top corners."""
    hw, L, r = p["pcb_w"] / 2 + grow, p["pcb_l"] + grow, p["pcb_top_r"] + grow
    y0 = -grow - 20 if grow > 0 else 0.0
    pts = [(-hw, y0), (hw, y0)]
    for (cx, a0) in ((hw - r, 0), (-(hw - r), 90)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n)
            pts.append((round(cx + r * math.cos(a), 4), round(L - r + r * math.sin(a), 4)))
    return pts


def pcb_prism(grow=0.0, z0=-50, z1=50):
    return cq.Workplane("XY", origin=(0, 0, z0)).polyline(pcb_shape_pts(grow)).close().extrude(z1 - z0)


def envelope(y0, y1, grow=0.0):
    pts = section_pts(grow)
    # Plane with local x = -X (section is symmetric), local y = +Z, normal +Y
    pl = cq.Plane(origin=(0, y0, 0), xDir=(-1, 0, 0), normal=(0, 1, 0))
    return cq.Workplane(pl).polyline(pts).close().extrude(y1 - y0).intersect(pill(-grow))


# ----------------------------------------------------------------------------
# Reference (non-printed) bodies for checks and renders
# ----------------------------------------------------------------------------
def ref_bodies():
    hw = p["pcb_w"] / 2
    pcb = pcb_prism(0, -p["pcb_t"], 0)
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
def lens_pocket():
    """Glass pocket from the front (0.3 mm all round the glass)."""
    return pill(p["lens_inset"] - 0.3, p["lens_z0"], p["front_z"] + 1)


def make_frame():
    ix = p["in_x"]
    y0, y1 = p["ir_face_y"], p["frame_y_top"]
    f = envelope(y0, y1).intersect(box(-50, 50, y0, y1, p["edge_z"], 50))
    # the bottom 1.8 mm only above frame_bot_z (the sled end block is below)
    f = f.cut(box(-50, 50, y0 - 1, 0, -50, p["frame_bot_z"]))
    # hollow: inside the rails, everything below the glass
    f = f.cut(pill(p["wall"], -50, p["lens_z0"] + 0.01).intersect(box(-ix, ix, 0, y1 + 1, -50, 50)))
    f = f.cut(box(-ix, ix, 0, y1 + 1, -50, p["lens_z0"] + 0.01))
    f = f.cut(lens_pocket())

    # Ledge under the glass edge: 1.5 mm thick (Z 2.7..4.2), from the rails 2.2 mm inwards,
    # clear of the module PCB (Z 2.5) and of the OLED glass (cut out with 0.4 mm)
    lz0 = p["lens_z0"] - 1.5
    ledge = pill(p["wall"] - 0.01, lz0, p["lens_z0"]).cut(pill(p["lens_inset"] + 1.0, -50, 50))
    ledge = ledge.intersect(box(-50, 50, 0, y1, -50, 50))
    gx0 = p["glass_off_x"] - p["glass_x"] / 2 - 0.4
    gx1 = p["glass_off_x"] + p["glass_x"] / 2 + 0.4
    gy0 = p["mod_y0"] + p["mod_y"] / 2 - p["glass_y"] / 2 - 0.4
    gy1 = p["mod_y0"] + p["mod_y"] / 2 + p["glass_y"] / 2 + 0.4
    ledge = ledge.cut(box(gx0, gx1, gy0, gy1, -50, 50))
    f = f.union(ledge)
    # Front clamp ribs (hold the PCB front face below the module)
    for sx in (-1, 1):
        x0, x1 = sorted((sx * (p["pcb_w"] / 2 - 0.3), sx * ix))
        f = f.union(box(x0, x1, p["notch_bot_y"] + 0.4, p["mod_y0"] - 0.5, 0.0, lz0 + 0.01))

    # Screw ears (M2: hand-tap the 1.6 mm pilot, or glue a nut on the front)
    ez0, ez1 = p["ear_z"]
    for (ya, yb, xi, sxp) in p["ears"]:
        for sx in (-1, 1):
            x0, x1 = sorted((sx * xi, sx * (ix + 0.5)))
            f = f.union(box(x0, x1, ya, yb, ez0, ez1).intersect(pill(0.5)))
            f = f.cut(cyl_z(sx * sxp, (ya + yb) / 2, p["pilot_d"] / 2, ez0 - 1, ez1 - 0.4))

    # USB-C (-X rail): through hole + outside recess for the cable overmold
    ox_ = -p["out_x"]
    uz = -p["pcb_t"] - p["usb_h"] / 2
    f = f.cut(rrect_x(p["usb_y"], uz, p["usb_hole"][0], p["usb_hole"][1], 1.8, ox_ - 1, -ix + 0.5))
    f = f.cut(rrect_x(p["usb_y"], uz, p["usb_recess"][0], p["usb_recess"][1], 3.2, ox_ - 1, ox_ + p["usb_recess_d"]))
    # Buttons (+X rail)
    for y in p["btn_y"]:
        f = f.cut(rrect_x(y, p["btn_z"], p["btn_slot"][0], p["btn_slot"][1], 0.8, ix - 0.5, p["out_x"] + 1))
    # IR windows (bottom wall): through hole + outside counterbore for the clear plug
    for sx in (-1, 1):
        f = f.cut(rrect_y(sx * p["ir_x"], p["ir_z"], p["ir_hole"][0], p["ir_hole"][1], 0.6, p["ir_face_y"] - 1, 0.5))
        f = f.cut(rrect_y(sx * p["ir_x"], p["ir_z"], p["ir_cb"][0], p["ir_cb"][1], 0.8,
                          p["ir_face_y"] - 1, p["ir_face_y"] + p["ir_cb_d"]))
    return f


def cap_pocket(z0, z1):
    """Inside of the cap: the PCB's top end (+0.5 mm) and the sled floor under it."""
    return pcb_prism(0.5, z0, z1).intersect(box(-50, 50, p["frame_y_top"] - 1, 100, -50, 50))


def make_sled():
    ix = p["in_x"] - 0.3                       # 0.3 mm to the Ti rail (+ SLM tolerance)
    fz0, fz1 = p["floor_z0"], p["floor_z1"]
    # floor plate behind the B.Cu parts, runs on under the antenna into the cap
    s = box(-ix, ix, 0.3, p["pcb_l"] + 0.2, fz0, fz1)
    for (x, y) in p["sled_pads"]:
        s = s.union(box(x - 1, x + 1, y - 1, y + 1, fz1 - 0.01, -p["pcb_t"]))
    # battery cradle ribs and + contact wall
    for sx in (-1, 1):
        x0, x1 = sorted((sx * (p["bay_r"] + 0.05), sx * (p["bay_r"] + 1.45)))
        s = s.union(box(x0, x1, 1.0, p["frame_y_top"], p["aaa_cz"], fz0 + 0.01))
    s = s.union(box(-6.0, 6.0, p["aaa_y1"], p["aaa_y1"] + 1.5, p["aaa_cz"] - p["bay_r"] + 0.3, fz0 + 0.01))
    # inside the frame: clear of the rails; inside the cap: inside the cap pocket
    s = s.intersect(pill(p["wall"] + 0.3).intersect(box(-50, 50, 0, p["frame_y_top"], -50, 50))
                    .union(cap_pocket(-50, 50).union(box(-6.3, 6.3, p["frame_y_top"] - 1, p["door_y"][1], -50, fz0))))
    # USB-C body cut-out
    hw = p["pcb_w"] / 2
    s = s.cut(box(-ix - 1, -hw - p["usb_overhang"] + p["usb_body"][0] + 0.35,
                  p["usb_y"] - p["usb_body"][1] / 2 - 0.35, p["usb_y"] + p["usb_body"][1] / 2 + 0.35, fz0 - 1, 0))
    # Bottom end block: full section below the titanium bottom wall (holds the - spring)
    endb = envelope(p["ir_face_y"], p["aaa_y0"] + 0.01).intersect(
        box(-50, 50, p["ir_face_y"], p["aaa_y0"] + 0.01, -50, p["frame_bot_z"]))
    s = s.union(endb)
    # link from the end block to the floor, inside the rails
    s = s.union(box(-ix, ix, p["aaa_y0"], 0.31, p["edge_z"], p["frame_bot_z"] - 0.3)
                .intersect(pill(p["wall"] + 0.3)))
    # battery cavity
    s = s.cut(cyl_y(0, p["aaa_cz"], p["bay_r"], p["aaa_y0"], p["aaa_y1"]))
    # contact plate slots (0.6 mm sheet contacts, 8 mm wide)
    s = s.cut(box(-4.2, 4.2, p["aaa_y0"] - 0.6, p["aaa_y0"] + 0.01, p["aaa_cz"] - 4.5, p["aaa_cz"] + 4.5))
    s = s.cut(box(-4.2, 4.2, p["aaa_y1"] - 0.01, p["aaa_y1"] + 0.6, p["aaa_cz"] - 4.5, p["aaa_cz"] + 4.5))
    # wire holes from the contacts to PAD_BATT+/- through the floor
    for (x, y) in (p["batt_plus_pad"], p["batt_minus_pad"]):
        s = s.cut(cyl_z(x, y, 0.8, fz0 - 6, fz1 + 1))
    # screw holes to the titanium ears (M2 x 4, head on the battery side)
    for (ya, yb, xi, sxp) in p["ears"]:
        for sx in (-1, 1):
            s = s.cut(cyl_z(sx * sxp, (ya + yb) / 2, p["clear_d"] / 2, fz0 - 5, fz1 + 1))
    # cap screw holes (M2 self-tapping into PA12, pilot 1.7)
    for (x, y) in p["cap_screws"]:
        s = s.cut(cyl_z(x, y, 0.85, fz0 - 1, fz1 + 1))
    # keep everything below the frame edge inside the door's inner surface
    keep = (box(-50, 50, -50, 100, p["edge_z"], 50)
            .union(envelope(p["ir_face_y"] - 1, p["out_top_y"], grow=-(p["door_t"] + 0.3)))
            .union(box(-50, 50, -50, p["door_y"][0], -50, 50)))
    s = s.intersect(keep)
    # door latch recess in the end block (bump on the door clicks in here)
    s = s.cut(box(-3.0, 3.0, p["door_y"][0] - 0.9, p["door_y"][0] + 0.01, p["edge_z"] - 2.2, p["edge_z"] - 1.0))
    return s


def bail_ring(grow=0.0):
    w, h, r = p["bail_outer"]
    b = p["bail_bar"]
    cy = p["bail_y0"] + h / 2
    outer = rrect_z(0, cy, w + 2 * grow, h + 2 * grow, r + grow, p["bail_z"] - p["bail_t"] / 2 - grow,
                    p["bail_z"] + p["bail_t"] / 2 + grow)
    inner = rrect_z(0, cy, w - 2 * b - 2 * grow, h - 2 * b - 2 * grow, max(r - b - grow, 0.3), -50, 50)
    return outer.cut(inner)


def make_bail():
    return bail_ring()


def make_cap():
    y0, y1 = p["frame_y_top"], p["out_top_y"]
    c = envelope(y0, y1)
    # the door covers the cap's back for the first few mm
    c = c.cut(envelope(y0 - 0.01, p["door_y"][1]).intersect(box(-50, 50, y0 - 0.01, p["door_y"][1], -50, p["edge_z"])))
    # glass pocket (the glass is bonded to the frame; the cap slides in under it)
    c = c.cut(lens_pocket())
    # inside pocket: PCB top end + MDBT50Q + sled floor slide in from -Y
    c = c.cut(cap_pocket(p["floor_z0"] - 0.05, 0.4))
    # space for the battery + contact wall
    c = c.cut(box(-6.3, 6.3, y0 - 1, p["door_y"][1] + 0.01, -50, p["floor_z0"]))
    # slots for the door's two top tabs
    for sx in (-1, 1):
        c = c.cut(box(sx * 9 - 2.2, sx * 9 + 2.2, p["door_y"][1] - 0.01, p["door_y"][1] + 2.4,
                      p["edge_z"] - 1.9, p["edge_z"] - 0.4))
    # light hole for the Comms status LED, under the glass
    c = c.cut(cyl_z(p["led_comms"][0], p["led_comms"][1], 0.75, 0.0, 50))
    # channel for the Ti keyring loop (open to the top; loop bonded in with epoxy)
    c = c.cut(bail_channel())
    # two M2 screws from the back into the sled floor (counterbored)
    for (x, y) in p["cap_screws"]:
        c = c.cut(cyl_z(x, y, 1.2, -50, p["floor_z0"] + 0.01))
        c = c.cut(cyl_z(x, y, 2.1, -50, p["floor_z0"] - 6.0))
    return c


def bail_channel():
    """Slot in the cap top for the loop's lower bar: the bar's footprint
    (+0.15 mm) swept straight up out of the cap."""
    w, h, r = p["bail_outer"]
    g = 0.15
    z0, z1 = p["bail_z"] - p["bail_t"] / 2 - g, p["bail_z"] + p["bail_t"] / 2 + g
    lower = bail_ring(g).intersect(box(-50, 50, p["bail_y0"] - 1, p["bail_y0"] + r, -50, 50))
    sweep = box(-w / 2 - g, w / 2 + g, p["bail_y0"] + r - 0.01, 100, z0, z1).cut(
        box(-w / 2 + p["bail_bar"] - g + 0.01, w / 2 - p["bail_bar"] + g - 0.01, -50, 100, -50, 50))
    return lower.union(sweep)


def make_door():
    y0, y1 = p["door_y"]
    outer = envelope(y0, y1).intersect(box(-50, 50, y0, y1, -50, p["edge_z"]))
    inner = envelope(y0 - 1, y1 + 1, grow=-p["door_t"]).intersect(box(-50, 50, y0 - 1, y1 + 1, -50, p["edge_z"] + 1))
    d = outer.cut(inner)
    # locating lip inside the titanium rails
    ix = p["in_x"] - 0.4
    lip = box(-ix, ix, y0 + 6.5, p["frame_y_top"] - 0.5, p["edge_z"] - 0.01, p["edge_z"] + 1.0)
    lip = lip.cut(box(-ix + 1.0, ix - 1.0, y0, y1, -50, 50))
    d = d.union(lip)
    # top tabs into the cap
    for sx in (-1, 1):
        d = d.union(box(sx * 9 - 2.0, sx * 9 + 2.0, y1 - 1.0, y1 + 2.0, p["edge_z"] - 1.7, p["edge_z"] - 0.6))
    # latch bump at the bottom end
    d = d.union(box(-2.8, 2.8, y0 - 0.8, y0 + 0.5, p["edge_z"] - 2.0, p["edge_z"] - 1.2))
    # keep clear of the battery
    d = d.cut(cyl_y(0, p["aaa_cz"], p["bay_r"] + 0.25, y0 - 2, y1 + 2))
    return d


def make_lens():
    return pill(p["lens_inset"], p["lens_z0"], p["lens_z1"])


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
    parts = dict(frame=make_frame(), bail=make_bail(), sled=make_sled(), cap=make_cap(), door=make_door(),
                 lens=make_lens())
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
    res["bail_to_pcb_top_mm"] = round(p["bail_y0"] - p["pcb_l"], 2)
    return res


def export(parts, refs):
    OUT.mkdir(exist_ok=True)
    (OUT / "step").mkdir(exist_ok=True)
    (OUT / "stl").mkdir(exist_ok=True)
    for n, w in parts.items():
        cq.exporters.export(w, str(OUT / "step" / f"{n}.step"))
        cq.exporters.export(w, str(OUT / "stl" / f"{n}.stl"), tolerance=0.02, angularTolerance=0.15)
    asm = cq.Assembly(name="key_housing_v0_2")
    colors = dict(frame=(0.45, 0.45, 0.48), bail=(0.45, 0.45, 0.48), sled=(0.1, 0.1, 0.1), cap=(0.12, 0.12, 0.12), door=(0.15, 0.15, 0.15),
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
