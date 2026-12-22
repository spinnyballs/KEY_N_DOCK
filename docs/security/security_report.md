# KEY_N_DOCK security report: all findings in one place

Written by Claude, 2026-12-12, for Roshan. This merges the four scenario reviews into one ranked list of attacks, one list of findings and one list of fixes. It is a paper review of `main` at `441a81b`. No boards exist yet, nothing was attacked for real, and no firmware was changed.

| Source review | File | PR |
| :--- | :--- | :--- |
| Dock, backups and the IR link | `docs/security/dock_backup_ir_threat_model.md` | #31 |
| Bluetooth, USB and the host | `docs/security/attack_comms_ble_usb.md` | #32 |
| Supply chain, firmware integrity and the user | `docs/security/threat_model_supply_chain_and_user.md` | #33 |
| A stolen Key in the attacker's hands | `docs/security/stolen_key_attacks.md` | #34 |

Attack ids in the last column of each table point back to the source: **D** = Dock review (attacks 1–12), **C** = Comms review (C1–C14), **S** = supply chain / user review (sections 3.1–5), **A** = stolen Key review (A1–A11).

**Status 2026-12-22.** The text below is the review as written on 2026-12-12 and describes the code of that day. Fixed since then in the later pull requests: F3, the Dock image part of F5, F7 (dead-man switch removed), most of F1, F4 and F6, and with the "leftover security fixes" pull request of 2026-12-22:

| Finding | What changed |
| :--- | :--- |
| F1 | The PIN is also asked again before PAIR DOCK. An open vault now locks on time while the Key sleeps (it wakes itself for that). |
| F4, F10 | nRF52840 release image that closes the debug port; program flash write-protected at every boot; stack canaries. |
| F8 | PIN before PAIR DOCK and before a Restore over an existing vault. Bluetooth: outside PAIR HOST only the slot's bonded host can connect, and nobody can pair. |
| F11 | Random numbers mix the STM32 TRNG, the ATECC608B and the chip ID, with a self-test at start-up. |
| New | The full wipe cut the Comms power before the Bluetooth bonds were erased; it now waits 1 s. |

F2 (try limit in the ATECC608B) is coded, but it has run on a simulated chip only. It stays open until a real spare chip has passed bring-up E4.

Still open: F9, showing where the Key is about to type and "forget host" (F8, F12), re-keying (F6), F13. None of the fixes has run on hardware yet; the checks are in [bringup_plan.md](../bringup_plan.md).

---

## 1. Executive summary

**The cryptography and the two-chip isolation hold up.** None of the four reviews found a way to read the vault through Bluetooth, USB, the Comms chip, a stolen Dock or a stolen microSD card. The one-way link, the 0 V Comms rail, the strike-before-check PIN logic, the MAC'd backup file and the removed PIN wrap in exports all did their job on paper.

**The passwords are lost through five doors, and all five are fixable or at least shrinkable:**

1. **An unlocked Key is fully open.** Anyone who picks it up within 2 minutes can pair their own phone or switch to USB with no PIN, keep it awake forever, and type out every entry. Found independently by two reviews (A1, C4).
2. **The PIN try limit is only STM32 software.** The ATECC608B will answer HMAC queries from anyone on its I2C bus with no limit, and the STM32L4's read protection has a published glitch bypass. A motivated thief can read the key block and brute-force a 3-button PIN in hours to a day (A2). The strike counter also resets to zero if its header is glitched (A3). **This has a hard deadline: the ATECC608B config must be redesigned before the first chip is locked at bring-up (E4), because the lock is permanent.** *Status 2026-12-22: the redesign is coded, but tested on a simulated chip only; see the note under F2.*
3. **The planned lock-down is not enforced.** `KND_RTT` is ON by default, the dev binder can be flashed, the flash script has no "lock" step, and the firmware never checks its own RDP level. A Key that is "used for a few days before Phase D" falls to a $5 probe (S3.1, A11).
4. **The Dock is not trustworthy for the 24 words.** It is an RP2040 with no secure boot, and the current build lets any PC it is plugged into reflash it silently over USB. A tampered Dock does nothing harmful until the 24 words are typed on it, and then it has every backup ever made (D1–D3, S3.4). Today the Dock is the default place to type them.
5. **The human side.** The 24 words on paper, a PIN filmed in public, phishing pages and host malware. The design cannot stop these, but it can make the words rarer to use, changeable, and never typed on the Dock by default.

**Recommended first moves** (all small, firmware or build only):
- Turn off the Pico SDK USB reset in the production Dock image (two compile flags).
- Ask for the PIN before pairing a host, changing the output or the PIN, and add a hard session cap.
- Make the strike log fail closed.
- Add a release build that forces RTT off, refuses the dev binder and refuses to hold a vault on an unlocked chip.
- Make "type the 24 words on the Key" the default for Restore.
- Decide the ATECC608B try-limit design before bring-up E4.

---

## 2. All attacks, ranked

Ranked by realism times impact for this project as it is today. Duplicates across the four reviews are merged into one row.

- **Realism:** Very high / High / Medium / Low / Lab only.
- **Cost:** the attacker's cost in money and skill.
- **Impact:** *Whole vault + history* means every password and every past backup; *Whole vault* means today's passwords; *Typed* means only passwords typed while the attack is live.
- **Status today:** **Open** = nothing stops it; **Partly** = limited; **Stopped** = the design defeats it; **Out of reach** = no device can stop it.

| # | Attack | Realism | Cost | Impact | Status today | Source |
| :-: | :--- | :--- | :--- | :--- | :--- | :--- |
| 1 | Unlocked Key picked up: pair own phone or switch to USB with no PIN, keep it awake, type out every entry | High | Free, no skill | Whole vault | **Open** | A1, C4 |
| 2 | 24 words found or photographed (paper, phone, cloud) | High | Free | Whole vault + history | **Out of reach** (can be made rarer and changeable) | S4.1 |
| 3 | PIN filmed or watched, Key stolen later | Medium-high | A phone | Whole vault | **Open** | S4.2 |
| 4 | Phishing page: the Key types the real password into a fake site | Very high | Free kits | One account per event | **Out of reach** for a keyboard | C1 |
| 5 | Malware on the host records what the Key types | Very high | Commodity | Typed, on that host | **Partly** (vault never on host) | C2 |
| 6 | Real Key built with dev settings left on (RDP 0/1, RTT on, dev binder, ATECC unlocked), then read with a probe | Medium (process slip) | $5 probe, 1 minute | Whole vault | **Open** (planned, not enforced) | S3.1, A11, A2(a) |
| 7 | Dock reflashed by a PC over USB (no button) or by an evil maid (BOOTSEL/SWD), then captures the 24 words at the next Dock-typed Restore | Medium | Free (malware) or 1 minute alone | Whole vault + history | **Open** | D1, D2, D3, S3.4 |
| 8 | STM32 read-out (RDP 1 RAM read, RDP 2 glitch CVE-2020-27212, or a read-out service), then PIN brute-forced through the ATECC608B as an open oracle | Medium (motivated thief) | $10 to $3k, days | Whole vault | **Open** | A2, S3.1 |
| 9 | Password typed into the wrong window or the wrong BLE host | High | None | One password | **Open** | C3 |
| 10 | Strike counter reset by glitching the header check (fails open to zero) | Medium | Glitch gear, weeks | Whole vault (via PIN) | **Open** | A3 |
| 11 | Evil maid inside the Key: button logger, I2C tap, `VAULT_TX` tap, Comms implant, or Vault reflash at RDP 1 | Medium (targeted) | $20–50, soldering, hours alone | PIN or typed; everything at RDP 1 | **Open** | A5, S3.5 |
| 12 | Denial of service: 10 wrong PINs with no delay, pocket presses, dead-man unlock-count limits | High | 2 minutes with the Key, or just time | Vault wiped; forces 24-word use | **Open** by design | S5, D §5 |
| 13 | USB keylogger in a cable, hub or kiosk PC | Medium | $20–150 | Typed over that path | **Partly** (only in USB mode) | C5 |
| 14 | Thief with Key + PIN re-pairs it to their own $4 Pico Dock, defeating the dead-man switch | Medium | $4 Pico, the PIN | Dead-man off (already has passwords) | **Open** | D4, D11 |
| 15 | Clock walked forward (silent USB slews, or RV-3028 written over I2C) | Medium | PC on the Dock's USB, or case open | Lock-out, wipe later, wrong TOTP | **Partly** | D7, S5 |
| 16 | Key swapped for a look-alike that harvests the PIN | Low-medium (targeted) | ~$100, two visits | PIN, then whole vault | **Open** | S3.6 |
| 17 | BLE bond keys copied from a paired host, then sessions decrypted or host impersonated | Medium (targeted) | Admin on host once, $50–500 sniffer | Typed to that slot | **Open** | C6 |
| 18 | IR light watched during a Dock-typed Restore (Backup Key sent as plain light) or pairing (`K_DOCK`) | Low-medium | Photodiode + $10 analyzer in the cradle | Whole vault + history if a Restore is seen | **Partly** | D5 |
| 19 | Two Keys share one vault: a lost Key cannot be revoked; every second-Key sync needs the 24 words | Design gap | n/a | Raises exposure of 2, 7, 18 | **Open** | D10 |
| 20 | Malicious build: laptop, toolchain, unpinned SDK, repo or AI-agent instruction changes the image | Low (higher if users come) | Targeted malware | Whole vault | **Open** (no check exists) | S3.2 |
| 21 | BLE stack exploit while the Key advertises (advertising is open to everyone, pairing allowed outside PAIR, no flash write protection) | Low (targeted) | High skill | Typed, persistent keylogger, host takeover | **Partly** | C7, C11, C14 |
| 22 | USB stack exploit from a malicious host during enumeration | Low (targeted) | High skill | Typed | **Partly** | C8 |
| 23 | Counterfeit or remarked STM32 / ATECC608B from a marketplace seller | Low-medium (untargeted) | None for the seller | Weaker RDP, RNG or SE | **Partly** (ID checks) | S3.3 |
| 24 | "Evil Restore": rogue Dock restores its own vault onto a locked Key (no PIN asked) | Low | Rogue Dock + Key in hand | Vault destroyed or swapped | **Partly** (confirm prompt) | D9 |
| 25 | IR injection into the always-on Dock receiver: junk backups, fake pairing prompts | Low-medium | IR LED + MCU at cradle | Nuisance, Restore menu filled | **Partly** | D8, D12 |
| 26 | Coercion ("unlock it") | Low | None | Whole vault | **Open** by decision (no duress PIN) | S4.4 |
| 27 | Plain PIN guessing on the buttons (patterns, length hint on lock screen) | Low | None | Whole vault if PIN is a pattern | **Stopped** for a random PIN | A4 |
| 28 | RAM contents of a locked or soft-locked Key (key block stays in RAM; soft lock keeps vault key) | Low | Probe, freezer spray | Feeds attack 8 | **Mostly stopped** | A6 |
| 29 | Side channels (power, EM, shared supply, "screaming channels") | Lab only | Scope, research skill | Unknown | **Not shown** | A7, C13 |
| 30 | Comms chip taken over and used to reach into the Vault | Low | Glitch gear (CVE-2020-27211) | Bond keys only | **Stopped** by hardware | A8, C12 |
| 31 | ATECC608B secret pulled out with laser fault injection | Lab only | ~$200k rig | Whole vault | **Stopped** in practice | A9 |
| 32 | Stolen Dock and/or microSD at rest | High | Theft | None (metadata only) | **Stopped** | D6 |
| 33 | BLE pairing MITM, downgrade, radio sniffing | Low | Sniffer | Length and timing only | **Stopped** | C9, C10 |
| 34 | Targeted tampering at the PCB fab | Lab only (state level) | Very high | Whole vault | Not worth defending | S3.3 |
| 35 | Social engineering ("support" asks for the 24 words or sends firmware) | Low | Free | Whole vault | Rule for the README | S4.3 |

---

## 3. Findings, de-duplicated

Each finding groups the attacks above that share one cause. Overlaps between reviews are noted.

### F1. An unlocked Key has no second line of defence (attacks 1, 3)
- Auto-lock is idle-only (`app.cpp:1554-1556`); every press restarts the 2-minute timer, so a session never ends.
- Changing the output, pairing a new BLE host and setting a new PIN need no PIN (`app.cpp:379-409`, `848-872`).
- No cap on how many entries can be typed per unlock. The screen goes dark after 30 s, so an unlocked Key looks off.
- *Found by:* stolen-Key review (A1) and Comms review (C4), with the same fix.

### F2. The ATECC608B is an open oracle; the try limit lives only in STM32 flash (attacks 8, 10, 11)
- `AteccBinder::bind` is a bare HMAC on slot 2 with no authorisation and no counter. Decision D5 keeps the retry limit in STM32 software.
- STM32L4 RDP 2 has a public downgrade (CVE-2020-27212). At RDP 1 a debugger reads SRAM, where the key block sits at all times.
- I2C to the ATECC608B is unencrypted, so a bus tap also sees each unlock's bind input and output.
- PIN space: 3 symbols × 10 presses = 59,049 (under an hour at the chip's speed); 6 × 8 = 1.68 M (about a day); 6 × 10 = 60 M (weeks).
- *Found by:* stolen-Key review (A2) and supply-chain review (S3.1 fix 4, S3.5 I2C tap).
- **Deadline:** the ATECC608B config zone is permanent once locked. The fix must be designed before bring-up E4 locks the first chip.
- **Status 2026-12-22:** the chip now counts the PIN tries itself: 10 tries, and only the right PIN or the 24 words give new ones. This is coded and tested on a simulated chip, not on a real one. No chip is locked yet; a spare chip goes first (bring-up E4). The I2C bus is still not encrypted. Design and limits: [atecc_try_limit.md](atecc_try_limit.md).

### F3. The strike log fails open (attack 10)
- `StrikeLog::load()` formats to zero strikes when no valid header is found (`strike_log.cpp:40-45`). One glitch on the compare gives 9 more tries.
- The ECC-fault handler plan ("treat torn record as invalid") could under-count. `wipe()` erases the strike log even when the vault erase failed. A Key at the limit only wipes at the next PIN entry, not at boot.

### F4. The production lock-down is planned but nothing enforces it (attacks 6, 8, 11)
- `KND_RTT` defaults to ON (`firmware/vault/CMakeLists.txt:54`) and `knd_build.ps1` never turns it off.
- `KND_INSECURE_DEV_BINDER` replaces the secure element with a serial-number-derived key; nothing stops it from being flashed on a real Key.
- `knd_flash.ps1` has no step that sets or checks RDP, `nSWBOOT0`/`nBOOT0`, write protection or `APPROTECT`. No `CONFIG_NRF_APPROTECT_LOCK` in `firmware/comms/zephyr/`.
- The firmware never reads its own option bytes, so it will provision a vault on an RDP 0 chip. `main.cpp:148` ignores `session.begin()`'s result.
- The docs disagree: "RDP Level 1 (Level 2 later)" vs "RDP L1/L2".
- `BOOT0` is a pull-down only, so one probe starts the ROM bootloader unless the option bits ignore the pin.
- *Found by:* stolen-Key review (A11) and supply-chain review (S3.1), with the same fix.

### F5. The Dock's firmware can be replaced, so "fully trusted" fails at the 24 words (attacks 7, 18)
- `pico_enable_stdio_usb` turns on the SDK's 1200-baud and vendor-interface reset to BOOTSEL by default (checked in pico-sdk 2.3.1, `usb_reset_config.h`). Any PC can reboot the Dock into the bootloader, read the whole flash and write a new image. No button, nothing on the OLED.
- The RP2040 has no secure boot, no read protection and no SWD lock, so a minute with the Dock does the same.
- A tampered Dock gains nothing from backups and check-ins. It gains everything the first time the 24 words are typed on it, and `OK=HERE` (type on the Dock) is the first option offered.
- The `IR <name> <value>` tuning commands are also live in the production image.
- *Found by:* Dock review (D1–D3) and supply-chain review (S3.4), with the same compile flags as the fix. Both flag names work: `PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=0` / `PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=0` (SDK 2.3.1), or the older `PICO_STDIO_USB_ENABLE_RESET_VIA_*` names it still accepts.

### F6. The 24 words are exposed more often than they need to be, and can never change (attacks 2, 7, 18, 19)
- They are needed to lift a Soft Lock (30 days or 100 unlocks without the Dock), after every wipe (10 wrong PINs, 200 unlocks or 60 days), for every second-Key sync, and they are typed on the Dock by default.
- During a Dock-typed Restore they cross the IR beam as plain light (`IR_RESTORE_KEY`), and the honest Dock firmware also derives the vault key in RAM for a moment to check the words. Invariant 4's wording does not mention the second point.
- There is no "new 24 words" / re-key flow, so one leak is permanent and covers every snapshot on the card, including deleted entries.
- *Found by:* Dock review (D3, D5, D10, §5) and supply-chain review (S4.1).

### F7. The dead-man timer protects little and costs a lot (attacks 12, 14, 15)
- It does not stop a thief with the PIN (they read everything in one session and can re-pair to their own Dock). It does not stop a thief without the PIN (the 10-try wipe and the SE do that). It is only evaluated after a correct PIN, and pulling the AAA sends a lost clock to Soft Lock, never to wipe.
- What it reliably does: wipe the owner's own Key after a long trip, forcing a Restore, which is the one moment the 24 words are exposed.
- The clock can be walked: unlimited silent 10-minute slews over USB, and the Key accepts any future time and keeps it as a floor it cannot go back from. Writing the RV-3028 over I2C with the case open may trigger a Hard Wipe.
- 100 unlocks with a 2-minute auto-lock can be a normal fortnight.
- *Found by:* Dock review (D7, §5), stolen-Key review (A10) and supply-chain review (S5).

### F8. Several state changes are not authenticated (attacks 14, 21, 24, 25)
- `PAIR DOCK` on an already-paired Key asks nothing; any magnet closes the Hall interlock.
- Restore from the lock screen needs no PIN, and the Key uses a Backup Key sent by the Dock without the user typing anything.
- BLE in normal typing mode advertises to everyone (`ble_hid.c:137`), though `protocols.md` §2.2 says directed/bonded, and accepts pairing outside the pairing screen (a one-in-a-million guess per try).
- No "forget host" per BLE slot; bonds live until re-paired or wiped.
- `IR_HELLO_BACKUP` carries no authentication, so the Dock stores any backup that arrives.

### F9. No tamper evidence on Key or Dock (attacks 7, 11, 16)
- Potting is "optional", the case can be opened and closed without marks, and the lock screen looks the same on every Key, so a swap or a planted logger cannot be noticed.
- Button lines (`PA0`/`PA1`/`PA4`), `VAULT_TX` (`PA9`, typed passwords as plain HID codes) and the I2C bus are reachable once the case is open.
- *Found by:* stolen-Key review (A5) and supply-chain review (S3.5, S3.6).

### F10. A taken-over Comms chip can persist (attacks 21, 22)
- No flash write protection (`fprotect`) and no secure boot on the nRF52840, so an exploit can write itself to flash and survive the power-off.
- Both USB and BLE stacks start every time, even when only one is used. `CONFIG_BT_DIS` adds pre-pairing code.
- Older nRF52840 revisions have a glitchable debug lock (CVE-2020-27211); the module revision is unchecked.

### F11. Build and supply chain have no integrity checks (attacks 20, 23)
- Only the Arm GCC download is hash-checked. The Pico SDK fetch is not pinned. Scripts run with `-ExecutionPolicy Bypass` from a folder two AI agents write to. `main` has no branch protection. `knd_flash.ps1` flashes a dirty tree.
- The vault key and the 24 words come from one random source (STM32 TRNG), with no start-up self-test.
- Helpful fact: the Vault image has almost no third-party code, so the trusted base to review is small (`firmware/vault/`, `firmware/shared/`).

### F12. User-side exposure the device cannot close (attacks 2, 3, 4, 5, 9, 13, 26, 35)
- A keyboard cannot tell a phishing page from a real one, and the Vault cannot see where keys land.
- The 3-button blind PIN is easy to film. Sound gives press count and long presses, not which button.
- The entry screen types at once to one global output, with Enter optionally appended.
- These need user-guide rules and small UI changes (show the target), not crypto.

### F13. Metadata leaks (attacks 32, 33)
- `vault.enc` shows how many entries exist (unused slots are `0xFF`) and which changed between snapshots; `protocols.md` §3.3 says it "reveals nothing", which is only true of its size.
- BLE packet count shows typed length; the advert says "HID keyboard".
- The lock screen shows the PIN length and symbol set.

### What holds up (checked across all four reviews)
- Unlock is cryptographic: glitching the `if (!ok)` yields a zero key that decrypts nothing.
- Strike written and read back before the PIN is tested; cutting power mid-try gives nothing.
- No path from Comms back to the Vault; Comms is at 0 V when idle and invisible to scanners.
- BLE typing only at LESC Level 4 with a fresh, single-use passkey; legacy pairing compiled out.
- Backup file fully MAC'd, KDF fields bound into the AAD, PIN wrap removed from exports, staged Restore committed only after the MAC check.
- `K_DOCK` sealed under the vault key on the Key; check-ins use fresh 128-bit nonces and constant-time compares.
- No update path on the Key; the 24 words are made and shown on the Key with a quiz.
- A stolen Dock or microSD gives no passwords.

---

## 4. Fix list, prioritised

### 4.1 Fixes with a deadline

These become impossible or much more expensive after a fixed point.

| Fix | Closes | Deadline | Why it is fixed in time |
| :--- | :--- | :--- | :--- |
| **ATECC608B try limit in the chip:** limited-use bind key on Counter 0 with a counter-match value moved forward only after a good unlock; `CheckMac` authorisation; IO protection key (encrypted I2C); several SE HMAC rounds per try. Reopen D5. Test on the spare chip. *Status 2026-12-22: the limit on Counter 0 is coded, on a simulated chip only, and a refill needs a `CheckMac` proof of the owner key. Not built: encrypted I2C (IO protection does not cover the HMAC answer) and several rounds per try.* | F2, F3, F9 (bus tap) | **Before bring-up E4 locks the first ATECC608B config zone** | The config zone is permanent per chip |
| **RDP level and release image:** `KND_RELEASE` build (RTT off, dev binder refused at compile time), boot check of RDP, `nSWBOOT0`/`nBOOT0`, write protection on pages 0–59 and BOR; `NOT LOCKED` / `DEV` on screen; `knd_flash.ps1 key lock` and `comms lock` with read-back; `CONFIG_NRF_APPROTECT_LOCK=y` | F4, F10 | **Before any Key holds real passwords** | After RDP 2 there are no firmware updates, so the image must be right first |
| **Final Key PCB (#12):** potting dam standard; buttons, `VAULT_TX` and I2C on inner layers; SWD and `BOOT0` pads covered; ferrite + capacitor on the nRF52840 supply | F9, side channels | **Before the final Key PCB is ordered** (draft in progress now) | Copper cannot change after fab |
| **Final Dock chip (#13):** RP2350 (signed boot, OTP keys) instead of RP2040; no SWD pads; BOOTSEL inside the case; tamper seal | F5 | **Before the final Dock PCB** | Only hardware closes the RP2040 reflash |
| **IR protocol while the layout is still V0:** one-time X25519 exchange wrapping `IR_RESTORE_KEY` and `IR_PAIR_OFFER`; Key id + `HMAC(K_DOCK, sha256 ‖ gen)` in `IR_HELLO_BACKUP`; Key id in check-in | F6, F8 | **Before the IR message layout is frozen** (Dock firmware / bring-up) | A frame-format change later breaks paired devices |
| **Buy STM32 and ATECC608B only via JLC/LCSC or an authorised distributor;** log `DEV_ID`, `REV_ID`, UID, ATECC revision and serial, nRF `INFO.PART` per board | F11 | **Before ordering spare ATECC608B chips** (board order, ~7 days before the China window) | A marketplace part may already be counterfeit |
| **Bring-up checks:** IR light-leak test in calibration (#7); `COMMS_3V3` at 0.00 V and Key invisible when idle; pairing code dropped after a failed try; unbonded phone gets no HID data; reconnect time (to shorten the 8 s hold) | F5, F8, F10 | **At Rev A bring-up** | Needs the boards; cheap to add to the day-one list |

### 4.2 Fixes with no deadline, in recommended order

| # | Fix | Closes | Size | Source |
| :-: | :--- | :--- | :--- | :--- |
| 1 | Dock production image: USB reset to BOOTSEL off (two compile flags); `IR` tuning commands removed. Keep both in `knd_dock_bringup` | F5 | Minutes | D fix 1, S fix 3 |
| 2 | PIN again before: pairing a host, changing output, new PIN (ask old PIN), Backup. Hard session cap (suggest 10 min). Cap on entries typed per unlock (suggest 5) | F1 | Small | A fix 1, C F1 |
| 3 | Strike log fails closed (no header on a provisioned Key = limit reached); double read + inverted magic; ECC fault counts as a strike; erase strike log only after vault erase is verified; wipe at boot when at the limit | F3 | Small | A fix 2 |
| 4 | Restore: "type the 24 words on the Key" is the default; Dock entry is an opt-in with a `picotool verify` step in the instructions. Reword invariant 4 to also cover the vault key in Dock RAM | F5, F6 | Small | D fix 2, S fix 3.4.3 |
| 5 | BLE: accept list with only the slot's bonded host in normal mode; refuse pairing unless `PAIR` is pending; `fprotect` code pages; stack canaries; start only the stack in use; drop `CONFIG_BT_DIS` | F8, F10 | Small (needs boards to test) | C F2, F3 |
| 6 | Growing delay after the 3rd wrong PIN (30 s, 1 min, 5 min… kept in the strike log); reject patterned PINs at setup; hide PIN length and symbol hint on the lock screen | F7, F12, F13 | Small | S fix 4, A fix 5 |
| 7 | `PAIR DOCK` over an existing pairing needs a check-in with the current Dock or the 24 words; Restore over an existing vault needs the PIN; show `KEY FROM DOCK` when the Backup Key came over IR | F8 | Small | D fixes 3, 8 |
| 8 | Clock: budget silent slews on the Dock (e.g. 10 min per day); Key asks before a forward jump of more than ~35 days; 24-word override also resets the time floor; a big forward jump with no check-in = clock fault (Soft Lock), not time passed | F7 | Small | D fix 4, S fix 5.3 |
| 9 | Show the typing target (`TYPE > BLE2`, slot names); Enter off by default; "Forget host" per slot | F12, F8 | Small–medium | C F4, F5 |
| 10 | Key block read from flash only inside `unlock()`; Soft Lock drops the vault key; host test that scans RAM after lock | F2, F4 | Small | A fix 6 |
| 11 | Mix STM32 TRNG + ATECC `Random` + UID through SHA-256 for the vault key and the 24 words; TRNG self-test at start-up | F11 | Small | S fix 7 |
| 12 | "New 24 words" (re-key) in Settings; word-free sync between two Keys that already share the vault key | F6 | Medium | D fix 6, S fix 9 |
| 13 | Second independent build with hash compare before flashing a real Key; `knd_flash` refuses a dirty tree; pin all tools, the Pico SDK and NCS by hash or commit; branch protection on `main`; flash real Keys from tags only | F11 | Medium | S fix 5 |
| 14 | User guide: where the 24 words live, cover the PIN, BLE on unknown machines, re-pair after a host is repaired or sold, "wiped" or "pair again" out of the blue means tampering, nobody ever needs the words | F12, F9 | Small, docs | S fix 1, C F9 |
| 15 | Post-unlock personal phrase (detects a swapped Key); optional scrambled PIN entry | F9, F12 | Medium | S fix 9 |
| 16 | Random-fill unused slots on export; snapshot retention on the Dock; fixed-length typing bursts; plain BLE name; fix the "reveals nothing" sentence | F13 | Small | D fix 10, C F7 |

---

## 5. Open decisions for Roshan

Each has a recommendation. None had been decided on 2026-12-12.

| # | Decision | Options | Recommendation | Deadline |
| :-: | :--- | :--- | :--- | :--- |
| 1 | **Reopen D5: secure element enforces the PIN try limit** | Keep STM32 strike log as the only limit / ATECC608B counter-limited, authorised, encrypted bind | Reopen it. It is the only fix that changes attack 8 from "a day" to "not practical". *Decided 2026-12-13: reopened* | Before bring-up E4 |
| 2 | **RDP Level 2 on real Keys** | Level 1 (can regress, RAM readable) / Level 2 (permanent, no firmware updates ever) | Level 2, with the boot check, on any Key that holds real passwords. Accept that a bug fix means a new Key plus a Restore | Before first real use |
| 3 | **Where the 24 words are typed in a Restore** | Dock by default (today) / Key by default, Dock opt-in / Key only | Key by default, Dock as opt-in after `picotool verify` | Before Restore UI is final |
| 4 | **PIN retry delay and PIN length** | No delay (today) / growing delay after the 3rd wrong try; keep 3-symbol option / require 6 symbols or 10 presses | Add the delay; make 6 symbols × 10 presses the default and drop 3-symbol PINs | Any time (changes D2) |
| 5 | **Dead-man rules** | Keep 30/60 days and 100/200 unlocks / raise counts (e.g. 500/1,000) or count per day / drop the time-based Hard Wipe and keep Soft Lock | Drop the time-based Hard Wipe, raise the unlock counts, keep Soft Lock | Any time |
| 6 | **Auto-lock** | 2 min idle (today) / lock when the display turns off / 60 s; plus a hard session cap | Keep 2 min idle, add a 10-minute hard cap and the PIN re-ask from fix 2 | Any time |
| 7 | **Final Dock chip** | RP2040 / RP2350 with signed boot | RP2350 | Before final Dock PCB (#13) |
| 8 | **Two Keys on one vault** | Keep as is / add word-free sync + re-key / one Key per vault | Keep two Keys but add word-free sync and re-key | Before second-Key flow is used |
| 9 | **Duress PIN** | Keep "none" (D2) / add | Keep none and write the reason down (a public design makes it weak) | None |
| 10 | **Which fixes first** | See §4 | §4.1 deadline items first (ATECC design, release image), then §4.2 items 1–4 in one small firmware PR | Now |

---

## 6. Scope and method

- Four independent paper reviews, each against `main` at `441a81b`, each citing file and line. This report merges them; it adds one check of its own (the Pico SDK 2.3.1 reset flags, see F5).
- Costs, times and attacker skill are estimates. Published chip attacks are cited in the source reviews (CVE-2020-27211, CVE-2020-27212, Ledger Donjon ATECC laser work, Schink et al. 2021).
- Assumed throughout: the plan is followed (final PCB, RDP and `APPROTECT` set, ATECC608B locked), except where a finding is that the plan is not enforced.
- Not covered: the personal site, Antigravity's own tooling, and anything that only exists after Rev A bring-up.
