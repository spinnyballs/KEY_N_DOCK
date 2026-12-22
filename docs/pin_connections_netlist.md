# Key_N_Dock Rev A — Pin-by-Pin Schematic Netlist Cheat Sheet

Use this guide directly when wiring the **`100 × 100 mm` Snap-Apart Dev Board** (or final miniature Key & Dock) in **EasyEDA Pro** or **KiCad**. Always connect by **symbol pin name** on the official LCSC `Cxxxxx` symbol (EasyEDA Pro imports factory-verified pin numbers automatically when you search each `Cxxxxx` code).

> [!WARNING]
> **Corrected 2026-12-18 after a datasheet review (Roshan approved):** the `TPS61099` feedback reference is `1.0 V`, not `0.8 V`, and `LM66100` `CE` goes to the chip's own `VOUT`, not to `GND`. The rows for `U3`, `U5` and `U6` below carry the corrected values. The modular carrier (`hardware/dev_board_mod/`) has them since 2026-12-18. **The Rev A KiCad files in `hardware/dev_board/` still carry the old values** (`4.1 V` boost, no reverse blocking) and must not be ordered without the same fixes. Where this file and a manufacturer's datasheet disagree, the datasheet wins.

> [!IMPORTANT]
> **7 Critical "Don't Miss" Schematic Traps:**
> 1. **`TPS22919` (`U7`, `U8`):** You **must** tie **`QOD` (Pin 5) directly to `VOUT` (Pin 6)** — leaving `QOD` floating disables the `24 Ω` active discharge and breaks the `0.00 V` idle invariant!
> 2. **`LM66100` (`U5`, `U6`):** Tie **`CE` (Pin 3) to the chip's own `VOUT` (Pin 6, `VAULT_3V3_PRE`)** on both chips so each one blocks reverse current. Never tie `CE` to `GND`: per TI that is the always-on setup with no reverse blocking.
> 3. **`MDBT50Q-1MV2` (`U2`):** Tie **both `VDD` (Pin 28) AND `VDDH` (Pin 30)** together to `COMMS_3V3` (Normal 3.3 V mode). Leave `nRF52840` UART TX unconnected.
> 4. **`STM32L431CCT6` (`U1`):** Pull **`BOOT0` to `GND` via `10 kΩ`**; connect **`VDDA` and `VBAT` to `VAULT_3V3`** (`+ 100 nF` & `1 µF` decoupling). Keep `VBACKUP_RTC` (`C_VB1..4`) **exclusively** for `U11 RV-3028-C7` (`45 nA`) so your AAA-swap grace window stays `~65+ min` instead of draining through STM32 `VBAT`.
> 5. **`RP2040` (`U101`):** Connect **`VREG_VOUT` (1.1 V) → all `DVDD` pins + `1 µF` + `2× 100 nF`**; connect `USB_DM`/`USB_DP` through **`27 Ω` series resistors (`R104A/B`)**; connect `BOOTSEL` button via **`1 kΩ` to `QSPI_SS` (`U102` `W25Q32JVSSIQ` `C82344` CS#)** so holding it during power-up enters USB UF2 flashing mode.
> 6. **1-Way Isolation Moat (`X = 67..72 mm`) & IR Comparator Polarity:** **ZERO** traces may carry signals from Comms back to Vault. On `U14`/`U105` (`TLV3201`), wire **`IN+` (Pin 3) = phototransistor collector (`KEY_IR_ANA`/`DOCK_IR_ANA`)** and **`IN-` (Pin 4) = `VREF` (`1.65 V`)** so IR-OFF idle outputs **HIGH** (standard non-inverted UART idle) and IR-ON outputs **LOW** (standard UART start bit).
> 7. **USB-C `36 V` OVP Wiring Order (`U15`/`U106` `ETA7014S2G` + `D2`/`D102` `SRV05-4`):** Put **`ETA7014S2G` FIRST** directly on raw USB-C `VBUS` (`+ 100 nF 50 V` cap at `IN`), and wire **`SRV05-4` Pin 5 (`VDD`) ONLY to the protected post-OVP `5 V` rail (`USB_5V` / `DOCK_5V`)** — never put a `5 V` clamp on raw `VBUS` ahead of the OVP chip or a `12 V` charger will burn it out!

---

## PART A — POCKET KEY DEV HALF (`Y = 0..53 mm`)

### A1. Power Tree: 1× AAA Boost + USB-C Fallback + Dual Ideal-Diode OR

| Component (`LCSC #`) | Pin Name | Net / Connection | Notes |
| :--- | :--- | :--- | :--- |
| **`J_AAA`** (Polarized `JST-PH 2P` / keyed `1×2`) | `1`, `2` | `AAA_VIN`, `GND` | Polarized on Dev Board to prevent reverse AAA; final Key enclosure uses mechanical `+` ribs (`0 mV` drop down to `0.7 V`) |
| **`L1`** (`C42455341`, `2.2 µH`) | `1`, `2` | `AAA_VIN`, `BOOST_SW` | Keep loop to `U3` ultra-short |
| **`C_BIN`** (`C19702`, `10 µF`) | `1`, `2` | `AAA_VIN`, `GND` | Right next to `U3 VIN` |
| **`U3` `TPS61099DRVR`** (`C2842395`) | `SW` (5) | `BOOST_SW` | To `L1` Pin 2 |
| | `VIN` (6) | `AAA_VIN` | Raw `0.9–1.5 V` AAA input |
| | `EN` (4) | `AAA_VIN` | Always enabled (auto `400 nA` PFM sleep!) |
| | `GND` (1) + `EP` (7) | `GND` | Solid ground pour + thermal vias |
| | `VOUT` (2) | `BOOST_3V3` | + `C_BOUT` (`10 µF` to `GND`) |
| | `FB` (3) | `BOOST_FB` | Top branch: `R_FB1+R_FB2` (`470k + 30k = 500 kΩ`; `R_FB3` and `R_FB4` are `0 Ω`) from `BOOST_3V3` → `BOOST_FB`; Bottom branch: `R_FB5` (`220 kΩ`) from `BOOST_FB` → `GND` ⇒ **`VOUT = 1.0 × (1 + 500/220) = 3.27 V`** (TI's `FB` reference is `1.0 V`; the earlier `310 kΩ / 100 kΩ` gave `4.10 V`) |
| **`J1` USB-C** (`C165948`) | `VBUS` (all) | `USB_VBUS_RAW` | Goes straight to `U15 ETA7014` `IN` (+ `100 nF 50 V` `C_OVP1` to `GND`) |
| | `GND` / `SHIELD` | `GND` | Tie shield to `GND` |
| | `CC1`, `CC2` | `R_CC1` (`5.1 kΩ` → `GND`), `R_CC2` (`5.1 kΩ` → `GND`) | Mandatory for USB-C hosts to supply 5 V |
| | `D+` (A6+B6), `D-` (A7+B7) | `USB_CONN_DP`, `USB_CONN_DM` | Through **`D2` `SRV05-4-P-T7`** (`C85364`, Preferred `±15 kV` ESD) → `90 Ω` diff pair straight to `U10` (`TS3USB221`) |
| **`U15` `ETA7014S2G`** (`C7465500`, `SOT-23-6`) | `IN` (4) + `VCC` (5) + `EN` (2), `GND` (6) | `USB_VBUS_RAW` (`+ C_OVP1 100 nF 50 V`), `GND` | **`36 V` Active OVP Cutoff** (`< 0.1 µs` trip; survives `9–28 V` rogue chargers & hot-plug spikes!) |
| | `GND` (4) | `GND` | — |
| | `FB` (1) | `R_OVP1A/B` (`5.1 kΩ + 2 kΩ`) from `USB_VBUS_RAW` → `FB`; `R_OVP1C` (`2 kΩ`) from `FB` → `GND` | **`V_OVP = 1.26 × (1 + 7.1/2.0) = 5.73 V`** nominal (below `TPS22919` `6.0 V` abs max; the `1.21–1.31 V` reference tolerance spans `5.51–5.96 V`, so the corner can pass the `nRF52840` `5.8 V` limit: the modular carrier's `JP_OVP` puts `R_OVP1D` (`68 kΩ`) across `R_OVP1A` for a `5.51 V` setting) |
| | `OUT` (3) | **`USB_5V`** (protected `≤ 5.73 V`) | Feeds `U4` LDO, `U8` VBUS gate, `VBUS_SENSE` divider, & `D2` (`SRV05-4`) Pin 5 (`VDD`) ONLY |
| **`D2` `SRV05-4-P-T7`** (`C85364`, `SOT-23-6`) | `I/O1` (1), `I/O2` (3), `GND` (2), `VDD` (5) | `USB_CONN_DP`, `USB_CONN_DM`, `GND`, **`USB_5V`** (post-OVP!) | `±15 kV` USB ESD array (`$0` Preferred; `I/O3/4` pins 4,6 unused or parallel) |
| **`U4` `XC6206P332MR-G`** (`C5446`) | `VIN`, `GND`, `VOUT` | `USB_5V`, `GND`, `USB_LDO_3V3` | + `1 µF` input cap & `C_LDO1` (`1 µF`) output cap |
| **`U5` `LM66100DCKR`** (`C2869734`) | `VIN` (1), `GND` (2), `CE` (3) | `BOOST_3V3`, `GND`, **`VAULT_3V3_PRE`** | AAA boost ideal diode; `CE` on its own `VOUT` = reverse-current blocking; `NC` (4) & `ST` (5) float |
| | `VOUT` (6) | `VAULT_3V3_PRE` | Tied to `U6 VOUT` |
| **`U6` `LM66100DCKR`** (`C2869734`) | `VIN` (1), `GND` (2), `CE` (3) | `USB_LDO_3V3`, `GND`, **`VAULT_3V3_PRE`** | USB fallback ideal diode; `CE` on its own `VOUT` = reverse-current blocking; `NC` (4) & `ST` (5) float |
| | `VOUT` (6) | `VAULT_3V3_PRE` | Tied to `U5 VOUT`; the source that was there first keeps the load unless the other is `≥ 0.25 V` higher |
| **`JP_VAULT` + `R_JMP_V`** (`0 Ω`) | `1`, `2` | `VAULT_3V3_PRE` → **`VAULT_3V3`** | Parallel `0 Ω` + `1×2` header; remove `R_JMP_V` to measure `µA` sleep |
| **`C_H1..C_H4`** (`4× 22 µF`, `C45783`) | `1`, `2` | `VAULT_3V3`, `GND` | `88 µF` flash-write ride-through hold-up bank + `TP_V33` / `TP_KGND` |

---

### A2. 1-Way Hardware Isolation Moat (`X = 67..72 mm`)

| Component (`LCSC #`) | Pin Name | Net / Connection | Security Function |
| :--- | :--- | :--- | :--- |
| **`U7` `TPS22919DCKR`** (`C2149796`) | `IN` (1), `GND` (2) | `VAULT_3V3`, `GND` | Switches power to Untrusted Comms |
| | `ON` (3) | `COMMS_EN` (`+ 100 kΩ R_PD1 → GND`) | Hardware default OFF (`0.00 V`) at reset |
| | `QOD` (5) + `VOUT` (6) | **Tied together** → `COMMS_3V3_PRE` | **`24 Ω` active discharge to `0.00 V`** |
| **`JP_COMMS` + `R_JMP_C`** (`0 Ω`) | `1`, `2` | `COMMS_3V3_PRE` → **`COMMS_3V3`** | Remove `R_JMP_C` to verify `0.00 µA` Comms idle |
| **`U8` `TPS22919DCKR`** (`C2149796`) | `IN` (1), `GND` (2) | `USB_5V`, `GND` | Gates 5 V `VBUS` detect to `nRF52840` |
| | `ON` (3) | `USB_EN` (`+ 100 kΩ R_PD2 → GND`) | OFF unless user explicitly selects USB HID |
| | `QOD` (5) + `VOUT` (6) | **Tied together** → **`COMMS_VBUS`** | **`24 Ω` active discharge to `0.00 V`** |
| **`U9` `SN74LVC1G125DRYR`** (`C7598677`) | `OE#` (1), `GND` (3) | `GND`, `GND` | Permanently enabled when Comms powered |
| | `A` (2) | `VAULT_TX` (via `100 Ω` series R) | `Ioff` input — zero leakage when `VCC = 0 V` |
| | `Y` (4) | **`COMMS_RX`** (`+ 100 kΩ → GND`) | **Strictly 1-way `TX → RX` (zero return wire)** |
| | `VCC` (6) | **`COMMS_3V3`** (`+ 100 nF`) | Powered from Comms rail, NOT Vault! |
| **`Q3` `BSS138`** (`C7420339`) | `G`, `S`, `D` | `USB_EN`, `GND`, `USB_MUX_OE_N` | Inverts active-HIGH `USB_EN` → active-LOW `OE#` (`+ 100 kΩ` pull-up to `VAULT_3V3` so default is disconnected!) |
| **`U10` `TS3USB221ERSER`** (`C129313`) | `VCC` (1), `GND` (5), `S` (2) | `VAULT_3V3` (`+100 nF`), `GND`, `GND` | `S = GND` selects Port 1 (`1D±`) |
| | `OE#` (10) | `USB_MUX_OE_N` | High = Hi-Z isolated; Low = USB connected |
| | `D+` (3), `D-` (4) | `USB_CONN_DP`, `USB_CONN_DM` | From USB-C connector `J1` |
| | `1D+` (9), `1D-` (8) | **`COMMS_USB_DP`**, **`COMMS_USB_DM`** | To `MDBT50Q-1MV2` `D+`/`D-` (`2D±` float) |

---

### A3. Trusted Vault MCU (`U1` `STM32L431CCT6`, `C486681`), Peripherals & Key Optics

| `U1` Pin Name | Net Name | Connected Destination | Notes |
| :--- | :--- | :--- | :--- |
| `VDD` (all), `VDDA` | `VAULT_3V3` | Decouple each with `100 nF` (`C_M1..3`) + `1 µF` (`C_M4`) | Clean analog supply for AAA ADC |
| `VSS` (all), `VSSA` | `GND` | Solid internal L2 GND plane | — |
| `VBAT` | `VAULT_3V3` | Tie to `VAULT_3V3` (do **not** share `VBACKUP_RTC`!) | Keeps `U11 RV-3028` `VBACKUP` (`4× 22 µF` `C_VB1..4`) at `45 nA` for `~65+ min` AAA swap |
| `NRST` | `VAULT_NRST` | `J_SWD_V` Pin 4 + `100 nF` to `GND` | Internal pull-up inside STM32 |
| `BOOT0` | `VAULT_BOOT0` | `10 kΩ` to `GND` | Boots from Main Flash |
| `PA13`, `PA14` | `V_SWDIO`, `V_SWCLK` | `J_SWD_V` Pins 2 & 3 (`1×5`: `3V3, SWDIO, SWCLK, NRST, GND`) | Standard `2.54 mm` ST-Link header |
| **`PA9`** (`USART1_TX`) | `VAULT_TX` | `100 Ω` → `U9` Pin 2 (`A`) + `J_LA_K` Pin 1 | Drive GPIO LOW whenever `COMMS_EN = 0`! |
| **`PB1`** | `COMMS_EN` | `U7` Pin 3 (`ON`) + `100 kΩ` PD + `J_LA_K` Pin 2 | Turns on `COMMS_3V3` |
| **`PB2`** | `USB_EN` | `U8` Pin 3 (`ON`) + `Q3` Gate + `100 kΩ` PD + `J_LA_K` Pin 3 | Enables `COMMS_VBUS` + USB `D+/D-` mux |
| **`PA5`** (`EXTI`) | `VBUS_SENSE` | Midpoint of `100 kΩ / 100 kΩ` divider from `USB_5V` to `GND` | `~2.5 V` when USB-C cable plugged in |
| **`PA6`** (`ADC1_IN11`) | `AAA_ADC` | Via **`R_ADC` (`10 kΩ`)** from `AAA_VIN` (`+ 100 nF C_ADC` to `GND`) | Protects `PA6` against AAA fault/reverse polarity; checked `≥ 1.05 V` prior to flash write |
| **`PA0`, `PA1`, `PA4`** | `BTN_UP`, `BTN_SEL`, `BTN_DN` | `SW_UP`, `SW_SEL`, `SW_DN` (`+ 100 nF` to `GND`) → **`1 kΩ` (`R_B1..3`)** → MCU pin | Internal pull-ups + RC debounce & `±15 kV` pocket-ESD limiting; all three wake from STOP2 (EXTI) |
| **`PB6`, `PB7`** (`I2C1`) | `K_I2C_SCL`, `K_I2C_SDA` | `R_I2C1/2` (`4.7 kΩ` → `VAULT_3V3`), `J_KOLED`, `OLED_FPC`, `U11 RV-3028` (`SCL`/`SDA`, `0x52`), `U12 ATECC608B` (`SCL`/`SDA`, `0x60`), `J_LA_K` Pins 4–5 | Shared Trusted I2C bus |
| **`PC14`** (`OSC32_IN`) | `RTC_CLKOUT` | `U11 RV-3028` Pin 1 (`CLKOUT`, optional `32.768 kHz` bypass) | Eliminates discrete crystal |
| **`PB12`** | `VAULT_LED_N` | `LED_V` Cathode (`Anode → 1 kΩ R_LV → VAULT_3V3`) | Active-LOW status LED |
| **`PA7`** (`EXTI`) | `HALL_DOCK_N` | `U13 DRV5032` Pin 2 (`OUT`) + `100 kΩ` PU to `VAULT_3V3` + `Q4 AO3401A` Gate! | **Hardware Interlock:** Magnet pulls `HALL_DOCK_N` LOW → turns ON `Q4` P-MOSFET (`S=VAULT_3V3`, `D=IR_PWR`) AND wakes STM32! |
| **`PB10`** (Open-Drain!) | `IR_RX_EN_N` | `Q5 AO3401A` Gate (`+ 100 kΩ` PU to `IR_PWR`; `S=IR_PWR`, `D=IR_RX_PWR`) | **MUST be Open-Drain** (Hi-Z when undocked so `PB10` never back-powers `IR_PWR = 0 V` through the `100 kΩ` PU!) |
| **`PA2`** (`USART2_TX`, `TXINV=1`) | `KEY_IR_TX_G` | `Q2 BSS138` Gate (`S=GND`, `D` → `D1 XYC-IR26C-LX4` Cathode; `D1 Anode → 100 Ω R_KIR → IR_PWR`) + `J_LA_K` Pin 6 | `TXINV=1` ⇒ idle LOW = LED OFF (`~20 mA` pulses) |
| **`PA3`** (`USART2_RX`) | `KEY_IR_RX_CMP` | `U14 TLV3201` Pin 1 (`OUT`) + `J_LA_K` Pin 7 | `U14` (`SC70-5`): `VCC (5) = IR_RX_PWR`, `GND (2) = GND`, **`IN+ (3) = KEY_IR_ANA`** (`Q1 VEMT2023` Collector + `2 kΩ R_KLD` to `IR_RX_PWR` + `TP_KIRA`; `Q1` Emitter → `GND`), **`IN- (4) = VREF`** (`R_KTH1/2` `10k/10k` divider from `IR_RX_PWR`) ⇒ standard non-inverted UART RX; set `PA3` to **Analog** (no PU) when `IR_RX_PWR = 0 V` |

---

### A4. Untrusted Comms Bay (`U2` `MDBT50Q-1MV2`, `DNP` Hand-Reflow)

| `U2` Pin Name (`Pin #`) | Net Name | Connection |
| :--- | :--- | :--- |
| `VDD` (28) + `VDDH` (30) | **`COMMS_3V3`** | Tied together + `C_C1` (`1 µF`) + `C_C2` (`100 nF`) + `TP_C33` + `J_LA_C` Pin 1 |
| `GND` (all: 15, 33, 55, etc.) | `GND` | Solid GND plane **outside** the `3.8 mm` top RF keep-out + `TP_CGND` |
| `VBUS` (32) | **`COMMS_VBUS`** | From `U8 TPS22919 #2` (`0.00 V` when idle) + `TP_CVB` + `J_LA_C` Pin 2 |
| `D-` (34), `D+` (35) | `COMMS_USB_DM`, `COMMS_USB_DP` | From `U10 TS3USB221` (`1D-`, `1D+`) — `90 Ω` differential pair |
| `P0.08` (24) | **`COMMS_RX`** | From `U9 SN74LVC1G125` Pin 4 (`Y`) + `J_LA_C` Pin 3 (**1-way only!**) |
| `P0.13` (37) | `COMMS_LED_N` | `LED_C` Cathode (`Anode → 1 kΩ R_LC → COMMS_3V3`) |
| `SWDIO` (51), `SWDCLK` (53), `P0.18/RESET` (40) | `C_SWDIO`, `C_SWDCLK`, `C_RST` | `J_SWD_C` (`1×5`: `COMMS_3V3, SWDIO, SWDCLK, RST, GND`) |

---

## PART B — STANDALONE OPTICAL DOCK DEV HALF (`Y = 55..100 mm`)

### B1. Dock Power, `RP2040` Core (`U101`, `C2040`), Flash & Clock

| Component (`LCSC #`) | Pin Name | Net / Connection | Notes |
| :--- | :--- | :--- | :--- |
| **`J101` USB-C** (`C165948`) | `VBUS`, `GND`, `CC1/2` | `DOCK_VBUS_RAW`, `GND`, `R101A/B` (`5.1 kΩ` → `GND`) | Raw USB `VBUS` goes straight to `U106 ETA7014` `IN` |
| | `D-`, `D+` | Through **`D102` `SRV05-4-P-T7`** (`C85364`) → `R104A/B` (`27 Ω` Preferred) → `U101 USB_DM` (46) / `USB_DP` (47) | `±15 kV` USB ESD + standard RP2040 `27 Ω` termination |
| **`U106` `ETA7014S2G`** (`C7465500`, `SOT-23-6`) | `IN` (4) + `VCC` (5) + `EN` (2), `GND` (6) | `DOCK_VBUS_RAW` (`+ C_OVP2 100 nF 50 V`), `GND` | **`36 V` Active OVP Cutoff** (`< 0.1 µs` trip; shares `U15` feeder!) |
| | `FB` (1), `OUT` (3) | `R_OVP2A/B` (`5.1k+2k`) & `R_OVP2C` (`2k`) ⇒ **`5.73 V`** trip; `OUT` → **`DOCK_5V`** | Feeds `U103 AP2112K` & `D102` (`SRV05-4`) Pin 5 (`VDD`) ONLY |
| **`D102` `SRV05-4-P-T7`** (`C85364`, `SOT-23-6`) | `I/O1` (1), `I/O2` (3), `GND` (2), `VDD` (5) | `DOCK_USB_DP`, `DOCK_USB_DM`, `GND`, **`DOCK_5V`** (post-OVP!) | `±15 kV` USB ESD array (`$0` Preferred) |
| **`U103` `AP2112K-3.3`** (`C23380830`) | `VIN` + `EN`, `GND`, `VOUT` | `DOCK_5V` (`+ C101A 10 µF`), `GND`, **`DOCK_3V3`** (`+ C101B 10 µF`) | `600 mA` regulated Dock rail |
| **`U101` `RP2040`** (`C2040`) | `IOVDD` (all), `USB_VDD`, `ADC_AVDD`, `VREG_VIN` | **`DOCK_3V3`** (`+ C102A..D 100 nF` decoupling) | Follow RP2040 Hardware Design Guide |
| | `VREG_VOUT` (45) → `DVDD` (23, 50) | `DOCK_1V1` (`+ 1 µF` + `2× 100 nF` to `GND`) | Internal 1.1 V core regulator |
| | `GND` (exposed pad 57) | `GND` (solid thermal vias to L2 GND) | Mandatory for QFN-56 |
| | `XIN` (20), `XOUT` (21) | `Y101` `12 MHz` Basic (`C9002`) + `C_X1/X2` (`15 pF` → `GND`) + `1 kΩ` series R on `XOUT` | Official RP2040 crystal circuit |
| | `QSPI_SCLK`, `QSPI_SD0..3`, `QSPI_SS` (56) | `U102` `W25Q32JVSSIQ` (`C82344`, 4 MB) `CLK`, `DI/DO/WP/HOLD`, `CS#` (`+ 10 kΩ` PU to `DOCK_3V3`) | `SW_BOOT` connects `QSPI_SS` via `1 kΩ` to `GND` for UF2 boot |
| | `SWCLK` (24), `SWD` (25) | `J_SWD_D` (`1×3`: `SWCLK, GND, SWD`) | Optional Picoprobe SWD |

### B2. Dock Peripherals, 940 nm Top-View Optics & Storage

| `U101` Pin (`Pin #`) | Net Name | Connected Destination |
| :--- | :--- | :--- |
| **`GPIO0`** (2) (`UART0_TX`, inverted) | `DOCK_IR_TX_G` | `Q102 BSS138` Gate (`S=GND`, `D` → `D101 VSMY2940GX01` Cathode; `Anode → 100 Ω R_DIR → DOCK_3V3`) + `J_LA_D` Pin 1 |
| **`GPIO1`** (3) (`UART0_RX`) | `DOCK_IR_RX_CMP` | `U105 TLV3201` Pin 1 (`OUT`) + `J_LA_D` Pin 2 (`VCC (5) = DOCK_3V3`, `GND (2) = GND`, **`IN+ (3) = DOCK_IR_ANA`** from `Q101 VEMT2020X01` Collector + `2 kΩ R_DLD` to `DOCK_3V3` + `TP_DIRA`, **`IN- (4) = VREF`** from `R_DTH1/2` `10k/10k` divider ⇒ standard non-inverted UART RX) |
| **`GPIO4`, `GPIO5`** (6, 7) (`I2C0`) | `D_I2C_SDA`, `D_I2C_SCL` | `R_DI2C1/2` (`4.7 kΩ` → `DOCK_3V3`), `J_DOLED` (`0x3C`), `U104 RV-3028-C7` (`0x52`, `VBACKUP` ← **`R_BT1 1 kΩ`** ← `BT101 CR2032 +` coin-cell safety resistor; `CR2032 -` → `GND`), `J_LA_D` Pin 7 |
| **`GPIO10`–`GPIO13`** (`SPI1`) | `SD_SCK`, `SD_MOSI`, `SD_MISO`, `SD_CS` | `J102 Molex 503398-1892` `CLK`, `CMD/DI`, `DAT0/DO`, `DAT3/CS` (`+ 10 kΩ` PU on `SD_CS` & `MISO`; `VDD` decoupled right at slot with **`C_SD1 10 µF + C_SD2 100 nF`** for hot-plug inrush; `SH` shield → `GND`) + `J_LA_D` Pins 3–6 |
| **`GPIO14`** (14) | `SD_CD_N` | `J102` Card Detect switch to `GND` (internal pull-up) |
| **`GPIO15`, `GPIO16`** (15, 16) | `BTN_RESTORE`, `BTN_USB_MSC` | `SW_RST`, `SW_MSC` (`TS-1187A` Basic, `+ 100 nF` to `GND`) → **`1 kΩ` (`R_B101/102`)** → MCU pin (internal pull-ups + ESD limiting) |
| **`GPIO25`** (31) | `DOCK_LED_N` | `LED_D` Cathode (`Anode → 1 kΩ R_LD → DOCK_3V3`) |

---

## PART C — Debug Headers, Quick `SOT-23-3` Pinouts & `$0` Basic Support Passives

### C1. Logic Analyzer & SWD Header Pinouts (`2.54 mm` `DNP`)

| Header | Pin 1 | Pin 2 | Pin 3 | Pin 4 | Pin 5 | Pin 6 | Pin 7 | Pin 8 |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **`J_SWD_V`** (`1×5`) | `VAULT_3V3` | `V_SWDIO` | `V_SWCLK` | `VAULT_NRST` | `GND` | — | — | — |
| **`J_LA_K`** (`1×8`) | `VAULT_TX` | `COMMS_EN` | `USB_EN` | `K_I2C_SCL` | `K_I2C_SDA` | `KEY_IR_TX_G` | `KEY_IR_RX_CMP` | `GND` |
| **`J_SWD_C`** (`1×5`) | `COMMS_3V3` | `C_SWDIO` | `C_SWDCLK` | `C_RST` | `GND` | — | — | — |
| **`J_LA_C`** (`1×4`) | `COMMS_3V3` | `COMMS_VBUS` | `COMMS_RX` | `GND` | — | — | — | — |
| **`J_SWD_D`** (`1×3`) | `SWCLK` | `GND` | `SWD` | — | — | — | — | — |
| **`J_LA_D`** (`1×8`) | `DOCK_IR_TX_G` | `DOCK_IR_RX_CMP` | `SD_SCK` | `SD_MOSI` | `SD_MISO` | `SD_CS` | `D_I2C_SCL` | `GND` |
| **`J_KOLED` / `J_DOLED`** (`1×4`) | `GND` | `3V3` | `SCL` | `SDA` | *(Verify against your exact `0.96"` OLED module!)* | — | — | — |

### C2. `SOT-23-3` Pin Number Quick Check
- **`XC6206P332MR-G` (`U4`, `C5446`):** `1 = GND`, `2 = VOUT`, `3 = VIN`
- **`DRV5032FADBZR` (`U13`, `C140921`):** `1 = VCC (VAULT_3V3)`, `2 = OUT (HALL_DOCK_N)`, `3 = GND`
- **`BSS138` (`Q2, Q3, Q102`, `C7420339`) & `AO3401A` (`Q4, Q5`, `C15127`):** `1 = Gate`, `2 = Source`, `3 = Drain`

### C3. Auxiliary `$0` Basic `0603` Support Passives (Add in EasyEDA Pro / KiCad Schematic)

The rough mechanical placement in `hardware/dev_board/dev_bom_jlc.csv` already includes all major ICs, optics, and primary passives. When drawing your final schematic in **EasyEDA Pro**, include these small support passives — **every single one reuses a `$0` Basic LCSC part already on `dev_bom_jlc.csv` (`$0.00` extra feeder fees!):**

| Value (`0603` Basic LCSC #) | Qty to Add | Exact Schematic Placement |
| :--- | :---: | :--- |
| **`100 nF`** (`C14663`) | 12 | Local decoupling on `U9`, `U10`, `U11`, `U12`, `U14`, `U102`, `U104`, `U105` (`8×`), `2×` on `RP2040 DVDD`, `C_ADC` on `PA6`, `U1 NRST` + optional `SW_*` debounce (`C_OVP1`, `C_OVP2`, `C_SD2` are already placed on `dev_bom_jlc.csv`) |
| **`1 µF`** (`C15849`) | 2 | `U4 XC6206` input cap (`USB_5V → GND`) + `RP2040 VREG_VOUT` (`DOCK_1V1 → GND`) |
| **`100 kΩ`** (`C25803`) | 6 | `2×` `VBUS_SENSE` divider (`USB_5V → PA5 → GND`), `1×` `COMMS_RX` PD, `1×` `USB_MUX_OE_N` PU to `VAULT_3V3`, `1×` `HALL_DOCK_N` PU to `VAULT_3V3`, `1×` `IR_RX_EN_N` PU to `IR_PWR` |
| **`10 kΩ`** (`C25804`) | 4 | `U1 BOOT0` PD to `GND`, `U102 QSPI_SS` PU to `DOCK_3V3`, `J102 SD_CS` & `SD_MISO` PUs to `DOCK_3V3` (`R_ADC` is already placed on `dev_bom_jlc.csv`) |
| **`1 kΩ`** (`C21190`) | 2 | `RP2040 XOUT` series damping resistor + `SW_BOOT` series resistor to `QSPI_SS` (`R_B1..3`, `R_B101/102`, `R_BT1` are already placed on `dev_bom_jlc.csv`) |
| **`100 Ω`** (`C22775`) | 1 | Series protection resistor on `PA9 (VAULT_TX)` → `U9` Pin 2 (`A`) |
