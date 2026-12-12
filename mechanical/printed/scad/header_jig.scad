// Header soldering jigs: hold every through-hole header square to the board
// while you solder it from the other side.
//
// How to use: drop the loose headers into the jig (male headers long pins
// down, sockets mating end down, JST body down), lay the board on top with the
// header side facing down, so the pins come up through it, then solder the
// pins from above. The board rests on the header bodies and on the posts, so
// it stays level and every header ends up straight.
//
//   board = "reva"    : Rev A, all headers + J_AAA on F.Cu (board F side down)
//   board = "carrier" : modular carrier, 8.5 mm module/Pico sockets + headers on F.Cu
//   board = "u1"/"u2" : breakout edge headers J1/J2 on the bottom side (bottom side down).
//                       Same pin pattern as a Raspberry Pi Pico, so it works for that too.
//
//   openscad -D 'board="carrier"' -o carrier_header_jig.stl header_jig.scad
include <boards.scad>

board  = "reva";
zb     = 12.0;    // height of the board's header-side face above the bed
base_t = 2.0;
pin_d  = 1.15;    // 0.64 mm square pins, 0.9 mm diagonal
male_body = 2.5;  // male header plastic height
sock_body = 8.5;  // female socket height
jst_body  = 6.0;  // JST PH 2P vertical body height
pocket    = 2.0;  // depth of the pocket that holds a socket / JST body square
margin    = 1.6;  // block wall around a header body
$fn = 16;

// Headers on the side that faces down in the jig
side = (board == "u1" || board == "u2") ? -1 : 1;
W = bsize(board)[0];
H = bsize(board)[1];
// Board seen from below: F-side jigs mirror X (the board is flipped face down).
function fx(x) = side == 1 ? W - x : x;

function minx(ps) = min([for (p = ps) fx(p[0])]);
function maxx(ps) = max([for (p = ps) fx(p[0])]);
function miny(ps) = min([for (p = ps) p[1]]);
function maxy(ps) = max([for (p = ps) p[1]]);
function body_h(k) = k == 0 ? male_body : k == 1 ? sock_body : jst_body;

function hb_box(hd) = let(k = hd[1], ps = hd[3],
    jx = k == 2 ? 1.0 : 0, jy = k == 2 ? 1.2 : 0)   // JST PH body is larger than its pins
    [minx(ps) - 1.27 - jx, miny(ps) - 1.27 - jy, maxx(ps) + 1.27 + jx, maxy(ps) + 1.27 + jy];
function hb_top(k) = k == 0 ? zb - male_body : zb - body_h(k) + pocket;

module header_block(hd) {          // solid block under one header body
    b = hb_box(hd);
    translate([b[0] - margin, b[1] - margin, 0]) cube([b[2] - b[0] + 2 * margin, b[3] - b[1] + 2 * margin, hb_top(hd[1])]);
}
module header_cut(hd) {            // pin holes (male) or body pocket (socket / JST)
    k = hd[1];  b = hb_box(hd);
    if (k == 0)
        for (p = hd[3]) translate([fx(p[0]), p[1], base_t]) cylinder(d = pin_d, h = zb);
    else {
        translate([b[0] - 0.15, b[1] - 0.15, hb_top(k) - pocket]) cube([b[2] - b[0] + 0.3, b[3] - b[1] + 0.3, zb]);
        for (p = hd[3]) translate([fx(p[0]), p[1], base_t]) cylinder(d = pin_d + 0.4, h = zb);
    }
    // male headers: keep the space above the block free for the plastic body
    if (k == 0) translate([b[0] - 0.15, b[1] - 0.15, hb_top(k)]) cube([b[2] - b[0] + 0.3, b[3] - b[1] + 0.3, zb]);
}

module post(x, y) {  // rests under an M3 mounting hole, with a locating pin
    cylinder(d = 6, h = zb);
    cylinder(d = 2.7, h = zb + 1.2);
}

module header_jig() {
    hs = [for (h = bheaders(board)) if (h[2] == side) h];
    // solid base (every block and post stands on it, so nothing prints loose)
    linear_extrude(base_t) offset(r = 2) square([W, H]);
    difference() {
        union() for (h = hs) header_block(h);
        for (h = hs) header_cut(h);
    }
    if (W > 50)
        for (m = concat(key_holes, dock_holes)) translate([fx(m[0]), m[1], 0]) post();
    else  // breakout: plateau between the two header rows keeps the board flat
        translate([5, 5, 0]) cube([W - 10, H - 10, zb]);
    // label
    lz = W > 50 ? base_t : zb;
    translate([W / 2, H / 2, lz]) rotate([0, 0, W > 50 ? 0 : 90]) linear_extrude(0.6)
        text(str(board, side == 1 ? " F side down" : " bottom down"), size = W > 50 ? 3 : 2.4, halign = "center", valign = "center");
}

header_jig();
