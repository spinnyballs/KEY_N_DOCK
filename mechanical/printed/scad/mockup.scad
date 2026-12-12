// Printable fit mock-ups of the dev boards (PCB outline, real hole pattern,
// one block per part at its datasheet height). Print in any colour, board
// side down, no supports. Use them to try the IR jig, header jigs, cables,
// OLED modules, breakouts and enclosure ideas before the real boards arrive.
//
//   openscad -D 'board="reva"' -D 'region="key"' -o key.stl mockup.scad
//
// board : "reva" | "carrier" | "u1" | "u2"
// region: "all" | "key" | "dock" (100 x 100 boards only; "key"/"dock" are the snapped halves)
// parts : true = add part blocks on the top side
include <boards.scad>

board  = "reva";
region = "all";
parts  = true;
min_h  = 0.0;    // skip parts lower than this (mm) to save print time
t      = pcb_t;  // mock-up thickness = real board thickness, so jigs fit

module part_blocks(b, region) {
    for (p = bparts(b)) {
        y_mid = (p[2] + p[4]) / 2;
        in_region = region == "all" || (region == "key" && y_mid > seam_hi) || (region == "dock" && y_mid < seam_lo);
        if (p[6] == 1 && p[5] >= min_h && in_region)
            translate([p[1], p[2], t]) cube([p[3] - p[1], p[4] - p[2], p[5]]);
    }
}

module mockup(b = board, region = region, parts = parts) {
    color("#222") linear_extrude(t) board_2d(b, region);
    if (parts) color("#c8a040") difference() {
        part_blocks(b, region);
        // keep header and THT holes open through the part blocks
        for (h = bholes(b)) translate([h[0], h[1], -1]) cylinder(d = h[2] + 0.2, h = 20, $fn = 16);
    }
}

mockup();
