# Final Key board in JLC EDA: progress (#12)

Project on UwU: `C:/Users/spinn/Documents/LCEDA-Pro/projects/KND key_final` (copy in `project/`, pictures and netlist in `../exports/`).
Drawn natively in `lceda-pro` 4.1.128, no KiCad import. Generic scripts are shared with `../../dev_board_mod/jlceda/`.

## State, 2026-12-22

Power and USB sections only.

| Step | Result |
| :-- | :-- |
| Schematic `key_power`, `key_usb` | Drawn: 39 fitted parts, 2 battery wire pads, 5 test pads |
| Netlist against `spec/key_*.json` | 126 connected pins, 0 mismatches. Changing one net in the spec on purpose is reported |
| Board outline | The v0.2 draft outline, with its snap-off tabs. Mouse bites not drawn yet |
| Placement | All 46 placed on the back. `place.py` finds no clashes with the sled rests, switches, OLED wires, LED1, U13, IR parts, radio, or 10 x 10 mm kept for the MCU |
| JLC EDA rule check (JLC 4-layer limits) | 124 "not connected yet", nothing else |
| Routing, planes, Vault, Comms, IR, OLED power switch | Not started |

After closing and reopening the project, the netlist and all 138 pad positions were checked again and match.

## Where the circuit comes from

`gen_spec.py` reads the ordered v2 carrier's specs and writes the two pages, so the corrected boost divider (3.27 V, 1.0 V reference)
and `CE` on `VOUT` come along. It stops if a carrier part is neither used, dropped nor left for a later section. Differences from the carrier:

- Bench jumpers and their 0R parts are gone (`JP_VAULT`, `JP_COMMS`, `JP_OVP`, `R_FB3`, `R_FB4`). OVP is fixed at 5.73 V.
- Small resistors and 100 nF caps are 0402. `R_FB2` (30k) stays 0603, because the 0402 one is an Extended part.
- `C_OVP1` is a 50 V part (`C307331`). It sits on raw VBUS; the older Key BOM had the 16 V `C1525` there.
- The AAA plug is replaced by two solder pads for wires.

## Open points

1. **USB-C sits 0.35 mm nearer the antenna end than the housing draft** (board y 11.35 instead of 11.00). At 11.00 a shell pad of the real connector is
   0.07 mm from the corner notch, and JLC EDA reports a spacing error there. The draft used a simplified connector outline. **Decided 2026-12-22 (Roshan): the housing moves with it.** CAD not rebuilt yet, see `docs/key_housing_draft.md` section 4.
2. **No reverse-battery protection.** A reversed AAA puts about -1.5 V on `TPS61099` `VIN`, which allows -0.3 V. **Decided 2026-12-22 (Roshan): a recessed + contact in the housing.** No part on the board.
3. The OVP trip point waits for the bench (`R_OVP1A` 5.1k gives 5.73 V; 4.7k `C25900` would give 5.48 V, same footprint).
4. Whether the AAA still feeds the Vault with USB plugged in waits for the bench measurement.
5. Battery wire pads are 3.0 x 3.5 mm (draft: 3.0 x 2.5). They use the library part `BTC-3531-BN01` only for its pad; it is marked not for the BOM. Its solder paste opening is still there and should be closed before ordering.
6. Test pads are 0.5 mm.

## Clock chip: RX8900CE:UB3 only (Roshan, 2026-12-22)

Not drawn yet; it belongs to the Vault section. `C46042255`, 3.2 x 2.5 x 1.0 mm, I2C `0x32`, no second position for the RV-3028. Figures from Epson's application manual ETM45E-11.

- **Sleep current:** 0.70 uA typical, 1.40 uA maximum at 3 V with temperature compensation every 2 s and `FOE` at GND. The RV-3028 was 0.045 uA.
- **Battery change:** the clock runs down to 1.6 V, so `C_VB1..4` (4 x 22 uF) hold it for about 3 minutes at best and about 1 minute at worst (calculated from 3.0 V, not measured). The 65 minute target was for the RV-3028. After that the Key shows `NO CLOCK` / `DOCK FIRST` for 2FA codes until it is docked. Changing the battery with USB plugged in avoids it.
- **Proposed, waits for Roshan:** one Seiko `CPH3225A` (11 mF, 3.3 V, 3.2 x 2.5 x 0.9 mm, polarised) instead of the four 22 uF caps. About 3 to 6 hours by the same sum, before its own leakage, which SII's page does not state. DigiKey 131,838 at $2.62 (2026-12-22); no match in JLC's parts search, so it would be supplied or soldered by hand.
- **Wiring:** same as the RX8900 adapter board. Schottky diode from `VAULT_3V3` to a net `VDD_RTC`; `VDD` (2), `VBAT` (3), the backup capacitor and 100 nF all on `VDD_RTC`. Without the diode the backup can drain into the dead 3.3 V rail for up to 1 s. No series resistor before the CPH3225A: its own 160 ohm would then make `VDD` rise too slowly at first power-up.
- **Register 18h:** `0x08` on the Key (a per-board setting in the shared driver). With `VDD` and `VBAT` tied, Epson's example 1 needs `VDETOFF = 1` and ignores `SWOFF`. (Epson's example 4, capacitor on `VBAT` alone, would need `SWOFF = 0`.)
- **Pins:** 1 `FOE` GND, 2 `VDD`, 3 `VBAT`, 4 `FOUT` open, 5 `SCL`, 6 and 8 open, 7 `SDA`, 9 GND, 10 `/INT`.
- **Before drawing:** check the 3.3 V limit of the CPH3225A against the highest `VAULT_3V3`, and the first power-up slope (`VDD` 1 to 10 ms/V).
- **`/INT`:** proposed to go to `PC13` with a pull-up, as the firmware's alarm wake expects (that switch is still off).

Stock 2026-12-22: 2,353 at JLC, 2,316 at LCSC, $3.76. DigiKey 56 (the Dock thread's figure).

## Stock, 2026-12-22

`bom_power_usb.csv`: 39 parts, 23 lines, about 3.35 USD per board, 7 Extended lines. Every line is in stock at JLC and LCSC; the lowest is `TS3USB221ERSER` (6,018).
DigiKey blocked the check, so its figures are undated search results: `ETA7014S2G` was not found there, `TYPE-C-31-M-12` is not carried, and the exact `SRV05-4-P-T7` was not found (other makers' SRV05-4 are).
The inductor, `BSS138`, resistors and capacitors were not looked up at DigiKey. Re-check before any order.

## Tool notes

- Writing a custom symbol or footprint through the API does not work here (`updateDocumentSource` throws or returns false; `copy` into the project fails). Stock library parts are used for bare pads. `sch_build.js` takes them as `{"dev": "<library uuid>"}`.
- A back-side part is flipped top to bottom, then turned counter-clockwise by its rotation.
- `getNetlistFile` returns the whole schematic, not one page. `getPngFile` returns a zip with one PNG per page.

## Files

`gen_spec.py` pages from the carrier · `place.py` placement, offline check and `placement.png` · `place_verify.py` editor against model (needs a `geo.js` dump) ·
`pcb_outline_poly.js` outline · `spec/footprints.json` pad data of the placed parts · `spec/later_parts.json` pad data of parts still to come · `sync_to_repo.sh`
