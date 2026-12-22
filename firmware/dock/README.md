# RP2040 Optical Dock firmware core (#10)

Hardware-independent core of the Dock, written before the dev boards arrive.
Plain C++17, no heap, no exceptions, unit-tested on the host. The RP2040
drivers in `target/rp2040/` (Pico SDK 2.3.1) build into `knd_dock_fw.uf2` but
have **not run on silicon yet** (bring-up plan §4.6, §4.7).

## Build for the chip

See `docs/firmware_toolchain.md`. `target/rp2040/` is its own Pico SDK project
(board header `boards/knd_dock_reva.h`: 4 MB W25Q32JV, LED on GPIO25 active
low, no default UART because UART0 is the IR link). It pulls the shared
libraries from the firmware root with `KND_TARGET=rp2040`.

| File | Driver |
| :--- | :--- |
| `dock_drivers.cpp` | I2C0 (400 kHz), QSPI NOR via `flash_safe_execute` (refuses anything below `kDockDataBase`: `0x3EC000` on Rev A, `0x1EC000` on a stock Pico, verifies after write), the clock chip through `drv::RtcChip`: RV-3028-C7 (backup switchover on, **trickle charger off**, CLKOUT off) or RX8900 (supply detector off, backup switch open; on the carrier it sits on the adapter board on `U104`'s pads), found at boot, nothing to choose at build time, SSD1306 two-line text, UART0 9600 8N1 with GPIO0 output inverted + RX ring from the IRQ, USB CDC lines |
| `sd_card.cpp` | microSD SPI mode (CMD0/8/ACMD41/58, single-block read/write, 400 kHz init then 12.5 MHz), FatFs disk glue, FAT times from the RTC, `IFileStore` (FAT32 only, decision R6) |
| `dock_main.cpp` | Wiring and main loop (IR bytes, USB `TIME` lines, buttons, 2 s LED heartbeat) |

FatFs R0.15a is vendored in `firmware/third_party/fatfs`.

## Build and test (host)

```bash
cmake -S firmware -B firmware/build            # add -DKND_SANITIZE=ON for ASan+UBSan
cmake --build firmware/build
ctest --test-dir firmware/build --output-on-failure
```

## Layout

| Module | What it does |
| :--- | :--- |
| `ir_frame` | 940 nm frame codec + byte parser (protocols.md §3.1, frozen), `NNN-NNN` fingerprint |
| `ir_layout` | **Placeholder** message layout behind `IIrLayout`. `DraftLayoutV0` = what the Key firmware assumes today |
| `storage` | `BackupStaging` (partial/complete `vault.enc` in QSPI flash, survives power loss) and `DockConfig` (2 paired Keys: key id + `K_DOCK`, A/B records) |
| `snapshots` | microSD files `vault_<gen>_<16 hex>.enc`: save + read-back SHA-256 check, list newest first, pre-Restore check |
| `restore` | Restore sender: HELLO_RESTORE, then stop-and-wait chunks with ACK/NACK and 150 ms retry |
| `dock_app` | Always-on IR receiver, Backup / Restore / Check-in / Pairing (2 Keys), USB clock set, confirm prompts, OLED text |
| `board_rev_a` | RP2040 pin map (netlist §B2), Rev A 2-button decoder, and the joystick / 5-way pad decoder for the final Dock |
| `hal.hpp` | Interfaces: NOR flash, microSD file store, RTC, IR TX, display, USB serial |

## Flows

- **Backup (Key → Dock, 1-way).** The Key loops `HELLO_BACKUP` + 996 chunks. The
  Dock accepts chunks only after a HELLO for the backup it is staging, stores
  each in flash and marks it in a bitmap. A lifted Key or power cut keeps the
  partial backup; docking the same backup again resumes. A **different** backup
  only replaces a staged one after the user confirms on the Dock. When complete
  and the SHA-256 matches, it is written to microSD, read back, checked, and the
  Dock shows `SAVED NNN-NNN`. Only then is the flash copy cleared. No card: the
  complete backup waits in flash and is saved when a card goes in.
- **Restore (Dock → Key).** RESTORE button opens the snapshot list. Before
  sending, the file's size and SHA-256 are checked against its name. The Key
  verifies the file MAC with the 24-word key, so the Dock needs no key.
- **Check-in.** `HMAC-SHA256(K_DOCK, nonce || u64le unix_time_s)`, one reply per
  paired Key (the request has no key id; the Key keeps the reply that
  verifies). No reply when unpaired or when the RTC is not valid.
- **Pairing.** The user puts the Key in docking mode; the Key offers its key id
  and `K_DOCK` (draft `PAIR_OFFER` frame, sent in the clear). The Dock shows
  `PAIR NNN-NNN` and stores it only after the user presses OK. At most 2 Keys:
  a known Key re-pairs into its own slot; a 3rd Key asks which one to replace.
- **Clock.** Plug the Dock into a computer and send `TIME <unix seconds>` on its
  USB serial port (e.g. `echo "TIME $(date -u +%s)" > /dev/ttyACM0`); `TIME?`
  reads it back. Up to 10 min of drift is fixed silently; a bigger jump or a
  clock that isn't running shows the new date and waits for OK on the Dock.
- **Navigation.** Final Dock: joystick / 5-way pad (up/down = prev/next,
  center or right = OK, left = back). Rev A: RESTORE short = next, RESTORE hold
  = OK, USB_MSC = back.

Invariant 4: the Dock only ever holds `vault.enc` ciphertext and `K_DOCK`; the
interop test scans the Dock's flash and card for plaintext.

## Tests

| Test | Covers |
| :--- | :--- |
| `dock_test_ir` | Frame bytes, parser resync, fingerprints, layout decode/encode, button and joystick decoders |
| `dock_test_storage` | Staging resume, torn writes, power cuts in `begin()` and `DockConfig` saves, file names, save/verify on SD |
| `dock_test_backup` | Late join, noisy link, lift + power cut resume, confirm-before-overwrite, no card / bad card |
| `dock_test_restore` | Clean, lossy and NACKing Key, HELLO timeout, Key going silent, damaged file, cancel, echo of own frames |
| `dock_test_checkin_pair` | 2-Key pairing, re-pair, replace when full, decline, persistence; one HMAC reply per Key; USB clock set rules |
| `dock_test_key_pairing` | Key-side pairing and check-in (`firmware/vault` `dock_link`) against `DockApp`: 2 Keys, re-pair, decline/timeout, replacing the Dock, wrong Dock, clock behind, power cut during the Key's commit |
| `dock_test_interop` | The Key's real `BackupExporter` → Dock → microSD → Dock Restore → Key `verify_image`; pairing + Key `verify_checkin_response` |

## Not done yet

- Running the drivers on the board (bring-up D1..D7, S1..S6, R1, R4, R5, O2).
- Joystick: part and GPIOs not chosen (#13); building with `KND_DOCK_JOYSTICK`
  stops with an error until they are added to `board_rev_a.hpp`.
- Joystick part + GPIOs (#13), USB MSC export mode. (The Dock has no word
  entry: the 24 words are typed on the Key only, security D4.) The IR layout is frozen as
  V0 (protocols.md §3.1a); Key-side pairing is in `firmware/vault` `dock_link`.
- Open questions: `docs/agent_handoff.md` (2026-12-10 entry).
