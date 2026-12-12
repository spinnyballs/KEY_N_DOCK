// Build spec/carrier_place.json: Rev A positions, with the vault/comms/dock parts moved around the
// U1/U2 module sockets and the Pico socket. mm, origin bottom-left, y up. Run: node mk_carrier_place.mjs
import fs from 'node:fs';
const rev = JSON.parse(fs.readFileSync('spec/revA_positions.json'));
const P = {};
for (const [d, v] of Object.entries(rev)) P[d] = [v[0], v[1], v[2]];
const set = o => Object.assign(P, o);
// Rev A seam: Key y 47..100, Dock y 0..45, routed slot y 45..47 with mouse-bite tabs at x 14..22, 46..54, 78..86.
// Sockets: U1 module centre (56.3, 74), U2 module centre (84, 74), Pico centre (32, 12.5) with USB to -x.
// Rev A mounting holes H1..H8 stay clear: (4.5,95.5) (96,89) (4.5,51.5) (95.5,51.5) (4.5,40.5) (81.5,41.4) (4.5,4.5) (95.5,4.5).
const U1C = [56.3, 74], U2C = [84, 74], PC = [32, 12.5], H = 8.89;
const R = JSON.parse(fs.existsSync('spec/socket_rot.json') ? fs.readFileSync('spec/socket_rot.json') : '{"top":270,"bottom":90,"left":0,"right":180}');
set({
  J_U1L: [U1C[0] - H, U1C[1], R.top], J_U1R: [U1C[0] + H, U1C[1], R.bottom],
  J_U2L: [U2C[0] - H, U2C[1], R.top], J_U2R: [U2C[0] + H, U2C[1], R.bottom],
  J_PICOL: [PC[0], PC[1] - H, R.left], J_PICOR: [PC[0], PC[1] + H, R.right],
});
// Vault: under the U1 module (x 49..64) go low-profile SMD parts; the strip x 30..46 keeps what needs access.
set({
  U13: [52.5, 51.5, 0], R_HALL_PU: [55.5, 53.8, 0], R_IRRX_PU: [59.5, 61, 0],
  U11: [52, 69, 0], C_U11: [52, 72.5, 0], U12: [59, 69, 0], C_U12: [59, 72.5, 0],
  R_I2C1: [55.5, 75, 0], R_I2C2: [55.5, 77.5, 0],
  C_VB1: [51, 82, 90], C_VB2: [54, 82, 90], C_VB3: [57, 82, 90], C_VB4: [60, 82, 90],
  SW_UP: [37, 58, 0], SW_SEL: [37, 65, 0], SW_DN: [37, 72, 0],
  R_B1: [42, 58, 90], R_B2: [42, 65, 90], R_B3: [42, 72, 90],
  C_SW_UP: [44, 58, 90], C_SW_SEL: [44, 65, 90], C_SW_DN: [44, 72, 90],
  LED_V: [33, 80, 0], R_LV: [36.5, 80, 0],
  J_LA_K: [43.5, 85.5, 90], J_KOLED: [35, 96.5, 0],
  Q_OLED: [33, 90, 0], R_OLED_PU: [36.5, 90, 0], JP_KOLED: [38.5, 86.5, 90],
  TP_KIRA: [44, 53.5, 0], TP_KGND_IR: [38.5, 53.5, 0],
  // moat column parts pushed off the U1 socket
  C_U10: [69.5, 74.6, 0], R_MUX_PU: [69.5, 68.8, 0], R_VTX: [69.5, 63, 0],
});
// Comms: the U2 socket columns sit at x 75.1 / 92.9; accessible parts go in the right strip x 94.5..100.
set({
  R_CRX_PD: [78.5, 63, 0], C_U9: [78.5, 65.5, 0], R_JMP_C: [78.5, 85, 90],
  LED_C: [97.3, 56.5, 90], R_LC: [97.3, 59.5, 90],
  TP_CGND: [97.3, 63, 0], TP_CVB: [97.3, 66, 0], TP_C33: [97.3, 69, 0],
  J_LA_C: [97.3, 75, 90], JP_COMMS: [97.3, 83, 90],
});
// Dock: Pico in y 2..23, x 6.5..57.5. Optics D101/Q101 stay put. Buttons and headers move clear of it.
set({
  LED_D: [64, 24.5, 0], R_LD: [64, 21.5, 0],
  SW_RST: [62, 5.5, 0], SW_MSC: [71, 4.2, 0],
  R_B101: [60.5, 10, 90], C_SW_RST: [62.5, 10, 90], R_B102: [64.5, 10, 90], C_SW_MSC: [66.5, 10, 90],
  // Tall parts (8.5 mm headers, test pins) stay out of y 20..36: the snapped Key stands on the IR line y = 29 (IR jig, PR 28).
  J_LA_D: [30, 41.5, 0], J_DOLED: [55, 41.5, 0], TP_DIRA: [43.5, 39, 0], TP_DGND_IR: [46.5, 39, 0],
  JP_DOCK: [10, 39, 0], R_JMP_D: [14.5, 39, 0], C_D3V3: [17, 39, 0],
});
const spec = JSON.parse(fs.readFileSync('spec/carrier.json'));
const names = (spec.parts || []).map(p => p.des || p.designator);
const parts = Object.fromEntries(names.filter(n => n in P).map(n => [n, P[n]]));
fs.writeFileSync('spec/carrier_place.json', JSON.stringify({ board: 'carrier_100x100', parts }, null, 1));
console.log('placed', Object.keys(parts).length, 'of', names.length, 'missing', names.filter(n => !(n in P)));
