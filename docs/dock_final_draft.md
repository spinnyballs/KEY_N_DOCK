# Final Dock: boards, case and cradle, draft v0.1 (#13, #15)

Status: **draft for review, 2026-12-22.** Nothing ordered. Both boards are drawn and routed in JLC EDA since 2026-12-22 (rule check 0 errors) and wait for Roshan's review. Roshan chose the D-pad and the chip on 2026-12-22 (section 1).

| What | Where |
| :--- | :--- |
| Circuit of both boards (one Python source, checks included) | [`hardware/dock_pcb_final/make_spec.py`](../hardware/dock_pcb_final/make_spec.py) → `spec/dock_main.json`, `spec/dock_ui.json` |
| Parts list with LCSC and DigiKey stock | [`hardware/dock_pcb_final/bom_dock_final.csv`](../hardware/dock_pcb_final/bom_dock_final.csv) |
| Boards as drawn: pictures, Gerber, BOM, CPL, JLC EDA project | [`hardware/dock_pcb_final/exports/`](../hardware/dock_pcb_final/exports/), log in [`jlceda/PROGRESS.md`](../hardware/dock_pcb_final/jlceda/PROGRESS.md) |
| Fixed positions of holes, plugs and IR parts (written by the case model) | [`hardware/dock_pcb_final/placement.json`](../hardware/dock_pcb_final/placement.json) |
| Case and cradle (CadQuery, every number in one `P` dict) | [`mechanical/dock_housing/dock_housing.py`](../mechanical/dock_housing/dock_housing.py) |
| STEP, STL, check reports, 3D viewer | `mechanical/dock_housing/out/` |
| Rebuild the case | `mechanical/dock_housing/build_all.sh` |

## 1. Decided by Roshan (2026-12-22)

1. **Flat D-pad over five tiny buttons** instead of a joystick: a printed cross over four `TS-1187A` and a separate middle button over a fifth. The parts never run out (350,180 in stock, $0.02 each); the feel depends on the print.
2. **Chip: `RP2354A`** (RP2350 with 2 MB flash inside) instead of the RP2040. It can refuse firmware that isn't signed, which closes the reflash hole in [security](security/). The dev carrier keeps its RP2040 Pico. Still to do: port the Dock firmware (new board header and `PICO_PLATFORM`; a Pico 2 fits the carrier's Pico socket for testing) and set up signing.

3. **Clock: room for two chips, one is fitted.** `RX8900CE` (`U104`) and `RV-3028-C7` (`U107`) each get their own position, so the choice can wait until one is bought.

## 2. Two boards

![pulled apart](../mechanical/dock_housing/preview/apart.png)

The IR parts have to look straight up at the Key and the screen has to face the user, so one flat board can't hold both.

- **Main board**, 62.0 × 40.0 mm, 4 layers, black, lies flat: chip, power, IR link, microSD (right edge), USB-C (back edge), clock. The coin cell holder is on its bottom side and is soldered by hand.
- **Front board**, 62.0 × 28.6 mm, 2 layers, black, behind the sloped front: 0.96" OLED module on its own four pins, five buttons, status LED.
- **Cable:** 12-way 0.5 mm flat cable, 100 mm, contacts on the **same side** at both ends (`C5151956`, 1,450 in stock, or Würth `687612100002` at DigiKey, 3,988), `FH12-12S-0.5SH(55)` on both boards. It makes one loop beside the Key's pocket, long enough to plug in with the main board outside the case. The order is `GND 3V3 SDA SCL UP DN LT RT OK LED 3V3 GND` on the main board and backwards on the front board, because the loop turns the cable over. The other kind of cable ("reverse") would not work, but it never puts 3.3 V on ground.
- **By hand:** the cable plug on the back of the front board and the coin cell holder under the main board. Everything else is on one side of each board.

### As drawn

![main board, top](../hardware/dock_pcb_final/exports/dock_main_top.png)
![front board, front](../hardware/dock_pcb_final/exports/dock_ui_top.png)

- Rule check 0 errors on both. Every connection was also read back from the Gerber files alone: 48 nets on the main board and 16 on the front board are joined and none touch.
- Both clock positions fit, 2.8 mm apart. The IR parts sit exactly 15.00 mm apart, and layer 2 is one unbroken ground plane.
- The microSD socket sits 0.79 mm further in than first planned, because its solder pads would have hung over the edge. The case follows.

## 3. Circuit

Same blocks as the Dock half of the dev board, with these differences:

| Block | Final Dock | Why |
| :--- | :--- | :--- |
| Chip | `RP2354A`, its own switching regulator with the Raspberry Pi inductor and layout, 12 MHz crystal, BOOTSEL button inside the case, SWD holes | See section 1 |
| Clock | Fit one of `U104` `RX8900CE:UB3` (±5 ppm, in the parts list) or `U107` `RV-3028-C7` (±1 ppm). Each has its own 100 nF; both share the I2C bus (`0x32` / `0x52`), the interrupt line and the battery path from the CR2032 through 1 kΩ and a `1N4148W` | The RV-3028 is out of stock at both shops, so the choice waits until one is bought. The Dock's clock sets the Key's clock for 2FA codes: ±20 ppm (PCF8563) can drift about 52 s a month, ±5 ppm about 13 s, ±1 ppm about 3 s. The RX8900 charges its battery pin, so the diode must stay: a CR2032 must not be charged. The RX8900 gets its supply only through two diodes (3.3 V or coin cell), because on the bare rail it could lose the time when USB is unplugged. The RV-3028 works behind the same diode (it runs down to 1.1 V, and its charger is off by default). The RX8900 needs a new driver in `firmware/shared` (today: RV-3028 and PCF8563) |
| Buttons | D-pad on GP18 to GP22 (up, down, left, right, press), each with 1 kΩ and 100 nF; `RESTORE` and `USB_MSC` buttons are gone | Roshan's decision; menus do both jobs. All five pins are free on the dev carrier's Pico header |
| IR driver | 10 kΩ from the gate of `Q102` to ground | LED stays off while the chip is in reset |
| IR values | `R_DIR`, `R_DLD`, `R_DTH1/2` as on the dev board | Final values come from the IR bench tests |

Power path and ESD are unchanged: USB-C, then `ETA7014S2G`, then `DOCK_5V` with `SRV05-4` and `AP2112K`.

Checked: the RP2354A drops into the RP2350A reference design with the flash chip left off, BOOTSEL stays on `QSPI_SS` (Raspberry Pi hardware design guide); the RX8900 answers at `0x32` (Linux device tree binding). The flash supply pin `QSPI_IOVDD` is on 3.3 V as in that design; the datasheet's own limits were not looked up.

## 4. Parts and stock (checked 2026-12-22)

About US$12.00 of parts per Dock at LCSC, without the screen, cable and coin cell. Full list in the CSV. Every part is in stock at LCSC. The ones to watch:

| Part | LCSC | DigiKey | Note |
| :--- | ---: | :--- | :--- |
| `RX8900CE:UB3` clock | 2,316, $3.82 | **56**, NZ$11.41 | Dearest chip on the board |
| `TS-1187A-B-A-B` buttons (6) | 350,180, $0.02 | no exact twin | C&K `PTS526SM15SMTR2 LFS` (241,852, CA$0.26) has the same size, height and force; compare the pads before using it |
| `ETA7014S2G` USB protection | 23,370, $0.14 | **not carried** | LCSC only |
| `VEMT2020X01` IR receiver | 785, $0.42 | 41,733 | Lowest LCSC stock |
| `TYPE-C-31-M-12`, `CR2032-BS-6` | plenty | not carried | DigiKey has other makes with a different footprint |
| 4.7 µF 16 V 0603 (`C19666`) | 21,200, $0.01 | **0** of the two usual ones | More due at DigiKey on 12 January 2027 (Murata) and 24 May 2027 (Samsung) |

Not looked up at DigiKey: the other resistors and capacitors (common values from many makers). **Order the parts before the boards.**

## 5. Case and cradle

![with the Key](../mechanical/dock_housing/preview/with_key.png)

68 × 62.5 × 48 mm, five printed parts (black MJF nylon): shell, bottom plate, coin cell door, D-pad cross, middle button. The Key stands upright, facing the user, and the front follows the render: sloped at 40°, screen in the middle, back higher than the front.

- **Pocket** cut from the Key housing model itself plus 0.5 mm all round. If the Key's shape changes, rebuild and the pocket follows.
- **The sides dip** below the Key's lowest button. A straight wedge like the render would cover two of the three buttons, and the PIN and the 24 words are typed on the Key while it is docked.
- **IR:** 15.00 mm pitch, 3.0 mm between the Key's bottom face and the IR parts (`ir_gap`, final value from the bench). Each part has its own tube, 0.4 mm above the board, with room for a Ø9 × 1 mm clear window.
- **Magnets:** two N52 Ø5 × 2 mm, one in front of and one behind the IR line, **opposite poles up**. The Key's Hall chip only feels the field from front to back, so a single flat magnet right under it would give it nothing. Calculated: 36 mT seated, 5 mT with the Key lifted 5 mm; the chip switches at a few mT.
- **D-pad:** the cross rests on four buttons and tilts, the middle button moves on its own. Both have a rim behind the panel, so they can't fall out; they go in from behind, before the front board. The cross stands 1.2 mm proud of the front.
- **microSD** on the right: a slot in a finger dip, with a 7.5 mm round hole so a fingertip can push the card in to release it (the hole is narrower than the card, so the card can't slip past the socket), **USB-C** at the back, **coin cell door** in the bottom, two stick-on steel weights, four Ø8 feet.
- **Screws:** 4 × M2 × 16 from below hold bottom plate, main board and shell together; 4 × M2 × 5 for the front board; 1 × M2 × 5 for the cell door.
- **Assembly:** D-pad and middle button into the shell, front board behind them (cable already in its plug, straight up from below, then 4 screws), the cable into the main board, main board, bottom plate.

What the model checks (`out/report.json`, `out/mesh_check.json`): no part touches another, a board, the coin cell or the Key; the Key lifts straight out; both light paths are open; an 11 mm fingertip reaches all three Key buttons; the Key's screen starts above the front lip; the front board fits in through the bottom; a screwdriver reaches its four screws; each arm of the D-pad can be pressed without touching the case or the middle button, and neither part can fall out; all five parts are closed solids.

## 6. Not known yet

- IR gap, window tint and whether the printed nylon blocks 940 nm light: bench (#7).
- How the D-pad feels: print the shell front, the cross and the middle button first.
- Real sizes to measure before printing: your OLED module (glass and pin positions), the microSD card's end position in the Molex socket, the height of the coin cell holder.
- `check_jlc3dp_dfm.py` from the skill box has not been run on these STLs. Thinnest walls: 0.6 mm above the magnets (on purpose), 1.0 mm at the finger dip, 0.9 to 1.0 mm at the cable plug recess and the window edge.
- Both boards are drawn and routed; what differs from this draft and what is open before an order: [`hardware/dock_pcb_final/jlceda/PROGRESS.md`](../hardware/dock_pcb_final/jlceda/PROGRESS.md).
