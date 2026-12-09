# Frozen Wire Protocols & Vault Flash Layout (Rev 0.1)

This specification defines the exact byte-level contracts shared across the three C/C++ firmware targets (`STM32L431CCT6` Vault, `nRF52840` Comms, `RP2040` Dock). All multi-byte integers are **little-endian**.

---

## 1. STM32L431CCT6 Flash Memory Map (`256 KB`, `128 × 2 KB` Pages)

Base address: `0x0800_0000` – `0x0803_FFFF`.

| Region | Address Range | Pages | Size | Purpose |
| :--- | :--- | ---: | ---: | :--- |
| **Vault Firmware** | `0x0800_0000 – 0x0801_DFFF` | `0..59` | `120 KB` | Application code + read-only lookup tables (protected by `RDP L1/L2`) |
| **PIN Strike Log** | `0x0801_E000 – 0x0801_EFFF` | `60..61` | `4 KB` | Append-only monotonic bit-clearing strike log written **before** PIN verification (2 pages rotated on reset) |
| **Device Config & Pairing** | `0x0801_F000 – 0x0801_FFFF` | `62..63` | `4 KB` | A/B atomic Dock pairing key (`K_DOCK`), dead-man counters, keyboard layout, UI prefs |
| **Vault Bank A** | `0x0802_0000 – 0x0802_FFFF` | `64..95` | `64 KB` | Vault Header (`2 KB`, Page 64) + up to `496` fixed `128 B` encrypted entries (`62 KB`, Pages 65..95) |
| **Vault Bank B** | `0x0803_0000 – 0x0803_FFFF` | `96..127` | `64 KB` | Spare A/B mirror bank for atomic copy-on-write page updates + read-back verification before erasing active bank |

### 1.1 Fixed-Size Encrypted Entry (`128 bytes` per Slot)
Each slot `S ∈ [0, 495]` is encrypted independently with **ChaCha20-Poly1305** (RFC 8439; chosen over AES-256-GCM on 2026-12-09 because it is constant-time in software and the `STM32L431CCT6` has no AES block; nonces from its NIST HW TRNG):
- **Nonce (`12 B`):** Generated fresh from STM32 HW TRNG on every write.
- **AAD (`12 B`):** `[vault_generation: u32][slot_id: u16][record_version: u16][flags: u32]` (prevents slot-swapping or rollback).
- **Ciphertext (`88 B`):** Fixed-width encrypted payload:
  - `entry_flags` (`u16`): auto-type mode (password only / user+tab+pass / enter suffix), favorite, deleted tombstone
  - `usage_count` (`u16`): incremented on inject for Top-5 recents
  - `label[16]`: UTF-8/ASCII display label (zero-padded)
  - `username_preset_or_custom[20]`: byte `0xFF` + preset index OR null-terminated custom username
  - `password[28]`: plain ASCII password padded with `0x00` (translated to HID keycodes on the fly per selected keyboard layout)
  - `totp_seed[20]`: optional RFC 6238 HMAC-SHA1 secret (all zeros if unused)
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
| `0x10` | `CMD_MODE_BLE` | `u8 host_slot (0..3)` | Start directed/bonded BLE HID advertising for `host_slot` (LESC Level 4 only). |
| `0x11` | `CMD_MODE_USB` | *(empty)* | Enable USB HID keyboard endpoint (`USBD`). |
| `0x12` | `CMD_PAIR` | `u8 host_slot`, `char passkey[6]` | Call `bt_passkey_set()` with Vault TRNG 6-digit passkey and advertise for LESC L4 bonding. |
| `0x20` | `CMD_TYPE_HID` | `u8 count`, `struct { u8 mod; u8 key; } pairs[count]` | Inject keystroke press+release pairs **only if** USB is enumerated OR BLE link is actively LESC L4 encrypted. Zero payload buffer in RAM immediately after TX. |
| `0x30` | `CMD_WIPE_BONDS` | `u32 magic (0xDEAD_BEEF)` | Erase all BLE bonding keys from `nRF52840` settings flash immediately. |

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

### 3.2 Optical Flows

1. **Backup Export (`Key → Dock`, Strictly 1-Way, Key `IR_RX_EN = OFF`):**
   - Key computes `SHA-256(vault.enc)` and displays 6-digit fingerprint (`NNN-NNN` derived from first 20 bits mod `1,000,000`) on Key OLED.
   - Key loops continuously: `IR_HELLO_BACKUP` (`total_bytes`, `total_chunks`, `sha256[32]`, `vault_gen`) followed by `IR_DATA_CHUNK` (`SEQ = 0..N-1`, `64 B` ciphertext each).
   - Dock collects all chunks, writes `vault_<gen>_<hash>.enc` to microSD, **reads the file back from microSD**, computes `SHA-256`, verifies exact match against `IR_HELLO_BACKUP`, and displays `SAVED NNN-NNN ✓` on Dock OLED. User compares both screens and lifts Key.

2. **Restore (`Dock → Key`, 2-Way with `ACK`/`NACK`, Key enables `IR_RX_EN` explicitly in Restore menu):**
   - User selects snapshot on Dock OLED and starts `Restore` on Key.
   - Dock sends `IR_HELLO_RESTORE` (`total_bytes`, `total_chunks`, `sha256[32]`). Key replies `IR_ACK(0xFFFF)`.
   - Dock streams `IR_DATA_CHUNK(seq)`; Key replies `IR_ACK(seq)` or `IR_NACK(seq)` (timeout retry `150 ms`).
   - Key unwraps the vault key from `vault.enc` with the user's 24-word Backup Key, verifies the full-file MAC (§3.3), writes inactive A/B flash bank, reads back and verifies, and displays `RESTORED NNN-NNN ✓`.

3. **Dead-Man Check-In & UTC Sync (`Key ↔ Dock`, Auto-Detected on Hall Dock Insertion):**
   - Key sends `IR_CHECKIN_REQ` (`key_nonce[16]`).
   - Dock reads `RV-3028-C7` UTC timestamp `unix_time_s` (`u64`), computes `HMAC-SHA256(K_DOCK, key_nonce || unix_time_s)`, and replies `IR_CHECKIN_RESP` (`unix_time_s`, `mac[32]`).
   - Key verifies `mac` in constant time, resets Dead-Man Timer (`30 days` / `100 unlocks`), updates `RV-3028-C7` & STM32 RTC UTC time, and displays `CHECK-IN OK`.

### 3.3 `vault.enc` Backup Image (decided 2026-12-09)

A fixed-size snapshot of the live vault, streamed as-is from flash. Always `63,712 B` (`996` IR chunks), however many entries are in use, so the file size reveals nothing about the vault.

| Offset | Size | Content |
| :--- | ---: | :--- |
| `0` | `192 B` | Newest vault header record (magic, generation, key block, CRC-32). **The PIN-wrapped vault key is zeroed** (CRC recomputed); only the Backup-Key wrap is kept. |
| `192` | `31 × 2048 B` | Live data pages 1..31 in logical order (`496` sealed `128 B` slots; unused slots are `0xFF`). |
| `63,680` | `32 B` | File MAC = `HMAC-SHA256(K_file, bytes [0, 63,680))`, `K_file = HMAC-SHA256(vault key, "KND-BACKUP-FILE-v1")`. |

- The Dock treats the file as opaque ciphertext: it stores it, reads it back, and checks `SHA-256` against `IR_HELLO_BACKUP`. It never needs a key.
- Restore always uses the 24-word Backup Key, onto the same Key or a different one. After writing the vault, the Key asks the user to set a PIN, which creates a new PIN wrap bound to that Key's own `ATECC608B`.
- Reference implementation: `firmware/vault/src/backup_image.cpp`.
