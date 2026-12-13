# Threat model: Dock, backups and the IR link

Paper attack on the RP2040 Dock and the backup path, asked for by Roshan on 2026-12-12 ("what are the ways my passwords stored on the Key can be stolen?"). One of several scenario documents; the stolen-Key physical attack, the wireless/USB side of the Key and the supply-chain/human angles are covered separately.

- **Reviewed at:** `main` @ `441a81b` (docs + `firmware/dock`, `firmware/vault`, `firmware/shared`). No firmware was changed.
- **Caveat:** none of this firmware has run on real boards yet. Everything below is from reading the documents and the code, not from a bench test.
- **Question tested:** Roshan's stance is "the Dock is fully trusted". Is that safe?

---

## 1. Short answer

**A stolen Dock or a stolen microSD card does not give up your passwords.** That part of the design holds. The backup file is sealed with a 256-bit key that only the 24 words can open, the PIN wrap is removed before export, and the Dock never stores a vault key.

**The Dock is only "fully trusted" until the day you type the 24 words on it.** The Dock is an RP2040 with no secure boot, so its firmware can be replaced in under a minute, and with the current build even by a PC it is plugged into, with no button press. A replaced firmware learns nothing from normal backups and check-ins. It learns everything the first time the 24 words are typed on it, and those words open every backup ever made.

So the honest version of the rule is:

> The Dock is trusted to **keep** backups and to **keep time**. It should not be trusted to **see the 24 words**.

The three changes that matter most (details in §4):

1. Turn off the Pico SDK's "reboot into BOOTSEL over USB" feature in the Dock build (two compile definitions).
2. Make "type the 24 words on the Key" the default, and treat "type them on the Dock" as a convenience the user must knowingly choose, ideally after checking the Dock firmware.
3. Do not send the Backup Key or `K_DOCK` as plain light. Wrap them with a one-time key exchange.

---

## 2. What an attacker is after

| Asset | Where it lives | What it opens |
| :--- | :--- | :--- |
| **24-word Backup Key** (256 bit) | Paper; Key RAM during setup/override; **Dock RAM and the IR beam during a Restore with words typed on the Dock** | Every `vault.enc` ever exported, forever (there is no re-key) |
| **Vault key (MVK)** | Key RAM while unlocked; **Dock RAM for a moment** during the on-Dock word check | Same as above |
| `vault.enc` snapshots | microSD (all generations, never deleted), Dock QSPI flash while staging, the IR beam during every backup | Nothing without the Backup Key |
| `K_DOCK` (per Key) | Dock QSPI flash in the clear, IR beam during pairing, Key flash sealed under the MVK | Forging check-ins: resets the dead-man timer and sets the Key's clock. Opens no passwords |
| Dock clock | RV-3028 on the Dock, settable over USB | Dead-man timing and TOTP time on the Key |

Attackers considered: a thief who takes the Dock and/or the card; someone with a few minutes alone with the Dock ("evil maid"); a compromised PC that the Dock is plugged into; someone who can watch or inject 940 nm light at the cradle; a thief who holds a Key and has learned its PIN; and the loss of one of two Keys that share a vault.

---

## 3. Attacks, ranked by realism

Rating: **Stops it** = the design as written defeats the attack. **Partly** = it limits the damage. **No** = nothing stands in the way.

| # | Attack | Needs | Passwords stolen? | Design stops it? |
| :-- | :--- | :--- | :--- | :--- |
| 1 | PC silently reflashes the Dock over USB | Malware on a PC the Dock is plugged into | Not by itself; yes after attack 3 | **No** |
| 2 | Evil maid reflashes the Dock (BOOTSEL / SWD) | 1 minute alone with the Dock, a laptop | Not by itself; yes after attack 3 | **No** |
| 3 | 24 words typed on a tampered Dock | Attack 1 or 2, then the owner does a Restore | **Yes, everything, all history** | **No** |
| 4 | Thief with Key + PIN pairs it to their own Dock | Stolen Key, PIN, a $4 Pico | Already has them; dead-man switch defeated | **No** |
| 5 | Watching the IR light | Light sensor in or near the cradle | **Yes if a Dock-typed Restore is seen**; otherwise no | **Partly** |
| 6 | Stolen Dock and/or microSD, at rest | Theft | No | **Stops it** |
| 7 | Wrong time pushed into the Key | PC on the Dock's USB, or attack 1/2 | No; lock-out and possible wipe | **Partly** |
| 8 | IR injection into the always-on Dock receiver | IR LED + microcontroller at the cradle | No; junk backups, nuisance prompts | **Partly** |
| 9 | "Evil Restore": attacker's vault pushed into a Key | Rogue Dock or injector + hands on the Key, or attack 1/2 | No (vault destroyed or swapped) | **Partly** |
| 10 | Two Keys on one vault: lost Key cannot be revoked | Loss of either Key | Depends on the stolen-Key scenario | **No** |
| 11 | Borrowed / relayed check-in | Key + PIN, brief access to the real Dock | Already has them | **No** |
| 12 | Fingerprint collision (`NNN-NNN`) | Injector racing a real backup | No | **Stops it** in practice |

### Attack 1: a PC silently reflashes the Dock over USB

**Realism: high.** No hardware, no physical access, works on any Dock that is ever plugged into a computer, which the design requires for setting the clock.

Steps:
1. The Dock firmware is built with `pico_enable_stdio_usb(knd_dock_fw 1)` (`firmware/dock/target/rp2040/CMakeLists.txt:52`) and nothing else. In Pico SDK 2.3.1 that turns on two reset features by default (`pico_usb_reset`, `usb_reset_config.h`): opening the serial port at 1200 baud, and a vendor interface used by `picotool reboot -u`. Either one reboots the RP2040 into its ROM bootloader. No button is pressed and nothing shows on the OLED.
2. In the bootloader the PC can read the whole flash (`picotool save -a`): both `K_DOCK`s in the clear (`storage.hpp` `PairedKey`, "sent and stored as is") and any staged `vault.enc`.
3. The PC writes a modified Dock firmware and reboots. The Dock looks and behaves the same.

What the attacker has now: ciphertext, `K_DOCK`, and a Dock that does what they want. Still no passwords. The modified firmware waits for attack 3, and can meanwhile do attacks 7 and 9, or quietly not save backups while showing `SAVED NNN-NNN` (it knows the right code from `IR_HELLO_BACKUP`).

Cost and skill: free; a hobbyist who has built the open-source Dock firmware once.

Does the design stop it? No. Invariant 4 says the Dock never stores vault keys, which is true, but nothing protects the Dock's own firmware.

Fix:
- Production Dock image: `target_compile_definitions(knd_dock_fw PRIVATE PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=0 PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=0)`. Keep them on for `knd_dock_bringup` only.
- Remove the `IR <name> <value>` tuning commands from the production image too (`dock_app.cpp:415`). They are RAM-only and cannot leak anything, but an unauthenticated PC can use them to break the link timing.
- Prefer a charge-only cable or a wall plug for daily power, and set the clock from a PC you trust.

### Attack 2: evil maid reflashes the Dock

**Realism: medium-high** for anyone who can be alone with the Dock (it lives on a desk; the Key lives in a pocket).

Steps: hold `SW_BOOT` while plugging in USB (netlist §B2, trap 5), drag a UF2 onto the drive that appears. Or clip a debug probe on `J_SWD_D` (`SWCLK, GND, SWD`). The RP2040 has no secure boot, no flash read-out protection and no way to lock SWD, so this cannot be closed in firmware.

Result, cost and skill: same as attack 1, plus about a minute of physical access.

Does the design stop it? No, and on an RP2040 it cannot.

Fix (pick by effort):
- **Check before trusting.** The ROM bootloader cannot be modified, so a read-out made in BOOTSEL mode is honest. Before any Restore where the words will be typed on the Dock: boot it into BOOTSEL and run `picotool verify` against the released UF2 (or just re-flash the release). Document this as part of the Restore procedure.
- Final Dock (#13): leave `J_SWD_D` unpopulated and without pads, put the BOOTSEL contact inside the case, add a tamper-evident seal over the case seam.
- Stronger, hardware change: RP2350 instead of RP2040 on the final Dock. It has signed boot and OTP key storage, which turns attacks 1 and 2 from "one minute" into "not practical". Worth a decision before the final Dock PCB.

### Attack 3: the 24 words typed on a tampered Dock

**Realism: follows from 1 or 2; impact: total.** This is the attack that actually steals passwords.

Steps:
1. Attacker tampers with the Dock (attack 1 or 2) and waits.
2. The owner does a Restore and chooses "type the 24 words here" (`dock_app.cpp` `kWordsChoice`, the first option offered: `OK=HERE BACK=KEY`).
3. The modified firmware keeps the words. It can write them to an unused flash sector, hide them on the microSD, send them over USB next time a PC is attached, or blink them out of the IR LED.
4. The attacker collects them and decrypts every snapshot on the card, including old ones with entries the owner has since deleted (files are never deleted, `snapshots.hpp`).

Things that make this more likely than it sounds:
- A Restore is not rare in this design. The Hard Wipe (60 days / 200 unlocks without a check-in, `dead_man.hpp`) and the 10-wrong-PIN wipe both end in a Restore. So does setting up a second Key, and so does every later sync of that second Key (attack 10).
- Typing 24 words on a joystick is much nicer than on three buttons, so the Dock path is the one that will be used.
- The Backup Key and the vault key never change. One leak is permanent.

Also note: even the honest Dock firmware derives the vault key for a moment, to check that the words fit the snapshot (`dock_app.cpp:321-345`, `unwrap_backup(hdr.keys, key, mvk)`; wiped straight after). Invariant 4 as reworded on 12-10 covers the Backup Key in RAM but not this. It is harmless on an honest Dock, but the document should say it.

Does the design stop it? No. The RAM-only rule protects against a Dock stolen *after* a Restore. It does nothing against a Dock tampered with *before* one.

Fix:
- Make "on the Key" the default choice and the Dock entry an explicit opt-in ("Dock firmware checked? OK"). Or remove Dock entry and improve the Key's letter wheel.
- If Dock entry stays: add the BOOTSEL verify step from attack 2 to the Restore instructions.
- Remove the reasons to need the words often: see attack 10 (sync a second Key without words) and consider whether the time-based Hard Wipe earns its keep (§5).
- Add a re-key action on the Key (new vault key + new 24 words, re-encrypt, new backup), so a suspected leak can be closed.

### Attack 4: thief with Key and PIN pairs it to their own Dock

**Realism: medium** (the PIN is 8 to 10 presses on 3 buttons; it can be watched). It belongs here because the fix is on the pairing path.

Steps:
1. Thief has the Key and its PIN, within 30 days / 100 unlocks of the last check-in.
2. They flash the open-source Dock firmware onto a stock Pico (the `KND_DOCK_BOARD=pico` build exists), add an IR LED and phototransistor, and hold a magnet near the Key's Hall switch.
3. On the Key: Dock menu, `PAIR DOCK` (`app.cpp` `View::kDock` case 3). No extra check is asked. They press OK on their own Dock. The Key drops the old pairing and accepts check-ins from the thief's Dock from then on.

Result: the dead-man switch never fires again. In truth the thief did not need this to read the passwords: with the PIN they can type out every entry in one unlocked session. The dead-man timer only ever protected against a thief who learns the PIN more than 30 days after the theft.

Does the design stop it? No. The magnet interlock (invariant 5) is not authentication; any magnet closes it.

Fix: when a Dock is already paired, `PAIR DOCK` should need either a fresh successful check-in with the current Dock or the 24 words typed on the Key. Cheap to add and it makes the dead-man timer mean what it says.

### Attack 5: watching the IR light

**Realism: low to medium; impact ranges from none to total.**

The link is 940 nm on-off keying at 9600 baud with no encryption (protocols.md §3). 9600 baud is too fast for an ordinary camera but trivial for a photodiode and a $10 logic analyzer. The beam is meant to stay inside the cradle; how much escapes through the smoke-tinted lens and around the Key has not been measured.

What a listener gets, by flow:

| Flow | Sent as plain light | Value |
| :--- | :--- | :--- |
| Backup | The whole `vault.enc`, looped until the Key is lifted | Ciphertext only. Same as stealing the card (attack 6) |
| Check-in | Nonce, time, HMAC | Nothing. Fresh 128-bit nonce, cannot be replayed (`dock_link.cpp`, `ir_link.hpp`) |
| Pairing | `K_DOCK`, repeated every second for up to 2 minutes (`dock_link.cpp:143`, `ir_tuning.hpp`) | Forge check-ins for that Key (see below) |
| Restore, words typed on Dock | **The 32-byte Backup Key** (`IR_RESTORE_KEY`, protocols.md §3.2) right after the full ciphertext | **Everything** |

Steps for the worst case: plant a small receiver in or beside the cradle (or build it into a tampered Dock case without touching the firmware, which defeats the BOOTSEL check), wait for a Dock-typed Restore, read 996 chunks plus one key frame, decrypt.

About `K_DOCK` in the clear, which Roshan accepted on 12-10. The real risk is small, and I agree with the decision as far as theft goes:
- `K_DOCK` opens no passwords.
- It is only useful to someone who also holds the Key **and** can unlock it, because the Key will not start a check-in while locked (`start_checkin` needs the vault key to open the sealed `K_DOCK`).
- For that person it turns "Dock required after 30 days" into nothing. Attack 4 already gives them that for free.
- One extra thing it allows: during pairing, a listener who caught the offer can answer the Key's check-in before the owner reaches the Dock's OK button, with any time they like. The Key then shows `PAIRED` and takes that time (attack 7). Low realism, needs an emitter in the cradle at pairing time.

Does the design stop it? Partly. Backups and check-ins are safe to watch. Pairing and Dock-typed Restore are not.

Fix:
- Both leaking flows are two-way already, so add a one-time X25519 exchange and send `IR_RESTORE_KEY` and `IR_PAIR_OFFER` encrypted under the shared key (ChaCha20-Poly1305 is already in `crypto.cpp`; X25519 is not). This defeats every passive listener. It does not defeat a tampered Dock; that needs attack 3's fix.
- Add a light-leak measurement to IR calibration (#7): with the Key seated and transmitting, how far from the closed Dock can a bare phototransistor still decode frames? Aim for "not at all outside the case".

### Attack 6: stolen Dock and/or microSD

**Realism: high (burglary); impact on passwords: none.** This is where the design does its job.

What the thief gets and why it does not help:
- Every `vault.enc` generation on the card. Each slot is ChaCha20-Poly1305 under the vault key; the vault key appears only wrapped under a key derived from the 256-bit Backup Key (`vault_session.hpp` key schedule). There is nothing to brute-force.
- The PIN wrap is zeroed before export (`backup_image.cpp:39`), so the short PIN cannot be attacked from a backup, even together with a stolen Key's secure element. This was the right call.
- `K_DOCK` for up to two Keys from the QSPI flash (trivial to read: BOOTSEL + `picotool save`). Useless without the matching Key and its PIN.
- The Backup Key is not there: RAM only, wiped after the Key's ACK, on cancel and on failure (`restore.hpp`, `dock_app.cpp` `leave_words`).

What does leak (metadata, not passwords):
- How many entries the vault has. Unused slots are stored as `0xFF` (protocols.md §3.3), so the claim there that the file "reveals nothing about the vault" is only true of the file size.
- Which slots changed between generations (unchanged slots are byte-identical across snapshots) and roughly when (FAT timestamps, generation numbers in file names).
- Deleted entries stay recoverable from old snapshots by anyone who later gets the 24 words.

Fix (all optional): fill unused slots with random bytes or sealed dummy records on export; offer "keep last N snapshots" on the Dock; fix the sentence in protocols.md §3.3.

### Attack 7: wrong time pushed into the Key

**Realism: medium via USB; impact: lock-out, possibly a wipe weeks later. No theft.**

The Dock's clock decides the dead-man timer and the Key's TOTP time. The Key accepts any time that is not older than its last check-in, however far ahead (`dock_link.cpp` `CheckinSession::on_frame`, `app.cpp:1471-1472`).

Steps over USB, honest Dock firmware:
1. `TIME <t>` with a jump of 10 minutes or less is applied silently; bigger jumps ask for OK on the Dock (`dock_app.cpp:443`). There is no limit on how often.
2. A PC sends `TIME now+600` in a loop. About 8,800 lines move the clock 61 days with no prompt.
3. At the next check-in the Key takes the future time as its clock and as its "not before" floor.
4. When the Dock's clock is later corrected, every check-in fails with `DOCK CLOCK IS BEHIND`, and so does re-pairing (it uses the same floor). 30 days later the Key soft-locks; 60 days later it hard-wipes on the next unlock, unless the owner uses the 24 words on the Key, which restarts the timer but leaves the floor where it is. Meanwhile TOTP codes are wrong.

A tampered Dock (attack 1/2) can do the same directly.

Does the design stop it? Partly. The confirm prompt was added for exactly this reason (see the comment in `dock_app.hpp`), but the silent-slew path walks around it, and the Key has no way back from a poisoned floor short of wipe and Restore, which again means the 24 words.

Fix:
- Dock: budget the silent correction (for example 10 minutes total per power-up or per day); anything beyond that asks for OK.
- Key: if the Dock's time is more than, say, 35 days ahead of the Key's own clock, show the date and ask before accepting.
- Key: let the 24-word override also reset the time floor, so recovery does not need a wipe.

### Attack 8: IR injection into the always-on Dock receiver

**Realism: low to medium (needs an emitter at the cradle); impact: nuisance.**

The Dock receiver is always on (decision 12-09) and backup frames carry no authentication, only a CRC and a SHA-256 that the sender picks.

What an injector can do:
- Send a complete fake "backup" with any generation number. With nothing staged, the Dock stages it and saves it to the card with no prompt (`dock_app.cpp:122-152`). About 80 seconds each.
- 16 fakes with high generation numbers fill the Restore menu, which lists only the 16 newest (`kMaxListed`, `snapshots.cpp`). The real backups are still on the card but cannot be picked on the Dock until the junk is deleted with a PC.
- Fill the card, or wear the staging flash by starting new backups over and over.
- Raise `PAIR NNN-NNN` prompts. Storing needs OK on the Dock, so this only works if the owner confirms a pairing they did not start. A confirmed fake can evict a real Key from one of the two slots.

What it cannot do: get a fake snapshot accepted by a Key. The Key checks the file MAC under the vault key (`restore_receiver.cpp` `verify`), and the honest Dock checks typed words against the snapshot header first (`WORDS DON'T FIT`).

Does the design stop it? Partly: no theft, prompts on pairing and on overwrite, but unauthenticated backups are stored.

Fix: the Dock already shares `K_DOCK` with each paired Key. Add the Key id and `HMAC(K_DOCK, sha256 || vault_gen)` to `IR_HELLO_BACKUP`; store without a prompt only when it verifies, otherwise ask. Sort the Restore menu by verified-first.

### Attack 9: "Evil Restore"

**Realism: low; impact: vault destroyed or swapped, no theft of existing passwords.**

The Key accepts a Restore from the lock screen without the PIN (`app.cpp` lock menu, `RESTORE` when docked), and if the Dock sends `IR_RESTORE_KEY` the Key uses that key without the user typing anything (`restore_receiver.cpp:145-150`, `app.cpp` `kRestoreCode`). So whoever controls the Dock end can supply both a vault and the key that opens it.

- Destructive version: someone with a few minutes with a locked Key and a rogue Dock restores their own empty vault onto it, answers `Replace vault? YES` and sets a PIN. The owner's vault on that Key is gone. Their backups are not.
- Trojan version: a tampered Dock, during the owner's own Restore, sends the attacker's vault and key instead. The owner sets a PIN and carries a Key whose vault key the attacker knows; everything added later is readable from the next backup. In practice the owner would notice at once that none of their entries are there, so this is weak.

Does the design stop it? Partly: `Replace vault?` must be confirmed on the Key and nothing is committed before that.

Fix: on a Key that already has a vault, require the PIN (or the current vault's 24 words) before Restore can replace it. Show `KEY FROM DOCK` on the Key when the Backup Key arrived over IR, so the user knows they did not type it.

### Attack 10: two Keys sharing one vault

**Realism: this is a design gap rather than an attack.**

A second Key is made by restoring a snapshot onto it, so both Keys hold the same vault key and the same Backup Key wrap, each with its own PIN and secure element. The Dock stores one `K_DOCK` per Key (`storage.hpp`, `kMaxPairedKeys = 2`).

Consequences:
- **No revocation.** If one Key is lost, the other keeps working and the Dock slot can be reused, but the lost Key still holds the full vault as of its last sync and the same vault key. If the stolen-Key attack ever succeeds against it, the attacker can also open every snapshot on the card, past and future, because nothing re-keys.
- **Twice the PIN exposure.** Two Keys means two independent sets of 10 PIN tries and two places to watch a PIN being typed.
- **Every sync needs the 24 words.** The second Key only updates by Restore, and Restore always asks for the words, most conveniently on the Dock. This turns a once-in-a-lifetime ceremony into a routine one and multiplies the exposure in attacks 3 and 5.
- A check-in request carries no Key id, so the Dock answers for both Keys every time. Harmless (each answer is an HMAC over a fresh nonce) but it does tell a listener how many Keys are paired.

Fix:
- Word-free sync: an unlocked Key that already holds the same vault key can check the file MAC of a newer snapshot itself. Accept such a Restore with the PIN only, no words.
- Re-key action (same as attack 3): after losing a Key, generate a new vault key and new words on the remaining Key, back up, delete old snapshots.
- Write the lost-Key procedure into the user docs.

### Attack 11: borrowed or relayed check-in

**Realism: low.** The Dock answers any `IR_CHECKIN_REQ` with no button press (`dock_app.cpp:227`). A thief with Key + PIN and occasional access to the real Dock (a housemate, or an accomplice relaying the light) can keep the dead-man timer happy. Nonces stop pre-recording answers for later. Like attack 4, this only matters to someone who can already read the vault. Optional fix: show `CHECK-IN KEY n` on the Dock so the owner can notice check-ins they did not make; an OK press would cost the "auto check-in on docking" convenience and is probably not worth it.

### Attack 12: fingerprint collision

The `NNN-NNN` code is 20 bits. An injector could find a fake backup with the same code as the real one in about a million SHA-256 tries, but the result is only a junk file on the card that fails at Restore, and the Dock compares full hashes internally. Not worth more than this note. Against a tampered Dock the code proves nothing, because the Dock chooses what it displays.

---

## 4. Fix list, in order of value

| Priority | Fix | Closes | Effort |
| :-- | :--- | :--- | :--- |
| 1 | Disable USB reset-to-BOOTSEL (two compile definitions) and the `IR` tuning commands in the production Dock image | Attack 1 | Minutes |
| 2 | 24 words on the Key by default; Dock entry is opt-in, with a BOOTSEL `picotool verify` step in the Restore instructions | Attack 3 (and most of 2) | Small (UI order + docs) |
| 3 | Pairing a new Dock over an existing pairing needs a current-Dock check-in or the 24 words on the Key | Attack 4 | Small |
| 4 | Clock: budget silent slews on the Dock; Key asks before a big forward jump; 24-word override resets the time floor | Attack 7 | Small |
| 5 | One-time X25519 exchange; encrypt `IR_RESTORE_KEY` and `IR_PAIR_OFFER` | Attack 5 | Medium (new primitive, protocol change while the layout is still V0) |
| 6 | Word-free sync between Keys that share a vault key; re-key action | Attacks 10, 3 | Medium |
| 7 | Authenticate `IR_HELLO_BACKUP` with `K_DOCK` | Attack 8 | Small to medium |
| 8 | PIN (or current words) before a Restore may replace an existing vault; `KEY FROM DOCK` notice | Attack 9 | Small |
| 9 | Final Dock hardware: no SWD pads, internal BOOTSEL, tamper seal; consider RP2350 for signed boot | Attack 2 | Hardware decision for #13 |
| 10 | Random-fill unused slots on export; snapshot retention; fix the "reveals nothing" sentence | Attack 6 metadata | Small |
| 11 | Light-leak test in IR calibration | Attack 5 | Bench time in #7 |

Suggested wording for invariant 4 if fixes 2 and 5 are taken: "The Dock stores and streams ciphertext only. It may hold the Backup Key (and, for the word check, the vault key) in RAM during a Restore **that the user chose to type on the Dock**; both are wiped after the Key's ACK or a cancel, and neither is ever sent as plain light."

---

## 5. A note on the dead-man timer

Seen from this side of the system, the dead-man logic protects less than it appears to and costs more:

- It does not protect against a thief with the PIN who acts within 30 days / 100 unlocks: they can read everything in one session, and can re-pair to their own Dock (attack 4).
- It does not protect against a thief without the PIN: the 10-try wipe and the secure element do that.
- The time-based Hard Wipe never fires if the clock is lost (pull the AAA and wait out the RTC hold-up: `evaluate_dead_man` goes to Soft Lock, never to wipe, by design). So a patient attacker avoids it for free.
- What it does do reliably is wipe the owner's own Key after a long holiday, which forces a Restore, which is the one moment the 24 words are exposed (attack 3).

That is a goal-level trade-off for Roshan, not a bug. A milder option that keeps the intent: Soft Lock only (Dock or 24 words on the Key required), no time-based Hard Wipe; keep the unlock-count wipe if wanted.

---

## 6. What was checked and found sound

- Check-in: fresh 128-bit nonce per request, HMAC-SHA256 under `K_DOCK`, constant-time compare, time floor against replayed or rolled-back clocks (`ir_link.hpp`, `dock_link.cpp`). No replay, no forgery without `K_DOCK`.
- Backup file: every byte covered by a MAC keyed from the vault key; header fields that drive key derivation are bound into the wrap's AAD (`vault_session.cpp` `wrap_aad`), so a tampered Dock or card cannot downgrade the KDF or splice slots. A Restore is staged beside the live vault and committed in one header write only after the MAC check (`restore_receiver.cpp`).
- PIN wrap removed from exports (`backup_image.cpp:39`).
- `K_DOCK` sealed under the vault key on the Key (`dead_man.cpp` `seal_k_dock`), so a Key flash dump does not reveal it and a locked Key cannot be made to check in.
- Dock flash driver refuses writes below `kDockDataBase` (`dock_drivers.cpp:74`), so the Dock firmware cannot be overwritten by its own storage code.
- Backup export keeps the Key's IR receiver off (`app.cpp` `start_backup`), so nothing can be injected into a Key during a backup.
- Rollback (serving an old genuine snapshot) restores old data but leaks nothing.
