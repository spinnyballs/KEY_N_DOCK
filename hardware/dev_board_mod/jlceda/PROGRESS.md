# dev_board_mod (#17) in JLC EDA Pro: progress log

Native JLC EDA design (not a KiCad import). Resume from here if a session ends. **Current version: v2 (2026-12-17) with the fix list of 2026-12-18, ordered 2026-12-18 (carrier, STM32 board and nRF board singly, IR boards as `pair_ir`).** The v1 files of 12 Dec are in git history (commit 5308381 and before).

- Project: `C:/Users/spinn/Documents/LCEDA-Pro/projects/KND dev_board_mod/` (eprj3, uuid `5488655b…3499`)
- Boards in the project (schematic / PCB):
  - `carrier_100x100` (carrier_sch / carrier_pcb): 100 × 100 mm, 4 layers, one solid board. Key half on top, Dock half below, 3.4 mm isolation gap between them.
  - `u1_stm32l431_breakout` (u1_sch / u1_pcb): 21 × 51 mm, 2 layers. `u2_mdbt50q_breakout` (u2_sch / u2_pcb): 21 × 51 mm, 4 layers.
  - `ir_key_module` (irk_sch / irk_pcb) and `ir_dock_module` (ird_sch / ird_pcb): 40 × 26 mm, 2 layers, LED + receiver + one 4-wire plug ([ir_calibration_plan.md](../../../docs/ir_calibration_plan.md) §1a).
  - `rtc_adapter` (rtc_sch / rtc_pcb): 14.0 × 11.0 mm, 2 layers, added 2026-12-19, changed to the Epson RX8900CE on 2026-12-22 (was a PCF8563 on 14.0 × 12.5 mm). A clock on a small board that is wired with 5 wires onto the empty RV-3028 footprint (`U11` Key, `U104` Dock). Soldered by hand; drawn and checked, not ordered. See the log.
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
| `mkboard.js` / `sch_edit.js` | New schematic + PCB pair / edit an existing page without rebuilding it (remove, swap with the value from the spec, re-pin) | see file header |
| `pcb_draw.js` | Hand-drawn tracks, vias, silkscreen and part-name positions from a spec | `spec/<k>_{draw,preroute}.json` |
| `part_extents.js` / `copper_dump.js` / `silk_dump.js` | Dump part boxes / copper and pads / text boxes in mm | `{board}` |
| `spacing_check.py` | Gaps between neighbouring parts with the real header, button and plug bodies; JLC's minimums, and 0.8 mm for parts soldered by hand. Run it after every placement change | `<spec name> copper.json` |
| `place_check.py` | Clashes the DRC doesn't see: socket bodies, screw heads, plugged-in boards and screens, the isolation gap | see file header |
| `mk_carrier_labels.py`, `mk_breakout_labels.py`, `label_place.py` | Write the labels, then find a free spot for every part name; result goes through `pcb_draw.js` | see file headers |
| `make_pairs.sh` | Joined boards: runs `mk_pair.py` (joins two finished PCB files), `pair.js` (ground fill, DRC, order files) and `pair_check.py` (compares copper, holes, print, BOM and placement with the single boards) | - |
| `conn_check.py` | Independent check that every net's pads are really joined (tracks, vias; GND pads must reach a via or a through hole). For boards drawn by hand from a spec | `copper.json` |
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

### RTC adapter changed to the RX8900, 2026-12-22
Same five wires and the same `SJ1` rule as before, but the clock is now an Epson `RX8900CE:UB3` (`C46042255`, I2C `0x32`) with the crystal inside (Roshan, 22 Dec). The PCF8563 version below is replaced; it was never ordered, and its order files are gone so that nobody orders them by mistake.

- **Circuit** (`spec/rtc_adapter.json`, page rebuilt): `3V3` → `R1` 100 Ω → `D1` → `VDD_RTC`; `VBK` → `D2` → `VDD_RTC`; `SJ1` joins `VBK` and `VDD_RTC` (Key only). `U1`: `VDD` (2) and `VBAT` (3) both on `VDD_RTC`, `FOE` (1) and `GND` (9) on `GND`, `SCL` 5, `SDA` 7, `INT` (10, open drain, no pull-up on this board) to the hole `TP_INT`. Pins 4 (FOUT), 6 (T1) and 8 (T2) stay open, as Epson asks for T1/T2. `C1` 100 nF, `C2` 1 µF. Gone: `Y1`, `C1B`, `C3`, the old `R2`, `TP_CLK`.
- **`D1` stays a 1N4148W.** The chip's supply detector switches to backup mode (no I2C) at 2.3 to 2.5 V. The firmware's RX8900 driver switches it off in its first setup (register `18h`, `VDETOFF` = 1); until then the diode drop counts. Measure `VDD_RTC` on the bench.
- **Library part checked** against Epson's manual ETM45E-11 (pages 7 and 54): all 10 pin names, pin order, pin 1 corner, pitch 0.7 mm, pad widths 0.4 / 0.7 mm and pad gaps 0.3 mm match; the library pads are 1.0 mm long instead of 0.9 mm (row gap 1.0 instead of 1.1 mm, same pad centres), kept as it is.
- **Board:** 14.0 × 11.0 mm (was 12.5 high), 1.6 mm, 2 layers, no mounting holes, all fitted parts on top. Tracks 0.25 mm, power and ground 0.4 mm, vias 0.3/0.6.
- **Placement** (`spec/rtc_adapter_place.json`, mm from the bottom-left corner): `U1` (3.7, 5.3) turned 180°, pin 1 top-right; `C1` (3.35, 8.05), 0.80 mm from the pads of pins 2/3; `TP_INT` (7.25, 4.9), 3.75 mm above the row of wire holes; `C2` (10.9, 8.63), `D2` (9.475, 5.19), `D1` (11.425, 5.19), `R1` (13.25, 4.16), `SJ1` (13.25, 9.34) and `J1` (7.0, 1.15) where they were. From the right: `3V3`, `VBK`, `GND`, `SDA`, `SCL`. `J1` and `TP_INT` sit on the bottom layer as before, so their boxes print on the back.
- **Under `U1`:** no track, via or fill on the top layer between its pad rows (the top fill has a notch around the whole chip), bottom fill unbroken. `INT` is 0.5 mm from the ground track of pin 9 next to the chip and 0.8 mm or more from everything else that is not ground fill.
- **Every GND pad has a track to a via or is a through hole.** The only bottom track is `VBK` to `SJ1`, as before.
- **After soldering:** clean the flux off the short side between pins 1 and 10. Two test pads of the crystal sit there, and Epson warns about leakage between them.
- **Print:** front: all part names (`U1` now beside the chip), pin 1 dot (0.5 mm, from the footprint) above pin 1, wire names, `INT`. Back: the texts asked for; `v2 2026-12` is 0.85 instead of 0.9 mm high to fit beside the `INT` box. `3V3` (front) and `SDA` (back) stand up to 0.5 mm beside their hole, clear of `R1` and a via.
- **Script fixes:** for pads with cut corners the editor's API reports a hole that does not exist. `conn_check.py` would have counted `U1`'s GND pads as through holes and passed them unchecked. `copper_dump.js` now reports holes on through pads only, and `conn_check.py` and `spacing_check.py` use the real outline of such pads. The carrier's spacing result is unchanged by this. The drill file has 13 holes: 7 vias, 5 wire holes, `INT`.
- **Checks:** `sch_check.js` 25 of 25 pins, 0 differences. `export_all.py` in a freshly opened session, 2026-12-22 19:28: ALL CHECKS PASSED on all six boards; for this board DRC 0, 25 of 25 pads on the right net, `conn_check.py` "OK, every net joined", `spacing_check.py` "0 too close" (closest pairs 0.80 mm), BOM lists exactly `U1 C1 C2 R1 D1 D2 SJ1`. Both pictures looked at. The other five boards are unchanged; their re-exported files were put back from git.
- **Stock, live 2026-12-22 19:19 (LCSC / JLC), all in stock:** `C46042255` 2,314 / 2,351 (US$3.82 for one, US$3.11 from 10, by far the dearest part; DigiKey has 56); `C14663` 830,000 / 36.6 M; `C15849` 8,500 / 12.2 M; `C22775` 3.56 M / 12.2 M; `C2099` 950,700 / 976,923; `C21189` 10.5 M / 19.6 M.
- **Firmware and bench tests** for this chip: `firmware/shared` (`rx8900.hpp`), [bringup_plan.md](../../../docs/bringup_plan.md) §4.2a.

### RTC adapter, 2026-12-19
New board `rtc_adapter` (Roshan, 19 Dec: "give the adapter a start", wants the cost and a careful stock check). The RV-3028 cannot be bought, so each carrier half gets a PCF8563 (I2C `0x51`) on this adapter, wired to the empty RV-3028 pads. One design for Key and Dock; `SJ1` (0603, 0 Ω) is fitted on the Key adapter and left open on the Dock adapter.

- **Circuit** (`spec/rtc_adapter.json`): `3V3` → `R1` 100 Ω → `D1` → `VDD_RTC`; `VBK` → `D2` → `VDD_RTC`; `SJ1` joins `VBK` and `VDD_RTC`. `U1` PCF8563T (`C7440`), `Y1` NX3215SA 32.768 kHz 7 pF (`C280830`), `C1` 8.2 pF at OSCI (`C1685`), `C2` 1 µF, `C3` 100 nF, `D1`/`D2` 1N4148W SOD-123 (`C2099`). Not fitted: `C1B` (second trim capacitor at OSCI), `R2` (10k pull-up on CLKOUT), `TP_CLK` and `J1` (bare holes for wires). `U1` pin 3 (INT) is not connected.
- **Library pins checked:** `C7440` 1 OSCI, 2 OSCO, 3 INT, 4 VSS, 5 SDA, 6 SCL, 7 CLKOUT, 8 VDD. `C2099`: **pin 1 = cathode (K), pin 2 = anode (A)**; the footprint's bar is at the pin 1 end.
- **Board:** 14.0 × 12.5 mm (14.0 is the limit: it lies between the STM32 socket rows, 15.2 mm apart), 1.6 mm, 2 layers, no holes, all parts on top. `J1` along the bottom edge, pin 1 on the right: from the right `3V3`, `VBK`, `GND`, `SDA`, `SCL`. Rule set "JLCPCB Capability(Two Layers Board)". Tracks 0.25 mm, power 0.4 mm, vias 0.3/0.6.
- **Placement** (`spec/rtc_adapter_place.json`, mm from the bottom-left corner): `U1` (4.42, 5.19) pin 1 top-left; `Y1` (1.88, 9.03) directly above pins 1/2; `C1` (1.4, 11.13), `C1B` (4.4, 11.13); `C3` (7.2, 8.63) 1.2 mm above pin 8, `C2` (10.9, 8.63); `D2` (9.48, 5.19), `D1` (11.43, 5.19), cathodes up; `R1` (13.25, 4.16); `SJ1` (13.25, 9.34); `R2` (10.05, 11.0); `TP_CLK` (7.2, 10.73); `J1` (7.0, 1.15).
- **Crystal corner:** OSCI pin → crystal 2.8 mm of track (0.8 mm outside the pads), crystal → `C1` 2.6 mm (1.2), `C1` → `C1B` 1.6 mm (0.8). OSCO pin → crystal 4.35 mm between pad centres, 2.5 mm outside the pads; it runs under the chip between the pad rows. Nothing else is within 1.5 mm of OSCI/OSCO copper (CLKOUT 1.52 mm, SDA/SCL over 1.8 mm). The top ground fill is L-shaped (`poly` in `spec/rtc_adapter_pour.json`) and stays out of the crystal corner; the bottom fill under `Y1`/`C1` is unbroken. One track on the bottom: `VBK` from its hole to a via at (13.25, 6.75) for `SJ1`.
- **Every GND pad has a track to a via or is a through hole**, so no pad depends on the fill alone.
- **Print:** the footprints' own outlines cannot be removed (the footprint records are shared by all boards in the project, and the editor restores them), and the header outline covered the wire names. So `J1` and `TP_CLK` sit on the **bottom** layer (through holes, same copper): their boxes print on the back. Front: wire names at the holes, `CLK`, all part names, a dot left of `U1` pin 1. `SDA` is 0.6 mm high because the chip's outline takes the room; the other names are 0.7 to 0.8 mm (JLC asks 1.0 mm for certain legibility, like on the other boards here). `C1`/`C1B` names touch the top of their outlines. `U1`, `D1`, `D2` names are under the parts. Back: board name, `PCF8563 I2C 0x51`, `SJ1: KEY = 0R / DOCK = OPEN`, the five wire names, `CLK`.
- **Script changes:** `pcb_pour.js` takes `poly` as well as `rect`; `spacing_check.py` knows the board (all parts by hand, `J1`/`TP_CLK` measured from their pads because no header is fitted); new `conn_check.py`; `export_all.py` has the board, runs both of these for it and draws a top and a bottom picture.
- **Checks:** `sch_check.js` 33 of 33 pins, 0 differences. `export_all.py`, 2026-12-19 21:04: ALL CHECKS PASSED on all six boards; for this board DRC 0, 33 of 33 pads on the right net, `conn_check.py` "every net joined", `spacing_check.py` "0 too close" (closest pairs 0.80 mm), BOM lists exactly `U1 Y1 C1 C2 C3 R1 D1 D2 SJ1`. DRC, connectivity and spacing repeated in a freshly opened session: same result. The other five boards were only checked: their designs and their export files in the repo are unchanged (the re-exported copies were put back from git, they differed only in export noise).
- **Stock, checked live 2026-12-19 (LCSC shop and JLC assembly library), all in stock:** `C7440` 38,828; `C280830` 1,920 (the lowest); `C1685` 43,000; `C15849` 708,300; `C14663` 4,000 at LCSC (millions at JLC); `C22775`, `C21189`, `C2099`, `C25804` plenty. DigiKey: PCF8563T/5,518 in stock; the exact NDK crystal is not listed there (Epson FC-135 7 pF or Seiko SC32S-7PF20PPM are the same size); Diodes Inc 1N4148W-7-F is out of stock there, MCC 1N4148W-TP is not.
- **Gotcha found:** a rule check right after `pcb_draw.js` sometimes reports two "No Connection" at the `VBK` via although the tracks end exactly on it; drawing again clears it. `conn_check.py` is the second opinion.

### v2 fix list, 2026-12-18
A review of the v2 circuit against the TI data sheets found two real faults and a list of smaller gaps. All of it is on the carrier except one capacitor on the nRF board. Designators and net names are unchanged.

**The two faults**
- **Battery booster output was set to 4.1 V, not 3.28 V.** The TPS61099 regulates its `FB` pin to 1.0 V (data sheet: 0.98 / 1.00 / 1.02 V), not 0.8 V. New values in the same five positions: `R_FB1` 470k, `R_FB2` 30k, `R_FB3` 0R, `R_FB4` 0R, `R_FB5` 220k. Output = 1.0 V × (1 + 500k / 220k) = 3.27 V.
- **`U5` / `U6` (LM66100) never blocked reverse current.** With `CE` on GND the switch is always on. `CE` (pin 3) of both now goes to `VAULT_3V3_PRE`, their shared output, as TI's data sheet asks for reverse-current blocking. AGENTS.md trap 2 said CE to GND until this date; trap 2 and invariant 6 are reworded in the same pull request (Roshan approved, 2026-12-18). What it means in use, from the data sheet's thresholds: a path turns on only when its input is 0.08 to 0.25 V above the shared output and turns off when the output is 0 to 0.08 V above its input. So with the booster at 3.27 V and the USB regulator at 3.30 V, whichever was on first keeps the load; plugging in USB does not take the load off the AAA. Worth a look on the bench (#6).

**Added on the carrier** (positions in mm, origin bottom-left)
- **OLED bus selector `JP_OI2C`**, 2×3 header at (26.4, 61.7), soldered by hand. Row 1 `K_I2C_SCL` | `KOLED_SCL` | `OLED_SCL2`, row 2 the same for SDA (pins 1/2 = I2C1 end, 3/4 = to the OLED socket, 5/6 = I2C2 end = PB13/PB14 on `J_U1R` pins 2/3). One shunt per row. `R_OI2C1` (38.4, 72.8) and `R_OI2C2` (38.4, 74.6), 4.7k to `KOLED_VCC`, pull up the I2C2 side only. The header is 7.6 mm below the OLED module, not next to `J_KOLED`: the only uncovered spots there are the strip that holds `J_LA_K` and the edge next to the booster's feedback string.
- `C_U13` 100 nF at (34.0, 68.25), 1.6 mm from `U13` pin 1. `C_U8IN` 1 µF at (69.5, 76.5), 1.9 mm from `U8` pin 1; `C_U7IN` 1 µF at (69.5, 83.4), 2.0 mm from `U7` pin 1. `C_U9` moved from (78.5, 65.5) to (67.45, 65.9), 1.7 mm from `U9` pin 6.
- `R_KIRPD` 100k gate pull-down for `Q2` at (50.6, 77.0), under the STM32 board, 3.2 mm from its `IR_TX` socket pin. **Not near `Q2`:** between `Q2`, the test pins and `U14` there is room for one more part with its name, and the hysteresis resistor got it. A pull-down works anywhere on the net.
- USB over-voltage option: `R_OVP1D` 68k at (6.9, 76.0) and 2-pin header `JP_OVP` at (4.5, 79.6). Open = 5.73 V as before, closed = 5.51 V (68k across the 5.1k `R_OVP1A`). 68k because 62k (`C23221`) is an Extended part; 62k would give 5.49 V.
- Hysteresis positions, not fitted: `R_KHYS` 1M at (37.85, 54.8), `U14` pin 1 to pin 3, and `R_DHYS` 1M at (40.7, 30.0), `U105` pin 1 to pin 3. `R_DHYS` is 2.1 mm from its comparator; `R_KHYS` is 5.5 to 6 mm from `U14`, between the IR test pins and `J_KIR` (next to `U14` its name had no room).
- microSD pull-ups: `R_SDD1` 47k at (82.5, 36.3) on DAT1, `R_SDD2` 47k at (73.1, 27.7) on DAT2, both to `SD_PU`; 2-pin header `JP_SDPU` at (54.0, 40.5) joins `SD_PU` to `DOCK_3V3`. The header is 34 mm from the card socket, in the row of Dock headers: the Dock screen covers the whole socket area, and the strip beside it is 0.3 mm too narrow. `R_SDD2` is 12.5 mm from the socket: any closer and it takes the only spot for the name of `R_SDCS_PU`.
- **nRF board:** `C4` on VBUS is now 4.7 µF 16 V X5R (`C19666`, CL10A475KO8NNNC), same footprint, copper untouched.

**Part numbers, checked live at JLC on 2026-12-18, all in stock.** Basic: `C23178` 470k, `C22984` 30k, `C22961` 220k, `C21189` 0R, `C23231` 68k, `C25819` 47k, `C23162` 4.7k, `C14663` 100 nF, `C15849` 1 µF, `C25803` 100k, `C19666` 4.7 µF, `C22935` 1M (not fitted). Extended, not fitted, so no fee: `C492401` 1×2 header, `C492420` 2×3 header. Extended parts fitted on the carrier: still 14.

**Second placement round for the labels.** After the first routing, 7 of 130 part names had no free spot (`label_place.py` keeps 0.3 mm between texts). Five new parts moved and the carrier was routed again: `JP_OI2C` up 0.7 mm, `R_OI2C1` up 0.2 mm, `R_KHYS` away from under `U14`, `R_KIRPD` away from `Q2`, `R_SDD2` 6 mm to the left. The caption `VAULT` moved up one line, the name of `C_U14` has a fixed spot (`"at"` in `mk_carrier_labels.py`). No name is hidden.

**Checks**
- `sch_check.js`: 0 differences on all six pages touched (key_power 102 pins, key_vault 128, key_moat 59, dock 126, sockets 35, nRF board 145).
- Carrier: 151 parts (was 137), 119 fitted (was 110), 32 not fitted. `place_check.py`: 0 clashes. Routed: 228 vias, 1350 tracks, **DRC 0, moat check clean**, 8 pours each on its own half.
- `spacing_check.py` carrier: the same 6 pairs as before this change, no new one (`J_KIR`–`Q2` 0.75 for 0.80; five test-pin pairs 0.46 for 0.50). Closest new parts: `R_KHYS` 0.84, `JP_OI2C` 0.93.
- `export_all.py`, 2026-12-18 17:54: ALL CHECKS PASSED. 742 of 742 pads on the right net, sockets 40 of 40 twice, BOMs list exactly the parts to fit (119, 9, 6, 3, 3).
- `make_pairs.sh`: DRC 0 and "SAME AS THE SINGLE BOARDS" for both joined boards; the joined chip board's BOM has the new `C4`.

**Script changes:** `sch_edit.js` swap now writes the spec's value when the library part's own value text differs; `spacing_check.py` knows the 2×3 header's body; `mk_carrier_labels.py` has the new captions and pin names on the back.

**Not changed:** the board name on the silk still reads `KND CARRIER v2  2026-12`. `U1` and the IR boards were only exported again.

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
- A footprint's own print (outline, header box) cannot be removed for one board: every `.epcb2` carries a copy of the footprint, but the copies of all boards share one id, the editor keeps a single one in memory and writes it back over a file edited on disk. Put a header on the other layer if its box is in the way (through holes, same copper), or plan the room.
- Right after `pcb_draw.js` the rule check sometimes reports "No Connection" on two tracks that end exactly on a via; running `pcb_draw.js` again clears it. `conn_check.py` gives a second opinion from the copper dump.
- `check_jlcpcb_dfm.py` only reads KiCad files; these boards rely on the DRC with JLC's published limits. The stock check works on the exported BOMs once they are converted from UTF-16.
- The schematic pages are electrically right (checked pin by pin) but not pretty: labels overlap, some parts sit over the title block and `J_KIR` is outside the frame.
- Don't switch the active document (open a schematic page, create pages) while an autoroute job runs: the job handle disappears. Source-API schematic writes are fine meanwhile.
- netlist doc §A1 lists ETA7014 pins as IN 5 / VCC 6 / GND 4; the KiCad netlist and the LCSC symbol agree on GND 6 / VCC 5 / IN 4 (+pin 5 tied to IN). The carrier follows the KiCad netlist.
- The carrier's label spec is too long for the Windows command line (32 KB) once quotes are escaped. Pass it without spaces: `--args "$(py -3.12 -I -c "import json;print(json.dumps(json.load(open('spec/carrier_draw.json',encoding='utf8')),separators=(',',':')))" | tr -d '\r')"`.
- `label_place.py` fills spots one name at a time, so it can report names without a spot although a solution exists. The carrier's Key half around `U14` has no slack left: a new part there needs its own name spot planned first. Try moves offline: shift the part's box and pads in the two dumps, run `mk_carrier_labels.py` and `label_place.py` on them, and only then place and route.

## Next
1. Roshan looks at the v2 pictures (`exports/*/..._preview*.png`) and says what to change. Open questions for Roshan: does JLC fit the nRF module or not (#5), and which Key LED wins (after testing, #7).
   From the fix list of 18 Dec: on the bench, check which supply carries the vault when AAA and USB are both present (see the LM66100 note in the log), and the booster output (3.27 V expected).
2. Print and try the three-sided frame for the IR boards (drawn 2026-12-17, `mechanical/printed/`); rebuild the carrier mock-up and header jig in `mechanical/printed/` (needs OpenSCAD).
3. Before ordering: run `export_all.py` again if anything changed, check stock again, open each board once in the JLC EDA 3D view, choose black mask, and look at JLC's own part-placement preview (polarity of `D1`/`LED_*`, pin 1 of every IC).
