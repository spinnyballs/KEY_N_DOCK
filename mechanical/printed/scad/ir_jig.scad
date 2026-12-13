// IR alignment jig for the snapped Rev A (or modular carrier) Key and Dock halves.
// Plan: docs/ir_calibration_plan.md §2 and §5 (decision I3).
//
// The Dock half lies flat on four standoffs. The Key half stands upright on a
// frame, its bottom edge over the Dock's top-view optics, folded up from the
// snap seam like a hinge: board X stays X (D1 over Q101, Q1 over D101), so its
// F.Cu side (components) faces -Y, the Dock's bottom edge, and its B.Cu side
// faces +Y, where the frame holds it. Settings:
//   gap    0..8 mm  : printed shims under the two legs (0.5 + 1 + 2 + 5 mm per side)
//   Y offset ±2 mm  : both towers slide on slotted feet (scale on the base)
//   X offset ±2 mm  : spacer plates between legs and frame arms
//   tilt   0/±5/±10°: detent holes on the frame arms; the tilt axis runs
//                     along the Key's bottom edge on the optical line, so
//                     tilting barely moves the emitter spot
//   lens coupons     : the optic bridge holds 0, 1 or 2 coupons in the path,
//                     with a matte-black divider rib between TX and RX
//   magnet           : pocket for one N52 Ø5 × 2 mm disc behind U13
//
// World coordinates: X, Y = Dock board-local (Dock half y 0..45, optics at
// y = 29), Z up from the top of the base plate.
//
// Render one part:  openscad -D 'part="base"' -o base.stl ir_jig.scad
// Parts: assembly, base, tower_l, tower_r, leg_l, leg_r, frame, bridge,
//        shims, spacers, coupon_single, coupon_half
include <boards.scad>

part = "assembly";
// Assembly preview settings (they don't change any printed part)
gap  = 2;      // mm, Key edge above the Dock optic tops
tilt = 0;      // degrees, one of -10, -5, 0, 5, 10
show_boards = true;
board_kind = "reva";   // which mock-up to show in the assembly
coupon_t = 1.0;        // lens coupon thickness for part = coupon_*

// ------------------------------------------------------------------ parameters
clr        = 0.25;     // FDM clearance for sliding fits
m3         = 3.4;      // M3 clearance hole
m3_tap     = 2.7;      // M3 screw straight into PETG
m3_nut_af  = 5.7;      // nut across flats + clearance
m3_nut_t   = 2.6;
base_t     = 5;
standoff_h = 8;        // Dock B.Cu height above the base (clears THT pins)
optic_h    = 2.8;      // VSMY2940 / VEMT2020 height above the Dock PCB (check with calipers)
key_axis   = 0.9;      // D1/Q1 optical axis above the Key F.Cu face
dock_top   = standoff_h + pcb_t;      // Z of the Dock F.Cu surface
zo         = dock_top + optic_h;      // Z of the optic tops = Key edge at gap 0
axis_y     = dock_optic_y;            // optical line
key_f_y    = axis_y + key_axis;       // Key F.Cu face (F side faces -Y: the board is folded up at the seam)
key_b_y    = key_f_y + pcb_t;         // Key B.Cu face (+Y side, against the frame)
// The frame and the optic bridge are modelled on the -Y side of the optical
// line ("m_" values) and then mirrored to +Y by flip_y(). Mirroring in Y keeps
// every X and height, so H1, the lip, the rest pads and the magnet stay on the
// same board features.
m_key_f_y  = axis_y - key_axis;
m_key_b_y  = m_key_f_y - pcb_t;

// Frame (moves with the Key). Coordinates are relative to the pivot
// (Y = axis_y, Z = key edge); w = height above the Key edge.
boss_l   = 8;                 // boss length: clears THT pins on the Key B.Cu side
plate_y0 = m_key_b_y - boss_l - 4;   // 4 mm backing plate (mirrored: ends up at +Y)
plate_y1 = m_key_b_y - boss_l;
plate_w0 = 16;  plate_w1 = 56;
boss_d   = 7;
// [x, w, screw?]  One M3 screw through H1; the board is pressed flat on three
// rest pads by a lip on the right arm. (A boss at H2 would hit the pins of the
// carrier's U2 socket, so the right side is clipped instead.)
key_mounts = [[4.5, 48.5, true], [99, 42, false], [12, 36, false], [70, 20, false]];
clip_w   = [40, 50];    // lip over the Key's F side at its right edge (clear of carrier JP_COMMS)
mag_x    = 52.5;        // U13 is at x 52.5 on the carrier, 50.0 on Rev A (2.5 mm off still trips)
mag_d    = 5.3;  mag_depth = 2.1;   // one Ø5 × 2 mm N52 disc (~0.1 T at U13, far above its trip point)
fin_y0   = 23.9;        // finger back face before flip_y() (2.3 mm thick finger; ends up at y 31.8..34.1)
r_slot   = 30;  r_det = 60;         // clamp slot and detent radii from the pivot
tilts    = [-10, -5, 0, 5, 10];

// X layout (left side; the right side mirrors about x = 50)
arm_x0 = -8;  arm_x1 = -1;    // frame arm
spc    = 2;                    // nominal spacer stack between arm and leg
leg_x1 = arm_x0 - spc;  leg_x0 = leg_x1 - 5;
col_x1 = leg_x0;  col_x0 = col_x1 - 15;
// Y layout of the towers: clear of the Rev A Dock USB-C plug (y 20..34) and
// the carrier Pico USB (y 8..17) on the left, and the microSD on the right.
tw_y0 = 36;  tw_y1 = 50;
shelf_z = zo + 22;            // leg bottom rests here at gap 0
leg_w0 = 22;  leg_w1 = 68;    // leg extent above the Key edge
leg_y0 = 22;                  // leg reaches down to the pins on the optical line
clamp_y = 45;  clamp_w = [30, 60];
col_h  = zo + 8 + leg_w1 + 3;
foot_x0 = col_x0 - 5;  foot_y0 = tw_y0 - 3;  foot_y1 = tw_y1 + 3;  foot_t = 4;
foot_slots = [[col_x0 - 2.5, tw_y0 + 2], [col_x0 - 2.5, tw_y1 - 2]];
yoff = 2;                     // ± Y travel

base_x0 = foot_x0 - 4;  base_x1 = 100 - base_x0;
base_y0 = -5;  base_y1 = foot_y1 + yoff + 3;

// Optic bridge
br_x0 = 38;  br_x1 = 62;  br_y0 = 22;  br_y1 = 36;
br_under = 3.0;  br_t = 2.0;            // plate underside / thickness above the Dock PCB
seat_z = br_under + 1.0;                // coupon seat height above the Dock PCB (pocket 1 mm deep)
slot_y0 = 24.5;  slot_y1 = 33.0;        // open slot: the Key can reach the optics with no coupon
cp_x = 22;  cp_y = 12.5;                // coupon size (Y spans the slot plus 2 mm ledges)
cp_y0 = 22.5;
fin_x0 = 52.5 - 6;  fin_x1 = 52.5 + 6;  // ledge cut-out under the magnet finger

$fn = 40;
eps = 0.01;

// ------------------------------------------------------------------ helpers
module hex(af, h) cylinder(d = af / cos(30), h = h, $fn = 6);

// Mirror helper for the right-hand parts
module mirror_r() translate([100, 0, 0]) mirror([1, 0, 0]) children();
// Mirror through the optical line: -Y side model -> +Y side part
module flip_y() translate([0, 2 * axis_y, 0]) mirror([0, 1, 0]) children();

// YZ-plane shape extruded along X between x0 and x1
module yz(x0, x1) translate([x0, 0, 0]) rotate([90, 0, 90]) linear_extrude(x1 - x0) children();

function polar(r, a) = [axis_y + r * sin(a), r * cos(a)];   // [y, w] around the pivot

// ------------------------------------------------------------------ base
module base() {
    difference() {
        translate([base_x0, base_y0, -base_t]) cube([base_x1 - base_x0, base_y1 - base_y0, base_t]);
        // window under the board: room for THT pins, less plastic
        translate([12, 10, -base_t - 1]) cube([76, 24, base_t + 2]);
        // tower screws (M3 straight into PETG), one pair per side
        for (s = foot_slots) for (m = [0, 1])
            translate([m ? 100 - s[0] : s[0], s[1], -base_t - 1]) cylinder(d = m3_tap, h = base_t + 2);
        // Y offset scale beside each foot's -Y edge: ticks every 0.5 mm, long ones at -2, 0, +2
        y_ticks();
        mirror_r() y_ticks();
    }
    // Dock standoffs, M3 screw straight in
    for (h = dock_holes) translate([h[0], h[1], 0]) difference() {
        cylinder(d = 7, h = standoff_h);
        translate([0, 0, 2]) cylinder(d = m3_tap, h = standoff_h);
    }
    // labels
    translate([50, base_y0 + 1.5, 0]) linear_extrude(0.6)
        text("KEY_N_DOCK IR jig", size = 4, halign = "center");
}

module y_ticks() for (i = [-4 : 4]) {
    l = i % 4 == 0 ? 3 : 1.6;
    translate([foot_x0 - 0.5 - l, foot_y0 + i * 0.5 - 0.15, -0.4]) cube([l, 0.3, 1]);
}

// ------------------------------------------------------------------ towers
// Column with a vertical clamp slot, a shelf the leg rests on, and a slotted foot.
module tower_l() {
    difference() {
        union() {
            // foot
            translate([foot_x0, foot_y0, 0]) cube([col_x1 - foot_x0 + 5, foot_y1 - foot_y0, foot_t]);
            // column
            translate([col_x0, tw_y0, 0]) cube([col_x1 - col_x0, tw_y1 - tw_y0, col_h]);
            // shelf under the leg
            translate([col_x1 - eps, tw_y0, 0]) cube([5 + eps, tw_y1 - tw_y0, shelf_z]);
        }
        // clamp slot through the column (X direction)
        hull() for (z = [shelf_z + 4, col_h - 4])
            translate([col_x0 - 1, clamp_y, z]) rotate([0, 90, 0]) cylinder(d = m3, h = 30);
        // foot slots for Y adjustment
        for (s = foot_slots) hull() for (dy = [-yoff, yoff])
            translate([s[0], s[1] + dy, -1]) cylinder(d = m3, h = foot_t + 2);
        // index notch at the foot's -Y edge (reads the base scale)
        translate([foot_x0 - 1, foot_y0 - 1, foot_t - 1]) cube([4, 1.5, 2]);
    }
}
module tower_r() mirror_r() tower_l();

// ------------------------------------------------------------------ legs
// Plate in the YZ plane, clamped to the column; carries the two frame pins.
// leg_l() is drawn at gap = 0; the assembly lifts it by the gap.
module leg_l() {
    ze = zo;
    difference() {
        yz(leg_x0, leg_x1) hull() {
            translate([tw_y0, ze + leg_w0]) square([tw_y1 - tw_y0, leg_w1 - leg_w0]);
            translate([leg_y0, ze + r_slot - 6]) square([1, r_det - r_slot + 12]);
        }
        // pin holes on the optical line (frame clamp at R30, detent at R60)
        for (r = [r_slot, r_det]) translate([leg_x0 - 1, axis_y, ze + r]) rotate([0, 90, 0]) cylinder(d = m3, h = 10);
        // clamp nuts on the inner face, screws come through the column slot
        for (w = clamp_w) {
            translate([leg_x0 - 1, clamp_y, ze + w]) rotate([0, 90, 0]) cylinder(d = m3, h = 10);
            translate([leg_x1 - m3_nut_t, clamp_y, ze + w]) rotate([0, 90, 0]) rotate([0, 0, 30]) hex(m3_nut_af, m3_nut_t + 1);
        }
    }
}
module leg_r() mirror_r() leg_l();

// ------------------------------------------------------------------ frame
// Drawn with the pivot at (Y = axis_y, Z = 0); the assembly moves it to the Key edge.
// frame_m() is the -Y side model; frame() is the real part (plate on the +Y side).
module arm_profile() intersection() {
    translate([plate_y0, -20]) square([100, 120]);   // nothing below the plate: prints flat
    hull() {
        translate([plate_y0, plate_w0]) square([plate_y1 - plate_y0, plate_w1 - plate_w0]);
        for (a = [tilts[0], tilts[len(tilts) - 1]]) translate(polar(r_det, a)) circle(r = 5);
        for (a = [-12, 12]) translate(polar(r_slot, a)) circle(r = 5);
    }
}

module arm_l(right = false) {
    difference() {
        yz(arm_x0, arm_x1) arm_profile();
        // detent holes at R60: the arm is rotated by `tilt`, so hole -a lines up with the leg pin
        for (a = tilts) {
            p = polar(r_det, a);
            translate([arm_x0 - 1, p[0], p[1]]) rotate([0, 90, 0]) cylinder(d = m3, h = 20);
            translate([arm_x1 - m3_nut_t, p[0], p[1]]) rotate([0, 90, 0]) rotate([0, 0, 30]) hex(m3_nut_af, m3_nut_t + 1);
        }
        // clamp slot at R30, ±12°, with a nut channel on the inner face
        for (i = [-12 : 1 : 11]) hull() for (a = [i, i + 1]) {
            p = polar(r_slot, a);
            translate([arm_x0 - 1, p[0], p[1]]) rotate([0, 90, 0]) cylinder(d = m3, h = 20, $fn = 16);
        }
        for (i = [-12 : 1 : 11]) hull() for (a = [i, i + 1]) {
            p = polar(r_slot, a);
            translate([arm_x1 - m3_nut_t, p[0], p[1]]) rotate([0, 90, 0]) cylinder(d = m3_nut_af, h = m3_nut_t + 1, $fn = 16);
        }
        // tilt labels on the inner face: pin the leg through hole "a" for a tilt of a degrees
        // (positive = Key top leans back toward the frame, +Y after flip_y())
        // The label next to the backing plate is a little smaller and nudged away from it,
        // so the plate does not cover its minus sign.
        for (a = tilts) {
            near = a == tilts[0];
            p = polar(r_det - 7, a);
            translate([arm_x1 - 0.5, p[0] + (near ? 0.85 : 0), p[1]]) rotate([90, 0, 90])
                linear_extrude(1) {
                    // pre-mirrored on the left arm so it reads correctly after flip_y(); the right arm
                    // is mirrored once more by mirror_r(), so its text stays as it is
                    if (right) text(str(a), size = near ? 2.0 : 2.4, halign = "center", valign = "center");
                    else mirror([1, 0, 0]) text(str(a), size = near ? 2.0 : 2.4, halign = "center", valign = "center");
                }
        }
    }
}

module frame() flip_y() frame_m();
module frame_m() {
    difference() {
        union() {
            // backing plate with a lightening window
            difference() {
                translate([arm_x1 - eps, plate_y0, plate_w0]) cube([100 - 2 * arm_x1 + 2 * eps, plate_y1 - plate_y0, plate_w1 - plate_w0]);
                translate([20, plate_y0 - 1, plate_w0 + 8]) cube([60, plate_y1 - plate_y0 + 2, plate_w1 - plate_w0 - 16]);
            }
            arm_l();
            mirror_r() arm_l(true);
            // bosses / rest pads between plate and Key B.Cu (6 mm, clears THT pins)
            for (m = key_mounts)
                translate([m[0], plate_y1 - eps, m[1]]) rotate([-90, 0, 0]) cylinder(d = boss_d, h = m_key_b_y - plate_y1 + eps);
            // magnet finger behind U13 (narrow in X: carrier socket pins at x 47.4 and 65.2;
            // thin in Y: the carrier's Pico sits under it), joined to the plate high up
            translate([mag_x - 3.6, fin_y0, 0.8]) cube([7.2, m_key_b_y - 0.3 - fin_y0, plate_w0 + 1]);
            translate([mag_x - 3.6, plate_y1 - eps, 14]) cube([7.2, fin_y0 - plate_y1 + 2 * eps, plate_w0 + 1 - 14]);
            // lip on the right arm that presses the Key's right edge onto the pads
            translate([100 - 1.6, m_key_b_y, clip_w[0]]) cube([1.6 - arm_x1 + eps, pcb_t + 0.1 + 1.6, clip_w[1] - clip_w[0]]);
            translate([100 + 0.3, plate_y1 - eps, clip_w[0]]) cube([-arm_x1 - 0.3 + eps, m_key_b_y - plate_y1 + pcb_t + 1.7, clip_w[1] - clip_w[0]]);
        }
        // slot for the Key board under the lip (board slides in from the left before the H1 screw)
        translate([100 - 1.7, m_key_b_y - 0.05, clip_w[0] - 1]) cube([2.0, pcb_t + 0.15, clip_w[1] - clip_w[0] + 2]);
        // M3 screw through the Key's H1 straight into the boss
        for (m = key_mounts) if (m[2]) translate([m[0], m_key_b_y - 9, m[1]]) rotate([-90, 0, 0]) cylinder(d = m3_tap, h = 10);
        // lightening holes in the rest pads are not needed; pads are solid
        // magnet pocket (opens toward the Key) + push-out hole
        translate([mag_x, m_key_b_y - 0.3 - mag_depth, hall_w]) rotate([-90, 0, 0]) cylinder(d = mag_d, h = mag_depth + 1);
        translate([mag_x, plate_y0 - 1, hall_w]) rotate([-90, 0, 0]) cylinder(d = 2, h = 20);
        // labels
        translate([50, plate_y0 + 0.5, plate_w1 - 5]) rotate([90, 0, 0]) linear_extrude(1)
            mirror([1, 0, 0]) text("KEY B.Cu side", size = 3.5, halign = "center", valign = "center");
    }
}

// ------------------------------------------------------------------ optic bridge
// Sits loose on the Dock PCB over Q101/D101: line the rib up between the two
// optics by eye (the slot leaves ±3 mm of slack) and hold it with a dab of
// Blu Tack under the feet. Z = 0 is the Dock PCB surface. Prints upside down.
// The cut-out for the magnet finger is on the +Y ledge (the frame side).
module bridge() flip_y() bridge_m();
module bridge_m() {
    difference() {
        union() {
            // plate (2 mm) with the coupon pocket recessed 1 mm into its top
            translate([br_x0, br_y0, br_under]) cube([br_x1 - br_x0, br_y1 - br_y0, br_t]);
            // corner feet
            for (x = [br_x0, br_x1 - 2], y = [br_y0, br_y1 - 2]) translate([x, y, 0]) cube([2, 2, br_under + eps]);
            // divider rib between the two channels: optic-top height under the slot,
            // up to the plate under the ledges so it ties both plate strips together
            translate([50 - 0.6, br_y0, 0]) cube([1.2, br_y1 - br_y0, optic_h]);
            for (y = [[br_y0, slot_y0], [slot_y1, br_y1]]) translate([50 - 0.6, y[0], 0]) cube([1.2, y[1] - y[0], br_under + eps]);
            // low bar under the magnet finger, replacing that piece of the -Y ledge
            translate([fin_x0, br_y0, 0]) cube([fin_x1 - fin_x0, slot_y0 - br_y0, 1.2]);
            for (x = [fin_x0, fin_x1 - 2]) translate([x, br_y0, 0]) cube([2, slot_y0 - br_y0, br_under + eps]);
        }
        // room for the magnet finger: the -Y ledge drops to the low bar here
        translate([fin_x0 + 2, br_y0 - 1, 1.2]) cube([fin_x1 - fin_x0 - 4, slot_y0 - br_y0 + 1 + eps, 10]);
        // coupon pocket
        translate([br_x1 / 2 + br_x0 / 2 - cp_x / 2, cp_y0, seat_z]) cube([cp_x, cp_y, br_t]);
        // open slot across the whole bridge: light path, and room for the Key edge with no coupon
        translate([br_x0 - 1, slot_y0, br_under - eps]) cube([br_x1 - br_x0 + 2, slot_y1 - slot_y0, br_t + 1]);
    }
}

// ------------------------------------------------------------------ small parts
module shim(t) difference() {
    cube([5 - 2 * clr, tw_y1 - tw_y0 - 2, t]);
    if (t >= 2) translate([2.4, 6, t - 0.5]) linear_extrude(1) text(str(t), size = 3, halign = "center", valign = "center");
}
// Two sets (left + right): 0.5 + 1 + 2 + 5 mm gives 0, 0.5, 1, 2, 3, 5, 8 and more.
module shims() for (s = [0, 1], i = [0 : 3]) translate([i * 8, s * 16, 0]) shim([0.5, 1, 2, 5][i]);

// Spacer plates between leg and arm, one per side: stack values 0..4 mm set
// the X offset (left stack + right stack = 4 mm; offset = (left - 2) mm toward +X... see README).
module spacer(t) difference() {
    hull() for (r = [r_slot, r_det]) translate([0, r]) cylinder(d = 8, h = t);
    for (r = [r_slot, r_det]) translate([0, r, -1]) cylinder(d = m3, h = t + 2);
}
module spacers() for (s = [0, 1], i = [0 : 3]) translate([i * 11 + s * 50, -20, 0]) spacer([0.5, 1, 2, 2][i]);

// Lens coupons: order clear + smoked SLA from JLC3DP (decision I2); FDM copies are for fit only.
module coupon(len, t) difference() {
    cube([len - 2 * 0.15, cp_y - 0.3, t]);
    // tiny corner chamfer marks the "Dock side" face
    translate([-1, -1, -1]) rotate([0, 0, 45]) cube([2, 2, t + 2]);
}
module coupon_single(t = 1.0) coupon(cp_x, t);
module coupon_half(t = 1.0) coupon((cp_x - 1.2) / 2, t);

// ------------------------------------------------------------------ assembly
module key_pose() {
    translate([0, 0, zo + gap]) translate([0, axis_y, 0]) rotate([-tilt, 0, 0]) translate([0, -axis_y, 0]) children();
}

module assembly() {
    color("#333") base();
    color("#444") { tower_l(); tower_r(); }
    color("#555") translate([0, 0, gap]) { leg_l(); leg_r(); }
    color("#2a2a2a") key_pose() frame();
    color("#111") translate([0, 0, dock_top]) bridge();
    if (show_boards) {
        dock_placed(board_kind, true);   // Dock half lying flat, cable plugs in red
        key_placed(board_kind);          // Key half standing up, F side facing -Y
    }
}

// Plug-in modules on the carrier, as boxes [x0, y0, x1, y1, z0, z1] above the carrier F.Cu
// (8.5 mm socket + 2.5 mm header plastic, then board + parts). Breakouts 21 x 51 mm.
carrier_modules = [
    [56.3 - 10.5, 74 - 25.5, 56.3 + 10.5, 74 + 25.5, 11, 14.6],   // U1 STM32 breakout
    [84 - 10.5, 74 - 25.5, 84 + 10.5, 74 + 25.5, 11, 16.5],       // U2 nRF breakout (USB-C, module)
    [32 - 25.5, 12.5 - 10.5, 32 + 25.5, 12.5 + 10.5, 11, 13.5],   // Raspberry Pi Pico (board + chips)
    [32 - 25.5, 12.5 - 4, 32 - 20.5, 12.5 + 4, 11, 14.8],         // Pico micro-USB end
];
// Cable plugs that must stay free, [x0, y0, x1, y1, z0, z1] above the board F.Cu.
reva_plugs = [[-30, 27 - 6.5, -0.8, 27 + 6.5, -1.6, 5.0]];          // Rev A Dock USB-C J101 plug + cable
carrier_plugs = [[-30, 12.5 - 5, 6.5, 12.5 + 5, 10.5, 17]];         // Pico micro-USB plug + cable

module box(b) translate([b[0], b[1], b[4]]) cube([b[2] - b[0], b[3] - b[1], b[5] - b[4]]);

module mockup_half(b, region, plugs = false) {
    color("#1a1a1a", 0.9) linear_extrude(pcb_t) board_2d(b, region);
    color("#c8a040") for (p = bparts(b)) {
        y_mid = (p[2] + p[4]) / 2;
        if (p[6] == 1 && ((region == "key" && y_mid > seam_hi) || (region == "dock" && y_mid < seam_lo)))
            translate([p[1], p[2], pcb_t]) cube([p[3] - p[1], p[4] - p[2], p[5]]);
    }
    if (b == "carrier") color("#3a6") for (m = carrier_modules)
        if ((region == "key") == (m[1] > seam_hi)) translate([0, 0, pcb_t]) box(m);
    if (plugs && region == "dock") color("#a33", 0.6) for (pl = (b == "reva" ? reva_plugs : carrier_plugs))
        translate([0, 0, pcb_t]) box(pl);
}

// Placed copies, used by the assembly view and by tools/check_jig.sh
module dock_placed(b, plugs = false) translate([0, 0, standoff_h]) mockup_half(b, "dock", plugs);
// A pure rotation (no mirror): board x -> X, board y -> Z, F.Cu normal -> -Y.
module key_placed(b) key_pose() translate([0, key_f_y, 0]) rotate([90, 0, 0])
    translate([0, -seam_hi, -pcb_t]) mockup_half(b, "key");

// ------------------------------------------------------------------ print layouts
// Each part is rotated so it prints flat without supports.
if (part == "assembly") assembly();
else if (part == "base") translate([0, 0, base_t]) base();
else if (part == "tower_l") tower_l();
else if (part == "tower_r") tower_r();
else if (part == "leg_l") rotate([0, -90, 0]) translate([-leg_x0, 0, 0]) leg_l();
else if (part == "leg_r") rotate([0, 90, 0]) translate([-(100 - leg_x0), 0, 0]) leg_r();
else if (part == "frame") rotate([-90, 0, 0]) translate([0, -(2 * axis_y - plate_y0), 0]) frame();
else if (part == "bridge") rotate([180, 0, 0]) translate([0, 0, -(br_under + br_t)]) bridge();
else if (part == "shims") shims();
else if (part == "spacers") spacers();
else if (part == "coupon_single") coupon_single(coupon_t);
else if (part == "coupon_half") coupon_half(coupon_t);
