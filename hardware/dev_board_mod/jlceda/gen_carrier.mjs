// Generate spec/carrier.json from the Rev A KiCad netlist (truth) + #17 changes (v2: IR optics moved to cabled boards).
import fs from 'node:fs';
import { parseNet } from './kicad_net.mjs';
const { comps, pins } = parseNet('../../dev_board/fab/key_n_dock_dev.net');
const u1 = JSON.parse(fs.readFileSync('spec/u1_breakout.json')), u2 = JSON.parse(fs.readFileSync('spec/u2_breakout.json'));
const DROP = new Set(('U1 U2 C_M1 C_M2 C_M3 C_M4 C_NRST R_BOOT0 J_SWD_V J_SWD_C C_C1 C_C2 OLED_FPC ' +
  'U101 U102 U103 Y101 C_X1 C_X2 J101 U106 D102 R101A R101B R104A R104B C_OVP2 R_OVP2A R_OVP2B R_OVP2C C_1V1 C_DVDD1 C_DVDD2 ' +
  'C102A C102B C102C C102D C101A C101B C_U102 R_QSPI_PU R_XOUT SW_BOOT R_BOOTSEL J_SWD_D ' +
  'D1 Q1 D101 Q101').split(/\s+/).filter(Boolean));
const SUB = { J_AAA: 'C131337', JP_VAULT: 'C492401', JP_COMMS: 'C492401', J_KOLED: 'C5116530', J_DOLED: 'C5116530', J_LA_K: 'C492407', J_LA_D: 'C492407', J_LA_C: 'C2691448',
  TP_KGND: 'C492400', TP_V33: 'C492400', TP_KIRA: 'C492400', TP_C33: 'C492400', TP_CGND: 'C492400', TP_CVB: 'C492400', TP_DIRA: 'C492400' };
const isNC = n => !n || n.startsWith('unconnected-');
const byRef = {};
for (const [k, n] of Object.entries(pins)) { const i = k.indexOf('.'); const r = k.slice(0, i), p = k.slice(i + 1); (byRef[r] ??= {})[p] = n; }
const parts = []; const notes = [];
for (const [ref, c] of Object.entries(comps)) {
  if (DROP.has(ref)) continue;
  const lcsc = SUB[ref] || c.lcsc;
  if (!lcsc || lcsc === 'DNP') { notes.push('NO LCSC ' + ref); continue; }
  const nets = {};
  for (const [p, n] of Object.entries(byRef[ref] || {})) if (!isNC(n)) nets[p] = n;
  parts.push({ des: ref, lcsc, value: c.value, dnp: !!SUB[ref] || c.dnp, half: c.sheet.includes('Dock') ? 'dock' : 'key', nets });
}
// J_KOLED VCC goes through Q_OLED
const jk = parts.find(p => p.des === 'J_KOLED'); jk.nets['2'] = 'KOLED_VCC';
// Module sockets: module pin -> MCU pin -> Rev A net
function moduleNets(spec, mcuRef, special) {
  const mcu = spec.parts.find(p => p.des === 'U1'); const name2pin = {};
  for (const [pin, n] of Object.entries(mcu.nets)) (name2pin[n] ??= []).push(pin);
  const m = {};
  for (const [hdr, off] of [['J1', 0], ['J2', 20]]) for (const [hp, n] of Object.entries(spec.parts.find(p => p.des === hdr).nets)) {
    let net = special[n];
    if (net === undefined) { const mp = name2pin[n]?.[0]; net = mp ? byRef[mcuRef][mp] : undefined; }
    m[off + +hp] = isNC(net) ? null : net;
  }
  return m;
}
const m1 = moduleNets(u1, 'U1', { GND: 'GND', '3V3': 'VAULT_3V3', PB0: 'OLED_EN_N' });
const m2 = moduleNets(u2, 'U2', { GND: 'GND', '3V3': 'COMMS_3V3', VBUS: 'COMMS_VBUS', USB_DM: 'COMMS_USB_DM', USB_DP: 'COMMS_USB_DP' });
const sock = (des, m, off, half, value) => { const nets = {}; for (let k = 1; k <= 20; k++) if (m[off + k]) nets[k] = m[off + k]; parts.push({ des, lcsc: 'C22373906', value, dnp: true, half, nets }); };
sock('J_U1L', m1, 0, 'key', 'U1 module 1-20'); sock('J_U1R', m1, 20, 'key', 'U1 module 21-40');
sock('J_U2L', m2, 0, 'key', 'U2 module 1-20'); sock('J_U2R', m2, 20, 'key', 'U2 module 21-40');
// Pico (GPIO parity with Rev A RP2040; LED_D moves GPIO25 -> GPIO17)
const pico = { 1: 'DOCK_IR_TX_G', 2: 'DOCK_IR_RX_CMP', 6: 'D_I2C_SDA', 7: 'D_I2C_SCL', 14: 'SD_SCK', 15: 'SD_MOSI', 16: 'SD_MISO', 17: 'SD_CS', 19: 'SD_CD_N', 20: 'BTN_RESTORE', 21: 'BTN_USB_MSC', 22: 'DOCK_LED_N', 36: 'PICO_3V3' };
for (const g of [3, 8, 13, 18, 23, 28, 33, 38]) pico[g] = 'DOCK_GND';
sock('J_PICOL', pico, 0, 'dock', 'Pico 1-20'); sock('J_PICOR', pico, 20, 'dock', 'Pico 21-40');
// New #17 parts
parts.push({ des: 'Q_OLED', lcsc: 'C15127', value: 'AO3401A', half: 'key', nets: { 1: 'OLED_EN_N', 2: 'VAULT_3V3', 3: 'KOLED_VCC' } });
parts.push({ des: 'R_OLED_PU', lcsc: 'C25803', value: '100k', half: 'key', nets: { 1: 'VAULT_3V3', 2: 'OLED_EN_N' } });
parts.push({ des: 'JP_KOLED', lcsc: 'C492401', value: 'OLED bypass', dnp: true, half: 'key', nets: { 1: 'VAULT_3V3', 2: 'KOLED_VCC' } });
parts.push({ des: 'TP_KGND_IR', lcsc: 'C492400', value: 'GND', dnp: true, half: 'key', nets: { 1: 'GND' } });
parts.push({ des: 'TP_DGND_IR', lcsc: 'C492400', value: 'DOCK_GND', dnp: true, half: 'dock', nets: { 1: 'DOCK_GND' } });
parts.push({ des: 'JP_DOCK', lcsc: 'C492401', value: 'DOCK_I_JMP', dnp: true, half: 'dock', nets: { 1: 'PICO_3V3', 2: 'DOCK_3V3' } });
parts.push({ des: 'R_JMP_D', lcsc: 'C21189', value: '0R', half: 'dock', nets: { 1: 'PICO_3V3', 2: 'DOCK_3V3' } });
parts.push({ des: 'C_D3V3', lcsc: 'C19702', value: '10uF', half: 'dock', nets: { 1: 'DOCK_3V3', 2: 'DOCK_GND' } });
// v2: the four IR optics sit on the cabled ir_key / ir_dock boards, one 4-wire JST-PH cable per side. LED drive, load
// resistor and comparator stay here. GND runs between the receiver wire and the LED pair. A crossed cable can't damage
// anything (the LED anode has 100R in series, the receiver wire 2k): it just doesn't work until the plug order is fixed.
const irHead = (des, half, k, gnd) => parts.push({ des, lcsc: 'C131334', value: 'IR board cable', dnp: true, half, nets: { 1: k + '_IR_ANA', 2: gnd, 3: k + '_IR_LED_K', 4: k + '_IR_LED_A' } });
irHead('J_KIR', 'key', 'KEY', 'GND'); irHead('J_DIR', 'dock', 'DOCK', 'DOCK_GND');
// nets of dropped parts that remain on kept parts (review)
const kept = new Set(parts.flatMap(p => Object.values(p.nets)));
for (const r of DROP) for (const n of Object.values(byRef[r] || {})) if (!isNC(n) && kept.has(n)) notes.push(`dropped ${r} touched kept net ${n}`);
// single-pin nets (dangling) check
const cnt = {}; for (const p of parts) for (const n of Object.values(p.nets)) cnt[n] = (cnt[n] || 0) + 1;
for (const [n, c] of Object.entries(cnt)) if (c < 2) notes.push('single-pin net ' + n);
const spec = { board: 'carrier_100x100', schematic: 'carrier_sch', page: 'P1', generatedFrom: 'hardware/dev_board/fab/key_n_dock_dev.net + gen_carrier.mjs', parts };
fs.writeFileSync('spec/carrier.json', JSON.stringify(spec, null, 1));
console.log(parts.length, 'parts;', Object.keys(cnt).length, 'nets'); console.log([...new Set(notes)].join('\n'));
