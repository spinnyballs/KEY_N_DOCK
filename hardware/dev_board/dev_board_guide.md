# Key_N_Dock Rev A — Unified `100 × 100 mm` Snap-Apart Dev Board Guide

> **Warning (2026-12-18):** a datasheet review found two errors in this board's power section, and they are **not fixed in these KiCad files**. The boost feedback divider (`310 kΩ / 100 kΩ`) gives `4.1 V`, not `3.28 V`, because the `TPS61099` reference is `1.0 V`. Both `LM66100` have `CE` on `GND`, which never blocks reverse current. Rev A is not being ordered. Don't order it or copy its power section without the fixes in [pin_connections_netlist.md](../../docs/pin_connections_netlist.md).

This single **`100.0 × 100.0 mm` 4-layer PCB** (`JLC04161H-7628`, `1.6 mm` FR4, **`ENIG`**, **Matte Black** soldermask) puts **both** the Pocket Key Dev Half (`100 × 53 mm`) and the Optical Dock Dev Half (`100 × 45 mm`) onto one **JLCPCB Economic Single-Sided (`F.Cu`) PCBA** order — paying bare-PCB, setup, stencil, and shared Extended feeder fees (`RV-3028-C7`, `TLV3201`, `TYPE-C-31-M-12`, `ETA7014S2G`) **only once**.

---

## 1. Verified Manufacturing Summary (`key_n_dock_dev.kicad_pcb`)

| Metric | Verified Value |
| :--- | :--- |
| **Board Envelope & Stackup** | `100.00 × 100.00 mm`, 4-Layer `JLC04161H-7628` (`1.6 mm`, `1 oz` outer / `0.5 oz` inner, **`ENIG`**, **Matte Black** mask, `0.00 mm` `1:1` LDI soldermask expansion / `0.13 mm` min mask dam) |
| **Layer Assignment** | `F.Cu` (Primary Signals + 150 SMT Parts) · `In1.Cu` (Solid `GND` + `DOCK_GND` Planes) · `In2.Cu` (Partitioned `VAULT_3V3` / `COMMS_3V3` / `DOCK_3V3` Planes) · `B.Cu` (Secondary Signals, `0` SMT Parts) |
| **Components** | **`170` total** (`150` populated `F.Cu` SMT + `20` hand-mounted `DNP`), **`43` unique LCSC parts**, **`22` unique Extended (`$66.00` feeder fees)** (`U102` upgraded to `W25Q32JVSSIQ` `C82344`, 4 MB) |
| **Routing & Vias** | `1,521` routed copper segments (`min 0.130 mm`), `356` through-vias (`0.60 mm` pad / `0.30 mm` drill, `0.150 mm` annular ring; `U3`/`U12` EPs tied to adjacent GND pins, `U101` EP uses `60%` 2×2 segmented `F.Paste`), `109/109` nets `100%` routed |
| **KiCad 10 ERC / DRC** | **ERC:** `0` errors (`fab/key_n_dock_dev_erc.json`) · **DRC:** `0` errors, `0` unconnected items, `0` schematic parity errors (`fab/key_n_dock_dev_drc.json`) |
| **Security & RF Invariants** | `0` moat violations (`X = 67..72 mm`), `0` RF antenna keep-out violations (`X = 80.5..92.5, Y = 0..3.8 mm`), `0` snap-seam crossings (`Y = 53..55 mm`, `R1.0 mm` rounded slots + `0.80 mm` mouse-bite pitch / `0.25 mm` gap), all 7 schematic traps verified |
| **JLCPCB 4L Economic DFM & Stock** | **`48/48` BOM rows live-verified in stock (`FAIL = 0`)**; **`150/150` BOM ↔ CPL ↔ PCB SMT parity**; `ENIG` mandatory (`U101` `0.20 mm` QFN pads); `1.00 mm` silkscreen height (`0.17 mm` stroke) |

---

## 2. JLCPCB Ordering Settings & Upload Package

- **Gerber + Excellon Drill ZIP:** [`fab/key_n_dock_dev_gerbers.zip`](fab/key_n_dock_dev_gerbers.zip) (`14` files: `F.Cu`, `In1.Cu`, `In2.Cu`, `B.Cu`, `F/B.Mask`, `F/B.Silkscreen`, `F/B.Paste`, `Edge.Cuts`, Excellon `.drl` + drill map + `.gbrjob`)
- **BOM CSV:** [`dev_bom_jlc.csv`](dev_bom_jlc.csv) (`48` grouped rows, `150` SMT parts, all verified in JLCPCB Shenzhen stock)
- **CPL (Pick-and-Place) CSV:** [`dev_cpl_jlc.csv`](dev_cpl_jlc.csv) (`150` `Top`-side placements, EasyEDA factory `0°` rotation convention)
- **PCB Settings on JLCPCB:**
  - **Layers / Size:** `4` layers, `100.0 × 100.0 mm` (stays inside JLCPCB's `≤ 100 × 100 mm` promo tier)
  - **Impedance / Stackup:** **`JLC04161H-7628`** (`1.6 mm` thickness, `1 oz` outer / `0.5 oz` inner — matches our `0.20 mm` USB `D+/D-` traces near `90 Ω`)
  - **Soldermask Color:** **Matte Black** (absorbs stray `940 nm` IR bounce during optical bench tests; Gerber uses `0.00 mm` `1:1` LDI expansion so all fine-pitch dams exceed `0.13 mm`)
  - **Surface Finish:** **`ENIG`** (**mandatory** — `U101` RP2040 `0.200 mm` QFN-56 pads disallow `HASL`)
  - **Via Covering:** **Epoxy Filled & Capped** (belt-and-suspenders on `U101`'s 4 GND thermal vias in pad 57, paired with `60%` 2×2 segmented `F.Paste` windowing)
  - **PCBA Tier & Rails:** **Economic Single-Sided (Top `F.Cu` only)** — assemble **2 boards** (or 5); enable **JLCPCB `5 mm` Edge Rails (added by JLCPCB)** so edge-mounted `J1`/`J101` USB-C (`1.00 mm`), `J102` microSD (`0.91 mm`), and `BT101` (`1.08 mm`) clear the SMT conveyor.

### Importing into EasyEDA Pro (Optional Interactive Inspection / Direct JLCPCB Order)
1. Open **EasyEDA Pro** → `File` → `Import` → `KiCad...`
2. Select [`key_n_dock_dev.kicad_pro`](key_n_dock_dev.kicad_pro) (imports the full 5-sheet hierarchical schematic `key_n_dock_dev.kicad_sch` + routed 4-layer `key_n_dock_dev.kicad_pcb` + `lib/knd_lcsc.kicad_sym` / `lib/knd_lcsc.pretty` with factory LCSC `Cxxxxx` codes).
3. Inspect the 2D/3D component orientation preview against [`dev_board_preview.png`](dev_board_preview.png) and [`fab/layers/top_assembly.png`](fab/layers/top_assembly.png), then export directly to JLCPCB PCBA or upload [`fab/key_n_dock_dev_gerbers.zip`](fab/key_n_dock_dev_gerbers.zip) + [`dev_bom_jlc.csv`](dev_bom_jlc.csv) + [`dev_cpl_jlc.csv`](dev_cpl_jlc.csv).

### Hand-Mounted Parts (`DNP` — Excluded from JLCPCB SMT)
1. **`U2` (`MDBT50Q-1MV2`):** Hand-reflow on `F.Cu` using **`138 °C Sn42/Bi58` low-temp solder paste** at `170 °C` hot-plate / hot-air (zero risk to JLCPCB's `217 °C` SAC305 joints; empty flat `B.Cu` sits cleanly on the hot plate!).
2. **`2.54 mm` Pin Headers & JST (`J_AAA`, `J_SWD_V`, `J_SWD_C`, `J_SWD_D`, `J_KOLED`, `J_DOLED`, `J_LA_K`, `J_LA_C`, `J_LA_D`, `JP_VAULT`, `JP_COMMS`):** Standard thru-hole headers soldered with a basic iron.
3. **Test Points (`TP_V33`, `TP_KGND`, `TP_KIRA`, `TP_C33`, `TP_CVB`, `TP_CGND`, `TP_DIRA`):** `1.8 mm` PTH test loops/posts.
4. **`2×` `0.96"` `128×64` I2C SSD1306 OLED modules:** Plug straight into `J_KOLED` and `J_DOLED` (plus optional bare `OLED_FPC` direct-solder pad strip at `(60.0, 5.5)`).
5. **`1× AAA` Holder + Eneloop Cell** (plugs into polarized `J_AAA`) & **`1× CR2032` coin cell** (snaps into `BT101`).

---

## 3. Bench Probing & Rework Features Built Into the Board

| Feature | Designators | How to Use on the Bench |
| :--- | :--- | :--- |
| **µA Current-Measure Jumpers** | `JP_VAULT` + `R_JMP_V` (`0 Ω`)<br>`JP_COMMS` + `R_JMP_C` (`0 Ω`) | Ships shorted via `0 Ω` Basic `0603` resistors so boards boot immediately. Swipe off `R_JMP_V` or `R_JMP_C` with an iron and clip a multimeter across the `2.54 mm` jumper pins to measure exact `< 5 µA` STOP2 sleep and `0.00 µA` Comms idle leakage. |
| **Logic Analyzer Headers (`2.54 mm`)** | `J_LA_K` (8-pin), `J_LA_C` (4-pin), `J_LA_D` (8-pin) | Clip an 8-ch USB logic analyzer directly onto `VAULT_TX`, `COMMS_EN`, `USB_EN`, `I2C`, `IR_TX`, `IR_CMP`, `COMMS_RX`, and Dock `SPI` with adjacent `GND`. |
| **Analog Scope Test Points** | `TP_V33`, `TP_C33`, `TP_CVB`, `TP_KIRA`, `TP_DIRA`, `TP_KGND`, `TP_CGND` | Probe `VAULT_3V3` hold-up droop during AAA pull, `COMMS_3V3`/`COMMS_VBUS` `24 Ω` QOD `0.00 V` discharge, and **raw phototransistor analog voltage** (`TP_KIRA` / `TP_DIRA`) *before* the `TLV3201` comparator. |
| **IR Comparator Threshold Tuning** | `R_KTH1` / `R_KTH2` / `R_KLD` (Key)<br>`R_DTH1` / `R_DTH2` / `R_DLD` (Dock) | All `0603` Basic resistors with generous clearance. Measure dark/ambient/pulse voltages on `TP_KIRA` / `TP_DIRA`, then swap one `0603` resistor to center the `TLV3201` threshold for your smoked SLA resin tint. |
| **USB-C `36 V` OVP & ESD Protection** | `U15`/`U106` (`ETA7014S2G`, `5.73 V` trip)<br>`D2`/`D102` (`SRV05-4-P-T7`, `±15 kV` ESD) | Placed OVP-first on raw `VBUS`, feeding post-OVP `USB_5V`/`DOCK_5V` to `SRV05-4` Pin 5 (`VDD`) — protects both USB-C ports against rogue `9–28 V` GaN/QC chargers and ESD. |
| **AAA, Button, SD & Coin-Cell Protections** | `J_AAA` (polarized), `R_ADC`+`C_ADC`, `R_B1..3`/`R_B101..102`+`C_SW_*`, `C_SD1/2`, `R_BT1` (`1 kΩ`) | All `$0` Basic `0603` passives: protects `PA6` ADC, pocket/dock tactile switches against ESD/bounce, `RP2040` against microSD hot-plug droop, and `BT101` `CR2032` against accidental trickle charge. |
| **Snap-Apart Optical Alignment Seam** | `Y = 53.0..55.0 mm` (4 `R1.0 mm` rounded slots + 3× `6 mm` tabs w/ 6× `Ø0.55 mm` mouse-bites @ `0.80 mm` pitch / `0.25 mm` web) | Test firmware flat on the bench first, then snap the two halves apart cleanly and stand the Key Dev bottom edge (`D1`/`Q1` at `X = 42.5 / 57.5 mm`) upright over the Dock Dev top-view baffles (`Q101`/`D101` at `X = 42.5 / 57.5 mm`) with an N52 magnet to validate vertical 940 nm docking and Hall interlock. |

---

## 4. Recommended Bench Bring-Up Order

Detailed step-by-step plans with pass/fail limits: [docs/bringup_plan.md](../../docs/bringup_plan.md) (#5, #6) and [docs/ir_calibration_plan.md](../../docs/ir_calibration_plan.md) (#7).

1. **Power-Only Smoke Test:** Apply `1.2 V` current-limited (`100 mA`) to `J_AAA` → verify `TP_V33 = 3.28 V`, `TP_C33 = 0.00 V`, `TP_CVB = 0.00 V`. Repeat at `0.90 V` to confirm `TPS61099` cold-start into `88 µF`.
2. **USB-C Fallback Test:** Remove AAA, plug USB-C into `J1` → verify `TP_V33 = 3.30 V` (via `ETA7014` → `XC6206` → `LM66100 #2`), `TP_C33 = 0.00 V`, `TP_CVB = 0.00 V` (zero USB bypass).
3. **SWD Flash & Sleep Check:** Flash `STM32L431` via `J_SWD_V`, `nRF52840` via `J_SWD_C`, and `RP2040` via `SW_BOOT` USB UF2 (or `J_SWD_D`). Verify `< 5 µA` Vault STOP2 sleep across `JP_VAULT`.
4. **1-Way UART & BLE/USB HID:** Toggle `COMMS_EN`, capture `115200` framed packets on `J_LA_K` + `J_LA_C`, confirm BLE LESC Level 4 pairing with Vault-generated 6-digit passkey and USB HID enumeration with `USB_EN`.
5. **Snap Seam & 940 nm Optical Docking:** Snap along `Y = 54 mm`, verify `DRV5032` Hall trigger with `Ø5 × 2 mm` N52 magnet, tune `R_KTH`/`R_DTH` via `TP_KIRA`/`TP_DIRA`, and run full `63,712 B` `vault.enc` (protocols.md §3.3) 1-way Backup + 2-way Restore + Check-In under ambient light.
