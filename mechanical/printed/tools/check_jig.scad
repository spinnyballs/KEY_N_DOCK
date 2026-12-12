// Interference check: renders the intersection of two groups at one pose.
// An empty result means no collision. Driven by tools/check_jig.sh.
include <../scad/ir_jig.scad>
pair = 0;
b = "reva";
part = "none";
module A() {
    if (pair == 0) key_pose() frame();
    if (pair == 1) key_placed(b);
    if (pair == 2) key_placed(b);
    if (pair == 3) key_pose() frame();
    if (pair == 4) translate([0, 0, gap]) { leg_l(); leg_r(); }
    if (pair == 5) union() { tower_l(); tower_r(); }
    if (pair == 6) key_pose() frame();
}
module B() {
    if (pair == 0) dock_placed(b, true);
    if (pair == 1) dock_placed(b, true);
    if (pair == 2) translate([0, 0, dock_top]) bridge();
    if (pair == 3) translate([0, 0, dock_top]) bridge();
    if (pair == 4) union() { dock_placed(b, true); translate([0, 0, dock_top]) bridge(); key_placed(b); }
    if (pair == 5) union() { dock_placed(b, true); key_placed(b); key_pose() frame(); }
    if (pair == 6) translate([0, 0, gap]) { leg_l(); leg_r(); }
}
intersection() { A(); B(); }
