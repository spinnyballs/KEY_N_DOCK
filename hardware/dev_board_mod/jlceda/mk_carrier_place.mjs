// Build spec/carrier_place.json: Rev A positions, with the vault/comms/dock parts moved around the
// U1/U2 module sockets and the Pico socket. mm, origin bottom-left, y up. Run: node mk_carrier_place.mjs
import fs from 'node:fs';
const rev = JSON.parse(fs.readFileSync('spec/revA_positions.json'));
const P = {};
for (const [d, v] of Object.entries(rev)) P[d] = [v[0], v[1], v[2]];
const set = o => Object.assign(P, o);
// Key half y 47.7..100, Dock half y 0..44.3, 3.4 mm copper-free gap between them on all layers (v2: one solid board, no snap seam).
// v2 rules, checked by place_check.py: no part under a socket body, 3.2 mm around every M3 screw free, and all plug-in boards fit at
// the same time (they sit 11 mm above the carrier): U1/U2 breakouts, Pico, Key OLED (x 14.2..41.5, y 72..100) and Dock OLED (x 68.4..95.7, y 16..44).
// Sockets: U1 module centre (55.6, 74), U2 module centre (83.3, 74), Pico centre (34.5, 12.5) with USB to -x.
const U1C = [55.6, 74], U2C = [83.3, 74], PC = [34.5, 12.5], H = 8.89;
const R = JSON.parse(fs.existsSync('spec/socket_rot.json') ? fs.readFileSync('spec/socket_rot.json') : '{"top":270,"bottom":90,"left":0,"right":180}');
set({
  J_U1L: [U1C[0] - H, U1C[1], R.top], J_U1R: [U1C[0] + H, U1C[1], R.bottom],
  J_U2L: [U2C[0] - H, U2C[1], R.top], J_U2R: [U2C[0] + H, U2C[1], R.bottom],
  J_PICOL: [PC[0], PC[1] - H, R.left], J_PICOR: [PC[0], PC[1] + H, R.right],
});
// Key, top left: AAA plug and boost converter, Key OLED above them. GND is the OLED's left pin, seen from the front.
// Boost: U3 and L1 turned by 180 degrees (with Rev A's rotation the JLC footprints put the switch pin on the far side of U3 and the output
// capacitor behind two vias). Now L1 - SW pin and VOUT - C_BOUT - GND pin are 2 mm links on the top layer, drawn in carrier_preroute.json.
set({
  J_AAA: [10.8, 93, 0], L1: [11, 85, 180], U3: [14.9, 85, 180], C_BIN: [12.6, 82.6, 0], C_BOUT: [17.75, 84.7, 270],
  R_FB5: [14.35, 88, 180], R_FB4: [17.55, 88, 180], R_FB3: [20.75, 88, 180], R_FB2: [23.95, 88, 180], R_FB1: [27.15, 88, 180],
  R_ADC: [15.6, 80.8, 0], C_ADC: [19.1, 80.8, 0], U5: [24, 75, 180], R_JMP_V: [27.2, 72, 90],
  J_KOLED: [27.8, 98, 0], Q_OLED: [33, 93, 0], R_OLED_PU: [36.9, 93, 0], J_LA_K: [43.35, 85.5, 90],
});
// Key, bottom edge: the three buttons in a row below the OLED, then the IR driver and the IR board plug. Plug: receiver wire (pin 1) on
// the right, next to the comparator; LED wires next to Q2. 3 mm free on both sides of the pin row, so the header can be soldered in
// turned by 180 degrees for a crossed cable. The ground pin TP_KGND_IR is 3 mm from the analog probe pin.
set({
  SW_UP: [11.8, 50.6, 0], SW_SEL: [19.4, 50.6, 0], SW_DN: [26.9, 50.6, 0],
  R_B1: [10.2, 54.7, 0], C_SW_UP: [13.4, 54.7, 0], R_B2: [17.8, 54.7, 0], C_SW_SEL: [21, 54.7, 0], R_B3: [25.4, 54.7, 0], C_SW_DN: [28.6, 54.7, 0],
  Q2: [32.2, 50.5, 0], R_KIR: [32.2, 53.5, 0], J_KIR: [39.4, 50, 0], TP_KGND_IR: [40.4, 54.6, 0], TP_KIRA: [43.4, 54.6, 0],
});
// Key, open area between the buttons and the U1 breakout (x 31..45, y 56..72): everything you touch on the bench. Receiver comparator with
// its load and threshold resistors, supply test pins, current jumper, LED, Hall sensor with room for a 5 mm magnet, OLED bypass jumper.
set({
  U14: [41, 60.6, 90], R_KLD: [44, 60, 270], R_KTH1: [42.6, 63.4, 0], R_KTH2: [42.6, 65.2, 0], C_U14: [38.6, 63.4, 180],
  TP_V33: [32.4, 57.6, 0], TP_KGND: [35.4, 57.6, 0], JP_VAULT: [34, 64.2, 90], LED_V: [38.4, 70, 0], R_LV: [38.4, 67.8, 0],
  U13: [30.6, 69.2, 0], R_HALL_PU: [28, 67.4, 90], JP_KOLED: [43.35, 69.2, 90],
});
// Key, under the U1 breakout (x 48..63): parts you never touch.
set({
  C_H1: [50.4, 53, 90], C_H2: [53.2, 53, 90], C_H3: [56, 53, 90], C_H4: [58.8, 53, 90],
  Q4: [54.3, 64.5, 0], Q5: [60.2, 64.5, 0], R_IRRX_PU: [60.2, 61, 0],
  U11: [51.3, 69, 0], C_U11: [51.3, 72.5, 0], U12: [58.3, 69, 0], C_U12: [58.3, 72.5, 0],
  R_I2C1: [54.8, 75, 0], R_I2C2: [54.8, 77.5, 0],
  C_VB1: [50.3, 82, 90], C_VB2: [53.3, 82, 90], C_VB3: [56.3, 82, 90], C_VB4: [59.3, 82, 90],
  // isolation column between the two breakouts
  C_U10: [69.5, 74.6, 0], R_MUX_PU: [69.5, 68.8, 0], R_VTX: [69.5, 63, 0],
});
// Comms: the U2 socket columns sit at x 74.4 / 92.2; accessible parts go in the right strip x 94..100.
set({
  R_CRX_PD: [78.5, 63, 0], C_U9: [78.5, 65.5, 0], R_JMP_C: [78.5, 85, 90],
  LED_C: [97.2, 56.4, 90], R_LC: [97.2, 60, 90],
  TP_CGND: [97.2, 63.4, 0], TP_CVB: [97.2, 66.4, 0], TP_C33: [97.2, 69.4, 0],
  J_LA_C: [97.2, 76.4, 90], JP_COMMS: [97.2, 85, 90],
});
// Dock: Pico along the bottom left, buttons right of it. The strip above the Pico holds the IR board plug with its receiver and LED driver.
set({
  SW_RST: [66.5, 3.7, 0], SW_MSC: [75, 3.7, 0], BT101: [82.5, 15.9, 0],
  R_B101: [81.4, 4.2, 0], C_SW_RST: [84.6, 4.2, 0], R_B102: [87.8, 4.2, 0], C_SW_MSC: [91, 4.2, 0],
  LED_D: [63.4, 27.5, 0], R_LD: [63.4, 25.3, 0],
  J_DIR: [47, 29, 180], TP_DIRA: [44, 34, 0], TP_DGND_IR: [47, 34, 0],
  U105: [37.5, 30, 180], R_DLD: [39.3, 33.4, 0], R_DTH1: [33.2, 31.7, 0], R_DTH2: [33.2, 29.5, 180], C_U105: [37, 26.7, 0],
  Q102: [55.3, 30, 0], R_DIR: [55.3, 27, 180],
  J_LA_D: [30, 41.5, 0], J_DOLED: [82, 42, 0],
  JP_DOCK: [10, 39, 0], R_JMP_D: [14.5, 39, 0], C_D3V3: [17.75, 39, 0],
});
const spec = JSON.parse(fs.readFileSync('spec/carrier.json'));
const names = (spec.parts || []).map(p => p.des || p.designator);
const parts = Object.fromEntries(names.filter(n => n in P).map(n => [n, P[n]]));
fs.writeFileSync('spec/carrier_place.json', JSON.stringify({ board: 'carrier_100x100', parts }, null, 1));
console.log('placed', Object.keys(parts).length, 'of', names.length, 'missing', names.filter(n => !(n in P)));
