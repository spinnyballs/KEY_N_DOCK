#!/usr/bin/env bash
# Regenerate board data, then export every STL and the preview images.
# Needs OpenSCAD (2021.01 or newer); previews also need xvfb-run on a headless box.
set -euo pipefail
cd "$(dirname "$0")/.."
python3 tools/gen_mockup_data.py
python3 tools/check_clearances.py
python3 tools/check_carrier_base.py
S=scad; O=stl; P=preview
mkdir -p $O/ir_jig $O/mockups $O/header_jigs $O/lens_coupons_sla $O/carrier_base $P
osc() { openscad --export-format binstl "$@" >/dev/null 2>&1 || { echo "FAILED: $*"; exit 1; }; }
for p in base tower_l tower_r leg_l leg_r frame bridge shims spacers; do
  echo "ir_jig/$p"; osc -o $O/ir_jig/$p.stl -D "part=\"$p\"" $S/ir_jig.scad
done
for t in 1.0 1.2; do for c in single half; do
  n=coupon_${c}_${t/./p}; echo "lens_coupons_sla/$n"
  osc -o $O/lens_coupons_sla/$n.stl -D "part=\"coupon_$c\"" -D "coupon_t=$t" $S/ir_jig.scad
done; done
for b in reva carrier; do for r in all key dock; do
  echo "mockups/${b}_$r"; osc -o $O/mockups/${b}_$r.stl -D "board=\"$b\"" -D "region=\"$r\"" $S/mockup.scad
done; done
for b in u1 u2; do echo "mockups/$b"; osc -o $O/mockups/${b}_breakout.stl -D "board=\"$b\"" $S/mockup.scad; done
for b in reva carrier; do echo "header_jigs/$b"; osc -o $O/header_jigs/${b}_header_jig.stl -D "board=\"$b\"" $S/header_jig.scad; done
echo "header_jigs/breakout"; osc -o $O/header_jigs/breakout_header_jig.stl -D 'board="u1"' $S/header_jig.scad
echo "carrier_base"; osc -o $O/carrier_base/carrier_base.stl $S/carrier_base.scad

png() { xvfb-run -a openscad --imgsize=1600,1100 --colorscheme=Tomorrow "$@" >/dev/null 2>&1; }
# The Key's F side faces -Y (the Dock's bottom edge): that is the front of the jig.
png -o $P/ir_jig_reva_gap2.png --camera=50,25,35,60,0,330,330 -D 'gap=2' $S/ir_jig.scad
png -o $P/ir_jig_reva_gap8_tilt10.png --camera=50,25,35,60,0,330,330 -D 'gap=8' -D 'tilt=10' $S/ir_jig.scad
png -o $P/ir_jig_side_tilt10.png --camera=50,25,35,90,0,90,240 -D 'gap=8' -D 'tilt=10' $S/ir_jig.scad
png -o $P/ir_jig_back.png --camera=50,25,35,60,0,150,330 -D 'gap=2' $S/ir_jig.scad
png -o $P/ir_jig_optics_closeup.png --camera=50,29,14,55,0,20,90 -D 'gap=2' $S/ir_jig.scad
png -o $P/ir_jig_carrier_gap9p5.png --camera=50,25,35,75,0,300,330 -D 'gap=9.5' -D 'board_kind="carrier"' $S/ir_jig.scad
png -o $P/header_jig_carrier.png --viewall --autocenter --camera=0,0,0,50,0,20,0 -D 'board="carrier"' $S/header_jig.scad
png -o $P/mockup_carrier.png --viewall --autocenter --camera=0,0,0,50,0,20,0 -D 'board="carrier"' $S/mockup.scad
png -o $P/carrier_base.png --viewall --autocenter --camera=0,0,0,50,0,20,0 $S/carrier_base.scad
png -o $P/carrier_base_with_board.png --viewall --autocenter --camera=0,0,0,60,0,20,0 -D 'part="assembly"' $S/carrier_base.scad
echo done
