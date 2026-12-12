# dev_board_mod (#17) in JLC EDA Pro: progress log

Native JLC EDA design (not a KiCad import). Resume from here if a session ends.

- Project: `C:/Users/spinn/Documents/LCEDA-Pro/projects/KND dev_board_mod/` (eprj3, uuid `5488655b…3499`)
- Boards in the project: `u1_stm32l431_breakout` (u1_sch / u1_pcb), `u2_mdbt50q_breakout` (u2_sch / u2_pcb), `carrier_100x100` (carrier_sch / carrier_pcb)
- CLI: `lceda-pro` 4.1.128 (mainland), Git Bash. Open headless: `lceda-pro open --headless true --path ".../KND dev_board_mod/KND dev_board_mod.eprj3"`
- Exports land in `.../KND dev_board_mod/exports/`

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
| `fix_j1_vbus.js` | Carrier hand fix to run after every autoroute (J1 VBUS stub, stray In1 GND lines at the J1 slot) | `{board}` |
| `pcb_outline.js` | Carrier outline with Rev A seam, mouse bites, M3 holes | `spec/carrier_outline.json` |
| `mk_carrier_place.mjs` | Builds `spec/carrier_place.json` from Rev A positions + moves around the sockets (node) | — |
| `render.sh` | Board preview PNG (geometry -> SVG -> headless Chrome) | `SESSION=<id> ./render.sh <board> <w> <h> <png>` |

Units: schematic 0.01 in grid; PCB API in mil (scripts convert mm).
Run: `lceda-pro invoke --session <id> --code-file <script> --args "$(cat spec/x.json)" --timeout 300000`

## Design decisions (mine, to confirm with Roshan)
- **U1 breakout is 21 × 51 mm, not 18 × 51.** With header rows 17.78 mm apart, Ø1.7 mm pads would overhang an 18 mm board. 21 mm matches the Pico and the U2 breakout.
- U1 module pinout (Pico-style: pins 1–20 down the left column, 21–40 up the right column), ordered to follow the LQFP48 pins:
  `1 PC13, 2 PC14, 3 PC15, 4 PH0, 5 PH1, 6 NRST, 7 PA0, 8 PA1, 9 PA2, 10 PA3, 11 PA4, 12 PA5, 13 PA6, 14 PA7, 15 PB0, 16 PB1, 17 PB2, 18 PB10, 19 PB11, 20 GND, 21 PB12, 22 PB13, 23 PB14, 24 PB15, 25 PA8, 26 PA9, 27 PA10, 28 PA11, 29 PA12, 30 PA13, 31 PA14, 32 PA15, 33 PB3, 34 PB4, 35 PB5, 36 PB6, 37 PB7, 38 PB8, 39 PB9, 40 3V3`
- U1 breakout rules: EasyEDA's "JLCPCB Capability (Two Layers Board)" preset (track 0.127 min / 0.254 default, via 0.3 / 0.5 mm min, 0.15 mm spacing). It matches JLC's 2-layer limits, unlike the multilayer preset that had the via limits swapped.

## Done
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

## Gotchas
- After moving footprints between layers (or reopening a session) DRC can report an "Import Changes" netlist mismatch; `pcb_import.js` clears it without moving parts, then re-run `pcb_dnp.js`.
- The headless session can vanish (SESSION_NOT_FOUND); reopen with `lceda-pro open --headless true --path ...` and wait a few seconds before `getAllBoardsInfo` returns boards.
- DRC result fields `minDistance`/`clearance` are in units of 10 mil (0.3937 = 0.1 mm).
- `pcb_dnp.js` sets every part not in the list back into the BOM: always pass the full DNP list.
- The fast autorouter stalls at 20 % on dense boards; fix by more layers or by pre-pouring ground planes and ignoring the ground nets.
- Don't switch the active document (open a schematic page, create pages) while an autoroute job runs: the job handle disappears. Source-API schematic writes are fine meanwhile.
- netlist doc §A1 lists ETA7014 pins as IN 5 / VCC 6 / GND 4; the KiCad netlist and the LCSC symbol agree on GND 6 / VCC 5 / IN 4 (+pin 5 tied to IN). The carrier follows the KiCad netlist.

## Next
1. Roshan review: U1 width 21 mm, module pinouts, carrier drop list, U2 now 4-layer, carrier placement (preview `exports/carrier/carrier_preview.png`).
2. Before ordering: open each board in JLC EDA (GUI) for a visual 3D check, set black solder mask at order time, run the repo's DFM/stock scripts on the exported BOMs.
