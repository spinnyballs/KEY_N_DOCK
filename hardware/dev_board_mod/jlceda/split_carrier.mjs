import fs from 'node:fs';
const s = JSON.parse(fs.readFileSync('spec/carrier.json'));
const { parseNet } = await import('./kicad_net.mjs'); const { comps } = parseNet('../../dev_board/fab/key_n_dock_dev.net');
const pageOf = p => { const sh = comps[p.des]?.sheet || ''; if (p.des.startsWith('J_U1') || p.des.startsWith('J_U2')) return 'sockets'; if (p.half === 'dock') return 'dock'; if (sh.includes('Power')) return 'key_power'; if (sh.includes('Moat')) return 'key_moat'; return 'key_vault'; };
const pages = {};
for (const p of s.parts) (pages[pageOf(p)] ??= []).push(p);
for (const [pg, parts] of Object.entries(pages)) { fs.writeFileSync(`spec/carrier_${pg}.json`, JSON.stringify({ ...s, page: pg, parts }, null, 1)); console.log(pg, parts.length); }
