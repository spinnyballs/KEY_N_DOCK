# Dev Board Bring-Up Plan: modular set (#5 assembly, #6 power and invariants)

Status: **plan, not run yet.** Written 2026-12-11 for the Rev A board, retargeted 2026-12-15 to the modular set (#17), which is now the only dev board being built, and updated 2026-12-17 for its v2 (ordered 2026-12-18).
**Changed 2026-12-18:** Roshan solders these boards himself. Where this plan says JLC places parts, the MDBT50Q included, read "soldered by hand": the hot plate, `Sn42/Bi58` paste and the stencil are needed after all.
IR link tuning and the Hall interlock are in [ir_calibration_plan.md](ir_calibration_plan.md) (#7). The order of work at the bench is [day_one_checklist.md](day_one_checklist.md).

**Decision (Roshan, 2026-12-15):** order only the modular set: `carrier_100x100` + `u1_stm32l431_breakout` + `u2_mdbt50q_breakout`, with a stock Raspberry Pi Pico as the Dock MCU. Rev A (`hardware/dev_board/`) is not ordered. The carrier's Key half was generated from the Rev A netlist, so the pass limits below carry over unchanged. The steps that only Rev A had (hand reflow of `U2`, the Dock's own USB-C and OVP, the bare RP2040 core) are dropped from this plan and listed under [Deferred to the final boards](#deferred-to-the-final-boards). The Rev A version of this plan is in git history as `docs/rev_a_bringup_plan.md`.

Sources: [pin_connections_netlist.md](pin_connections_netlist.md) (circuit and pin names), `hardware/dev_board_mod/jlceda/spec/` (`carrier.json`, `u1_breakout.json`, `u2_breakout.json`, `ir_key.json`, `ir_dock.json` = the netlists of the five boards; `carrier_place.json` = part positions in mm, origin bottom left), [PROGRESS.md](../hardware/dev_board_mod/jlceda/PROGRESS.md) (design log, DRC and moat check), the exports in `hardware/dev_board_mod/exports/`, [hardware_architecture.md](hardware_architecture.md), [protocols.md](protocols.md), [key_firmware_plan.md](key_firmware_plan.md) and the open items in [agent_handoff.md](agent_handoff.md).

---

## The board set

| Board | What's on it | Fitted by hand (not in the JLC BOM) |
| :--- | :--- | :--- |
| **Carrier** `carrier_100x100` v2 (4-layer PCBA, 100 × 100 mm, one solid board; a 3.4 mm strip without copper at y 44.3–47.7 mm isolates the two halves) | **Key half** (y > 47 mm): the Rev A Key circuit without the two MCUs: AAA boost `U3`, USB-C `J1` + OVP `U15` + ESD `D2`, LDO `U4`, ideal diodes `U5`/`U6`, Comms switches `U7`/`U8`, one-way buffer `U9`, USB mux `U10`, RTC `U11`, ATECC608B `U12`, Hall `U13` + `Q4`/`Q5`, IR driver `Q2` and comparator `U14`, 3 buttons, `LED_V`/`LED_C`, and the new OLED power gate `Q_OLED` (on `PB0`). **Dock half** (y < 45 mm): IR driver `Q102` and comparator `U105`, RTC `U104` + CR2032 `BT101`, microSD `J102`, buttons `SW_RST`/`SW_MSC`, `LED_D`. The Dock half has no USB-C, OVP or RP2040: the Pico brings those. The LEDs and receivers are on the IR boards. | 1×20 **female** sockets `J_U1L`/`J_U1R`, `J_U2L`/`J_U2R`, `J_PICOL`/`J_PICOR`; 1×4 **female** sockets `J_KOLED`, `J_DOLED`; JST-PH plugs `J_AAA` (2-pin), `J_KIR`, `J_DIR` (4-pin); pin headers `J_LA_K`/`J_LA_C`/`J_LA_D`, `JP_VAULT`/`JP_COMMS`/`JP_KOLED`/`JP_DOCK`, test pins `TP_*` |
| **U1 breakout** (2-layer PCBA, 21 × 51 mm) | `STM32L431CCT6` and its decoupling, `BOOT0` pull-down `R1` (10 kΩ) and jumper `J4` (to 3V3), `NRST` cap. Crystal `Y1`, reset button and LED are not fitted (the LSE comes from the RV-3028 `CLKOUT`, as on Rev A). | 2× 1×20 male headers (bottom side), SWD header `J3` |
| **U2 breakout** (4-layer PCBA, 21 × 51 mm) | `MDBT50Q-1MV2` (the exported BOM has JLC place it, so there is no hand reflow; still open until Roshan has seen the new board, see #5) and its decoupling. It has no USB-C port of its own: USB comes from the carrier's port through pins 18 (VBUS), 20 (D-) and 21 (D+). | 2× 1×20 male headers (bottom side), SWD header `J4`, optional `P1` header `J3` |
| **Key IR board** `ir_key_module` and **Dock IR board** `ir_dock_module` (2-layer, 40 × 26 mm each) | The LED and the receiver of one side, 15.00 mm apart, passive. One 4-wire cable each to `J_KIR` / `J_DIR`. | Everything, if ordered as bare boards (2 optical parts and a plug each). Details: [ir_calibration_plan.md](ir_calibration_plan.md) §1a |
| **Raspberry Pi Pico** (bought: the original RP2040 Pico, 2 MB flash) | Dock MCU, flash, crystal, USB, 3.3 V regulator. It powers the Dock half from its pin 36 `3V3(OUT)` through `R_JMP_D` (0 Ω), with `JP_DOCK` in parallel for current measurement. | Male headers; optionally a 3-pin header on its SWD pads |

The breakouts use the Pico pin convention: pins 1–20 run down the left row and 21–40 up the right row. Every plug and socket pin is named on the back of the carrier, so you can probe with everything plugged in. The carrier keeps Rev A's GPIO assignment on every chip, so the `board_rev_a.hpp` pin maps, the Comms board `knd_comms_reva` and the Rev A net names all still apply. The only additions are `PB0` = `OLED_EN_N` on the Key (LOW = OLED powered), `PB13`/`PB14` = the OLED's own bus I2C2 (SCL/SDA, used only with the `JP_OI2C` shunts on the I2C2 side) and `LED_D` on GP17 of the Pico.

**SWD headers**

| Header | Pin 1 | Pin 2 | Pin 3 | Pin 4 | Pin 5 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| U1 `J3` (Key STM32) | 3V3 | SWDIO (`PA13`) | SWCLK (`PA14`) | NRST | GND |
| U2 `J4` (Comms nRF52840) | 3V3 | SWDIO | SWDCLK | RESET (`P0.18`) | GND |
| Pico SWD pads | SWCLK | GND | SWDIO | | |

The Raspberry Pi Debug Probe has no power or reset wire: connect SWDIO, SWCLK and GND only, never the 3V3 pin.

---

## Deferred to the final boards

What the Rev A board would have covered and the modular set can't. Each of these is repeated or first done on the final Key (#12), the final Dock (#13) or the cradle (#14).

| Check | Why not on the modular set | Where it moves |
| :--- | :--- | :--- |
| **Real IR spacing:** lowest Key-to-Dock gap with the optics on a real board edge, reflections off the boards and solder mask, the usable gap/offset/tilt window for the cradle (I4) | The optics sit on their own small boards on cables ([ir_calibration_plan.md](ir_calibration_plan.md) §1a). They give the circuit values (resistors, LED current, lens dye level), not the layout. | Final Key + Dock boards and the cradle: repeat IR plan §5.2 (gap, offset, tilt) and §5.4 (echo) |
| **Key power path with USB plugged in:** the boost (3.27 V) and the LDO (3.3 V) are only ~30 mV apart. Each `LM66100` now has `CE` on its own output (2026-12-18), so the source that was there first keeps the load unless the other one is about 0.15 V higher (0.08–0.25 V). The AAA therefore keeps feeding the vault when USB is plugged in second (Roshan's simulation, 2026-12-13, pointed the same way) | It **does run on the carrier** (step 1.7: same `U3`, `U4`, `U5`, `U6`), but the answer depends on the tolerances of the individual parts | Repeat on the final Key (#12). Decide on a fix (for example setting the boost to 3.0 V with its feedback divider, or a Schottky after the boost) only if the measurements show it matters (Roshan, 2026-12-14: the Key is rarely on USB) |
| **Low-temperature hand reflow of the MDBT50Q** (`Sn42/Bi58`, 165–172 °C peak) | JLC places the module on the U2 breakout | Final Key (#12), where `U2` stays DNP. Optional practice: reflow a loose MDBT50Q onto a spare bare U2 breakout PCB |
| **Dock USB-C, OVP and ESD** (`J101`, `U106`, `D102`), the **bare RP2040 core** (trap 5: `VREG_VOUT`, 27 Ω USB resistors, `SW_BOOT`) and the 4 MB+ QSPI flash | The Pico replaces all of it | Final Dock (#13) |
| **Key OLED with the final module and wire pads** | The carrier tests the same kind of module on `J_KOLED` (O3), not the final mounting | Re-check O3 on #12 |

---

Ground rules for the whole bring-up:
- Work on **set A** (carrier A with its breakouts and Pico) first. Keep **carrier B** untouched until carrier A has passed stage 3, so a design fault found on A can be fixed on B before B is powered. Breakouts and Picos can move between sets once they have passed their own tests.
- Plug or unplug a breakout or the Pico **only with every source off** (AAA, `J1`, the Pico's USB, probes).
- **Mark pin 1** on every breakout and socket with a paint pen before the first plug-in. The sockets are not keyed, and a breakout turned 180° puts its module pin *n* into socket pin *n* ± 20. Since v2 that no longer swaps supply and ground: both chip boards have GND on pin 19 and a plain signal on pin 20, so a turned U1 breakout just gets no power. On a turned U2 breakout with `USB_EN` on, 5 V reaches `P0.10` (a 3.3 V pin), so still check every time.
- **Never put a Pico into the U1 or U2 socket.** It has the same shape, but with its USB plugged in it puts 5 V on pin 40, which is the 3.3 V rail there. The carrier says so in both sockets.
- Every powered step uses a **current-limited** source. Note the current at every step; an unexpected jump is the first sign of a fault.
- Record every measurement in the results tables (§9). A step passes only when its numbers are written down.
- **Never set STM32 RDP Level 2** on a dev board (it permanently locks SWD). Stay at RDP Level 0 for all of bring-up. Never write nRF52840 `APPROTECT` from test firmware (`knd_flash.ps1` sets it to "open" from outside, C3).
- The ATECC608B config and data zone locks are **permanent**. Lock a spare chip first and follow the steps in §4.4 (E4). Never lock the one on carrier A.
- If `R_JMP_D` is removed to measure the Dock current, keep the meter (or a jumper) across `JP_DOCK` whenever the Pico runs. Otherwise the Pico's GPIOs back-power the unpowered Dock half through its I2C, SD and button pull-ups.

---

## 1. Equipment

| Item | Used for | Notes |
| :--- | :--- | :--- |
| Bench PSU, 2 channels, 0–20 V, current limit with mA resolution | AAA input on `J_AAA` (0.7–1.5 V), USB-C OVP tests on `J1` (5–12 V, 20 V optional) | Must be able to limit at 20–100 mA |
| µA current meter: **Nordic PPK2** (recommended) or µCurrent Gold + DMM | STOP2 sleep, Comms idle, OLED sleep (O3), AAA-side total, AAA current with USB in (1.7) | PPK2 can also be the 1.2 V AAA source in source-meter mode and logs current over time |
| DMM with diode test and continuity | Unpowered checks, rail voltages | |
| Oscilloscope, 2+ channels, ≥ 50 MHz | Boost start-up, QOD discharge, OVP trip, hold-up, IR analog waveforms (#7) | 10× probes with short ground springs; scope grounds `TP_KGND_IR` next to `TP_KIRA` and `TP_DGND_IR` next to `TP_DIRA` |
| USB logic analyzer, 8 ch, ≥ 24 MS/s (sigrok/PulseView) | `J_LA_K`, `J_LA_C`, `J_LA_D`: UART, I2C, SPI, IR TX/RX | All signals here are 3.3 V, so a 2 V input threshold is fine |
| 2× Raspberry Pi Debug Probe (CMSIS-DAP, decision R3) | SWD on U1 `J3`, U2 `J4` and the Pico; RTT console | The Key STM32 has no USB or debug UART, so test output goes over **SEGGER RTT** through SWD |
| USB-C power meter (inline), micro-USB data cable | `J1` current and voltage; the Pico's USB | |
| USB-C female breakout + male-to-male cable, or a USB-C plug breakout | Feeding the bench PSU into `J1` for OVP tests | CC pins: the carrier has 5.1 kΩ pull-downs, so a plain plug breakout works |
| USB-C PD trigger board (9/12/15/20 V) | Realistic "rogue charger" OVP test on `J1` | |
| Soldering iron, 0603 resistor kit (100 Ω–100 kΩ), solder wick | Sockets and headers, `R_JMP_*` removal, threshold resistor swaps | |
| Header soldering jigs (`mechanical/printed/stl/header_jigs/`: carrier and breakout) | Keep every socket and header square | See [mechanical/printed/README.md](../mechanical/printed/README.md) |
| Paint pen | Pin-1 marks on breakouts, Pico and sockets | |
| Microscope or 10× loupe | Inspection before power | |
| 2× (+1 spare) 0.96" SSD1306 I2C OLED modules | `J_KOLED`, `J_DOLED` | **Check module pin order** against `GND, 3V3, SCL, SDA` before plugging in |
| JST-PH 2P AAA holder, Eneloop AAA (fresh and part-flat), CR2032 | Real-battery tests | |
| microSD cards: 2 GB SD, 8 GB and 32 GB SDHC, 64 GB SDXC; 2+ brands | Dock storage tests | |
| N52 disc magnets Ø5 × 2 mm (spares), calipers | Hall interlock (also #7) | |
| The two IR boards and their 4-wire JST-PH cables | IR calibration (#7) | [ir_calibration_plan.md](ir_calibration_plan.md) §1a |

Not needed for this set: the hot plate, `Sn42/Bi58` paste and stencil (JLC places the MDBT50Q). Bring them only if the order is changed to leave the module off the U2 breakout.

---

## 2. Stage 0: before any power (both sets, unpowered)

1. **Visual inspection** under magnification against the previews and PDFs in `hardware/dev_board_mod/exports/` (`carrier/carrier_preview_top.png` and `_bottom.png`, `u1/u1_preview.png`, `u2/u2_preview.png`): polarity of `LED_*`; `U*` pin-1 marks; no bridges on `U10` (UQFN-10), `U9` (1 × 1.5 mm DFN), `U12` (UDFN-8) and `U3` (WSON-6) on the carrier, on the LQFP-48 of the U1 breakout and on the castellations of the MDBT50Q.
2. **`U9` clone check.** `C7598677` is UMW's SN74LVC1G125DRYR, not TI ([agent_handoff.md](agent_handoff.md), datasheet entry). Compare UMW's pinout pin by pin with TI's DRY pinout. The schematic uses: 1 = `OE#` (GND), 2 = `A` (`VAULT_TX_BUF`), 3 = GND, 4 = `Y` (`COMMS_RX`), 5 = NC, 6 = `VCC` (`COMMS_3V3`). With the DMM in diode mode, check that pin 1 and pin 3 read 0 Ω to `GND` and that `COMMS_RX` is not shorted to `VAULT_TX`.
3. **Rail-to-ground resistance** (DMM, both polarities, write both values).
   - Carrier Key half: `AAA_VIN`, `BOOST_3V3`, `VAULT_3V3` (`TP_V33`), `COMMS_3V3` (`TP_C33`), `COMMS_VBUS` (`TP_CVB`), `USB_VBUS_RAW`, `USB_5V`, `USB_LDO_3V3`, `VBACKUP_RTC`, `IR_PWR` (`Q4` drain), `IR_RX_PWR` (`C_U14`), `KOLED_VCC` (`J_KOLED` pin 2).
   - Carrier Dock half: `DOCK_3V3` (`J_DOLED` pin 2), `DOCK_VBACKUP`, `PICO_3V3` (`JP_DOCK` pin 1).
   - U1 breakout: 3V3 to GND (module pins 40 and 19). U2 breakout: 3V3 to GND (pins 40 and 19), VBUS to GND (pin 18).

   Pass: none below ~100 Ω (large caps charge up during the reading; wait for it to settle). Carrier A and B should read alike, and so should the two breakouts of each kind; a rail that differs is a fault.
4. **Moat check (invariant 1).** Continuity between every Comms-side net and every Vault-side net must be open: in particular `COMMS_RX`↔`VAULT_TX`, `COMMS_3V3`↔`VAULT_3V3`, `COMMS_VBUS`↔`USB_5V`. `TP_CGND`↔`TP_KGND` is expected to be 0 Ω (shared `GND`). The moat is at x = 67–72 mm as on Rev A (`moat_check.js` passed in JLC EDA); the U1 breakout sits left of it (x 45.1–66.1) and the U2 breakout right of it (x 72.8–93.8).
5. **Isolation gap check.** `GND` (Key) to `DOCK_GND` should be open; the halves share no net and no copper crosses the gap. Never bridge it, not even with the two IR cables (Key IR board to `J_KIR`, Dock IR board to `J_DIR`).
6. **Breakout checks.**
   - U1: `BOOT0` (`J4` pin 1) to GND reads about 10 kΩ (`R1`). **Leave `J4` open:** a jumper there ties `BOOT0` to 3V3 and the STM32 starts in its ROM bootloader.
   - U2: the board has no USB-C port or regulator of its own, so nothing but the carrier's `U7` can power the module (invariant 3). VBUS (module pin 18) to 3V3 (pin 40) must be open.
7. **Fit sockets and headers.** Carrier sockets with the carrier header jig (the one rebuilt for v2; the 12 Dec print doesn't fit). The breakouts' male headers go on the bottom side: solder them while the breakout is plugged into the carrier's sockets, so they mate exactly (use the breakout jig for the first one). Then `J_AAA`, `J_KOLED`, `J_DOLED`, `J_KIR`, `J_DIR` (check the IR cables against the letters `S G K A` first, [ir_calibration_plan.md](ir_calibration_plan.md) §1a), `J_LA_*`, `JP_VAULT`, `JP_COMMS`, `JP_KOLED`, `JP_DOCK`, `JP_OVP`, `JP_SDPU`, the 2×3 `JP_OI2C`, test pins, and the Pico's headers. Leave `JP_KOLED` open (the OLED is then switched by `Q_OLED`). Starting positions of the three test jumpers (added 2026-12-18): both `JP_OI2C` shunts on the end marked **I2C1** (pins 1–3 and 2–4: OLED on the shared bus, as before; the other end, 3–5 and 4–6, is I2C2), `JP_OVP` **open** (5.73 V trip, as before), `JP_SDPU` **closed** (pull-ups on the two unused microSD data lines). Mark pin 1 everywhere, then repeat step 3 on the carrier to catch socket bridges.

---

## 3. Stage 1: power rails and protections (#6), carrier only

Carrier A with **no breakouts, no Pico, no OLED and no IR boards**. With no STM32 in its socket, `COMMS_EN` and `USB_EN` are held low by `R_PD1`/`R_PD2` (100 kΩ), `IR_RX_EN_N` is pulled up by `R_IRRX_PU`, and `OLED_EN_N` by `R_OLED_PU`, so every switch is off. That is the state the invariants must hold in, and a power fault at this stage can't reach the STM32 or the nRF52840.

| # | Step | Expected / pass |
| :--- | :--- | :--- |
| 1.1 | PSU 1.2 V, limit 100 mA, into `J_AAA` (pin 1 = `AAA_VIN`). Watch input current while it starts. | `TP_V33` = **3.19–3.40 V** (3.27 V nominal: `1.0 × (1 + 500k/220k)`; the `TPS61099` reference is 1.0 V). **Stop if it reads above 3.6 V:** that is the limit of both MCUs, and a wrong divider (the old 310k/100k gives 4.1 V) must be fixed before any chip board is plugged in. Input current settles low (well under 1 mA expected with no MCU fitted; record it). No hiccup. |
| 1.2 | Scope `TP_V33` at power-on. | Monotonic rise, no repeated restart. Ripple in PFM: note the value (expect tens of mV). |
| 1.3 | `TP_C33`, `TP_CVB`, `IR_PWR`, `IR_RX_PWR`, `KOLED_VCC` with the DMM. Then `USB_5V` (`U15` OUT) and `VBUS_SENSE` (socket `J_U1L` pin 12), still on the AAA supply alone. | **< 10 mV** each (invariants 2 and 5; `Q_OLED` off). `USB_5V` and `VBUS_SENSE` **< 0.1 V**: this checks that `U6` blocks reverse current (`CE` on its own output). With `CE` on `GND` they would read about 2.8 V and 1.4 V, and the Key would think USB is plugged in. |
| 1.4 | Repeat 1.1 at **0.90 V** cold start into the 88 µF bank. | Reaches regulation, no hiccup loop. Then lower the PSU slowly and note where `TP_V33` falls out of regulation (record; spec allows running below 0.9 V after start). |
| 1.5 | Ride-through: load `VAULT_3V3` with ~550 Ω (≈ 6 mA, a flash write), cut the AAA input, scope `TP_V33`. | `VAULT_3V3` stays **≥ 1.8 V for ≥ 15 ms** (hardware_architecture.md §2.3 says the 88 µF bank `C_H1..4` rides through > 15 ms of cell bounce). |
| 1.6 | **USB fallback:** AAA removed, 5 V into `J1` through the USB power meter. | `TP_V33` ≈ 3.3 V (via `ETA7014` → `XC6206` → `LM66100` `U6`). `TP_C33` and `TP_CVB` **< 10 mV** (invariant 3: no USB bypass to Comms). `BOOST_3V3` (at `C_BOUT`) **< 0.1 V**: `U5` blocks reverse current into the boost. `VBUS_SENSE` ≈ 2.5 V (measure at socket `J_U1L` pin 12, or the `R_VS1`/`R_VS2` node). |
| 1.7 | AAA (1.2 V) **and** USB together, then pull each in turn. Then, with both in, **measure the AAA input current** (PPK2 as the source, or the PSU's current readout). Repeat this current reading in 3.5 with the STM32 running. | No glitch on `TP_V33` below **2.9 V** on either pull (the remaining source only takes over once the rail is 0.08–0.25 V below it). With both in, the source that was connected first keeps the load: try both orders and note which one supplies. The PSU on `AAA_VIN` shows no reverse current (the voltage at `J_AAA` must not rise above the PSU setting). Record how much current the AAA still supplies with USB in, idle and active. Record only; see [Deferred to the final boards](#deferred-to-the-final-boards). |
| 1.8 | **OVP, slow ramp:** PSU into `J1` through the breakout, limit 100 mA, ramp 5.0 → 6.5 V in 0.1 V steps; measure `USB_5V` (`U15` OUT). | `USB_5V` follows the input, then drops to 0 V at the trip point. Pass with `JP_OVP` **open**: trip **5.5–6.0 V** (5.73 V nominal). Ramping back down re-enables output. Repeat with `JP_OVP` **closed** (`R_OVP1D` 68 kΩ in parallel with `R_OVP1A`): trip **5.3–5.75 V** (5.51 V nominal), which brings the trip point down to about the 5.5 V rating of the `TPS22919` switches (open, it sits 0.2 V above it). With it closed, also plug in each charger and PC port you plan to use and check `USB_5V` stays on (a charger that idles above 5.25 V could trip it). The result decides the value for the final Key (#12). |
| 1.9 | **OVP, hot plug:** PSU preset to 9 V, then 12 V (and the PD trigger board at 9/12/15/20 V), plug in while scoping `USB_5V`. | `USB_5V` peak **< 6.0 V** (TPS22919 abs max) and settles at 0 V. `TP_V33` stays powered from the AAA if fitted. Afterwards, 5 V still works (1.6 passes again). |
| 1.10 | **Plug in the U1 breakout** (all power off, pin 1 checked), then repeat 1.1 and 1.3. | `TP_V33` unchanged. Input current rises by the blank STM32's few mA. 1.3 still < 10 mV (a blank STM32 leaves its pins Hi-Z). |
| 1.11 | **Dock power:** Pico in `J_PICOL`/`J_PICOR` (`R_JMP_D` fitted), hold BOOTSEL and plug the Pico's micro-USB into a PC port. | `DOCK_3V3` 3.25–3.35 V (`J_DOLED` pin 2). The Pico's boot ROM enumerates as USB mass storage **`RPI-RP2`**. |

If 1.1 fails: stop, check `U3` orientation and the pin map. Note: the TI datasheet's DRV pinout is 1 = GND, 2 = VOUT, 3 = FB, 4 = EN, 5 = SW, 6 = VIN, 7 = EP; the carrier netlist matches it.

The Pico's micro-USB has no OVP: power it only from a PC port or a plain 5 V charger. Keep the Dock half's load well under the ~300 mA that the Pico datasheet recommends for `3V3(OUT)`; microSD writes are the largest load.

---

## 4. Stage 2: per-chip smoke tests

Each chip gets a pass/fail list. The test firmware that drives them is listed in §6. Run in this order, since later chips need earlier ones (the STM32 switches the Comms rail on; the OLED shows results).

### 4.1 STM32L431 Vault (U1 breakout), set A

| # | Test | Pass |
| :--- | :--- | :--- |
| V1 | SWD on the U1 breakout's `J3`. Read `DBGMCU_IDCODE`. (The Pi Debug Probe has no reset line; `knd_flash.ps1` tries connect-under-reset, then retries without NRST.) | DEV_ID = `0x435` (STM32L43x/L44x). Option bytes: RDP = Level 0, `nBOOT0`/`nSWBOOT0` as the firmware expects (boot from main flash with `BOOT0` pulled low, `J4` open). |
| V2 | Flash `key_bringup` (§6). RTT console prints a banner. `LED_V` on the carrier (`PB12`, active low) blinks. | Banner seen, LED blinks at the expected rate on HSI16 (checks the clock tree). |
| V3 | Buttons `PA0`/`PA1`/`PA4` (carrier `SW_UP`/`SW_SEL`/`SW_DN`): press each, long-press each, Up+Down together. | Each press reported once, no bounce events with the RC + 30 ms software debounce. All three wake the Key from STOP2 (3.6; Down since 2026-12-19). |
| V4 | ADC `PA6`: PSU at 0.90 / 1.05 / 1.20 / 1.50 V on `J_AAA`. | Reading within **±20 mV** of the DMM at `J_AAA` (after the 10 kΩ/100 nF filter). The firmware's `≥ 1050 mV` flash-write gate switches at the right point. |
| V5 | `PA5` `VBUS_SENSE` EXTI: plug/unplug `J1`. | One edge per plug/unplug. On the AAA alone with no cable, `PA5` reads LOW and `VBUS_SENSE` is below 0.1 V (see 1.3). |
| V6 | I2C1 scan (`PB6`/`PB7`, command `i2c`) with the OLED unplugged, then plugged and powered (`oled pwr 1`). When the OLED was found on its own bus, `i2c` lists I2C2 (`PB13`/`PB14`) as well. | `0x52` (RV-3028) and `0x60` (ATECC608B) without the OLED; `0x3C` added with it. While `U11` is empty (2026-12-19) only `0x60` answers; with the RX8900 adapter wired on (§4.2a) the clock answers at `0x32`. Logic analyzer on `J_LA_K` 4–5: rise time < 1 µs at 100 kHz and **< 300 ns at 400 kHz** (O2 runs the bus at 400 kHz; the OLED module's own pull-ups add to `R_I2C1/2`; note the combined value). |
| V7 | TRNG: read 1 MB, run a quick health check (no stuck words, byte histogram flat). | TRNG ready, no seed/clock errors. |
| V7a | Mixed random numbers: flash the Key app (RTT build) and read the boot line `RNG self-test ... ATECC608B random counts: ...`. Reset 20 times. | `ok (fault 0)` every time. `counts: no` as long as the ATECC608B's config zone is not locked (so always on board A): the Key then uses the TRNG alone, which is fine on a dev board. `counts: yes` on a chip whose config is locked; a real Key must say `yes`. Check that with `key app` (RTT) after the lock of its chip (E4) and before `app-release`, which has no RTT and needs none for this: its PIN key is an HMAC from the same chip, so with a chip that is missing or not set up no vault can be made. See that once on board A: `key app` (no dev binder) must show `CHIP` / `NOT SET UP` at `NEW VAULT`. On `FAILED`, the fault numbers are in `firmware/vault/include/knd/vault/entropy.hpp` (`Fault`); fault 1 is an error of the TRNG itself, and the next request tries again. |
| V8 | Flash: erase/program/read-back a page in bank A and bank B; time a page erase and a 2 KB program. | Correct data; record times (used by the Restore ACK timing in #7). |
| V9 | **Torn-write ECC (handoff #8 item 9):** cut power during a double-word program (bench PSU switched by a GPIO-driven MOSFET or a manual pull during a long program loop), reboot, read the torn double-word. | NMI fires with `FLASH_ECCR.ECCD`; the handler clears it and the read is skipped; no HardFault. Repeat ≥ 20 cuts. |
| V10 | **PBKDF2 timing (handoff #8 item 4, key_firmware_plan §4):** run 16,384 iterations at the production clock. | Record ms. Target ≤ ~1 s unlock; adjust the iteration count if not. |
| V11 | `PA9` and `COMMS_EN` (`PB1`), logic analyzer `J_LA_K` 1–2, across reset and boot. | `PA9` is LOW whenever `COMMS_EN = 0`, including during reset and before the firmware configures the pins (invariant 2). |
| V12 | **OLED gate (`PB0` → `Q_OLED`)**, `JP_KOLED` open: `oled pwr 0`, then `oled pwr 1`. | `KOLED_VCC` < 10 mV with `oled pwr 0` and ≈ `VAULT_3V3` with `oled pwr 1`. With the module plugged in but unpowered, an I2C scan still finds `0x52` and `0x60` (an unpowered module can load SDA/SCL through its ESD diodes; if it doesn't, note it for #12). Run this with the `JP_OI2C` shunts on the I2C1 side. On the I2C2 side the OLED has its own pins (`PB13` SCL, `PB14` SDA) and pull-ups to `KOLED_VCC`, so an unpowered module can't disturb the RTC or the ATECC608B; Then repeat the row with the shunts on the I2C2 side. No rebuild is needed: each time the firmware switches the OLED supply on it looks for `0x3C` on I2C1 first and then on I2C2, and `oled bus` prints the bus it found (it must print I2C2 here). After `oled pwr 0`, `PB13`/`PB14` are analog and sit near 0 V, because their pull-ups hang on `KOLED_VCC`. Both Key images switch the OLED supply on at boot before the first I2C1 transfer, so the boot self-test does not see an unpowered module. |

### 4.2 RV-3028-C7 RTC (`U11` Key, `U104` Dock, both on the carrier)

Important: **from the factory the RV-3028 has backup switchover disabled (`BSM = 00`) and the trickle charger off (`TCE = 0`)** (RV-3028-C7 Application Manual, EEPROM Backup register `0x37`). As delivered, the Key's `VBACKUP_RTC` caps never charge and the Dock's CR2032 is never used. The bring-up firmware must write the EEPROM once:

| Board | `BSM` | `TCE` / `TCR` | Why |
| :--- | :--- | :--- | :--- |
| Key `U11` | Level switching (or direct; pick the one with lower backup current, test both) | **`TCE = 1`**, `TCR` = 3 kΩ (default) | Charges `C_VB1..4` (88 µF) from `VAULT_3V3` for the ~65 min AAA-swap grace |
| Dock `U104` | Level switching | **`TCE = 0` (must stay off)** | CR2032 is a primary lithium cell; charging it is unsafe (`R_BT1` is only a fault limiter) |

The RV-3028 ships with `CLKOUT` enabled at 32.768 kHz (`CLKOE = 1`, `FD = 000`), which costs about 1.6 µA. `PC14` (`RTC_CLKOUT`, module pin 2) would need that clock for the LSE in bypass mode, but no Key image uses the LSE yet. So since 2026-12-18 the Key configuration switches `CLKOUT` off in the EEPROM (`CLKOE = 0`, register `0x35` reads `0x40`), like the Dock's, whose `CLKOUT` pin is unconnected. With `CLKOE = 0` the pin is LOW. `rtc clkout 1` switches the clock on in the RAM register only (it is not stored: a power cycle or the RTC's daily EEPROM refresh switches it off again), and `rtc clkout 0` switches it off.

| # | Test | Pass |
| :--- | :--- | :--- |
| R1 | Read status, check `PORF` on first power; set the time; write the EEPROM backup settings above; read back. | Settings survive a power cycle. |
| R2 | Key: STM32 LSE in **bypass mode** from `RTC_CLKOUT`. `lse` does it in one step: `CLKOUT` on, LSE bypass started, result printed, then LSE and `CLKOUT` off again. Scope on `PC14` after `rtc clkout 1`: 32.768 kHz square wave. The 10 min comparison of the STM32 RTC against the RV-3028 needs an image that runs the STM32 RTC from the LSE; none does yet, so do it when a firmware feature needs the LSE. | `lse` prints LSE ready; 32.768 kHz on `PC14` with `CLKOUT` on, LOW with it off. |
| R3 | Key grace time: charge for ≥ 10 min, pull the AAA (USB unplugged), wait **65 min**, reinsert. | Time still valid (no `PORF`/`BSF` loss); log `VBACKUP_RTC` voltage at start and end. Fail below 60 min. |
| R4 | Dock: CR2032 in, unplug the Pico's USB for 24 h. | Time kept; drift within a few seconds per day (±1 ppm part). |
| R5 | Dock clock from a PC: send `TIME <unix_s>` / `TIME?` over the Pico's USB CDC (protocol already in `firmware/dock`). | Time set and read back. |

### 4.2a RX8900 adapter board (the final boards' clock on the empty RV-3028 pads)

The RV-3028-C7 is in short supply (quotes of ¥250 to ¥272 each on 2026-12-19), so the boards are built with `U11` and `U104` **empty**. Without a clock the Key still runs, but it locks at every wake and shows no TOTP codes, and the Dock can't stamp check-ins. The final Key uses an Epson `RX8900CE` instead, and the final Dock has a place for one (Roshan, 2026-12-22). The adapter board `rtc_adapter` (`hardware/dev_board_mod/`, 14.0 × 11.0 mm, circuit in `jlceda/spec/rtc_adapter.json`, order files in `exports/rtc_adapter/`; drawn, not ordered yet) puts that same chip (`RX8900CE:UB3`, `C46042255`) on the dev boards, with the same diode circuit as the final boards. Its crystal is inside the chip. Five wires connect the adapter to the carrier. **The firmware needs nothing set:** every image looks for the RV-3028 at `0x52` and then for an RX8900 at `0x32` (`drv::RtcChip`), and the boot line and `rtc` name the chip found. (It replaces the PCF8563 adapter of 2026-12-19, which was never built.)

**What to expect of it:** accuracy ±3.8 ppm at 0 to 50 °C, about 10 s a month, against 3 s for the RV-3028. The Key's AAA-swap hold-up is only a few minutes, not an hour, because the chip draws about 0.7 µA and stops below 1.6 V (RA4 measures it).

**Building it.** The board has seven parts, all on the part side: `U1`, `C1`, `C2`, `R1`, `D1`, `D2` and, on the Key adapter only, `SJ1` (0 Ω). `U1` has no legs: its pads are under the ceramic body, so it needs solder paste and hot air (260 °C at most). Solder it first, then the rest. **No ultrasonic bath:** it can break the crystal. Clean the flux off the short side of `U1` between pins 1 and 10 (the side facing the `INT` hole): two test pads of the crystal sit there, and Epson warns about leakage between them. `D1` and `D2` go on with their cathode bars pointing away from the wire holes, as printed. The five wire holes are along one edge; seen from the part side they read, from the right, `3V3` (square pad), `VBK`, `GND`, `SDA`, `SCL`. The `INT` hole is the single square one in the middle of the board. The names are printed on both sides, and the back also carries the `SJ1` rule.

**Wires** (thin enamelled or wire-wrap wire; the adapter's pads are labelled). The landing points are the big pads of parts next to the empty footprint, which are easier to hit than the 0.9 mm clock pads. Check each one with a continuity test to the named `U11`/`U104` pad before powering up. Positions are from `exports/carrier/carrier_100x100_cpl.csv`.

| Adapter pad | Key half | Dock half | Same net as clock pad |
| :--- | :--- | :--- | :--- |
| `3V3` | `C_U11` pad 1, the pad nearer the left socket row `J_U1L` (`VAULT_3V3`) | `C_U104` pad 1, the pad nearer `U104` (`DOCK_3V3`) | 7 |
| `GND` | `C_U11` pad 2 | `C_U104` pad 2 | 5 (and 8) |
| `SCL` | `R_I2C1` pad 2, the pad away from `J_U1L` (`K_I2C_SCL`) | `R_DI2C1` pad 2, the pad nearer `C_U104` (`D_I2C_SCL`) | 3 |
| `SDA` | `R_I2C2` pad 2 (`K_I2C_SDA`) | `R_DI2C2` pad 2 (`D_I2C_SDA`) | 4 |
| `VBK` | `C_VB1` pad 1, the pad nearer `U11` (`VBACKUP_RTC`) | `R_BT1` pad 2, the pad that has no continuity to the coin cell holder's `+` clip (`DOCK_VBACKUP`) | 6 |

`INT` needs no wire for any test here. Its one use is the Key's clock alarm wake, which is switched off; test 3.6a in §5 says where its wire goes.

**`SJ1` is the one thing that differs between the two halves.** On the **Key** it is **fitted** (0 Ω link or a solder blob): the 88 µF of `C_VB1..4` then charge through `R1`/`D1` and hold the clock up during an AAA swap. On the **Dock** it stays **open**: the CR2032 feeds the clock through `D2` only when the 3.3 V rail is off, and nothing can push current back into the cell. **A closed `SJ1` on the Dock charges a primary lithium cell.** RA5 checks it.

Where the adapter sits: on the Key half `U11` is under the STM32 chip board (15 mm between the socket rows, 8.5 mm of height), so the adapter either lies flat there on insulating tape or sits beside the sockets on longer wires.

| # | Test | Pass |
| :--- | :--- | :--- |
| RA1 | DMM from `D1`'s cathode (the end with the bar, `VDD_RTC`) to GND with the board powered, then `i2c` on each half. | **At least 2.6 V**, about 2.8 V expected (3.3 V less one diode; estimate). Until the firmware has set the chip up once, it ignores I2C below 2.3 to 2.5 V. Then `0x32` listed as RX8900, nothing at `0x52`. |
| RA2 | Boot self-test, then `rtc`. | `rtc_cfg` names the RX8900 with ext `0x02`, ctrl `0x40` and backup `0x08` (Key) or `0x0c` (Dock); `rtc_tick` counts. On first power the self-test can wait up to 3 s for the chip's oscillator; then `rtc` says the time is NOT SET, counts up from 946684800 (2000-01-01) and shows a temperature within 5 °C of the room. |
| RA3 | Set the time (`rtc set <unix>`; on the Dock product image `TIME <unix_s>`). Reset the MCU with the clock's supply kept (`NRST` on `J3` pin 4 to GND on the Key side, replug USB on the Dock with the CR2032 in). | Time kept and still "set" after the reset; `rtc_cfg` does not say "written now". |
| RA4 | **Key hold-up.** `SJ1` fitted. Charge for ≥ 10 min, pull the AAA (USB unplugged), reinsert after 1, 2, 3 and 5 min. Log the `VBACKUP_RTC` voltage at the start and at each reinsert. | Record the longest gap after which the time is still set. Estimate from the datasheet: 1.5 to 3 min (88 µF from about 2.9 V down to 1.6 V at 0.7 µA typical, 1.4 µA at most). If it is under 1 min, check `SJ1` and the `VBK` wire first. The final Key keeps the same 88 µF: Roshan accepts that a longer battery change means no 2FA codes until the next docking (2026-12-22). |
| RA5 | **Dock coin cell is never charged.** `SJ1` open. DMM across `R_BT1` (1 kΩ), USB plugged in, then unplugged. | Plugged in: **under 0.5 mV, either sign** (that is about the meter's own error). Unplugged: about 0.7 mV, cell side positive (the clock's 0.7 µA). A reading of volts with USB plugged in means `SJ1` is bridged: unplug at once. |
| RA6 | Accuracy: set the time from a PC, compare after a week (Dock: with USB unplugged for part of it, as in R4). | Within ±3 s (5 ppm is 3.0 s a week; setting and reading by hand adds up to 1 s). |

A clock that answers but does not count locks the Key (`App::on_wake()`). That rule is host-tested only: the RX8900's crystal is inside the chip, so it can't be stopped at the bench.

The adapter adds about 0.7 µA (1.4 µA at most) to the Key's sleep current (row 3.1).

### 4.3 SSD1306 OLED modules (`J_KOLED`, `J_DOLED`)

| # | Test | Pass |
| :--- | :--- | :--- |
| O1 | **Before plugging in**, check the module's pin order matches `GND, VCC, SCL, SDA` as printed next to the socket (many modules are `VCC, GND, ...`). | Matches, or the module is wired with jumper leads. |
| O2 | Init and draw a test pattern from both the Key (I2C1) and the Dock (I2C0, Pico GP4/GP5). | Readable, no I2C NACKs at 400 kHz. |
| O3 | **OLED sleep current (#6), A/B with the carrier's gate.** Vault in STOP2, Comms off, µA meter across `JP_VAULT`. Measure (a) the module sleeping (`0xAE` `DISPLAYOFF` + charge pump off), powered through `JP_KOLED` closed with `PB0` HIGH; (b) `JP_KOLED` open and `PB0` HIGH (`Q_OLED` off, module unpowered); (c) no module. | Record all three. **If (a) − (c) > 3–5 µA**, the final Key (#12) needs an OLED power switch like `Q_OLED`. (b) − (c) is the gate's own cost. With the `JP_OI2C` shunts on the I2C1 side it is probably **not** small: `R_I2C1/2` stay on `VAULT_3V3`, and an unpowered module can sink roughly 0.1–0.5 mA through its protection diodes (estimate from the 2026-12-18 review, not measured). Repeat (b) with the shunts on the I2C2 side (the firmware sets `PB13`/`PB14` to analog before it switches the OLED off): there it should be well under 1 µA. This A/B decides which pins the OLED gets on the final Key (#12). `stop2` holds `PB0` HIGH in all three (it sends the module to sleep first, which is what case (a) needs): while `PB0` is LOW, `R_OLED_PU` (100 kΩ) draws ~33 µA from `VAULT_3V3`. |

### 4.4 ATECC608B (`U12`, on the carrier)

Decision D5 (reopened 2026-12-13): the ATECC608B counts the PIN tries itself. The firmware for it is written, but it has only run on a simulated chip, so nobody knows yet if a real one does the same. How it works, the meaning of every test (P1 to P29 and CUT) and the list of hard stops are in [security/atecc_try_limit.md](security/atecc_try_limit.md). Nothing in this section has been done on a real chip yet.

| # | Test | Pass |
| :--- | :--- | :--- |
| E1 | Wake (SDA low ≥ 60 µs), read the revision with `Info` (command `atecc`). | Valid response with CRC, revision ends in `03` (608B; a 608A ends in `02`); wakes and sleeps reliably 1,000 times. |
| E2 | Read the config zone and serial number (command `atecc plan`). | Matches the factory config that the plan expects: no line `setup config would REFUSE this chip`. |
| E3 | `Random` (command `atecc rand`; before lock it returns a fixed test pattern, note it), `SHA` command (no command of its own; P15 of the spare test in E4 compares it with the STM32). | P15 PASS. |
| E4 | **Set up and lock a spare chip, then measure it.** Steps below. | The spare test ends with `OK every test passed`, `atecc cuttest` is OK after about 30 power cuts, and `atecc plan` of the real chip is as expected. Only then lock the chip of the real Key. |
| E5 | Sleep current with the chip in sleep. | Adds < 1 µA to STOP2 (datasheet sleep current is well below). |

**E4, step by step.** The two locks are permanent. A chip that is locked with a wrong setting can't be repaired, only replaced. So a spare chip goes first, and the chip of the real Key goes last.

*Which chips.* Order at least 3 to 5 loose `ATECC608B-MAHDA-T` (`C17561150`, the same type as `U12`), so that one or two can be used up. Don't take a "Trust" type (TNGTLS, TFLXTLS): these arrive already locked. The first spare is a loose chip on an adapter, or carrier B's `U12` (decision R2). A loose chip is safer: if a test fails, carrier B is not lost. It can't be on the same I2C bus as a `U12`, because both have the address `0x60`. So connect it to a U1 breakout on a breadboard: 3.3 V, GND, `PB6` = SCL, `PB7` = SDA, with a 4.7 kΩ pull-up on each of the two lines and 100 nF at the chip's supply pin, as on the carrier.

*Which image.* The normal image `key bringup` can't lock a chip. Its only command that writes to the chip is `atecc cuttest` (step 10). It works only on a chip that is already set up and has the factory key or the test key. The commands that lock are in a separate image. Build it with `knd_build.ps1 -Only key -AteccLock`; a normal build deletes it again. Use a stable supply for the whole test (bench PSU or USB), not an old AAA.

`<serial>` is the serial number that `atecc` shows after `SN` (18 characters, starts with `0123`). You type it so that you can't lock the wrong chip by mistake.

1. Flash the normal image (`knd_flash.ps1 key bringup`) and save everything to a file: `knd_rtt.ps1 key -Log atecc_spare1.txt`.
2. `atecc`: write down the revision and the serial number. `LockValue` and `LockConfig` must both be `0x55` (not locked). If not, stop: this chip can't be used.
3. `atecc plan`: reads the chip and shows which bytes would change. It changes nothing. Compare the new bytes with the table in [security/atecc_try_limit.md](security/atecc_try_limit.md) section 3. If it says `setup config would REFUSE this chip`, stop and send the output. The line `CRC of ...` must say `planned 0x8aa5`, the number for this plan. You type it in step 5. If the image shows another number, it is older or newer than this document: stop.
4. Flash the lock image: `knd_flash.ps1 key bringup-atecclock`. The script asks you to type `ATECCLOCK`. If it warns that the images are from another commit, stop, build again (`knd_build.ps1 -Only key -AteccLock`) and flash again. The warning is new and has never run. It can also miss an old image, so the CRC in step 5 is the real check. Start the log again. `knd_rtt.ps1` was changed on 2026-12-22 so that the last lines show, and has not been run since: check with `atecc` that the whole answer appears before you lock anything.
5. `atecc setup config <serial> 8aa5`: writes the config, reads it back, compares it and locks it. **Permanent.** The last word is the CRC from step 3. If it is missing, or if this image has another plan, nothing is written.
6. `atecc setup data <serial>`: fills all slots, locks them, then checks the chip: 10 HMACs that must be answered, an 11th that must be refused, and one hand-over to a test owner and back. On the simulated chip it takes about 11 s and uses 54 counts. **Permanent.** If it says `This firmware does not fit this chip yet`, one try costs more counts than we think. Keep the chip, lock no other one, do step 8 and send the output.
7. If the power fails in step 5 or 6, run the same command again. It is made for that.
8. `atecc sparetest <serial>`: runs 27 tests and prints PASS, FAIL, NOT TESTED or a value for each one, and HAND for the others. On the simulated chip it takes a bit more than a minute and uses 448 of the 2 million counts that a chip has in its life. At the end the chip has the factory key and 10 tries again. If the power fails, run it again.
9. Send the log file, also when everything is PASS. The last line says how it goes on:
   - `OK every test passed`: go on with step 10.
   - `HARD STOP`: stop here and keep the chip. No real chip may be locked. Hard stops are P1 to P8 (with P6b and P8b), P13, P14 and P23 to P29 (P28b and P28c only measure). If the line says `maybe only the firmware has to change`, the plan can still be good.
   - `NOT DONE`: at least one test got no clear answer. That says nothing against the chip. Check the wires, run step 8 again and send both outputs. Lock no other chip before it says OK.
   - `... failed that are no hard stop`: stop here too, until somebody has found out why.
10. **The cut test, only on the spare chip.** It shows if a power cut in a write can damage more than the slot that is written. No data sheet says so. Type `atecc cuttest` (the lock image and the normal image both have it). It first checks the chip, prints 8 digits and then counts.
    - While it counts, cut the supply of the whole Key at any moment. Don't cut only the chip: it would still get some power through the I2C pull-ups.
    - Power it again, start the log again (it adds to the same file), and type `atecc cuttest <8 digits>`. It says what the cut has left, repairs it and checks the chip. It must say `OK slot 2 answers ...` with the same 8 digits, and the count must never go down.
    - Do this about 30 times. The line `found:` shows where the cut fell. `half written` means that you have hit a write. `test owner` means that you were between two writes. If you never see `half written`, do more cuts.
    - Let the last run end by itself. It takes about 3 minutes with the longest command times and ends with `OK 200 hand-overs`.
    - `ERR slot 2 has CHANGED`, or an `ERR` that comes again without a cut: lock no real chip, keep this one and send the output.
    - Wear: at most 302 writes to one slot and about 32 counts for each start. The chip is made for 400,000 writes and 2 million counts.
11. If all of this is OK and the spare is carrier B's `U12`: flash `knd_flash.ps1 key app` and make a test vault. Type one wrong PIN and see `9 LEFT`. Type the right PIN, lock, and see `10 TRIES`. Take the power away for a minute and unlock again. Then use Settings, `WIPE ALL`: it must show `WIPED` without `KEEP WORDS`.
12. Now the chip of the real Key: steps 1 to 7, with its own log file. The spare test is not needed there. Don't run the cut test on it. The CRC line must show the same number as on the spare. Flash the normal image or the product image afterwards, so that no board keeps the lock image.

Before step 6 is done on a chip, the product image `key app` shows `CHIP` / `NOT SET UP` at `NEW VAULT` and makes no vault. Carrier A keeps an unlocked chip and uses `key app-dev`. That image has no try limit from the chip and is never for a real vault.

### 4.5 U2 breakout (nRF52840 Comms) and the `U9` one-way buffer (#6)

1. Only after stage 1 and §4.1 pass on that carrier: with all power off, plug the U2 breakout into `J_U2L`/`J_U2R` (pin 1 checked). Re-run stage 0 step 3 for `COMMS_3V3`, `COMMS_VBUS` and `COMMS_RX` with it in.
2. First power with `R_JMP_C` still fitted, current-limited AAA source, `key_bringup` command `comms on` (`COMMS_EN = 1`). If you'd rather not trust the STM32 yet: remove `R_JMP_C` and feed 3.3 V (limit 50 mA) into the `COMMS_3V3` side of `JP_COMMS`. Don't back-feed `U7`'s output while it is off.

| # | Test | Pass |
| :--- | :--- | :--- |
| C1 | `COMMS_EN = 1`: `TP_C33` rises. | 3.2–3.35 V, inrush doesn't pull `TP_V33` below 3.0 V (scope both). |
| C2 | `COMMS_EN = 0`: scope `TP_C33` falling. | **< 10 mV within 10 ms** (`TPS22919` 24 Ω QOD into the breakout's ~11 µF; expect about 1.5 ms). Same for `USB_EN` → `TP_CVB`. |
| C3 | SWD on the U2 breakout's `J4` with Comms on. Read FICR. | `INFO.PART = 0x52840`. If the debug port is locked (newer nRF52840 revisions keep `APPROTECT` on unless the firmware opens it), run `knd_flash.ps1 comms recover` once, then `comms bringup` **without cutting the Comms power in between**: an empty newer chip closes the port again at the next power-up. Then power-cycle and connect again. |
| C4 | **One-way buffer, powered off (invariant 1/2):** `COMMS_EN = 0`, test firmware drives `PA9` HIGH on purpose for 10 s. | `TP_C33` stays **< 10 mV** (`U9` `Ioff` stops back-powering the Comms rail); current out of `PA9` < 1 µA (measure with the µA meter in series with the `PA9` → `U9` path, or infer from `JP_VAULT` delta). Then restore normal behaviour (PA9 LOW). |
| C5 | **One-way buffer, powered:** `COMMS_EN = 1`, Vault sends `CMD_PING` frames at 115200 baud. | `COMMS_RX` (`J_LA_C` 3) is a clean copy of `VAULT_TX` (`J_LA_K` 1), 0–3.3 V, delay < 50 ns. The nRF (`P0.08`) counts frames with **0 CRC errors in 100,000 frames**. |
| C6 | No return path: with Comms powered and the nRF toggling every free GPIO, check `VAULT_TX`/`PA9` and `VAULT_3V3`. | No coupled activity on `PA9` (logic analyzer), `TP_V33` unaffected. |
| C7 | BLE advertising from `comms_bringup`, with PAIR HOST open on the Key (Key app image). Outside PAIR HOST the Key is hidden (C10). | `KEY_N_DOCK` seen in nRF Connect (phone) at ≥ 1 m. RSSI noted at 1 m. Keep hands and probe leads off the breakout's antenna end. |
| C8 | USB HID: `USB_EN = 1`, cable in `J1`. | `U10` connects `D+/D−`; the PC enumerates the nRF52840 as a HID keyboard; typing a test string works. With `USB_EN = 0` the PC sees **no device** (`U10` Hi-Z, invariant 3). |
| C9 | **BLE reconnect time (handoff 12-10 item 3):** bond a phone and a PC, then time from `MODE_BLE` to an encrypted (LESC L4) link, 20 tries per host. | Record median and worst case, and the time from connecting to encrypted: the Comms cuts a link that takes longer than 3 s (`KND_BLE_SECURE_MS`), so it should stay under 1.5 s. The Comms 8 s keystroke hold must exceed the worst case with margin; change the constant in protocols.md §2.2 if not. |
| C10 | **Hidden from strangers:** bond a phone to slot 1, switch its Bluetooth off, then use slot 1. Scan with a second phone that never paired (its Bluetooth settings, and nRF Connect with its filters off). | Settings lists nothing. nRF Connect shows at most one unnamed advert: no name, no service, flags without "discoverable", and a different address after each power-up. `CONNECT` never succeeds. |
| C11 | **Private addresses:** time the reconnect as in C9 with a phone that changes its own address (any recent iPhone or Android) and a Windows PC. Include a try more than 15 minutes after pairing, and one with all four slots bonded. | All reconnect; note the seconds. The host still lists the Key as `KEY_N_DOCK` afterwards (the Key refuses to tell its name before the link is encrypted). If only these hosts fail, suspect the resolving list (`BT_CTLR_PRIVACY`, `ble_hid.c`). |
| C12 | **No pairing outside PAIR HOST:** use slot 1, and on its phone "forget" the Key, then try to pair again. Also use a slot that has no host. | Never pairs and types nothing. Empty slot: `LED_C` blinks fast at once and nothing is on the air. |
| C13 | **One try per window:** PAIR HOST, type a wrong code. Then once more, and pair with the right code. Then open PAIR HOST and leave it alone. | Wrong code: phone disconnected, `LED_C` blinks fast, the Key's name is gone from the scan until PAIR HOST is started again. Right code: `LED_C` stays on and C10 holds again. Left alone: gone after 180 s. |
| C14 | **Program flash is read-only:** build the bring-up image with `-DCONFIG_KND_FLASH_TEST=y` added and read RTT after power-up. | `flash test: ... PASS`, either "write ignored" or a fault stop right after "writing". `WROTE CODE FLASH` = fail. Copy that `zephyr.hex` over `firmware/out/comms/knd_comms_bringup.hex` and flash it with `knd_flash.ps1 comms bringup`, which also keeps the debug port open. Afterwards the normal image must still flash as usual. |
| C15 | **Settings still save:** pair a host, cut the power for a minute, use the slot. Then hard-wipe the Key and use it again. Once more, but pull the battery while the screen still hangs on `YES`. | Reconnects without pairing. After the wipe the slot is empty (fast blink), also when the battery came out halfway: the next start finishes it. |
| C16 | **Release image, once, on a chip that may be erased:** first `knd_flash.ps1 comms bringup`, so the lock has to work from the "open" setting (`UICR.APPROTECT` at `0x10001208` reads `0xFFFFFF5A` on a newer chip, `0xFFFFFFFF` on an older one). Then `comms app-release`, power-cycle, and try to connect over SWD. Then `comms recover` and `comms bringup` without cutting the power in between. | It works like the app image, SWD can't read the chip. `recover` erases it and bring-up flashes again; power-cycle and check that SWD still answers. Note the chip's build code (`FICR INFO.VARIANT`): older and newer chips are locked in different ways. |

### 4.6 Raspberry Pi Pico Dock

| # | Test | Pass |
| :--- | :--- | :--- |
| D1 | Blank Pico enumerates `RPI-RP2` (stage 1.11). `picotool info -a`. | Flash size **2 MB**, JEDEC ID `EF 40 15` (`W25Q16JV`). |
| D2 | Copy `dock_bringup.uf2` from `firmware/out/dock-pico/` (built with `KND_DOCK_BOARD=pico`). USB CDC console prints a banner. `LED_D` on the carrier (GP17, active low) blinks. | Banner seen. The Pico's own LED (GP25) stays on while the firmware runs. |
| D3 | BOOTSEL held at power-up. | Enters `RPI-RP2` even with firmware present. |
| D4 | SWD on the Pico's debug pads (solder a 3-pin header pointing up) with the second probe. Optional. | Connects and halts (useful later for debugging). |
| D5 | Buttons GP15/GP16 (carrier `SW_RST`/`SW_MSC`). | Clean events through `ButtonDecoder` (short / 1 s hold). |
| D6 | I2C0 scan (GP4/GP5). | `0x52` (RV-3028) or `0x32` (RX8900 adapter, §4.2a), plus `0x3C` with the OLED. With `U104` empty and no adapter: `0x3C` only. |
| D7 | QSPI flash: erase/program/read the staging region (**`0x1EC000`** on the Pico), power-cut during a chunk write, reboot. | Staged data and chunk bitmap survive as designed in `firmware/dock` (`storage.hpp`). Nothing below `0x1EC000` is touched. |

### 4.7 microSD (`J102`, SPI1 on GP10–13, CD on GP14)

| # | Test | Pass |
| :--- | :--- | :--- |
| S1 | Card detect: insert/remove. | GP14 low with a card, one event per insert. |
| S2 | **Hot-plug droop:** scope `DOCK_3V3` while inserting a card with the Dock running. | No brown-out reset; droop recorded (`C_SD1` 10 µF + `C_SD2` 100 nF at the socket and `C_D3V3` 10 µF, fed from the Pico's regulator through `R_JMP_D`). |
| S3 | SPI init at 400 kHz, then raise the clock (12.5 / 25 MHz). | All cards in §1 initialise; record the highest clock with 0 CRC errors. Run it with `JP_SDPU` closed (47 kΩ pull-ups on the unused `DAT1`/`DAT2` lines), then once with it open, and note any card that only works with the pull-ups. |
| S4 | FAT32: write a 63,712 B `vault_<gen>_<hash>.enc`, read it back, compare SHA-256; repeat 100×; also on a nearly full card. | 100/100 match; the Dock firmware's save path (write → read back → SHA check) passes. |
| S5 | Pull the card in the middle of a write. | No corrupted older files; firmware reports the failure and retries (`kSaveRetryMs`). |
| S6 | SDXC (64 GB, exFAT from the factory). | Rejected with a clear message (decision R6: FAT32 only). |

---

## 5. Stage 3: sleep currents and whole-board checks (#6)

Fit the OLED only where the step says so. Remove `R_JMP_V` (and `R_JMP_C` for 3.3) with the iron and put the µA meter across the jumper pins. Since 2026-12-18 every Key image drives `PB0` HIGH (and sets `PB13`/`PB14` to analog) before it enters STOP2, so `oled pwr 0` is no longer needed before a STOP2 reading. If a reading is about 33 µA too high, check `PB0` first: while it is LOW, `R_OLED_PU` alone draws that much (see O3).

| # | Measurement | Pass |
| :--- | :--- | :--- |
| 3.1 | `VAULT_3V3` load in STOP2 (wake armed on the three buttons `PA0`/`PA1`/`PA4`, Hall `PA7` and USB `PA5`; Comms off; `PB0` HIGH; clock alarm wake off, as built), OLED **unplugged**, across `JP_VAULT`. | **< 6 µA** (2026-12-18 estimate about 4 µA: STOP2 ~1.3 µA, Hall `DRV5032FA` 1.6 µA, `TS3USB221E` ~1 µA, RV-3028 0.05 µA with `CLKOUT` off, ATECC sleep). `CLKOUT` adds ~1.6 µA when it is on: if the reading is near 5.6 µA, check that `rtc` shows clkout `0x40`. The boost's own current, its feedback divider and the two `LM66100` sit before `JP_VAULT` and are not in this reading; 3.4 includes them. |
| 3.2 | Same with the OLED plugged in and sleeping. | See O3. |
| 3.3 | Comms idle across `JP_COMMS`, `COMMS_EN = 0`, U2 breakout fitted. | **At the meter's floor** (< 0.1 µA on a PPK2). |
| 3.4 | Whole Key half from the AAA side at 1.2 V (PPK2 as source), STOP2. | **About 30–40 µA expected** (hardware_architecture.md §2.3, 2026-12-18 estimate: ~10 µA on the 3.27 V rail including the boost and its 4.5 µA feedback divider, times about 3 to 4 for the step-up from 1.2 V). Record it; look for a fault above ~60 µA. The earlier ≤ 15 µA limit was based on a budget that left these out. |
| 3.5 | Active currents: UI on (OLED ~25 % lit), flash write, Comms on + BLE advertising, IR TX (docked). Also the AAA current with USB in while the STM32 runs (1.7). | Within ~30 % of the §2.3 budget table; record all. |
| 3.6 | Wake sources from STOP2. `stop2`, then in turn: Up (`PA0`), Enter (`PA1`), Down (`PA4`), `PA7` (Hall, magnet on and off), `PA5` (USB plugged and unplugged). | Each wakes the Vault and `stop2` names it (`woke: Up`, `Enter`, `Down`, `Hall`, `VBUS`); no spurious wakes in 1 h. In the product image a button wake also needs the 0.8 s hold. |
| 3.6a | **Clock alarm wake** (switched off in the product image; needs a clock chip and one extra wire, see below). `rtc alarm 10`, then `stop2`, and touch nothing. | After about 10 s: `woke: RTC alarm`. Then `rtc alarm` shows `PC13 (INT) reads HIGH`. Skip while no clock is fitted. |
| 3.6b | **An open vault locks while the Key sleeps** (the STM32's own sleep timer, no clock chip needed; host-tested only so far). First the timer alone, in `key_bringup`: `stop2 10`, then `stop2 100`, and touch nothing. Then the product image: open the vault, put the Key down undocked with Comms off, touch nothing for 4 min, current meter across `JP_VAULT`. See below. | `woke: timer` after 9.7–10.4 s and 97–104 s at room temperature (94–109 s for the second one over the chip's whole temperature range), and `sleep timer: ran out`. Product image: display off at 30 s, one short wake with the display dark at 2 min (up to 4 s off at room temperature, more when very cold or hot), then STOP2 for good at the 3.1 current. |
| 3.7 | Reset/boot state of every security GPIO (logic analyzer + DMM over 20 power cycles): `COMMS_EN`, `USB_EN`, `PA9`, `PB10`, `PA3`, `PB0`. | `COMMS_EN`/`USB_EN` never pulse high; `PB10` is open-drain (Hi-Z) when undocked; `PA3` is analog while `IR_RX_PWR = 0 V`; `IR_PWR` and `IR_RX_PWR` stay < 10 mV without the magnet (invariant 5). `PB0` is driven HIGH at reset (OLED off). It goes LOW when the firmware starts the display, 50 ms before the first I2C transfer (the wait is `kOledPowerUpMs`, an assumption until V12), and it is HIGH again whenever the Key is in STOP2. `PB13`/`PB14` are analog whenever `PB0` is HIGH. |

**Lock while asleep (3.6b).** The millisecond clock stands still in STOP2, so since 2026-12-22 a Key that goes to sleep with the vault open sets the STM32's `LPTIM1` (on the internal 32 kHz `LSI`) for the moment the next lock is due, wakes, locks and sleeps on without a timer.

- **On the current meter:** STOP2 level after 30 s, one pulse of roughly 0.1 s at 2 min, STOP2 level again. The second level should be lower than the first, because the `LSI` and the timer are off: by about 0.1–0.5 µA (estimate: `LSI` 0.11 µA typical, and about 0.4 µA for `LSI` + RTC in STOP2 in the datasheet of the similar STM32L412). With a clock chip there can be two or three pulses within the last few seconds: the chip counts whole seconds, and the Key sets the timer again for the rest. A Key that never pulses did not start the timer and must have locked at 30 s; one that goes on pulsing after that is a fault.
- **In the log (RTT build):** the probe can't read a chip in STOP2, so wait 4 min, wake the Key with a button and then read RTT. Expect `lock due in ~90000 ms: sleep timer set` and `woke by the sleep timer: vault locked`. `sleep timer FAILED` means that the `LSI` or `LPTIM1` did not start; the Key is safe then, but locks at 30 s. The PIN screen alone proves nothing: without a clock chip any wake locks.
- **Also try:** a short press at about 1 min. The display stays off; with a clock chip the lock still comes at 2 min, without one it comes at this press.

When set A has passed stages 0–3, repeat stages 0–3 on carrier B (it should be quicker), then move to #7.

**Clock alarm wake (3.6a).** Roshan, 2026-12-19: the firmware can wake the Key from the clock chip's alarm, but this stays switched off until a clock is fitted and the wake has been tested. Three things are needed:

1. **A clock chip** on the Key half: an RV-3028 on `U11`, or the RX8900 adapter (§4.2a).
2. **One wire from the clock's `INT` pin to `PC13`.** The carrier does not connect `INT`. `PC13` is pin 1 of the STM32 board's left header (`J1` pin 1, socket `J_U1L` pin 1, the pin next to `PC14`); the carrier does not use it, and it is one of the STM32's wake-up pins (WKUP2). The RX8900 adapter has a hole named `INT` for this wire. On an RV-3028 it is pad 2 of `U11`, a 0.9 mm pad under the STM32 board, which is hard to reach: a future carrier should route it. `INT` is open-drain; the STM32's own pull-up on `PC13` is used, so no resistor is needed.
3. **The switch.** In the bring-up image `rtc alarm <seconds>` (1 to 4095) starts the chip's countdown timer and makes the next `stop2` listen on `PC13`; `rtc alarm 0` cancels; `rtc alarm` alone shows whether the timer has run out and what `PC13` reads. In the product image the switch is `board::kRtcAlarmWake` in `firmware/vault/include/knd/vault/board_rev_a.hpp` (`false`). While it is off, `PC13` stays Analog and adds nothing to the sleep current.

Both chips only pull `INT` LOW for 7.8 ms, too short to see with `rtc alarm`; to check the wire without a sleep, put the logic analyzer on `PC13` and start `rtc alarm 5`. `PC13` then sits HIGH and goes LOW for 7.8 ms after about 5 s. The shell keeps the STM32's pull-up on `PC13` on while an alarm is set, so this check needs no resistor either. The RV-3028 pulses once, the RX8900 again every `<seconds>` until the alarm is cancelled (`rtc alarm 0`, or `stop2` after the wake). **Still open:** what the product should use an alarm wake for. Nothing in the product image starts an alarm yet; with the switch on, a wake from one only clears it and the Key goes back to sleep.

---

## 6. Test firmware needed

**Done 2026-12-12** (before the boards, see [day_one_checklist.md](day_one_checklist.md)): `firmware/bringup/` holds `key_bringup` and `dock_bringup` (shell + boot self-test, IR calibration modes), and the Comms bring-up is `firmware/comms/zephyr/bringup.conf`. Bring-up firmware is throwaway-quality but kept in the repo (decision R4: `firmware/bringup/`), so results can be reproduced. It reuses the pin maps that already exist (`firmware/vault/include/knd/vault/board_rev_a.hpp`, `firmware/dock/include/knd/dock/board_rev_a.hpp`), which match the carrier. The chip drivers were written on 12-11 and are untested on silicon until the boards arrive.

Builds for this set: the Key images are the same as for Rev A. Since 2026-12-18 they hold `PB0` HIGH at reset and in STOP2, drive it LOW while the display is in use, and find the OLED on I2C1 or I2C2 by themselves. The Dock images must be the Pico build (`KND_DOCK_BOARD=pico`, files in `firmware/out/dock-pico/`, flash with `-Dock pico`): data at `0x1EC000`, `LED_D` on GP17. The Comms image `knd_comms_reva` fits the U2 breakout as it is: `P0.08` RX, `P0.13` LED, `P0.18` reset, USB, and the 32 kHz clock from the internal RC (the breakout's `Y1` isn't fitted, and the Rev A build doesn't use one either).

| Image | Target / toolchain | Console | Contents |
| :--- | :--- | :--- | :--- |
| `key_bringup` | STM32L431, `arm-none-eabi-gcc` + CMake (same toolchain file as Phase B), LL drivers or bare registers | **RTT** over SWD, plus OLED | Command shell: `led`, `btn`, `adc`, `i2c` (scan), `rtc` / `rtc set` / `rtc fix` (EEPROM) / `rtc clkout 0/1` / `rtc alarm [s]` (3.6a), `lse` (R2), `atecc` / `atecc rand` / `atecc plan` (these only read), `atecc cuttest` (writes, spare chip only; the lock commands are in a separate image built with `KND_ATECC_LOCK`, §4.4), `oled` (test pattern), `oled pwr 0/1`, `oled bus`, `comms on/off`, `usb on/off`, `ping N` (115200 frames to Comms), `pa9 high` (test C4 only), `trng`, `flash erase/prog/time`, `pbkdf2 N`, `stop2 [s]` (3.1, 3.6; with seconds it wakes itself, 3.6b), `ir ...` (see the #7 plan) |
| `comms_bringup` | nRF52840, Zephyr / nRF Connect SDK (`firmware/comms/zephyr/` cut down) | `LED_C` blink codes; counters readable over SWD (RTT) | UART RX on `P0.08` at 115200 with the real frame parser and a good/bad frame counter; BLE advertising + LESC bond with a fixed passkey; USB HID keyboard that types a test string; GPIO toggle mode for C6 |
| `dock_bringup` | RP2040 (Pico), Pico SDK | **USB CDC** (`stdio_usb`) | Shell: `led`, `btn`, `i2c scan`, `rtc ...`, `oled test`, `flash id/erase/prog`, `sd init/write/read/bench`, `time` (same `TIME` lines as the real firmware), `ir ...` |
| `ir_cal` | Modes inside `key_bringup` and `dock_bringup` | Dock CSV over USB CDC | Pattern generator and bit-error counter, see [ir_calibration_plan.md](ir_calibration_plan.md) §4 |

Measurements the firmware plans are waiting on (copy results into [agent_handoff.md](agent_handoff.md) when done): PBKDF2 time (V10), flash ECC NMI on torn writes (V9), flash erase/program times (V8), BLE reconnect time (C9), OLED sleep current (O3), STOP2 current (3.1), RV-3028 grace time (R3), AAA current with USB in (1.7).

---

## 7. Pass criteria for closing #6

All of: 1.1–1.9, 1.11, 3.1, 3.3, 3.4, 3.7, C1–C2, C4, C8 (the `USB_EN = 0` half), and O3 recorded on **both carriers**. Anything that fails gets a GitHub issue or a note on #12/#13 (final boards) before #6 is closed. The checks under [Deferred to the final boards](#deferred-to-the-final-boards) go to #12/#13/#14 and don't block #6.

---

## 8. Decisions for Roshan

| # | Question | Recommendation |
| :--- | :--- | :--- |
| R1 | Power the carrier alone first, and plug in the U2 breakout only after stage 1 and §4.1 pass? (On Rev A this was "reflow `U2` after the power tests".) | Yes: a power fault then can't reach either MCU, and the OVP tests run without them. |
| R2 | Which ATECC608B is the "spare" for the permanent lock (D5)? | Carrier B's `U12` after carrier A passes stage 2, or a loose `ATECC608B-MAHDA-T` + UDFN-8 adapter. The loose chip is safer (§4.4). |
| R3 | Which debug probes and scope do you have? | 2× Raspberry Pi Debug Probe covers all three chips with RTT; a PPK2 makes the µA tests much easier. |
| R4 | Keep bring-up firmware in the repo (`firmware/bringup/`)? | Yes, so the measurements can be reproduced on carrier B and later on #12/#13. |
| R5 | How many of each board to assemble? | 2 carriers, 2 U1 and 2 U2 breakouts (JLC assembles at least 2); the bare PCBs left over are spares. More breakouts are cheap if you want swap-in spares. Confirm when ordering. |
| R6 | microSD format support on the Dock: FAT32 only (cards up to 32 GB), or exFAT too? | FAT32 only for v1; tell the user to use an SDHC card, or reformat larger cards to FAT32. |

### Decisions (Roshan)

- **2026-12-12:** R1–R6 as recommended: `U2` reflow after the power tests (now: U2 breakout after the power tests), board B's `U12` is the lock spare (now carrier B's), 2× CMSIS-DAP probes, bring-up firmware in `firmware/bringup/`, 2 assembled boards, microSD FAT32 only.
- **2026-12-15:** order only the modular set; Rev A is not ordered. R5 quantities to confirm at order time.

## 9. Results tables (fill in at the bench)

| Step | Set A | Set B | Date | Notes |
| :--- | :--- | :--- | :--- | :--- |
| 1.1 `TP_V33` @ 1.2 V | | | | |
| 1.4 cold start @ 0.90 V / dropout V | | | | |
| 1.5 ride-through ms | | | | |
| 1.6 `TP_V33` on USB | | | | |
| 1.7 AAA current with USB in, idle / active µA | | | | |
| 1.8 OVP trip V (`U15`) | | | | |
| 1.9 hot-plug peak V (9 / 12 / 20 V) | | | | |
| 1.11 `DOCK_3V3` V | | | | |
| 3.1 STOP2 µA (no OLED) | | | | |
| O3 OLED sleep µA: (a) powered / (b) gated off / (c) none | | | | |
| 3.3 Comms idle µA | | | | |
| 3.4 AAA-side sleep µA | | | | |
| C2 QOD fall time | | | | |
| C9 BLE reconnect median / worst | | | | |
| R3 RTC grace min | | | | |
| V8 page erase / program ms | | | | |
| V10 PBKDF2 16,384 it ms | | | | |
| E4 spare chip: serial / counts per HMAC (P1) / hard stops | | | | |
| S3 max SD SPI clock | | | | |
