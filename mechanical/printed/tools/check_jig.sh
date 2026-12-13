#!/usr/bin/env bash
# 3D interference check for the IR jig against the Rev A and carrier mock-ups
# (with modules, Pico and cable plugs), over the gap / tilt range.
# Prints one line per collision; exit 1 if any. Runs one OpenSCAD per CPU.
cd "$(dirname "$0")"
names=("frame-vs-Dock" "Key-vs-Dock" "Key-vs-bridge" "frame-vs-bridge" "legs-vs-boards" "towers-vs-boards/frame" "frame-vs-legs")
jobs=()
# Lowest usable gap: Rev A 0.5 mm (the Dock's USB-C J101 shell under the Key's
# left end is 0.5 mm taller than the optics). Carrier 9.5 mm: the Key's F side
# faces the Dock's bottom edge, so its U1 module lands on the Dock's Pico below
# that. The shims stop at 8.5 mm, so the carrier is only checked at 9.5 and
# 12 mm here, to keep that limit visible. See README "Known limits".
for pose in "0.5 0" "1 0" "2 -10" "2 -5" "2 5" "2 10" "3 0" "5 0" "8 -10" "8 10" "8 0"; do
  for pair in 0 1 2 3 4 5 6; do jobs+=("reva $pose $pair"); done
done
for pose in "9.5 0" "12 0"; do
  for pair in 0 1 2 3 4 5 6; do jobs+=("carrier $pose $pair"); done
done
run() {
  set -- $1; b=$1; g=$2; t=$3; pair=$4
  out=$(openscad -o /tmp/chk_${b}_${g}_${t}_${pair}.stl -D "pair=$pair" -D "b=\"$b\"" -D "gap=$g" -D "tilt=$t" check_jig.scad 2>&1)
  rm -f /tmp/chk_${b}_${g}_${t}_${pair}.stl
  grep -q "Current top level object is empty" <<<"$out" || echo "COLLISION board=$b gap=$g tilt=$t pair=$pair"
}
export -f run
res=$(printf '%s\n' "${jobs[@]}" | xargs -P "$(nproc)" -I{} bash -c 'run "{}"')
if [ -n "$res" ]; then
  while read -r l; do p=${l##*pair=}; echo "$l (${names[$p]})"; done <<<"$res"; exit 1
fi
echo "no collisions (${#jobs[@]} checks)"
