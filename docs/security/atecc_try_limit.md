# PIN try limit in the ATECC608B (decision D5)

Status (2026-12-22): **the firmware is written and tested on a simulated chip only.** No real ATECC608B has run it, and no chip has been locked. The settings of the chip are permanent once it is locked. So the tests in section 8 run on a spare chip first (bring-up E4, [bringup_plan.md](../bringup_plan.md) section 4.4).

Roshan reopened D5 on 2026-12-13: the secure element itself must limit the PIN tries. Before this, a thief who read out the STM32 could ask the ATECC608B about as many PINs as he liked ([security_report.md](security_report.md) F2, attack 8).

The full datasheet of the 608B is under NDA (Microchip gives it only after a contract). What we know comes from Microchip's open library, an older 608A datasheet, and Microchip's own tests for the 608A. "Expected" in this file means: it follows from these sources, but nobody has measured it for us.

## 1. What it does for you

- You have 10 PIN tries. The secure element (`U12`, the small security chip next to the STM32) counts them itself.
- A right PIN gives you all 10 tries back, in the chip and in the STM32. The 24 words do the same.
- After 10 tries without a right PIN the chip stops answering. It does not trust the STM32, so this also holds for a thief who controls the STM32 and the wires.
- The old rule is still there: the STM32 counts too, and the 10th wrong PIN wipes the vault.
- The 24 words open the vault even when the chip has no tries left, is broken, or is gone.
- If somebody swaps the chip for another one, the Key notices it after the 24 words and asks you before it uses it (section 4.1).

| Screen | What it means | What to do |
| :--- | :--- | :--- |
| `10 TRIES` (lock screen, `ENTER PIN`) | Tries left. The Key shows the smaller number of the two counters | Nothing |
| `CHIP LIMIT` / `24 WORDS`, or `0 TRIES` on the lock screen (also below `WAIT`) | The chip has no tries left. A PIN is not checked any more, and not counted as a wrong PIN | Press Up and Down together for the menu, pick `24 WORDS`, type them. You then have 10 tries again, and the Key asks for a new PIN |
| `PIN CHIP` / `n LEFT`, or `CHIP ERROR` below `RESTORED` or `PIN SAVED` | It worked and the vault is open, but the chip did not get its 10 tries back | Press Enter to go on. The next right PIN tries it again. If you see it every time, the chip has a fault or is worn out, or the link to it in the vault is damaged. Make a Backup while the PIN still works. Then type the 24 words. If the Key asks `NEW CHIP?`, it was the link, and `YES` repairs it |
| `NEW CHIP?` | The 24 words opened the vault, but this is not the chip that the vault belongs to, or another vault has taken that chip over, or the link to it is damaged | `YES` only if you changed the chip yourself (section 4.1). If not: `NO`. The vault opens without a PIN, so you can make a Backup. Then look at `U12` in the case |
| `NO PIN` on the lock screen, or `NO PIN` / `24 WORDS` | You said `YES` to `NEW CHIP?` and no new PIN was saved after that. The old PIN ended with the `YES`. Nothing is counted as a wrong PIN | Press Up and Down together for the menu, pick `24 WORDS`, type them, choose a new PIN |
| `CHIP ERROR` / `24 WORDS` | You wanted a new PIN in Settings, but the chip is another one, or another vault has taken it over, or the link is damaged. The PIN did not go to the chip. The Key is locked | Type the 24 words. Then comes `NEW CHIP?` |
| `OLD VAULT` / `24 WORDS` | The chip still belongs to another vault: the one that was on this Key before, or the one that a Restore is about to replace, or (after `NEW CHIP?`) the one the chip comes from | Type the 24 words of that **old** vault. The Key then goes on. `WRONG` / `WORDS`: these are not the right ones. Type them again, it costs nothing. If you don't have them, but the old vault is still on this Key and you know its PIN: Settings, `WIPE ALL`, then Restore on the blank Key |
| `WIPED` / `KEEP WORDS`, with `TOO MANY` in between after 10 wrong PINs | The vault is erased, but the chip still belongs to it. This is normal after 10 wrong PINs. It also comes at the next start if the power failed in a wipe. If the chip is silent at that start, the Key looks again at the next one. After `WIPE ALL` it comes only if the Key could not free the chip | Keep the words of the erased vault. The next new vault asks for them once. If a chip of another vault is on the board, `WIPE ALL` does not show `KEEP WORDS`, because your words don't help there. `NEW VAULT` then asks for the `OLD VAULT` |
| `SETUP FAIL` / `KEEP WORDS` | The chip had an error in the setup. No vault was made, but the chip may already belong to the words you just wrote down | Keep that paper and start `NEW VAULT` again. If it asks for the `OLD VAULT`, type those words |
| `CHIP` / `NOT SET UP` | The chip is not set up and locked as planned. Shown at `NEW VAULT`, before the PIN and the words, and in a Restore | It must go through bring-up E4 first |
| `CHIP ERROR` alone | The chip does not answer, or it is worn out | Try again. Then check `U12` and its I2C wires |
| `NOT SAVED` / `CHIP ERROR` | The chip gave no answer, is worn out, or was changed in that moment, so the new PIN does not count. The old one still does, unless you said `YES` to `NEW CHIP?` before | Try again. After the 24 words the vault stays open, and until the Key locks nothing asks for a PIN: try `NEW PIN` in Settings again, or make a Backup |
| `NOT TRIED` / `ERROR`, or `PIN ERROR` / `LOCKED` | Something failed before the PIN could be checked, for example the chip gave no answer | Try again. When the chip gave no answer, it is not counted as a wrong PIN |

## 2. How it works, in short

The PIN alone does not open the vault. The Key needs one answer from the chip for each try:

```text
stretched = PBKDF2(PIN, salt, 16384 rounds)                    in the STM32
bound     = HMAC(secret in slot 2, message with stretched)     in the chip, costs one try
KEK_pin   = HMAC(bound, "KND-KEK-PIN-v1" || stretched)         in the STM32, opens the vault key
```

HMAC is a hash with a secret key: without the key nobody can calculate the result. `||` means "followed by". The secret in slot 2 never leaves the chip.

- **Count:** a counter in the chip (Counter 0). The 608A datasheet says that every use of a "limited use" key raises it, and that it never goes down. Slot 2 is such a key. For the HMAC command nobody has shown it to us yet (test P1).
- **Match:** a number stored in slot 3. The chip answers only while the count is lower than the match (test P2).
- **Tries left** = match minus count.
- **Refill:** after a right PIN the STM32 writes a higher match. The chip accepts that only from somebody who first proves that he knows the **owner key** (tests P8 and P26). The owner key is made from the 24 words.

So a thief can use up the tries that are there, but he can't make new ones. Other hardware wallets use the same functions of this chip (Foundation Passport describes it in its security document).

## 3. Slot plan and config bytes (permanent)

The code is `firmware/shared/include/knd/drivers/atecc608_plan.hpp`.

| Slot | Content | Who can read it | Who can write it after the lock |
| :-: | :--- | :--- | :--- |
| 2 | `S_bind`: 32 random bytes, made once in the chip setup | Nobody | Nobody, never |
| 3 | The match: 32-bit number, the same number again, then 24 bytes of zero | Everybody | Who proves the key in slot 4 (through slot 7) |
| 4 | Owner key | Nobody | Who proves the key in slot 5 (through slot 1) |
| 5 | Owner key, the same key once more | Nobody | Who proves the key in slot 4 (through slot 7) |
| 7 | Write key for slots 3 and 5. Public: the factory key, for good | Nobody | Nobody |
| 1 | Write key for slot 4. The same public key | Nobody | Nobody |
| 6 | IO protection key: random, known to nobody (section 7) | Nobody | Nobody |
| 0, 8 to 15 | Random, known to nobody | Nobody | Nobody |

**Why a proof, and not simply a secret write key?** In the first plan the owner key itself was the write key. A review found a hole in that, before any chip was locked:

1. For an encrypted write, the chip makes a session key in its working memory (TempKey). The command GenDig makes it from the write key. TempKey then has a mark: "made with this write key".
2. After that, a Nonce command with parameter 2 = `0x8000` calculates TempKey once more, **gives the new value out**, and leaves the mark as it is. Microchip's library says so (CryptoAuthLib, `lib/host/atca_host.c`, lines 125 to 130), and so does the data sheet of the older ATECC508A (Nonce command).
3. So anybody on the bus would know a session key that the chip accepts. He could write any match he likes, and there would be no limit.

Now the chip must refuse the GenDig itself. The setting for that is **ReqAuth** ("this key needs a proof first") on slots 7 and 1. The proof is a CheckMac command: the chip sends a random number, and the STM32 answers with a hash of the owner key and that number. One proof opens one write key for one use, and sleep deletes it. So the write keys don't have to be secret.

Slots 4 and 5 also have **NoMac**. Without it the MAC command would calculate the proof for anybody (test P27). We don't know if the chip still answers HMACs with slots 4 and 5. The 508A data sheet says no, our simulator says yes. Nothing here depends on it, because such an HMAC is no proof.

These are all the config bytes that the setup writes, 68 of 128. Values are in hex, in the order in which they are in the chip.

| Offset | Bytes | Meaning |
| :--- | :--- | :--- |
| 18 | `31` | CountMatch: on, the match is in slot 3 |
| 20 to 23 | `8F 8F 8F 8F` | SlotConfig of slots 0 and 1 (0x8F8F): secret, never writable |
| 24, 25 | `AF 8F` | Slot 2 (0x8FAF): secret, limited use, never writable |
| 26, 27 | `0F 47` | Slot 3 (0x470F): readable, encrypted write with the key in slot 7 |
| 28, 29 | `9F 41` | Slot 4 (0x419F): secret, NoMac, encrypted write with the key in slot 1 |
| 30, 31 | `9F 47` | Slot 5 (0x479F): secret, NoMac, encrypted write with the key in slot 7 |
| 32 to 51 | `8F 8F`, ten times | Slots 6 to 15: secret, never writable. From the factory, slots 8 to 14 are open to everybody, and slots 7 and 15 use the same Counter 0 |
| 72 | `F0` | KdfIvLoc: switches off a special rule of the KDF command (KDF: a second way to calculate with a key). We never use that rule |
| 90, 91 | `02 68` | ChipOptions (0x6802): IO protection on with the key in slot 6, KDF results must stay in the chip |
| 96 to 127 | `1C 00` for each slot | KeyConfig (0x001C): not an elliptic-curve key, and nobody can lock the slot alone. Four slots have more: |
| 98, 99 | `DC 05` | Slot 1 (0x05DC): also ReqRandom, and ReqAuth with the key in slot 5 |
| 104 to 107 | `5C 00 5C 00` | Slots 4 and 5 (0x005C): also ReqRandom. The chip must add its own random number, so that a recorded proof should not work twice |
| 110, 111 | `DC 04` | Slot 7 (0x04DC): also ReqRandom, and ReqAuth with the key in slot 4 |

The setup does not write these bytes, but it needs them to have their factory value: 16 (`C0`, the I2C address 0x60), 17, 19, 68 to 71, 73 to 83 and 92 to 95 (all `00`), 88 and 89 (`FF`). Before the lock it also checks that both counters are 0, that bytes 72, 84 and 85 are `00`, and that the chip is unlocked (86 and 87 are `55`). After the lock, 84 and 85 are not checked any more: anyone on the bus may change them once, and they mean nothing in our setting.

**This is permanent.** After the config lock no byte of this table can ever change. After the data lock only slots 3, 4 and 5 can change. A chip with a wrong setting can't be repaired. It has to be replaced.

## 4. Keys

| Key | How it is made | Where it is |
| :--- | :--- | :--- |
| Root | The first 24 bytes of `HMAC(backup key, "KND-ATECC-CM-v1")`, then 8 zeros. The backup key is the 256-bit number behind the 24 words | Only in RAM: for a moment, or while the 24 words have the vault open |
| Owner key | `HMAC(root, "KND-ATECC-OWNER-v1" \|\| serial number of the chip)` | Slots 4 and 5 of a chip that belongs to a vault |
| Factory key | `SHA256("KND-ATECC-FACTORY-v1" \|\| serial number of the chip)` | Slots 4 and 5 of a free chip. Slots 7 and 1 of every chip |
| `cm_link` | A check value of 8 bytes, then the 24 bytes of the root, hidden with the vault key. Formulas: [protocols.md](../protocols.md) section 1 | Vault header in the STM32 flash |

- **The root comes from the 24 words, not from the vault key.** The vault key is random and a wipe erases it. With the words you can always free the chip, also after a wipe.
- **One owner key per chip.** The serial number is part of it. Two Keys with the same words have different owner keys.
- **The factory key is public.** Anyone can calculate it from the serial number. In slots 4 and 5 it means "this chip is free". It does not have to protect anything, because there is no vault yet. A secret factory key would have to be stored in the STM32. One erase of the STM32 would then lose it and ruin the chip.
- **`cm_link` lets a PIN unlock do the refill.** You don't type the words then, so the header keeps the root. Without the vault key it is useless. A Backup file never contains it (it is set to zero).

### 4.1 One vault, one chip: `NEW CHIP?`

**The attack.** Somebody takes the chip out and puts in one whose slot 2 secret he knows. Your PIN stops working. You type the 24 words, choose a new PIN, and that PIN now hangs on his secret. An earlier version of the firmware took such a chip without a word.

**What the Key does now.** The serial number of the chip is part of the check value in `cm_link`. For another chip, or if the link is damaged, the Key gets no root. Then it does no refill and no take-over, and it does not send a new PIN to that chip. After the 24 words it asks `NEW CHIP?`. It also asks if this is the right chip but another vault has taken it over. If the chip is silent at that moment, the question comes when it answers at the new PIN. The Key reads the serial number a second time after the new PIN went to the chip. If it is another one then, or there is no answer, nothing is saved.

- **`NO` or Back:** the vault opens for this one session without a PIN. The chip stays as it is. Settings and Backup don't ask for a PIN until the Key locks. The normal locks (2 minutes without a press, 10 minutes in all) still count. The question comes back when you type the words the next time, and when you pick `NEW PIN` in Settings.
- **Hold Enter, or nothing for 2 minutes:** the Key locks. Vault and chip stay as they are.
- **`YES`:** the Key takes the chip over, writes a new `cm_link` and asks for a new PIN. The old PIN ends in the same moment, because it was made with the old chip. If you stop before the new PIN is saved, the lock screen says `NO PIN` and you need the words. If the power fails in between, type the words. If the question comes again, say `YES` again.
- **`YES`, but the chip belongs to another vault:** `OLD VAULT` / `24 WORDS`. The right words free the chip, and the Key takes it over. You have time for them: the Key locks after 10 minutes without a press, or after 20 minutes in all. Back leaves your vault open without a PIN, so that you can still make a Backup.
- **`YES`, but the chip is silent, not set up, or the AAA is low:** a message. The vault stays open without a PIN. `NEW PIN` in Settings asks `NEW CHIP?` again.

**After a `NO`.** Make a Backup first. Then restore it on another Key, or put your old chip back. Don't type your old PIN while the strange chip is in: it can't be right there, each try counts as a wrong PIN, and the 10th wipes the vault. Don't do `WIPE ALL` and a Restore on this Key while the strange chip is in: a Restore trusts the chip that is there. Your old chip, if you find it, still belongs to your vault.

**What it can't do.** The question rests on the serial number, and a fake chip can lie about that (section 6). A new vault and a Restore have no older chip to compare with, so they trust the chip that is there.

## 5. The flows

The code is `firmware/vault/src/atecc_limit.cpp` (one chip) and `firmware/vault/src/vault_session.cpp` (vault and chip together).

### 5.1 One PIN try

1. The STM32 asks the chip how many tries are left. No answer, or 0 tries: it stops here, and nothing is counted.
2. The STM32 writes its own strike to flash, before the PIN is checked.
3. The chip calculates the HMAC. The STM32 sends this command once and never repeats it by itself, because a repeat could cost a second try.
4. No answer from the chip: the STM32 takes its strike back (a "void" record in the strike log, [protocols.md](../protocols.md) section 1). The chip may have counted the try.
5. Wrong PIN: the strike stays. The 10th one wipes the vault.
6. Right PIN: the STM32 clears its strikes and does the refill.

**Why the message has 224 bytes.** The chip gets `KND-BIND-v1`, then zeros up to 192 bytes, then the 32 bytes of `stretched`. The chip has a second command, KDF, that can also use slot 2 as an HMAC key. We don't know if the chip counts that one (test P6). If it does not, a thief could check PINs with it for free. But KDF takes at most 128 bytes, says Microchip's library. So it can't calculate the HMAC of our 224 bytes, whether it counts or not.

### 5.2 Refill: match first, then the count

1. Read the count, twice. Both readings must be equal.
2. New match = the next multiple of 32 that is at least count + 10. The chip needs a multiple of 32.
3. Prove the owner key: Nonce (the chip sends a random number), then CheckMac with slot 4. If the chip says no here, it has another owner.
4. Write the new match: Nonce, GenDig with slot 7, encrypted Write. This must follow at once, because sleep deletes the proof.
5. Raise the count to match - 10.
6. Read both back and compare. If something went wrong on the way, the Key does it all once more.

Example: the right PIN brings the count to 23. The new match is 64, and the count is raised to 54. That leaves exactly 10 tries.

**Why not the other way round?** Microchip's documents say that the count can't go past the match. If the count went first, it would stop at the old match, and a power cut there would leave you with 0 tries. In our order a power cut between steps 4 and 6 leaves too many tries, never too few. The most is 41 (count 23, match 64).

**Chip life.** In daily use every refill moves the match by 32. The highest match is 2,097,120, so the chip lasts for about 65,000 unlocks. That is about 18 a day for 10 years. The PIN before Settings or Backup, a new PIN and a Restore each cost one of them too.

**Time.** Simulated chip, with the longest times from Microchip's table and without the PIN stretching in the STM32. Test P20 measures the real ones.

| One PIN try (bind) | Refill | Unlock with the right PIN, all of it | Take over a free chip (adopt) | Give it back (release) |
| :-: | :-: | :-: | :-: | :-: |
| 0.22 s | 0.29 s, at worst 1.15 s | 1.42 s | 1.67 s | 0.68 s |

### 5.3 Start of the Key: settle

At every boot the STM32 reads count and match. If there are more than 10 tries left, it raises the count until 10 are left. This needs no key, because it can only take tries away. It also runs when a refill fails without a power cut. More than 64 tries too many never come from our firmware. Then settle changes nothing, and there is no message. The next right PIN sets the normal value again.

### 5.4 Hand-over between two owners

A chip never goes straight from one vault to another. It always goes: old owner, factory key, new owner. Each step is a proof and a write, as in the refill. Slot 4 authorises the writes to slots 3 and 5, and slot 5 authorises the write to slot 4.

- **Take over (adopt):** new key into slot 5, then into slot 4, then refill.
- **Give back (release):** factory key into slot 4, then into slot 5, then refill.

**Why two slots for one key?** If the power fails while the chip writes a key slot, that slot can end up with a key that nobody knows. With only one slot that allows its own replacement, nobody could ever write the match again, and the PIN would be dead after the last tries. With two slots, the other one still has a known key, and the write can be done again.

**The order is important too.** Slot 4 decides who the owner is. In this order, when slot 4 has your key, slot 5 has it already. So the public factory key can't stay behind in slot 5 without anyone noticing. If a hand-over is cut, the next right PIN (or the words) finishes it.

### 5.5 All situations

| Situation | What the firmware does | What you have to know |
| :--- | :--- | :--- |
| New vault | Asks first if the chip is set up, locked and free. Then PIN and words. It writes the vault to flash and then takes the chip over. If that fails, it tries to give the chip back and erases the vault | A power cut after the vault is written is no problem: the next right PIN takes the chip over |
| `WIPE ALL` in Settings | Erases the vault, checks that, then gives the chip back. Never the other way round: a free chip answers any number of PINs, so no vault may be there | Keep the words until you see `WIPED` without `KEEP WORDS` |
| Wipe after 10 wrong PINs | The vault is closed, so the STM32 has no owner key. The chip stays with the old vault, and the screen says `KEEP WORDS` | Restore of the same vault: works as always. New vault or another vault: the Key asks for the old words once |
| Restore of the same vault, or on a blank Key with a free chip | The chip already belongs to the restored vault, or to nobody. No old words needed | Nothing |
| Restore over another vault | The PIN in front of the Restore closes the old vault. After `REPLACE?` the Key asks for the words of the old vault, and for now it only checks them: the chip keeps its owner. Then the new PIN. Right before the restored vault is written, the chip goes to the factory key, and right after it to the new owner | Stop, or an error: the old vault is still there and has its chip. A power cut in between: the next right PIN or the words finish it. Without the old words: `WIPE ALL` first (section 1) |
| Second Key with the same vault | The Restore on the second Key takes over that Key's own chip | Each Key has its own 10 tries |
| New PIN | Uses one try and refills. Erases the older vault headers | An old PIN does not work on a flash copy that is made later |
| Forgotten PIN | The words open the vault, refill the chip and clear the strikes of the STM32. The Key then asks for a new PIN right away | Nothing to restore |
| Replaced chip | The new chip needs the bench setup (E4) first. The words open the vault. Then `NEW CHIP?`, `YES`, and a new PIN | The old PIN can never work again, because the old slot 2 is gone. Don't try it: 10 tries wipe the vault |
| Dead chip | Only the words open the vault. The new PIN says `NOT SAVED` / `CHIP ERROR`. Until the Key locks you can still make a Backup. No Restore on this Key | Make that Backup. Then replace the chip, or restore on another Key |

**What it costs.** If the chip was not handed back and the words of the old vault are lost, this chip can't be used for a new vault. It has to be replaced. Roshan accepted this on 2026-12-13 (D5a). A reset key in the STM32 would avoid it, but a thief could read that key too.

## 6. What an attacker can and can't do

A PIN has 10 presses with 6 symbols. That is 60,466,176 PINs. 10 guesses find a random PIN with a chance of about 1 in 6 million. All numbers here need the hard-stop tests of section 8 to pass.

| The attacker has | What he gets |
| :--- | :--- |
| Only the buttons | 10 tries, then the vault is wiped |
| The Key, everything in the STM32, and the wires to the chip | 10 guesses, minus the wrong tries since the last right PIN. Resetting the STM32 counter or writing an old flash image back does not help |
| The same, and he takes the Key right after a refill was cut | At most 41 guesses. This stays so until our firmware boots the next time, and he will not let it boot |
| Two Keys with the same vault | 20 guesses, 10 on each |
| The Key for an hour, and he puts in another ATECC608B | Your next PIN, but only if you say `YES` at `NEW CHIP?`. If he keeps your chip and a flash copy: the 10 guesses from above |
| A Backup file | Nothing without the 24 words. The PIN part and `cm_link` are zero in it |
| The wires, but he only wants to do damage | He can use up the tries. You then need the words. He can't read anything with that |

**Known and accepted.** These attacks work, and this design does not stop them:

1. **Recording first, theft later.** Someone records the bus during one correct unlock, puts the Key back, and later reads out the STM32. He opens the vault with **no guess at all**, because `stretched` and `bound` go over the bus in clear. A new PIN makes an old recording useless for this.
2. **The same recording as a refill.** It also has the proof of that unlock in it. The proof belongs to one random number of the chip. If the chip accepts a SHA result in TempKey as "random", the thief can rebuild that number and play the proof back. Then he can refill for as long as the chip belongs to the same 24 words, also after a new PIN. The counter of the chip ends at 2,097,151 in its whole life, so at most about 2.1 million guesses are possible. That is about 3.5 % of all PINs with 10 presses. Test P28b shows if the real chip allows it. We found no config bit that forbids it. The simulator assumes that it works. If it does, a later firmware may close it with a counter in the proof (test P28c), also on a chip that is already locked.
3. **Recording of a setup, a Restore or a `YES` at `NEW CHIP?`.** The write keys are public, so the recording gives the new owner key away. With it he can refill the chip for ever.
4. **A device in the middle of the bus** (an interposer) during an honest unlock. It sees the answer to the right PIN, as in point 1. It can say "refused" to the refill: the STM32 then does a new take-over, and the device learns the owner key. It can also write its own match in place of ours. The Key reads the match back and writes it again, so one such write is repaired. If the device stays and does it every time, the refill fails and you see `PIN CHIP`. If it also changes what the Key reads back, the Key notices nothing.
5. **A fake chip that lies about its serial number.** The Key asks `NEW CHIP?` only when the serial number is another one. A device that gives the old number gets your next new PIN without a question. Any device in the place of the chip also sees the `stretched` value of each PIN that you try on it.
6. **A bad chip from the start.** The first setup and a Restore trust the chip that is there. So do the bench setup (E4) yourself, and write down the serial number.
7. **Short windows with a free chip.** In a Restore a vault is in the flash for a moment while the chip has the factory key: about 2.3 s when the Restore replaces another vault, about 1.8 s on a blank Key (simulated chip, slowest times). If the power fails there, it stays like this until the next right PIN or the words. A new vault has such a moment too, but there is nothing in it yet.
8. **Old flash copy and `WIPE ALL`.** Slot 2 keeps its secret for life. Someone who has an old flash copy and gets the Key after `WIPE ALL` can guess on that copy without a limit. A new vault on the Key ends that: then it is 10 tries for both together.
9. **A laboratory with lasers.** Researchers have read secrets out of the 508A, the 608A and the 608B on an opened chip. The counter does not help then.

Points 1 to 5 need the open case twice, or a device hidden inside. Against that we have only the case: seals, potting, and I2C on inner layers of the final board ([security_report.md](security_report.md) F9).

**Also good to know.** If the power fails after a right PIN and before the refill, that try is gone. After 10 of these in a row, without one complete unlock, the chip limit is reached and you need the words. If the power fails even earlier, before the STM32 has cleared its strike, the STM32 counts it as a wrong PIN, and 10 of these wipe the vault. That rule is older than this feature.

## 7. IO protection does not hide the HMAC answer

The first version of this file said that IO protection could encrypt the answer of the chip on the bus. **That was wrong.** IO protection covers only the commands ECDH, KDF, Verify and SecureBoot. The answer to our HMAC always goes over the bus in clear. We still switch it on, for one reason: only then does the chip obey the setting that KDF results must stay in the chip. The IO key in slot 6 is random and is thrown away, because nobody ever needs it.

## 8. What is proven, and what must be measured

### 8.1 Proven on a simulated chip only

The host tests (`ctest`, see [firmware/vault/README.md](../../firmware/vault/README.md)) cover this:

- `shared_test_sim_atecc608`: a simulated ATECC608B, written byte by byte from the fact sheet and not from our driver, with switches for the points that we don't know.
- `bringup_test_atecc_setup`: the bench commands with a power cut and a disturbed answer at every command. The spare test on 73 kinds of chips: 18 harmless ones must pass, 4 must end in `NOT DONE`, and 51 bad ones must fail in the right tests. `bringup_test_lock_callers`: nothing else in the firmware can lock a chip.
- `bringup_test_atecc_cuttest`: `atecc cuttest` with a power cut at every command, a second cut in the repair, and a chip where a cut write damages another slot too.
- `vault_test_atecc_limit`: the commands on the bus, compared with values from Microchip's library. Then the refill and the hand-overs with one bus fault or one power cut at every transfer.
- `vault_test_pin_limit_stack`, `_cuts`, `_noise`: the vault, the flash and the simulated chip together. 10 guesses with a reset STM32 counter, 41 after the worst cut, an attacker who mixes flash images and chip commands at random, a device in the middle, power cuts at every step of every flow, a bad joint in the I2C wires, and the table in section 8.3.
- `vault_test_chip_swap`, `_storage`, `_restore`, `_app`, `_app_monkey_chip`: another chip and a damaged link, the strike log, the Restore and the screens of section 1, with a simple stand-in for the chip. The last one presses random buttons while the chip fails or is swapped.

This shows that the firmware does what we planned. It does **not** show that a real chip behaves like the simulated one. The Key app with all of this uses 90,700 of 122,880 bytes of flash, the release app 88,500 (built on 2026-12-22, all images in [firmware_toolchain.md](../firmware_toolchain.md) section 2).

### 8.2 To measure on a spare chip

`atecc sparetest` runs 27 tests with one command. On the simulated chip it uses 448 counts and takes a bit more than a minute (66 s with the longest command times). The setup before it (`atecc setup data`) takes about 11 s and leaves the count at 54. At the end the chip has the factory key and 10 tries again.

**Always send the output. The last line says what to do:**

- `OK every test passed`: comes only if every test ran and passed. Then do P17 and CUT by hand (below).
- `HARD STOP: lock no real chip with this plan`: the chip has a hole that this plan does not close. It also comes when the tool can't bring the chip back to the factory key and 10 tries.
- `HARD STOP: lock no real chip yet`: only tests with a `*` in the table failed. For these, table 8.3 also knows chips that are safe. Maybe only the firmware has to change. Keep the chip.
- `NOT DONE`: no hole was found, but at least one test got no clear answer. That says nothing against the chip. Run it again, then send the output. Lock no real chip yet.
- `... failed that are no hard stop`: find out why first.

If an answer is missing, the tool runs that test a second time by itself. So one bad contact does not decide anything.

| Test | What it shows | What a FAIL means | Hard stop |
| :--- | :--- | :--- | :-: |
| **P1** | One HMAC on slot 2 costs one count, at the start, however it is ended | All numbers here are wrong. If it is always 2: `kCountsPerTry` = 2 is the fix (10 tries, at most 25 guesses after a cut refill). The tool follows by itself | Yes* |
| **P2** | The last try answers, the next one is refused, and the count stays | There is no limit | Yes* |
| **P3** | The Counter command can't raise the count past the match | The refill order rests on it. If P23 passes, the limit still holds | Yes* |
| **P4** | A blank, zero or half-written match is refused. The low 5 bits don't count. A good match repairs it | One cut refill could remove the limit | Yes* |
| **P5** | One start gives one answer. The HMAC state can't be read or written | One count could buy many answers | Yes |
| **P6**, **P6b** | KDF, MAC, GenDig, CheckMac and AES with slot 2 count or are refused, and are refused at the match. No KDF result leaves the chip. P6b: the same for a slot number with extra high bits | A second way to use slot 2. For KDF: if P24 passes, the limit still holds, because KDF can't calculate our 224-byte value | Yes* |
| **P7** | UpdateExtra can't lower the count | Anybody could give himself new tries | Yes |
| **P26** | The write keys in slots 7 and 1 open once, after the right proof and a Nonce. Not without, not with a wrong one or the one for the other slot, not twice, not after sleep | Anybody could write the match. If the line says `no hole`: the proof gets lost too early, and our firmware can't refill | Yes* |
| **P27** | The MAC command does not work with slots 4 and 5, also not with 6 slot numbers that only look like them (`0014`, `8005` and so on). The line also says what SHA HMAC does with them, for information | The chip would make the proof for a thief | Yes |
| **P28** | Nothing but a proof with the owner key opens the write keys. Tried on both pairs: an old proof in 4 ways, a proof with TempKey in place of the key (CheckMac modes 02, 03, 06 and 07, also after GenDig over the owner slot), and the Verify command. After each one the tool also sends the write itself | An old recording, or nothing but the serial number, gives refills without end | Yes |
| **P28b** | Information: the same with the old random number rebuilt by SHA or Nonce, and with a value of our choice from ECDH | `WORKS` is the known limit of section 6, point 2 | Value |
| **P28c** | Information: would the chip take a proof with Counter 1 in it? An old one would be worth nothing after the counter has moved. Our firmware does not use this | `works` means: a later firmware could close the known limit of P28b this way | Value |
| **P29** | The first random number after a sleep is always a new one (3 sleeps, Nonce modes 00 and 01) | Somebody who recorded one unlock waits for the same number and sends the old proof again | Yes |
| **P8** | Writes to slots 3, 4 and 5 are refused with no or a wrong proof, a wrong check value, a wrong write key, in clear, or with zone byte `82`. Without a good proof the tool sends the write although GenDig was refused | Whoever can write slot 3 owns the limit | Yes |
| **P8b** | Forged writes without a proof are refused: GenDig over all slots and zones, or a KDF over the write key, with a TempKey that the attacker knows | The hole of section 3 is still open | Yes |
| **P8c** | Information: does the mark stay after Nonce `0x8000`? | `ReqAuth is needed` means that the hole of section 3 is real on this chip, and closed | Value |
| **P25** | The proof for one write key does not write the slots of the other. Hand-over and back works | A torn write could not be repaired, or a slot could replace itself | Yes |
| **P11** | A start that is broken off by sleep costs a count too | Send it | No |
| **P13** | A higher match makes a refused chip work again | The words could not free the chip after `CHIP LIMIT` | Yes |
| **P15** | The chip's HMAC of 0, 32, 64, 65 and 224 bytes is the normal HMAC-SHA256 | Repair the driver first | No |
| **P20** | The real times. All steps are shorter than the time the chip stays awake | Change the times in the driver | No |
| **P22** | Information: KDF with slot 2, then an HMAC with its result | No FAIL possible | Value |
| **P23** | Slot 2 stays shut when the count is above the match | One extra count could open slot 2 again | Yes* |
| **P24** | Our 224-byte message costs the same as a short one, and is refused at the match | `kCountsPerTry` must get the real cost first | Yes* |
| **P14** | No secret slot can be read. No other command writes to slots 1 to 7 or to the counter | A stranger could read or replace a key. If slot 2 was overwritten, the tool says so: never use that chip for a vault | Yes |
| **P18** | No slot can be locked alone | A stranger could freeze the match for ever. It is damage, not a leak | No |

**How to read the output.** The answers with which the chip refused stand at the end of the line in `[ ]`: `0f` = not allowed, `01` = wrong key, `03` = can't parse. **`03` is never a pass.** It means that our packet was wrong, so the rule was not tested. The tool then says `NOT TESTED`. There are only two exceptions: a slot number that does not exist, and in P8 the encrypted write without its check value, which has a wrong length. There `03` is the right answer. A line with `! ACCEPTED` names something that the chip took although it must not. `! not tried` names an attack that our own tool could not carry out. That is no PASS either.

**`00` in P28.** On a good chip, CheckMac says yes to a proof with TempKey in place of the key: the response is right, everybody can work it out. What counts is that nothing opens after it. If the chip says `01` there, our formula is wrong, and the line becomes `NOT TESTED`.

**Compare two chips.** `atecc plan`, `atecc setup config` and `atecc sparetest` print a CRC (check number) of all settings that must be the same in every chip. For this plan it is `0x8aa5`. The spare chip and the real one must show the same number. `atecc setup config` wants this number as its last word (`8aa5` or `0x8aa5`). Without it, or with another one, it writes nothing. So an old image can't lock an old plan by mistake. `atecc setup data` needs only the serial number: it compares every one of these settings in the chip with the plan.

**By hand.** The tool prints these as `HAND`.

Do these two before a real chip is locked:

- **P17:** `atecc plan` on every untouched chip. Our expected bytes come from two blank 608A chips. If a byte is unexpected: lock nothing and send the output.
- **CUT:** `atecc cuttest`, only on a spare chip that has passed the spare test. It is in the normal image and can't lock anything. It writes slots 3, 4 and 5 again and again: to a test owner and back, with the same code as the Key. You pull the supply about 30 times. The reason: after a cut the firmware repairs a half-written slot with the help of another slot. That works only if a cut write never damages a second slot, and no data sheet promises that. Steps: [bringup_plan.md](../bringup_plan.md) section 4.4.
  - Each start first says what it has found, for example `slot 4 half written`. Then it repairs the chip and checks slots 2, 4 and 5 and the 10 tries.
  - `ERR slot 2 has CHANGED`, or an `ERR` that stays when you start it again: lock no real chip, keep this one and send the output.
  - Wear: one start writes a slot at most 302 times. 30 starts are about 9,000 writes, and the chip is made for 400,000. One start uses about 32 counts, so 30 starts use about 1,000 of 2,097,151.

These are optional:

- **P9** (clear writes before the lock): `atecc setup data` has already done it, and the chip itself compared the contents before the lock.
- **P12** (cut the 3.3 V during HMACs; the count must never fall, write down jumps of more than 1): 3 extra counts in a cut are safe (section 8.3), and `atecc cuttest` shows the count at every start.
- **P19** (a Counter 0 that does not start at 0): not part of this plan.
- **VCC** (P1 while the supply voltage of the chip falls; each answer must have raised the count): needs a supply that you can turn down slowly. The chip counts before it answers (P1, P11), so a weak supply should cost an answer and not a count.

Older notes also name P10 (now `atecc setup data` refuses a chip that has already counted), P16 (now in P27) and P21 (gone: the bytes behind the match are zero).

### 8.3 If the real chip is different

From `vault_test_pin_limit_stack` (2026-12-22): the whole firmware on a simulated chip that differs in one point. "Guesses" is what a thief gets who has the whole STM32 and the wires, first after a normal unlock, then after the worst power cut in an unlock.

| If the chip ... | Guesses | After the worst cut | Result | Found by |
| :--- | :-: | :-: | :--- | :--- |
| is what we think | 10 | 41 | Safe | |
| counts the end of the HMAC too, or two at the start | 5 | 20 | Safe, but only 5 tries, and the screen counts wrong (`1 LEFT`, then `CHIP LIMIT`). With `kCountsPerTry` = 2: 10 and 25 | P1 |
| has no limit while the match is half written | 10 | no limit | **Unsafe.** One moment in the unlock is enough, and a restart does not repair it | P4 |
| counts on above the match, or adds 3 counts in a power cut, or does not count KDF, MAC, GenDig and the like | 10 | 41 | Safe | P3, P12, P6 |
| answers again above the match | 10 | 41 | Safe, as long as nothing brings the count up there | P23 |
| answers again above the match, and counts on above it or can jump there in a power cut | no limit | no limit | **Unsafe** | P23 with P3 or P12 |
| wants zeros behind the match, or drops the GenDig mark after Nonce `0x8000` | 10 | 41 | Safe. The first is so already, the second would close the hole of section 3 by itself | P8c |
| ignores ReqAuth, or takes the proof of any slot (slot 3 is readable, so anybody can prove that one) | no limit | no limit | **Unsafe** | P26, P8b |
| takes one proof twice | 10 | 41 | Safe, because the Key puts the chip to sleep after each refill | P26 |
| takes it twice and keeps it in sleep | no limit | no limit | **Unsafe** | P26 |
| takes a SHA result as a random number | 10 | 41 | Safe, if nobody recorded the bus | P28b |
| the same, and somebody recorded an unlock before | no limit | no limit | **Unsafe.** Known limit, section 6 point 2 | P28b |
| is 20 % or 40 % slower than its table | 10 | 41 | Safe. It still works at 60 % | P20 |
| opens the write keys after a proof without the owner key, or after Verify | no limit | no limit | **Unsafe** | P28 |
| makes the proof itself for a slot number that only looks like slot 4 or 5 | no limit | no limit | **Unsafe** | P27 |
| takes a write after a refused GenDig, with zone byte `82`, or after a KDF over the write key | no limit | no limit | **Unsafe** | P8, P8b |
| gives the same random number again after a sleep, and somebody recorded an unlock before | no limit | no limit | **Unsafe** | P29 |
| damages a second slot when a write is cut | 10 | 41 | Safe against guessing, but the chip can be lost, and with it the vault on this Key. The 24 words bring the vault back on a new chip | CUT |

The last five rows were added on 2026-12-22 and are not from that test. They are worked out from the simulated chips of the spare test and of the cut test: on the first four somebody without the owner key can write the match, on the last one no try is won.

## 9. What changed from the first version, and why

| First version | Now | Reason |
| :--- | :--- | :--- |
| Refill: raise the count, then write the match | Match first, then the count | The count can't go past the match, so the old order could get stuck |
| Owner key from the vault key | From the 24 words and the serial number, with `cm_link` in the header | A wipe erases the vault key. The words alone could never have freed the chip |
| Random factory key in the STM32 | Public factory key | It protected nothing, and one erase of the STM32 would have ruined the chip |
| One key slot that allows its own replacement | Two key slots that allow each other's replacement | A power cut during the write could have killed the chip |
| HMAC of 32 bytes | HMAC of 224 bytes | The KDF command could have been a way around the limit |
| Byte 72 not set, 84 and 85 checked for ever | Byte 72 = `F0`, 84 and 85 checked only before the lock | A special KDF rule is off. A stranger can't make a good chip look wrong |
| The owner key is the write key of slots 3, 4 and 5. Changing bytes behind the match | Public write keys that the chip opens only after a proof of the owner key (ReqAuth). Zeros behind the match | Anybody could have forged a match (section 3). With public write keys the changing bytes hide nothing |
| `cm_link` without a check, and a new chip was taken over after the words | `cm_link` v2 with a check value and the serial number, and the question `NEW CHIP?` | A thief could have put in a chip whose secret he knows |
| The words of the old vault freed the chip at once | They are only checked. The chip changes hands right before the restored vault is written | A Restore that was stopped left the old vault with a free chip |
| A silent chip cost a strike | No strike | A chip with a fault must not wipe your vault |
| Old headers stayed in flash after a new PIN | They are erased | An old PIN could still have opened a flash copy |
