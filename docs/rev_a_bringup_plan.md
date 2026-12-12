# Rev A Dev Board Bring-Up Plan (#5 hand assembly, #6 power and invariants)

Status: **plan, not run yet** (written 2026-12-11; boards not ordered, expected early January 2027).
IR link tuning and the Hall interlock on the snapped halves are in [ir_calibration_plan.md](ir_calibration_plan.md) (#7).

Sources: [pin_connections_netlist.md](pin_connections_netlist.md), [dev_board_guide.md](../hardware/dev_board/dev_board_guide.md), `hardware/dev_board/fab/key_n_dock_dev.net` (KiCad netlist, used to check pin numbers), [hardware_architecture.md](hardware_architecture.md), [protocols.md](protocols.md), [key_firmware_plan.md](key_firmware_plan.md) and the open items in [agent_handoff.md](agent_handoff.md).

Ground rules for the whole bring-up:
- Work on **board A** first. Keep **board B** as an untouched reference until board A has passed stage 3, so a design fault found on A can be fixed on B before B is powered.
- Every powered step uses a **current-limited** source. Note the current at every step; an unexpected jump is the first sign of a fault.
- Record every measurement in the results tables (§9). A step passes only when its numbers are written down.
- **Never set STM32 RDP Level 2** on a dev board (it permanently locks SWD). Stay at RDP Level 0 for all of bring-up. Never write nRF52840 `APPROTECT` from test firmware.
- The ATECC608B config and data zone locks are **permanent**. Lock only on the chosen spare (decision R2), never on board A.

---

## 1. Equipment

| Item | Used for | Notes |
| :--- | :--- | :--- |
| Bench PSU, 2 channels, 0–20 V, current limit with mA resolution | AAA input (0.7–1.5 V), USB-C OVP tests (5–12 V, 20 V optional) | Must be able to limit at 20–100 mA |
| µA current meter: **Nordic PPK2** (recommended) or µCurrent Gold + DMM | STOP2 sleep, Comms idle, OLED sleep, AAA-side total | PPK2 can also be the 1.2 V AAA source in source-meter mode and logs current over time |
| DMM with diode test and continuity | Unpowered checks, rail voltages | |
| Oscilloscope, 2+ channels, ≥ 50 MHz | Boost start-up, QOD discharge, OVP trip, hold-up, IR analog waveforms (#7) | 10× probes with short ground springs for `TP_KIRA`/`TP_DIRA` |
| USB logic analyzer, 8 ch, ≥ 24 MS/s (sigrok/PulseView or Saleae) | `J_LA_K`, `J_LA_C`, `J_LA_D`: UART, I2C, SPI, IR TX/RX | |
| Debug probes: ST-Link V2/V3 (STM32), J-Link EDU Mini **or** Raspberry Pi Debug Probe (CMSIS-DAP: STM32 + nRF52840 + RP2040) | SWD flash and RTT console | The Key STM32 has no USB or debug UART, so test output goes over **SEGGER RTT** through SWD (decision R3) |
| USB-C power meter (inline) | `J1`/`J101` current and voltage | |
| USB-C female breakout + male-to-male cable, or a USB-C plug breakout | Feeding the bench PSU into `J1`/`J101` for OVP tests | CC pins: the board has 5.1 kΩ pull-downs, so a plain plug breakout works |
| USB-C PD trigger board (9/12/15/20 V) | Realistic "rogue charger" OVP test | |
| Hot plate (or hot air), `Sn42/Bi58` 138 °C paste, flux, IPA, stencil or syringe | `U2` hand reflow (#5) | 165–172 °C peak |
| Soldering iron, 0603 resistor kit (100 Ω–100 kΩ), solder wick | Headers, `R_JMP_*` removal, threshold resistor swaps | |
| Microscope or 10× loupe | Inspection before power, `U2` joints | |
| 2× (+1 spare) 0.96" SSD1306 I2C OLED modules | `J_KOLED`, `J_DOLED` | **Check module pin order** against `GND, 3V3, SCL, SDA` before plugging in |
| JST-PH 2P AAA holder, Eneloop AAA (fresh and part-flat), CR2032 | Real-battery tests | |
| microSD cards: 2 GB SD, 8 GB and 32 GB SDHC, 64 GB SDXC; 2+ brands | Dock storage tests | |
| N52 disc magnets Ø5 × 2 mm (spares), calipers | Hall interlock (also #7) | |

---

## 2. Stage 0: before any power (both boards, unpowered)

1. **Visual inspection** under magnification against `hardware/dev_board/fab/layers/top_assembly.png`: polarity of `D1`, `D101`, `LED_*`, `U*` pin-1 marks, no bridges on `U101` (QFN-56), `U10` (UQFN-10), `U9` (1 × 1.5 mm DFN), `U12`.
2. **`U9` clone check.** `C7598677` is UMW's SN74LVC1G125DRYR, not TI ([agent_handoff.md](agent_handoff.md), datasheet entry). Compare UMW's pinout pin by pin with TI's DRY pinout. The schematic uses: 1 = `OE#` (GND), 2 = `A` (`VAULT_TX_BUF`), 3 = GND, 4 = `Y` (`COMMS_RX`), 5 = NC, 6 = `VCC` (`COMMS_3V3`). With the DMM in diode mode, check that pin 1 and pin 3 read 0 Ω to `GND` and that `COMMS_RX` is not shorted to `VAULT_TX`.
3. **Rail-to-ground resistance** (DMM, both polarities, write both values): `AAA_VIN`, `BOOST_3V3`, `VAULT_3V3` (`TP_V33`), `COMMS_3V3` (`TP_C33`), `COMMS_VBUS` (`TP_CVB`), `USB_VBUS_RAW`, `USB_5V`, `VBACKUP_RTC`, `IR_PWR` (`Q4` drain), `IR_RX_PWR` (`C_U14`), `DOCK_VBUS_RAW`, `DOCK_5V`, `DOCK_3V3`, `DOCK_1V1`, `DOCK_VBACKUP`. Pass: none below ~100 Ω (large caps charge up during the reading; wait for it to settle). Board A and B should read alike; a rail that differs is a fault.
4. **Moat check (invariant 1).** Continuity between every Comms-side net and every Vault-side net must be open: in particular `COMMS_RX`↔`VAULT_TX`, `COMMS_3V3`↔`VAULT_3V3`, `COMMS_VBUS`↔`USB_5V`. `TP_CGND`↔`TP_KGND` is expected to be 0 Ω (shared `GND`).
5. **Seam check.** `GND` (Key) to `DOCK_GND` should be open; the halves share no net.
6. **Fit headers** (`J_SWD_V`, `J_SWD_C`, `J_SWD_D`, `J_LA_K`, `J_LA_C`, `J_LA_D`, `J_KOLED`, `J_DOLED`, `JP_VAULT`, `JP_COMMS`, `J_AAA`, test posts). Do **not** reflow `U2` yet (stage 1 runs without it, so a power fault can't kill the module).

---

## 3. Stage 1: power rails and protections (#6), Key half, no `U2`, no OLED, blank STM32

The STM32 is blank, so `COMMS_EN`/`USB_EN` stay low through their 100 kΩ pull-downs and `PB10` is Hi-Z. That is the state the invariants must hold in.

| # | Step | Expected / pass |
| :--- | :--- | :--- |
| 1.1 | PSU 1.2 V, limit 100 mA, into `J_AAA` (pin 1 = `AAA_VIN`). Watch input current while it starts. | `TP_V33` = **3.20–3.36 V** (3.28 V nominal: `0.8 × (1 + 310k/100k)`). Input current settles (a blank STM32 draws a few mA). No hiccup. |
| 1.2 | Scope `TP_V33` at power-on. | Monotonic rise, no repeated restart. Ripple in PFM: note the value (expect tens of mV). |
| 1.3 | `TP_C33`, `TP_CVB`, `IR_PWR`, `IR_RX_PWR` with the DMM. | **< 10 mV** each (invariants 2 and 5). |
| 1.4 | Repeat 1.1 at **0.90 V** cold start into the 88 µF bank. | Reaches regulation, no hiccup loop. Then lower the PSU slowly and note where `TP_V33` falls out of regulation (record; spec allows running below 0.9 V after start). |
| 1.5 | Ride-through: load `VAULT_3V3` with ~550 Ω (≈ 6 mA, a flash write), cut the AAA input, scope `TP_V33`. | `VAULT_3V3` stays **≥ 1.8 V for ≥ 15 ms** (hardware_architecture.md §2.3 says the 88 µF bank rides through > 15 ms of cell bounce). |
| 1.6 | **USB fallback:** AAA removed, 5 V into `J1` through the USB power meter. | `TP_V33` ≈ 3.3 V (via `ETA7014` → `XC6206` → `LM66100 #2`). `TP_C33` and `TP_CVB` **< 10 mV** (invariant 3: no USB bypass to Comms). `PA5`/`VBUS_SENSE` ≈ 2.5 V. |
| 1.7 | AAA (1.2 V) **and** USB together, then pull each in turn. | No glitch on `TP_V33` below 3.0 V on either pull. The PSU on `AAA_VIN` shows no reverse current (the voltage at `J_AAA` must not rise above the PSU setting). |
| 1.8 | **OVP, slow ramp:** PSU into `J1` through the breakout, limit 100 mA, ramp 5.0 → 6.5 V in 0.1 V steps; measure `USB_5V` (`U15` OUT). | `USB_5V` follows the input, then drops to 0 V at the trip point. Pass: trip **5.5–6.0 V** (5.73 V nominal). Ramping back down re-enables output. |
| 1.9 | **OVP, hot plug:** PSU preset to 9 V, then 12 V (and the PD trigger board at 9/12/15/20 V), plug in while scoping `USB_5V`. | `USB_5V` peak **< 6.0 V** (TPS22919 abs max) and settles at 0 V. `TP_V33` stays powered from the AAA if fitted. Afterwards, 5 V still works (1.6 passes again). |
| 1.10 | Repeat 1.8 and 1.9 on the Dock: `J101` → `DOCK_5V` (`U106` OUT). | Same pass limits. `DOCK_3V3` stays ≤ 3.4 V throughout. |
| 1.11 | **Dock power:** 5 V into `J101`. | `DOCK_5V` ≈ 5 V, `DOCK_3V3` 3.25–3.35 V, `DOCK_1V1` 1.05–1.15 V (RP2040 internal regulator). Blank flash makes the RP2040 boot ROM enumerate as USB mass storage **`RPI-RP2`** on the PC. |

If 1.1 fails: stop, check `U3` orientation and the pin map. Note: the TI datasheet's DRV pinout is 1 = GND, 2 = VOUT, 3 = FB, 4 = EN, 5 = SW, 6 = VIN, 7 = EP; the KiCad symbol and netlist match this (the pin numbers in the netlist doc were wrong and are fixed in this PR).

---

## 4. Stage 2: per-chip smoke tests

Each chip gets a pass/fail list. The test firmware that drives them is listed in §6. Run in this order, since later chips need earlier ones (the STM32 switches the Comms rail on; the OLED shows results).

### 4.1 STM32L431 Vault (`U1`), board A

| # | Test | Pass |
| :--- | :--- | :--- |
| V1 | SWD connect on `J_SWD_V` (connect under reset). Read `DBGMCU_IDCODE`. | DEV_ID = `0x435` (STM32L43x/L44x). Option bytes: RDP = Level 0, `nBOOT0`/`nSWBOOT0` as the firmware expects (boot from main flash with `BOOT0` pulled low). |
| V2 | Flash `key_bringup` (§6). RTT console prints a banner. `LED_V` (`PB12`, active low) blinks. | Banner seen, LED blinks at the expected rate on HSI16 (checks the clock tree). |
| V3 | Buttons `PA0`/`PA1`/`PA4`: press each, long-press each, Up+Down together. | Each press reported once, no bounce events with the RC + 30 ms software debounce. `PA0`/`PA1` wake from STOP2. |
| V4 | ADC `PA6`: PSU at 0.90 / 1.05 / 1.20 / 1.50 V on `J_AAA`. | Reading within **±20 mV** of the DMM at `J_AAA` (after the 10 kΩ/100 nF filter). The firmware's `≥ 1050 mV` flash-write gate switches at the right point. |
| V5 | `PA5` `VBUS_SENSE` EXTI: plug/unplug `J1`. | One edge per plug/unplug. |
| V6 | I2C1 scan (`PB6`/`PB7`) with the OLED unplugged, then plugged. | `0x52` (RV-3028) and `0x60` (ATECC608B) without the OLED; `0x3C` added with it. Logic analyzer on `J_LA_K` 4–5: rise time < 1 µs at 100 kHz (the OLED module's own pull-ups add to `R_I2C1/2`; note the combined value). |
| V7 | TRNG: read 1 MB, run a quick health check (no stuck words, byte histogram flat). | TRNG ready, no seed/clock errors. |
| V8 | Flash: erase/program/read-back a page in bank A and bank B; time a page erase and a 2 KB program. | Correct data; record times (used by the Restore ACK timing in #7). |
| V9 | **Torn-write ECC (handoff #8 item 9):** cut power during a double-word program (bench PSU switched by a GPIO-driven MOSFET or a manual pull during a long program loop), reboot, read the torn double-word. | NMI fires with `FLASH_ECCR.ECCD`; the handler clears it and the read is skipped; no HardFault. Repeat ≥ 20 cuts. |
| V10 | **PBKDF2 timing (handoff #8 item 4, key_firmware_plan §4):** run 16,384 iterations at the production clock. | Record ms. Target ≤ ~1 s unlock; adjust the iteration count if not. |
| V11 | `PA9` and `COMMS_EN` (`PB1`), logic analyzer `J_LA_K` 1–2, across reset and boot. | `PA9` is LOW whenever `COMMS_EN = 0`, including during reset and before the firmware configures the pins (invariant 2). |

### 4.2 RV-3028-C7 RTC (`U11` Key, `U104` Dock)

Important: **from the factory the RV-3028 has backup switchover disabled (`BSM = 00`) and the trickle charger off (`TCE = 0`)** (RV-3028-C7 Application Manual, EEPROM Backup register `0x37`). As delivered, the Key's `VBACKUP_RTC` caps never charge and the Dock's CR2032 is never used. The bring-up firmware must write the EEPROM once:

| Board | `BSM` | `TCE` / `TCR` | Why |
| :--- | :--- | :--- | :--- |
| Key `U11` | Level switching (or direct; pick the one with lower backup current, test both) | **`TCE = 1`**, `TCR` = 3 kΩ (default) | Charges `C_VB1..4` (88 µF) from `VAULT_3V3` for the ~65 min AAA-swap grace |
| Dock `U104` | Level switching | **`TCE = 0` (must stay off)** | CR2032 is a primary lithium cell; charging it is unsafe (`R_BT1` is only a fault limiter) |

`CLKOUT` is enabled at 32.768 kHz by default (`CLKOE = 1`, `FD = 000`), which is what `PC14` (`RTC_CLKOUT`) needs on the Key. The Dock's `CLKOUT` pin is unconnected; disable it there to save current.

| # | Test | Pass |
| :--- | :--- | :--- |
| R1 | Read status, check `PORF` on first power; set the time; write the EEPROM backup settings above; read back. | Settings survive a power cycle. |
| R2 | Key: STM32 LSE in **bypass mode** from `RTC_CLKOUT`. Measure the STM32 RTC against the RV-3028 over 10 min. | LSE ready; no drift between the two. |
| R3 | Key grace time: charge for ≥ 10 min, pull the AAA (USB unplugged), wait **65 min**, reinsert. | Time still valid (no `PORF`/`BSF` loss); log `VBACKUP_RTC` voltage at start and end. Fail below 60 min. |
| R4 | Dock: CR2032 in, unplug USB for 24 h. | Time kept; drift within a few seconds per day (±1 ppm part). |
| R5 | Dock clock from a PC: send `TIME <unix_s>` / `TIME?` over USB CDC (protocol already in `firmware/dock`). | Time set and read back. |

### 4.3 SSD1306 OLED modules (`J_KOLED`, `J_DOLED`)

| # | Test | Pass |
| :--- | :--- | :--- |
| O1 | **Before plugging in**, check the module's pin order matches `GND, 3V3, SCL, SDA` (many modules are `VCC, GND, ...`). | Matches, or the module is wired with jumper leads. |
| O2 | Init and draw a test pattern from both the Key (I2C1) and the Dock (I2C0). | Readable, no I2C NACKs at 400 kHz. |
| O3 | **OLED sleep current (#6):** Vault in STOP2, OLED sent `0xAE` (`DISPLAYOFF`) + charge pump off; measure across `JP_VAULT` with and without the module plugged in. | Record the difference. **If > 3–5 µA**, flag #12 to add the `AO3401A` OLED power switch (as in the #17 carrier's `Q_OLED` on `PB0`) or bypass the module LDO. |

### 4.4 ATECC608B (`U12`)

Decision D5: v1 uses HMAC binding only, and the permanent config lock is tried on a spare chip first.

| # | Test | Pass |
| :--- | :--- | :--- |
| E1 | Wake (SDA low ≥ 60 µs), read the revision with `Info`. | Valid response with CRC; wakes and sleeps reliably 1,000 times. |
| E2 | Read the config zone and serial number. | Matches the documented factory config. |
| E3 | `Random` (before lock it returns a fixed test pattern; note it), `SHA` command. | SHA matches a known vector. |
| E4 | **On the spare only (decision R2):** write the planned slot config, lock config, write the HMAC secret, lock data; run the `IHardwareBinder` HMAC flow. | HMAC output matches the host reference; repeated power cycles give the same result. Only after this passes, repeat on board A. |
| E5 | Sleep current with the chip in sleep. | Adds < 1 µA to STOP2 (datasheet sleep current is well below). |

### 4.5 Hand reflow of `U2` and the `U9` one-way buffer (#5, #6)

1. Only after stage 1 passes on that board: reflow `U2` (`MDBT50Q-1MV2`) with `Sn42/Bi58` at 165–172 °C peak, board flat on the hot plate (empty `B.Cu` down). Inspect castellations; re-run stage 0 step 3 for `COMMS_3V3`, `COMMS_VBUS` and `COMMS_RX`.
2. First power with `R_JMP_C` still fitted, current-limited AAA source, `key_bringup` command `comms on` (`COMMS_EN = 1`). If you'd rather not trust the STM32 yet: remove `R_JMP_C` and feed 3.3 V (limit 50 mA) into the `COMMS_3V3` side of `JP_COMMS`. Don't back-feed `U7`'s output while it is off.

| # | Test | Pass |
| :--- | :--- | :--- |
| C1 | `COMMS_EN = 1`: `TP_C33` rises. | 3.2–3.35 V, inrush doesn't pull `TP_V33` below 3.0 V (scope both). |
| C2 | `COMMS_EN = 0`: scope `TP_C33` falling. | **< 10 mV within 10 ms** (`TPS22919` 24 Ω QOD into ~µF module caps). Same for `USB_EN` → `TP_CVB`. |
| C3 | SWD on `J_SWD_C` with Comms on. Read FICR. | `INFO.PART = 0x52840`. If the debug port is locked (newer nRF52840 revisions keep `APPROTECT` on unless the firmware opens it), run a recover / `ERASEALL` once. |
| C4 | **One-way buffer, powered off (invariant 1/2):** `COMMS_EN = 0`, test firmware drives `PA9` HIGH on purpose for 10 s. | `TP_C33` stays **< 10 mV** (`U9` `Ioff` stops back-powering the Comms rail); current out of `PA9` < 1 µA (measure with the µA meter in series with the `PA9` → `U9` path, or infer from `JP_VAULT` delta). Then restore normal behaviour (PA9 LOW). |
| C5 | **One-way buffer, powered:** `COMMS_EN = 1`, Vault sends `CMD_PING` frames at 115200 baud. | `COMMS_RX` (`J_LA_C` 3) is a clean copy of `VAULT_TX` (`J_LA_K` 1), 0–3.3 V, delay < 50 ns. The nRF counts frames with **0 CRC errors in 100,000 frames**. |
| C6 | No return path: with Comms powered and the nRF toggling every free GPIO, check `VAULT_TX`/`PA9` and `VAULT_3V3`. | No coupled activity on `PA9` (logic analyzer), `TP_V33` unaffected. |
| C7 | BLE advertising from `comms_bringup`. | Seen in nRF Connect (phone) at ≥ 1 m. RSSI noted at 1 m. |
| C8 | USB HID: `USB_EN = 1`, cable in `J1`. | `U10` connects `D+/D−`; the PC enumerates the nRF52840 as a HID keyboard; typing a test string works. With `USB_EN = 0` the PC sees **no device** (`U10` Hi-Z, invariant 3). |
| C9 | **BLE reconnect time (handoff 12-10 item 3):** bond a phone and a PC, then time from `MODE_BLE` to an encrypted (LESC L4) link, 20 tries per host. | Record median and worst case. The Comms 8 s keystroke hold must exceed the worst case with margin; change the constant in protocols.md §2.2 if not. |

### 4.6 RP2040 Dock (`U101`, `U102` flash, `Y101`)

| # | Test | Pass |
| :--- | :--- | :--- |
| D1 | Blank board enumerates `RPI-RP2` (stage 1.11). `picotool info -a`. | Flash size **4 MB**, JEDEC ID `EF 40 16` (`W25Q32JV`). |
| D2 | Copy `dock_bringup.uf2`. USB CDC console prints a banner. `LED_D` (`GPIO25`, active low) blinks. | Banner seen; `clk_sys` measured from the 12 MHz crystal is right (USB enumerating proves the crystal). |
| D3 | `SW_BOOT` held at power-up. | Enters `RPI-RP2` even with firmware present. |
| D4 | SWD on `J_SWD_D` with the debug probe. | Connects and halts (useful later for debugging). |
| D5 | Buttons `GPIO15`/`GPIO16`. | Clean events through `ButtonDecoder` (short / 1 s hold). |
| D6 | I2C0 scan (`GPIO4`/`GPIO5`). | `0x52`, plus `0x3C` with the OLED. |
| D7 | QSPI flash: erase/program/read the staging region (`0x3EC000`), power-cut during a chunk write, reboot. | Staged data and chunk bitmap survive as designed in `firmware/dock` (`storage.hpp`). |

### 4.7 microSD (`J102`, SPI1 on `GPIO10–13`, CD on `GPIO14`)

| # | Test | Pass |
| :--- | :--- | :--- |
| S1 | Card detect: insert/remove. | `GPIO14` low with a card, one event per insert. |
| S2 | **Hot-plug droop:** scope `DOCK_3V3` while inserting a card with the Dock running. | No brown-out reset; droop recorded (`C_SD1` 10 µF + `C_SD2` 100 nF are meant to cover it). |
| S3 | SPI init at 400 kHz, then raise the clock (12.5 / 25 MHz). | All cards in §1 initialise; record the highest clock with 0 CRC errors. |
| S4 | FAT32: write a 63,712 B `vault_<gen>_<hash>.enc`, read it back, compare SHA-256; repeat 100×; also on a nearly full card. | 100/100 match; the Dock firmware's save path (write → read back → SHA check) passes. |
| S5 | Pull the card in the middle of a write. | No corrupted older files; firmware reports the failure and retries (`kSaveRetryMs`). |
| S6 | SDXC (64 GB, exFAT from the factory). | Behaviour per decision R6 (reject with a clear message, or format to FAT32, or exFAT support). |

---

## 5. Stage 3: sleep currents and whole-board checks (#6)

Fit the OLED only where the step says so. Remove `R_JMP_V` (and `R_JMP_C` for 3.3) with the iron and put the µA meter across the jumper pins.

| # | Measurement | Pass |
| :--- | :--- | :--- |
| 3.1 | `VAULT_3V3` load in STOP2 (RTC alarm armed, `PA0`/`PA1`/`PA7` wake armed, Comms off), OLED **unplugged**, across `JP_VAULT`. | **< 5 µA** (budget: STOP2 ~1.5 µA, Hall 0.54 µA, LM66100s, RV-3028, ATECC sleep, `U10`). |
| 3.2 | Same with the OLED plugged in and sleeping. | See O3. |
| 3.3 | Comms idle across `JP_COMMS`, `COMMS_EN = 0`. | **At the meter's floor** (< 0.1 µA on a PPK2). |
| 3.4 | Whole Key from the AAA side at 1.2 V (PPK2 as source), STOP2. | **≤ 15 µA** (hardware_architecture.md §2.3 expects ~11 µA at the cell). |
| 3.5 | Active currents: UI on (OLED ~25 % lit), flash write, Comms on + BLE advertising, IR TX (docked). | Within ~30 % of the §2.3 budget table; record all. |
| 3.6 | Wake sources from STOP2: each button, `PA7` (Hall, magnet), `PA5` (USB plug), RTC alarm. | Each wakes the Vault; no spurious wakes in 1 h. |
| 3.7 | Reset/boot state of every security GPIO (logic analyzer + DMM over 20 power cycles): `COMMS_EN`, `USB_EN`, `PA9`, `PB10`, `PA3`. | `COMMS_EN`/`USB_EN` never pulse high; `PB10` is open-drain (Hi-Z) when undocked; `PA3` is analog while `IR_RX_PWR = 0 V`; `IR_PWR` and `IR_RX_PWR` stay < 10 mV without the magnet (invariant 5). |

When board A has passed stages 0–3, repeat stages 0–3 on board B (it should be quicker), then move to #7.

---

## 6. Test firmware needed

**Done 2026-12-12** (before the boards, see [day_one_checklist.md](day_one_checklist.md)): `firmware/bringup/` holds `key_bringup` and `dock_bringup` (shell + boot self-test, IR calibration modes), and the Comms bring-up is `firmware/comms/zephyr/bringup.conf`. Bring-up firmware is throwaway-quality but kept in the repo (decision R4: `firmware/bringup/`), so results can be reproduced. It reuses the pin maps that already exist (`firmware/vault/include/knd/vault/board_rev_a.hpp`, `firmware/dock/include/knd/dock/board_rev_a.hpp`). The chip drivers were written on 12-11 and are untested on silicon until the boards arrive.

| Image | Target / toolchain | Console | Contents |
| :--- | :--- | :--- | :--- |
| `key_bringup` | STM32L431, `arm-none-eabi-gcc` + CMake (same toolchain file as Phase B), LL drivers or bare registers | **RTT** over SWD, plus OLED | Command shell: `led`, `btn`, `adc`, `i2c scan`, `rtc get/set/eeprom`, `atecc info/rand/sha` (lock commands behind a `--spare` build flag), `oled test`, `comms on/off`, `usb on/off`, `ping N` (115200 frames to Comms), `pa9 high` (test C4 only), `trng`, `flash erase/prog/time`, `pbkdf2 N`, `stop2`, `ir ...` (see the #7 plan) |
| `comms_bringup` | nRF52840, Zephyr / nRF Connect SDK (`firmware/comms/zephyr/` cut down) | `LED_C` blink codes; counters readable over SWD (RTT) | UART RX on `P0.08` at 115200 with the real frame parser and a good/bad frame counter; BLE advertising + LESC bond with a fixed passkey; USB HID keyboard that types a test string; GPIO toggle mode for C6 |
| `dock_bringup` | RP2040, Pico SDK | **USB CDC** (`stdio_usb`) | Shell: `led`, `btn`, `i2c scan`, `rtc ...`, `oled test`, `flash id/erase/prog`, `sd init/write/read/bench`, `time` (same `TIME` lines as the real firmware), `ir ...` |
| `ir_cal` | Modes inside `key_bringup` and `dock_bringup` | Dock CSV over USB CDC | Pattern generator and bit-error counter, see [ir_calibration_plan.md](ir_calibration_plan.md) §4 |

Measurements the firmware plans are waiting on (copy results into [agent_handoff.md](agent_handoff.md) when done): PBKDF2 time (V10), flash ECC NMI on torn writes (V9), flash erase/program times (V8), BLE reconnect time (C9), OLED sleep current (O3), STOP2 current (3.1), RV-3028 grace time (R3).

---

## 7. Pass criteria for closing #6

All of: 1.1–1.11, 3.1, 3.3, 3.4, 3.7, C1–C2, C4, C8 (the `USB_EN = 0` half), and O3 recorded on **both boards**. Anything that fails gets a GitHub issue or a note on #12/#13 (final boards) before #6 is closed.

---

## 8. Decisions for Roshan

| # | Question | Recommendation |
| :--- | :--- | :--- |
| R1 | Reflow `U2` after the power tests (stage 1) instead of right after the boards arrive? | Yes: a power fault then can't kill a module, and the OVP tests run without it. |
| R2 | Which ATECC608B is the "spare" for the permanent lock (D5)? Board B's `U12`, or loose chips on a breakout? | Board B's `U12` after board A passes stage 2, or a loose `ATECC608B-MAHDA-T` + UDFN-8 adapter if you want both dev boards lockable. |
| R3 | Which debug probes and scope do you have? | ST-Link + Raspberry Pi Debug Probe (or J-Link EDU Mini) covers all three chips with RTT; a PPK2 makes the µA tests much easier. |
| R4 | Keep bring-up firmware in the repo (`firmware/bringup/`)? | Yes, so the measurements can be reproduced on board B and later on #12/#13. |
| R5 | Is a 2-board PCBA order enough? JLCPCB makes 5 bare PCBs anyway. | Assemble 2 (as planned); the 3 bare PCBs are spare optics/seam coupons for #7. |
| R6 | microSD format support on the Dock: FAT32 only (cards up to 32 GB), or exFAT too? | FAT32 only for v1; tell the user to use an SDHC card, or reformat larger cards to FAT32. |

### Decisions (Roshan, 2026-12-12)

R1–R6 all as recommended: `U2` reflow after the power tests, board B's `U12` is the lock spare, 2× CMSIS-DAP probes, bring-up firmware in `firmware/bringup/`, 2 assembled boards, microSD FAT32 only. Both the Rev A board and the modular set (#17) will be ordered.

## 9. Results tables (fill in at the bench)

| Step | Board A | Board B | Date | Notes |
| :--- | :--- | :--- | :--- | :--- |
| 1.1 `TP_V33` @ 1.2 V | | | | |
| 1.4 cold start @ 0.90 V / dropout V | | | | |
| 1.5 ride-through ms | | | | |
| 1.6 `TP_V33` on USB | | | | |
| 1.8 OVP trip V (`U15` / `U106`) | | | | |
| 1.9 hot-plug peak V (9 / 12 / 20 V) | | | | |
| 3.1 STOP2 µA (no OLED) | | | | |
| 3.2 / O3 OLED sleep µA | | | | |
| 3.3 Comms idle µA | | | | |
| 3.4 AAA-side sleep µA | | | | |
| C2 QOD fall time | | | | |
| C9 BLE reconnect median / worst | | | | |
| R3 RTC grace min | | | | |
| V8 page erase / program ms | | | | |
| V10 PBKDF2 16,384 it ms | | | | |
| S3 max SD SPI clock | | | | |
