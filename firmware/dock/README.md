# RP2040 Optical Dock firmware core (#10)

Hardware-independent core of the Dock, written before the dev boards arrive.
Plain C++17, no heap, no exceptions, unit-tested on the host. The RP2040
drivers in `target/rp2040/` are **stubs** (compile-checked only); each one names
the Pico SDK call it needs.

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
| `storage` | `BackupStaging` (partial/complete `vault.enc` in QSPI flash, survives power loss) and `DockConfig` (`K_DOCK`, A/B records) |
| `snapshots` | microSD files `vault_<gen>_<16 hex>.enc`: save + read-back SHA-256 check, list newest first, pre-Restore check |
| `restore` | Restore sender: HELLO_RESTORE, then stop-and-wait chunks with ACK/NACK and 150 ms retry |
| `dock_app` | Always-on IR receiver, Backup / Restore / Check-in / Pairing, confirm prompts, OLED text |
| `board_rev_a` | RP2040 pin map (netlist §B2) and the 2-button decoder (placeholder mapping) |
| `hal.hpp` | Interfaces: NOR flash, microSD file store, RTC, IR TX, display |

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
- **Check-in.** `HMAC-SHA256(K_DOCK, nonce || u64le unix_time_s)`. No reply when
  unpaired or when the RTC is not valid.
- **Pairing.** The user puts the Key in docking mode; the Key offers `K_DOCK`
  (draft `PAIR_OFFER` frame). The Dock shows `PAIR NNN-NNN` and stores the key
  only after the user holds the button.

Invariant 4: the Dock only ever holds `vault.enc` ciphertext and `K_DOCK`; the
interop test scans the Dock's flash and card for plaintext.

## Tests

| Test | Covers |
| :--- | :--- |
| `dock_test_ir` | Frame bytes, parser resync, fingerprints, layout decode/encode, button decoder |
| `dock_test_storage` | Staging resume, torn writes, power cuts in `begin()` and `DockConfig` saves, file names, save/verify on SD |
| `dock_test_backup` | Late join, noisy link, lift + power cut resume, confirm-before-overwrite, no card / bad card |
| `dock_test_restore` | Clean, lossy and NACKing Key, HELLO timeout, Key going silent, damaged file, cancel, echo of own frames |
| `dock_test_checkin_pair` | Pair / decline / replace, persistence, HMAC response, no reply when unpaired or clock invalid |
| `dock_test_interop` | The Key's real `BackupExporter` → Dock → microSD → Dock Restore → Key `verify_image`; pairing + Key `verify_checkin_response` |

## Not done yet

- Pico SDK build, real drivers (QSPI flash from RAM, FatFs on SPI1, RV-3028-C7
  with trickle charger OFF, SSD1306, UART0 with inverted TX).
- Final IR message layout (swap `DraftLayoutV0`), Key-side pairing and Restore
  receiver, setting the Dock clock, USB MSC export mode.
- Open questions: `docs/agent_handoff.md` (2026-12-10 entry).
