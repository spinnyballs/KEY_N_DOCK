# Attack review: Bluetooth and USB side of the Key (Comms, nRF52840)

Written by Claude, 2026-12-12, for Roshan. Paper review against `main` at `441a81b`. Nothing here was run on hardware, and nothing was tried against a real system. No firmware was changed.

**Status 2026-12-22.** Fixes F1, F2 and F3 (§5) are in the firmware since then, not yet run on hardware; the text describes the code of 2026-12-12. How it works now: [firmware/comms/README.md](../../firmware/comms/README.md).

**Scope.** Stealing passwords while the Key is in normal use, through the nRF52840 Comms side: BLE HID, USB HID, the host that receives the typing, and whether the Comms chip can reach back into the Vault. Other reviews cover a stolen Key (physical), the Dock / backup / IR path, and supply chain / human angles.

**Assumption.** Everything is built as the docs say: the six invariants in `AGENTS.md` §2 hold on the board, `APPROTECT` and `RDP` are set (`docs/key_firmware_plan.md` §5), and the firmware is what is in `firmware/` today.

---

## 1. Short answer

1. **The design does what it set out to do.** No attack found here reaches the vault, the PIN, the vault key, or any password that was not typed. The one-way buffer, the 0 V idle rail and the "typed only at LESC Level 4" rule all hold up on paper.
2. **What can be stolen is what gets typed.** Every realistic attack takes one password at a time, at the moment it is typed, on the host side or in the Comms chip. A password manager on a PC loses the whole vault to the same malware, so this is a real gain, but it is not zero.
3. **The most likely losses are not radio attacks.** They are a phishing page, malware on the host, typing into the wrong window, and somebody picking up the Key while it is still unlocked.
4. **Four cheap firmware changes close most of what is open** (§5): ask for the PIN before pairing or changing the output, refuse BLE connections and pairing from unknown devices outside the pairing screen, write-protect the Comms flash at boot, and show where the Key is about to type.

---

## 2. What the Comms side can and cannot see

Facts the attacks below rest on, with where they come from.

| Fact | Source |
| :--- | :--- |
| The nRF52840 gets data from the Vault over one wire through a one-way buffer (`U9`). No trace goes back. Its UART TX pin is not connected. | `AGENTS.md` §2 invariant 1, trap 3; `docs/hardware_architecture.md` §2.2; `docs/pin_connections_netlist.md` A4 |
| The nRF52840 has no power at all (0.00 V, actively discharged) unless the Vault turns it on. Every start is a cold boot. | `AGENTS.md` invariant 2; `firmware/comms/zephyr/src/main.c` header |
| USB D+/D- reach the nRF52840 only while the Vault holds `USB_EN` high. The Vault chip has no USB hardware. | `AGENTS.md` invariant 3; `hardware_architecture.md` §2.2 |
| The Vault turns Comms on to type or to pair, and off 60 s after the last typing (180 s for the pairing screen) or when it locks. Auto-lock is 2 min idle, display off 30 s. | `firmware/vault/include/knd/vault/app.hpp:48-50`; `firmware/vault/src/app.cpp` `ensure_comms`, `tick`, `lock_now` |
| The only secrets the nRF52840 ever holds: the keystrokes of the entry being typed (wiped after use, at most 8 s if the link is not ready), the one-time pairing passkey, and its own BLE bond keys. | `firmware/comms/src/comms_core.c`; `firmware/comms/README.md` |
| Keys are typed over BLE only on a connected link at `BT_SECURITY_L4` (LE Secure Connections, passkey) with notifications on. Legacy pairing and Just Works are compiled out. | `firmware/comms/zephyr/src/ble_hid.c:160`; `prj.conf` `CONFIG_BT_SMP_SC_ONLY=y` |
| The pairing passkey is new for each pairing (Vault TRNG, no modulo bias), shown on the Key's screen, used for one attempt, then dropped. | `firmware/vault/src/comms_link.cpp` `make_passkey`; `ble_hid.c:104-112` |
| No DFU, no OTA, no bootloader, no logging in the product build. | `prj.conf`; `key_firmware_plan.md` §5 |

So the radio and the USB port only exist for about a minute around each use. An attacker cannot scan for the Key, connect to it, or probe it while it sits locked in a pocket.

---

## 3. Attacks, most realistic first

Each one: how it goes, what it costs, whether the design stops it, and the fix. "Loss" says what the attacker walks away with.

### C1. Phishing page or fake login prompt — NOT stopped

- **Steps:** the user is led to a look-alike site, picks the entry on the Key, and the Key types the real password into the fake page. A 2FA code typed by the Key can be relayed the same way.
- **Cost / skill:** free kits, low skill, works from anywhere in the world.
- **Design:** cannot stop it. The Key is a keyboard, it has no idea which site or window is in front. A browser password manager refuses to fill on the wrong domain; the Key loses that check.
- **Loss:** that one account.
- **Fix:** nothing in firmware. Use passkeys / FIDO for the accounts that matter most, open sites from bookmarks, and treat "the Key is the thing that types" as no proof the page is real. Worth one line in the user guide.

### C2. Malware on the host (keylogger, screen grab, browser extension) — limited, not stopped

- **Steps:** malware on the PC or phone records keyboard input. It sees every password the Key types there, and usernames and 2FA codes.
- **Cost / skill:** commodity malware.
- **Design:** limits the damage to passwords typed on that host while it is infected. The vault never touches the host, and nothing goes on the clipboard. HID reports can't be read back from the Key (`ble_hid.c:44`, `usb_hid.c:44` always answer "no keys down").
- **Loss:** each password typed on the infected host.
- **Fix:** none on the Key. Keep high-value accounts off hosts that are not trusted.

### C3. Typed into the wrong window or the wrong host — NOT stopped

- **Steps (accident, or nudged by an attacker):** focus is in a chat box, a search bar or a shared document when the user presses Type. With Enter appended (`kFlagAppendEnter`, `comms_link.cpp:204`) the password is sent at once. Variant: the output is still set to BLE slot 2 (the desktop in the next room, in radio range) while the user sits at the laptop, so the password lands on the other machine. Variant: the BLE host takes a few seconds to reconnect, the keys wait up to 8 s (`comms_core.h:44`), and the user has clicked elsewhere by then.
- **Cost / skill:** none.
- **Design:** the output is one global setting (`app.cpp:848-858`) and the entry screen types straight away (`app.cpp:715-717`). The Vault can't know whether or where the keys landed (one-way link).
- **Loss:** one password, to whoever can see that window, chat or search history.
- **Fix:** (a) show the target on the entry screen before typing, e.g. `TYPE > BLE2` and let the user name slots (`LAPTOP`, `PHONE`); (b) keep "append Enter" off by default; (c) shorten the 8 s hold once real reconnect times are measured at bring-up.

### C4. Somebody picks up the Key while it is still unlocked — NOT stopped (overlaps the physical review)

- **Steps:** the Key stays unlocked for 2 min after the last press, and the screen goes dark after 30 s, so it looks off. Within that window a person presses a button, opens Settings, switches the output to an empty BLE slot and pairs their own phone (or switches to USB and plugs into their own laptop), then types entry after entry into a notes app. Each press restarts the 2 min, so the whole vault can be typed out, usernames and 2FA codes included. They can also set a new PIN.
- **Cost / skill:** a phone, a minute or two alone with the Key, no skill.
- **Design:** nothing asks for the PIN again. Settings changes the output and starts pairing directly (`app.cpp:848-871`); "new PIN" does not ask for the old one (`app.cpp:379-409`, `456`).
- **Loss:** everything, one entry at a time.
- **Fix:** ask for the PIN before pairing a host, before changing the output, and before changing the PIN (wrong tries count as strikes as usual). Consider locking when the display turns off, or a shorter auto-lock (60 s). The long-press-Enter instant lock already exists; make it a habit.

### C5. USB mode on a machine or cable that is not yours — NOT stopped

- **Steps:** USB HID is plain text on the wire. A keylogger in a cable, hub, dock or kiosk PC records it. Such parts cost about 20–150 USD and need no skill.
- **Design:** the port is dead unless the user chose USB output and is typing (invariant 3), so a charger or cable cannot read anything while the Key only charges. Once USB mode is used, everything on the path sees the keys.
- **Loss:** each password typed over that path.
- **Fix:** user guide: BLE on unknown machines, USB only on your own port and cable. No design change.

### C6. Bond keys stolen from a paired host — NOT stopped (needs the host first)

- **Steps:** the attacker gets admin on a paired PC once (malware, repair shop, sold laptop) and copies the Bluetooth bond for the Key (the long-term key and identity key are stored by every OS). After that, with a sniffer in radio range (about 50–500 USD, moderate skill) they can decrypt each later session between the Key and that host, because the session key is derived from the long-term key plus values sent in the clear. Or they connect in place of the host and receive the typing. No malware has to stay on the host.
- **Design:** LESC protects the pairing, not a bond that leaks later. Bonds live until the slot is paired again or a full wipe (`ble_hid.c:149`, `174`).
- **Loss:** passwords typed to that slot from then on, within radio range.
- **Fix:** add "Forget host" per slot in Settings (one more `CMD_PAIR`-like frame, or reuse `PAIR` with no host), and say in the user guide: re-pair after a host is reinstalled, repaired, sold or infected.

### C7. Bug in the BLE stack: take over the Comms chip by radio — partly stopped

- **Steps:** while the Key advertises or is connected, anyone in range can send it link-layer, L2CAP, ATT and SMP packets before any pairing. A memory bug there gives code execution on the nRF52840. Bugs of this kind have been found in BLE stacks before (the SweynTooth family in 2020, and several Zephyr security advisories since). The attacker must be in range in the minute around a use, and needs a working exploit for this exact build.
- **Cost / skill:** high. Realistic for a targeted attacker, not for a passer-by.
- **What they get:** a wireless keylogger. The chip sees every keystroke the Vault sends from then on and can radio it out. It can also type commands into the paired host as a trusted keyboard right after the user logged in, which leads to C2. It still cannot read the vault (see C12).
- **Design:** the window is short and the chip dies with its power 60 s later, so an attack that only lives in RAM ends there. But nothing stops the code from writing itself into flash and coming back at every power-up: there is no flash write protection and no secure boot yet (planned in Phase D).
- **Gap found:** advertising is open to everyone. `ble_hid.c:137` uses plain connectable advertising for normal typing too, although `docs/protocols.md` §2.2 says "directed/bonded". Any device can connect, hold the only connection slot (`CONFIG_BT_MAX_CONN=1`) and talk to the stack.
- **Fix:** (a) for `MODE_BLE`, advertise with the filter accept list holding only that slot's bonded host, so the radio drops connection requests from anyone else; open advertising only during `PAIR`; (b) write-protect the code pages at boot (NCS `fprotect`, which uses the nRF52840 `ACL` block; settings pages stay writable), so a takeover cannot survive a power cycle; (c) turn on stack canaries; (d) keep the NCS version current and re-check Nordic and Zephyr advisories before each release; (e) drop `CONFIG_BT_DIS` unless a host needs it, it is extra code reachable before pairing.

### C8. Bug in the USB stack: take over the Comms chip from a malicious host — partly stopped

- **Steps:** a hostile host or a "charger" with a computer inside sends malformed USB requests during enumeration.
- **Design:** only reachable while the user is typing in USB mode; otherwise D+/D- are disconnected and `COMMS_VBUS` is 0 V. In BLE mode the USB side is not connected at all. Result and limits as in C7.
- **Fix:** the flash write protection from C7. Small extra: `main.c:84-85` starts both stacks every time; start only the one for the chosen mode, so half the code is not running.

### C9. Attacks on BLE pairing — stopped

| Attack | Why it fails |
| :--- | :--- |
| Man in the middle during pairing | LESC passkey entry with a fresh random 6-digit code: one guess in a million, one try per pairing (`ble_hid.c:104-112`; a dropped link also counts as a failed try in Zephyr's SMP). |
| Fake "KEY_N_DOCK" that the host pairs with instead | It does not know the code. It learns a couple of bits before the host aborts, and the code is never used again. Keep the code single-use; this is why it matters. |
| Downgrade to legacy pairing, Just Works, or a short key | Compiled out (`CONFIG_BT_SMP_SC_ONLY=y`), and the app checks Level 4 before every key (`ble_hid.c:160`). |
| Reading the code off the Key's screen and pairing first | Needs line of sight during the pairing screen and being faster than the user. The user's own pairing then fails, and pairing again replaces the attacker's bond (`ble_hid.c:149`). |
| Connecting during pairing to block it | Works as a nuisance only: the try is used up, the user starts pairing again. |

One thing the user cannot check: the Vault never learns which device bonded (no return path), so the trusted screen cannot confirm it. The host saying "paired" is the only sign. This is a known cost of the one-way design.

### C10. Listening to the radio — stopped, small leak

- **Design:** traffic is AES-CCM encrypted with a fresh key per connection. A sniffer gets nothing readable.
- **Leak:** the number of notifications shows how long the typed text was, and when the user logged in somewhere. The Key's address rotates (`CONFIG_BT_PRIVACY=y`), but the advert still says "HID keyboard", and the name `KEY_N_DOCK` is readable after connecting.
- **Fix (optional):** pad every typing burst with empty reports to a fixed count (for example 64 key slots) so the length is hidden; pick a plain device name.

### C11. Pairing a new device outside the pairing screen — one-in-a-million, easy to close

- **Steps:** during normal typing an unknown device connects and starts pairing. The stack makes up a random code nobody sees (`ble_hid.c:32`, `98`), so the attacker has to guess it: one in a million per try, perhaps a few dozen tries in a 60 s window. A hit would bond the attacker into that slot and send it the waiting keys.
- **Design:** "fails safely" as the README says, but it is still a guess the attacker is allowed to make.
- **Fix:** refuse pairing unless a `PAIR` command is pending (a `pairing_accept` callback that rejects, or non-bondable mode outside `PAIR`). With the accept list from C7 the device cannot even connect.

### C12. A taken-over Comms chip pulling secrets out of the Vault — stopped by hardware

Checked every path between the two sides:

| Path | Result |
| :--- | :--- |
| Data wire | `U9` drives only toward the nRF52840. If the nRF52840 drives its end, nothing reaches `PA9`, and the Vault has no receiver on that pin anyway. The Vault firmware never reads from Comms (`comms_link.hpp`), so there is nothing to ask and nothing to exploit. |
| USB | D+/D- go only to the nRF52840. The STM32L431 has no USB. `VBUS_SENSE` is a divider into one GPIO: a hostile port can wake the Vault and waste battery, nothing more. |
| I2C, buttons, IR, SWD | All on the Vault side of the moat; none routed to the nRF52840. |
| Power | `COMMS_3V3` is `VAULT_3V3` through a load switch, not a separate regulator. A taken-over nRF52840 could measure its own supply with its ADC and look for the Vault's current draw. See C13. It cannot push enough current to brown out the Vault past the boost converter, and vault writes are power-cut safe anyway. |

So a compromised Comms chip stays a keylogger for what is typed (C7). It cannot ask for other entries, the PIN or the vault key.

### C13. Side channels: shared supply and radio — research-grade

- **Shared rail:** while Comms is on, the vault is unlocked and the Vault may decrypt other entries as the user browses. A taken-over nRF52840 sampling the rail (200 kHz ADC against an 80 MHz CPU behind 88 µF) would need a lab-quality, never-shown attack to get key bits. Very unlikely.
- **"Screaming channels":** research in 2018 showed that a radio chip can leak what its own CPU computes onto its radio signal, read at several metres (shown on an nRF52832 with many thousands of traces of the same key). Here the vault key is on a different chip with no radio, and the nRF52840's own session key changes every connection and covers about 50 keystrokes, far too few traces. Coupling from the STM32 into the nRF52840's transmitter through the shared rail is possible in principle and unmeasured.
- **Fix (cheap insurance):** on the final Key PCB (#12) add a ferrite bead plus capacitor between the load switch and the nRF52840 supply. In firmware, finish all vault decryption for an entry before turning Comms on, and consider switching Comms off a few seconds after the last key, not 60 s (cost: a reconnect for each use).

### C14. Jamming and blocking — no theft

A jammer, or a device that grabs the one connection slot first, stops typing. The keys are wiped after 8 s and nothing leaks. The risk is only what the user does next (for example falling back to USB on a machine they do not trust, C5). The accept list from C7 removes the "grab the slot" variant.

---

## 4. Ranking

| # | Attack | Likely? | Loss | Stopped by design? |
| :--- | :--- | :--- | :--- | :--- |
| C1 | Phishing page | Very | One account | No (out of reach for a keyboard) |
| C2 | Host malware | Very | Passwords typed there | Limited to typed ones |
| C3 | Wrong window / wrong host | Likely | One password | No |
| C4 | Unlocked Key picked up | Likely if left on a desk | Whole vault | No |
| C5 | USB keylogger in the path | Possible | Passwords typed there | Only when USB mode is not used |
| C6 | Bond keys copied from a host | Possible, targeted | Passwords to that slot | No |
| C7 | BLE stack exploit | Unlikely, targeted | Typed passwords, host takeover | Partly |
| C8 | USB stack exploit | Unlikely, targeted | Typed passwords | Partly |
| C11 | Guess the hidden pairing code | Negligible | One slot | Mostly |
| C9 | Pairing MITM, downgrade | — | — | Yes |
| C10 | Radio sniffing | — | Length and timing only | Yes |
| C12 | Comms reaching into the Vault | — | — | Yes |
| C13 | Side channels | Lab only | Unknown | Not shown |
| C14 | Jamming | Easy | Nothing | Yes |

---

## 5. Suggested changes, in order of value for effort

| # | Change | Closes | Where | Size |
| :--- | :--- | :--- | :--- | :--- |
| F1 | Ask for the PIN before pairing a host, changing the output, or setting a new PIN | C4 | `firmware/vault/src/app.cpp` Settings | Small |
| F2 | Normal typing: accept only the slot's bonded host (filter accept list); refuse pairing unless `PAIR` is pending. Also makes the code match `protocols.md` §2.2 | C7 (most of the open door), C11, C14 | `firmware/comms/zephyr/src/ble_hid.c` | Small, needs boards to test |
| F3 | Write-protect Comms code at boot (`fprotect`), stack canaries, start only the stack in use | C7, C8 staying after a power cycle | `firmware/comms/zephyr/prj.conf`, `main.c` | Small |
| F4 | Show the target before typing; let slots have names; Enter off by default | C3 | `app.cpp`, device config | Small to medium |
| F5 | "Forget host" per slot | C6 | `app.cpp`, `ble_hid.c`, maybe one protocol frame | Small |
| F6 | Lock when the display turns off, or auto-lock at 60 s | C4 | `app.hpp:48-50` | Decision for Roshan |
| F7 | Pad typing bursts to a fixed length; plain BLE name | C10 | `comms_core.c`, `prj.conf` | Small |
| F8 | Ferrite bead + capacitor on the nRF52840 supply; Comms off sooner after typing | C13 | Final Key PCB (#12), `app.hpp` | Hardware note |
| F9 | User guide lines: phishing, USB only on your own port, re-pair after a host is repaired or sold | C1, C5, C6 | docs | Small |

Already planned and still needed: `APPROTECT` on the nRF52840, `RDP` on the STM32, a real USB VID/PID (`key_firmware_plan.md` §5).

## 6. To check on Rev A boards

1. `COMMS_3V3` really sits at 0.00 V and the Key is invisible to a BLE scanner when idle and when locked.
2. The pairing code is dropped after a failed or dropped pairing (try a second pairing with the same code; it must fail).
3. An unbonded phone cannot get any HID data in normal typing, and after F2 cannot connect at all.
4. Real reconnect time of bonded hosts, to shorten the 8 s hold.
5. With a sniffer: no readable keystrokes, and what the packet count gives away.
6. D+/D- are dead to the host while charging without USB mode.
