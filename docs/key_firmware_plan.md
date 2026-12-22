# Key Firmware Plan: what is left after PR #18, #19, #20

Status: all decisions D1–D11 settled by Roshan on 2026-12-10. Written by Claude. Covers issue #8 (STM32L431 Vault) and #9 (nRF52840 Comms), and the Key side of #10 (Dock interop).
Based on `main` at `b868313` (PR #20 merged). All 12 host test suites pass there.

---

## 1. Where the Key firmware stands

**Done and host-tested (`firmware/vault/`):** ChaCha20-Poly1305 / SHA-256 / HMAC / PBKDF2, power-loss-safe record log, PIN strike log, A/B vault store (496 slots), `VaultSession` (provision, PIN unlock, Backup-Key unlock, PIN change, wipe), TOTP, 1-way Comms frames and pacing, IR frame codec, Backup Export stream, check-in verify, `vault.enc` builder, dead-man policy and device config record (sealed `K_DOCK`), Rev A pin map with safe pin state.

**Written but never run:** STM32L431 GPIO/flash/TRNG/UART register drivers (`target/stm32l431/`, compile-checked only).

**Missing:**

| Area | What is missing |
| :--- | :--- |
| Pairing (Key side) | `key_id`, docking mode, sending `PAIR_OFFER`, one-Dock rule, accepting up to 2 `CHECKIN_RESP` |
| Restore | IR receiver with ACK/NACK, staging in flash, 24-word entry (BIP-39), streaming verify, commit, "set PIN" screen |
| Provisioning | First-boot flow: PIN, show 24 words once, confirm, `key_id` |
| App and UI | Screens, 3-button input, PIN entry, entry list, new-password flow, TOTP screen, settings, dead-man screens, lock/sleep policy |
| Comms (nRF52840) | Everything: UART parser, BLE HID LESC L4, USB HID, bond wipe (no code in the repo yet) |
| Drivers | Clock tree, startup, linker script, ADC (PA6), I2C1, SSD1306, RV-3028-C7, ATECC608B, USART2 IR with TXINV, STOP2 + wake, ECC NMI, BOR, RDP |
| Open handoff items | Storage details, `usage_count` batching, PIN policy/KDF, PB5, ECC NMI, final IR layout |

---

## 2. Phase A: build and test on a PC now (no boards, no ARM toolchain)

Everything here is plain C++17 in the existing host test setup, and where it talks to the Dock it gets an interop test against the real `firmware/dock/` code, like `dock_test_interop` does today. Rough order by dependency; A1 and A6 can run in parallel with the rest.

### A1. Protocol paperwork (small, do first) — done 2026-12-10 (local)
- Add `PAIR_OFFER = 0x20` (`key_id[8] + k_dock[32]`) to `protocols.md` §3 and `protocols.hpp`, and write the frame type IDs `0x01..0x11` into protocols.md (they only exist in the header today).
- Write the current draft layout (HELLO/ACK/CHECKIN widths, handoff #8 item 7) into protocols.md as "V0, may change at bring-up", so the Key and Dock share one written contract.
- Record the decided handoff items (see §5) and fix `hardware_architecture.md` §5.1 PB5 if Roshan agrees.

### A2. Key side of pairing and check-in — done 2026-12-10 (local, `firmware/vault` `dock_link`, test `dock_test_key_pairing`)
- `key_id`: 8 random bytes, made at first boot, kept in the device config record (it has 36 spare bytes). Kept across Restore so the Dock re-pairs it into its own slot.
- Docking mode: Hall sensor says docked, Key is unlocked, user picks **Dock > PAIR DOCK** and types the PIN again (2026-12-22, security F8). Key makes a new `K_DOCK` from the TRNG, sends `PAIR_OFFER` a few times, shows `PAIR NNN-NNN`, then runs a check-in to prove the Dock stored it. Only then is the new `K_DOCK` sealed into config (so a failed pairing leaves the old Dock working).
- One Dock per Key: pairing a new Dock replaces the old `K_DOCK`. The PIN asked before pairing is the confirm; there is no extra question.
- Check-in: the Key collects every `CHECKIN_RESP` for ~1 s (the Dock sends one per paired Key) and keeps the one whose MAC verifies.
- Auto check-in when docked and unlocked. When docked while locked, show "Unlock to check in" (the `K_DOCK` seal needs the vault key).
- Tests: interop with `DockApp` (pair, re-pair, 3rd Key, wrong Dock, Dock with 2 Keys), power cuts during the config write.

### A3. Restore receiver and "set PIN after restore" — done 2026-12-10 (`restore_receiver`, `VaultStore` staging + `commit_restore`, tests `vault_test_restore`, `dock_test_interop`)
This is the biggest piece. Design points:
- **RAM:** the L431 has 64 KB SRAM and the image is 63,712 B, so the current `verify_image()` (whole image in RAM) can't be used on the chip. Rework it to read the staged image from flash in pieces: SHA-256 is checked while receiving, and the file HMAC is computed from flash once the Backup Key arrives (this also covers the "read back and verify" step).
- **Where it goes while unverified:** the non-live copy of each data page. The store already erases superseded copies after every commit, so these 31 pages are free. The live vault stays untouched until the final commit, which matches "keep unfinished data in flash, overwrite only after the user confirms". Receive buffers one 2 KB page (32 chunks) in RAM, then erase + program + read back. Page erase (~25 ms) fits inside the Dock's 150 ms ACK timeout.
- **Order of screens (D4, changed 2026-12-14; PIN added 2026-12-22):** RESTORE on the Key, from the lock menu or the Dock menu > the PIN, if this Key already has a vault (a wrong one counts as a try and locks) > the old vault closes and IR RX goes on > pick the snapshot on the Dock > receive (progress, then `NNN-NNN` to compare with the Dock) > the user types all 24 words on the Key > Key re-reads the staged pages and checks the MAC > "Replace vault on this Key?" > the words of the old vault, if the ATECC608B still belongs to that one > set new PIN > one atomic header commit with both wraps. One commit means a power cut can never leave a vault with no PIN wrap. The Dock only sends the image; no word or key crosses the IR link. Spelled out in protocols.md §3.2.
- **Dock side:** no word entry. The earlier Dock word screen and `IR_RESTORE_KEY` / `IR_RESTORE_WORDS` frames were removed (security D4, 2026-12-14).
- **Generation numbers:** slot AAD carries the generation that committed it, and the store rejects a slot newer than the header. The restore commit must set the header generation to `max(local, image) + 1`. `RecordLog` needs a way to jump its sequence number for this.
- **After restore:** strike log cleared, the old sealed `K_DOCK` can't be opened (new vault key), so the Key shows "Pair with Dock" next time it is docked. Dead-man counters start fresh (the 24 words are stronger proof than a check-in).
- Interrupted transfer: no resume on the Key side, it restarts from HELLO (the Dock re-sends everything anyway). Lifting the Key, or stopping at any screen, leaves the live vault as it was; the Key is then locked.
- Tests: interop with the Dock's `RestoreSender` (clean, lossy, NACK, lifted, wrong words, wrong file), power cut at every flash operation of receive and commit, restoring onto a blank Key and onto a Key with a different vault.

### A4. 24-word Backup Key (BIP-39) and provisioning — done 2026-12-10 (`bip39`, word entry and provisioning screens in `app`)
- BIP-39 English list (2048 words, ~13 KB of flash, packed). 24 words = 256-bit key + 8-bit checksum, so a typo is caught before any crypto runs.
- Word entry is on the Key only (D4, 2026-12-14), with 3 buttons: a letter wheel (Up/Down scroll, Enter picks), and once 4 or fewer words match (or after 3 letters) it lists the matching words; the first 4 letters are unique in BIP-39, so no word needs more than 4. The same screen unlocks with the 24 words.
- Provisioning: set PIN > show the 24 words once (4 screens of 6) > ask for 3 random words back > provision. Left alone for 10 min on the way, it stops and everything is wiped (D11).
- Tests: BIP-39 official vectors, checksum rejection.

### A5. App core and UI (host simulator) — done 2026-12-10 (`app`, `ui/screen`, `ui/input`, tests `vault_test_app`, `dock_test_key_app`, screens in `docs/ui_screens/`)
- A UI state machine that draws into a 128×64 1-bit framebuffer and takes button events (short, long, Up+Down = Back). No display driver needed to test it.
- **Host simulator:** a small test tool that runs scripted button presses and saves each screen as a PNG, so Roshan can review the UX before boards arrive.
- Screens: lock/PIN entry, recents + favourites Top 5, A–M / N–Z jump, entry view (Type password, Type user+Tab+pass, Show TOTP), new password (recipes 20 full / 16 alnum / passphrase / PIN, username preset, label, Inject / Inject again / Regenerate / Save), edit/delete, Settings (PIN change, keyboard layout, BLE host slots and pairing passkey, USB mode), Dock menu (Check-in / Backup / Restore / Pair), dead-man warning banner, Soft Lock screen, low battery.
- Password generator: TRNG with rejection sampling (no modulo bias). Passphrase recipe can reuse the BIP-39 list.
- Hard Wipe orchestration: wipe vault, strike log and config, then send `CMD_WIPE_BONDS` and keep Comms powered for 1 s so it can erase its pairings (order and wait changed 2026-12-22; before, the power was cut at once). Last, the new config record is marked (`kUiWiped`). A Key that starts without a vault and without that mark does the config and Bluetooth part again, so a battery pulled halfway leaves no old pairing behind. A brand-new Key does it once too, at its first start (1 s).
- `usage_count` batching (see decision D1).
- Keyboard layouts: table-driven, US first.
- Lock and sleep policy as testable timers (display off, auto-lock, Comms off).

### A6. nRF52840 Comms core (portable part of #9) — done 2026-12-10 (`firmware/comms/`, test `comms_test_core`; Zephyr app drafted, not built)
- New `firmware/comms/`: the 1-way UART frame parser (512 B ring, CRC-16, resync) and the command dispatcher (`PING`, `MODE_BLE`, `MODE_USB`, `PAIR`, `TYPE_HID`, `WIPE_BONDS`) written in plain C against a tiny interface (`ble_*`, `usb_*`, `led_*`), so it builds on the host.
- Rules in the dispatcher: `TYPE_HID` only when USB is enumerated or the BLE link is LESC L4 encrypted, payload zeroed right after use, no logging of keystrokes.
- Interop test: the Vault's real `CommsLink` encoder into the Comms parser, plus random-byte fuzz tests (g++ ASan works in the cloud container).
- The Zephyr glue (BLE HID service, `bt_passkey_set`, USB HID, settings wipe) is written here too but can only be built in Phase B.

### Phase A result (2026-12-10)

All of A1–A6 is in the repo and host-tested: 17 test suites pass with gcc + ASan/UBSan and with clang. What came out of it:

- **Key app** (`firmware/vault/src/app.cpp`): first-boot setup (PIN type and length, PIN twice, 24 words on 4 pages, 3-word quiz), PIN lock screen with tries left, Top 5 home (favourites, then most used), A–M / N–Z lists, entry view (type password, user + password, 2FA code, favourite, delete), new password (4 recipes, username preset, name on the split picker, inject / inject again / regenerate / save), settings (new PIN, output BLE 1–4 / USB, BLE pairing passkey, wipe all), Dock menu (check-in, backup, restore, pair), Soft Lock screen, 24-word override, Restore screens, D11 timers.
- **Screen simulator:** `tests/sim_app.hpp` renders each screen to PNG when `KND_SCREENS=<dir>` is set. A sheet of the current screens is in `docs/ui_screens/key_screens_v0.png`.
- **Whole-system test** `dock_test_key_app`: the Key app driven by button presses against the Dock core over the simulated IR link (pair, check-in, backup, Soft Lock lifted by check-in, restore to a blank Key with the words typed on the Key).
- **Comms core** (`firmware/comms/`): C11 parser + dispatcher, fed by the Vault's real `CommsLink` in the tests, fuzzed with 200k random rounds. Zephyr BLE/USB HID glue and devicetree overlay are drafted for Phase B.
- Small choices made along the way are listed for review in `docs/agent_handoff.md` (2026-12-10 · Claude · Key app and Comms core).

Not done in Phase A (small, can follow): a battery level icon (low battery shows as "LOW BATT" when a write is refused), a keyboard-layout setting (US only per D10). Editing entries and adding 2FA keys followed on 2026-12-22, see the next section.

### Own passwords, 2FA keys and editing (2026-12-22)

Roshan chose how secrets he already has get into the Key: **they are typed on the Key itself** (D12). No PC, phone or Dock sees them on the way in, and the invariants stay as they are.

- **Typing:** a three-way picker (`ui/text_picker`): Up, Enter and Down each pick a third of the characters left. 3 or 4 presses for a letter of a name or a 2FA key, 4 or 5 for any printable character: about 70 presses for a random 16-character password, about 106 for a 32-character 2FA key. Hold Enter = done, Up+Down = undo, delete, back. It replaces the two-way picker for names as well.
- **Check screen:** every text is shown once in full before it is saved, with SAVE, FIX and DISCARD. FIX marks one character and retypes only that one. For a 2FA key it also shows the code the key gives now, to compare with the website. Once saved, a password or key is never shown again.
- **+ NEW:** generated password (four recipes), MY OWN, or 2FA ONLY; then username, name, password. A generated password is stored before TYPE IT sends it out, so the 30 s lock can't lose it.
- **EDIT** in the entry menu: name, username, password, 2FA key (add, change, delete), Enter after the password on or off. Changing a password or key asks KEEP OLD? and writes the copy ("MAIL OLD") first.
- **Usernames** are saved once (up to 20 of 47 characters) and shared by accounts; SETTINGS > USERNAMES changes and deletes them.
- **2FA keys** up to 40 bytes. One of more than 20 bytes doesn't fit next to a password, so the Key offers to make an entry of its own for it ("AMAZON 2FA"). Only the usual kind of code works: SHA-1, 6 digits, 30 s.
- **Locks while typing:** the two D1 locks (30 s after typing out, 10 min cap) wait for a text that was started and isn't saved yet, and come 30 s after it is saved or given up. At 20 min they no longer wait. The 2 min idle lock is unchanged. See D11.
- **Limits:** passwords up to 28 characters (the slot has no more room). What was typed is lost when the Key locks before it is saved; the PIN screen says so.
- Records: [protocols.md](protocols.md) §1.1. Tests: `vault_test_entry`, `vault_test_text_picker`, `vault_test_app_entry` and `vault_test_app_monkey` (random buttons, power cuts and locks against a model of the vault). Screens: `docs/ui_screens/key_screens_add_edit.png`.

---

## 3. Phase B: PC with toolchains, still no boards

Needs the laptop (the cloud container has no `arm-none-eabi-gcc`, Zephyr or nRF Connect SDK).
- STM32 build: startup file, linker script (code must stay inside pages 0..59, 120 KB), clock tree, CMake toolchain file. Check the size budget: core + BIP-39 list + font + UI should fit, but measure it early.
- nRF52840: nRF Connect SDK build for the MDBT50Q (custom board definition from the Rev A netlist: `P0.08` RX, `P0.13` LED).
- Optional, if Roshan wants BLE work before Rev A arrives: an nRF52840 USB dongle or DK (see decision D9) lets the Comms firmware pair with real phones and PCs now, fed from a USB-serial adapter in place of the Vault.

## 4. Phase C: needs the dev boards (#5, #6, #7; since 2026-12-15 the modular set, #17)

| Driver / task | Notes |
| :--- | :--- |
| Clock, SysTick, BOR | BOR level from the spec (~2.2–2.4 V) |
| ADC1 on PA6 | Gate for every flash write (≥ 1050 mV) |
| I2C1 + SSD1306 | Display power use when idle to be measured |
| RV-3028-C7 | Trickle charger for `C_VB1..4`, UTC read/set, clock-lost flag → Soft Lock |
| ATECC608B | Config + lock (irreversible per chip, see D5), PIN try limit for `IHardwareBinder` (coded, simulated chip only; the spare chip of E4 comes before any lock) |
| USART2 IR, TXINV | Restore and check-in RX via PB10 open-drain / PA3 analog rules |
| STOP2 + wake | Any button wakes (Up, Select and, since 2026-12-19, Down), 800 ms hold, RAM kept for recents. Clock alarm wake on `PC13` is in the code but switched off (`board::kRtcAlarmWake`). With the vault open, the STM32's own timer (`LPTIM1` on the `LSI`) wakes the Key when the lock is due (bring-up 3.6b) |
| Flash ECC NMI | Clear `FLASH_ECCR.ECCD` and treat the torn record as invalid (handoff #8 item 9); test by pulling the AAA mid-write (#11) |
| PBKDF2 timing | Measure 16384 iterations; adjust so unlock stays ≤ ~1 s |
| Final IR layout | After IR calibration (#7); swap `DraftLayoutV0` only if the bench shows a need |
| Comms on hardware | BLE LESC L4 with real hosts, USB HID with `USB_EN` gating, 0 V idle check |

## 5. Phase D: final Key PCB and production (#11, #12, #16)
- Pin changes from the final 22.5 × 52 mm Key PCB (#12), e.g. OLED power switch like `Q_OLED` on the #17 carrier.
- **RDP Level 2** on every Key that holds real passwords (security D3, Roshan 2026-12-13): flash `knd_flash.ps1 key app-release`, then `knd_flash.ps1 key lock -IUnderstandPermanent` (RDP 2, BOOT0 pin ignored). The release image (`KND_RELEASE`: no RTT, no dev binder) shows `NOT LOCKED` and never opens a vault on a chip that is not locked. RDP 2 means no firmware update ever: a bug fix means a new Key and a Restore. nRF `APPROTECT`, no OTA/DFU.
- Security invariant and power-cut audit on hardware (#11), battery life (#16).

---

## 6. Decisions for Roshan (each with a recommendation)

| # | Question | Recommendation |
| :--- | :--- | :--- |
| D1 | When to save `usage_count` (recents)? Saving on every inject is ~7,000 page erases a year. | **Decided (Roshan, 2026-12-10): low priority, saving once a week is fine.** Keep counts in RAM (survives STOP2) and save them with the next write that happens anyway, or at most once a week. |
| D2 | PIN policy | **Decided (Roshan, 2026-12-10):** PIN = a blind sequence of button presses (Up / Down / Enter; each has its own GPIO on Rev A: PA0, PA4, PA1). Long press of each button is a 4th–6th symbol, on by default and switchable off in software. Length 8–10 presses, fixed when the PIN is set, so entry submits itself at the last press (no OK button needed). Up+Down together clears a half-typed PIN without costing a try. 10 wrong PINs wipe the vault, no duress PIN. With long press on, 8 presses = 6^8 ≈ 1.7 M combinations; with it off, require 10 presses (3^10 ≈ 59 k). **Changed 2026-12-13 (security D2, Roshan):** every PIN is 10 presses with long press on all 3 buttons (6^10 ≈ 60 M); the 3-symbol and 8–9-press options are removed. From the 3rd wrong PIN the lock screen makes you wait before the next try (30 s, 1, 2, 5, 10, 30, 60 min), re-armed at boot so a power cut never skips it. |
| D3 | PIN stretching (KDF) | Keep PBKDF2-SHA256, 16384 iterations for now, and set the final count on Rev A so unlock takes about 1 s. The ATECC608B binding is the real brute-force barrier. |
| D4 | Restore screen order and where the 24 words are typed | **Decided (Roshan, 2026-12-10), changed 2026-12-13 and again 2026-12-14 (security D4):** all 24 words are typed on the Key only; the Dock has no word entry and no word or key crosses IR. Key order: receive, compare `NNN-NNN`, words, MAC check, "Replace vault on this Key?", new PIN, one commit. |
| D5 | ATECC608B setup (locking its config is permanent per chip) | **Reopened 2026-12-13 (security D5, Roshan):** the ATECC608B itself enforces the PIN try limit (counter-limited bind key; `docs/security/atecc_try_limit.md`). The STM32 strike log stays as the first limit. **Coded 2026-12-22**, tested on a simulated chip only. The chip takes a refill only after a proof of the owner key (ReqAuth), because a review found that an encrypted write alone could be forged. Try the config on one spare chip first (bring-up §4.4, E4). |
| D6 | Soft Lock "emergency override" from the spec | **Superseded 2026-12-13 (security D6, Roshan):** the dead-man switch is removed entirely (no Soft Lock, no Hard Wipe by time or unlock count). The home title shows `BACKUP!` when the last Backup is over 30 days old (or never made); it never locks or wipes. The 24 words on the lock menu still open the vault (forgotten PIN, or the ATECC608B try limit reached). **Added 2026-12-22:** the Key then asks for a new PIN right away, because Settings, Backup, PAIR DOCK and Restore all need one. The step can't be skipped: Up+Down with nothing typed locks the Key again, and docking waits until it is done. If the new PIN can't be saved (`NOT SAVED`: secure element, battery), the vault stays open and this one session is not asked for a PIN; a lock, a saved PIN or a wipe ends that. If the secure element is not the one that the vault belongs to, `NEW CHIP?` comes before the new PIN: `NO` or Back opens the vault for this one session without a PIN and leaves the chip alone, 2 minutes without a press lock the Key, `YES` takes the chip over and ends the old PIN. If that fails (the chip belongs to another vault, is silent or not set up), the vault stays open without a PIN too. |
| D7 | `PB5` (OLED reset in hardware_architecture.md, no such net on Rev A) | **Decided, done:** removed from hardware_architecture.md; add it on the final Key PCB only if the bench shows the OLED needs it. |
| D8 | Freeze the IR message layout now? | **Decided, done:** V0 written into protocols.md §3.1a; change only if IR calibration on Rev A shows a problem. |
| D9 | Buy an nRF52840 dongle/DK to start BLE work early? | **Decided: no.** Comms hardware work waits for the Rev A boards (expected early January 2027). The portable Comms core (A6) can still be done on the PC. |
| D10 | Keyboard layouts | **Decided (Roshan, 2026-12-10):** US only for now; other layouts are one table each if needed later. |
| D11 | Timers | **Decided:** display off after 30 s, auto-lock after 2 min idle, Comms off 60 s after the last inject, long-press Select (Enter) = instant lock. Note: with long press as PIN symbols (D2), instant lock only applies while unlocked. **Added 2026-12-13 (security D1, Roshan):** the Key locks 30 s after a password or 2FA code is typed (button presses do not extend it); an unlocked session is capped at 10 min; the PIN is asked again before Settings (new PIN, output, host pairing, wipe) and before a Backup, and a wrong PIN there locks the Key and counts as a strike. **Added 2026-12-22 (security F8):** also before PAIR DOCK and before a Restore over an existing vault, from the lock menu too, where the wait after wrong PINs (D2) applies. **Added 2026-12-18 (Roshan):** the time asleep comes from the RTC; if the RTC can't be read before or after a sleep (or its time went backwards), the Key locks on wake and asks for the PIN. An ordinary lock: no strike, no wipe. **Added 2026-12-22:** secrets typed or shown while no vault is open are dropped 10 min after the last press, also while the Key sleeps: a first setup in progress (the screen then says `SETUP STOPPED`; words already written down are void, the next setup makes new ones), the 24 words typed so far (a Restore is cancelled), a half-typed PIN. Without a clock chip the STM32's sleep timer keeps this time, and it can take 1.5 min longer; a nap of the Key loses nothing. **Added 2026-12-22 (Roshan):** the 30 s lock and the 10 min cap wait while there is typed text (or a new password) that isn't saved yet, and come 30 s after it is saved or given up, 20 min at the latest. An open menu without text holds nothing off, and a text started after the 10 min doesn't put the lock off again. The last minute is counted down in the title. While such a text is open no stored password can be typed out, and holding Enter means "done" or OK there, not lock. |
| D12 | How do passwords and 2FA keys that already exist get into the Key? | **Decided (Roshan, 2026-12-22): typed on the Key's own three buttons.** Not through a PC, a phone or the Dock. |

No decision needed (just do it): handoff storage details (#8 item 2, as implemented), ECC NMI handling (Phase C), pairing details in A2.

---

## 7. Suggested PR order

1. A1 protocol paperwork + decisions from §6
2. A2 pairing and multi-reply check-in (small, closes the Dock gap from PR #20)
3. A4 BIP-39 + A3 Restore receiver
4. A5 UI core + PNG screen simulator (can split into 2–3 PRs)
5. A6 Comms core (any time, independent)
6. Phase B toolchain builds on the laptop, then Phase C drivers when the dev boards (modular set) arrive
