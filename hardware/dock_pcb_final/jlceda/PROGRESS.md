# Final Dock boards in JLC EDA: progress (#13)

Drawn natively in `lceda-pro` on UwU, project `C:/Users/spinn/Documents/LCEDA-Pro/projects/KND dock_final` (copy in `project/`).
Generic scripts are shared with `../../dev_board_mod/jlceda/` (read its `PROGRESS.md` for the workflow, and `../../key_pcb_final/jlceda/PROGRESS.md` for the tool notes of 2026-12-22, once that branch is merged).

Two boards, each with its own schematic:

| Board | Schematic / PCB | Size | Layers | Spec |
| :-- | :-- | :-- | :-- | :-- |
| `dock_main` | `dock_main_sch` / `dock_main_pcb` | 62.0 × 40.0 mm | 4 | `../spec/dock_main.json` |
| `dock_ui` | `dock_ui_sch` / `dock_ui_pcb` | 62.0 × 28.6 mm | 2 | `../spec/dock_ui.json` |

The specs come from `../make_spec.py`; change the circuit there, never in the JSON. Fixed positions and height limits come from the case model: `../placement.json`
(mm, origin = lower left corner, x right, y up; main board seen from above with the USB-C at the top edge, front board seen from the user).

## Layout rules for these boards

**Main board**
1. Holes: 4 × Ø2.4 mm, no copper within 3.2 mm of the centre (M2 head and post, Ø6).
2. `J101` mouth 0.5 mm past the top edge, `J102` mouth 0.49 mm inside the right edge (change 4). `Q101` and `D101` exactly 15.00 mm apart, lens centres on the given points.
3. `J103` opens toward the top edge (+y), `J201` on the back of the front board opens toward that board's top edge. The mouth of an `FH12` is the side **away** from the 12 signal pads. The pins of `J201` run backwards against `J103` on purpose.
4. `BT101` is the only part on the bottom. All other parts on top.
5. RP2354A core supply as in Raspberry Pi's "Hardware design with RP2350": `C_VIN`, `L101`, `C_VOUT` right at pins 46 to 50, short `VREG_LX`, the capacitor grounds straight back to pin 47 `VREG_PGND`, `L101` turned the way their drawing shows (the coil is marked), `R_AVDD` + `C_AVDD` at pin 46.
6. One 100 nF at each supply pin (order in `make_spec.py`), crystal within a few mm of pins 21/22 with ground around it, `R104A/B` at the chip, USB pair short, side by side, over solid ground.
7. Raw `DOCK_VBUS_RAW` stays between `J101`, `U106`, its divider and `C_OVP2`. `D102` sits near `J101` on the data lines, its pin 5 on `DOCK_5V`.
8. IR: `U105`, `R_DLD`, `R_DTH1/2`, `C_U105` close to `Q101`, away from `L101` and the crystal. No white print or shiny copper pour openings around the two lenses.
9. Clock `U104` away from `L101`, `U103` and the crystal.
10. Layer 2 is a solid ground plane, layer 3 carries 3.3 V.

**Front board**
11. The OLED module lies 2.5 mm above the board over x 17.3 to 44.7 mm and has small parts on its own back: parts there up to 1.0 mm high. The buttons and the LED must stay on the given points (the case presses on them).
12. `J201` on the back; all other parts on the front.

**Both:** black mask, solder bridges at least 0.13 mm between pads, JLC published limits (`pcb_rules_jlc4.js`), every part name readable or left out, `KEY_N_DOCK` + board name + v0.1 on the back.

## State

| Step | Main | Front |
| :-- | :-- | :-- |
| Schematic drawn, netlist equals the spec | 72 parts, 244 of 244 pins, 0 differences | 21 parts, 66 of 66 pins, 0 differences |
| Outline, holes, fixed parts | done, all on the case's points except the `J102` mouth (change 4) | done, all on the case's points |
| Placement | 72 parts, 0 breaches, editor pads within 0.002 mm of the model | 21 parts, 0 breaches, within 0.002 mm |
| Routing, planes | done, 174 vias, ground on layer 2, 3.3 V on layer 3, ground poured on both outer layers | done, 29 vias, ground poured on both sides |
| Rule check | 0 errors | 0 errors |
| Nets, read from the Gerber (`gerber_nets.py`) | 48 nets joined, none touch, 244 pads on the right net | 16 nets joined, none touch, 66 pads on the right net |
| Exports and pictures | `../exports/dock_main/`, 68 parts to fit, 67 of them by JLC | `../exports/dock_ui/`, 20 parts to fit, 19 of them by JLC |

**Nothing is ordered.** Order the parts before the boards.

## Changes against the draft

1. **`U106` (ETA7014) had its supply pins mixed up in `make_spec.py`:** raw VBUS on pin 6 and ground on pin 4. The maker's datasheet (Rev 2.1, SOT23-6) says
   1 FB, 2 EN, 3 OUT, **4 IN, 5 VCC, 6 GND**, and so do the library symbol and the ordered dev board. Fixed, and `make_spec.py` now stops if it comes back.
   The table in `docs/pin_connections_netlist.md` had the same mix-up and is corrected too.
2. **Second clock position** `U107` (RV-3028-C7) with `C_U107`, not fitted. Fit `U104` or `U107`, never needed together.
3. **Clock supply through two diodes:** `D103` from the coin cell, new `D104` from 3.3 V, `C_VBAT` 1 uF. `U104` has VDD and VBAT both on `DOCK_VBACKUP`.
   Checked in Epson's manual ETM45E-11: VDD tied to VBAT may run from 1.6 to 5.5 V, SCL/SDA/INT stand 6.5 V, the bus draws about 6 uA, so the chip sees about 2.8 V.

4. **`J102` sits 0.79 mm further in than `placement.json` says** (mouth 0.49 mm inside the right edge instead of 0.3 mm past it). Its solder pads reach 0.28 mm
   past its own mouth, so on the drawn point they would hang 0.58 mm over the board edge. Now they end 0.21 mm inside it (JLC needs 0.2 mm). Its centre height y = 26.1 is kept.
   The case model and `placement.json` follow since 2026-12-22: the dip is 0.4 mm deeper and the slot has a round finger hole (7.5 mm), so the card can still be pushed in.
5. **`J103` sits 0.17 mm further from the front edge** (body 1.12 to 6.72 mm instead of 1.0 to 6.5 mm): the pads stick out 1.1 mm behind the body and must stay 0.2 mm inside the board.

6. **`C_IO7` (100 nF for `VREG_VIN`, pin 49) sits 3.3 mm from its pin.** The place right at the pin belongs to `C_VIN` (4.7 uF, 0.5 mm away), as in Raspberry Pi's drawing, which has no second capacitor there.
   `C_IO4` (pin 30) is 1.6 mm away. All other 100 nF are 0.5 to 0.6 mm from their pins.
7. **The editor's autorouter did not finish the main board** (it hung at 20 % twice, the corner under the chip was too tight for it). The critical tracks, supply pins and the exits of the chip are drawn by hand (`hand_copper.py`),
   the 25 long signal nets by our own small router (`grid_route.py`, both boards). To make room, chip and capacitors moved 0.4 mm up and the crystal is turned by 90 degrees, 2.0 to 2.3 mm from its pins.
8. **The footprints of `Q101` and `D101` bring their own thin white outline and arrow.** They cannot be switched off for one board; nothing else is printed within 4.2 mm of the lenses. If the bench shows stray light, cover them with black marker or use a copy of the footprint without print.
9. **17 small parts on the main board and `SW201` have no printed name** (no room for readable text): `../exports/*_placement_*.png` show every name.
10. **The CPL from the editor also lists the parts not to fit;** `export_dock.py` takes them out so that BOM and CPL agree.

## Open before an order

- `BT101` (under the main board) and `J201` (back of the front board) are soldered by hand. BOM and CPL leave them out, so both boards are assembled on one side; buy them with the other loose parts.
- Look at every part's rotation in JLC's order viewer, above all `L101` (its marked end), `U101`, `U104`, `U106`, `D102`, `Q101`, `D101`.
- Not checked at the source: the Molex 503398 drawing, which way round JLC loads the coil `L101`.
- `QSPI_IOVDD` on 3.3 V: Raspberry Pi's hardware guide uses the same reference design for the RP2354, with the external flash left off. The datasheet's own limits were not looked up.

## Placement (`place_model.py`), 2026-12-22

- **Main:** chip and regulator lower right, coil 23 mm and crystal 26 mm from the IR receiver; IR receiver parts on their own below `Q101`; clock upper left beside the coin cell's plus pad; power right of the USB socket. Everything on top except `BT101`.
- **Both clock positions fit:** `U104` (7.6, 28.6) and `U107` (13.6, 28.6), 2.8 mm of free board between the two bodies. Supply capacitor to its pin: `C_U104` 0.85 mm, `C_U107` 0.79 mm, `C_VBAT` 1.76 mm to `U107` pin 6.
  At least 34 mm from the coil, 39 mm from the crystal, 30 mm from `U103`.
- **Front:** button resistors and capacitors under the screen module (0.95 mm high, limit 1.0), `J201` on the back, all else on the front. `SW203`'s ground pads come 2.85 mm from the centre of the lower right hole (a screw head is 2.3 mm).
- Checked: bodies at least 0.25 mm apart, pads 0.2 mm, body over a neighbour's pad 0.15 mm, pads 0.2 mm from the edge, 3.2 mm round the main board's holes, all height limits of `placement.json`.
- Pictures: `../exports/dock_main_placement_top.png`, `..._bottom.png`, `dock_ui_placement_top.png`, `..._bottom.png`.

## Fixed parts, measured on the real pads and bodies (`fixed_check.py`), 2026-12-22

| What | Measured | Wanted |
| :-- | :-- | :-- |
| `J101` mouth | y 40.50, centre x 31.00 | y 40.5, x 31.0 |
| `Q101` / `D101` lens | (23.50, 19.50) / (38.50, 19.50), 15.000 mm apart | the same |
| `J102` mouth | x 61.51, centre y 26.12 | x 62.3 in the draft (now 61.51), y 26.1 |
| `J103` | mouth toward +y at y 6.72, contacts at y 0.97 | opens toward +y |
| `J201` (back) | body centre (10.99, 6.35), mouth toward +y | (11.0, 6.35) |
| Cable | all 12 wires join the same net at both plugs | |
| `BT101` (bottom) | body centre (31.0, 21.5), plus side at x 16.6 | (31.0, 21.5) |
| `J202` pins, 5 buttons, `LED_D` | within 0.01 mm, buttons turned as wanted | |

## Pins checked against the makers' drawings, 2026-12-22

| Part | Result |
| :-- | :-- |
| `RP2354A` | Library symbol equals the spec on all 61 pins |
| `RX8900CE` | 1 FOE, 2 VDD, 3 VBAT, 4 FOUT, 5 SCL, 6 T1, 7 SDA, 8 T2, 9 GND, 10 INT (T1, T2, FOUT open) |
| `VSMY2940GX01`, `VEMT2020X01` | The anode / collector is at the corner with the pin mark; the library pads have that corner at pin 1 |
| `TS-1187A` | A-B joined and C-D joined = pads 1-2 and 3-4 |
| `1N4148W` `C81598` | Pin 1 = cathode, bar at pin 1 |
| `AOTA-B201610S3R3` | The library footprint has the dot at pad **2**. Raspberry Pi's drawing has the dot on the 1V1 side, so pad 2 = `DOCK_1V1`, pad 1 = `VREG_LX`, as in the spec |
| Molex `503398-1892` | Pad 9 detect lever (ground), pad 10 detect switch, as on the dev board. From library data, the Molex drawing itself was not opened |

## Files

`place_fixed.json` fixed parts · `geo_dump.js` real pads of a board · `fp_read.py` reads and draws the footprints inside an `.epcb2` · `fixed_check.py` compares with `../placement.json` ·
`place_model.py` positions, checks and pictures of the placement (writes the input for `pcb_place.js`, compares with `geo_dump.js`) ·
`sch_groups.json` + `run_sch.py` + `sch_build_groups.js` draw a schematic with one frame per circuit block (`run_sch.py <session> dock_main|dock_ui`) ·
`sch_check_dock.py` marks the parts not to fit and compares pin by pin · `sync_to_repo.sh` copies project and exports into the repo ·
`hand_copper.py` critical tracks and one via per ground / 3.3 V pad, checked offline · `grid_route.py` routes the rest · `route_cfg.json` + `route_dock.py` draw it all in the editor, pour the planes and run the rule check ·
`gerber_nets.py` proves every connection from the Gerber alone (tested with a removed via and a deliberate short, it found both) · `labels_dock_*.json` labels for `label_place.py` ·
`export_dock.py <session>` runs all checks and writes Gerber, BOM, CPL, PDF and board pictures.
Order of work: `place_model.py`, `hand_copper.py`, `grid_route.py`, `route_dock.py`, `label_place.py` + `pcb_draw.js`, `export_dock.py`, `sync_to_repo.sh`.
After drawing, the rule check may show a few false "No Connection" lines at tracks that exist: close the editor session, open it again and run `route_dock.py ... pour`.
The online library drops a request now and then ("Unexpected end of JSON input"); the scripts try again.
