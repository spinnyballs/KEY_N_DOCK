# Frozen Wire Protocols & Vault Flash Layout (Rev 0.1)

This specification defines the exact byte-level contracts shared across the three C/C++ firmware targets (`STM32L431CCT6` Vault, `nRF52840` Comms, `RP2040` Dock). All multi-byte integers are **little-endian**.

---

## 1. STM32L431CCT6 Flash Memory Map (`256 KB`, `128 × 2 KB` Pages)

Base address: `0x0800_0000` – `0x0803_FFFF`.

| Region | Address Range | Pages | Size | Purpose |
| :--- | :--- | ---: | ---: | :--- |
| **Vault Firmware** | `0x0800_0000 – 0x0801_DFFF` | `0..59` | `120 KB` | Application code + read-only lookup tables (protected by `RDP L1/L2`) |
| **PIN Strike Log** | `0x0801_E000 – 0x0801_EFFF` | `60..61` | `4 KB` | Append-only strike log, written **before** PIN verification (records below; the 2 pages take turns when one is full) |
| **Device Config & Pairing** | `0x0801_F000 – 0x0801_FFFF` | `62..63` | `4 KB` | A/B atomic Dock pairing key (`K_DOCK`), last check-in and last Backup time, keyboard layout, UI prefs (dead-man counters removed 2026-12-13, security D6) |
| **Vault Bank A** | `0x0802_0000 – 0x0802_FFFF` | `64..95` | `64 KB` | Vault Header (`2 KB`, Page 64) + up to `496` fixed `128 B` encrypted entries (`62 KB`, Pages 65..95) |
| **Vault Bank B** | `0x0803_0000 – 0x0803_FFFF` | `96..127` | `64 KB` | Spare A/B mirror bank for atomic copy-on-write page updates + read-back verification before erasing active bank |

The key block in the 192 B vault header record ends with `cm_link` (`32 B`, header offset `156`, in what used to be reserved bytes). It holds the owner root of the secure element's PIN try limit, so that a PIN unlock can give the `ATECC608B` its 10 tries again. All zero means none, and the Backup export zeroes it. Format v2 (2026-12-22, replaces v1, which had no check value and no serial number; the place and the size are the same):

| Part | Formula |
| :--- | :--- |
| `root` (`24 B`) | `HMAC-SHA256(backup_key, "KND-ATECC-CM-v1")[0..24)`. Where 32 bytes are needed, 8 zero bytes follow |
| `tag` (`8 B`) | `HMAC-SHA256(vault key, "KND-CM-LINK-v2" \|\| salt \|\| SN \|\| root)[0..8)` |
| `pad` (`24 B`, not stored) | `HMAC-SHA256(vault key, "KND-CM-PAD-v2" \|\| salt \|\| SN \|\| tag)[0..24)` |
| `cm_link` (`32 B`) | `tag \|\| (root XOR pad)` |

`salt` is the PIN salt in the same header, `SN` the 9-byte serial number of the `ATECC608B`. If the tag does not fit (another chip, a damaged link, a v1 link or none), the Key uses no root and asks `NEW CHIP?` after the 24 words ([atecc_try_limit.md](security/atecc_try_limit.md) section 4.1).

**Strike log records.** Each record is one 64-bit double word, because the flash of the STM32L4 can't clear single bits later (ECC). Double word 0 of a page is the header, `[magic: u32 = 0x534E444B][seq: u32]`; the page with the higher `seq` is in use. A new page gets its header last. Double words 1 to 255:

| Value | Meaning |
| :--- | :--- |
| `0x0000000000000000` | One strike |
| `0x5A5AA5A5C3C33C3C` | Right PIN, 24 words or new vault: the count goes back to 0 |
| `0x3CC3A55A69965AA5` | Void: takes one strike back. The `ATECC608B` gave no answer, so the PIN was not checked |
| `0xFFFFFFFFFFFFFFFF` | Unused. The reader goes on behind it, because a failed write can leave a gap |
| Anything else | A torn write: counts as a strike |

If no page has a valid header and there is a vault, that counts as the limit reached: the Key wipes at boot. Without a vault, a new log is written.

### 1.1 Fixed-Size Encrypted Entry (`128 bytes` per Slot)
Each slot `S ∈ [0, 495]` is encrypted independently with **ChaCha20-Poly1305** (RFC 8439; chosen over AES-256-GCM on 2026-12-09 because it is constant-time in software and the `STM32L431CCT6` has no AES block; nonces from its NIST HW TRNG):
- **Nonce (`12 B`):** Generated fresh from STM32 HW TRNG on every write.
- **AAD (`12 B`):** `[vault_generation: u32][slot_id: u16][record_version: u16][flags: u32]` (prevents slot-swapping or rollback). `record_version` is `1`, or `2` for the two kinds of record that use the password field for something else (long 2FA key, saved username, see below), so firmware that only knows version 1 skips those instead of typing a 2FA key out as a password.
- **Ciphertext (`88 B`):** Fixed-width encrypted payload:
  - `entry_flags` (`u16`): bit 0 occupied, 1 favorite, 2 has a username (`user+tab+pass`), 3 Enter after the password, 4 has a 2FA key, 5 the 2FA key is long, 6 the record is a saved username. An entry with any other bit set comes from newer firmware and is neither shown, typed nor changed
  - `usage_count` (`u16`): incremented on inject for Top-5 recents
  - `label[16]`: UTF-8/ASCII display label (zero-padded)
  - `username[20]`: byte `0xFF` + the id (`0..19`) of a saved username, OR a null-terminated username of up to 19 characters (read, but the Key's own screens only write the first form)
  - `password[28]`: plain ASCII password padded with `0x00` (translated to HID keycodes on the fly per selected keyboard layout)
  - `totp_seed[20]`: optional RFC 6238 HMAC-SHA1 secret, zero-padded (all zeros if unused)
  - **Long 2FA key** (bit 5, with bit 4): a key of 21 to 40 bytes (some sites give 52 base32 characters = 32 bytes) fills `password[28]` and `totp_seed[20]` as one zero-padded 48-byte field, so such an entry has no password
  - **Saved username** (bit 6): not an account. `username = {0xFF, id}`, the text (printable ASCII, up to 47 characters) fills the same 48-byte field, the label is empty. Any number of accounts can name it by its id, so an e-mail address is typed once and changed once. At most 20 per vault; each takes one of the 496 slots
- **Poly1305 Auth Tag (`16 B`):** Verified before copying to temporary RAM; RAM plaintext buffer explicitly zeroed via `volatile` wipe immediately after UART TX.
- **Slot Overhead (`12 + 12 + 88 + 16 = 128 bytes`)** — exactly 16 entries per `2 KB` flash page!

---

## 2. 1-Way Vault → Comms UART Protocol (`115200 8N1`)

Physically unidirectional (`STM32 PA9` → `SN74LVC1G125` → `nRF52840 P0.08`). **No return wire exists.**

### 2.1 Frame Format
```text
+--------+--------+-----+-----+------------------+----------+
| SYNC0  | SYNC1  | CMD | LEN | PAYLOAD (0..240) | CRC16-LE |
|  0xA5  |  0x5A  | 1 B | 1 B |      LEN B       |   2 B    |
+--------+--------+-----+-----+------------------+----------+
```
- **CRC:** `CRC-16/CCITT-FALSE` (poly `0x1021`, init `0xFFFF`) computed over `[CMD][LEN][PAYLOAD]`.
- **Deterministic Pacing (No Flow Control):**
  - After asserting `COMMS_EN = HIGH`, Vault waits **`250 ms`** before sending the first frame.
  - Between consecutive `CMD_TYPE_HID` packets, Vault waits **`15 ms`** so the `nRF52840` `512 B` UART ring buffer and BLE HID notification queue never overflow.
  - Vault sends a `2-byte` `0x00` idle guard before de-asserting `COMMS_EN`.

### 2.2 Command Table

| `CMD` | Name | Payload | Comms Action |
| :--- | :--- | :--- | :--- |
| `0x01` | `CMD_PING` | `u32 seq` | No-op sync / heartbeat (flushes parser state). |
| `0x10` | `CMD_MODE_BLE` | `u8 host_slot (0..3)` | Let the host bonded to `host_slot` reconnect, and nobody else. The advert carries no name, no service and no discoverable flag, comes from a changing private address, and the radio answers only that host (filter accept list). Pairing is refused. Before LESC Level 4 no value can be read, not even the device name. A link that is not at Level 4 within `3 s` is dropped; after any drop the slot is advertised again. A slot with no bond stays silent: LED error, keys refused. |
| `0x11` | `CMD_MODE_USB` | *(empty)* | Enable USB HID keyboard endpoint (`USBD`). |
| `0x12` | `CMD_PAIR` | `u8 host_slot`, `char passkey[6]` | Forget the slot's old bond and Bluetooth identity (the old host no longer recognises the Key) and open the pairing window: the only time the Key is discoverable (name, HID service, keyboard appearance) and accepts a pairing, with the Vault's TRNG passkey, LESC L4 only, **one attempt**. Success: the window closes and the slot works as after `CMD_MODE_BLE`. Wrong code or broken-off pairing: passkey wiped, disconnected, advertising off, LED error; start PAIR HOST again. The window also closes after `180 s`. A host already bonded to another slot moves to the new one. |
| `0x20` | `CMD_TYPE_HID` | `u8 count`, `struct { u8 mod; u8 key; } pairs[count]` | Inject keystroke press+release pairs **only if** USB is enumerated OR BLE link is actively LESC L4 encrypted. Keys that arrive before the chosen link is ready wait in RAM for at most `8 s`, then are wiped untyped; with no `MODE_*` received yet they are refused. A frame that does not fit in what is left of the 256-key queue is dropped whole, never typed in part. One entry (username, Tab, password, Enter) is at most 77 pairs and always one frame. Zero payload buffer in RAM immediately after TX. |
| `0x30` | `CMD_WIPE_BONDS` | `u32 magic (0xDEAD_BEEF)` | Forget the bond and Bluetooth identity of all four slots, as `CMD_PAIR` does for one, and delete them from the `nRF52840` settings at once. The deleted records are never used again, but their bytes stay in the chip's flash until the storage reuses that page. There is no answer, so the Vault keeps Comms powered for `1000 ms` (`hw::kCommsWipeBondsMs`) after this frame; the wipe itself takes about `0.1 s` (simulated flash timing). |

---

## 3. 940 nm Optical IR Protocol (`9600 8N1`, `TXINV = 1`)

Both Key (`XYC-IR26C-LX4` / `VEMT2023SLX01`) and Dock (`VSMY2940GX01` / `VEMT2020X01`) invert `UART_TX` in hardware so UART idle = `0 V` = **IR LED OFF** (zero idle drain, zero thermal/crosstalk saturation). On the receive side, both `TLV3201` comparators are wired non-inverted (`IN+` = phototransistor collector, `IN-` = `VREF`) so IR-OFF idle outputs HIGH (standard non-inverted UART RX).

### 3.1 Optical Frame Format
```text
+--------+--------+------+-----+--------+--------+-------------------+----------+
| SYNC0  | SYNC1  | TYPE | SEQ | TOTAL  |  LEN   | PAYLOAD (0..64 B) | CRC32-LE |
|  0xD0  |  0xC5  | 1 B  | 2 B |  2 B   |  1 B   |       LEN B       |   4 B    |
+--------+--------+------+-----+--------+--------+-------------------+----------+
```
- **CRC:** Standard Ethernet `CRC-32` (`0xEDB88320`) over `[TYPE][SEQ][TOTAL][LEN][PAYLOAD]`.

### 3.1a Message Layout V0 (frozen 2026-12-10, D8)

Written down from the draft both firmwares already use (`firmware/vault/include/knd/vault/ir_link.hpp`, `firmware/dock/include/knd/dock/ir_layout.hpp` `DraftLayoutV0`). Change it only if IR calibration (#7, on the modular set's cabled IR modules, then the final boards) shows a problem.

| `TYPE` | Name | `SEQ` | `TOTAL` | Payload |
| :--- | :--- | :--- | :--- | :--- |
| `0x01` | `IR_HELLO_BACKUP` | `0xFFFF` | chunks | `u32 total_bytes`, `u16 total_chunks`, `sha256[32]`, `u32 vault_gen` (42 B) |
| `0x02` | `IR_DATA_CHUNK` | chunk index | chunks | `≤ 64 B` ciphertext |
| `0x03` | `IR_HELLO_RESTORE` | `0xFFFF` | chunks | `u32 total_bytes`, `u16 total_chunks`, `sha256[32]` (38 B) |
| `0x04` / `0x05` | `IR_ACK` / `IR_NACK` | acked `SEQ` | `0` | empty (HELLO acked as `0xFFFF`) |
| `0x10` | `IR_CHECKIN_REQ` | `0` | `0` | `key_nonce[16]` |
| `0x11` | `IR_CHECKIN_RESP` | `0` | `0` | `u64 unix_time_s`, `mac[32]` (40 B); the Dock sends one per paired Key |
| `0x20` | `IR_PAIR_OFFER` | `0` | `0` | `key_id[8]`, `k_dock[32]` (40 B), in the clear inside the cradle |
| `0x21` | *(retired)* | — | — | Was `IR_RESTORE_KEY` / `IR_RESTORE_WORDS`. Retired 2026-12-14 (security D4): no word or key crosses the IR link. Receivers ignore it; do not reuse the value. |

Fingerprint `NNN-NNN` = first 20 bits of the SHA-256 (big-endian) mod `1,000,000`. `mac = HMAC-SHA256(K_DOCK, key_nonce || u64le unix_time_s)`; the Key rejects a time older than its last accepted check-in. `0x20`/`0x21` and the `SEQ` constants are in `protocols.hpp`.

### 3.2 Optical Flows

1. **Backup Export (`Key → Dock`, Strictly 1-Way, Key `IR_RX_EN = OFF`):**
   - Key computes `SHA-256(vault.enc)` and displays 6-digit fingerprint (`NNN-NNN` derived from first 20 bits mod `1,000,000`) on Key OLED.
   - Key loops continuously: `IR_HELLO_BACKUP` (`total_bytes`, `total_chunks`, `sha256[32]`, `vault_gen`) followed by `IR_DATA_CHUNK` (`SEQ = 0..N-1`, `64 B` ciphertext each).
   - Dock collects all chunks, writes `vault_<gen>_<hash>.enc` to microSD, **reads the file back from microSD**, computes `SHA-256`, verifies exact match against `IR_HELLO_BACKUP`, and displays `SAVED NNN-NNN ✓` on Dock OLED. User compares both screens and lifts Key.

2. **Restore (`Dock → Key`, 2-Way with `ACK`/`NACK`, Key enables `IR_RX_EN` explicitly in Restore menu):** *(words on the Key only, decided 2026-12-14, security D4)*
   - User selects snapshot on Dock OLED and starts `Restore` on Key.
   - **The 24 words are typed on the Key only (security D4, Roshan 2026-12-14):** Up/Down scroll a letter wheel and Enter picks; once the prefix leaves 4 or fewer words (at most 4 letters, since BIP-39 words are unique by their first 4), the Key lists the matching words to pick from. The Dock never asks for, holds or sends any word, so a tampered Dock or an IR sniffer learns nothing about the Backup Key. (This replaces the 2026-12-10 "words on the Dock" scheme and the 2026-12-13 12 + 12 split.)
   - Dock sends `IR_HELLO_RESTORE` (`total_bytes`, `total_chunks`, `sha256[32]`). Key replies `IR_ACK(0xFFFF)`. Both screens show `NNN-NNN`.
   - Dock streams `IR_DATA_CHUNK(seq)`; Key replies `IR_ACK(seq)` or `IR_NACK(seq)` (timeout retry `150 ms`). The Key stages the image in the non-live copies of its vault data pages; the live vault is not touched.
   - After the last chunk's ACK the Dock is done. The Key shows `NNN-NNN` to compare, then asks for all 24 words on its own screen and checks the BIP-39 checksum.
   - Key unwraps the vault key from the staged image with the Backup Key, re-reads the staged pages from flash and verifies the full-file MAC (§3.3), asks "Replace vault?", asks for the 24 words of the **old** vault if the `ATECC608B` still belongs to that one (it only checks them; [atecc_try_limit.md](security/atecc_try_limit.md) §5.5), asks for a new PIN, then commits the restored vault and both key wraps in one header write and displays `RESTORED NNN-NNN ✓`. The Backup Key is wiped from Key RAM after the commit or on cancel.

3. **Check-In & UTC Sync (`Key ↔ Dock`, Auto-Detected on Hall Dock Insertion):**
   - Key sends `IR_CHECKIN_REQ` (`key_nonce[16]`).
   - Dock reads `RV-3028-C7` UTC timestamp `unix_time_s` (`u64`), computes `HMAC-SHA256(K_DOCK, key_nonce || unix_time_s)`, and replies `IR_CHECKIN_RESP` (`unix_time_s`, `mac[32]`).
   - Key verifies `mac` in constant time, records the check-in time (the dead-man timer was removed 2026-12-13, security D6), updates `RV-3028-C7` & STM32 RTC UTC time, and displays `CHECK-IN OK`.

### 3.3 `vault.enc` Backup Image (decided 2026-12-09)

A fixed-size snapshot of the live vault, streamed as-is from flash. Always `63,712 B` (`996` IR chunks), however many entries are in use, so the file size reveals nothing about the vault.

| Offset | Size | Content |
| :--- | ---: | :--- |
| `0` | `192 B` | Newest vault header record (magic, generation, key block, CRC-32). **The PIN-wrapped vault key and `cm_link` (§1) are zeroed** (CRC recomputed); only the Backup-Key wrap is kept. |
| `192` | `31 × 2048 B` | Live data pages 1..31 in logical order (`496` sealed `128 B` slots; unused slots are `0xFF`). |
| `63,680` | `32 B` | File MAC = `HMAC-SHA256(K_file, bytes [0, 63,680))`, `K_file = HMAC-SHA256(vault key, "KND-BACKUP-FILE-v1")`. |

- The Dock treats the file as opaque ciphertext: it stores it, reads it back, and checks `SHA-256` against `IR_HELLO_BACKUP`. It never stores a key. It never handles the Backup Key or any of its words either (security D4).
- Restore always uses the 24-word Backup Key, typed on the Key, onto the same Key or a different one. The Key asks for a new PIN before it writes the vault. That makes a new PIN wrap bound to that Key's own `ATECC608B`.
- Reference implementation: `firmware/vault/src/backup_image.cpp`.
