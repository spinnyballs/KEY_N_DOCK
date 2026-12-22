// Base plate for the v2 modular carrier (carrier_100x100, 2026-12-18 exports).
// Keeps the solder side off the bench: a solid floor under the whole board,
// one screw post under each of the eight M3 holes and three plain rest posts
// under the middle of the U1, U2 and Pico sockets, where the force goes when a
// chip board is pushed in.
//
// Coordinates are the board's own (mm, origin at its bottom-left corner seen
// from the top, Y up), so the numbers below can be compared with the drill
// file. tools/check_carrier_base.py does that.
//
// Prints as it lies in the file: floor on the bed, no supports.

/* [What to draw] */
part = "base";        // "base" = the printed part, "assembly" = with board and screws (picture only)

/* [Board] */
board = [100, 100];
pcb_t = 1.6;
// M3 holes (3.2 mm, not plated). Order as in the drill file.
holes = [[3.2, 96.8], [96.8, 96.8], [3.2, 51.2], [96.8, 51.2],
         [3.2, 40.8], [62.5, 40.8], [3.2, 3.2], [96.8, 3.2]];
// Plain rest posts: centre of the U1 socket pair, the U2 socket pair, the Pico socket pair.
rests = [[55.6, 74], [83.3, 74], [34.5, 12.5]];

/* [Plate] */
margin   = 2;      // plate sticks out this far past the board on every side (bumper)
corner_r = 3;
floor_t  = 2.4;
rim_w    = 2;      // low wall round the edge, stiffens the plate
rim_h    = 2;      // above the floor; stays 4 mm below the board so plugs and cables clear it

/* [Posts] */
post_h      = 6;     // board underside above the floor. Longest solder tail on the board is about 2 mm
post_d      = 6.0;   // at the board. 3.0 mm radius stays 0.2 mm inside the board edge
post_base_d = 9;     // cone at the foot, for strength
post_cone_h = 3;     // the top 3 mm stay straight so the cone is well below the solder joints
screw_d     = 2.7;   // M3 screws cut their own thread in this, as on the other printed parts
screw_depth = 7.6;   // from the post top. M3 x 8 goes 6.4 mm in; 0.8 mm of floor stays closed
rest_d      = 5;

/* [Underside] */
foot_d     = 10.5;   // shallow pockets for stick-on rubber feet (10 mm), optional
foot_depth = 0.5;
foot_inset = 14;     // pocket centre from the plate edge

/* [Labels] */
label_depth = 0.4;

$fn = 48;
eps = 0.01;

module plate_2d(inset = 0) {
    offset(r = corner_r - inset)
        translate([-margin + corner_r, -margin + corner_r])
            square([board[0] + 2 * margin - 2 * corner_r, board[1] + 2 * margin - 2 * corner_r]);
}

module post(d_top) {
    cylinder(d1 = post_base_d + (d_top - post_d), d2 = d_top, h = post_h - post_cone_h);
    cylinder(d = d_top, h = post_h);
}

module label(txt, pos, size = 6) {
    translate([pos[0], pos[1], floor_t - label_depth])
        linear_extrude(label_depth + eps)
            text(txt, size = size, font = "Liberation Sans:style=Bold", halign = "center", valign = "center");
}

module base() {
    difference() {
        union() {
            linear_extrude(floor_t) plate_2d();
            translate([0, 0, floor_t - eps]) linear_extrude(rim_h + eps)
                difference() { plate_2d(); plate_2d(rim_w); }
            for (h = holes) translate([h[0], h[1], floor_t - eps]) post(post_d);
            for (r = rests) translate([r[0], r[1], floor_t - eps]) post(rest_d);
        }
        // screw holes: blind, they stop 0.8 mm above the bench
        for (h = holes) {
            translate([h[0], h[1], floor_t + post_h - screw_depth]) cylinder(d = screw_d, h = screw_depth + eps);
            translate([h[0], h[1], floor_t + post_h - 0.5]) cylinder(d1 = screw_d, d2 = screw_d + 1, h = 0.5 + eps);
        }
        // pockets for stick-on feet
        for (x = [-margin + foot_inset, board[0] + margin - foot_inset],
             y = [-margin + foot_inset, board[1] + margin - foot_inset])
            translate([x, y, -eps]) cylinder(d = foot_d, h = foot_depth + eps);
        // which way round the board goes (same words as the board's own silkscreen)
        label("KEY SIDE", [28, 72]);
        label("DOCK SIDE", [72, 30]);
        label("KND carrier v2", [28, 62], 3.5);
    }
}

module board_ghost() {
    color("darkgreen", 0.55) translate([0, 0, floor_t + post_h]) linear_extrude(pcb_t)
        difference() {
            square(board);
            for (h = holes) translate(h) circle(d = 3.2);
        }
    // M3 x 8 pan heads
    color("silver") for (h = holes) translate([h[0], h[1], floor_t + post_h + pcb_t]) cylinder(d = 5.6, h = 2.2);
}

if (part == "assembly") { color("dimgray") base(); board_ghost(); }
else base();
