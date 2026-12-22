# Project Specification: Air-Gapped Pocket Password Vault & Optical Dock

> [!NOTE]
> **Status & Supersession Note:** This document is preserved intact as the original **Phase 0 baseline specification** (product vision, security invariants, UX, and industrial design intent). Live-verified **Rev 0.3 / Rev A** hardware selections and protections — including `STM32L431CCT6` replacing `STM32U083`, `TPS61099DRVR` replacing `TPS610986`, bare `RP2040`, populated `ATECC608B`, `ETA7014S2G` (`36 V` OVP @ `5.73 V`) + post-OVP `SRV05-4-P-T7` (`±15 kV` ESD) USB-C protection, updated 940 nm IR emitters (`XYC-IR26C-LX4` Key / `VSMY2940GX01` Dock), and the unified `100.0 × 100.0 mm` snap-apart Rev A Dev Board — in [`docs/pin_connections_netlist.md`](./docs/pin_connections_netlist.md), [`docs/hardware_architecture.md`](./docs/hardware_architecture.md), and [`hardware/dev_board/`](./hardware/dev_board/dev_board_guide.md) supersede any older part numbers or preliminary dimensions below.

![Concept Render: Gloss Gunmetal Unibody Key & Magnetic IR Dock](/home/antigravity/.gemini/jetski/brain/v1/default/jetski_remote_agents_3p_devbox/e70b4317-db2c-4a0a-a617-9fa62b91a311/carkey_vault_gunmetal_1796180018152.jpg)

## 1. Project Objective
Design and build a pocket-sized, travel-friendly (**zero-lithium**) physical password generator, encrypted vault, and offline 2FA (TOTP) authenticator shaped like a sleek car-key fob, paired with a standalone **PC-free 940 nm infrared backup & restore dock**.

All password generation, selection, unlocking, and injection decisions happen **exclusively on the Key** — host computers and phones only ever see a standard dumb HID keyboard (over BLE or USB-C) and can never query, enumerate, or dump the vault.

---

## 2. Non-Negotiable Security & System Invariants
Every workstream (CAD, Hardware, Firmware) **must** preserve these architectural rules:

1. **Strict Dual-MCU Hardware Isolation:** The Trusted Vault MCU (`STM32`) has **no radio** and **no USB data lines**. It connects to the Untrusted Comms MCU (`nRF52840`) via a **physically one-way data diode** (`TX → RX` only, zero return trace).
2. **0.0 V Idle Comms Rail:** When locked or idle, the Comms MCU power rail (`VSUB`) is disconnected and discharged to **0.0 V**, and `Vault TX` is driven **LOW (0 V)** behind an `Ioff`-rated buffer/optocoupler to prevent parasitic back-powering.
3. **No USB Power Bypass:** Host `5 V VBUS` must **never** power the Comms MCU directly or exceed the boost converter's `4.5 V` max `VIN`. USB `D+/D-` lines remain disconnected behind a USB switch except during explicit USB-C injection.
4. **Zero-Trust Optical Dock:** Backup and restore transfers occur strictly via **invisible 940 nm IR** with **zero electrical contact**. The Dock never holds vault decryption keys and only stores/streams **AES-256-GCM / ChaCha20-Poly1305 ciphertext (`vault.enc`)**.
5. **Physical Dock Interlock:** A magnetic switch (`Hall` or `Reed`) physically cuts power to the Key's 940 nm IR port unless the Key is seated in the Dock.
6. **Zero Lithium Battery:** The Key runs on a single replaceable **1× AAA** cell for unrestricted global air travel and easy replacement.

```mermaid
flowchart LR
  subgraph KEY_TRUSTED["CAR-KEY: TRUSTED VAULT"]
    AAA["1x AAA + TPS610986<br/>VMAIN 3.3V + 100uF Cap"]
    UI["Portrait OLED + Status LEDs<br/>3x Side Tactile Buttons"]
    VAULT["STM32U0 / STM32L4<br/>TRNG · AES · RTC · A/B Flash"]
    MAG["Hall/Reed Interlock"]
    IR_K["2-Ch 940nm IR Port<br/>IR_TX + Gated IR_RX"]
    AAA --> VAULT
    UI <--> VAULT
    MAG --> IR_K
    VAULT <--> IR_K
  end

  subgraph BARRIER["1-WAY BARRIER"]
    DIODE["Ioff Buffer / Opto<br/>TX -> RX Only"]
    VSUB["TPS610986 VSUB<br/>0.0V When Idle"]
    USBMUX["TS3USB221<br/>USB D+/D- Gate"]
  end

  subgraph KEY_UNTRUSTED["CAR-KEY: UNTRUSTED COMMS"]
    COMMS["nRF52840 Module<br/>BLE LESC L4 + USB HID"]
    USBC["USB-C Port<br/>Left Side Edge"]
    COMMS --- USBC
  end

  subgraph DOCK["STANDALONE OPTICAL DOCK"]
    DMAG["Keyed Magnets<br/>N/S Polarity"]
    IR_D["940nm PD_RX + IR_TX<br/>Black Baffles (15mm)"]
    DMCU["RP2040 + DS3231/RV-3028 RTC"]
    DOLED["Dock OLED<br/>Visual SHA-256 Hash"]
    DSD["microSD / USB Drive Mode<br/>vault.enc Ciphertext"]
    IR_D <--> DMCU
    DMCU --> DOLED
    DMCU <--> DSD
  end

  VAULT -->|"1-Way TX"| DIODE --> COMMS
  VAULT -->|"MODE Pin"| VSUB --> COMMS
  USBMUX --- USBC
  DMAG -.->|"Magnetic Gate"| MAG
  IR_K -.->|"940nm UART 9600"| IR_D
```

---

## 3. Workstream 1: Industrial & Mechanical CAD Design

### 3.1 Pocket Key Enclosure (~62 × 34 × 19 mm)
- **Visual Direction:** Rounded car-key fob / sleek pebble silhouette with **zero seam along the curved left/right metal sides**.
- **Unibody 4-Part Architecture:**
  1. **1-Piece Metal Unibody Shell:** Single continuous piece forming the left cheek, right cheek, top wide keychain/necklace bail loop, and curved bottom frame.
     - *Material options:* SLM/CNC **Aluminum (`AlSi10Mg`)** (~55–60 g total Key weight, easy to tap M2) or **Titanium (`Ti-6Al-4V`)** (~72–80 g, skin-safe, use brass inserts/captive nuts instead of hand-tapping), finished in **gloss metallic gunmetal grey** (or painted/smoothed MJF Nylon PA12 for ~40 g ultralight build).
     - *Openings:* Only (a) the front/bottom center resin channel and (b) the rear battery bay opening (~50 × 25 mm).
  2. **Front/Bottom Smoked Resin Lens:** One continuous wrap-around piece of **Crystal-Clear SLA Resin** (optically polished + gloss exterior) with **dye-based transparent smoke tint applied on the inside face** (must pass 940 nm IR — avoid carbon-black pigments!).
     - Keep ~1.0–1.5 mm thick and **flat on the inner face** right over the OLED so the glass sits flush with zero blur.
     - Recess ~0.3 mm below the gunmetal side shoulders for scratch protection.
     - Include an **internal black matte Nylon divider rib** pressing against the inside of the bottom curve between `IR_TX` and `IR_RX` to prevent optical light-piping crosstalk.
  3. **Internal Nylon PA12 PCB Sled (~47 × 22–23 mm):** Holds PCB, portrait OLED, IR LED/PD, AAA spring contacts, and optional selective-potting dam around the Vault core.
     - Drops in through the rear opening using a **~15° tilt-in motion** (engaging side buttons/USB-C) and bolts onto **2–4 internal M2 bosses** hidden beneath the AAA bay floor (1–1.5 mm head clearance below the battery).
  4. **Rear Flush Sliding Battery Door (Matte Black MJF Nylon PA12):**
     - Tongue-and-groove slide-and-click detent (no magnets on the rear door, avoiding interference with the bottom magnetic interlock and surviving concrete drops).
     - Doubles as the **rear 2.4 GHz Bluetooth RF window** for the `nRF52840` antenna.
- **Controls & External Features:**
  - **Right metal wall:** 3 crisp rectangular slots with **internally flanged low-profile matte-black button caps** (nearly flush to avoid pocket snags; subtle raised tactile dot on the middle button for blind indexing).
  - **Left lower edge:** Recessed USB-C port with flush matte-black silicone dust plug.
  - **RF Keep-Out:** Maintain **≥ 5–8 mm clearance** between the `nRF52840` antenna tip and any metal wall; keep the antenna centered behind the resin strip / Nylon back door.
  - **Bottom magnets:** Two tiny alignment magnets (opposite N/S polarity for backwards-insertion keying) inside the lower cheeks, paired with the Dock cradle.

### 3.2 Standalone Optical Desk Dock
- **Material & Finish:** Matte-black 3D-printed MJF Nylon PA12 (optional gunmetal accent bezel) with an internal steel weight plate + silicone non-slip base pad for stable one-handed docking.
- **Sculpted Cradle:** Matches the Key's rounded bottom curve; contains **two opaque matte-black recessed circular optical baffles** (~15 mm center-to-center spacing) aligned with `IR_TX` and `IR_RX`.
- **Magnetic Keying:** Opposing-polarity neodymium magnets in the cradle floor auto-align the Key, reject backwards insertion, and close the Key's internal Hall/Reed interlock.
- **Front Slanted Face:** Recessed **0.96" OLED** display window for hash verification and transfer status.
- **Rear/Side I/O:** USB-C power/data port, microSD slot, and 1–2 recessed buttons (`Restore` / `USB Drive Mode`).

---

## 4. Workstream 2: Electrical Hardware & PCB Design

### 4.1 Pocket Key PCB (~47 × 22 mm, 4-Layer FR4)
- **Power Supply (Zero Lithium, ~40 mA max active peak):**
  - **1× AAA** (NiMH Eneloop or Alkaline, 0.9–1.5 V) → **TI `TPS610986`** (or `TPS610981`, 300 nA sleep, 0.7–4.5 V `VIN`, 350 mA min switch limit).
  - **`VMAIN` (3.3 V always-on):** Feeds Trusted Vault + **47–100 µF low-ESR hold-up capacitor** (rides through ~25 ms flash writes if AAA disconnects; do not oversize past boost startup capability).
  - **`VSUB` (switched 3.3 V via `MODE` pin):** Feeds Untrusted Comms (`2.2–4.7 µF` cap to limit turn-on inrush); verify active discharge to **0.0 V** (or add dedicated discharge FET/bleed resistor).
  - **USB-C Power Fallback:** Separate 3.3 V LDO + reverse-blocking Schottky diode from `5 V VBUS` into Vault 3.3 V rail only (never connect 5 V to `TPS61098` `VIN`).
  - **RTC `VBAT` Hold-Up:** `22–47 mF` cap trickle-charged via diode/resistor to STM32 `VBAT` (~15–30 min grace window for AAA swaps).
- **Trusted Vault Domain:**
  - **MCU:** `STM32U073` or `STM32L432` (QFN, ~2–5 µA STOP2 sleep, HW TRNG, AES, BOR, `TXINV`/`RXINV` hardware UART inversion).
  - **Clock:** `32.768 kHz` watch crystal (or optional `RV-3028-C7` 1 ppm / 45 nA RTC for ultra-low TOTP drift).
  - **Optional Secure Element:** `ATECC608B` (I2C) for hardware-enforced PIN retry limits.
  - **Display & UI:** Portrait **0.91" or 0.96" I2C OLED** (bare FPC), customizable visible status LED(s), 3× right-angle IP67-sealed SMD tactile switches (`Up`, `Select`, `Down`).
  - **Programming:** Hidden flat SWD test pads (`SWDIO`, `SWCLK`, `GND`, `3V3`, `NRST`) placed inside the **AAA battery bay** for both MCUs (pogo-pin / Tag-Connect flashing).
- **1-Way Hardware Isolation Barrier:**
  - **Data Diode:** `SN74LVC1G125` (`Ioff`-rated unidirectional buffer) or tiny optocoupler on `Vault TX → Comms RX`.
  - **USB Data Gate:** `TS3USB221` disconnecting USB-C `D+/D-` when Comms is off or in BLE mode.
- **Untrusted Comms Domain:**
  - **MCU:** Pre-certified **Raytac `MDBT50Q-1MV2` (`nRF52840`)** module (internal DC/DC enabled, ~6–10 mA active BLE TX, native USB HID + BLE HID).
  - **Status:** 1 tiny dedicated Comms LED (Encrypted Link / USB Ready / Pairing).
- **940 nm Invisible IR Optical Port (Bottom Edge, 15 mm pitch):**
  - **Interlock:** TI **`DRV5032`** nanopower Hall switch (~0.5 µA) + P-MOSFET (or `MK24` SMD reed switch) gating power to IR hardware.
  - **`IR_TX`:** `VSMB294008` (940 nm SMD LED) driven via N-MOSFET from STM32 `UART_TX` (configured with `TXINV` so LED is OFF when idle).
  - **`IR_RX`:** `VEMT2020X01` (daylight-filtered 940 nm phototransistor) + comparator into STM32 `UART_RX`, additionally power-gated by Vault GPIO so it stays **0 V** during Backup Export and normal carry.

### 4.2 Standalone Dock PCB
- **MCU:** `RP2040` (e.g., XIAO RP2040 / bare RP2040 + QSPI flash).
- **RTC:** `DS3231` or `RV-3028` + CR2032 coin cell (standalone UTC clock sync for Key check-ins & TOTP).
- **Display & UI:** `0.96"` I2C OLED + 1–2 tactile buttons.
- **Storage & Host:** Push-push **microSD slot** (SPI) + **USB-C** (power + optional read-only Mass Storage mode).
- **940 nm IR Transceiver:** `VEMT2020X01` + `TLV3202`/`LM393` comparator (`UART_RX`), `VSMB294008` + N-MOSFET (`UART_TX`), aligned on 15 mm pitch matching the Key.

---

## 5. Workstream 3: Firmware, Cryptography & UX

### 5.1 Vault Storage & Cryptography (`STM32` — C/C++ or Embedded Rust)
- **Envelope Encryption (Key Wrapping):**
  - TRNG generates a 256-bit random **Master Vault Key (`MVK`)** on initialization.
  - `MVK` is stored in the Vault Header wrapped twice: (1) by `KDF(Device PIN + hardware secret)` for instant PIN changes, and (2) by a **24-word high-entropy Backup Key** (displayed once at init to store offline).
- **Fixed-Size Flash Records (128 bytes/entry, ~500 entries in 64 KB):**
  - Encrypted individually with **AES-256-GCM** or **ChaCha20-Poly1305** (unique random nonce, Slot ID bound as AAD).
  - Fields: Flags/Auto-type mode, Usage Counter, Label (16 B), Username Preset ID or custom string, **Plain ASCII Password** (padded to fixed width; translated to HID keycodes on the fly to support switchable keyboard layouts), optional **20 B TOTP seed**.
  - Decrypt only the single selected password into a temporary RAM buffer; explicitly zero buffer immediately after UART TX.
- **Power-Loss Safety:**
  - **A/B atomic flash paging** (write spare page + verify CRC/MAC + read-back check before erasing old page).
  - Enable STM32 hardware **BOR at ~2.2–2.4 V**; check AAA ADC voltage before writing; pause OLED during the ~25 ms write.
- **Anti-Theft, PIN & Dead-Man Switch:**
  - **PIN Entry:** Blind **10–12 press button-combo** (or randomized-start `0–9` dial); require ~0.8 s hold to wake from pocket sleep; write failed-attempt strike to flash **before** verifying PIN; auto-wipe after *N* failures (+ optional Duress PIN).
  - **Dead-Man Check-In Timer:** STM32 RTC daily silent heartbeat + dual trigger (e.g., **30 days OR 100 unlocks**; `VBAT` clock-loss triggers Soft Lock). Reset only via **HMAC/Ed25519 challenge-response** with paired home Dock (`K_DOCK`).
  - **Staged Expiry:** Warning (`5d left`) → Soft Lock (`Dock Required` / emergency key override) → Hard Wipe (send `CMD_WIPE_BONDS` to Comms, erase & zero all vault flash + `MVK`; optional irreversible `RDP Level 2` brick).
- **Offline TOTP:** Computes standard RFC 6238 6-digit codes from RTC UTC time (synced at Dock check-in) and injects via HID or displays with 30 s bar.

### 5.2 On-Device UX (3 Side Buttons + Portrait OLED)
- **Navigation:** Top (`Up` / Left-Half), Middle (`Select` / Long-Press Panic Lock), Bottom (`Down` / Right-Half); `Top+Bottom` = `Back`.
- **Fast Browsing:** Recent/Favorites Top-5 immediately after unlock + `[A–M] | [N–Z]` jump filter.
- **New Password Flow:** 1-click recipe (`20-char Full`, `16-char Alphanum`, `Passphrase`, `PIN`) → saved username → short label via a **three-way character picker** (one button per third of the characters left, 3 to 5 presses each; it replaced the binary-split picker on 2026-12-22) → live **`Type it` / `Again` (confirm box) / `New one` / `Save`**.
- **Own passwords, usernames and 2FA keys** are typed on the Key with the same picker, checked on screen once and then saved; saved entries can be edited (`docs/key_firmware_plan.md`, "Own passwords, 2FA keys and editing").

### 5.3 Comms MCU Firmware (`nRF52840` — Zephyr / nRF Connect SDK)
- **Strict 1-Way Framed UART Receiver (`Vault TX → Comms RX`):**
  - Packet format: `[SYNC][CMD][LEN][PAYLOAD][CRC16]` (512 B ring buffer).
  - Supported commands: `CMD_MODE_BLE(slot)`, `CMD_MODE_USB`, `CMD_PAIR(slot, 6_digit_passkey)`, `CMD_TYPE_HID(keycodes)`, `CMD_WIPE_BONDS`.
- **BLE Security Lockdown:** Enforce **BLE Security Mode 1, Level 4** (Authenticated LESC + Bonding, reject Legacy & Just Works, refuse HID TX unless link is actively encrypted). Accept Vault-generated 6-digit passkey via `bt_passkey_set` so pairing needs zero return wire.
- **Hardening:** RAM-only keystrokes (never log to flash), disable BLE OTA and USB DFU, enable Secure Boot + `APPROTECT`.

### 5.4 Optical IR Protocol (`9600-baud Hardware UART`, 8N1)
- **Backup Export (`Key → Dock`, strictly 1-way, `IR_RX` OFF):**
  - Key computes `SHA-256(vault.enc)` and displays short human-readable fingerprint (e.g., `482-917`) on Key OLED.
  - Key continuously loops 64-byte `CRC-32` chunks of `vault.enc` (~9 s/pass for 8 KB).
  - Dock auto-detects `HELLO_BACKUP`, collects all chunks, writes `vault.enc` to SD/flash, **reads back from storage**, computes `SHA-256`, and displays `SAVED 482-917 ✓` on Dock OLED. User compares both screens and lifts Key.
- **Restore (`Dock → Key`, 2-way with `ACK/NACK`):**
  - User selects snapshot on Dock OLED (shows file hash `482-917`) and enters `Restore` menu on Key (enables `IR_RX`).
  - Dock streams 64-byte `CRC-32` chunks; Key replies `ACK`/`NACK` on `IR_TX`.
  - Key verifies whole-file **AES-256-GCM tag** with user's 24-word Backup Key, writes & reads back A/B flash, and displays matching `482-917 ✓`.
- **Check-In (`Key ↔ Dock`, auto-detected):** ~1 s challenge-response resetting dead-man timer and syncing UTC clock from Dock RTC.

---

## 6. Workstream 4: Prototyping, Manufacturing & Verification Checklist

1. **Phase 1 — Breadboard Proof-of-Concept:** Validate 1-way `Ioff` UART, `nRF52840` BLE LESC L4 with app-supplied passkey, `STM32` A/B flash + BOR + 100 µF ride-through, and 9600-baud 940 nm IR transfer inside a test baffle block.
2. **Phase 2 — Custom PCB & Enclosure Fit:** Verify 15° sled tilt-in assembly, `TPS610986` startup into `100 µF` at `0.9 V`, Bluetooth range through smoked-resin/Nylon windows with metal cheeks, and 940 nm transmission through the inside-tinted resin lens.
3. **Phase 3 — Production Security Lockdown:**
   - Enable STM32 `RDP Level 1` (or `Level 2` once finalized) and nRF52840 `APPROTECT` after final battery-bay SWD flashing.
   - *(Optional after 2+ weeks of daily carry testing)* Apply selective black epoxy or black electronics silicone potting strictly over the Trusted Vault core (preserving air pocket over the `nRF52840` antenna, gasket over OLED, and clearance around switches/USB-C).
