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

| Screen | What it means | What to do |
| :--- | :--- | :--- |
| `10 TRIES` (lock screen, `ENTER PIN`) | Tries left. The Key shows the smaller number of the two counters | Nothing |
| `CHIP LIMIT` / `24 WORDS` | The chip has no tries left. Your PIN was not checked, and this was not counted as a wrong PIN | Press Up and Down together for the menu, pick `24 WORDS`, type them. You then have 10 tries again, and the Key asks for a new PIN |
| `PIN CHIP` / `n LEFT` | The vault is open, but the chip did not get its 10 tries back | Press Enter to go on. The next right PIN tries it again. If you see it every time, the chip has a fault or is worn out: make a Backup while the PIN still works |
| `OLD VAULT` / `24 WORDS` | The chip still belongs to another vault: the one that was on this Key before, or the one that a Restore is about to replace | Type the 24 words of that **old** vault. The Key then goes on with the new vault or the Restore. If you don't have them, but the old vault is still there and you know its PIN: Settings, `WIPE ALL`, then Restore on the blank Key |
| `WRONG` / `WORDS` after that | These are not the words of the old vault | Type them again. A wrong set of words costs nothing |
| `WIPED` / `KEEP WORDS` | The vault is erased, but the chip was not handed back | Keep the words of the erased vault. The next new vault can ask for them once |
| `SETUP FAIL` / `KEEP WORDS` | The chip had an error in the setup. No vault was made, but the chip may already belong to the words you just wrote down | Keep that paper and start `NEW VAULT` again. If it asks for the `OLD VAULT`, type those words |
| `CHIP` / `NOT SET UP` | The chip is not set up and locked as planned. Shown at `NEW VAULT`, before the PIN and the words, and in a Restore | It must go through bring-up E4 first |
| `CHIP ERROR` | The chip does not answer, or it is worn out | Try again. Then check `U12` and its I2C wires |
| `RESTORED` or `PIN SAVED`, with `CHIP ERROR` | It worked and the vault is open, but the chip did not get its 10 tries | Same as `PIN CHIP` |
| `NOT SAVED` / `CHIP ERROR` | The chip gave no answer, so the new PIN does not count. The old one still does | Try again. After the 24 words the vault stays open, and until the Key locks nothing asks for a PIN: try `NEW PIN` in Settings again, or make a Backup |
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
- **Refill:** after a right PIN the STM32 writes a higher match. The chip accepts that only from the holder of the **owner key** (test P8), and the owner key is made from the 24 words.

So a thief can use up the tries that are there, but he can't make new ones. Other hardware wallets use the same functions of this chip (Foundation Passport describes it in its security document).

## 3. Slot plan and config bytes (permanent)

The code is `firmware/shared/include/knd/drivers/atecc608_plan.hpp`.

| Slot | Content | Who can read it | Who can write it after the lock |
| :-: | :--- | :--- | :--- |
| 2 | `S_bind`: 32 random bytes, made once in the chip setup | Nobody | Nobody, never |
| 3 | The match: 32-bit number, the same number again, then 24 spare bytes that the chip should ignore (test P21, section 5.2) | Everybody | Who has the key in slot 4 (encrypted write) |
| 4 | Owner key | Nobody | Who has the key in slot 5 (encrypted write) |
| 5 | Owner key, the same key once more | Nobody | Who has the key in slot 4 (encrypted write) |
| 6 | IO protection key: random, known to nobody (section 7) | Nobody | Nobody |
| 0, 1, 7 to 15 | Random, known to nobody | Nobody | Nobody |

Slots 4 and 5 have no use limit. As far as we know, the chip answers HMACs with these keys to anybody, as often as he asks. So nothing here may depend on such an HMAC being secret.

These are all the config bytes that the setup writes, 68 of 128. Values are in hex, in the order in which they are in the chip.

| Offset | Bytes | Meaning |
| :--- | :--- | :--- |
| 18 | `31` | CountMatch: on, the match is in slot 3 |
| 20 to 23 | `8F 8F 8F 8F` | SlotConfig of slots 0 and 1: secret, never writable |
| 24, 25 | `AF 8F` | Slot 2 (0x8FAF): secret, limited use, never writable |
| 26, 27 | `0F 44` | Slot 3 (0x440F): readable, encrypted write with the key in slot 4 |
| 28, 29 | `8F 45` | Slot 4 (0x458F): secret, encrypted write with the key in slot 5 |
| 30, 31 | `8F 44` | Slot 5 (0x448F): secret, encrypted write with the key in slot 4 |
| 32 to 51 | `8F 8F`, ten times | Slots 6 to 15: secret, never writable. From the factory, slots 8 to 14 are open to everybody, and slots 7 and 15 use the same Counter 0 |
| 72 | `F0` | KdfIvLoc: switches off a special rule of the KDF command (KDF: a second way to calculate with a key). We never use that rule |
| 90, 91 | `02 68` | ChipOptions (0x6802): IO protection on with the key in slot 6, KDF results must stay in the chip |
| 96 to 103 | `1C 00`, four times | KeyConfig of slots 0 to 3: not an elliptic-curve key, and nobody can lock the slot alone |
| 104 to 107 | `5C 00 5C 00` | Slots 4 and 5: the same, plus ReqRandom. The chip must add its own random number to a write, so that a recorded write should not work twice |
| 108 to 127 | `1C 00`, ten times | Slots 6 to 15: the same as slots 0 to 3 |

The setup does not write these bytes, but it needs them to have their factory value: 16 (`C0`, the I2C address 0x60), 17, 19, 68 to 71, 73 to 83 and 92 to 95 (all `00`), 88 and 89 (`FF`). Before the lock it also checks that both counters are 0, that bytes 72, 84 and 85 are `00`, and that the chip is unlocked (86 and 87 are `55`). After the lock, 84 and 85 are not checked any more: anyone on the bus may change them once, and they mean nothing in our setting.

**This is permanent.** After the config lock no byte of this table can ever change. After the data lock slot 2 can't change either. A chip with a wrong setting can't be repaired. It has to be replaced.

## 4. Keys

| Key | How it is made | Where it is |
| :--- | :--- | :--- |
| Root | `HMAC(backup key, "KND-ATECC-CM-v1")`. The backup key is the 256-bit number behind the 24 words | Only in RAM, for a moment |
| Owner key | `HMAC(root, "KND-ATECC-OWNER-v1" \|\| serial number of the chip)` | Slots 4 and 5 of a chip that belongs to a vault |
| Factory key | `SHA256("KND-ATECC-FACTORY-v1" \|\| serial number of the chip)` | Slots 4 and 5 of a free chip |
| `cm_link` | `root XOR HMAC(vault key, "KND-CM-LINK-v1" \|\| salt)` | Vault header in the STM32 flash |

- **The root comes from the 24 words, not from the vault key.** The vault key is random and a wipe erases it. With the words you can always free the chip, also after a wipe.
- **One owner key per chip.** The serial number is part of it. Two Keys with the same words have different owner keys.
- **The factory key is public.** Anyone can calculate it from the serial number. It means "this chip is free". It does not have to protect anything, because there is no vault yet. A secret factory key would have to be stored in the STM32. One erase of the STM32 would then lose it and ruin the chip.
- **`cm_link` lets a PIN unlock do the refill.** You don't type the words then, so the header keeps the root, hidden with the vault key. Without the vault key it is useless. A Backup file never contains it (it is set to zero). Unlocking with the words writes it again if it is missing or wrong.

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
3. Write the new match (encrypted, with the owner key). The 24 spare bytes behind it are the start of `SHA256("KND-ATECC-FILL-v1" || owner key || random number of the chip)`.
4. Raise the count to match - 10.
5. Read both back and compare.

Example: the right PIN brings the count to 23. The new match is 64, and the count is raised to 54. That leaves exactly 10 tries.

**Why the spare bytes are not zeros.** The match can be guessed. A device in the middle of the bus that knows the whole block could calculate the key of this one write and send its own match. A plain hash and not an HMAC, because slot 4 gives an HMAC with the owner key to anybody.

**Why not the other way round?** Microchip's documents say that the count can't go past the match. If the count went first, it would stop at the old match, and a power cut there would leave you with 0 tries. In our order a power cut between steps 3 and 5 leaves too many tries, never too few. The most is 41 (count 23, match 64).

**Chip life.** In daily use every refill moves the match by 32. The highest match is 2,097,120, so the chip lasts for about 65,000 unlocks. That is about 18 a day for 10 years. The PIN before Settings or Backup, a new PIN and a Restore each cost one of them too.

**Time.** On the simulated chip, with the slowest times from Microchip's table, an unlock with the right PIN takes about 1.3 s, plus the PIN stretching in the STM32. The real times are test P20.

### 5.3 Start of the Key: settle

At every boot the STM32 reads count and match. If there are more than 10 tries left, it raises the count until 10 are left. This needs no key, because it can only take tries away. It also runs when a refill fails without a power cut.

More than 64 tries too many never come from our firmware. Then settle changes nothing, and there is no message. The next right PIN sets the normal value again.

### 5.4 Hand-over between two owners

A chip never goes straight from one vault to another. It always goes: old owner, factory key, new owner.

- **Take over (adopt):** new key into slot 5, then into slot 4, then refill.
- **Give back (release):** factory key into slot 4, then into slot 5, then refill.

**Why two slots for one key?** If the power fails while the chip writes a key slot, that slot can end up with a key that nobody knows. With only one slot that allows its own replacement, nobody could ever write the match again, and the PIN would be dead after the last tries. With two slots, the other one still has a known key, and the write can be done again.

**The order is important too.** Slot 4 decides who the owner is. In this order, when slot 4 has your key, slot 5 has it already. So the public factory key can't stay behind in slot 5 without anyone noticing.

If a hand-over is cut, the next right PIN (or the words) finishes it.

### 5.5 All situations

| Situation | What the firmware does | What you have to know |
| :--- | :--- | :--- |
| New vault | Asks first if the chip is set up, locked and free. Then PIN and words. It writes the vault to flash and then takes the chip over. If that fails, it tries to give the chip back and erases the vault | A power cut after the vault is written is no problem: the next right PIN takes the chip over |
| `WIPE ALL` in Settings | Erases the vault, checks that, then gives the chip back. Never the other way round: a free chip answers any number of PINs, so no vault may be there | Keep the words until you see `WIPED` without `KEEP WORDS` |
| Wipe after 10 wrong PINs | The vault is closed, so the STM32 has no owner key. The chip stays with the old vault | Restore of the same vault: works as always. New vault or another vault: the Key asks for the old words once |
| Restore of the same vault, or on a blank Key with a free chip | The chip already belongs to the restored vault, or to nobody. No old words needed | Nothing |
| Restore over another vault | The PIN in front of the Restore closes the old vault. After `REPLACE?` the Key asks for the words of the old vault, and for now it only checks them: the chip keeps its owner. Then the new PIN. Right before the restored vault is written, the chip goes to the factory key, and right after it to the new owner | Stop, or an error: the old vault is still there and has its chip. A power cut in between: the next right PIN or the words finish it. Without the old words: `WIPE ALL` first (section 1) |
| Second Key with the same vault | The Restore on the second Key takes over that Key's own chip | Each Key has its own 10 tries |
| New PIN | Uses one try and refills. Erases the older vault headers | An old PIN does not work on a flash copy that is made later |
| Forgotten PIN | The words open the vault, refill the chip and clear the strikes of the STM32. The Key then asks for a new PIN right away | Nothing to restore |
| Replaced chip | The new chip needs the bench setup (E4) first. The words open the vault and take the new chip over, then the Key asks for a new PIN | The old PIN can never work again, because the old slot 2 is gone. Don't try it: 10 tries wipe the vault |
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
| A Backup file | Nothing without the 24 words. The PIN part and `cm_link` are zero in it |
| The wires, but he only wants to do damage | He can use up the tries. You then need the words. He can't read anything with that |

**Known and accepted.** These attacks work, and this design does not stop them:

1. **Recording first, theft later.** Someone records the bus during one correct unlock, puts the Key back, and later reads out the STM32. He opens the vault with **no guess at all**, because `stretched` and `bound` go over the bus in clear. A new PIN makes an old recording useless.
2. **Recording of a setup or a Restore.** The new owner key is sent under the public factory key, so the recording gives it away. With it he can refill the chip for ever.
3. **A device in the middle of the bus** (an interposer) during an honest unlock. It can say "refused" to the refill. The STM32 then does a new take-over under the public factory key, and the device learns the owner key. It can also lie about the count.
4. **Short windows with a free chip.** In a Restore a vault is in the flash for a moment while the chip has the factory key: about 2.0 s when the Restore replaces another vault, about 1.6 s on a blank Key (simulated chip, slowest times). If the power fails there, it stays like this until the next right PIN or the words. A new vault has such a moment too, but there is nothing in it yet.
5. **Old flash copy and `WIPE ALL`.** Slot 2 keeps its secret for life. Someone who has an old flash copy and gets the Key after `WIPE ALL` can guess on that copy without a limit. A new vault on the Key ends that: then it is 10 tries for both together.
6. **A laboratory with lasers.** Researchers have read secrets out of the 508A, the 608A and the 608B on an opened chip. The counter does not help then.

Points 1 to 3 need the open case twice, or a device hidden inside. Against that we have only the case: seals, potting, and I2C on inner layers of the final board ([security_report.md](security_report.md) F9).

**Also good to know.** If the power fails after a right PIN and before the refill, that try is gone. After 10 of these in a row, without one complete unlock, the chip limit is reached and you need the words. If the power fails even earlier, before the STM32 has cleared its strike, the STM32 counts it as a wrong PIN, and 10 of these wipe the vault. That rule is older than this feature.

## 7. IO protection does not hide the HMAC answer

The first version of this file said that IO protection could encrypt the answer of the chip on the bus. **That was wrong.** IO protection covers only the commands ECDH, KDF, Verify and SecureBoot. The answer to our HMAC always goes over the bus in clear.

We still switch it on, for one reason: only then does the chip obey the setting that KDF results must stay in the chip. The IO key in slot 6 is random and is thrown away, because nobody ever needs it.

## 8. What is proven, and what must be measured

### 8.1 Proven on a simulated chip only

The host tests (`ctest`, see [firmware/vault/README.md](../../firmware/vault/README.md)) cover this:

- `shared_test_sim_atecc608`: a simulated ATECC608B, written byte by byte from the fact sheet and not from our driver, with switches for the points that we don't know.
- `bringup_test_atecc_setup`: the bench commands with a power cut and a disturbed answer at every command, and the spare test on 27 kinds of bad chips. `bringup_test_lock_callers`: nothing else in the firmware can lock a chip.
- `vault_test_atecc_limit`: the commands on the bus, compared with values from Microchip's library. Then the refill and the hand-overs with one bus fault or one power cut at every transfer.
- `vault_test_pin_limit_stack`, `_cuts`, `_noise`: the vault, the flash and the simulated chip together. 10 guesses with a reset STM32 counter, 41 after the worst cut, an attacker who mixes flash images and chip commands at random, power cuts at every step of every flow, a bad joint in the I2C wires, and the table in section 8.3.
- `vault_test_storage`, `vault_test_restore`, `vault_test_app`: the strike log, the Restore and the screens of section 1, with a simple stand-in for the chip.

This shows that the firmware does what we planned. It does **not** show that a real chip behaves like the simulated one.

### 8.2 To measure on a spare chip

P1 to P20 are the numbers of the research notes. P8b and P21 to P25 came with the attack review. 20 of them run with one command, `atecc sparetest`. It prints the others as `HAND`: P9, P10, P12, P16, P17, P19 and VCC. For P10, P12 and VCC the lock image has no command of its own yet.

**After any FAIL: stop and send the output.** A hard stop means: we already know that no real chip may be locked with this plan.

| Test | Why it matters | Pass | If it fails |
| :--- | :--- | :--- | :--- |
| **P1** Counts for one HMAC on slot 2 | All numbers here assume one count per try | +1 at the start, +0 at the end, the same every time | **Hard stop.** If it is always 2, also when one of the two comes at the end: `kCountsPerTry` = 2 is the fix (10 tries, at most 25 guesses after a cut refill). The spare test then needs a change too: P2 and P21 leave one count, not one try, and P1 wants both counts at the start |
| **P2** Last try: count = match - 1, then one more HMAC | This is the limit itself | The first one gives a full answer. The second is refused (status `0F`), the count stays | **Hard stop** |
| **P3** Raise the count with the Counter command when count = match | It is the reason for the order in the refill | Refused, the count stays | **Hard stop.** If P23 passes, the limit still holds, but a stranger on the bus could run the counter to its end |
| **P4** Bad match: blank, two different copies, not a multiple of 32, lower than the count | A power cut while the chip writes slot 3 can leave such a value | HMAC is refused in every case | **Hard stop**: one cut refill could remove the limit |
| **P5** One start, then ask for the result twice. Save and load the HMAC state | One count could buy many answers | All refused | **Hard stop** |
| **P6** KDF, MAC, GenDig, CheckMac and AES with slot 2, below the match and at the match | A second way to use slot 2 | Each one counts or is always refused, and each is refused at the match. No KDF result leaves the chip | **Hard stop.** If P24 passes, the limit still holds, because KDF can't calculate our 224-byte value. Send the output before you decide anything |
| **P7** UpdateExtra, mode 2, with the values 0, 1 and 2 | Microchip's library says it can lower the limited-use counter | Refused, the count stays | **Hard stop** |
| **P8** Write to slot 3: correct, with a wrong MAC (check value), without a MAC, in clear, only 4 bytes, with the content of slot 3 as the key, and a recording after a new nonce (start number) | Whoever can write slot 3 owns the limit | Only the correct one works | **Hard stop** |
| **P8b** Slots 3, 4 and 5, with a nonce that the host picks: play a recorded write again, and **forge** a new one. To forge, the chip makes a secret session key with the owner key, and the test then puts a known value in its place | A replay could bring an old owner key back. A forged write needs no recording and no key at all: whoever can do that has no limit | All refused | **Hard stop** |
| **P9** Write a "never writable" slot in clear, between the two locks | The setup puts the secrets into the chip this way | Works | The setup stops half way. We need another way to load the slots |
| **P10** Is the limit already active between the two locks? | Only tells us what can be tested early | No pass or fail, write it down | Nothing to do |
| **P11** Start an HMAC and stop it with sleep, 5 times | A stopped try must cost a count too | At least +1 each time | Stop and send it |
| **P12** Power cut at random moments during the start | The count must survive that | Never lower. Sometimes +2 or more is normal | Lower: stop and send it |
| **P13** Write a higher match after a refusal | The only way back for you after `CHIP LIMIT` | The HMAC works again | **Hard stop**: the words could not free the chip |
| **P14** Write, DeriveKey, GenKey, PrivWrite and KDF with slots 2 to 6 as the target | A stranger could replace a key | All refused, slots 2 and 3 unchanged | **Hard stop** |
| **P15** HMAC of 0, 32, 64, 65 and 224 bytes, with the factory key | Shows that we use the command correctly | The same as a normal HMAC-SHA256 | Repair the driver first |
| **P16** HMAC with the NoMac bit set | Could close slot 2 a little more. Not part of the plan | Write it down | Nothing to do. It needs another config and one more chip |
| **P17** Read all 128 config bytes and the version of an untouched 608B | Our expected bytes come from two blank 608A chips | `atecc plan` finds no unexpected byte. The version ends in `03` | Lock nothing. Send the bytes, and we adapt the plan |
| **P18** Lock one slot alone with the Lock command | A stranger could freeze the match for ever | Refused | Stop and send it. It is damage, not a leak |
| **P19** Start value for Counter 0 in the config | Not used: our counter starts at 0 | Not needed | Nothing to do |
| **P20** Real times, also for 31 increments with pauses | After 0.7 s at worst the chip falls asleep and forgets its working memory | All below the limits in the driver | Change the times in the driver |
| **P21** Match block with bytes 8 to 31 not zero | Our refill fills them with changing values, against a device in the middle of the bus | Works like a block with zeros | **Hard stop** until the firmware writes zeros |
| **P22** KDF on slot 2 into the working memory, then an HMAC with that result | This was the way around the limit before the message had 224 bytes | No pass or fail, the tool prints the value | Nothing to do |
| **P23** HMAC while the count is higher than the match | One extra count could open slot 2 again | Refused | **Hard stop** |
| **P24** HMAC with 224 bytes | This is the real PIN try. The extra bytes must be free | The same counts as a short message. Refused at the match | **Hard stop** until `kCountsPerTry` has the real cost |
| **P25** Write slot 4 with its own key, and slot 5 with its own key. Then each with the key in the other slot, and one hand-over and back | The hand-over needs exactly this | With its own key refused, with the other one it works | **Hard stop** |
| **VCC** P1 while the supply voltage falls | A weak supply could give free answers | Each answer has raised the count | Stop and send it |

**Hard stops in one line:** P1 to P8, P8b, P13, P14, P21, P23, P24, P25. The tool prints `HARD STOP` when one of these fails or could not be run, and when it can't bring the chip back to the factory key and 10 tries.

One more test would be useful, and the tool does not have it yet: a KDF command with a 224-byte message. It must be refused, because the 128-byte limit is only known from Microchip's library.

### 8.3 If the real chip is different

From `vault_test_pin_limit_stack` (2026-12-22): the whole firmware on a simulated chip that differs in one point. "Guesses" is what a thief gets who has the whole STM32 and the wires, first after a normal unlock, then after the worst power cut in an unlock.

| If the chip ... | Guesses | After the worst cut | Result | Found by |
| :--- | :-: | :-: | :--- | :--- |
| is what we think | 10 | 41 | Safe | |
| counts the end of the HMAC too, or two at the start | 5 | 20 | Safe, but only 5 tries, and the screen counts wrong (`1 LEFT`, then `CHIP LIMIT`). With `kCountsPerTry` = 2: 10 and 25 | P1 |
| has no limit while the match is half written | 10 | no limit | **Unsafe.** One moment in the unlock is enough, and a restart does not repair it | P4 |
| counts on above the match | 10 | 41 | Safe | P3 |
| answers again above the match | 10 | 41 | Safe, as long as nothing brings the count up there | P23 |
| does both | no limit | no limit | **Unsafe** | P3, P23 |
| answers again above the match, and a power cut can add counts | no limit | no limit | **Unsafe** | P12, P23 |
| adds 3 counts in a power cut | 10 | 41 | Safe | P12 |
| does not count KDF, MAC, GenDig and the like | 10 | 41 | Safe | P6 |
| wants zeros behind the match | | | The Key does not work | P21 |
| lets a chosen nonce take the place of the session key | no limit | no limit | **Unsafe:** forged write | P8b |
| takes a SHA result as a random nonce | 10 | 41 | Safe, but **no limit** for someone who recorded a hand-over before | P8b |
| is 20 % or 40 % slower than its table | 10 | 41 | Safe. It still works at 60 % | P20 |

## 9. What changed from the first version, and why

| First version | Now | Reason |
| :--- | :--- | :--- |
| Refill: raise the count, then write the match | Match first, then the count | The count can't go past the match, so the old order could get stuck |
| Owner key from the vault key | From the 24 words and the serial number, with `cm_link` in the header | A wipe erases the vault key. The words alone could never have freed the chip |
| Random factory key in the STM32 | Public factory key | It protected nothing, and one erase of the STM32 would have ruined the chip |
| One key slot that allows its own replacement | Two key slots that allow each other's replacement | A power cut during the write could have killed the chip |
| HMAC of 32 bytes | HMAC of 224 bytes | The KDF command could have been a way around the limit |
| Byte 72 not set, 84 and 85 checked for ever | Byte 72 = `F0`, 84 and 85 checked only before the lock | A special KDF rule is off. A stranger can't make a good chip look wrong |
| Zeros after the match value, later an HMAC with the owner key | SHA-256 over a label, the owner key and a random number of the chip | A device in the middle of the bus knew the whole block and could have swapped the write for its own. The HMAC did not help: slot 4 gives it to anybody |
| The words of the old vault freed the chip at once | They are only checked. The chip changes hands right before the restored vault is written | A Restore that was stopped left the old vault with a free chip |
| IO protection hides the answer | It does not (section 7) | It was a mistake in the first version |
| A silent chip cost a strike | No strike | A chip with a fault must not wipe your vault |
| Old headers stayed in flash after a new PIN | They are erased | An old PIN could still have opened a flash copy |
