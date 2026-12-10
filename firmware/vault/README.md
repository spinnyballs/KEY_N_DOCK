# STM32L431 Vault firmware core (#8)

Hardware-independent core of the trusted Vault MCU, written before the Rev A
boards arrive. Everything in `src/` is plain C++17 with no heap, no exceptions
and no RTTI, and is unit-tested on the host. The register-level STM32L431
drivers in `target/stm32l431/` are compile-checked only (no ARM toolchain in
the cloud environment) and have **not run on silicon yet**.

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
| `record_log` | Power-loss-safe A/B log of fixed-size CRC'd records over two flash pages |
| `strike_log` | PIN strike log, pages 60..61, written **before** each PIN check |
| `vault_store` | 496 × 128 B AEAD slots, banks A/B (pages 64..127), per-page copy-on-write, header commit |
| `vault_session` | Provision, PIN unlock (strike first, ATECC608B binding), Backup-Key unlock, PIN change, wipe |
| `totp` | RFC 6238 TOTP / RFC 4226 HOTP |
| `comms_link` | 1-way UART frames to the nRF52840, 250 ms / 15 ms pacing, PA9 sequencing, US HID keymap, passkeys |
| `ir_link` | 940 nm frame codec + parser, backup fingerprint, Backup Export stream, check-in verify |
| `backup_image` | `vault.enc` image (header + live pages + file MAC) and Restore-side verification |
| `dead_man` | Dead-man policy and the device config record (pages 62..63, sealed `K_DOCK`, `key_id`) |
| `dock_link` | Key side of check-in (keeps the one verifying reply of up to 2) and pairing (`PAIR_OFFER` + check-in until the Dock confirms, then one config write; one Dock per Key) |
| `bip39` | 24-word Backup Key (BIP-39 English list, checksum) and the 3-button letter-wheel word entry |
| `restore_receiver` | Key side of Restore: receives `vault.enc` into the non-live page copies, ACK/NACK, waits for the Dock's `IR_RESTORE_KEY` (or the words typed on the Key), verifies the file MAC from flash, then one commit with the new PIN |
| `ui/screen` | What the 64×128 portrait OLED shows (title + 12 lines of 10 characters), 5×7 font, SSD1306 page layout |
| `ui/input` | Button decoder (short, long 600 ms, Up+Down = Back), press-sequence PIN entry, binary-split text picker, password generator (rejection sampling), weekly recents counter |
| `app` | The Key's screens and flows: setup, lock, home, entries, new password, settings, Dock menu, Soft Lock, Restore, timers |
| `board_rev_a` | U1 pin map from `docs/pin_connections_netlist.md` §A3 and the safe power-on pin state |
| `hal.hpp` | Interfaces the core uses: GPIO, flash, TRNG, clock, UART TX, battery ADC, secure element |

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
- **PA6 ≥ 1050 mV:** every flash write path (vault, strike log, config) checks
  the battery first and refuses with `kLowBattery`.

## Screen simulator

`tests/sim_app.hpp` runs the whole Key (`App` on simulated flash, RTC, IR and
Comms UART) from scripted button presses. With `KND_SCREENS=<dir>` set, the
app tests save each snapped screen as a PNG (4x scale):

```bash
mkdir -p /tmp/screens && KND_SCREENS=/tmp/screens firmware/build/vault/vault_test_app
```

`docs/ui_screens/key_screens_v0.png` is a sheet of these screens.

## Power-loss testing

`tests/sim_hal.hpp` emulates STM32L4 flash rules (erase = 2 KB page, program =
one erased 64-bit double-word, or all-zeros overwrite) and can cut power at the
Nth erase/program, leaving that operation torn. The tests cut power at every
operation of an entry update and of a strike write and check that the device
always comes back with the old or the new state, never neither, and never with
fewer strikes than before.

## Not done yet (needs hardware or a decision)

- Clock tree, startup code and linker script; ADC1 for PA6; I2C1 drivers for
  SSD1306, RV-3028-C7 (trickle charger) and ATECC608B; STOP2; RDP option bytes.
- ECC double-error NMI handling for torn flash writes (see `Flash::read`).
- SSD1306 / buttons / Hall / RTC drivers that feed `App` on the chip.
- Editing a saved entry, battery icon, TOTP seed entry (see
  `docs/key_firmware_plan.md`, "Phase A result").
- Open questions are tracked in `docs/agent_handoff.md`.
