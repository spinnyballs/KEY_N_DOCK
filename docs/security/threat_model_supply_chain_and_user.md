# Threat model: supply chain, firmware integrity and the user

Written by Claude on 2026-12-12 at Roshan's request ("what are the ways my passwords stored on the Key can be stolen?"). Based on `main` at `441a81b`.

This is a paper review. Nothing here was tried on hardware, because no boards exist yet. Every "the design does / does not stop this" line points at the file it was checked against. Where I could not confirm something from the repo, it says so.

**Scope of this document:** tampered or counterfeit hardware, a malicious firmware build or flash, the firmware update path, evil-maid attacks (the Key swapped or modified while you are away), watching or hearing the PIN, coercion, handling of the 24 words, and the wipe rules used against you as denial of service. The stolen-Key lab attacks, the wireless/USB side and the Dock/backup/IR side are covered in their own documents.

**Assumption, as asked:** everything goes as planned. That means the final Key has RDP set, `APPROTECT` set, the SWD tabs snapped off, and the ATECC608B locked (`docs/hardware_architecture.md` §"Final Bench Steps", `docs/key_firmware_plan.md` §5). Section 3.1 looks at what happens if one of those planned steps is quietly missed, because that is the most likely way the plan fails.

---

## 1. What an attacker is actually after

There are four things that each give up the passwords. Every attack below is a way to get one of them.

| Target | What it opens | Where it lives |
| :--- | :--- | :--- |
| **The 24 words** (Backup Key) | Every password, from the Key or from any `vault.enc` copy. No PIN, no ATECC608B, no retry limit (`VaultSession::unlock_with_backup_key`, `firmware/vault/src/vault_session.cpp`). | Wherever you wrote them down. Dock RAM during a Restore (invariant 4 exception, `AGENTS.md` §2). |
| **PIN + the physical Key** | Every password. | Your head, your fingers, and anyone who watched. |
| **Code running on the Vault MCU** | Every password after your next unlock. | STM32L431 flash pages 0..59. |
| **Code running on the Comms MCU** | Only the passwords you type out from then on (`CMD_TYPE_HID` carries them in the clear by design, `docs/protocols.md` §2.2). Never the PIN, never unused entries. | nRF52840 flash. |

---

## 2. Ranking

Ranked by how likely the attack is to really happen to this project, not by how clever it is. Cost is the attacker's cost.

| # | Attack | Cost / skill | Stopped by the design today? | Section |
| :-: | :--- | :--- | :--- | :-: |
| 1 | The 24 words are found, photographed or stored on a phone/cloud | None | **No.** Nothing in the design can. | 4.1 |
| 2 | PIN watched or filmed, Key stolen later | A phone camera | **No** | 4.2 |
| 3 | A "real" Key is built with dev settings left on (RDP 0, RTT, dev binder, unlocked ATECC) | $5 probe, 1 minute | **Not enforced.** Planned, but nothing checks it. | 3.1 |
| 4 | Dock reflashed over USB by the PC it is plugged into, then steals the 24 words at the next Restore | Malware on a PC, no hardware | **No** | 3.4 |
| 5 | Coercion ("unlock it") | None | **No**, by decision D2 | 4.4 |
| 6 | Denial of service: 10 wrong PINs, or the 100/200-unlock dead-man limits | 2 minutes with the Key, or just time | **No**, by design; recoverable only with Dock snapshot + 24 words | 5 |
| 7 | Evil maid adds a Comms implant or a button logger inside the Key | $20–50 of parts, a few hours alone with the Key, soldering skill | **Partly.** The vault at rest is safe, the passwords you type are not. | 3.5 |
| 8 | Evil maid swaps the Key for a look-alike that harvests the PIN | Build one Key (the design is public), two visits | **No** | 3.6 |
| 9 | Build laptop or repo compromised, malicious image flashed | Remote malware or a bad commit | **No check exists** | 3.2 |
| 10 | Counterfeit or remarked chips (STM32, ATECC608B) from a grey-market seller | None for the seller; it happens untargeted | **Partly** (ID checks at bring-up) | 3.3 |
| 11 | Targeted tampering at the PCB fab | State-level effort | No, and not worth defending | 3.3 |

The short version: the cryptography and the two-chip isolation are not where this system is weakest. The weak spots are the paper with 24 words, the 3-button PIN in public, the unlocked Dock firmware, and the gap between "planned production lock-down" and anything that enforces it.

---

## 3. Supply chain and firmware integrity

### 3.1 Dev settings left on a Key that holds real passwords (most likely firmware failure)

**Steps.** You flash a board, it works, you start using it "for a few days" before the Phase D lock-down. Someone with the Key for one minute clips a debug probe onto `J_SWD_V`.

- With RDP Level 0 (the bring-up setting, `docs/bringup_plan.md`, ground rules): the whole flash reads out, including the vault header (salt, PIN wrap) and the strike log.
- If the image is the dev-binder build (`knd_vault_fw_devbinder`, `KND_INSECURE_DEV_BINDER`): the PIN can then be guessed on a PC. The PIN space is 6^8 ≈ 1.7 million (D2) with PBKDF2 at 16,384 rounds (D3), which is minutes of GPU time.
- If the image is the product build with a real ATECC608B: the attacker runs their own code on the STM32 (or drives the I2C bus directly) and uses the ATECC608B as an oracle. Its HMAC command takes any caller and has no counter of its own (D5: "the strike log in STM32 flash stays the retry limit"; `AteccBinder::bind`, `firmware/vault/target/stm32l431/devices.cpp`). The strike log is skipped because the attacker's code never writes it. 1.7 million HMAC calls at tens of milliseconds each is about a day. *Status 2026-12-22: the chip now counts and stops after 10 tries. This is coded and tested on a simulated chip only, see [atecc_try_limit.md](atecc_try_limit.md).*

**Cost / skill.** $5 probe, hobby level.

**Does the design stop it?** Only by a manual checklist. Three things make the slip easy:

- `knd_build.ps1` builds the product Key image with RTT on. `KND_RTT` defaults to `ON` (`firmware/vault/CMakeLists.txt` line 54) and the script never passes `-DKND_RTT=OFF`.
- `knd_flash.ps1` has `bringup`, `app`, `app-dev` and `recover`, but no step that sets RDP or `APPROTECT`, and no step that checks them.
- The firmware never looks at its own protection state. It will provision a vault on an RDP 0 chip.

**Fix.**
1. Add a `production` image: `KND_RTT=OFF`, dev binder impossible, and a boot check that refuses to create or restore a vault unless RDP ≥ 1 and the ATECC608B config and data zones are locked. Show `NOT LOCKED` on the OLED instead. A dev build shows a permanent `DEV` mark on the lock screen.
2. Add `knd_flash.ps1 key lock` (set RDP, set `nSWBOOT0`/`nBOOT0` so the `BOOT0` pin is ignored, write-protect pages 0..59) and `comms lock` (`APPROTECT`), each followed by a read-back that proves SWD is closed.
3. Decide RDP Level 2 for any Key that holds real passwords. Level 1 can be regressed to 0, which erases the vault but lets an attacker install their own firmware (see 3.5).
4. Give the ATECC608B its own limit, so it stops being a free oracle: a monotonic-counter-limited key, or an authorisation step with a secret only the STM32 holds. D5 put this off; this is the reason to bring it back before the final Key. *Status 2026-12-22: D5 was reopened and the counter-limited key is coded. A spare chip must pass bring-up E4 before any chip is locked.*

### 3.2 Malicious firmware from the build machine or the repo

**Steps.** The attacker changes what gets built, not the device: malware on the laptop, a swapped toolchain binary, or a small source change that looks innocent. Useful changes are tiny: make the vault key or the 24 words predictable (weak random numbers at provisioning), or send the vault key out through Comms as "keystrokes" once.

**Where it can enter.**
- Toolchains come from several places, and only the Arm GCC download is hash-checked (`docs/firmware_toolchain.md` §1). WinLibs GCC, CMake, Ninja, picotool, pioasm, OpenOCD and the nRF Connect SDK are taken as delivered.
- `pico_sdk_import.cmake` can fetch the Pico SDK from GitHub with no pinned commit hash.
- The scripts are run with `-ExecutionPolicy Bypass`, from a folder that two AI agents (Claude and Antigravity) and you all write to. A file either agent reads (a datasheet, a web page, a PR comment) could carry instructions aimed at the agent.
- `main` has no branch protection, and the repository is public.
- `knd_flash.ps1` flashes whatever is in `firmware/out/`. `BUILD_INFO.txt` records the commit and a 16-character hash per image, and notes "uncommitted changes", but nothing ever compares those against a reviewed commit, and a dirty tree is not blocked.

**Cost / skill.** Generic PC malware will not bother with this. It takes someone who targets you or this project. Low likelihood today, higher if the project gets users.

**Does the design stop it?** No check exists. One thing does help a lot: the Vault image has almost no third-party code. FatFs is Dock only, Zephyr is Comms only, and the crypto is in-tree with test vectors (`firmware/vault/tests/crypto_vectors.hpp`, BIP-39 list pinned by SHA-256 in `gen_bip39.py`). So the amount of code to review for the chip that matters is small.

**Fix.**
1. Build the Key and Dock images a second time somewhere independent and compare full SHA-256 hashes before flashing a real Key. The cloud container can already build both (`docs/firmware_toolchain.md` §2); it uses GCC 13 against 15.2 on the laptop, so pin one compiler version in both places to get identical files. A GitHub Actions job on a tag is the tidy form.
2. Make `knd_flash.ps1 ... app` refuse a dirty tree and print the full hash next to the expected one from the independent build.
3. Pin every tool by hash (a small `tools.lock` checked by `knd_env.ps1`), and pin the Pico SDK and NCS by commit.
4. Turn on branch protection for `main`, and read agent-written diffs to `firmware/vault/` and `firmware/shared/` before merging. Those two folders are the whole trusted base of the Key.
5. Flash real Keys from a tagged release only, never from a working branch.

### 3.3 Tampered boards and counterfeit chips

**Tampering at the fab (JLCPCB).** To help an attacker, the fab would have to recognise this one hobby order, understand it, and fit a modified part or an extra chip. That is a state-level effort against one person. Not realistic, and a hobby project cannot defend against it anyway. One helpful fact: the nRF52840 module `U2` is never fitted by the fab (`AGENTS.md` §4, always `DNP`), and both MCUs arrive blank and are flashed by you.

**Counterfeit or remarked chips (realistic, untargeted).** This is a real market problem for STM32 parts and secure elements bought from marketplace sellers. Nobody is attacking you; you just get a different chip.

| Chip | What a fake or wrong part costs you | Caught today? |
| :--- | :--- | :--- |
| STM32L431 (Vault) | Clone cores often have weaker or broken read protection and a poorer random number generator. Both silently remove protections this design leans on. | Bring-up V1 reads `DEV_ID = 0x435` (`docs/bringup_plan.md`). The driver handles the RNG seed/clock error flags (`stm32l431_hal.cpp` line 221). A clone can pass both. |
| ATECC608B | A blank or older part (for example a 608A, which has published fault attacks) still answers HMAC commands, so the Key works, but the "real brute-force barrier" (D3) is not what you think it is. | `atecc` bring-up command shows revision, serial and lock state (`docs/day_one_checklist.md`). Good against honest mislabels. |
| nRF52840 module | Arrives with unknown firmware. | Yes: it is erased and flashed by you; C3 reads `INFO.PART`. |
| RP2040 (Dock) | Has no read protection or secure boot at all, real or fake. See 3.4. | n/a |

**Fix.**
1. Buy the STM32 and ATECC608B only through the JLCPCB/LCSC parts library or an authorised distributor, never from a marketplace listing. This matters most for loose ATECC608B chips bought for the "spare" in decision R2.
2. At bring-up, write down per board: STM32 `DEV_ID`, `REV_ID` and UID, ATECC revision and serial, nRF `INFO.PART` and variant. Keep the list in the repo.
3. Do not depend on one random source. Mix the STM32 TRNG with the ATECC608B `Random` output and the chip UID through SHA-256 before making the vault key and the 24 words. A weak generator in either chip is then not enough.
4. Add a short start-up self-test of the TRNG (repeated-value and all-zero checks) and refuse to provision if it fails.

### 3.4 Firmware update path

**Key.** There is no update path, on purpose: "no OTA/DFU" (`docs/key_firmware_plan.md` §5), no bootloader of ours, SWD tabs snapped off. That removes a whole class of attack. Two leftovers:

- The STM32 ROM bootloader starts if `BOOT0` is pulled high. `BOOT0` goes to ground through 10 kΩ (trap 4, `AGENTS.md`), so one probe on that pad overrides it. At RDP 1 the bootloader cannot read flash, but it can regress to RDP 0 (erasing the vault) and accept new firmware. Fix: set the option bits so the pin is ignored (`nSWBOOT0 = 0`, `nBOOT0 = 1`), and use RDP 2 on real Keys. (I have not checked which serial ports the L431 bootloader listens on against ST's AN2606; if USART2 is among them, that is the IR port, which is one more reason to disable the pin.)
- No updates also means a firmware bug cannot be fixed on a locked Key. The fix is a new Key plus a Restore. Worth saying out loud before RDP 2 is set on the first one.

**Comms.** No MCUboot (`docs/firmware_toolchain.md` §2), so no over-the-air or USB update. Good. `APPROTECT` recovery erases the chip, which gives an attacker a blank chip to load (see 3.5), not your bonds.

**Dock (the real hole here).** The RP2040 has no read protection and no secure boot. Anyone with the USB port can reflash it:

- Hold `SW_BOOT` while plugging in, or
- no button at all: the Dock app enables USB stdio (`pico_enable_stdio_usb(knd_dock_fw 1)`, `firmware/dock/target/rp2040/CMakeLists.txt`), and the Pico SDK's USB stdio includes a reset-to-bootloader interface by default. `knd_flash.ps1` relies on exactly this (`picotool load -f`, "a running KEY_N_DOCK image can be rebooted into BOOTSEL by picotool").

**Steps.** Malware on any PC the Dock is plugged into (the clock is set over USB, so it will be plugged into one) reflashes the Dock with a copy that behaves the same. At the next Restore you type the 24 words on the Dock (D4, invariant 4 exception). The modified Dock keeps them and hands them to the PC, or writes them to the microSD card next to the snapshots.

**Cost / skill.** Software only, no physical access. Needs someone who targets this project.

**Does the design stop it?** No. The promise that the words live "in RAM only" is a promise made by firmware that anyone with USB access can replace. Roshan's position that the Dock is fully trusted holds only while its firmware is the one you built.

**Fix.**
1. Turn the USB reset interface off in the Dock app image (`PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE=0` and the 1200-baud reset off). Reflashing then needs the physical `SW_BOOT` button. Keep it on in the bring-up image only.
2. Power the Dock from a plain USB charger. Plug it into a PC only to set the clock.
3. For the highest-value case, type the 24 words on the Key (the fallback already exists in `app.cpp`, `View::kRestoreWords`), so they never touch the Dock.
4. If a later Dock board can change chips, the RP2350 has signed boot. On the RP2040 there is no real fix, only the three steps above.

### 3.5 Evil maid: the Key is opened and modified

The attacker has a few hours alone with the Key, opens the case, and closes it again.

| Variant | Steps | What they get | Stopped? |
| :--- | :--- | :--- | :--- |
| **Comms implant** | Erase the nRF52840 (`APPROTECT` recovery) and load a modified Comms image that also radios out every keystroke it is told to type. Your BLE bonds are lost, so your devices ask to pair again. | Every password you type from then on, from across the room. | **No.** Comms is untrusted by design and sees typed passwords in the clear. The one-way link (invariant 1) means the Vault cannot ask Comms what firmware it runs. |
| **Button logger** | A tiny radio MCU wired to the three button lines (`PA0`, `PA1`, `PA4`). | The PIN. Then they steal the Key. | **No** |
| **I2C tap** | Same implant on the I2C bus that the OLED and the ATECC608B share. | The bind input and output of each unlock (traffic to the ATECC608B is not encrypted) and everything the screen shows, including a new set of 24 words. | **No** |
| **Vault reflash** | At RDP 1: regress to RDP 0 (vault erased), load modified Vault firmware. The Key looks "wiped", you restore from the Dock, and the modified firmware now holds everything. | Everything. | Only by RDP 2 |

**Cost / skill.** $20–50, good soldering, hours of access, and the case must close again without marks. A targeted attack by someone near you.

**Does the design stop it?** The vault at rest stays safe in the first three variants; that is the isolation design doing its job (`AGENTS.md` invariants 1 and 2). What you use after the visit is exposed. There is no tamper evidence anywhere in the design and no secure boot on either chip ("Secure Boot" is one word in `docs/key_firmware_plan.md` §5 with no design behind it).

**Fix.**
1. Tamper evidence on the case: a seal over the screw or seam that cannot be re-made (glitter nail polish and a photo is the cheap, proven version), and glue or potting over the SWD pads, the button lines and the I2C pads on the final Key PCB.
2. RDP 2 on the Vault MCU, as in 3.1.
3. A written rule for yourself: an unexpected "wiped" Key, or all BLE devices suddenly asking to pair again, means the Key was tampered with. Do not restore onto it. Build or take a fresh one.
4. ~~Turn on the ATECC608B's encrypted I/O (IO protection key), so a bus tap learns nothing.~~ *Corrected 2026-12-22: this does not work. IO protection does not cover the HMAC command, so the answer of the chip always goes over the bus in clear ([atecc_try_limit.md](atecc_try_limit.md) sections 6 and 7). Against the tap we have only the case: seals, potting, I2C on inner layers.*

### 3.6 Evil maid: the Key is swapped for a look-alike

**Steps.** The attacker builds a second Key. The repository is public, including PCB files, firmware and printable case parts. Their copy runs firmware that shows the same `LOCKED` screen. They swap it for yours. You type your PIN into the fake, which radios it out and then shows `WRONG PIN` or "wiped". The attacker types the PIN into your real Key.

**Cost / skill.** One board order and assembly (about $100 and real effort), two moments of access.

**Does the design stop it?** No. The lock screen shows the same thing on every Key: a title, dots and `N TRIES` (`firmware/vault/src/app.cpp` line 160 on). Nothing lets you tell your Key from a copy before you type the PIN.

**Fix.**
1. Make your Key physically unique in a way that is hard to copy: the same seal as in 3.5, or a mark only you know.
2. After a correct PIN, show a short phrase you chose at setup, stored inside the vault. A fake cannot know it. This does not save that PIN, but it tells you at once that it was taken.
3. Rule for yourself: a PIN you are sure of that fails, or a Key that is suddenly "wiped", means stop and assume the PIN is known.

---

## 4. Attacks on the user

### 4.1 The 24 words

**Steps.** Find the paper, photograph it, or find the photo or note you made of it. Then get the Key, or any copy of `vault.enc` (the Dock's microSD card holds them). Decrypt on a PC.

**Cost / skill.** None.

**Does the design stop it?** No, and it cannot: the words are built to open the vault without the Key's secrets (`derive_kek_backup`, `vault_session.cpp`). What the design does well: the words are shown once on the Key's own screen and never leave it at setup, and a 3-word quiz confirms you wrote them down (`app.cpp`, `View::kSetupWords`, `kSetupQuiz`).

Three things in the design make the words more exposed than they need to be:

- **They get used often if the Dock is not at hand.** The 24 words lift a Soft Lock (D6), and Soft Lock comes after 30 days or 100 unlocks without a check-in (`dead_man.hpp`). With the Key locking itself after 2 minutes idle (D11), 100 unlocks can be a week or two. Travelling without the Dock therefore means carrying the words and typing them in hotel rooms.
- **They cannot be changed.** I found no flow that makes a new Backup Key for an existing vault; `change_pin` keeps the backup wrap as it is. If you think the paper was seen, the only cure is a new vault.
- **They are typed on the Dock by default** (D4), which is the easier device to tamper with (3.4).

**Fix.**
1. Keep the words on paper or metal only, in a place apart from the Dock and its card. Never photograph or type them into anything that is not the Key or the Dock.
2. Add "new 24 words" in Settings: make a new Backup Key, re-wrap the vault key, show and quiz the words. Old backups still open with the old words, so also delete old snapshots on the Dock.
3. Loosen the unlock-count limits so the words stay a rare emergency tool (see 5).
4. Later, if wanted: split the Backup Key into 2-of-3 shares, so one found paper is not enough.

### 4.2 Watching the PIN

**Steps.** Film or watch your thumb once. Then steal the Key.

**Cost / skill.** A phone. This is the cheapest full break of the device that needs no mistake from you other than unlocking in public.

**Does the design stop it?** No. The PIN is 8–10 presses on three fixed buttons, with long press as an extra symbol (D2). A fixed layout and a short sequence are easy to read from a video. The screen shows only stars, which is right, but the fingers are the leak. The 10-try limit does not matter once the PIN is known.

**Sound.** The switches click, so a recording gives the number of presses and which were long. It does not give which button, so by itself it only shrinks the search from 6^8 to 3^8 = 6,561, still far more than 10 tries. Sound helps a camera with a poor view; alone it is not enough. **Smudges and wear:** with three buttons that are all used for everything, there is little to learn.

**Fix.**
1. Habit: unlock inside a pocket or under a hand. The blind sequence was chosen so this is possible; say so in the user guide.
2. Optional "scramble" setting: at each unlock the screen shows which button means which symbol for this try. A video of fingers alone is then useless; the attacker needs the screen too. It costs the eyes-free unlock, so make it a setting.
3. Auto-lock is already short (2 minutes, D11), which limits the "grab it while unlocked" variant. Keep it.

### 4.3 Being talked into it

Someone posing as support asks for the 24 words, or sends "new firmware" to flash. There is no vendor and no update path, so the rule is simple and worth writing in the README: nobody ever needs the words, and firmware only comes from your own build.

### 4.4 Coercion

**Steps.** Someone with the Key forces you to unlock it.

**Does the design stop it?** No, by decision: "no duress PIN" (D2). You do have two ways to destroy the vault if you get a moment: `WIPE ALL` in Settings, or 10 wrong PINs.

**Honest view.** A duress PIN that wipes helps only if the attacker does not know the feature exists, and this design is public. A hidden second vault is a lot of work to get right. Against the far more common case, a thief who has no hold over you, the PIN, the 10-try wipe and the dead-man timer already do the job. I would leave this as it is and write the reason down.

---

## 5. The wipe rules used against you (denial of service)

None of these steal passwords. They destroy your copy, and each recovery makes you handle the 24 words, which is the real cost.

| Attack | Steps | Result | Checked in |
| :--- | :--- | :--- | :--- |
| **10 wrong PINs** | Anyone holding the Key presses buttons for about two minutes. There is no growing delay between tries. | Vault wiped. You lose everything since the last Dock backup. | `kMaxPinAttempts`, `VaultSession::unlock` |
| **Pocket presses** | Entry submits itself at the last press (D2), so random presses can burn tries. | Same | Softened by the 800 ms wake hold (`wake_hold_ok`, `target/stm32l431/main.cpp`), not removed |
| **Dead-man, by unlock count** | Just normal use away from the Dock: Soft Lock at 100 unlocks, Hard Wipe at 200. | Soft Lock needs the Dock or the 24 words. Hard Wipe is final. | `DeadManPolicy`, `dead_man.hpp` (the wipe numbers are marked `ASSUMPTION` there) |
| **Dock taken or broken** | The Dock holds `K_DOCK`. Without it no check-in is possible. | Every 100 unlocks or 30 days you must type the 24 words, until a new Dock is paired. | D6, `app.cpp` `View::kOverrideWords` |
| **Clock pushed forward** | With the case open, write a date 61 days ahead into the RV-3028 over I2C (it has no protection). | Hard Wipe at the next wake, as far as I can tell from `evaluate_dead_man`; a lost or backwards clock only Soft Locks, which is the safe direction. | `dead_man.hpp` header comment; not traced through every caller |

**Fix.**
1. Add a growing delay after the 3rd wrong PIN (for example 30 s, 1 min, 5 min, ... kept in the strike log). A wipe by a child or a bored colleague then takes hours, and it costs a real attacker nothing they could use anyway.
2. Count dead-man "unlocks" per day of use, not per unlock, or raise the limits a lot (say 500 / 1,000). 100 unlocks is too close to a normal fortnight with a 2-minute auto-lock.
3. Treat a clock jump of more than a few days forward with no check-in in between as a clock fault (Soft Lock), not as time passed.
4. Back up after every batch of changes, and say so on the screen ("12 changes not backed up").

---

## 6. What already holds up

These were checked and are worth keeping exactly as they are.

- **The strike is written before the PIN is tried** (`VaultSession::unlock`), so pulling the battery mid-guess does not give free tries.
- **The vault never crosses to the radio chip.** One-way link, Comms powered down when idle (`AGENTS.md` invariants 1 and 2). A Comms implant gets typed passwords only.
- **No update path on the Key**, no bootloader, no OTA. Nothing to hijack remotely.
- **The Vault image has almost no outside code**, and the crypto has test vectors.
- **The 24 words are made and shown on the Key itself** at setup, with a quiz.
- **A dead or rolled-back clock cannot wipe the vault**, only Soft Lock it.
- **The ATECC608B binder fails closed** (`docs/agent_handoff.md` item 1): no chip or an unlocked chip means no PIN unlock in the product image.

---

## 7. Fix list in priority order

Cheap and high value first. None of this is done; this PR adds only this document.

| # | Fix | Effort | Closes |
| :-: | :--- | :--- | :--- |
| 1 | User rules in the README: where the 24 words live, cover the PIN, what "wiped" or "pair again" out of the blue means | Small, docs | 4.1, 4.2, 3.5, 3.6 |
| 2 | Production image + `knd_flash ... lock` + boot check that refuses a vault on an unlocked chip; `DEV` mark on dev builds | Medium, firmware + script | 3.1 |
| 3 | Turn off the USB reset-to-bootloader interface in the Dock app image | Small, CMake | 3.4 |
| 4 | Growing delay after wrong PINs; rework the unlock-count dead-man limits | Small, firmware | 5 |
| 5 | Second independent build + hash compare before flashing a real Key; refuse a dirty tree; branch protection on `main` | Medium, CI + script | 3.2 |
| 6 | Tamper seal on the case; cover debug, button and I2C pads on the final Key PCB | Small, mechanical (#12) | 3.5, 3.6 |
| 7 | Mix TRNG + ATECC random + UID; TRNG self-test at start-up | Small, firmware | 3.3, 3.2 |
| 8 | ATECC608B: limited-use HMAC key, designed before the permanent lock (R2). *Coded 2026-12-22, simulated chip only; encrypted I/O can't hide the HMAC* | Medium, permanent per chip | 3.1, 3.5 |
| 9 | "New 24 words" in Settings; post-unlock personal phrase; optional scrambled PIN entry | Medium, firmware + UI | 4.1, 3.6, 4.2 |
| 10 | Buy STM32 and ATECC608B only from the JLC/LCSC library or an authorised distributor; log chip IDs per board | Small, process | 3.3 |

Decisions this raises for Roshan: RDP Level 2 on real Keys (permanent, and no bug fixes afterwards), whether the default place to type the 24 words should move back to the Key, and the new dead-man numbers.
