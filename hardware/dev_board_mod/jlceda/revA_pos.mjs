// Rev A footprint positions from the KiCad PCB, converted to y-up mm with origin at the board's bottom-left.
import fs from 'node:fs';
const s = fs.readFileSync('../../dev_board/key_n_dock_dev.kicad_pcb', 'utf8');
const ox = 18.9, oy = 116.9; const out = {};
for (const blk of s.split(/\n\t\(footprint "/).slice(1)) {
  const at = blk.match(/\n\t\t\(at ([-\d.]+) ([-\d.]+)(?: ([-\d.]+))?\)/); const ref = blk.match(/\(property "Reference" "([^"]+)"/);
  if (!at || !ref) continue; const layer = blk.match(/\(layer "([^"]+)"\)/)[1];
  out[ref[1]] = [+(+at[1] - ox).toFixed(2), +(oy - +at[2]).toFixed(2), +(at[3] || 0), layer];
}
fs.writeFileSync('spec/revA_positions.json', JSON.stringify(out));
const want = process.argv.slice(2); for (const k of want) console.log(k, out[k]);
console.log(Object.keys(out).length);
