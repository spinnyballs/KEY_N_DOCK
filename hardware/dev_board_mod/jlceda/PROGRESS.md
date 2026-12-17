# dev_board_mod (#17) in JLC EDA Pro: progress log

Native JLC EDA design (not a KiCad import). Resume from here if a session ends. **Current version: v2 (2026-12-17), drawn and checked, not ordered.** The v1 files of 12 Dec are in git history (commit 5308381 and before).

- Project: `C:/Users/spinn/Documents/LCEDA-Pro/projects/KND dev_board_mod/` (eprj3, uuid `5488655b…3499`)
- Boards in the project (schematic / PCB):
  - `carrier_100x100` (carrier_sch / carrier_pcb): 100 × 100 mm, 4 layers, one solid board. Key half on top, Dock half below, 3.4 mm isolation gap between them.
  - `u1_stm32l431_breakout` (u1_sch / u1_pcb): 21 × 51 mm, 2 layers. `u2_mdbt50q_breakout` (u2_sch / u2_pcb): 21 × 51 mm, 4 layers.
  - `ir_key_module` (irk_sch / irk_pcb) and `ir_dock_module` (ird_sch / ird_pcb): 40 × 26 mm, 2 layers, LED + receiver + one 4-wire plug ([ir_calibration_plan.md](../../../docs/ir_calibration_plan.md) §1a).
- Joined versions for the order (PCB only, no schematic): `pair_chips` (STM32 + nRF board, 44 × 51 mm, 4 layers) and `pair_ir` (Key + Dock IR board, 40 × 54 mm, 2 layers), held by two break-off tabs each. They are made from the single boards by `make_pairs.sh`; never edit them by hand.
- The Dock MCU is a bought Raspberry Pi Pico in the carrier's `J_PICOL` / `J_PICOR` sockets.
- CLI: `lceda-pro` 4.1.128 (mainland), Git Bash. Open headless: `lceda-pro open --headless true --path ".../KND dev_board_mod/KND dev_board_mod.eprj3"`
- Exports land in `.../KND dev_board_mod/exports/` and are copied into the repo by `sync_to_repo.sh`
- Python is `py -3.12` on UwU

## The two commands you need
- **Check and export everything** (about 4 minutes): `py -3.12 -X utf8 export_all.py <session id>`. It must end with "ALL CHECKS PASSED". Then run `./sync_to_repo.sh`.
- **Re-route a board after moving parts:** `./route_board.sh <session id> carrier|u1|u2`, then look at the DRC line it prints, then `export_all.py`.
- **Make the joined boards again** after any change to u1, u2 or an IR board: close the project in JLC EDA, run `./make_pairs.sh` (about 2 minutes, must say "SAME AS THE SINGLE BOARDS" twice), then `./sync_to_repo.sh`.

## Scripts (this folder)
| Script | What it does | Args |
| --- | --- | --- |
| `sch_build.js` | Places every part of a spec by LCSC code and gives each pin a labelled wire stub (net by name); unlisted pins get No-Connect. Re-runnable (removes same designators first). | `spec/<board>.json` |
| `sch_check.js` | Opens the page, exports the netlist, compares pin-by-pin with the spec; `saveDir` also saves PNG + .enet | spec + `saveDir` |
| `pcb_import.js` | Opens the board PCB and runs Import Changes (force, headless) | `{board}` |
| `pcb_place.js` | Places footprints in mm (origin = board bottom-left) and draws the rectangular outline | `spec/<board>_place.json` |
| `route_start.js` / `route_status.js` | Autoroute job start / poll | `{board}` / `{jobId}` |
| `rules_read.js` | Dumps the current DRC rule set | — |
| `pcb_rules_jlc4.js` | Sets copper layer count and JLC's published multilayer limits (track/space 0.09, via 0.15/0.25, hole-hole 0.2, copper-edge 0.2) | `{board, layers:4}` |
| `pcb_pour.js` / `pcb_region.js` | GND pours (rebuild + DRC summary) / keep-out regions | `{board, pours}` |
| `pcb_dnp.js` / `pcb_export.js` | DNP parts out of BOM / gerber+BOM+CPL+PDF into `projects/<dir>` (dir must start with `KND dev_board_mod/`) | |
| `rip_via.js` | Deletes vias by id + their track stubs (for a keep-mode reroute) | `{board, vias}` |
| `rip_lines.js` | Deletes copper lines by id | `{board, ids}` |
| `moat_check.js` | Key half: vault-only nets must have no copper at x > 72, comms-only none at x < 67; lists nets with pads on both sides | `{board}` |
| `socket_check.js` | Matches a breakout's J1/J2 pads to its carrier sockets by position (IC side up, no flip) and lists net pairs | `{pairs}` |
| `pour_clear.js` | Deletes all pours on a board | `{board}` |
| `sch_dnp.js` | Sets not-in-BOM on DNP parts in the schematic (keeps the PCB/schematic netlist check clean after import) | `{schematic, dnp}` |
| `export_all.py` | All checks (schematic, DNP, DRC, every pad's net, isolation, sockets, BOM contents), then all order files and pictures | `<session id>` |
| `route_board.sh` | Wipes and re-routes a board from its `spec/<k>_{region,preroute,route,pour}.json` | `<session id> carrier\|u1\|u2` |
| `mkboard.js` / `sch_edit.js` | New schematic + PCB pair / edit an existing page without rebuilding it (remove, swap, re-pin) | see file header |
| `pcb_draw.js` | Hand-drawn tracks, vias, silkscreen and part-name positions from a spec | `spec/<k>_{draw,preroute}.json` |
| `part_extents.js` / `copper_dump.js` / `silk_dump.js` | Dump part boxes / copper and pads / text boxes in mm | `{board}` |
| `spacing_check.py` | Gaps between neighbouring parts with the real header, button and plug bodies; JLC's minimums, and 0.8 mm for parts soldered by hand. Run it after every placement change | `<spec name> copper.json` |
| `place_check.py` | Clashes the DRC doesn't see: socket bodies, screw heads, plugged-in boards and screens, the isolation gap | see file header |
| `mk_carrier_labels.py`, `mk_breakout_labels.py`, `label_place.py` | Write the labels, then find a free spot for every part name; result goes through `pcb_draw.js` | see file headers |
| `make_pairs.sh` | Joined boards: runs `mk_pair.py` (joins two finished PCB files), `pair.js` (ground fill, DRC, order files) and `pair_check.py` (compares copper, holes, print, BOM and placement with the single boards) | - |
| `gerber_preview.py` | Board picture drawn from the exported Gerber, so it shows what the fab gets | `<zip> <png> [top\|bottom\|both]` |
| `wipe_tracks.js` | Deletes all tracks and vias, keeps the parts | `{board}` |
| `spec/dnp.json` | The parts JLC should not fit, per board | |
| `pcb_outline.js` | Outline with M3 holes and optional notches | `spec/<board>_outline.json` |
| `mk_carrier_place.mjs` | Builds `spec/carrier_place.json` from Rev A positions + moves around the sockets (node) | — |
| `render.sh`, `render.mjs`, `rip_*.js`, `split_carrier.mjs` | v1 leftovers; `render.sh` is replaced by `gerber_preview.py` | `SESSION=<id> ./render.sh <board> <w> <h> <png>` |

Units: schematic 0.01 in grid; PCB API in mil (scripts convert mm).
Run: `lceda-pro invoke --session <id> --code-file <script> --args "$(cat spec/x.json)" --timeout 300000`

## v2 design (2026-12-17)

**Decided by Roshan:** optics on their own small boards on cables (14 Dec); LED and receiver of one side on the same board; compare the old and the new Key LED, and 3 mm through-hole parts; hold the IR boards in a printed three-sided frame with the wires leaving at the back (17 Dec).

**What was wrong with v1** (found while checking the placement with real part heights; v1 was never ordered):
- The two OLED screens could not be plugged in: the Key's hit the U1 board, the Dock's hit the Pico. Parts sat under socket bodies and screw heads hit sockets.
- The sockets for the chip boards and the Pico had the LCSC number of a male pin header.
- The battery booster `U3` (TPS61099) had its switching pin on the side away from the coil and its output pin on the side away from the output capacitor, taken over from Rev A. It is turned by 180° and the high-current tracks are drawn by hand (`spec/carrier_preroute.json`).
- A chip board plugged in the wrong way round connected supply to ground.
- The Key's IR LED `XYC-IR26C-LX4` has its lens on top, so on the Key it would shine out of the board face instead of the edge. Open, see [ir_calibration_plan.md](../../../docs/ir_calibration_plan.md) §1b.

**Choices I made (Roshan can overrule them):**
- **Carrier solid, no snap seam.** 8 M3 holes at (3.2, 96.8) (96.8, 96.8) (3.2, 51.2) (96.8, 51.2) (3.2, 40.8) (62.5, 40.8) (3.2, 3.2) (96.8, 3.2) mm. No copper on any layer at y 44.3–47.7.
- **Pin 19 is GND and pin 20 a signal on both chip boards** (v1 had GND on 20). Turned 180°, U1 gets no power instead of reverse polarity. This also makes the pin rows differ from a Pico's, so the boards are labelled and a Pico must never go into the U1/U2 sockets.
- **IR boards are passive:** LED driver, resistors and comparator stay on the carrier. Plug pins `S G K A` with ground between signal and LED.
- **All chip and Pico sockets are female 1×20, 8.5 mm (`C22373906`), OLED sockets female 1×4 (`C5116530`)**, so chip boards sit 11 mm above the carrier and low parts may sit under them.
- **Labels:** every part, jumper, button and test pin named on the front, every socket and plug pin on the back.
- The U2 antenna end points to the board's top edge; no copper under it on the breakout and none on the carrier behind it.

**U1 module pinout** (Pico-style: pins 1–20 down the left row, 21–40 up the right row):
  `1 PC13, 2 PC14, 3 PC15, 4 PH0, 5 PH1, 6 NRST, 7 PA0, 8 PA1, 9 PA2, 10 PA3, 11 PA4, 12 PA5, 13 PA6, 14 PA7, 15 PB0, 16 PB1, 17 PB2, 18 PB10, 19 GND, 20 PB11, 21 PB12, 22 PB13, 23 PB14, 24 PB15, 25 PA8, 26 PA9, 27 PA10, 28 PA11, 29 PA12, 30 PA13, 31 PA14, 32 PA15, 33 PB3, 34 PB4, 35 PB5, 36 PB6, 37 PB7, 38 PB8, 39 PB9, 40 3V3`
- U1 breakout is 21 × 51 mm, not 18 × 51: with the header rows 17.78 mm apart, Ø1.7 mm pads would overhang an 18 mm board.
- U1 breakout rules: EasyEDA's "JLCPCB Capability (Two Layers Board)" preset (track 0.127 min / 0.254 default, via 0.3 / 0.5 mm min, 0.15 mm spacing). It matches JLC's 2-layer limits, unlike the multilayer preset that had the via limits swapped.

## Log

### v2, 2026-12-17
- `ir_key_module`, `ir_dock_module` drawn, placed, routed by hand (2 layers, GND on both). The Key board takes two SMD LEDs on shared pads (`D1` / `D1_ALT`) and a 3 mm LED and receiver in holes (`D1_TH` / `Q1_TH`).
- Carrier: optics removed, `J_KIR` / `J_DIR` added, placement redone against real part heights (`place_check.py`, 0 clashes with both screens, the Pico and both chip boards plugged in and 8 screws fitted), routed, labelled.
- U1 / U2: pins 19/20 swapped, re-routed, pin names on both sides. U2 has one unbroken GND layer (In1) below the antenna keep-out.
- `export_all.py`, 2026-12-17 22:31: ALL CHECKS PASSED. Schematics 0 differences on all pages, DRC 0 on all five boards, 731 of 731 pads on the right net, Key/Dock gap and vault/comms moat clean, both chip boards match their sockets 40 of 40, BOMs list exactly the parts to fit (110, 9, 6, 3, 3).
- Live stock, 5 boards, economic assembly: everything available except that JLC has **2** `MDBT50Q-1MV2` (about $17.60 each). Extended parts: carrier 14 ($42), U1 1, U2 1, IR boards 3 each.
- **Spacing pass, later the same day** (Roshan: chip boards cramped, nRF SWD header too close to the USB-C port). Before: U1 `R2`/`D1` 0.29 mm and `C8`/`Y1` 0.25 mm between pads; U2 header body about 0.04 mm from the port's side tabs. JLC asks 0.18 mm between 0603 parts, but those parts are soldered by hand, so the target is 0.8 mm (0.5 mm between two bodies). U2 lost `J5`, `R2`, `R3`, `U2`, `C8` and `SJ1` (22 to 16 parts, 145 pads) and has the reset button at the end where the port was; U1 only moved parts. Both re-routed, DRC 0. `spacing_check.py`: 0 too close on U1, U2 and both IR boards. The carrier was not touched: it has 6 pairs up to 0.05 mm under the target, five of them between single test pins.
- `export_all.py` after that: ALL CHECKS PASSED (706 of 706 pads, sockets 40 of 40 twice, BOMs still 110, 9, 6, 3, 3).
- 3 mm part polarity checked against the Everlight drawings: LED long lead = anode = hole `A`, receiver long lead = emitter = hole `E`.
- Not checked by anyone yet: whether JLC offers OSP together with black mask (look at the quote page), and the JST plug's pin 1 against the real cable (the letters `S G K A` cover it, see the bring-up plan).

### v1, 2026-12-12
- 2026-12-12: project + 3 boards created. U1 schematic built from `spec/u1_breakout.json` (19 parts, all LCSC codes; DNP: Y1, C8, C9, SW1, R2, D1). Netlist check 125/125 pins match.
- 2026-12-12: U1 PCB imported, placed (`spec/u1_place.json`), outline 21 × 51 mm. Rotations found: LQFP footprint rot 270 puts pin 1 top-left; 1×20 header rot 270 puts pin 1 at the top, rot 90 at the bottom.

- 2026-12-12: U1 PCB routed with the fast autoroute engine (`route_start.js` with `opt: 2`, ~1 min; the default engine took >25 min and left 6 nets open). GND pours top+bottom (`pcb_pour.js`). **DRC 0.** DNP parts out of BOM (`pcb_dnp.js`). Exports in `exports/u1/`: gerber zip, BOM (EasyEDA UTF-16 TSV with LCSC codes), CPL, PDF, `u1_preview.png` (rendered by `render.sh`: geometry -> SVG -> headless Chrome; the ray tracer hangs headless).
- 2026-12-12: U2 schematic built from `spec/u2_breakout.json` (22 parts); netlist check 170/170 pins.
- 2026-12-12: Carrier spec generated by `gen_carrier.mjs` from the Rev A KiCad netlist (`hardware/dev_board/fab/key_n_dock_dev.net`): Key half kept 1:1 minus U1/U2 and their local support (moved onto the breakouts), Dock RP2040 core removed, + 4 module sockets, Pico socket (GPIO parity, LED_D on GP17), Q_OLED/R_OLED_PU/JP_KOLED, TP_KGND_IR/TP_DGND_IR, JP_DOCK + R_JMP_D, C_D3V3. Split over 5 schematic pages (`split_carrier.mjs`). Netlist check 414/414 pins across pages (net names are global across pages).
- `sync_to_repo.sh` copies the project into `hardware/dev_board_mod/jlceda/project/` and exports into `hardware/dev_board_mod/exports/` for the laptop.

- 2026-12-12: U2 PCB: the 2-layer board would not route (fast engine stalled at 20 %, the completion engine reached 10 % in 30 min) because of the MDBT50Q inner pad rows. **Made U2 4-layer** with JLC's published multilayer limits (`pcb_rules_jlc4.js`); the fast engine then routed it in ~30 s. GND pours on all 4 layers up to y 48.2 (antenna keep-out above). **DRC 0.** DNP out of BOM. Exports in `exports/u2/`.
- 2026-12-12: Carrier PCB: imported (139 parts), 4 layers + JLC multilayer limits, Rev A outline (seam slot y 45..47, tabs with 0.55 mm mouse bites, 8 × M3 holes), seam keep-out y 44.3..47.7, placement from `spec/carrier_place.json` (U1 module centre 56.3,74; U2 module centre 84,74; Pico centre 32,12.5 with USB to the left edge; optics D1/Q1/D101/Q101 at Rev A x). Routing with GND everywhere stalled at 20 %; with In1 poured as GND (Key) / DOCK_GND (Dock) first and the fast engine on layers 1/2/In2 with GND nets ignored, it routed in ~1 min (199 vias, 1533 lines). Two hand fixes at J1 (VBUS track 0.1 mm off the GND pad, a stray In1 GND line through the shell slot). GND pours on all layers. **DRC 0. Moat check clean**: no net has pads on both sides; vault/comms only meet through U7..U10/Q3. Exports in `exports/carrier/`.
- 2026-12-12: Header review (Roshan's 3D check): J1/J2 on both breakouts moved to the bottom side (pins point down into the carrier; pad positions unchanged, `socket_check.js` 40/40 on both, no mirroring). U2: SWD header J4 moved off the USB-C to a vertical spot at (16.6, 8) (R3 -> 14.2,9.5; R1/D1 up 1.5 mm), P1 header J3 down to y 19.4 to clear C7; rerouted, DRC 0. All three boards DRC 0 and re-exported.
- 2026-12-12: IR-line clearance (IR jig check, PR 28): the snapped Key stands on the Dock IR line y = 29, so every tall Dock part is now out of y 20..36: J_LA_D (30, 41.5), J_DOLED (55, 41.5), TP_DIRA (43.5, 39), TP_DGND_IR (46.5, 39), JP_DOCK/R_JMP_D/C_D3V3 at y 39. Rerouted (In1 planes first, signals only, then `fix_j1_vbus.js`, then pours). DNP now also set in all three schematics. DRC 0 on all boards, moat check clean, re-exported. Still in the band: low SMD parts, D101/Q101, microSD J102, the Pico socket row J_PICOR at y 21.4 and the CR2032 holder edge (both already there when the jig check passed them).
- 2026-12-17: Joined boards for the order (Roshan): `pair_chips` and `pair_ir`. Stamp holes after JLC's page 邮票孔拼板制作规范 (0.60 mm, 0.4 mm apart, 5 per side, centred on the edge, 2 mm gap). In the joined files nets and parts carry a prefix (`S_` STM32, `N_` nRF, `K_` Key IR, `D_` Dock IR), because both halves have a `C1` and a `GND`; the print shows the plain names. Differences from the single boards: no fill next to the tabs, two ground vias at the nRF board's `J1` (the lower tab cuts the thin copper neck that fed that area), and ground on the two inner layers of the STM32 half. DRC 0, everything else identical.

## Gotchas
- After moving footprints between layers (or reopening a session) DRC can report an "Import Changes" netlist mismatch; `pcb_import.js` clears it without moving parts, then re-run `pcb_dnp.js`.
- The headless session can vanish (SESSION_NOT_FOUND); reopen with `lceda-pro open --headless true --path ...` and wait a few seconds before `getAllBoardsInfo` returns boards.
- DRC result fields `minDistance`/`clearance` are in units of 10 mil (0.3937 = 0.1 mm).
- `pcb_dnp.js` sets every part not in the list back into the BOM: always pass the full DNP list.
- **Fast autorouter (`optimization: 2`):** the top-level arguments `layers`, `ignoreNets`, `cornerStyle` and `RoutingNets` are ignored. Everything goes into `engineConfig` (`layers: [{id, dir} | {id, use: "plane", nets}]`, `skipNets`, `classes`, `rules` in mil). The In1 ground planes must be poured **before** it starts; otherwise it stalls at 20 %, or it adds a board-wide pour of its own (`AUTO_GND_L15`) that also covers the Dock half, and the DRC accepts that. `moat_check.js` now catches it. On a 2-layer board without a plane, GND must not be skipped. Cancel with `eda.pcb_Document.cancelAutoJob(jobId)`.
- The schematic picture of a board with several pages is saved as a zip with a `.png` name (v1's `carrier_sch.png` in the repo was one). `export_all.py` unpacks it into one picture per page.
- Text on the bottom silkscreen is mirrored, so left and right alignment swap. Silkscreen shapes have to be polylines.
- `check_jlcpcb_dfm.py` only reads KiCad files; these boards rely on the DRC with JLC's published limits. The stock check works on the exported BOMs once they are converted from UTF-16.
- The schematic pages are electrically right (checked pin by pin) but not pretty: labels overlap, some parts sit over the title block and `J_KIR` is outside the frame.
- Don't switch the active document (open a schematic page, create pages) while an autoroute job runs: the job handle disappears. Source-API schematic writes are fine meanwhile.
- netlist doc §A1 lists ETA7014 pins as IN 5 / VCC 6 / GND 4; the KiCad netlist and the LCSC symbol agree on GND 6 / VCC 5 / IN 4 (+pin 5 tied to IN). The carrier follows the KiCad netlist.

## Next
1. Roshan looks at the v2 pictures (`exports/*/..._preview*.png`) and says what to change. Open questions for Roshan: does JLC fit the nRF module or not (#5), and which Key LED wins (after testing, #7).
2. Print and try the three-sided frame for the IR boards (drawn 2026-12-17, `mechanical/printed/`); rebuild the carrier mock-up and header jig in `mechanical/printed/` (needs OpenSCAD).
3. Before ordering: run `export_all.py` again if anything changed, check stock again, open each board once in the JLC EDA 3D view, choose black mask, and look at JLC's own part-placement preview (polarity of `D1`/`LED_*`, pin 1 of every IC).
