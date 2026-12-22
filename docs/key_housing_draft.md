# Final Key housing + PCB envelope, draft v0.2 (#12, #14)

Status: **draft for review, 2026-12-12.** Nothing ordered. Goal: have the titanium parts, the nylon parts and the glass in hand during the ~14-day China window, so the final Key PCB can be fitted the day it arrives.

v0.2 follows Roshan's render: a pill-shaped fob, titanium side rails, a full-height black glass front, three buttons on the right rail and a metal keyring loop on top.

Files:

| What | Where |
| :--- | :--- |
| Parametric CAD (CadQuery, every number in one `P` dict) | [`mechanical/key_housing/key_housing.py`](../mechanical/key_housing/key_housing.py) |
| Per-part STEP + STL, assembly STEP, check reports | `mechanical/key_housing/out/` |
| Interactive 3D viewer (one HTML file: views, explode, section, hide parts) | `mechanical/key_housing/out/key_housing_viewer.html` |
| Rendered views | `mechanical/key_housing/preview/` |
| Final Key PCB mechanical draft (outline + fixed parts, not routed) | [`hardware/key_pcb_final/`](../hardware/key_pcb_final/) |
| Rebuild everything | `mechanical/key_housing/build_all.sh` |

## 1. Decisions (Roshan, 2026-12-12)

1. Outer shell: **SLM titanium TC4 (Ti6Al4V)** from JLC3DP.
2. Antenna: **the antenna end is plastic** (nylon cap). The titanium rails stop 8.0 mm below the nRF52840 antenna keep-out.
3. Keyring: **a metal loop is fine as long as the antenna area itself is plastic.** The Ti loop sits in a channel on top of the nylon cap.
4. Display: **off-the-shelf 0.96" 4-pin I2C OLED module** (the ones already bought), not bare glass.
5. Look: **follow the render** (pill outline, Ti rails, full-height black glass).

## 2. The concept

![front](../mechanical/key_housing/preview/front.png)

| Part | Process / material | Qty | Notes |
| :--- | :--- | ---: | :--- |
| `frame` | SLM Ti TC4, bead-blasted or polished | 1 | Side rails + bottom (IR) wall + a thin lip round the glass. Open at the back and the top. 1.8 mm walls, rails rounded into the glass (r 3) and the back (r 4). USB-C port, 3 button slots, 2 IR windows, 4 M2 screw ears. |
| `bail` | SLM Ti TC4 | 1 | Keyring loop, 22 x 11.5 mm, 3 x 3.5 mm section. Its lower bar is bonded (epoxy) into a channel in the top of the cap. |
| `sled` | MJF PA12 (black) | 1 | Holds the PCB on 8 rest pads; AAA bay, contact slots, battery wire holes, the bottom end block under the battery; floor plate runs on under the antenna. |
| `cap` | MJF PA12, Ti-grey **non-metallic** paint | 1 | Antenna end. Slides down under the glass over the top of the PCB, 2 M2 screws from the back into the sled. Light hole for the Comms LED. |
| `door` | MJF PA12 (black) | 1 | Pebble-shaped back over the AAA. Two tabs hook into the cap, a bump clicks into the sled. |
| `lens` | Clear SLA resin (or CNC PMMA) | 1 | The full-height front glass: pill shape 26.6 x 60.3 x 1.2 mm, 0.3 mm below the rails. Bonded to the titanium lip and ledges; its top part rests on the cap. Smoke tint + black mask printed on the inside, leaving the OLED area and both status LEDs clear. |
| `ir_window_tx/rx` | Clear SLA resin | 2 | 5.7 x 2.7 x 1.0 mm plugs glued into the Ti bottom wall. The titanium between them is the optical divider (15.00 mm pitch). **Never black pigment in these.** |
| `button_cap_1..3` | SLA black resin | 3 | Flanged plungers, flange trapped between the PCB edge and the rail. |
| Hardware | | | 4x M2 x 4 (sled to Ti), 2x M2 x 10 self-tapping (cap to sled), AAA spring + button contacts (0.6 mm sheet, 8 mm wide; e.g. Keystone 5204/5226, to confirm), 0.3 mm foam, Kapton, VHB or UV glue for the glass and IR windows, structural epoxy for the loop. |

**Envelope: 32.6 x 66.3 x 23.3 mm body, 74.8 mm long with the loop.** The rails are 14.7 mm deep; the full 23.3 mm is only over the battery (pebble back). Estimated weight about 50 g with an AAA (titanium ~15 g, nylon ~14 g, glass ~2 g, AAA ~11.5 g, PCB + OLED ~6.5 g).

Z stack at the OLED (front to back): 0.3 recess, glass 1.2, air 0.2, OLED glass 1.5, module PCB 1.0, 1.5 mm pin stand-off (module parts + Kapton), Key PCB 1.0, B.Cu parts 2.05, gap 0.35, sled floor 1.5, AAA 10.5, door 1.5.

Assembly order: glass bonded into the frame -> PCB + OLED module onto the sled -> sled drops into the frame from the back, 4 M2 screws into the Ti ears (front ribs clamp the PCB) -> cap slides down under the glass over the antenna end, 2 screws -> loop bonded into the cap channel -> battery -> door.

## 3. Antenna and the metal loop

- **Titanium rails: 8.0 mm** from the MDBT50Q antenna keep-out (AGENTS.md asks 5-8 mm).
- **AAA + contact: 5.2 mm** below it. The PCB grew to 57 mm so the antenna moves up instead of the battery sticking out of the bottom (v0.1 had a 5.5 mm heel there; it's gone).
- **Ti keyring loop: 4.5 mm above the board's top edge**, right over the antenna. Expect some detuning and a few dB less range in that direction. The keys and keyring on it will sit in the same place whatever the loop is made of, so the loop adds little on top of them. The range test with the frame and a full keyring (#16) decides; fallbacks are a nylon loop in the same Ti-grey paint, or raising the loop (`bail_y0`), which makes the Key longer.
- The cap paint must be **non-metallic** (no aluminium-flake "metallic" paints over the antenna).
- Titanium is non-magnetic, so the Dock magnets still reach the Hall sensor U13.

## 4. The final Key PCB this needs (#12)

![pcb](../hardware/key_pcb_final/key_final_draft_preview.png)

`hardware/key_pcb_final/key_final_draft.kicad_pcb` is generated from the same parameters, so board and housing can't drift apart. Fixed placements are in [`placement_v0_2.md`](../hardware/key_pcb_final/placement_v0_2.md). Changes from Rev 0.3:

- **26.6 x 57.0 mm** (was 22.5 x 52). The OLED module (27.8 mm) sets the inside width; the extra 5 mm of length moves the antenna away from the battery. Antenna-end corners rounded (r 8) to fit the pill outline.
- **Four notches** for the Ti screw ears: two at the IR end corners, two just below the titanium's top edge.
- OLED: **4 PTH wire pads** (GND, VCC, SCL, SDA, 2.54 mm) at the -X edge under the module; the module's own holes overhang the board, so 30 AWG wires join them. Zero SMT parts stay on F.Cu.
- **PAD_BATT+** moved south of the moat (vault side), **PAD_BATT-** next to U13. Both line up with wire holes in the sled.
- **Status LEDs** become reverse-mount parts shining through a PCB hole: LED1 (Vault) below the OLED, LED2 (Comms) north of the moat under a light hole in the cap. Both show through the glass. Part to pick in #12.
- **USB-C** at Y 11 (KiCad Y 46) with its mouth 0.77 mm past the -X edge.
- **8 sled rest pads** (2 x 2 mm, no B.Cu parts) are B.Cu keep-out zones in the board file. B.Cu height limit 2.05 mm everywhere except the USB-C cut-out.
- Snap-off SWD tabs kept on the -X edge; the Comms tab bridge moved to KiCad Y 8.2-11.2 (3 mouse bites) to clear the rounded corner and the notch.
- Unchanged: the moat band (KiCad Y 15.5-18.5), IR pitch 15.00 mm, switch positions, U13.

The rest of the electronics gets placed and routed in #12 from the Rev A netlist, after bring-up. The vault side gained 5 mm of length.

### Changes for the next housing rebuild (Roshan, 2026-12-22)

Not in the CAD files yet; the STEP/STL files are still v0.2.

1. **USB-C moves 0.35 mm towards the antenna end:** `usb_y` 11.0 to 11.35 in `key_housing.py`. The frame opening, its recess and the sled cut-out follow from it. The real connector's shell pad was 0.07 mm from the corner notch at the old position; the JLC EDA board already uses the new one.
2. **Recessed + battery contact:** a plastic ring in front of the + contact in `make_sled()`. The battery's + tip must reach the contact through it, and the flat - end must not. Set the opening and depth from measured AAA cells of a few brands, and try it with a home print before ordering.

## 5. What depends on Rev A bring-up (#6, #7)

| Item | Why | Housing parameter |
| :--- | :--- | :--- |
| IR gap and window thickness | #7 picks the working gap through the coupons. The Ti bottom wall puts the window 1.8 mm in front of the LEDs. | `ir_face_y`, `ir_cb_d`, window material |
| BLE range with the Ti rails and loop | Range test with the frame, loop and a keyring on (#16). | `frame_y_top`, `bail_y0` |
| OLED module size and glass offset | Typical values used (27.3 x 27.8 mm, glass about 3.3 mm off centre away from the pins). **Please measure yours with calipers** before anything is ordered. | `mod_x`, `mod_y`, `glass_off_x`, `pin_x` |
| Need for an OLED power gate | Issue #12 adds one if the module draws > 3-5 µA asleep. No housing impact. | none |
| Button feel | EVQP7C travel through the caps. | `btn_slot`, cap sizes |

## 6. Manufacturing notes and risks

- **SLM tolerance is ±0.3 mm (holes ±0.5).** The glass pocket, button slots, USB-C hole and IR counterbores will need a file or a small reamer. Order a spare frame.
- **Thin spots below the 1.5 mm SLM rule:** the USB-C port wall after the recess (0.8 mm) and the IR window counterbores (0.8 mm). Small local areas; JLC3DP's review may flag them. Fallback: order without the recesses and machine them after.
- **M2 threads in titanium:** the ears have 1.6 mm pilots; hand-tap M2 with cutting oil, or glue an M2 nut on the front side of each ear.
- **The glass spans two parts** (bonded to the titanium, resting on the cap). The cap slides in under it, so the cap can come off for service without lifting the glass.
- The cap is mostly solid (7.5 cm³); MJF pricing is by volume, so it could be hollowed later.
- Clear SLA needs polishing for a clean display; a CNC PMMA glass (JLCCNC) is clearer and passes 940 nm too. A dark IR-passing acrylic would also work for the front, since the IR windows are separate.
- **Fit-check first:** print every part in PETG at home (the STLs print as-is at 0.4 mm), then order.

## 7. Suggested order plan

1. Measure an OLED module, update `P`, rebuild (`build_all.sh`).
2. PETG fit print of all parts at home (this week).
3. Order with the Rev A / modular PCB order (~7 days before China, ship to the Harbin address): 2x Ti frame + 2x Ti loop (SLM TC4), 2x sled/cap/door (MJF PA12; caps painted), 2x glass + 4x IR window (clear SLA, polished), 6x button caps (black SLA).
4. Final Key PCB (#12): place + route after Rev A bring-up, order from China with express shipping, fit into the housing.
