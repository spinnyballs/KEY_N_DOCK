# STM32L431 Vault firmware core (#8)

Hardware-independent core of the trusted Vault MCU, written before the Rev A
boards arrive. Everything in `src/` is plain C++17 with no heap, no exceptions
and no RTTI, and is unit-tested on the host. The register-level STM32L431
drivers in `target/stm32l431/` build into a flashable image with
arm-none-eabi-gcc (see "Build for the chip") and have **not run on silicon yet**.

## Build and test (host)

```bash
cmake -S firmware -B firmware/build            # add -DKND_SANITIZE=ON for ASan+UBSan
cmake --build firmware/build
ctest --test-dir firmware/build --output-on-failure
```

## Layout

| Module | What it does |
| :--- | :--- |
| `crypto` | ChaCha20-Poly1305 (RFC 8439), SHA-256, SHA-1, HMAC, PBKDF2, constant-time compare, wipe |
| `record_log` | Power-loss-safe A/B log of fixed-size CRC'd records over two flash pages. On request it erases the older records (after a PIN change) |
| `strike_log` | PIN strike log, pages 60..61, written **before** each PIN check. A strike is taken back (void marker) when the ATECC608B gave no answer, because the PIN was not checked then |
| `atecc_limit` | The PIN try limit that the ATECC608B enforces itself: one counted HMAC for each try, 10 tries, refill after a proof of the owner key (made from the 24 words), hand-over of the chip between two vaults. Design and tests: [atecc_try_limit.md](../../docs/security/atecc_try_limit.md) |
| `vault_store` | 496 × 128 B AEAD slots, banks A/B (pages 64..127), per-page copy-on-write, header commit. A PIN change erases the older headers, because they still hold the vault key under the old PIN |
| `vault_session` | Provision, PIN unlock (strike first, ATECC608B binding), Backup-Key unlock, PIN change, wipe. Also takes the ATECC608B over for a new vault, gives it back on a wipe, and refills its tries after a right PIN or the 24 words. `cm_link` in the header ties the vault to the serial number of one chip: with another chip, or one that another vault took over, there is no refill and no new PIN until `accept_chip()`. That also ends the old PIN (`has_pin()`, `kNoPin`). `change_pin()` reads the serial number again before it saves |
| `totp` | RFC 6238 TOTP / RFC 4226 HOTP |
| `comms_link` | 1-way UART frames to the nRF52840, 250 ms / 15 ms pacing, 1 s for Comms to erase its pairings, PA9 sequencing, US HID keymap, passkeys |
| `ir_link` | 940 nm frame codec + parser, backup fingerprint, Backup Export stream, check-in verify |
| `backup_image` | `vault.enc` image (header + live pages + file MAC) and Restore-side verification |
| `device_config` | The device config record (pages 62..63, sealed `K_DOCK`, `key_id`, last check-in and Backup time). The dead-man switch was removed 2026-12-13 (security D6) |
| `dock_link` | Key side of check-in (keeps the one verifying reply of up to 2) and pairing (`PAIR_OFFER` + check-in until the Dock confirms, then one config write; one Dock per Key) |
| `bip39` | 24-word Backup Key (BIP-39 English list, checksum) and the 3-button letter-wheel word entry |
| `restore_receiver` | Key side of Restore: receives `vault.enc` into the non-live page copies, ACK/NACK, then the user types the 24 words on the Key (nothing about them comes over IR), verifies the file MAC from flash, then one commit with the new PIN |
| `entry` | What the 88 bytes of a record mean: account, 2FA-only entry, saved username; 2FA keys of up to 40 bytes, names of kept copies |
| `ui/screen` | What the 64×128 portrait OLED shows (title + 12 lines of 10 characters), 5×7 font, SSD1306 page layout |
| `ui/input` | Button decoder (short, long 600 ms, Up+Down = Back), press-sequence PIN entry, password generator (rejection sampling), weekly recents counter |
| `ui/text_picker` | Typing any text with three buttons (three groups, 3 to 5 presses per character), and fixing one character in the middle |
| `app` | The Key's screens and flows: setup, lock, home, entries, settings, Dock menu, Restore (the PIN is asked again before settings, Backup, PAIR DOCK and a Restore over an existing vault), a new PIN after the 24 words opened the vault (no way around it: Back locks), before that `NEW CHIP?` if the ATECC608B is not the one of this vault (NO opens the vault for one session without a PIN), timers (30 s lock after typing, 10 min cap; an unfinished setup, typed words and a half-typed PIN are dropped after 10 min without a press; `on_wake()` counts the time asleep and locks when the RTC can't give it; `ms_until_lock()` tells `main()` when to wake a sleeping Key for either), Backup reminder |
| `app_entry` (part of `App`) | Adding and editing entries: generated and typed passwords, 2FA keys, saved usernames, keeping the old copy, the browse list |
| `board_rev_a` | U1 pin map from `docs/pin_connections_netlist.md` §A3, the safe power-on pin state, and the OLED supply and I2C2 pin steps for the modular carrier (`PB0`, `PB13`/`PB14`) |
| `oled_port` | The OLED's supply switch and bus selector on the modular carrier: `Q_OLED` on `PB0`, and the module found on the shared I2C1 bus or on its own bus I2C2 (`JP_OI2C`) each time the supply comes on. `PB13`/`PB14` go to Analog before the supply is cut |
| `entropy` | All random numbers of the Key: STM32 TRNG, ATECC608B and chip UID mixed, with a self-test of the TRNG at start-up (see "Random numbers") |
| `hal.hpp` | Interfaces the core uses: GPIO, flash, TRNG, clock, UART TX, battery ADC, secure element (serial number, one counted answer per try, tries left, refill, change of owner), I2C port (start/stop) |

## How the security invariants show up in code

- **Invariant 1 (1-way link):** the Vault side only has `IUartTx`; there is no
  receive path from Comms anywhere in the code.
- **Invariant 2 (PA9 LOW when COMMS_EN = 0):** `board::apply_safe_pin_state()`
  and `CommsLink::power_up/power_down` order the pin changes; the test GPIO
  double checks the invariant after **every** pin change.
- **Invariant 4 (Dock holds ciphertext only):** `vault.enc` is built from sealed
  slots and a wrapped MVK; a test scans the received image for plaintext.
- **Invariant 5 / Dec 3 rules:** PB10 is only ever open-drain, PA3 is Analog
  unless docked and the IR receiver is enabled (`ir_rx_enable/disable`).
- **OLED gate (modular carrier):** `PB13`/`PB14` are Analog whenever `PB0` is
  HIGH (their pull-ups hang on the switched rail), and I2C1 is not used while
  an OLED on the shared bus has no supply. `tests/test_key_oled.cpp` counts
  every break of these rules on a stand-in for the carrier.
- **PA6 ≥ 1050 mV:** every flash write path (vault, strike log, config) checks
  the battery first and refuses with `kLowBattery`.

## Random numbers

The vault key, the 24 words, the pairing key and all passwords come from
`MixedTrng` (`entropy.hpp`; the formulas are in the comment at the top).

- **Two chips, not one.** Every number is a keyed hash (HMAC-SHA256) of fresh
  bytes from the STM32's TRNG and a secret pool in RAM. The pool starts from
  1 KB of TRNG output, the ATECC608B's `Random` and the chip UID. Before every
  request of 16 bytes or more the ATECC608B is read again. If one of the two
  generators is bad or doctored, the other one is enough. The ATECC608B can't
  make the result worse than the TRNG alone.
- **Self-test.** At start-up 1 KB from the TRNG is checked for stuck bits,
  repeating and lopsided bytes (NIST SP 800-90B style), and the same checks go
  on for every byte used later. If they fail, the Key makes no new keys, words
  or passwords until the next reset. Saved passwords can still be read. An
  error that the TRNG itself reports at start-up (clock not steady yet) is not
  final: the next request runs the whole self-test and seeding again.
- **An ATECC608B with an unlocked config zone** gives the same fixed pattern
  every time. That counts as "nothing from this chip": the Key then works on
  the TRNG alone and says so in the RTT boot line. This is normal on dev
  board A.
- **A release image has no RTT and does not show whether the ATECC608B counts.**
  It doesn't need to: the PIN key is made with an HMAC inside the same chip
  (`AteccBinder`). `NEW VAULT` checks the chip first: `CHIP` / `NOT SET UP`
  when it is not set up and locked, `CHIP ERROR` when it is missing, and no
  vault is made. The rest (a chip whose HMAC works but whose `Random`
  doesn't) is checked once on the bench, V7a.
- **A dead I2C bus** costs about 6 ms per transfer and a tenth of a second for
  each random block, not seconds: `AteccEntropy` has a time limit. The chip is
  asked again the next time. (Worked out from the code, not measured.)
- **A later RAM dump** does not show earlier numbers: the pool is replaced
  one-way after every block. STOP2 keeps the pool.

Not run on silicon yet (bring-up V7, V7a).

## Screen simulator

`tests/sim_app.hpp` runs the whole Key (`App` on simulated flash, RTC, IR and
Comms UART) from scripted button presses. With `KND_SCREENS=<dir>` set, the
app tests save each snapped screen as a PNG (4x scale):

```bash
mkdir -p /tmp/screens && KND_SCREENS=/tmp/screens firmware/build/vault/vault_test_app
```

`docs/ui_screens/key_screens_v0.png` is a sheet of these screens (from
2026-12-10), `key_screens_add_edit.png` one of the screens for adding and
editing entries (`vault_test_app_entry`).

## Random-button test

`vault_test_app_monkey` presses random buttons on the simulated Key, lets time
pass, docks, locks, sleeps, drains the battery and cuts the power, and checks
after every event that the vault holds exactly what the screens promised, that
nothing is typed out but a whole stored password or code, that no secret stays
in the app's memory after a lock, and that the lock rules hold. ctest runs a
few fixed seeds; `vault_test_app_monkey <first seed> <count> [events]` runs
more, `KND_MONKEY_TRACE=1` prints every press. `vault_test_app_monkey_chip`
does the same with a PIN chip that goes silent, loses answers, is swapped, or
comes back after another vault took it over.

## Power-loss testing

`tests/sim_hal.hpp` emulates STM32L4 flash rules (erase = 2 KB page, program =
one erased 64-bit double-word, or all-zeros overwrite) and can cut power at the
Nth erase/program, leaving that operation torn. The tests cut power at every
operation of an entry update and of a strike write and check that the device
always comes back with the old or the new state, never neither, and never with
fewer strikes than before.

## Build for the chip

See `docs/firmware_toolchain.md` (`KND_TARGET=stm32l431` through
`firmware/cmake/arm-none-eabi-stm32l431.cmake`). Register level, no ST HAL;
**not run on silicon yet**.

| File | What |
| :--- | :--- |
| `target/stm32l431/startup.cpp`, `stm32l431cc_vault.ld` | Vector table, reset handler; link only into pages 0..59 (120 KB), the build fails if the image would reach the strike log |
| `stm32l431_hal.cpp` | 80 MHz clock (HSI16 + PLL, 4 WS), GPIO, flash with the ECC double-error NMI rule (torn double-word reads as zeros), TRNG, SysTick + DWT microseconds, USART1 TX to Comms, I2C1 and I2C2 (400 kHz, 100 kHz for the ATECC wake pulse, bus recovery; I2C2 on `PB13`/`PB14` is the OLED's own bus), ADC1 PA6 scaled by VREFINT and powered down between reads, USART2 IR (TXINV, RX ring, receiver only through `board::ir_rx_enable`), STOP2 with EXTI wake on the three buttons PA0/PA1/PA4, USB PA5 and Hall PA7, on the sleep timer (LPTIM1 on the LSI, `SleepTimer`), and on the clock chip's INT on PC13 when that is switched on (`board::kRtcAlarmWake`, off: the pin is not wired on the v2 carrier). `enter_stop2()` switches the OLED supply off first, so no image sleeps with `PB0` LOW |
| `devices.cpp` | The clock chip as `IRtc`: `drv::RtcChip` finds the RV-3028 (Key config: backup switchover, trickle charger 3 kΩ, CLKOUT off) or the RX8900 (on the carrier: the adapter board on the RV-3028 pads) at boot, one image for both, ATECC608B try limit (`AteccBinder` is `vault::AteccLimit`; without a chip that is set up and locked no vault can be made), SSD1306 portrait display on the `oled_port` (off in STOP2, started again on wake; its copies of the last screen are wiped when it goes off), boot order of display and RTC |
| `entropy_atecc.hpp` | The ATECC608B's `Random` command and the STM32's unique ID as inputs for `entropy` |
| `key_sleep.hpp` | One sleep in STOP2 as `main()` does it: an open vault only sleeps with the sleep timer set for the next lock, else it locks first. An unfinished setup or typed words get the timer too; if it does not start, the Key stays awake until they are dropped. `tests/test_key_sleep.cpp` runs the same steps on a simulated Key with a good, missing, stopped or failing clock chip and an LSI at both ends of its range |
| `rtt.cpp` | SEGGER RTT console (decision R3), only with `KND_RTT` |
| `main.cpp` | Safe pins first, then clocks and chips (OLED supply before the first I2C1 transfer), then `App`; STOP2 when idle with the 800 ms wake hold on whichever button woke it and the OLED off, time asleep added from the clock chip, a wake by the sleep timer when the auto-lock is due (it locks with the display off and sleeps on), and a lock on wake when the chip can't be read or has stopped counting (`App::on_wake`) |

The chip drivers themselves (`RV-3028`, `RX8900`, `SSD1306`, `ATECC608B`)
are shared with the Dock in `firmware/shared/` and host-tested against
simulated chips. The slot plan and the config bytes of the ATECC608B are in
`knd/drivers/atecc608_plan.hpp`. Its simulator
(`firmware/shared/tests/sim_atecc608.hpp`) follows the command and lock rules
byte by byte. `vault_test_atecc_limit` runs the try limit on it with a bus
fault or a power cut at every transfer, and `vault_test_pin_limit_stack`,
`_cuts` and `_noise` run it together with the vault, the flash and an
attacker. `vault_test_chip_swap` puts in another chip. It is not a real chip:
bring-up E4 has to confirm the rules. `RtcChip` picks the clock driver: it
looks for the RV-3028 at `0x52` and then for an RX8900 at `0x32` (the final
Key's clock; on the dev boards it sits on the `rtc_adapter` board,
`hardware/dev_board_mod`). With
neither fitted the Key runs, but locks at every wake and shows no TOTP codes.

## Not done yet (needs hardware or a decision)

- Running it on Rev A (bring-up V1..V11, R1..R3, O1..O3, E1..E5, 3.1..3.7).
- ATECC608B: the try limit is coded and tested on a simulated chip only. No
  real chip has run it, and none is set up or locked. A spare chip goes first
  (bring-up plan 4.4, E4).
- RDP option bytes (Phase D).
- Battery icon, other keyboard layouts (see `docs/key_firmware_plan.md`,
  "Phase A result").
- Open questions are tracked in `docs/agent_handoff.md`.
