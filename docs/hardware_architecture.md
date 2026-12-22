# Frozen Hardware Architecture & Mechanical Envelope (Rev 0.3 — Single-Sided B.Cu Key & JLCPCB PCBA Verified)

This document locks down the exact physical components, electrical invariants, power tree, pinouts, and mechanical dimensions for **Key_N_Dock** before full KiCad schematic capture, parametric CAD modeling, and C/C++ firmware bring-up. Every populated SMT part has been verified against live JLCPCB Shenzhen inventory (`jlcpcb-pcba-design-guidelines`) and organized for **true 100% single-sided Economic PCBA** on both boards.

---

## 1. Critical Spec Traps & Rev 0.3 Upgrades Resolved (Datasheet + JLCPCB Stock Verified)

| Trap / Upgrade | Resolution (Locked — Rev 0.3) | Why |
| :--- | :--- | :--- |
| **STM32 stock, TRNG & `VBAT`** | **`STM32L431CCT6`** (`C486681`, `LQFP-48`, `7.0 × 7.0 × 1.4 mm`, 4.5k in stock; alt `UFQFPN-48` `C915967`) | `STM32U083CCU6` was Global Sourcing (qty 1). `STM32L431CCT6` is plentiful in JLCPCB Shenzhen stock (`$2.44`), delivers Cortex-M4 80 MHz, 256 KB Flash (`2 KB` pages), 64 KB SRAM, NIST HW TRNG, `USART TXINV/RXINV`, BOR, and **physically has NO USB peripheral** (reinforcing Invariant #1). Tie `U1 VBAT` to `VAULT_3V3` so `U11 RV-3028-C7` owns `VBACKUP_RTC` exclusively. Constant-time ChaCha20-Poly1305 / AES-256-GCM on 128 B runs in `< 0.1 ms` at 80 MHz. |
| **AAA Boost availability** | **`TPS61099DRVR`** (`C2842395`, `WSON-6`, `2.0 × 2.0 × 0.8 mm`) + **`XC6206P332MR-G`** (`C5446`, **Basic `$0`**) | `TPS610986DSER` is not in JLCPCB stock. `TPS61099DRVR` gives `400 nA` Iq, `0.7–5.5 V` VIN, `0.8 A` peak switch (2.3× stronger than `TPS610986`), and automatic PFM/PWM transition (removing the `MODE` GPIO completely). Configured to `3.27 V` with `500 kΩ` (`470 kΩ + 30 kΩ`) over `220 kΩ`; the `FB` reference is `1.0 V` (corrected 2026-12-18: the earlier `310 kΩ / 100 kΩ` assumed `0.8 V` and gives `4.1 V`). |
| **940 nm IR viewing axis & stock** | **Key (Side-Looking):** `XYC-IR26C-LX4` (`C2693592`, 3.2k) + `VEMT2023SLX01` (`C2843576`, 170)<br>**Dock (Top-View):** `VSMY2940GX01` (`C3202699`, 1.1k) + `VEMT2020X01` (`C129153`, 2.6k) | Vertical Key PCB requires side-looking optics facing down (`-Y`) into the horizontal Dock's top-view baffles. All 4 optical parts are verified in JLCPCB Shenzhen stock. |
| **`nRF52840` USB `VBUS` vs. 0.0 V idle** | Dedicated **`TPS22919DCKR`** (`C2149796`, 51k) load switch gating USB `5 V VBUS` → `MDBT50Q VBUS` | `nRF52840` native USB PHY requires `4.35–5.5 V` on `VBUS` to enumerate and `GND` when unused. `TPS22919` (`2 nA` off, `24 Ω` Quick Output Discharge) pulls `COMMS_VBUS` and `COMMS_3V3` actively to `0.00 V` whenever idle. |
| **True 100% Single-Sided Soldering (`B.Cu` Only)** | **All soldered Key components — including `MDBT50Q-1MV2` (`U2`, DNP/hand-reflow) — sit on `B.Cu`.** `F.Cu` has **0 SMT parts**: only the bare `0.96"` OLED glass (`DISP1`) + flat ENIG `OLED_FPC` landing pads. | Eliminates double-sided PCBA surcharges (`$30–60+`) AND leaves `F.Cu` 100% flat so the entire board can sit flush on a hot plate for single-pass reflow OR safe post-PCBA hand-reflow of `MDBT50Q-1MV2` using **low-temperature `138 °C` `Sn42/Bi58` solder paste** (peak `~165–172 °C`, a **45 °C safety margin** below JLCPCB's `217 °C` SAC305 solder — zero bottom SMT parts shift or detach). Net Z-thickness change = **`0.00 mm`** (still `19.70 mm`). |
| **Zero-ZIF Direct-Solder OLED + Split Snap-Off SWD Tabs** | Flat bare-copper ENIG **`OLED_FPC`** pads on `F.Cu` below the glass; **Split Left-Edge Snap-Off `2.54 mm` SWD Tabs** (`J_SWD_COMMS` + routed moat slot + `J_SWD_VAULT`); explicit **`PAD_BATT+` / `PAD_BATT-`** ENIG pads on `B.Cu`. | Removes the fragile FPC ZIF connector (`0` SMT parts on `F.Cu`), replaces cramped battery-bay pogo pads with standard `2.54 mm` breadboard/ST-Link headers separated by a routed isolation slot (snaps off flush to `22.5 × 52.0 mm` before assembly), and gives stout rear solder pads for the AAA tray wires. |
| **Hardware Secure Element & Dock MCU Locked** | **`ATECC608B-MAHDA-T`** (`U12`, `C17561150`) **populated** on Key `B.Cu`; **bare `RP2040` + `W25Q64JV` + `12 MHz` `C9002` + USB-C** locked on **`62.0 × 40.0 mm`** Dock PCB. | Populating `U12` allows a PIN try limit in the chip itself and device-bound secrets. The try limit is coded and tested on a simulated chip only; a spare chip has to prove it before any chip is locked ([security/atecc_try_limit.md](security/atecc_try_limit.md)). Expanding Dock PCB to `62.0 × 40.0 mm` gives clean mechanical clearance around the `CR2032` holder, `Molex` microSD slot, and `15.0 mm` optical baffles while avoiding daughterboard Z-height. |
| **RTC Hold-Up without specialty supercap** | **`RV-3028-C7`** (`C3019759`, `45 nA` `VBACKUP`) backed exclusively by **`4× 22 µF` Basic MLCC** (`C_VB1..4`, `C45783`, `$0` fee) | At `45 nA` (`3.1 V → 1.1 V`), `88 µF` low-leakage ceramic delivers **`~65+ minutes`** of AAA-swap grace with zero specialty supercap (provided `U1 VBAT` is tied to `VAULT_3V3`, **not** `VBACKUP_RTC`); `RV-3028` `CLKOUT` also eliminates the external `32.768 kHz` crystal. |

### 1.1 Rev 0.3.1 / Dec 3 Circuit Protection & Schematic Addendum (Locked on Rev A Dev Board)

The following protections and schematic traps were locked during the Dec 3 Rev A Dev Board review (see [`docs/pin_connections_netlist.md`](./pin_connections_netlist.md) and [`hardware/dev_board/dev_board_guide.md`](../hardware/dev_board/dev_board_guide.md)) and **must be back-annotated into the miniature Key (`22.5 × 52.0 mm`) and Dock (`62.0 × 40.0 mm`) PCBs in Phase 3**:

| Area | Locked Protection / Rule (Dec 3 Rev A) | Engineering Rationale |
| :--- | :--- | :--- |
| **USB-C `36 V` OVP + ESD (Key `J1` & Dock `J101`)** | **`ETA7014S2G`** (`U15`, `U106`, `C7465500`, `SOT-23-6`) placed **first** on raw `VBUS` (`+ 100 nF 50 V` `C_OVP1`/`C_OVP2`), set via `5.1 kΩ + 2 kΩ` / `2 kΩ` (`R_OVP1A..C`, `R_OVP2A..C`) to **`5.73 V`** trip (`< 0.1 µs`). Wire **`SRV05-4-P-T7`** (`D2`, `D102`, `C85364`, `$0` Preferred, `±15 kV` ESD) Pin 5 (`VDD`) **only** to the protected post-OVP rail (`USB_5V` / `DOCK_5V`). | Survives rogue `9–28 V` GaN/QC chargers and hot-plug voltage ringing safely below `TPS22919` (`6.0 V`) and `nRF52840` (`5.8 V`) abs max; keeping `SRV05-4` post-OVP prevents a `12 V` charger from burning out the `5 V` ESD clamp. |
| **Exclusive `VBACKUP_RTC` Isolation** | Tie `STM32L431CCT6` (`U1`) **`VBAT` directly to `VAULT_3V3`** — never to `VBACKUP_RTC`. Reserve `C_VB1..4` (`4× 22 µF`, `C45783`) exclusively for `U11 RV-3028-C7` `VBACKUP`. | Preserves `U11`'s `45 nA` draw for **`~65+ min`** of AAA-swap grace instead of draining the hold-up bank through STM32 `VBAT`. |
| **Load Switch & Ideal-Diode Pin Strapping** | On **`TPS22919DCKR`** (`U7`, `U8`, `C2149796`), tie **`QOD` (Pin 5) directly to `VOUT` (Pin 6)**. On **`LM66100DCKR`** (`U5`, `U6`, `C2869734`), tie **`CE` (Pin 3) to the chip's own `VOUT` (Pin 6)**. | Floating `QOD` disables `24 Ω` active discharge and breaks the `0.00 V` Comms idle invariant; `CE` on `VOUT` gives reverse-current blocking, while `CE = GND` is TI's always-on setup with no reverse blocking (corrected 2026-12-18). |
| **`TLV3201` Non-Inverted IR Polarity** | On both `U14` (Key) and `U105` (Dock) `TLV3201AIDCKR` (`C130037`): wire **`IN+` (Pin 3) = phototransistor collector (`KEY_IR_ANA`/`DOCK_IR_ANA`)** and **`IN-` (Pin 4) = `VREF` (`1.65 V`, `10 kΩ / 10 kΩ`)**. | IR-OFF idle keeps collector HIGH (`> VREF`) ⇒ comparator outputs **HIGH** (standard non-inverted UART idle); IR-ON pulls collector LOW ⇒ **LOW** (standard UART start bit). |
| **Anti-Back-Powering GPIOs (`PB10`, `PA3`)** | Configure **`PB10` (`IR_RX_EN_N`) as Open-Drain** (Hi-Z when undocked; `100 kΩ` pull-up on `Q5 AO3401A` gate goes to `IR_PWR`). Configure **`PA3` (`USART2_RX`) as Analog (no internal pull-up)** whenever `IR_RX_PWR = 0 V`. | Prevents STM32 GPIOs from sourcing parasitic current into unpowered `IR_PWR` or `U14 TLV3201` when undocked or during 1-way Backup Export. |
| **AAA ADC Fault Protection** | Insert **`10 kΩ` series resistor (`R_ADC`, `C25804`)** + `100 nF` (`C_ADC`) between `AAA_VIN` and `U1 PA6` (`ADC1_IN11`). | Limits fault/reverse-polarity current into `PA6` ESD diodes while maintaining accurate pre-flash-write AAA voltage sampling. |
| **Button Pocket/Dock ESD Limiting** | Insert **`1 kΩ` series resistors (`R_B1..3` on Key, `R_B101/102` on Dock, `C21190`)** between each tactile switch (`+ 100 nF` to `GND`) and MCU GPIO. | Combines RC debouncing with `±15 kV` pocket/dock ESD current limiting at `$0` Basic BOM cost. |
| **microSD Hot-Plug Decoupling** | Place **`10 µF` (`C_SD1`, `C19702`) + `100 nF` (`C_SD2`, `C14663`)** directly at `J102` (`Molex 503398-1892`) `VDD` (`+ 10 kΩ` pull-ups on `SD_CS` & `SD_MISO`). | Absorbs microSD card insertion inrush spikes so hot-plugging never browns out `DOCK_3V3` / `RP2040`. |
| **`CR2032` Coin-Cell Fault Resistor** | Insert **`1 kΩ` series resistor (`R_BT1`, `C21190`)** between `BT101 CR2032 +` and `U104 RV-3028-C7 VBACKUP`. | Limits fault current and guards the non-rechargeable lithium coin cell against accidental trickle-charge misconfiguration. |

---

## 2. Pocket Key Electrical Architecture

### 2.1 Power Tree & Rail Invariants

```mermaid
flowchart LR
  AAA["1x AAA Cell<br/>0.9–1.5 V<br/>(PAD_BATT+ / PAD_BATT-)"] --> BOOST["TPS61099DRVR (C2842395)<br/>3.27 V Auto-PFM/PWM (400 nA Iq)"]
  BOOST --> OR1["LM66100 #1 (C2869734)<br/>Ideal Diode (CE=VOUT, 150 nA)"]
  USBC_VBUS["USB-C Raw VBUS<br/>(CC1/CC2 5.1k Basic)"] --> OVP["ETA7014S2G (C7465500)<br/>36 V OVP Cutoff @ 5.73 V"]
  OVP --> USB5V["USB_5V (≤ 5.73 V)<br/>+ Post-OVP SRV05-4-P-T7 (C85364)"]
  USB5V --> LDO["XC6206P332MR-G (C5446)<br/>3.3 V Basic LDO (1 uA Iq)"]
  LDO --> OR2["LM66100 #2 (C2869734)<br/>Ideal Diode (CE=VOUT, 150 nA)"]

  OR1 --> V33["VAULT_3V3<br/>+ 4x22 uF Basic MLCC (88 uF)"]
  OR2 --> V33

  V33 --> MCU["STM32L431CCT6 (C486681, VBAT=VAULT_3V3)<br/>+ OLED + ATECC608B (Populated)"]
  V33 --> RTC["RV-3028-C7 (C3019759)"]
  RTC <-->|"Exclusive VBACKUP (45 nA)"| VBAT["VBACKUP_RTC: 4x22 uF Basic MLCC<br/>(C_VB1..4, ~65+ min)"]

  V33 --> SW_COMMS["TPS22919 #1 (C2149796, QOD=VOUT 24R)<br/>Controlled by VAULT COMMS_EN"]
  SW_COMMS --> C33["COMMS_3V3 (0.00 V Idle)<br/>+ 1 uF / 100 nF"] --> NRF["MDBT50Q-1MV2 (B.Cu 138C Reflow)<br/>(nRF52840)"]

  USB5V --> SW_VBUS["TPS22919 #2 (C2149796, QOD=VOUT 24R)<br/>Controlled by VAULT USB_EN"]
  SW_VBUS --> CVBUS["COMMS_VBUS (0.00 V Idle)"] --> NRF

  V33 --> HALL_SW["DRV5032 (C140921) Hall Interlock<br/>+ Q4 AO3401A P-MOSFET (C15127)"]
  HALL_SW --> IRTX["IR_TX: XYC-IR26C-LX4 (C2693592)"]
  HALL_SW -->|"Q5 AO3401A (PB10 Open-Drain)"| IRRX["IR_RX: VEMT2023SLX01 (C2843576)<br/>+ TLV3201 (IN+=ANA, IN-=VREF)"]
```

**Power Sequencing Rules (Firmware-Enforced):**
1. **Sleep (Locked):** `COMMS_EN = LOW` (`COMMS_3V3` actively pulled to `0.00 V` through `24 Ω` QOD with `QOD` tied to `VOUT`), `USB_EN = LOW` (`COMMS_VBUS = 0.00 V`, `TS3USB221 OE# = HIGH`), `VAULT_TX = LOW` (GPIO output low behind `SN74LVC1G125` powered from `COMMS_3V3`), `PB10` (`IR_RX_EN_N`) Open-Drain Hi-Z, and `PA3` (`USART2_RX`) configured as **Analog** (no pull-up) whenever `IR_RX_PWR = 0 V`. `TPS61099DRVR` automatically enters `400 nA` PFM standby (no `MODE` GPIO required).
2. **Wake (UI Active):** `TPS61099DRVR` transitions automatically from PFM to full-power PWM (`0.8 A` switch current limit) as OLED charge pump, flash write, IR TX, or Comms loads come online. Check AAA voltage via `ADC1_IN11` (`PA6` through `10 kΩ R_ADC`, `≥ 1050 mV`) and pause OLED before A/B flash writes.
3. **BLE Inject:** Assert `COMMS_EN = HIGH` → wait `250 ms` deterministic boot margin → reconfigure `PA9` (`VAULT_TX`) to `USART1_TX` → transmit framed `CMD_MODE_BLE` / `CMD_TYPE_HID` (`15 ms` inter-packet pacing). On completion/timeout, drive `VAULT_TX = LOW`, wait `5 ms`, de-assert `COMMS_EN = LOW`.
4. **USB-C Inject:** Only when `VBUS_SENSE` (`100 kΩ / 100 kΩ` divider from post-OVP `USB_5V` to Vault `PA5`) is HIGH and user selects USB mode: `COMMS_EN = HIGH` → wait `100 ms` → `USB_EN = HIGH` (connects `COMMS_VBUS` via `TPS22919 #2` and enables `TS3USB221` `D+/D-` path) → wait `200 ms` → send `CMD_MODE_USB` + `CMD_TYPE_HID`. On finish, disable `USB_EN = LOW` first, then `VAULT_TX = LOW`, then `COMMS_EN = LOW`.

### 2.2 1-Way Isolation Barrier
- **Data Diode (`U9`):** `SN74LVC1G125DRYR` (`DFN-6`, `1.0 × 1.5 mm`, `C7598677`), powered strictly from `COMMS_3V3`, `OE#` tied to `GND`. Because `SN74LVC1G125` is `Ioff`-rated, input `A` (`VAULT_TX`) presents Hi-Z with zero clamp diode to `VCC` when `COMMS_3V3 = 0.0 V`. Add a `100 Ω` series resistor on `VAULT_TX` and `100 kΩ` pull-down on `COMMS_RX`. **Zero PCB trace returns from Comms to Vault.**
- **USB Data Switch (`U10`):** `TS3USB221ERSER` (`UQFN-10`, `1.5 × 2.0 × 0.55 mm`, `C129313`), powered from `VAULT_3V3`, `OE#` controlled by inverted `USB_EN` (via `Q3` `BSS138`, with `100 kΩ` pull-up to `VAULT_3V3` so default at reset is disconnected/Hi-Z). Route USB `D+/D-` as `90 Ω` differential pair (`TS3USB221` → `MDBT50Q-1MV2`) across the `3.0 mm` isolation moat only through the switch pins.

### 2.3 Key Current & Battery Life Budget (1× AAA NiMH 800 mAh / 1.2 V)

| Operating State | Vault Domain | Comms Domain | Total @ 3.3 V | Est. AAA Draw @ 1.2 V (~80% eff.) |
| :--- | ---: | ---: | ---: | ---: |
| **Deep Sleep (Locked)** | `~10 µA` (`STM32L431` STOP2 ~1.3 µA + `TPS61099` 1.0 µA + its `FB` divider 4.5 µA + `2× LM66100` 0.3 µA + `DRV5032FA` 1.6 µA + `TS3USB221E` ~1 µA + `RV-3028` 0.05 µA; its `CLKOUT` would add ~1.6 µA, the Key firmware keeps it off since 2026-12-18). Datasheet typical values, recalculated 2026-12-18 (the earlier `~2.8 µA` left out the divider, the USB switch and `CLKOUT`); not measured yet | `0.00 µA` (`0.00 V`) | **`~10–11 µA`** | **`~30–40 µA`** (roughly 3–4 years on one AAA; bring-up 3.4 measures it) |
| **UI Browsing (OLED On)** | `~12 mA` (`STM32L431` @ 16 MHz + `0.96"` OLED ~25% lit) | `0.00 µA` | `~12 mA` | `~41 mA` |
| **BLE HID Injection** | `~10 mA` | `~9 mA` (`nRF52840` DCDC on) | `~19 mA` | `~65 mA` |
| **Flash Write (25 ms)** | `~6 mA` (OLED paused, Comms OFF) | `0.00 µA` | `~6 mA` | `~21 mA` (`88 µF` MLCC rides through > 15 ms cell bounce) |
| **IR Backup TX (9600 baud)** | `~8 mA` + `~25 mA` pulsed `XYC-IR26C-LX4` (~25% duty avg `~6 mA`) | `0.00 µA` | `~14 mA` avg (`~33 mA` peak) | `~48 mA` avg (`~115 mA` peak, well under `800 mA` `TPS61099` limit) |

*At 20 unlocks/day (~15 s active each = 5 min/day), an 800 mAh Eneloop AAA delivers **> 12 months** of daily carry.*

---

## 3. Fixed-Dimension Mechanical & PCB Spatial Budget (Key — Rev 0.3)

### 3.1 Key PCB Outline (`22.5 × 52.0 × 1.0 mm` Finished, 4-Layer `JLC04101H-3313`, ENIG)

PCB layout coordinate convention (matches KiCad `key_pcb.kicad_pcb`): **`X = 0.0`** at Left finished edge (`X = 11.25` centerline, `X = 22.50` Right edge); **`Y = 0.0`** at Top RF edge (`Y = 52.0` Bottom IR edge); **`+Z`** toward Front Smoked Lens (`F.Cu`), **`-Z`** toward Rear AAA Battery Bay (`B.Cu`). Snap-off debug tabs extend to `X = [-8.5, 0.0]` during bring-up and snap off flush along `X = 0.0` before enclosure assembly.

| Zone / Component | Side | Fixed Footprint (`W × H × T mm`) | Locked PCB Coordinates (`X, Y mm`) | Mechanical / RF / Assembly Constraint |
| :--- | :--- | :--- | :--- | :--- |
| **Key PCB (Finished / Panel)** | — | `22.5 × 52.0 × 1.0` (`31.0 × 52.0` w/ tabs) | `X: [0.0, 22.5]`, `Y: [0.0, 52.0]` | 4-layer (`SIG / GND / PWR / SIG`), `3.0 mm` isolation moat at `Y: [15.5, 18.5]`; **TopSMT=0, BotSMT=53, DNP=7** |
| **`MDBT50Q-1MV2` (`U2`, nRF52840)** | **Back (`B.Cu`)** | `10.50 × 15.50 × 2.05` | Center `(11.25, 7.75)`, `X: [6.0, 16.5]`, `Y: [0.0, 15.5]` | **DNP / Hand-reflow on `B.Cu`** with `138 °C` `Sn42/Bi58` paste (45 °C below SAC305). Top `3.8 mm` (`X: [5.5, 17.0], Y: [0.0, 3.8]`) = **all-layer copper RF keep-out**, overhangs AAA `+` contact! |
| **Comms Passives & `LED2`** | **Back (`B.Cu`)** | `0402 / 0603` | Left `X = 3.8` (`C1–C3`); Right `X = 19.3` (`LED2, R2, R1`) | Strictly north of `Y = 15.5..18.5` isolation moat; zero overlaps |
| **Upper SWD Tab (`J_SWD_COMMS`)** | **THT (Snap-Off)** | `1×5` `2.54 mm` header (`DNP`) | Tab `X: [-8.5, -2.0], Y: [4.5, 16.5]`; header `(-4.60, 10.50)` | Left breakaway tab (`3V3, SWDIO, SWDCLK, RST, GND`) via Bridge #1 (`Y=7.5..13.5`, 5× Ø0.5 mm mouse-bites) north of moat; leaves top `3.8 mm` RF keep-out 100% clear |
| **Routed Moat Separation Slot** | **Edge.Cuts** | `8.5 × 3.0 mm` cutout | `X: [-8.5, 0.0]`, `Y: [16.5, 19.5]` | Empty routed slot aligned with isolation moat so Comms and Vault SWD tabs never share a bridge |
| **Lower SWD Tab (`J_SWD_VAULT`)** | **THT (Snap-Off)** | `1×5` `2.54 mm` header (`DNP`) | Tab `X: [-8.5, -2.0], Y: [19.5, 31.5]`; header `(-4.60, 25.50)` | Left breakaway tab (`3V3, SWDIO, SWDCLK, NRST, GND`) via Bridge #2 (`Y=22.5..28.5`, 5× Ø0.5 mm mouse-bites) south of moat, above USB-C; snaps off flush to `22.5 × 52.0 mm` |
| **`0.96"` Bare OLED (`DISP1`)** | **Front (`F.Cu`)** | `19.26 × 26.70 × 1.45` (+`0.3` foam) | Center `(11.25, 31.80)`, `Y: [18.45, 45.15]` | Portrait on `0.3 mm` foam gasket; **0 SMT parts on `F.Cu`** for flat hot-plate support |
| **Direct-Solder `OLED_FPC` Pads** | **Front (`F.Cu`)** | `14` flat ENIG pads (`0.70 mm` pitch, `0.42×2.50 mm`) | Center `(11.25, 48.15)`, `Y: [46.80, 49.50]` | Bare-copper ENIG landing strip right below glass (`DNP`, no paste, `0.00 mm` Z height; eliminates ZIF connector) |
| **Isolation Moat (`U7–U10, Q3`)** | **Back (`B.Cu`)** | Max height `≤ 1.1 mm` | `Y = 17.0` (`Y: [15.5, 18.5]`) | Only `VAULT_3V3`, `COMMS_3V3`, `COMMS_VBUS`, `D+/D-`, `VAULT_TX` cross here |
| **Vault Core (`U1, U11, U12, U3–U6`)** | **Back (`B.Cu`)** | Max height `≤ 1.4 mm` | `U1 (12.6, 25.2)`, `U11 (9.6, 32.2)`, `U12 (13.8, 32.4)` | `U12` (`ATECC608B`) populated; optional selective potting dam excluding switches/USB-C |
| **3× Side Switches (`EVQP7C01P`)** | **Back (`B.Cu`)** | `3.50 × 3.55 × 1.35` (IP67 RA) | `X = 20.5` (`+X` edge); `Y = 22.0, 30.0, 38.0` | `8.0 mm` pitch; right-angle actuators engage flanged matte-black side caps |
| **USB-C Receptacle (`TYPE-C-31-M-12`)** | **Back (`B.Cu`)** | `7.35 × 8.94 × 3.26` | `X = 3.7` (`-X` edge); `Y = 42.2` | Recessed behind left lower metal cheek; nests beside curved `Ø10.5` AAA cell |
| **Battery Pads (`PAD_BATT+`, `PAD_BATT-`)** | **Back (`B.Cu`)** | `3.0 × 2.5 mm` stout ENIG pads | `PAD_BATT+ (2.80, 20.10)` · `PAD_BATT- (11.25, 46.50)` | Silkscreen-labeled rear wire solder pads (no paste, DNP): `+` north of `L1/U3` boost, `-` centered on bottom AAA spring |
| **Hall Interlock (`DRV5032`, `U13`)** | **Back (`B.Cu`)** | `2.92 × 1.30 × 1.10` (SOT-23) | `(11.25, 49.8)` | Triggered by Dock opposing N/S neodymium magnets |
| **`IR_TX` (`D1`) & `IR_RX` (`Q1`)** | **Back (`B.Cu`)** | `3.2×1.6` / `2.3×2.55×2.30` | `(3.75, 50.6)` & `(18.75, 50.2)` | Exact **`15.00 mm`** pitch facing `+Y` (bottom edge) into Dock; center matte-black Nylon optical divider rib |
| **AAA Cell (`LR03`/`HR03`) + Contacts** | Rear Bay | `Ø10.5 × 44.5 mm` (`47.5 mm` w/ springs) | Centered `X = 11.75` (`+0.5` right offset clears USB-C) | Behind MJF PA12 sled floor; negative spring (`Keystone 5204`) bottom, positive button (`Keystone 5226`) below RF keep-out |

### 3.2 Single-Sided Reflow & Low-Temperature `Sn42/Bi58` Assembly Process (Rev 0.3)

Moving `U2` (`MDBT50Q-1MV2`) to `B.Cu` and removing the OLED ZIF gives **100% single-sided soldering** on `B.Cu` with a completely flat, component-free `F.Cu` underside during reflow:
1. **Option A — JLCPCB Economic PCBA + Low-Temp Hand Reflow (Recommended):** Order 4-layer ENIG boards with JLCPCB Economic 1-side `B.Cu` SMT (`217 °C` lead-free `SAC305`). Place the flat empty `F.Cu` face directly onto a temperature-controlled hot plate (`165–172 °C` peak), stencil/dispense **`138 °C` `Sn42/Bi58` low-temperature solder paste** onto `U2` LGA pads, and reflow `MDBT50Q-1MV2` cleanly in one pass. The **`45 °C` thermal margin** below `SAC305`'s `217 °C` liquidus guarantees zero reflow, tombstoning, or movement of JLCPCB-soldered Vault/Comms parts.
2. **Option B — Full DIY Single-Pass Hot-Plate Reflow:** Because zero components sit on `F.Cu`, all `B.Cu` parts (including `U2`) can be stenciled and reflowed together in a single hot-plate pass.
3. **Final Bench Steps:** Flash & verify Vault (`STM32L431`) and Comms (`nRF52840`) via the split `2.54 mm` left-edge SWD tabs → flash the release image and lock **`RDP L2`** (`knd_flash.ps1 key lock`, security D3) and `APPROTECT` → snap both mouse-bite tabs off flush to `22.5 × 52.0 mm` → adhere `DISP1` onto `F.Cu` foam gasket and hand-tack the OLED FPC onto the flat `F.Cu` ENIG `OLED_FPC` pads → solder rear AAA tray leads to `PAD_BATT+` and `PAD_BATT-`.

### 3.3 Key Z-Stackup & JLC3DP DFM Compliance Check (Net Z Change = `0.00 mm`)

| Layer (Front `+Z` to Rear `-Z`) | Nominal Thickness (`mm`) | Process / Material | JLC3DP DFM Rule Check (`50–65 mm` span) |
| :--- | ---: | :--- | :--- |
| Front lens recess below metal shoulders | `0.30` | Protection step | — |
| Front Smoked SLA Resin Lens | `1.20` | JLC3DP Clear SLA (`8001` / `9600` + inside dye) | Min wall `1.0 mm` → **PASS** |
| Front component clearance (**OLED only:** `1.45` glass + `0.30` foam) | **`1.75`** | Air / `0.3 mm` OLED foam gasket (`-0.45 mm` vs Rev 0.2!) | `0` SMT parts on `F.Cu` |
| Key 4-Layer PCB | `1.00` | JLCPCB 4L FR4 (`JLC04101H-3313`, ENIG) | Standard |
| Back components (**`MDBT50Q-1MV2` `2.05 mm`**, Vault SMT `≤ 1.4 mm`) | **`2.05`** | 100% single-sided `B.Cu` (`+0.45 mm` vs Rev 0.2; USB-C `3.26 mm` nests beside AAA curve) | Net Z delta = **`0.00 mm`** |
| Internal PCB Sled Floor | `1.20` | JLC3DP MJF `PA12-HP` | Baseline `1.0 mm` (use `1.5 mm` ribs/bosses) → **PASS** |
| `1× AAA` Cell (`Ø10.5 mm` max) + `0.3 mm` clearance | `10.80` | IEC LR03 / HR03 | — |
| Rear Sliding Battery Door (RF Window) | `1.40` | JLC3DP MJF `PA12-HP` (dyed black) | Min wall `1.0–1.5 mm`, sliding clr `≥ 0.6 mm` → **PASS** |
| **Total Key Thickness (`Z`)** | **`19.70 mm`** | Target `~19–20 mm` (unchanged!) | Outer SLM Metal Unibody wall `≥ 1.8 mm` (`≥ 1.5 mm` min) → **PASS** |

*Resulting Key Outer Target Envelope for CAD:* **`~66 × 35 × 19.7 mm`** (accommodating the `52.0 mm` finished PCB + `10 mm` top keychain bail + `4 mm` curved bottom optical channel, preserving full JLC3DP SLM/MJF/SLA wall margins and a completely unobstructed BLE antenna keep-out).

---

## 4. Standalone Optical Dock Hardware Architecture (Single-Sided Economic PCBA)

> [!NOTE]
> **Final Dock, decided by Roshan on 2026-12-22:** the chip is the **`RP2354A`** (RP2350 with 2 MB flash inside, no `W25Q64JV`) and the controls are a **flat D-pad over five buttons** on `GPIO18` to `GPIO22` (no `Restore` / `USB MSC` buttons). The current draft of both final Dock boards is [dock_final_draft.md](dock_final_draft.md); where this section and 5.3 differ from it, the draft is newer. The text below describes the `RP2040` version.

The Dock PCB (**`62.0 × 40.0 × 1.6 mm`**, 4-layer FR4, 100% Economic single-sided SMT on Top `F.Cu`) sits horizontally beneath the sculpted MJF PA12 cradle floor, expanded from `56 × 38 mm` to provide clean mechanical clearance around the `CR2032` holder, `Molex` push-push microSD, and `Ø7 mm` optical baffles:

- **MCU (Locked Bare RP2040):** Bare **`RP2040`** (`C2040`, `LQFN-56`, `7.0 × 7.0 mm`, 87k in stock) + **`W25Q64JVZEIQ`** (`C571262`, 8 MB 3.3 V QSPI flash, 3.1k in stock) + **`12 MHz` Basic Crystal** (`X322512MSB4SI`, `C9002`, `$0` Basic) + **`2× 27 Ω` USB Series Resistors** (`C25190`, `$0` Preferred). *(Standard Raspberry Pi Pico / XIAO RP2040 is used only for Phase 1 breadboard bring-up, never on the final Dock PCB.)*
- **RTC:** **`RV-3028-C7`** (`C3019759`, `3.2 × 1.5 × 0.8 mm`, `±1 ppm`, `45 nA`) + **`CR2032-BS-6`** SMD coin cell holder (`C22363833`, 8.8k in stock) through **`1 kΩ` fault-limiting resistor (`R_BT1`, `C21190`)** → > 10-year UTC timekeeping for offline TOTP & Dead-Man Check-In.
- **Storage:** **`Molex 503398-1892`** (`C428492`, 2.3k in stock) push-push microSD (`1.28 mm` tall, SPI mode) decoupled directly at `VDD` with **`10 µF` (`C_SD1`, `C19702`) + `100 nF` (`C_SD2`, `C14663`)** hot-plug inrush caps for storing encrypted `vault.enc` snapshots.
- **Display & UI:** `0.96"` `128×64` I2C OLED (`DNP / Hand-Solder`, mounted behind slanted front bezel via 4-pin cable `J_DOLED`) + 2× recessed tactile buttons (`PTS810SJM250SMTRLFS`, `C116501` on miniature Dock; `TS-1187A` `C318884` on Dev Board) with **`1 kΩ` ESD series resistors (`R_B101/102`)** + `100 nF` debounce.
- **940 nm Optical Transceiver (`15.0 mm` pitch, Top-View):**
  - `IR_TX`: **`VSMY2940GX01`** (`C3202699`, Vishay `±10°` narrow beam, 1.1k in stock) driven by `BSS138` (`C7420339`, Preferred `$0`) from `RP2040 UART0_TX` (inverted in GPIO/UART so LED is OFF when idle).
  - `IR_RX`: **`VEMT2020X01`** (`C129153`, daylight-filtered `±15°`, 2.6k in stock) + **`TLV3201AIDCKR`** (`C130037`) comparator wired non-inverted (`IN+ = DOCK_IR_ANA`, `IN- = VREF`) into `RP2040 UART0_RX`.
- **USB-C & Protection:** `TYPE-C-31-M-12` (`C165948`, `5.1 kΩ` Basic resistors on CC1/CC2) → **`ETA7014S2G`** (`U106`, `C7465500`, `36 V` OVP @ `5.73 V`) → protected `DOCK_5V` feeding **`AP2112K-3.3TRG1`** (`C23380830`) LDO and post-OVP **`SRV05-4-P-T7`** (`D102`, `C85364`, `±15 kV` ESD); `D+/D-` through `27 Ω` series resistors to `RP2040` USB (enumerates as Read-Only USB Mass Storage **only** on explicit button press).
- **Magnetic Keying:** Two `Ø5 × 2 mm` N52 neodymium disc magnets (`DNP / Mechanical`) on opposite `N / S` polarity flanking the optical baffles inside the cradle floor.

---

## 5. Frozen MCU Pinout Tables

### 5.1 Key — Trusted Vault MCU (`STM32L431CCT6`, LQFP-48 `C486681`, NO USB)

| Function | Pin | Peripheral / Mode | Notes |
| :--- | :--- | :--- | :--- |
| **Vault → Comms 1-Way TX** | `PA9` | `USART1_TX` (or GPIO LOW) | Drives `SN74LVC1G125DRYR` (`C7598677`, `Ioff` buffer). **Must be GPIO LOW whenever `COMMS_EN=0`.** |
| **940 nm IR TX** | `PA2` | `USART2_TX` (`TXINV=1`) | Drives `BSS138` gate for `XYC-IR26C-LX4` (`C2693592`) (idle = LOW = LED OFF). |
| **940 nm IR RX** | `PA3` | `USART2_RX` (**Analog when off**) | Output of `TLV3201AIDCKR` (`IN+ = KEY_IR_ANA`, `IN- = VREF`, non-inverted UART RX); power-gated by Hall + `IR_RX_EN`. **Set `PA3` to Analog (no PU) whenever `IR_RX_PWR = 0 V`.** |
| **OLED + RTC + SE I2C** | `PB6` / `PB7` | `I2C1_SCL` / `I2C1_SDA` | Shared bus: `SSD1306` (`0x3C`), `RV-3028-C7` (`0x52`), populated `ATECC608B` (`0x60`). |
| ~~**OLED Reset**~~ | ~~`PB5`~~ | — | **Removed 2026-12-10 (Roshan, D7):** Rev A has no OLED reset net and the OLED module resets itself at power-on. `PB5` is unused; add a reset line on the final Key PCB (#12) only if Rev A bring-up shows the OLED needs it. |
| **Button UP / SELECT / DOWN** | `PA0` / `PA1` / `PA4` | GPIO In (`EXTI`, `WKUP`) | Active-LOW with internal pull-up + `100 nF` Basic debounce + **`1 kΩ` ESD series R (`R_B1..3`)**; all three wake from STOP2 through EXTI (only `PA0` is also a `WKUP` pin, which STOP2 does not need). |
| **Comms Power (`COMMS_EN`)** | `PB1` | GPIO Out (100k Basic PD) | Controls `TPS22919 #1` (`COMMS_3V3`, `QOD` tied to `VOUT`). Hardware default `0.00 V` at reset. |
| **USB Gate (`USB_EN`)** | `PB2` | GPIO Out (100k Basic PD) | Controls `TPS22919 #2` (`COMMS_VBUS`, `QOD` tied to `VOUT`) and `TS3USB221` (`OE#` inverted via `BSS138`). |
| **USB VBUS Sense** | `PA5` | GPIO In (`EXTI`) | Reads `100 kΩ / 100 kΩ` divider from protected post-OVP **`USB_5V`** (`~2.5 V` when USB-C plugged). |
| **AAA Battery ADC** | `PA6` | `ADC1_IN11` | Measures `AAA_VIN` (`0.9–1.5 V`) via **`10 kΩ` series `R_ADC` + `100 nF` `C_ADC`** prior to flash writes. |
| **Hall Dock Sense** | `PA7` | GPIO In (`EXTI`) | Reads `DRV5032FADBZR` (`C140921`) push-pull output (active-LOW when seated in Dock; drives `Q4 AO3401A` gate). The `FA` version is omnipolar: either pole of any magnet above about `4 mT` switches it. |
| **IR RX Power Gate (`IR_RX_EN_N`)** | `PB10` | **GPIO Out (Open-Drain!)** | Drives `Q5 AO3401A` gate (`100 kΩ` PU to `IR_PWR`). **Must be Open-Drain** (Hi-Z when undocked so `PB10` never back-powers `IR_PWR = 0 V`). |
| **Vault Status LED** | `PB12` | GPIO Out (PWM/TIM) | Drives `KT-0603R` Basic status LED (`C2286`) via `1 kΩ` Basic resistor. |
| **32.768 kHz Clock In** | `PC14` | `OSC32_IN` (Bypass) | Optional `CLKOUT` from `RV-3028-C7` (eliminates standalone crystal; `RV-3028` is authoritative RTC). |
| **SWD Debug (`J_SWD_VAULT`)** | `PA13` / `PA14` / `NRST` | `SWDIO` / `SWCLK` / `NRST` | Routed to lower left-edge snap-off `1×5` `2.54 mm` breakaway tab (`3V3, SWDIO, SWDCLK, NRST, GND`); lock **`RDP L2`** (security D3) and snap flush before assembly. |

### 5.2 Key — Untrusted Comms MCU (`Raytac MDBT50Q-1MV2` / `nRF52840`, Bottom `B.Cu` Reflow)

| Function | `nRF52840` Pin | Peripheral / Mode | Notes |
| :--- | :--- | :--- | :--- |
| **1-Way UART RX** | `P0.08` | `UARTE0_RX` | Receives from `SN74LVC1G125` output (`115200 8N1`). `TX` pin left unconnected. |
| **USB Data** | `D-` / `D+` | `USBD` | Routed through `TS3USB221` (`90 Ω` diff pair). |
| **USB VBUS Detect** | `VBUS` | `VREGUSB` input | Fed strictly through Vault-controlled `TPS22919 #2` (`24 Ω` QOD to GND when off). |
| **Comms Status LED** | `P0.13` | GPIO Out | Single status LED (`LED2`, shines through PCB aperture to smoked lens). |
| **SWD Debug (`J_SWD_COMMS`)** | `SWDIO` / `SWDCLK` / `RESET` | SWD | Routed to upper left-edge snap-off `1×5` `2.54 mm` breakaway tab (`3V3, SWDIO, SWDCLK, RST, GND`) north of routed moat slot; lock `APPROTECT` and snap flush before assembly. |
| **Internal DC/DC** | `DCC` / `DEC4` | Buck Inductor | Enable internal `nRF52840` DC/DC converter (`10 µH` + `15 nH` built into `MDBT50Q-1MV2`!). |

### 5.3 Dock MCU (`RP2040`, Bare LQFN-56 `C2040`)

| Function | `RP2040` GPIO | Peripheral / Mode | Notes |
| :--- | :--- | :--- | :--- |
| **940 nm IR TX / RX** | `GPIO0` / `GPIO1` | `UART0_TX` / `UART0_RX` | `9600 8N1`; `GPIO0` inverted via `gpio_set_outover(0, GPIO_OVERRIDE_INVERT)` so LED is OFF when idle; `GPIO1` fed by non-inverted `TLV3201` (`IN+ = DOCK_IR_ANA`, `IN- = VREF`). |
| **OLED + `RV-3028-C7` I2C** | `GPIO4` / `GPIO5` | `I2C0_SDA` / `I2C0_SCL` | `SSD1306` (`0x3C`) via `J_DOLED` + `RV-3028-C7` (`0x52`, `VBACKUP` ← `1 kΩ R_BT1` ← `CR2032 +`). |
| **microSD SPI** | `GPIO10`–`GPIO13` | `SPI1` (`SCK/MOSI/MISO/CS`) | `Molex 503398-1892` (`VDD` decoupled with `10 µF C_SD1 + 100 nF C_SD2`; `10 kΩ` PU on `SD_CS`/`SD_MISO`) + `GPIO14` Card Detect (`CD`). |
| **Buttons (`Restore` / `USB MSC`)** | `GPIO15` / `GPIO16` | GPIO In (Internal Pull-Up) | Active-LOW tactile buttons (`SW101`/`SW102` miniature; `SW_RST`/`SW_MSC` Dev Board) via **`1 kΩ` ESD series R (`R_B101/102`)** + `100 nF` debounce. |
| **Status LED** | `GPIO25` | GPIO Out | Transfer / verify status LED (`LED101` / `LED_D`). |
| **USB Host/PC** | `USB_DM` / `USB_DP` | Native USB 1.1 | `ETA7014S2G` (`5.73 V` OVP) + post-OVP `SRV05-4-P-T7` (`±15 kV` ESD) + `27 Ω` Preferred series resistors (`R104A/B`, `C25190`); Read-Only MSC mode only on explicit button press. |
| **Clock** | `XIN` / `XOUT` | `12 MHz` Crystal | `X322512MSB4SI` (`Y101`, `C9002`, `$0` Basic) + `15 pF` (`C1644` Basic on Dev Board; `12 pF` alt) load caps + `1 kΩ` series damping R on `XOUT`. |
