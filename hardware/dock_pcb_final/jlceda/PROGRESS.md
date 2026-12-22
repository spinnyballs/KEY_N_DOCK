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
2. `J101` mouth 0.5 mm past the top edge, `J102` mouth 0.3 mm past the right edge. `Q101` and `D101` exactly 15.00 mm apart, lens centres on the given points.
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
| Schematic drawn, netlist equals the spec | - | - |
| Outline, holes, fixed parts | - | - |
| Placement | - | - |
| Routing, planes | - | - |
| Rule check | - | - |
| Exports and pictures | - | - |
