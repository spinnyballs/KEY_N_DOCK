// Board data access shared by every printed part.
// Coordinates: board-local mm, origin at the board's bottom-left corner, Y up
// (the EasyEDA convention). On both 100 x 100 boards the Dock half is y 0..45,
// the snap seam is y 45..47 and the Key half is y 47..100.
include <data/reva.scad>
include <data/carrier.scad>
include <data/u1.scad>
include <data/u2.scad>

pcb_t = 1.6;
seam_lo = 45;    // top edge of the Dock half
seam_hi = 47;    // bottom edge of the Key half

function bsize(b)    = b == "reva" ? reva_size    : b == "carrier" ? carrier_size    : b == "u1" ? u1_size    : u2_size;
function boutline(b) = b == "reva" ? reva_outline : b == "carrier" ? carrier_outline : b == "u1" ? u1_outline : u2_outline;
function bcutouts(b) = b == "reva" ? reva_cutouts : b == "carrier" ? carrier_cutouts : b == "u1" ? u1_cutouts : u2_cutouts;
function bholes(b)   = b == "reva" ? reva_holes   : b == "carrier" ? carrier_holes   : b == "u1" ? u1_holes   : u2_holes;
function bparts(b)   = b == "reva" ? reva_parts   : b == "carrier" ? carrier_parts   : b == "u1" ? u1_parts   : u2_parts;
function bheaders(b) = b == "reva" ? reva_headers : b == "carrier" ? carrier_headers : b == "u1" ? u1_headers : u2_headers;

// Mounting holes (M3) shared by Rev A and the carrier, board-local coordinates.
key_holes  = [[4.5, 95.5], [96, 89], [4.5, 51.5], [95.5, 51.5]];   // H1 H2 H3 H4
dock_holes = [[4.5, 40.5], [81.5, 41.4], [4.5, 4.5], [95.5, 4.5]]; // H5 H6 H7 H8

// IR optics (identical on Rev A and the carrier).
key_led_x = 42.5;  key_pt_x = 57.5;    // D1 / Q1, on the Key bottom edge
dock_pt_x = 42.5;  dock_led_x = 57.5;  // Q101 / D101, top-view parts
dock_optic_y = 29.0;                   // Q101 / D101 centre line (y-up, board-local)
// U13 Hall sensor x on the Key (Rev A 50.0, carrier 52.5); 4.5 mm above the Key edge.
hall_x = [50.0, 52.5];
hall_w = 4.5;

// Region of the 100 x 100 board: "all", "key" (y >= 47) or "dock" (y <= 45).
module board_region(region) {
    if (region == "key")       translate([-10, seam_hi]) square([120, 60]);
    else if (region == "dock") translate([-10, -10]) square([120, seam_lo + 10]);
    else                       translate([-10, -10]) square([200, 200]);
}

module board_2d(b, region = "all", hole_clear = 0.2) {
    intersection() {
        difference() {
            polygon(boutline(b));
            for (c = bcutouts(b)) polygon(c);
            for (h = bholes(b)) translate([h[0], h[1]]) circle(d = h[2] + hole_clear, $fn = 20);
        }
        board_region(region);
    }
}
