import { parseNet } from './kicad_net.mjs';
const r = parseNet('../../dev_board/fab/key_n_dock_dev.net');
const want = process.argv.slice(2);
for (const [k, n] of Object.entries(r.pins).sort()) if (want.includes(k.split('.')[0])) process.stdout.write(`${k}=${n}  `);
console.log();
