# Key_N_Dock — Phase 1 Breadboard Proof-of-Concept & Bench Verification Guide

> [!NOTE]
> **Superseded / Archived Reference:** Phase 1 pivoted from this `$250` solderless breadboard build to the unified **`100.0 × 100.0 mm` snap-apart Rev A Dev Board** (see [`hardware/dev_board/dev_board_guide.md`](../hardware/dev_board/dev_board_guide.md) and [`docs/pin_connections_netlist.md`](./pin_connections_netlist.md)). This guide and [`docs/phase1_breadboard_bom.csv`](./phase1_breadboard_bom.csv) are kept for historical reference only, though the 5 bench verification procedures below remain useful bring-up checklists for the Rev A Dev Board.

Before ordering custom 4-layer Rev 0.3 JLCPCB PCBs and JLC3DP metal/Nylon/SLA enclosures, **Phase 1** validates every high-risk electrical, cryptographic, RF, USB, and 940 nm optical block on two 830-tie breadboards using off-the-shelf dev boards and **exact target silicon** on SMD-to-DIP adapter PCBs.

> **Source BOM:** Every line item, supplier, and cost below maps 1:1 to [phase1_breadboard_bom.csv](file:///c:/Users/spinn/Desktop/Key_N_Dock/docs/phase1_breadboard_bom.csv).

---

## 1. Estimated Shopping Budget Breakdown

| Priority Tier | Line Items | Est. Subtotal (USD) | What It Covers |
| :--- | ---: | ---: | :--- |
| **Core Required** | 34 | **$250.55** | All 3 MCU dev boards (`NUCLEO-L432KC`, `nRF52840-DK`, `Raspberry Pi Pico H`), exact power/isolation ICs (`TPS61099`, `LM66100`, `TPS22919`, `SN74LVC1G125`, `TS3USB221`, `XC6206`), exact 940 nm SMD optics + `TLV3201` + `DRV5032`, 2× OLEDs, 2× `RV-3028-C7` breakouts, `ATECC608B`, SPI microSD, DIP adapters, breadboards & passives. |
| **Optional** | 4 | **$116.27** | Zero-solder TI EVMs (`TPS61099EVM-023` `$53.90`, `TS3USB221EVM` `$42.37`), standalone `STLINK-V3MINIE` (`$14.50`), and 5 mm through-hole 940 nm quick bring-up pair (`TSAL6100` + `BPV10NF` + `LM393P`, `$5.50`). |
| **Core + Optional (All Parts)** | **38** | **$366.82** | Complete parts order if adding optional zero-solder EVMs and spare bring-up aids. |
| **Tooling** *(skip if already owned)* | 5 | **$400.00** | µA-capable DMM (`$65`), 8-ch 24 MHz USB logic analyzer (`$15`), 2-ch 50–100 MHz oscilloscope (`$200`), 0–30 V adjustable bench PSU (`$55`), and fine-tip iron/hot-air rework kit (`$65`). |
| **Grand Total (Parts + Tooling)** | **43** | **$766.82** | Full lab bring-up from scratch. |

### Core Required Breakdown by Circuit Block

| Block | Core Lines | Core Required (USD) | Optional (USD) | Block Total (USD) |
| :--- | ---: | ---: | ---: | ---: |
| `MCU_Dev_Boards` | 5 | `$92.65` | `$14.50` | `$107.15` |
| `Power_Isolation` | 14 | `$63.35` | `$96.27` | `$159.62` |
| `Optical_Interlock` | 9 | `$33.30` | `$5.50` | `$38.80` |
| `UI_RTC_SE_Storage` | 6 | `$61.25` | `$0.00` | `$61.25` |
| `Bench_Tooling` | — | `$0.00` | — | `$400.00` *(Tooling)* |
| **Total** | **34 Core** | **`$250.55`** | **`$116.27`** | **`$766.82`** |

> **Budget-Saving Option (`~$195` Lean Core):** If you already own a J-Link/SWD debugger and want to minimize upfront spend, replacing `nRF52840-DK` (`$48.95`) with `Seeed Studio XIAO nRF52840` (`102010448`, `$10.38`) and sharing one `Pimoroni RV3028` (`$16.50`) cuts Core Required by `$55.07`. However, **`nRF52840-DK` is strongly recommended**: its `P22` current-measurement jumper and onboard J-Link OB make `0.00 V` power-gating trivial to measure **and** let you flash the Rev 0.3 Key PCB's snap-off `J_SWD_COMMS` 2.54 mm header directly without buying an external J-Link!

---

## 2. 1:1 Mapping: Phase 1 Breadboard ↔ Rev 0.3 Key & Dock PCBs

Every critical firmware peripheral and analog/power invariant is exercised on identical silicon before laying copper:

| Functional Block | Rev 0.3 Final PCB Part | Phase 1 Breadboard Equivalent | Why Firmware & Electrical Behavior Match 1:1 |
| :--- | :--- | :--- | :--- |
| **Key Vault MCU** | `STM32L431CCT6` (LQFP-48, B.Cu) | `NUCLEO-L432KC` (UFQFPN-32; alt `NUCLEO-L433RC-P`) | Identical STM32L43x Cortex-M4 80 MHz core, 256 KB Flash (`2 KB` pages), 64 KB SRAM, NIST HW TRNG, `USART TXINV/RXINV`, hardware BOR, and `STOP2` low-power registers. **Bonus:** the Nucleo's onboard `ST-LINK/V2-1` plugs straight into the Rev 0.3 Key PCB's lower snap-off 2.54 mm `J_SWD_VAULT` header later. *(Keep USB peripheral unused in firmware to mirror `STM32L431` having no USB.)* |
| **Key Comms MCU** | `Raytac MDBT50Q-1MV2` (`nRF52840`, B.Cu) | `Nordic nRF52840-DK` (`PCA10056`) | Exact `nRF52840` silicon running identical Zephyr/nRF Connect SDK BLE LESC Level 4 HID + native `USBD` HID stack. Cutting/lifting `SB40` or feeding `VDD_nRF` through `P22` lets `TPS22919 #1` drop `nRF52840` to `0.00 V`. Onboard J-Link OB (`P19`/`P20`) flashes Rev 0.3 upper snap-off `J_SWD_COMMS` later. |
| **Dock Controller** | Bare `RP2040` + `W25Q64JV` + 12 MHz Xtal (F.Cu) | `Raspberry Pi Pico H` (`SC0917`) | Exact `RP2040` silicon with native USB 1.1 (Read-Only MSC), `UART0` GPIO invert (`gpio_set_outover`), `I2C0`, and `SPI1`. Identical `.uf2` / C SDK binary runs unmodified on the final bare-RP2040 Dock PCB. |
| **AAA Boost & OR-ing** | `TPS61099DRVR` + `2× LM66100DCKR` + `XC6206P332MR-G` | Exact same ICs on WSON-6 / SC70-6 / SOT-23-3 DIP adapters | Validates real `0.90 V` AAA cold-start into `88 µF` (`4× 22 µF`), `3.28 V` Basic-resistor feedback divider (`310 kΩ / 100 kΩ`), and seamless zero-droop failover to USB-C `XC6206` 3.3 V LDO when AAA is removed. |
| **1-Way Isolation Moat** | `SN74LVC1G125DRYR` (DFN-6) + `2× TPS22919DCKR` + `TS3USB221ERSER` (UQFN-10) | `SN74LVC1G125DBVR` (SOT-23-5) + `2× TPS22919DCKR` + `TS3USB221DRCR` (VSON-10 0.5 mm) | Exact same TI `Ioff`-rated silicon and `24 Ω` QOD load switches in hand-solderable adapter packages. Physically split Breadboard #1's left and right power rails to replicate the `3.0 mm` PCB isolation moat. |
| **940 nm Optical Air-Gap** | Key: `XYC-IR26C-LX4` + `VEMT2023SLX01`<br>Dock: `VSMY2940GX01` + `VEMT2020X01`<br>+ `2× TLV3201AIDCKR` + `DRV5032FADBZR` | Exact same 4 SMD optical parts on 2-pin carrier strips + `TLV3201AIDBVR` (SOT-23-5) + `DRV5032FADBZR` + 15 mm baffle + tinted SLA resin coupon | Verifies real phototransistor sensitivity, `±10°`/`±15°` alignment tolerance, `15.0 mm` baffle crosstalk rejection, `1.2 mm` tinted SLA resin attenuation, and ambient sunlight immunity at `9600 8N1`. |
| **UI, RTC, SE & Storage** | `2× SSD1306` OLED, `2× RV-3028-C7`, `ATECC608B`, `Molex 503398-1892` microSD | `2× 0.96" I2C OLED`, `2× Pimoroni PIM449`, `ATECC608B-SSHDA-T` (SOIC-8), `Adafruit 4682` SPI microSD | Exact I2C addresses (`0x3C`, `0x52`, `0x60`), `45 nA` `VBACKUP` hold-up test with `4× 22 µF` MLCC, `32.768 kHz CLKOUT`, hardware PIN retry counter, and FAT32 read-back SHA-256 verification. |

### Breadboard Layout & Domain Separation Rule

```text
+-------------------------------------------------------------------+      +------------------------------------+
|              BREADBOARD #1: POCKET KEY (830-Tie)                  |      |    BREADBOARD #2: OPTICAL DOCK     |
|                                                                   |      |             (830-Tie)              |
|  [VAULT DOMAIN: VAULT_3V3]     | MOAT |  [COMMS DOMAIN: 0.00V]    |      |  [DOCK_3V3 via Pico USB-C / LDO]   |
|  - 1xAAA -> TPS61099 -> LM66100|      |  - TPS22919 #1 -> C_3V3   |      |  - Raspberry Pi Pico H (RP2040)    |
|  - USB-C -> XC6206  -> LM66100 | ---> |  - TPS22919 #2 -> C_VBUS  |      |  - Pimoroni RV-3028 (0x52) + Coin  |
|  - 4x22uF (88uF) Hold-Up Bank  | 1-WAY|  - SN74LVC1G125 (Ioff)    |      |  - 0.96" I2C OLED (0x3C)           |
|  - NUCLEO-L432KC (Vault MCU)   | ONLY |  - TS3USB221 (USB D+/D-)  |      |  - SPI microSD Breakout (SPI1)     |
|  - RV-3028 + ATECC608B + OLED  |      |  - nRF52840-DK (P22 ext)  |      |  - 2x Tactile Buttons + Status LED |
|  - DRV5032 Hall + AO3401A Gate |      |                           |      |                                    |
|  - Key IR_TX / IR_RX + TLV3201 |======+=== 15 mm Baffle + Resin ==+======|  - Dock IR_RX / IR_TX + TLV3201    |
+-------------------------------------------------------------------+      +------------------------------------+
```

**Wiring Discipline:**
1. **Never jumper `VAULT_3V3` to `COMMS_3V3`** except through `TPS22919 #1`. Use a dedicated red rail for `VAULT_3V3` and an orange/yellow rail for `COMMS_3V3`.
2. **Share only `GND`** across the Key isolation gap, plus the 4 controlled crossings (`TPS22919 #1`, `TPS22919 #2`, `SN74LVC1G125` 1-way `VAULT_TX`, and `TS3USB221` gated `D+/D-`).
3. **Nucleo Power Jumper (`JP1` / `3V3`):** Disconnect the Nucleo's onboard ST-LINK 3.3 V regulator jumper when running Tests #1, #2, and #4 from the AAA boost / USB-C `XC6206` OR-ing stage so the ST-LINK does not silently back-power `VAULT_3V3`!

---

## 3. Phase 1 Pass/Fail Bench Verification Plan (5 Mandatory Tests)

Run all 5 tests in order. **Do not release Rev 0.3 Gerbers/PCBA until every test records a clean PASS.**

### Test 1: `0.00 V` Idle Rail & Zero Back-Powering Across Isolation Barrier
- **Blocks Under Test:** `TPS22919 #1` (`COMMS_3V3`), `TPS22919 #2` (`COMMS_VBUS`), `SN74LVC1G125DBVR` (`Ioff` data diode), `NUCLEO-L432KC`, `nRF52840-DK` (fed via `P22` external VDD).
- **Procedure:**
  1. Power Vault domain at `3.28 V`. Hold `COMMS_EN = LOW` (`100 kΩ` pull-down) and `USB_EN = LOW` (`100 kΩ` pull-down). Connect USB-C `5 V` upstream to `TPS22919 #2` input.
  2. Measure `COMMS_3V3` and `COMMS_VBUS` with DMM (mV range).
  3. **Fault-Injection Stress:** Deliberately drive `VAULT_TX` (`PA9`) HIGH (`3.3 V`) and toggle a `115200` baud square wave into `SN74LVC1G125` input `A` (with `100 Ω` series resistor) while `COMMS_3V3` is OFF. Measure voltage on `COMMS_3V3` and `nRF52840 P0.08`, and measure current into `SN74LVC1G125` pin `A`.
  4. Assert `COMMS_EN = HIGH` for `500 ms`, then de-assert `COMMS_EN = LOW`; capture `COMMS_3V3` fall time on oscilloscope (`24 Ω` QOD discharging `4.7 µF` decoupling cap).
  5. Measure total Vault `STOP2` deep-sleep current on `VAULT_3V3` with OLED/Comms/IR off.
- **Pass Criteria:**
  - Idle `COMMS_3V3` **< 5 mV (`0.00 V` on DMM)** and `COMMS_VBUS` **< 5 mV**.
  - During `VAULT_TX` `3.3 V` fault injection: `COMMS_3V3` rises **< 10 mV**, `nRF52840 P0.08` **< 10 mV**, and `SN74LVC1G125` input leakage **< 5 µA** (zero parasitic back-powering).
  - `COMMS_3V3` QOD fall time (`3.3 V → 0.1 V`) **< 1 ms**.
  - Vault `STOP2` idle draw **< 10 µA** (target `~3.7 µA` on final PCB; breadboard flux/Nucleo leakage allowed up to `10 µA` if accounted for).

---

### Test 2: `0.90 V` AAA Boost Startup (`88 µF`) + BOR Mid-Write Power-Pull + RTC Hold-Up
- **Blocks Under Test:** `TPS61099DRVR` + `2.2 µH` inductor + `310 kΩ / 100 kΩ` FB divider, `LM66100 #1`, `4× 22 µF` (`88 µF`) `VAULT_3V3` hold-up bank, `NUCLEO-L432KC` internal Flash & BOR, `RV-3028-C7` + `4× 22 µF` `VBACKUP` bank.
- **Procedure:**
  1. Set bench PSU to **`0.90 V`** (current limit `500 mA`) to simulate a deeply discharged AAA cell. Apply power to `TPS61099DRVR` `VIN` loaded by the discharged `88 µF` bank + `NUCLEO-L432KC` + OLED. Capture `VIN`, `SW`, and `VAULT_3V3` on oscilloscope.
  2. Repeat startup with a real `1.2 V` Eneloop AAA cell and verify `VAULT_3V3` regulation (`3.28 V ± 2%`) under `40 mA` active load (OLED + BLE Comms simulated load).
  3. **Atomic Flash Write + Sudden Battery Pull:** Enable STM32 `BOR_LEVEL_3` (`~2.5 V`). Run a firmware loop writing 128-byte AES-256-GCM slots alternately to Vault Bank A / Bank B (`docs/protocols.md §1`). Yanking the AAA lead mid-write (10 trials), capture `VAULT_3V3` droop rate on scope and verify after re-inserting AAA that **zero** pages are corrupted and the previous valid A/B bank mounts cleanly with intact GCM auth tags.
  4. **RTC Hold-Up Check:** Charge `RV-3028-C7` `VBACKUP` (`4× 22 µF` low-leakage MLCC, **not** electrolytic!) via internal trickle charger (`1 kΩ`), remove `VAULT_3V3` for **15 minutes** (extrapolating `dV/dt` across `3.1 V → 1.1 V`), reconnect, and confirm UTC timestamp incremented accurately without `PORF`/`BSF` time loss.
- **Pass Criteria:**
  - Clean monotonic startup at **`0.90 V` VIN** into `88 µF` with no latch-up or brownout oscillation; steady `VAULT_3V3 = 3.22–3.34 V`.
  - Hold-up droop from `3.28 V → 2.50 V` under `6 mA` flash write lasts **`≥ 10 ms`** (`88 µF × 0.78 V / 6 mA ≈ 11.4 ms`), and **10/10** sudden battery pulls leave Vault A/B integrity 100% intact.
  - `RV-3028-C7` `VBACKUP` droop rate **≤ 35 mV/min** (confirming `> 55 min` real AAA-swap hold-up margin).

---

### Test 3: `nRF52840` BLE LESC Level 4 Passkey Bonding Over Strictly 1-Way `115200` UART
- **Blocks Under Test:** `NUCLEO-L432KC` (`USART1_TX`), `SN74LVC1G125DBVR` (1-way barrier), `TPS22919 #1`, `nRF52840-DK` (`UARTE0_RX` `P0.08`, BLE 5 HID), `0.96"` OLED, USB Logic Analyzer.
- **Procedure:**
  1. Physically verify **only ONE signal wire** (`VAULT_TX → SN74LVC1G125 → nRF52840 P0.08`) crosses the moat—no RX, no CTS/RTS, no ACK pin.
  2. Vault firmware generates a 6-digit passkey from STM32 HW TRNG, displays it on the Vault OLED, asserts `COMMS_EN = HIGH`, waits **`250 ms`**, and sends framed `CMD_PAIR` (`0xA5 0x5A 0x12 ... CRC16`, `docs/protocols.md §2`) at `115200 8N1`.
  3. Pair a smartphone or PC host via BLE HID Keyboard. Enter the 6-digit passkey on the host and verify LESC Level 4 (MITM + Secure Connections) encryption is established (attempt pairing with a wrong passkey first and confirm rejection).
  4. Send a 32-character mixed-case/symbol password via `CMD_TYPE_HID` (`15 ms` inter-frame pacing) while capturing the UART stream on the logic analyzer.
  5. Immediately after `CMD_TYPE_HID` + `2-byte 0x00` guard, drive `VAULT_TX = LOW`, wait `5 ms`, de-assert `COMMS_EN = LOW`. Repeat 20 back-to-back injections.
- **Pass Criteria:**
  - **20/20** cold-boot-to-inject cycles succeed with **0 dropped or garbled characters** and **0 UART buffer overruns** on `nRF52840`.
  - Wrong passkey or unencrypted BLE GATT write is rejected by `nRF52840`.
  - Total cold-boot + reconnect + 32-char injection latency **< 2.5 s**, returning to `0.00 V` Comms rail within `10 ms` of completion.

---

### Test 4: USB-C `VBUS` & `D+/D-` Gating + Dead-AAA Fallback Power
- **Blocks Under Test:** USB-C 16-pin breakout (`5.1 kΩ` on `CC1`/`CC2`), `XC6206P332MR-G` LDO, dual `LM66100DCKR` ideal diodes, `TPS22919 #2` (`COMMS_VBUS`), `TS3USB221DRCR` (`D+/D-` mux + `BSS138` `OE#` inverter), `NUCLEO-L432KC`, `nRF52840-DK` (`nRF USB` port).
- **Procedure:**
  1. **Dead-AAA Fallback:** Remove the AAA cell completely (`TPS61099` input = `0 V`). Plug USB-C into a USB-C host/PD port (verify `5.1 kΩ` CC pull-downs negotiate `5 V` from a C-to-C cable!). Confirm `XC6206` → `LM66100 #2` powers `VAULT_3V3` at `3.30 V`, Vault boots cleanly, and `TPS61099` output sees **zero reverse current** (blocked by `LM66100 #1`).
  2. **Silent Enumeration Check (Locked State):** While Vault is locked (`COMMS_EN = 0`, `USB_EN = 0`), confirm host OS (`Device Manager` / `lsusb` / `dmesg`) sees **zero USB device connect events**, `COMMS_VBUS = 0.00 V`, and `TS3USB221 OE# = HIGH` (Hi-Z).
  3. **Active USB HID Injection:** Unlock Vault, select USB mode → Vault runs exact sequence (`COMMS_EN = 1` → wait `100 ms` → `USB_EN = 1` → wait `200 ms` → send `CMD_MODE_USB` + `CMD_TYPE_HID`). Verify clean USB HID enumeration and 32-char password typing on host.
  4. **Clean Teardown:** Vault sets `USB_EN = 0` → `VAULT_TX = 0` → `COMMS_EN = 0`. Confirm host cleanly disconnects USB HID with no port overcurrent or enumeration hang across 10 cycles.
  5. **Hot-Swap Seamless Transition:** With both AAA (`3.28 V`) and USB-C (`3.30 V`) connected, unplug USB-C mid-UI navigation and verify `VAULT_3V3` drops `< 100 mV` with zero STM32 reset.
- **Pass Criteria:**
  - USB-C C-to-C cable delivers `5.0 V` via `5.1 kΩ` CC1/CC2 pull-downs; Vault boots reliably with **no AAA cell installed**.
  - **0** spurious USB enumerations while locked (`USB_EN = 0`).
  - **10/10** clean USB HID enumerate → type → disconnect cycles through `TS3USB221DRCR` with zero CRC/enumeration retries.
  - Zero MCU brownout reset when hot-unplugging USB-C onto AAA battery.

---

### Test 5: `9600`-Baud `940 nm` Optical Air-Gap (Through Baffle + Tinted Resin) & Hall Interlock
- **Blocks Under Test:** Key (`XYC-IR26C-LX4` + `VEMT2023SLX01` + `TLV3201` + `DRV5032FADBZR` + `2× AO3401A` + `BSS138`), Dock (`VSMY2940GX01` + `VEMT2020X01` + `TLV3201` + `BSS138` + `Raspberry Pi Pico H` + SPI microSD), `15.0 mm` matte-black dual-tube baffle, `1.2 mm` inside-tinted clear SLA resin sample, `N52 D5×2 mm` magnets.
- **Procedure:**
  1. **Hall Interlock Verification:** With magnets removed, confirm `DRV5032` output is HIGH, `AO3401A` `IR_PWR` is `0.00 V`, and Key IR LED + phototransistor + `TLV3201` draw `0.0 µA`. Bring `N52 D5×2 mm` magnet within `3–5 mm` (through a plastic/resin spacer) and verify `DRV5032` asserts LOW, `IR_PWR` turns ON (`3.28 V`), and `STM32 PA7 EXTI` wakes the Vault. Also verify `IR_RX_EN` secondary `AO3401A` keeps `IR_RX` + `TLV3201` at `0.00 V` during 1-way Backup Export.
  2. **Optical Margin & Crosstalk Test:** Mount Key side-looking pair (`15.0 mm` pitch) facing down into Dock top-view pair (`15.0 mm` pitch) separated by `4–6 mm` air gap + the `15 mm` matte-black baffle + the **`1.2 mm` tinted SLA resin coupon**. Probe the phototransistor collector/load resistor and `TLV3201` output on oscilloscope while sending `9600 8N1` (`TXINV = 1`, idle = LED OFF) frames.
  3. **Ambient Light Stress:** Shine a bright desk lamp (`> 2000 lux`) and indirect/direct window sunlight onto the tinted resin window while repeating Step 2. Verify daylight filter + `TLV3201` threshold resistor keep `UART_RX` cleanly idle with zero false start bits.
  4. **End-to-End Backup & Restore + microSD Verification:**
     - Run 1-way **Backup Export** (`Key → Dock`, `64 KB` mock `vault.enc`, `1024 × 64 B` frames with Ethernet `CRC-32`, `docs/protocols.md §3.2`). Verify Dock writes `vault.enc` to microSD, **reads it back**, computes matching `SHA-256`, and displays the exact 6-digit `NNN-NNN` fingerprint matching the Key OLED.
     - Run 2-way **Restore** (`Dock → Key` with `IR_RX_EN = ON` and `ACK`/`NACK`) and verify bit-exact recovery + **Dead-Man Check-In** (`HMAC-SHA256` UTC sync from Dock `RV-3028-C7`).
- **Pass Criteria:**
  - Hall switch triggers reliably at `≥ 3.5 mm` spacer distance; `IR_PWR = 0.00 V` when undocked; `IR_RX_PWR = 0.00 V` during 1-way Backup Export.
  - Oscilloscope shows clean `TLV3201` digital edges with **≥ 3× SNR voltage margin** above comparator threshold through the `1.2 mm` tinted SLA resin under bright lamp/sunlight, and **0 mV** TX→RX optical crosstalk across the `15 mm` baffle.
  - Full `64 KB` Backup Export completes in **`< 90 s`** with **`< 1%` frame retry/drop rate** and **100% bit-exact SHA-256 match** after microSD read-back.

---

## 4. Practical Tips for Soldering Tiny SMD Chips onto DIP Adapters

Hand-soldering `WSON-6` (`2.0×2.0 mm`), `VSON-10` (`0.5 mm` pitch), and `SC70-6` (`0.65 mm` pitch) for breadboard testing is straightforward if you follow four rules:

1. **Keep the `TPS61099DRVR` (`WSON-6`) Switching Loop OFF the Breadboard:**
   - Breadboard spring rails add `~20–50 nH` per jumper, which will make a `1 MHz+` boost converter oscillate or overshoot.
   - **Fix:** Solder `TPS61099DRVR` onto the `WSON-6` DIP adapter using tacky flux + `63/37` leaded solder paste (or pre-tinned flat pads) with hot air (`300–320 °C`, low airflow so the 2 mm chip doesn't blow away). Then solder a `10 µF 0603/0805` input cap (`VIN–GND`), the `2.2 µH` inductor (`VIN–SW`), and a `10 µF` output cap (`VOUT–GND`) **directly onto the DIP adapter pads/header shoulders** before plugging the adapter into the breadboard!
   - Verify with a DMM in diode/continuity mode that `VIN`, `SW`, `VOUT`, and `GND` have **no shorts** before applying `0.9 V` (current-limited to `100 mA` on your bench PSU).
2. **`TS3USB221DRCR` (`VSON-10`, 0.5 mm Pitch) USB Signal Integrity:**
   - We specifically selected the **`DRCR` (`VSON-10`, 0.5 mm pitch)** package for Phase 1 instead of the final PCB's `ERSER` (`UQFN-10`, 0.4 mm pitch)—exact same silicon, much easier to inspect and rework.
   - Pre-tin the adapter pads lightly, apply generous tacky flux, seat the chip with tweezers, and reflow with hot air until surface tension snaps it centered. Run a tightly twisted pair (`< 40 mm`) from the USB-C breakout's `D+/D-` pins directly to the adapter pins and on to the `nRF52840-DK` USB pins (USB 1.1 Full-Speed `12 Mbps` HID tolerates short twisted jumpers easily!).
3. **`SC70-6` (`LM66100`, `TPS22919`) & `SOT-23-5` (`SN74LVC1G125DBVR`, `TLV3201AIDBVR`):**
   - Tin **one corner pad** on the DIP adapter first. Slide the IC into place with fine tweezers while melting that tack pad to align all legs flat. Apply tacky flux and drag-solder the remaining pins with a fine chisel tip (`310 °C`). Inspect pin-to-pin clearance under a phone macro camera or loupe and scrub off flux residue with `99% IPA` (flux residue ruins `µA` sleep measurements!).
4. **`ATECC608B-SSHDA-T` (SOIC-8) Irreversible-Lock Warning:**
   - Order **2× chips** (included in the BOM). On `ATECC608B`, locking the `Config` and `Data` zones is **permanent and irreversible**. Keep Chip #1 unlocked while debugging I2C wake (`0x00` pulse) and command framing; only lock a chip once your personalization script passes dry-run verification.
5. **Quick Zero-Solder Escape Hatch:**
   - If you want to validate firmware immediately while waiting on adapter soldering, check the 4 `Optional` rows in [phase1_breadboard_bom.csv](file:///c:/Users/spinn/Desktop/Key_N_Dock/docs/phase1_breadboard_bom.csv): `TPS61099EVM-023` (`$53.90`), `TS3USB221EVM` (`$42.37`), and the 5 mm plug-in `TSAL6100`/`BPV10NF`/`LM393P` set (`$5.50`) drop straight onto the bench with zero SMD soldering.
