# Final Key housing + PCB envelope, draft v0.1 (#12, #14)

Status: **draft for review, 2026-12-12.** Nothing ordered. Goal: have the titanium frame, the nylon parts and the clear window in hand during the ~14-day China window, so the final Key PCB can be fitted the day it arrives.

Files:

| What | Where |
| :--- | :--- |
| Parametric CAD (CadQuery, every number in one `P` dict) | [`mechanical/key_housing/key_housing.py`](../mechanical/key_housing/key_housing.py) |
| Per-part STEP + STL, assembly STEP, check report | `mechanical/key_housing/out/` |
| Interactive 3D viewer (one HTML file: views, explode, section, hide parts) | `mechanical/key_housing/out/key_housing_viewer.html` |
| Rendered views | `mechanical/key_housing/preview/` |
| Final Key PCB mechanical draft (outline + fixed parts, not routed) | [`hardware/key_pcb_final/`](../hardware/key_pcb_final/) |
| Rebuild everything | `mechanical/key_housing/build_all.sh` |

## 1. Decisions (Roshan, 2026-12-12)

1. Outer shell: **SLM titanium TC4 (Ti6Al4V)** from JLC3DP.
2. Antenna: **plastic top cap with the keyring bail.** The titanium stops 8.2 mm below the nRF52840 antenna keep-out.
3. Display: **off-the-shelf 0.96" 4-pin I2C OLED module** (the ones already bought), not bare glass. This is what makes the Key wider than Rev 0.3's 22.5 mm board.

## 2. The concept

![front](../mechanical/key_housing/preview/front.png)

| Part | Process / material | Qty | Notes |
| :--- | :--- | ---: | :--- |
| `frame` | SLM Ti TC4, bead-blasted | 1 | Front bezel + two side walls + bottom (IR) wall. Open at the back and the top. 1.8 mm walls. Lens pocket, USB-C port, 3 button slots, 2 IR windows, 4 M2 screw ears. |
| `sled` | MJF PA12 (black) | 1 | Holds the PCB on 8 rest pads, AAA bay + contact slots, battery wire holes, the **heel** (bottom end under the battery), floor plate that runs on under the antenna. |
| `cap` | MJF PA12 (black) | 1 | Antenna end + keyring slot (4 x 6 mm). Slides down over the top of the PCB, 2 M2 screws from the back into the sled. Light hole for the Comms LED. |
| `door` | MJF PA12 (black) | 1 | Pebble-shaped back over the AAA. Two tabs hook into the cap, a bump clicks into the heel. |
| `lens` | Clear SLA resin (or CNC PMMA) | 1 | 27.0 x 35.5 x 1.2 mm flat window, glued into the Ti pocket 0.3 mm below the bezel. Smoke tint + black mask printed on the inside, leaving the OLED area and the Vault LED clear. |
| `ir_window_tx/rx` | Clear SLA resin | 2 | 5.7 x 2.7 x 1.0 mm plugs glued into the Ti bottom wall. The titanium between them is the optical divider (15.00 mm pitch). **Never black pigment in these.** |
| `button_cap_1..3` | SLA black resin | 3 | Flanged plungers, flange trapped between PCB edge and the Ti wall. |
| Hardware | | | 4x M2 x 4 (sled to Ti), 2x M2 x 10 self-tapping (cap to sled), AAA spring + button contacts (0.6 mm sheet, 8 mm wide; e.g. Keystone 5204/5226, to confirm), 0.3 mm foam, Kapton, VHB or UV glue for lens and IR windows. |

**Envelope: 32.2 x 69.3 x 23.3 mm** (buttons stick out 0.5 mm). Thickness at the side edges is 14.7 mm; the full 23.3 mm is only over the battery (pebble back). Estimated weight about 48 g with an AAA (Ti frame ~14 g, nylon ~16 g, AAA ~11.5 g, PCB + OLED ~6 g).

Z stack at the OLED (front to back): bezel 0.3 recess, lens 1.2, air 0.2, OLED glass 1.5, module PCB 1.0, 1.5 mm pin stand-off (module parts + Kapton), Key PCB 1.0, B.Cu parts 2.05, gap 0.35, sled floor 1.5, AAA 10.5, door 1.5.

Assembly order: PCB + OLED module onto the sled (8 rest pads) -> sled drops into the frame from the back, 4 M2 screws into the Ti ears (the front ribs clamp the PCB) -> cap slides down over the antenna end, 2 screws -> battery -> door (tabs into the cap, click into the heel).

## 3. What the design deliberately does

- **Antenna:** no metal within 8.2 mm of the MDBT50Q antenna (AGENTS.md asks 5-8 mm). The AAA's + contact is 6.0 mm below it (it used to sit right behind it); the battery is pushed down into the heel for this.
- **Heel:** the battery end sticks out 5.5 mm below the titanium IR face. The IR windows stay right at the PCB edge (shortest optical path), and the heel keys the Key into the Dock cradle one way round. The Dock cradle (#15) gets a matching step.
- **Hall interlock:** titanium is non-magnetic, so the Dock magnets still reach U13.
- **USB-C:** the cable overmold needs the receptacle mouth close to the outside. The port has a 12.8 x 7.2 x 1.0 mm outside recess, so the plug's overmold stops 1.0 mm from the mouth.
- **Everything else is CAD-checked:** 0 overlaps between any two parts and between parts and the PCB, OLED module, MDBT50Q, USB-C, switches, IR parts and AAA (`out/report.json`); all meshes watertight (`out/mesh_check.json`).

## 4. The final Key PCB this needs (#12)

![pcb](../hardware/key_pcb_final/key_final_draft_preview.png)

`hardware/key_pcb_final/key_final_draft.kicad_pcb` is generated from the same parameters, so board and housing can't drift apart. Fixed placements are in [`placement_v0_1.md`](../hardware/key_pcb_final/placement_v0_1.md). Changes from Rev 0.3:

- **26.6 x 52.0 mm** (was 22.5). The OLED module (27.8 mm) sets the inside width anyway; the wider board puts the switches and USB-C at the walls and gives #12 more routing room.
- **Four notches** (2.8 x 4.0 / 4.5 mm) for the Ti screw ears, two at the IR end corners and two just below the frame top line.
- OLED: **4 PTH wire pads** (GND, VCC, SCL, SDA, 2.54 mm) at the -X edge under the module; the module's own holes overhang the board, so 30 AWG wires join them. Zero SMT parts stay on F.Cu.
- **PAD_BATT+** moved south of the moat (vault side), **PAD_BATT-** next to U13. Both line up with wire holes in the sled.
- **Status LEDs** become reverse-mount parts shining through a PCB hole: LED1 (Vault) below the OLED behind the lens, LED2 (Comms) north of the moat under a light hole in the cap. Part to pick in #12.
- **8 sled rest pads** (2 x 2 mm, no B.Cu parts) are B.Cu keep-out zones in the board file. B.Cu height limit 2.05 mm everywhere except the USB-C cut-out.
- Snap-off SWD tabs kept on the -X edge, Comms tab bridge moved up (Y 5-10) to clear the notch.
- Unchanged: antenna end, moat band (KiCad Y 15.5-18.5), IR pitch 15.00 mm, USB-C and switch Y positions, U13.

The remaining electronics get placed and routed in #12 from the Rev A netlist, after bring-up.

## 5. What depends on Rev A bring-up (#6, #7)

| Item | Why | Housing parameter |
| :--- | :--- | :--- |
| IR gap and window thickness | #7 picks the working gap through the coupons. The Ti bottom wall puts the window 1.8 mm in front of the LEDs. | `ir_face_y`, `ir_cb_d`, window material |
| BLE range with the Ti frame | Needs a real range test with the frame on (#16). If it is short, the metal stop line can move further down. | `frame_y_top` |
| OLED module size and glass offset | Measured from one module (common size 27.3 x 27.8 mm, glass about 3.3 mm off centre away from the pins). **Please measure yours with calipers** before anything is ordered. | `mod_x`, `mod_y`, `glass_off_x`, `pin_x` |
| Need for an OLED power gate | Issue #12 adds one if the module draws > 3-5 µA asleep. No housing impact. | none |
| Button feel | EVQP7C travel through the caps. | `btn_slot`, cap sizes |

## 6. Manufacturing notes and risks

- **SLM tolerance is ±0.3 mm (holes ±0.5).** The lens pocket, button slots, USB-C hole and IR counterbores will need a file or a small reamer. Order a spare frame.
- **Thin spots below the 1.5 mm SLM rule:** the USB-C port wall after the recess (0.8 mm) and the IR window counterbores (0.8 mm). These are small local areas; JLC3DP's review may flag them. Fallback: order the port and IR windows without the recess and machine them after.
- **M2 threads in titanium:** the ears have 1.6 mm pilots; hand-tap M2 with cutting oil, or glue an M2 nut on the front side of each ear.
- The cap is mostly solid (8.5 cm³); MJF pricing is by volume, so it could be hollowed later.
- Clear SLA lenses need polishing for a clean display; a CNC-cut PMMA lens (JLCCNC) is the clearer alternative and passes 940 nm too.
- **Fit-check first:** print every part in PETG at home (the STLs print as-is at 0.4 mm), fit a Rev A-sized cardboard/PETG dummy PCB, then order. Ordering one MJF set + one SLA lens set alongside the first Ti frame costs little and gives spares.

## 7. Suggested order plan

1. Measure an OLED module, update `P`, rebuild (`build_all.sh`).
2. PETG fit print at home of all parts (this week).
3. Order with the Rev A / modular PCB order (~7 days before China, ship to the Harbin address): 2x Ti frame (SLM TC4), 2x sled/cap/door (MJF PA12 black), 2x lens + 4x IR window (clear SLA, polished), 6x button caps (black SLA).
4. Final Key PCB (#12): place + route after Rev A bring-up, order from China with express shipping, fit into the housing.
