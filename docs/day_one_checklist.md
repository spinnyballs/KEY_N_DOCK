# Day-one checklist: from boards arriving to a working Key and Dock

Written 2026-12-12 for Roshan's schedule: about 14 days of prep, then about 14 days in China with JLC express shipping. The goal is that nothing is built, written or downloaded on the bench; you only solder, plug in, flash and read results.

This page is the order of work. The detailed pass limits stay in [rev_a_bringup_plan.md](rev_a_bringup_plan.md) (§ numbers below) and [ir_calibration_plan.md](ir_calibration_plan.md); record numbers in §9 of the bring-up plan.

---

## A. Before you leave (prep window)

### A1. Order (critical path)

Decided 2026-12-12: order **both** the Rev A board and the modular set, when a JLC promo shows up. Place the order **about 7 days before the China window starts**. JLC needs roughly 4–6 days for 4-layer PCBA, plus 1–2 days for express shipping in China, so the boards arrive on day 1.

| Item | Notes |
| :--- | :--- |
| Rev A dev board, 4-layer, `JLC04161H-7628`, **black mask**, 5 PCBs / **2 assembled** (R5) | Gerbers/BOM/CPL in `hardware/dev_board/fab/`. `U2` stays DNP (hand reflow). Run the DFM and stock checks from AGENTS.md §5 the day you order. |
| Modular set: `carrier_100x100` (4-layer PCBA), `u1_stm32l431_breakout`, `u2_mdbt50q_breakout` | Exports in `hardware/dev_board_mod/exports/`. Still needs your review (`jlceda/PROGRESS.md` "Next"): U1 21 mm width, module pinouts, U2 now 4-layer. Black mask, DFM + stock check before ordering. |
| Stencil for the `U2` pads (if cheap) | For the low-temp paste reflow (§4.5). |
| IR lens coupons and printed jigs | Being handled in the separate 3D-printing thread (your printer in Auckland). |

### A2. Buy (Taobao or locally)

Must have on day one:

- [ ] **2× CMSIS-DAP SWD probes** (Raspberry Pi Debug Probe or DAPLink clones; R3). One covers the Key STM32 and the nRF52840, and the second lets you watch Comms while the Key drives it. Get the 10-pin or loose dupont leads that fit `J_SWD_V` / `J_SWD_C` and the breakout SWD headers.
- [ ] **Raspberry Pi Pico** (RP2040, the original 2 MB one, not a Pico 2) ×2 for the modular carrier. 2×20 female sockets and male headers for the Pico and both breakouts.
- [ ] 3× 0.96" SSD1306 I2C OLED modules. **Check the pin order is `GND, VCC, SCL, SDA`**; many modules swap GND and VCC.
- [ ] `Sn42/Bi58` low-temp solder paste, flux, IPA.
- [ ] AAA holder (JST-PH 2P) + Eneloop AAA cells, CR2032.
- [ ] microSD: one 8–32 GB SDHC card, formatted FAT32 (R6).
- [ ] Ø5 × 2 mm N52 magnets (Hall interlock).
- [ ] USB-C cables (data), a micro-USB cable for the Pico.

Strongly recommended: Nordic PPK2 (µA sleep currents, can also be the 1.2 V AAA source), a cheap 8-channel logic analyzer, a USB-C power meter. The full list is in bring-up §1.

### A3. Laptop (uwu-lap) the day before you fly

1. `git pull` on the branch that holds this kit, then build everything once:
   ```powershell
   powershell -ExecutionPolicy Bypass -File firmware\tools\knd_build.ps1
   ```
   It runs the host tests and leaves every image in `firmware\out\` with `BUILD_INFO.txt` (commit, sizes, hashes). Expect all steps `OK`.
2. Install a serial terminal for the Dock (PuTTY or Windows Terminal + `plink`), and check `openocd --version` and `picotool version` work in a fresh PowerShell after `. .\firmware\tools\knd_env.ps1`.
3. Pack: laptop + charger, probes, cables, OLEDs, magnets, AAA + holder, CR2032, microSD, paste, Picos, sockets.

---

## B. Day 1 at the bench

Do board **A** first, all the way through stage 2, before touching board B.

### B1. Unpowered checks (bring-up §2): about 30 min per board

Visual check, `U9` clone pinout, rail-to-ground resistances, moat continuity (invariant 1), seam open, fit headers. **Don't reflow `U2` yet** (R1).

### B2. Power, no firmware (bring-up §3): about 1 h

1.2 V into `J_AAA` with a 100 mA limit: `TP_V33` 3.20–3.36 V; `TP_C33`, `TP_CVB`, `IR_PWR`, `IR_RX_PWR` < 10 mV. Then USB fallback, OVP ramp and hot plug, and Dock power. The blank RP2040 shows up as `RPI-RP2` (Rev A); on the modular board the Pico does the same when you plug in its own USB.

### B3. Key self-test (bring-up §4.1–4.4): 10 min

Probe on `J_SWD_V` (modular: the U1 breakout's SWD header), AAA or USB power on.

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
| `rtc_cfg` | RV-3028 at 0x52, EEPROM = BSM level, trickle ON 3 kΩ, CLKOUT on (written if not) | I2C pull-ups, U11 |
| `rtc_tick` | UNIX counter advances 1 s | crystal inside the RV-3028 |
| `atecc` | wake, revision, serial 01 23…, lock state shown | U12 orientation; never locked by this image |
| `oled` | SSD1306 at 0x3C | module pin order; modular: `JP_KOLED` or Q_OLED (PB0 is driven LOW) |
| `buttons` | none stuck | ESD resistor/cap, switch orientation |
| `comms_off` | COMMS_EN, USB_EN, PA9 all LOW | invariant 2/3: stop and check |
| `hall` | shows docked / not docked (info only) | |
| `flash` | page 127 erase/program/verify + timing (V8) | |
| `flash_ecc` | no ECC double errors since boot | |

Then the interactive checks (`help` lists them): `i2c`, `btn` (press each button, put a magnet on the Hall sensor), `adc`, `rtc`, `atecc`, `oled pwr 0/1` (modular), `pbkdf2` (V10: record the ms), `stop2` (sleep current 3.1 with the PPK2).

### B4. Dock self-test (bring-up §4.6–4.7): 10 min

Rev A: hold `SW_BOOT` while plugging `J101`. Modular: hold the Pico's BOOTSEL while plugging its USB, and close `JP_DOCK` so the Pico's 3V3 feeds the Dock half.

```powershell
.\firmware\tools\knd_flash.ps1 dock bringup                 # Rev A
.\firmware\tools\knd_flash.ps1 dock bringup -Dock pico      # modular carrier
```

Open the new COM port in PuTTY (any baud). The banner shows the boot self-test result. LED_D steady means passed, blinking means failed. Checks: `qspi_id` (EF 40 16 Rev A, EF 40 15 Pico), `qspi_rw`, `rtc_cfg` (**trickle must be OFF**: the CR2032 is not rechargeable), `rtc_tick`, `oled`, `sd` (64 KB write/read/verify, needs a FAT32 card), `buttons`, `ir_idle` (comparator idles HIGH, no stray bytes).

### B5. Comms (bring-up §4.5): about 1 h including the reflow

1. Only after B2 passes on that board: reflow `U2` (165–172 °C peak), inspect, repeat the `COMMS_3V3`/`COMMS_VBUS`/`COMMS_RX` resistance checks.
2. In the Key RTT console: `comms on`. Measure C1/C2.
3. Second probe on `J_SWD_C`:
   ```powershell
   .\firmware\tools\knd_flash.ps1 comms bringup -Rtt
   ```
   If OpenOCD says the chip is protected: `knd_flash.ps1 comms recover` once, then flash again. `LED_C` blinks 3 times at boot. The RTT window prints counters every second.
4. From the Key console: `ping 1000`. Comms should show `ok=1000 crc=0` (C5). Run `pa9 high yes` only with `comms off`, for C4.
5. BLE: `ble 0`, then `pair 0 123456`, and pair a phone using that passkey. Then `type hello` types into the phone (C7). USB: `comms on usb`, `usb`, `type hello` types into the PC (C8).
6. Flash the product Comms image when done: `knd_flash.ps1 comms app`.

### B6. IR link (ir_calibration_plan.md §5): board A snapped (I1)

Key on the Dock magnets (the Hall interlock powers the IR only when docked). Key: RTT console. Dock: COM port.

| Test | Key | Dock |
| :--- | :--- | :--- |
| Scope square wave | `ir tx square 9600 30` | (scope `TP_DIRA`) |
| Key → Dock errors | `ir tx prbs 9600 60` | `ir rx 9600 60` (CSV, 1 line/s) |
| Dock → Key errors | `ir rx 9600 60` | `ir tx prbs 9600 60` |
| Ambient false triggers | (lift the Key) | `ir idle 60` |
| Own echo | `ir echo 9600 100` | `ir echo 9600 100` (Key lifted) |
| Round-trip time | `ir ack 9600 120` | `ir rtt 9600 1000` |

Repeat at 19200/38400/57600 to measure margin; the product stays at 9600 (I5). Copy the CSV lines into `docs/ir_calibration_results.md`.

**Tuning the link timing without rebuilding:** flash the Dock with `knd_flash.ps1 dock app-dev` (the production `app` image refuses these commands and cannot be rebooted into BOOTSEL over USB, so hold `SW_BOOT`/BOOTSEL to reflash it). The dev Dock's USB console takes `IR?` (lists every timeout and retry with its range) and `IR <name> <value>`. The Key's RTT console takes the same lines; the bring-up images use `tune`. Values reset at power-off. The console warns when the Key and Dock values would disagree. When a value is settled, change its default in `firmware/shared/include/knd/ir_tuning.hpp` and rebuild both images.

### B7. Product images and the whole flow

```powershell
.\firmware\tools\knd_flash.ps1 key app-dev        # board A: unlocked ATECC, software binder (never a real vault)
.\firmware\tools\knd_flash.ps1 dock app           # (-Dock pico on the modular board)
```

Set the Dock clock from the PC: send `TIME <unix seconds>` on its COM port (PowerShell: `[DateTimeOffset]::UtcNow.ToUnixTimeSeconds()`), then confirm on the Dock. On the Key: first-boot setup (PIN, 24 words, quiz), then Dock › Pair, check-in, backup to the microSD, and restore to board B's Key. That proves #8/#10 on hardware.

Board B gets the real `key app` image only after its ATECC608B config is written and locked (R2, bring-up §4.4).

---

## C. Things to watch on the modular carrier

- **Dock = stock Pico**: 2 MB flash, so its builds keep data at `0x1EC000` instead of `0x3EC000`. Always pass `-Dock pico` for this board. Its `LED_D` is on GP17; the Pico's own LED on GP25 stays on while the firmware runs.
- **Key OLED power gate**: `Q_OLED` is controlled by `PB0` (`OLED_EN_N`, LOW = on). All images drive it LOW at reset. If you leave `JP_KOLED` open to test the gate, watch the I2C bus while the OLED is off: the module's pull-ups and ESD diodes can load SDA/SCL, which the RTC and ATECC share (O3).
- **U1 breakout BOOT0 jumper** must be in the GND position or the STM32 starts in the ROM bootloader.

## D. If something blocks you

- Probe won't connect to the STM32: check NRST is wired (`knd_flash.ps1` retries without it), hold the board in reset, then try `-Probe stlink` if you have one.
- `picotool` says no device: hold BOOTSEL/`SW_BOOT` while plugging in, or copy the `.uf2` to the `RPI-RP2` drive.
- Self-test results and RTT logs: `knd_rtt.ps1 key -Log key_A.txt` saves the session to a file, which you can paste to Claude.
