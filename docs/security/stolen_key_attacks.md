# Threat review: a stolen Key in the attacker's hands (no Dock)

Written by Claude, 2026-12-12, at Roshan's request. Paper review of the design and code on `main` at `441a81b`. Nothing was attacked for real, and no firmware was changed.

**Scope.** The attacker has a lost or stolen Key, unlimited time, and no Dock, no 24 words and no PIN. Wireless and host attacks, the Dock / backup / IR protocol, and supply-chain / human attacks are covered in separate reviews. Where an attack touches those, it is only pointed at here.

**Assumption.** Everything is built as planned: final Key PCB, `RDP` and `APPROTECT` set, ATECC608B configured and locked per D5.

**How sure this is.** Code and doc findings cite file and line and were read directly. Attacker cost, time and skill are estimates. Statements about published chip attacks link to their source; where I am going from memory, it says so.

---

## 1. Short answer

There are two realistic ways to get the passwords from a stolen Key, and a third that is cheap to close:

1. **Grab it while it is unlocked.** No tools. Nothing stops the thief from keeping it awake and typing out every password into their own laptop (A1).
2. **Read the STM32, then guess the PIN against the ATECC608B.** The STM32L4 read protection has a published bypass, the key block sits in RAM, and the secure element answers anyone on the I2C bus with no limit on tries. A 6^8 PIN falls in about a day, a 3^10 PIN in under an hour (A2). This is the main structural weakness: the only thing that limits PIN tries is STM32 software. *Status 2026-12-22: fix 1 of A2 is coded, tested on a simulated chip only; see A2.*
3. **Reset the strike counter with a glitch.** The strike log starts again from zero if it cannot find its header (A3). One-line class of fix.

Everything else (decapping, lasers, side channels, attacking through Comms) costs far more than these or does not reach the vault.

The crypto itself holds up. See §4 for what the design already gets right.

---

## 2. Ranked attacks

| # | Attack | Attacker needs | Stopped today? | Realism |
| :--- | :--- | :--- | :--- | :--- |
| A1 | Snatch while unlocked, keep awake, type everything out | Nothing | **No** | High |
| A2 | STM32 read-out + ATECC608B used as a guessing oracle | ~$500–3k of glitch gear, or a chip-unlock service; days | **No** | High for a motivated thief |
| A3 | Strike counter reset by fault injection | Same glitch gear, weeks of automation | **No** (fails open) | Medium |
| A4 | Plain PIN guessing on the buttons | Nothing | Yes, 9 tries, with caveats | Low, unless the PIN is a pattern |
| A5 | Tamper and return (button / bus tap), then steal | Soldering iron, two visits | **No** | Medium (overlaps the human review) |
| A6 | RAM contents (remanence, debug read) | Debug probe; freezer spray | Mostly | Low for a locked Key |
| A7 | Side channels (power / EM) | Scope, probe | Mostly | Low |
| A8 | Attack through the Comms chip | Glitch gear | Yes for the vault | Low for passwords |
| A9 | Extract the ATECC608B secret (laser) | $100k+ lab | Yes in practice | Very low |
| A10 | Wait out or abuse the hard-wipe timer | Nothing | Not a defence here | n/a |
| A11 | Wrong build shipped (dev binder, RTT) | Debug probe | **Not guarded** | Process risk |

### A1. Snatched while unlocked

**Steps.** Take the Key out of the owner's hand or off the desk within 2 minutes of an unlock. Press any button once a minute. Open Settings, switch the output to USB, plug into the thief's laptop, and inject every entry one by one. Or pair a new Bluetooth host from Settings and do the same.

**Cost / skill.** None.

**Does the design stop it?** No.
- Auto-lock is idle-based only: `idle >= kAutoLockMs` in `firmware/vault/src/app.cpp:1554-1556`, and every button press resets `last_input_ms_` (`app.cpp:346`). There is no cap on how long a session can last.
- Changing the output to USB and starting a new BLE pairing need no PIN (`app.cpp:848-872`).
- There is no limit on how many entries can be injected per unlock.

**Fix.**
1. Hard session cap: lock after N minutes (suggest 10) no matter what the buttons do.
2. Ask for the PIN again before: changing the output, pairing a new host, PIN change, Backup, and "Wipe all" is fine without.
3. Cap injections per unlock (for example 5 different entries), then ask for the PIN again.
4. Optional: lock at once when USB VBUS appears or disappears while unlocked (`PA5` already senses it).

### A2. Read the STM32, then brute-force the PIN through the secure element

This is the important one. The key schedule is (`vault_session.hpp:5-16`):

```
stretched = PBKDF2(PIN, salt, 16384)
bound     = ATECC608B.HMAC(slot 2, stretched)
KEK_pin   = HMAC(bound, label || stretched)      -> opens pin_wrap -> vault key
```

The salt and `pin_wrap` are in STM32 flash, and the firmware copies them into RAM at boot (`VaultStore::load()`, used as `store_.header().keys` in `vault_session.cpp:122`). The ATECC608B secret never leaves the chip, which is meant to make a dump useless. But the chip will run that HMAC for **anyone** who talks to it on I2C, as often as they like: `AteccBinder::bind` is a bare `SHA/HMAC` call with no authorisation and no counter (`firmware/vault/target/stm32l431/devices.cpp:22-28`, `firmware/shared/src/atecc608.cpp:121`), and D5 keeps the retry limit in STM32 flash only (`docs/key_firmware_plan.md:131`).

**Steps.**
1. Get the key block (48 B of salt + iterations + `pin_wrap`). Three routes, cheapest first:
   - **(a) If the unit ships at RDP Level 1** (the plan says "RDP Level 1 (Level 2 later)", `docs/key_firmware_plan.md:117`; `hardware_architecture.md:123` says "RDP L1/L2"): solder to `PA13`/`PA14` on the LQFP-48 (0.5 mm pitch, reachable even with the SWD tab snapped off), let the Key boot, hot-attach a debugger, read SRAM. Level 1 allows RAM reads by design. No glitch needed.
   - **(b) At RDP Level 2:** downgrade to Level 1 with a fault during boot, then as (a). This is published for the STM32L4 family as [CVE-2020-27212](https://db.gcve.eu/vuln/CVE-2020-27212) (from [Schink et al., "Security and Trust in Open Source Security Tokens"](https://eprint.iacr.org/2021/640), who call the effort "moderate"). The L431 is in that family; I have not found a statement that newer L4 silicon fixes it.
   - **(c) Chip read-out service:** shops that decap and read STM32 flash exist (from memory, a few hundred to a few thousand dollars; not checked for the L431 specifically). Gives the whole flash.
2. Cut or lift the I2C lines (or just hold the STM32 in reset) and wire a laptop to `U12`.
3. For each PIN guess: PBKDF2 on the laptop (microseconds), one HMAC query to the ATECC608B, test `pin_wrap`. My estimate is 20–50 guesses per second, limited by the chip.
4. Type the recovered PIN into the Key. It unlocks on the first try, and A1 follows.

**Time.** 6 symbols × 8 presses = 1.68 M PINs: about 10–24 hours worst case. 3 symbols × 10 presses = 59,049 PINs: under an hour. 6 symbols × 10 presses = 60 M: 2–5 weeks.

**Cost / skill.** Route (a): a $10 debug probe and fine soldering. Route (b): a few hundred dollars of glitch hardware (ChipWhisperer-class or a home-made EM pulser) and embedded-security experience. Days to weeks of work the first time.

**Does the design stop it?** No. The comment in `strike_log.cpp:42-43` and `vault_session.hpp:33-34` both lean on RDP Level 2 and "the ATECC608B binding" as the barrier. RDP Level 2 has a public bypass, and the binding has no attempt limit of its own.

**Fix (in order of value).**
1. **Let the secure element count the tries.** The ATECC608 has a monotonic counter and a "limited use" key option tied to a counter-match value (this is how, as far as I remember, Coldcard Mk3 enforces its PIN limit; check the datasheet and try it on the spare chip in bring-up E4). Shape: the bind key is limited-use on Counter 0; each bind bumps the counter; the match value is moved forward only by an encrypted write that needs a key derived from the correctly unwrapped vault key. After N wrong tries in a row the chip itself refuses, no matter what the STM32 or an attacker on the bus does.
2. **Authorise and encrypt the SE traffic.** Give slot 2 a `CheckMac` gate with a pairing secret kept in STM32 flash, and turn on the IO protection key so `stretched` and `bound` never cross the bus in clear. This stops the "wire a laptop to U12" step unless the attacker has the full flash (route c), and it also closes the bus tap in A5.
3. **Stretch through the chip.** Chain several SE HMAC rounds per try (for example 32 rounds ≈ 1 s). Guessing gets 32× slower for free: 1.68 M PINs goes from a day to a month.
4. **Ship at RDP Level 2 only**, never Level 1, and have the firmware check it at boot (A11). Level 2 does not stop route (b) or (c) but removes (a).
5. **Raise the PIN floor.** Make 6 symbols × 10 presses the default (60 M) and drop the 3-symbol option, or require 10 presses for both.
6. Keep the key block out of RAM while locked (read it from flash only inside `unlock()`), so a Level 1 RAM dump holds nothing useful. Cheap, and it forces the attacker onto route (c).

Fix 1 is the one that changes the picture; 2–6 raise the cost.

**Status 2026-12-22.** Fix 1 is coded: the ATECC608B counts the tries itself and stops after 10. It has run on a simulated chip only, never on a real one, and no chip is locked yet. The shape differs from the text above in some points, see [atecc_try_limit.md](atecc_try_limit.md). The bus is still not encrypted (fix 2).

### A3. Reset the strike counter

**Steps.** `StrikeLog::load()` scans two pages for a header with the right magic. If it finds none, it formats the log and starts from zero strikes (`firmware/vault/src/strike_log.cpp:40-45`). An attacker who makes both header checks fail once at boot (a voltage or EM glitch on the two compares in the loop at `strike_log.cpp:31-39`, or on the flash read) gets a fresh counter and 9 more tries. Repeat.

Related routes to the same result:
- **Marginal write.** Cut power part-way through programming a strike so the cell reads as written during the read-back (`strike_log.cpp:16-18`) but reads as blank at the next boot under a different supply voltage. Known technique, fiddly.
- **ECC fault handler.** A torn double-word can raise a flash ECC NMI on read. The planned handler "treats the torn record as invalid" (`docs/key_firmware_plan.md:110`). If "invalid" ends up meaning "skip" for a strike entry or "no header" for a page, it resets or under-counts.
- **Wipe order.** `VaultSession::wipe()` erases the strike log even when the vault erase reported failure (`vault_session.cpp:217-222`).

**Cost / skill.** Same gear as A2(b). The buttons must be driven by wires for automation. At ~2 s per try and a perfect glitch, 1.68 M PINs is about 40 days; 59 k PINs is about a day and a half. A2 is faster, so a real attacker would pick A2, but this one needs no access to the ATECC608B.

**Does the design stop it?** No. The comment at `strike_log.cpp:42-43` assumes forging the state needs flash write access; a read fault does it too.

**Fix.**
1. Fail closed: if the vault is provisioned and the strike log has no valid header, treat it as "limit reached" (wipe), not as zero. A truly fresh device has no vault, so nothing is lost.
2. Read the header twice and compare, and add a second, inverted copy of the magic.
3. In the ECC NMI handler, a bad word in pages 60–61 counts as a strike, and a bad header counts as "limit reached".
4. Erase the strike log only after the vault header erase is verified blank.
5. Wipe at boot when the count is already at the limit, instead of waiting for the next PIN entry (`vault_session.cpp:113-116`).
6. A2 fix 1 (counter in the secure element) makes all of this moot.

### A4. Guessing on the buttons

**Steps.** Try 9 PINs.

**Does the design stop it?** Yes for a random PIN: the strike is written and read back before the PIN is tested (`vault_session.cpp:117-119`), a failed write refuses the try, and the 10th strike wipes (`vault_session.cpp:132-137`). Pulling the battery mid-try does not help. Chance of success is 9 in 1.68 M.

**Caveats.**
- A blind 3-button sequence invites patterns (all Up, Up-Down alternating, a rhythm). There is no check against them. Nine tries cover the nine most likely patterns.
- The lock screen shows the PIN length as placeholders and whether it uses 3 or 6 symbols (`app.cpp:169-177`); both also sit in clear in the config record (`dead_man.hpp:50,57`). This narrows the guess space for free.

**Fix.** Reject trivially patterned PINs at setup (one repeated symbol, two-symbol alternation, runs). Do not show the length or the symbol hint on the lock screen.

### A5. Tamper, return, steal later

**Steps.** With a few minutes alone with the Key: open it and add a tiny logger on the three button lines (`PA0`/`PA1`/`PA4`) to learn the PIN, or on `VAULT_TX` (`PA9`), which carries every typed password as plain HID key codes (`docs/protocols.md:60`). Come back later and take the Key or just the logger.

**Does the design stop it?** No. The case can be opened, and potting is "optional" (`docs/hardware_architecture.md:110`). This is the same class as the "evil maid" attacks in [Schink et al.](https://eprint.iacr.org/2021/640). The human-factors review owns this; listed here because it is a physical attack on the Key.

**Fix.** Pot the Vault core and the button and `VAULT_TX` traces (make the potting dam standard, not optional). Tamper-evident seal on the battery door and lens. Route `VAULT_TX` and the button nets on inner layers on the final PCB (#12).

### A6. RAM contents

- **Locked Key.** `lock()` wipes the vault key (`vault_session.cpp:197-200`), the app wipes its index and current entry (`app.cpp:1088-1093`), and the crypto contexts wipe themselves (`crypto.cpp`). What stays in RAM is the key block (see A2) and anything the compiler left on the stack. STOP2 keeps RAM powered, so at RDP Level 1 a debugger can read all of it from a sleeping, locked Key.
- **Unlocked Key.** The vault key is in RAM. Freezing and re-powering (cold boot) is possible in theory, but A1 is far easier.
- **Soft Lock.** A soft-locked Key has still unwrapped the vault key into RAM after a correct PIN (`app.cpp:1050-1054`); the lock is a menu, not a key state. Only matters to someone who already has the PIN.

**Fix.** RDP Level 2. Add a host test that fills the simulated RAM/stack, runs unlock → use → lock, and scans for the vault key and entry plaintext. In Soft Lock, drop the vault key and keep only what a check-in needs.

### A7. Side channels

- **PIN check on the STM32.** Each power trace costs a strike, so the attacker gets at most 9. The strike is written before any PIN-dependent work, so there is no "see the answer, then cut power" window. Tag compare is constant-time (`crypto.cpp:125-130`). I see no practical attack.
- **ChaCha20-Poly1305 / PBKDF2 keys.** Power analysis of the cipher needs many runs with the vault key loaded, which needs an unlocked Key. Not available to a thief.
- **ATECC608B.** The open oracle from A2 gives unlimited traces of the chip's HMAC with chosen input and no strike cost. The 608B has countermeasures and I know of no public power-analysis break, but fixes 1–2 in A2 remove the free traces anyway. *Status 2026-12-22: for the bind key, fix 1 leaves 10 traces (simulated chip only). The owner key in slots 4 and 5 can still give free traces: everybody can ask the chip to check a proof (`CheckMac`) as often as he likes, and each check uses that key. The MAC command is switched off for these slots. Test P27 of the spare chip shows if the HMAC command still works with them.*
- **Buttons.** Which button is pressed can be seen on the supply or heard, but only while the owner types. Out of scope for a stolen Key.

### A8. Through the Comms chip

**Steps.** Glitch the nRF52840 debug lock open ([CVE-2020-27211](https://nvd.nist.gov/vuln/detail/CVE-2020-27211), [LimitedResults, Black Hat EU 2020](https://i.blackhat.com/eu-20/Wednesday/eu-20-LimitedResults-Debug-Resurrection-On-nRF52-Series.pdf)), read or replace its firmware, then try to reach the Vault.

**Does the design stop it?** For the vault, yes. There is no return trace, the buffer `U9` has no path backwards and is powered from the Comms rail (`docs/hardware_architecture.md:76`), and the Comms chip holds no vault secrets. With the board on a bench the diode is beside the point anyway, because the attacker can touch Vault pins directly; what matters is what a locked Vault listens to. That is: three buttons, the Hall sensor, the IR receiver (only after choosing Restore while docked, `app.cpp:565`; that parser runs before any authentication and belongs to the Dock review), and I2C devices that can be spoofed (clock, secure element, display). None of these yields the vault key without the PIN or the 24 words.

**What Comms does give up.** The stored Bluetooth bond keys. With them an attacker can pose as the keyboard to the owner's computers and, if they recorded earlier radio traffic, decrypt it. That is the wireless review's topic. No `APPROTECT` setting exists in `firmware/comms/zephyr/` yet.

**Fix.** Use a module with a current nRF52840 revision (Nordic hardened the debug lock in later revisions; from memory, revision 3 onward, and the firmware must also keep it locked: `CONFIG_NRF_APPROTECT_LOCK=y`). Check the revision of the `MDBT50Q-1MV2` batch at bring-up C3. Send `CMD_WIPE_BONDS` on every vault wipe (already done, `app.cpp:1107-1113`).

### A9. Pulling the secret out of the ATECC608B

Laser fault injection extracted secrets from the older ATECC508A and ATECC608A ([Ledger Donjon, Black Hat 2020](https://i.blackhat.com/USA-20/Thursday/us-20-Heriveaux-Black-Box-Laser-Fault-Injection-On-A-Secure-Memory.pdf) and [2021](https://i.blackhat.com/USA21/Wednesday-Handouts/us-21-Defeating-A-Secure-Element-With-Multiple-Laser-Fault-Injections.pdf)); Coinkite quoted the rig at about [$200,000](https://blog.coinkite.com/laser-fault-injection/). I found no public break of the 608B. With the secret and a flash dump, the PIN falls in seconds on a PC. Not worth defending against beyond a longer PIN; A2 gets the same result for a thousandth of the cost.

**Status 2026-12-22.** With the try limit in the chip (A2, fix 1), A2 is no longer the cheap way to the same result, if a real chip does what the simulated one does. The counter does not help against the laser itself: a secret that was read out has no limit. A long PIN is still the only defence there.

### A10. The hard-wipe timer

It does not protect a stolen Key, and should not be counted on for that:
- It is only evaluated after a correct PIN (`app.cpp:1038-1048`). A locked Key in the thief's drawer never wipes itself. The vault ciphertext and key block stay in flash for A2 for as long as the thief likes.
- The clock is under the thief's control. Pull the AAA for more than about an hour and the RTC loses time, which the policy maps to Soft Lock and never to a wipe (`dead_man.cpp:24`, on purpose, so a flat battery cannot destroy the vault).
- A thief who knows the PIN gets up to 100 unlocks or 30 days of full use before Soft Lock. One session is enough (A1).

This is a reasonable trade-off for the owner's safety. The fix is to be clear in the docs that the dead-man timer limits a thief who has the PIN and nothing else.

A thief cannot use the timer to *read* anything, and cannot reset it without the Dock key or the 24 words.

### A11. Wrong build on a real Key

- `KND_RTT` defaults to **ON** (`firmware/vault/CMakeLists.txt:54`). RTT is a console that lives in RAM and is driven over SWD; at RDP Level 1 it works on a locked unit.
- `KND_INSECURE_DEV_BINDER` replaces the ATECC608B with a key derived from the chip's serial number (`devices.cpp:30-37`). A unit built this way falls to a flash dump alone, in seconds.
- Nothing in the firmware checks the option bytes. A unit that left the bench at RDP 0 behaves the same as a locked one.
- `main.cpp:148` ignores the result of `session.begin()`. It happens to fail closed today; it should be explicit.

**Fix.** A `KND_RELEASE` build type that forces RTT off, refuses the dev binder at compile time, and at boot checks: RDP = Level 2, boot from system memory disabled (`nSWBOOT0`/`nBOOT0` so the `BOOT0` pin is ignored), write protection on pages 0–59, BOR at a level above the flash-write minimum. If a check fails, show "NOT LOCKED" and refuse to provision or unlock. Reconfigure `PA13`/`PA14` as analog inputs in release builds.

---

## 3. Fixes, in the order I would do them

| Priority | Fix | Closes | Size |
| :--- | :--- | :--- | :--- |
| 1 | Session cap, PIN again for output change / new pairing / backup, injection cap | A1 | Small (app only) |
| 2 | Strike log fails closed; ECC handler counts as a strike; wipe at boot when at the limit | A3 | Small |
| 3 | ATECC608B enforces the try limit (counter match), authorised + encrypted bus, SE stretching | A2, A3, A5 (bus), A7 | Medium. The chip config is permanent, so it must be settled **before** locking the first real chip (bring-up E4) |
| 4 | Release build guard + boot-time option-byte check; RDP Level 2 only | A2(a), A6, A11 | Small |
| 5 | PIN floor 6 symbols × 10 presses, pattern check, no length hint on the lock screen | A2, A4 | Small (changes D2) |
| 6 | Key block read from flash only during unlock; RAM scan test; Soft Lock drops the vault key | A2(a,b), A6 | Small |
| 7 | Potting standard, tamper seal, inner-layer routing for buttons and `VAULT_TX` | A5 | Hardware (#12) |
| 8 | Check the nRF52840 revision and lock its debug port in the product config | A8 | Small |

Item 3 is the only one with a deadline: once a secure element's config zone is locked it cannot be changed, so D5 ("HMAC binding only, strike log in STM32 flash stays the retry limit") is worth reopening before any chip is locked.

## 4. What already holds up

- Unlock is cryptographic, not a flag. Glitching the `if (!ok)` in `unlock()` (`vault_session.cpp:132`) yields an "unlocked" session with a zeroed key that decrypts nothing.
- Strike before check, with read-back, and a refused try on low battery or a failed write (`vault_session.cpp:117-119`, `strike_log.cpp:97-98`). The classic "cut power after a wrong PIN" trick does not work.
- Torn strike entries count as strikes (`strike_log.cpp:58`).
- The 24-word path on the lock screen has no retry limit (`app.cpp:566`, `vault_session.cpp:147`), and does not need one: it is a 256-bit key.
- A wipe erases the vault header first (`vault_store.cpp:170-172`), so an interrupted wipe still loses the key wraps.
- Each entry is sealed with its slot and generation in the AAD (`docs/protocols.md:22`), so entries cannot be swapped or rolled back even with flash write access.
- No electrical path from Comms to Vault, and the Comms rail is at 0 V when idle.
- `K_DOCK` is sealed under the vault key (`dead_man.hpp:41-42`), so a flash dump does not let a thief forge a check-in.

## 5. Not covered here

Wireless and host side (BLE pairing, HID injection, bond keys), Dock / backup file / IR protocol (including the pre-authentication Restore receiver), and supply chain / shoulder-surfing / coercion are in their own reviews.
