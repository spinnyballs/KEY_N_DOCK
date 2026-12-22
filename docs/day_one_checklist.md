# Day-one checklist: from boards arriving to a working Key and Dock

Written 2026-12-12 for Roshan's schedule: about 14 days of prep, then about 14 days in China with JLC express shipping. The goal is that nothing is built, written or downloaded on the bench; you only solder, plug in, flash and read results. **Updated 2026-12-15:** only the modular set (#17) is ordered, so every step below is for the carrier + U1/U2 breakouts + Pico. Rev A is not ordered. **Updated 2026-12-17:** for v2 of the set, which adds two small IR boards on cables (#7). **Updated 2026-12-22:** the boards were ordered on 2026-12-18 and Roshan solders them himself, so A1 is history: bring the hot plate, `Sn42/Bi58` paste, flux and the stencil, and solder the boards before B1.

This page is the order of work. The detailed pass limits stay in [bringup_plan.md](bringup_plan.md) (§ numbers below) and [ir_calibration_plan.md](ir_calibration_plan.md); record numbers in §9 of the bring-up plan. What the modular set can't test, and where it moves: [bringup_plan.md](bringup_plan.md#deferred-to-the-final-boards).

---

## A. Before you leave (prep window)

### A1. Order (critical path)

Decided 2026-12-15: order **only the modular set**, when a JLC promo shows up, **about 7 days before the China window starts**. JLC needs roughly 4–6 days for 4-layer PCBA, plus 1–2 days for express shipping in China, so the boards arrive on day 1.

**Plan (Roshan, 2026-12-17): three orders, two with JLC's free-board coupons.** (1) the carrier, (2) `pair_chips`: the STM32 and the nRF board joined, in green, (3) `pair_ir`: the two IR boards joined, in black. The joined boards snap apart at stamp holes. If the order page doesn't take the coupon for a joined board, order the single boards instead; their files are unchanged. JLC's coupon rules, [read 2026-12-17](https://www.jlc.com/portal/server_guide_65083.html) (page dated 2026-11-17):

- Two coupons a month; one coupon is one order of **one design**, 5 pieces, up to 100 × 100 mm, "no panel". A joined board may be refused because of that.
- **4-layer boards only in green.** That fits `pair_chips`, but the carrier was planned in black, so it has to be green to be free. 2-layer boards can have other colours; black isn't named.
- 4-layer boards must be 1.6 mm thick. OSP coupon = OSP finish.

After snapping, file the stubs flush, above all on the IR boards: their cable edge sits in the printed frame with 0.25 mm of play.

| Item | Notes |
| :--- | :--- |
| `carrier_100x100` (4-layer PCBA) and the chip boards: `pair_chips` (4-layer PCBA, 44 × 51 mm), or singly `u1_stm32l431_breakout` (2-layer PCBA) and `u2_mdbt50q_breakout` (4-layer PCBA) | v2 exports in `hardware/dev_board_mod/exports/`. Colour: chip boards green; carrier black, or green with a coupon (open). Finish: OSP if the order page offers it together with black (JLC's help pages list no mask limit, but don't confirm it either), otherwise ENIG. Still needs your review of the previews. Run the stock check again the day you order. Extended parts: 14 on the carrier ($42), 1 on each breakout ($3 each). Quantity: 2 assembled of each (bring-up R5, confirm when ordering). |
| MDBT50Q (nRF52840 module) on the U2 breakout | **Open, yours to decide.** The export has JLC place it, but on 17 Dec JLC had **only 2** in stock (about $17.60 each), so at most 2 boards could get one. The alternative is to leave it off, buy the module elsewhere and reflow it by hand with low-temperature paste. Many of its pads sit under the body, so an iron isn't enough. |
| `pair_ir` ×5 (2-layer, 40 × 54 mm, black mask), or singly `ir_key_module` ×5 and `ir_dock_module` ×5 (40 × 26 mm) | Order them **bare**: each takes only 2 optical parts and a plug, and assembly would cost $9 in part fees per board type plus setup. Five of each come in one order, so you can build one Key IR board per LED you want to compare ([ir_calibration_plan.md](ir_calibration_plan.md) §1b). |
| IR lens coupons and printed jigs | Being handled in the separate 3D-printing thread (your printer in Auckland). The printed frame that clamps the IR boards is drawn (`mechanical/printed/stl/ir_frame/`). |

No stencil or low-temperature paste is needed if JLC places the MDBT50Q on the U2 breakout (as exported). If you decide to leave it off, bring `Sn42/Bi58` paste, flux and a hot plate, and reflow it onto the breakout before B5. In that case don't pick OSP for the U2 breakout: JLC's own reflow would use up the coating on the empty module pads (ENIG instead).

### A2. Buy (Taobao or locally)

Must have on day one:

- [ ] **2× CMSIS-DAP SWD probes** (Raspberry Pi Debug Probe; R3). One for the Key STM32 (U1 breakout `J3`), one for the nRF52840 (U2 breakout `J4`) or the Pico. Dupont leads fit the 2.54 mm SWD headers; connect SWDIO, SWCLK and GND only.
- [ ] **Raspberry Pi Pico** (RP2040, the original 2 MB one, not a Pico 2) ×2.
- [ ] **Sockets, headers and plugs**, see the table below.
- [ ] 3× 0.96" SSD1306 I2C OLED modules. **Check the pin order is `GND, VCC, SCL, SDA`**; many modules swap GND and VCC.
- [ ] AAA holder (JST-PH 2P) + Eneloop AAA cells, CR2032.
- [ ] microSD: one 8–32 GB SDHC card, formatted FAT32 (R6).
- [ ] Ø5 × 2 mm N52 magnets (Hall interlock).
- [ ] USB-C data cable (for `J1`), micro-USB data cables for the Picos.
- [ ] Paint pen for pin-1 marks.
- [ ] 2× **4-wire JST-PH 2.0 mm cables** with a plug on both ends, 10–20 cm, for the IR boards (straight ones if you can choose; see the crossed-cable note in [ir_calibration_plan.md](ir_calibration_plan.md) §1a).

To solder by hand, per set (carrier, both breakouts, both IR boards). All can be added to an LCSC order; the plain pin headers can also be snapped from two 1×40 strips.

| Part | LCSC | Per set | Goes to |
| :--- | :--- | ---: | :--- |
| 1×20 **female** socket, 2.54 mm, 8.5 mm tall | `C22373906` | 6 | `J_U1L/R`, `J_U2L/R`, `J_PICOL/R` |
| 1×4 **female** socket, 2.54 mm | `C5116530` | 2 | `J_KOLED`, `J_DOLED` |
| 1×20 male header | `C22465880` | 4, +2 for the Pico | `J1`, `J2` on both breakouts (bottom side) |
| 1×8 male header | `C492407` | 2 | `J_LA_K`, `J_LA_D` |
| 1×5 male header | `C492404` | 2 | SWD: U1 `J3`, U2 `J4` |
| 1×4 male header | `C2691448` | 1 | `J_LA_C` |
| 1×2 male header + a few jumper caps | `C492401` | 6 | `JP_VAULT`, `JP_COMMS`, `JP_KOLED`, `JP_DOCK`, `JP_OVP`, `JP_SDPU` |
| 2×3 male header, 2.54 mm, + 2 jumper caps (two 1×3 strips side by side also fit) | `C492420` | 1 | `JP_OI2C` (OLED bus selector) |
| 1×1 male header | `C492400` | 9 | `TP_*` |
| JST-PH 2-pin, upright (`B2B-PH-K-S`) | `C131337` | 1 | `J_AAA` |
| JST-PH 4-pin, upright (`B4B-PH-K-S`) | `C131334` | 2 | `J_KIR`, `J_DIR` |
| JST-PH 4-pin, side entry (`S4B-PH-K-S`) | `C157926` | 2, +1 per extra Key IR board | `J_IR` |
| `VSMB2943SLX01` IR LED | `C511094` | 1 | Key IR board `D1` |
| `XYC-IR26C-LX4` IR LED | `C2693592` | 1 | second Key IR board, same pads |
| `VEMT2023SLX01` receiver (**JLC had only 41 on 17 Dec**) | `C2843576` | 1 per Key IR board | `Q1` |
| `VSMY2940GX01` IR LED | `C3202699` | 1 | Dock IR board `D101` |
| `VEMT2020X01` receiver | `C129153` | 1 | Dock IR board `Q101` |
| 3 mm `IR204C-A-L` LED and `PT204-6B` receiver | `C98863`, `C5133` | a few | third Key IR board, `D1_TH` / `Q1_TH` |

For the PIN try limit (bring-up §4.4, E4): 3 to 5 loose `ATECC608B-MAHDA-T` (`C17561150`) and a UDFN-8 adapter for each one you want to test. One or two will be used up, because their lock is permanent. Not a "Trust" type (TNGTLS, TFLXTLS).

Strongly recommended: Nordic PPK2 (µA sleep currents, can also be the 1.2 V AAA source), a cheap 8-channel logic analyzer, a USB-C power meter. The full list is in bring-up §1.

### A3. Laptop (uwu-lap) the day before you fly

1. `git pull` on the branch that holds this kit, then build everything once:
   ```powershell
   powershell -ExecutionPolicy Bypass -File firmware\tools\knd_build.ps1
   ```
   It runs the host tests and leaves every image in `firmware\out\` with `BUILD_INFO.txt` (commit, sizes, hashes). Expect all steps `OK`, and check that `firmware\out\dock-pico\` exists (the Pico build of the Dock images).
2. Install a serial terminal for the Dock (PuTTY or Windows Terminal + `plink`), and check `openocd --version` and `picotool version` work in a fresh PowerShell after `. .\firmware\tools\knd_env.ps1`.
3. Pack: laptop + charger, probes, cables, OLEDs, magnets, AAA + holder, CR2032, microSD, Picos, sockets and headers, paint pen, IR boards, their parts and cables.

---

## B. Day 1 at the bench

Do **set A** first, all the way through stage 2, before touching carrier B. Plug or unplug a breakout or the Pico only with every source off, and always check pin 1: the sockets are not keyed. Never put a Pico into the U1 or U2 socket; with its USB plugged in it would put 5 V on the 3.3 V rail.

### B1. Unpowered checks (bring-up §2): about 1 h per set including headers

Visual check, `U9` clone pinout, rail-to-ground resistances (carrier and both breakouts), moat continuity (invariant 1), no connection between the Key's and the Dock's ground. Breakouts: U1 `BOOT0` reads ~10 kΩ to GND with **`J4` open**; U2 pin 18 (VBUS) to pin 40 (3V3) is open. Then solder the sockets and headers (header jigs; solder each breakout's headers while it is plugged into the carrier), mark pin 1 everywhere and repeat the rail resistances.

### B2. Power, carrier only (bring-up §3): about 1 h

No breakouts, no Pico, no OLED. 1.2 V into `J_AAA` with a 100 mA limit: `TP_V33` 3.20–3.36 V; `TP_C33`, `TP_CVB`, `IR_PWR`, `IR_RX_PWR`, `KOLED_VCC` < 10 mV. Then USB fallback on `J1`, AAA + USB together (measure the AAA current with USB in, 1.7), OVP ramp and hot plug on `J1`. Power off, plug in the U1 breakout, repeat 1.1 and 1.3. Last, the Pico: hold BOOTSEL, plug its USB into the PC: `DOCK_3V3` 3.25–3.35 V and the `RPI-RP2` drive appears.

### B3. Key self-test (bring-up §4.1–4.4): 10 min

Probe on the U1 breakout's SWD header `J3` (pin 1 3V3 not connected, 2 SWDIO, 3 SWCLK, 5 GND), AAA or USB power on.

```powershell
. .\firmware\tools\knd_env.ps1
.\firmware\tools\knd_flash.ps1 key bringup -Rtt
```

The image runs a self-test at reset and shows **SELFTEST PASS** or **n FAILED** on the OLED. LED_V on means all checks passed. The RTT window shows each line (`selftest` reruns it). What each failure means:

| Line | Checks | If FAIL |
| :--- | :--- | :--- |
| `mcu` | DEV_ID 0x435 | wrong part or SWD reading garbage |
| `vdda` | 3.2–3.4 V via VREFINT | boost / LDO / LM66100 path (stage 1) |
| `aaa` | PA6 800–1650 mV (skipped on USB-only) | R_ADC/C_ADC, J_AAA polarity |
| `trng` | two random blocks differ | HSI48 clock |
| `rtc_cfg` | The clock chip is found and has its settings; the line names it. RV-3028 at 0x52: EEPROM = BSM level, trickle ON 3 kΩ, CLKOUT off (written if not; the line shows clkout `0x40`). RX8900 adapter at 0x32: ext `0x02`, ctrl `0x40`, backup `0x08`, written whenever the chip lost its supply. | I2C pull-ups, U11. **With U11 empty and no adapter wired on (how the boards are built for now, 2026-12-19) this line and `rtc_tick` fail, as expected.** Adapter: the five wires, `R1`/`D1` (see bring-up §4.2a) |
| `rtc_tick` | The seconds count advances 1 s | RV-3028: the crystal inside it. RX8900: the same, inside the chip |
| `atecc` | wake, revision, serial 01 23…, lock state shown | U12 orientation; never locked by this image |
| `oled` | SSD1306 at 0x3C; the line names the bus it was found on (I2C1 shared, or I2C2 on `PB13`/`PB14`) | module pin order; both `JP_OI2C` shunts on the same side; `JP_KOLED` or `Q_OLED` (PB0 is driven LOW while the OLED is in use) |
| `buttons` | none stuck | ESD resistor/cap, switch orientation |
| `comms_off` | COMMS_EN, USB_EN, PA9 all LOW | invariant 2/3: stop and check |
| `hall` | shows docked / not docked (info only) | |
| `flash` | page 127 erase/program/verify + timing (V8) | |
| `flash_ecc` | no ECC double errors since boot | |

Then the interactive checks (`help` lists them): `i2c`, `btn` (press each button, put a magnet on the Hall sensor), `adc`, `rtc`, `atecc`, `oled pwr 0/1` and `oled bus` (V12, O3), `lse` (R2), `pbkdf2` (V10: record the ms), `stop2` (sleep current 3.1 with the PPK2; it switches the OLED off by itself, `PB0` HIGH, so `R_OLED_PU` no longer adds ~33 µA; any of the three buttons, the magnet or USB wakes it and it prints which one, 3.6).

### B4. Dock self-test (bring-up §4.6–4.7): 10 min

Hold the Pico's BOOTSEL while plugging its USB in. Always use the Pico build:

```powershell
.\firmware\tools\knd_flash.ps1 dock bringup -Dock pico
```

(`knd_flash.ps1` defaults to `-Dock reva`, the Rev A build: never use that on the Pico.) Open the new COM port in PuTTY (any baud). The banner shows the boot self-test result. LED_D on the carrier steady means passed, blinking means failed. Checks: `qspi_id` (`EF 40 15` on the Pico), `qspi_rw`, `rtc_cfg` (**trickle must be OFF**: the CR2032 is not rechargeable), `rtc_tick`, `oled`, `sd` (64 KB write/read/verify, needs a FAT32 card), `buttons`, `ir_idle` (comparator idles HIGH, no stray bytes).

### B5. Comms (bring-up §4.5): about 30 min

1. Only after B2 and B3 pass on that set: power off, plug the U2 breakout into `J_U2L`/`J_U2R` (pin 1!), repeat the `COMMS_3V3`/`COMMS_VBUS`/`COMMS_RX` resistance checks.
2. In the Key RTT console: `comms on`. Measure C1/C2.
3. Second probe on the U2 breakout's SWD header `J4` (pin 2 SWDIO, 3 SWDCLK, 5 GND):
   ```powershell
   .\firmware\tools\knd_flash.ps1 comms bringup -Rtt
   ```
   If OpenOCD says the chip is protected: `knd_flash.ps1 comms recover` once, then flash again. `LED_C` blinks 3 times at boot. The RTT window prints counters every second.
4. From the Key console: `ping 1000`. Comms should show `ok=1000 crc=0` (C5). Run `pa9 high yes` only with `comms off`, for C4.
5. BLE: `ble 0`, then `pair 0 123456`, and pair a phone using that passkey. Then `type hello` types into the phone (C7). USB: `comms on usb`, `usb`, `type hello` types into the PC through `J1` (C8).
6. Flash the product Comms image when done: `knd_flash.ps1 comms app`.

### B6. IR link (ir_calibration_plan.md §3–5): the two IR boards

The optics sit on the two IR boards (ir_calibration_plan.md §1a). Plug the Key IR board into `J_KIR` and the Dock IR board into `J_DIR` (letters `S G K A` must match end to end), clamp them in their frames, and tape a magnet on `U13`, marked `MAGNET` on the back of the carrier (the Hall interlock powers the Key IR only with the magnet). Key: RTT console. Dock: COM port.

| Test | Key | Dock |
| :--- | :--- | :--- |
| Scope square wave | `ir tx square 9600 30` | (scope `TP_DIRA` against `TP_DGND_IR`) |
| Key → Dock errors | `ir tx prbs 9600 60` | `ir rx 9600 60` (CSV, 1 line/s) |
| Dock → Key errors | `ir rx 9600 60` | `ir tx prbs 9600 60` |
| Ambient false triggers | (move the Key IR board away) | `ir idle 60` |
| Own echo | `ir echo 9600 100` | `ir echo 9600 100` (Key IR board moved away) |
| Cable crosstalk | `ir echo 9600 100` with its receiver covered | same |
| Key LED comparison | `ir tx prbs 9600 60` with each Key IR board | `ir rx 9600 60` |
| Round-trip time | `ir ack 9600 120` | `ir rtt 9600 1000` |

Repeat at 19200/38400/57600 to measure margin; the product stays at 9600 (I5). Copy the CSV lines into `docs/ir_calibration_results.md`.

Without the frames, the IR boards can be held by hand or with Blu Tack for a first "the link works" check. Without the IR boards only the Hall interlock can be tested: the carrier has no optics of its own.

**Tuning the link timing without rebuilding:** flash the Dock with `knd_flash.ps1 dock app-dev -Dock pico` (the production `app` image refuses these commands and cannot be rebooted into BOOTSEL over USB, so hold BOOTSEL to reflash it). The dev Dock's USB console takes `IR?` (lists every timeout and retry with its range) and `IR <name> <value>`. The Key's RTT console takes the same lines; the bring-up images use `tune`. Values reset at power-off. The console warns when the Key and Dock values would disagree. When a value is settled, change its default in `firmware/shared/include/knd/ir_tuning.hpp` and rebuild both images.

### B7. Product images and the whole flow

```powershell
.\firmware\tools\knd_flash.ps1 key app-dev            # set A: unlocked ATECC, software binder (never a real vault)
.\firmware\tools\knd_flash.ps1 dock app -Dock pico
```

Set the Dock clock from the PC: send `TIME <unix seconds>` on its COM port (PowerShell: `[DateTimeOffset]::UtcNow.ToUnixTimeSeconds()`), then confirm on the Dock. On the Key: first-boot setup (PIN, 24 words, quiz), then Dock › Pair, check-in, backup to the microSD, and restore to set B's Key. That proves #8/#10 on hardware.

Carrier B's Key gets the real `key app` image only after its ATECC608B is set up and locked (R2, bring-up §4.4). Until then `NEW VAULT` shows `CHIP` / `NOT SET UP` and makes no vault.

**The lock is permanent, so a spare chip goes first.** Follow the E4 steps in bring-up §4.4: `atecc plan`, then the separate lock image with `atecc setup config <serial> 8aa5`, `atecc setup data <serial>` and `atecc sparetest <serial>`, then `atecc cuttest` while you pull the supply about 30 times. The try limit has only run on a simulated chip so far. Lock another chip only after the output was checked, the last line of the spare test says `OK every test passed`, and the cut test is OK. Never lock the chip on carrier A.

---

## C. Things to watch on the modular set

- **Dock = stock Pico**: 2 MB flash, so its builds keep data at `0x1EC000` instead of `0x3EC000`. Always pass `-Dock pico`. Its `LED_D` is on GP17; the Pico's own LED on GP25 stays on while the firmware runs. The Pico powers the Dock half through `R_JMP_D`; if you remove it to measure current, keep the meter across `JP_DOCK` while the Pico runs, or the Pico back-powers the Dock half through its GPIOs.
- **Key OLED power gate**: `Q_OLED` is controlled by `PB0` (`OLED_EN_N`, LOW = on). Since 2026-12-18 all Key images hold it HIGH at reset and in STOP2 and drive it LOW only while the display is in use, so `R_OLED_PU` (~33 µA while `PB0` is LOW) is out of the sleep-current reading without `oled pwr 0`. The firmware finds the OLED on I2C1 or on I2C2 (`JP_OI2C`) by itself; `oled bus` shows which. With the shunts on the I2C1 side, watch the bus while the OLED is off (`oled pwr 0`): the module's pull-ups and ESD diodes can load SDA/SCL, which the RTC and ATECC share (V12, O3). The firmware avoids that case by switching the OLED on before it uses I2C1 at boot and after STOP2.
- **U1 breakout `BOOT0` jumper `J4` stays open.** A jumper there ties `BOOT0` to 3V3 and the STM32 starts in its ROM bootloader instead of your image.
- **U2 breakout has no USB-C port.** On the carrier, USB reaches it through the carrier's port, and only while the STM32 holds `USB_EN` on, so load its first firmware over SWD (`J4`). On a breadboard, power it with 3.3 V on pin 40 (GND on 19); for USB, wire a small USB-C adapter board to pins 18 (VBUS), 20 (D-), 21 (D+) and 19 (GND). Never feed pin 40 from outside while the board sits on the carrier (invariant 3).
- **Breakout antenna:** keep probe leads and fingers off the U2 breakout's antenna end during BLE tests.

## D. If something blocks you

- Probe won't connect to the STM32: the Pi Debug Probe has no reset wire, so `knd_flash.ps1`'s connect-under-reset fails and it retries without NRST. That retry can't reach a chip asleep in STOP2: hold the U1 breakout in reset (`J3` pin 4 to GND) while it starts, or try `-Probe stlink` if you have one. Check `J4` is open.
- `picotool` says no device: hold BOOTSEL while plugging in, or copy the `.uf2` to the `RPI-RP2` drive.
- Self-test results and RTT logs: `knd_rtt.ps1 key -Log key_A.txt` saves the session to a file, which you can paste to Claude.
