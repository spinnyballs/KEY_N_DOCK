# ATECC608B-enforced PIN try limit (D5 reopened)

Status: **design, not built.** Roshan reopened D5 on 2026-12-13: the secure element itself must limit PIN tries, so that reading out the STM32 no longer turns the ATECC608B into an open oracle (security_report.md F2, attack 8). The config zone is permanent once locked, so everything here is tried on the **spare chip first** at bring-up E4 (decision R2). Items marked **[verify]** depend on behaviour that is only fully described in the ATECC608B full datasheet (NDA) and must be confirmed on the spare before any chip on a real Key is locked.

## 1. What changes

Today: `PIN KEK = HMAC(bound, …)`, `bound = ATECC.HMAC(slot 2, PBKDF2(PIN, salt))`. Slot 2 answers any number of HMAC requests. The only try limit is the STM32 strike log.

New: slot 2 becomes a **limited-use key** tied to monotonic **Counter 0** and the **CountMatch** feature. The chip refuses to use slot 2 once Counter 0 reaches the match value. The match value can only be moved forward with an authorised (encrypted) write, and the key that authorises it is derived from the vault master key, which only a correct PIN (or the 24 words) produces. So:

- Each PIN try costs one count. After at most 10 tries without a correct PIN, slot 2 stops answering, **even if the attacker owns the STM32 and the I2C bus**.
- A correct PIN opens the vault, the STM32 derives the match key, and moves the match value 10 tries ahead.
- The STM32 strike log stays as it is (fail closed, wipe at 10). The chip limit is the backstop if the STM32 is broken.

The same pattern ships in other hardware wallets built on the ATECC608 (match count with a PIN-derived write key, attempts tied to Counter 0), so this is a known use of the part, not a new trick.

## 2. Slot plan (proposal for E4)

| Slot | Contents | Use | Write rule | Notes |
| :-: | :--- | :--- | :--- | :--- |
| 2 | `S_bind`, 32 B random, written once before data lock | HMAC only (`bind`) | Never | `IsSecret`, no read, **`LimitedUse = 1`** |
| 3 | Counter-match value (8 B: u32 LE twice, multiple of 32) | Read by the chip for CountMatch | **Encrypted write, WriteKey = slot 4** | Config byte `CountMatch = (3 << 4) \| 1` |
| 4 | `K_cm`, 32 B: the match write key | Authorises writes to slots 3 and 4 | Encrypted write, WriteKey = slot 4 (itself) | `IsSecret`, no read |
| 6 | `K_io`, IO protection key (optional, §5) | Encrypts outputs on the bus | Never | `ChipOptions.IOProtEn` |

`K_cm` is not stored on the Key. It is derived when the vault is open: `K_cm = HMAC(MVK, "KND-ATECC-CM-v1")`. Anyone who has the MVK (correct PIN, or the 24 words in a Restore) can rebuild it; nobody else can.

## 3. Flows

**E4 (once per chip, on the bench):** write the config above, lock config. Write `S_bind` (random), slot 3 = first match value, slot 4 = `K_cm0` (random, factory). Lock data. The STM32 keeps `K_cm0` in its device record **only until first setup**.

**First setup (new vault):** after the MVK is made, the STM32 writes slot 4 = `K_cm(MVK)` with an encrypted write authorised by `K_cm0`, checks it with a test write to slot 3, then erases `K_cm0`. From now on only the MVK can move the match value.

**PIN try:**
1. STM32 strike log: write strike first (unchanged).
2. `ATECC.HMAC(slot 2, PBKDF2(PIN))`. The chip counts this use on Counter 0 **[verify: limited use increments Counter 0 by itself; if not, slot 2 gets `ReqAuth` so the HMAC needs a fresh auth that the chip only gives after a Counter increment]**. If Counter 0 has reached the match, the chip refuses and the STM32 reports "chip limit reached" (same screen as 10 strikes).
3. Unwrap MVK. Wrong: `WrongPin`. Right: go on.
4. Derive `K_cm`, read Counter 0 = `c`. Burn counts until `c mod 32 = 22`, then write match = `c + 10` (a multiple of 32, as the chip requires). Record success in the strike log.

The alignment step means each good unlock can use up to 32 counts. Counter 0 stops at 2,097,151, so the chip lasts about **65,000 good unlocks** (18 a day for 10 years). Wrong tries cost 1 count each.

**Power cut between step 2 and step 4:** the count is spent and the match did not move. That is the same as a wrong try. Ten such cuts in a row reach the limit; the 24 words then fix it (below).

**Wipe (10 strikes, dead-man):** the vault is erased as today. The chip keeps `K_cm(old MVK)`.

**Restore with the 24 words:** the backup holds the same MVK, so the Key rebuilds `K_cm` and moves the match value forward again. A Key at the chip limit is recovered by a normal Restore.

**New 24 words (re-key, fix 12 in the report):** with the vault open, write slot 4 = `K_cm(new MVK)`, authorised by the old one, before the old MVK is dropped.

## 4. The cost: a fresh vault after a wipe needs the old 24 words

After a wipe, setting up a **brand-new** vault (new 24 words) needs the chip's current `K_cm`, which only the old MVK gives. So:

- Normal case (wipe, then Restore the same vault): no change.
- Abandon the old vault **and** lose its 24 words: the chip's slot 2 can never be unlocked again. That Key needs a new ATECC608B (about $1, reflow on `B.Cu`) or a new board.

This is the price of the chip not trusting the STM32. The alternative (a factory key in STM32 flash that can always move the match) puts the oracle straight back, because a dumped STM32 would hold that key. **Decision for Roshan (D5a):** accept this cost. Recommendation: accept; the 24 words are needed after a wipe anyway.

## 5. Bus tap (evil maid with the case open)

- **Output:** with IO protection (`ChipOptions.IOProtEn`, key in slot 6 and in the STM32), outputs on I2C are encrypted **[verify: which commands; if HMAC output is not covered, use the KDF command in HMAC/PRF mode, whose output is]**. This stops a passive tap from seeing `bound`.
- **Input:** the HMAC input `PBKDF2(PIN, salt)` still crosses the bus in clear. An attacker who taps one unlock **and** later reads the STM32 (for the salt and wrapped keys) can test PINs offline. This is the residual risk; it needs two physical attacks on the same Key and is covered by tamper evidence (F9) and the PCB fix (I2C on inner layers).

## 6. Firmware changes (after the spare passes)

- `drv::Atecc608`: add `counter(read/increment)`, `write_encrypted(slot, data, write_key)` (Nonce + GenDig + Write MAC, per CryptoAuthLib `atcab_write_enc`), `kdf` if §5 needs it. Unit tests against CryptoAuthLib's host-side vectors (`atcah_*`).
- `AteccBinder`: `bind()` unchanged for the caller; new `extend_limit(const uint8_t k_cm[32])` and `chip_tries_left()`. `IHardwareBinder` gains those two (sim binder in tests models the counter and match).
- `VaultSession::unlock`: after a good unwrap, derive `K_cm`, call `extend_limit`; on the chip refusing, return a new `Status::kChipLimit` (UI: same as wiped, "enter 24 words").
- `provision` / `finish_restore` / re-key: rotate or extend as in §3.
- `knd_bringup` E4 script: writes the config, prints it back, and refuses to lock unless it is byte-for-byte the planned one.

## 7. E4 test plan on the spare (before any other chip)

| # | Check | Pass |
| :-: | :--- | :--- |
| V1 | HMAC on slot 2 increments Counter 0 | Counter read before/after differs by 1 |
| V2 | At Counter 0 = match, HMAC on slot 2 is refused | Error status, no output |
| V3 | Plain write to slot 3 is refused; encrypted write with `K_cm` works | As expected |
| V4 | Match must be a multiple of 32; non-multiples refused or rounded | Note which |
| V5 | Slot 4 rotation (write new `K_cm` authorised by old) | Next write with old key refused |
| V6 | IO protection covers the bind output (HMAC or KDF) | Bus capture shows encrypted output |
| V7 | Power cut during each step | Never more than 10 tries without a good unlock |

Only when V1–V7 pass is the same config locked on board A, then on a real Key.
