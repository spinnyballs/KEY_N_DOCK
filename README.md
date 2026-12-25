# Key_N_Dock

**Air-gapped, zero-lithium (`1× AAA`) dual-MCU pocket password vault & offline TOTP authenticator paired with a zero-contact `940 nm` standalone Optical Backup Dock.**

All password generation, selection, unlocking, and injection decisions happen exclusively on the Pocket Key's Trusted Vault MCU. Host computers and phones only ever see a standard dumb HID keyboard (over BLE LESC Level 4 or USB-C) and can never query, enumerate, or dump the vault.

- **Repository:** [`spinnyballs/KEY_N_DOCK`](https://github.com/spinnyballs/KEY_N_DOCK)
- **Live Roadmap & Task Board:** [GitHub Project #2](https://github.com/users/spinnyballs/projects/2) (`gh issue list --repo spinnyballs/KEY_N_DOCK --state all`)
- **License:** [MIT](LICENSE)

> [!WARNING]
> **Hardware Status (Modular Dev Set v2, Ordered 2026-12-18):** The modular boards ([hardware/dev_board_mod/](hardware/dev_board_mod/)) are ordered but have **not** arrived, so nothing here has run on real hardware yet. Wait for Phase 1 bench bring-up (`#5`–`#7`) before cloning any board. **Do not fabricate Rev A** ([hardware/dev_board/](hardware/dev_board/)): its KiCad files and Gerbers still have two power faults that are fixed only on the modular carrier (the boost divider gives `4.1 V`, and `LM66100` `CE` is on `GND`).

---

## Current Status & Roadmap

| Phase | Issues | Status | Milestone Summary |
| :--- | :--- | :--- | :--- |
| **Phase 0 — Architecture & Dev Board Design** | `#1`–`#3` | **Done (Closed)** | Locked Rev 0.3 dual-MCU architecture & JLCPCB BOM, froze wire protocols & C++17 shared headers, and designed the unified `100.0 × 100.0 mm` Rev A Dev Board with Dec 3 circuit protection hardening. |
| **Phase 1 — Dev Board Bring-Up** | `#4`–`#7`, `#17` | **In Progress (`#4`, `#17` Done)** | **`#4` Done:** Self-contained KiCad 10 LCSC schematic (`0` ERC errors), 4-layer `JLC04161H-7628` routing (`0` DRC / `0` unconnected / `0` invariant violations), and 14-file JLCPCB Gerber/BOM/CPL package for Rev A, which was never ordered (see the warning above). **`#17` Done:** the modular `dev_board_mod` set v2 (carrier + U1/U2 breakouts + two small IR boards on cables + stock Pico) was drawn natively in JLC EDA and ordered on 2026-12-18. The clock chip spots stay empty for now; an adapter board that puts the final boards' `RX8900` clock there is being drawn. **Next:** solder the boards when they arrive (`#5`), bench power/`0.00 V` Comms/OVP audit (`#6`, [docs/bringup_plan.md](docs/bringup_plan.md)), `940 nm` IR + Hall interlock calibration on the cabled IR boards (`#7`, [docs/ir_calibration_plan.md](docs/ir_calibration_plan.md)). |
| **Phase 2 — Core Firmware & Security Audit** | `#8`–`#11` | **In Progress** | `STM32L431` Vault C/C++17 (`#8`), `nRF52840` Zephyr Comms (`#9`) and `RP2040` Optical Dock C/C++17 (`#10`) are written, drivers included, and pass their host tests (`38` test programs); nothing has run on silicon. That includes your own passwords and 2FA secrets typed on the Key, the security fixes that don't need the boards, and the `ATECC608B` PIN try limit ([design](docs/security/atecc_try_limit.md)), which has only run on a simulated chip. **Needs the boards:** bring-up of all three, and end-to-end invariant & power-loss fault-injection testing (`#11`). |
| **Phase 3 — Miniature Production PCBs** | `#12`–`#13` | **Todo** | Back-annotate Dev Board findings & Dec 3 protections into the final `22.5 × 52.0 mm` single-sided `B.Cu` Key PCB (`#12`; the housing draft proposes `26.6 × 57.0 mm`) and `62.0 × 40.0 mm` `F.Cu` Optical Dock PCB (`#13`). |
| **Phase 4 — Multi-Process Enclosures & Carry Validation** | `#14`–`#16` | **Draft CAD (`#14`)** | Key housing draft v0.2 is in [mechanical/key_housing/](mechanical/key_housing/) ([notes](docs/key_housing_draft.md)), nothing ordered. Parametric CAD for JLC3DP enclosures (`SLM` metal unibody + `MJF PA12-HP` sled/door + inside-dyed clear `SLA` `940 nm` lens `#14`, Dock cradle `#15`) and full carry/battery/drop validation (`#16`). |

> [!NOTE]
> **Prototyping Pivot:** Phase 1 pivoted away from a `$250` solderless breadboard (`docs/phase1_breadboard_*`, now archived) to a unified **`100.0 × 100.0 mm` snap-apart Rev A Dev Board** (`hardware/dev_board/`) that places both the Key Dev Half and Dock Dev Half on one **JLCPCB Economic single-sided (`F.Cu`) PCBA** order (`150` SMT parts incl. `32` `$0` Basic auxiliary passives, `48/48` BOM rows live-verified in JLCPCB Shenzhen stock, `22` unique Extended parts = `$66` combined feeder fees). Since 2026-12-15 only the modular set (`hardware/dev_board_mod/`) is built; Rev A stays as its circuit reference.

---

## 6 Non-Negotiable Hardware Security Invariants

Every schematic, PCB layout, enclosure, and firmware change **must** preserve all six invariants:

1. **Strict Dual-MCU Hardware Isolation:** The Trusted Vault MCU (`STM32L431CCT6`, `C486681`) has **no radio** and **no USB peripheral**. It connects to the Untrusted Comms MCU (`MDBT50Q-1MV2` `nRF52840`) exclusively through a physically **1-way `Ioff`-rated data diode** (`U9` `SN74LVC1G125DRYR`, `C7598677`, `VAULT_TX → COMMS_RX`) with **zero return trace**.
2. **`0.00 V` Idle Comms Rail:** When locked or idle, `2× TPS22919DCKR` load switches (`U7`, `U8`, `C2149796`) with **`QOD` (Pin 5) tied directly to `VOUT` (Pin 6)** actively discharge both `COMMS_3V3` and `COMMS_VBUS` through `24 Ω` to **`0.00 V`**. `VAULT_TX` (`PA9`) is driven GPIO LOW behind the `Ioff` buffer (powered from `COMMS_3V3`) to eliminate parasitic back-powering.
3. **No USB Power Bypass:** Raw USB-C `VBUS` passes first through **`ETA7014S2G`** (`U15`/`U106`, `C7465500`, `36 V` active OVP set to **`5.73 V`**) and post-OVP **`SRV05-4-P-T7`** (`D2`/`D102`, `C85364`, `±15 kV` ESD). Fallback power (`XC6206P332MR-G` `C5446` + `LM66100DCKR` `C2869734`) feeds `VAULT_3V3` only — never `TPS61099` `VIN` and never idle Comms. USB `D+/D-` lines stay Hi-Z behind `U10` `TS3USB221ERSER` (`C129313`) until explicit `USB_EN`.
4. **Zero-Trust Optical Dock:** Backup and restore transfers occur strictly via **invisible `940 nm` IR** (`9600 8N1`) with **zero electrical contact**. The standalone `RP2040` Dock never holds vault decryption keys; it only stores/streams authenticated `AES-256-GCM` / `ChaCha20-Poly1305` `vault.enc` ciphertext on `microSD` with dual-OLED `SHA-256` fingerprint confirmation.
5. **Physical Dock Interlock:** A nanopower Hall switch (`U13` `DRV5032FADBZR`, `C140921`) + `Q4` `AO3401A` (`C15127`) P-MOSFET physically cut `IR_PWR` to the Key's `940 nm` IR port unless the Key is seated over the Dock's opposing N/S magnets. A secondary Vault-controlled P-MOSFET (`Q5` `AO3401A` driven by **`PB10` Open-Drain**) keeps `IR_RX` + `TLV3201` at `0.00 V` during carry and 1-way Backup Export.
6. **Zero Lithium Battery:** The Pocket Key runs exclusively on a single replaceable **`1× AAA`** cell (NiMH Eneloop or Alkaline, `0.9–1.5 V`) via `TPS61099DRVR` (`C2842395`, `400 nA` auto-PFM/PWM boost) for unrestricted global air travel. *(The stationary Dock uses a `CR2032` coin cell behind `1 kΩ R_BT1` strictly for `RV-3028-C7` UTC timekeeping.)*

---

## Key Architecture Specifications

### Pocket Key (Vault + Untrusted Comms)
- **Trusted Vault:** `STM32L431CCT6` (`C486681`, Cortex-M4 80 MHz, 256 KB Flash, 64 KB SRAM, NIST HW TRNG, **no USB**), populated **`ATECC608B-MAHDA-T`** (`U12`, `C17561150`) hardware secure element, **`RV-3028-C7`** (`U11`, `C3019759`, `±1 ppm`, `45 nA` RTC backed exclusively by `4× 22 µF` `C_VB1..4` for `~65+ min` AAA-swap grace — `STM32L431 VBAT` is tied to `VAULT_3V3`), `0.96"` `128×64` I2C OLED (`0x3C`), 3× side buttons.
- **Untrusted Comms:** Pre-certified **Raytac `MDBT50Q-1MV2`** (`U2`, `nRF52840`, `DNP` hand-reflow with `138 °C` `Sn42/Bi58` low-temp paste), enforcing BLE Security Mode 1 Level 4 (LESC + Vault-generated 6-digit passkey) and gated USB HID.
- **Power & Dec 3 Protection Hardening:** `TPS61099DRVR` (`3.27 V`) + `XC6206P332MR-G` (`3.30 V`) OR-ed via `2× LM66100DCKR` (`CE → own VOUT`, reverse-current blocking), `88 µF` hold-up (`4× 22 µF` `C_H1..4`), `ETA7014S2G` (`5.73 V` OVP) → `SRV05-4-P-T7` (`±15 kV` ESD) on USB-C, polarized `J_AAA` + `10 kΩ R_ADC` (`C25804`) on `PA6`, `1 kΩ` (`C21190`) ESD series resistors on all tactile buttons, `PB10` Open-Drain & `PA3` Analog anti-back-powering rules, and non-inverted `TLV3201` (`C130037`) polarity (`IN+ = ANA`, `IN- = VREF`).
- **Key `940 nm` Side-Looking Optics (`15.0 mm` pitch):** `XYC-IR26C-LX4` (`D1`, `C2693592`) TX + `VEMT2023SLX01` (`Q1`, `C2843576`) RX.

### Standalone Optical Backup Dock
- **Core:** Bare **`RP2354A`** (RP2350 with 2 MB flash inside) on the final Dock PCB (decided 2026-12-22, [draft](docs/dock_final_draft.md)); `RP2040` (`U101`, `C2040`) + `W25Q32JVSSIQ` (`U102`, `C82344`) on the Rev A Dev Board, Raspberry Pi Pico on the modular carrier, `12 MHz` crystal (`Y101`, `C9002`), `AP2112K-3.3` (`U103`, `C23380830`), `ETA7014S2G` (`U106`) + `SRV05-4-P-T7` (`D102`) USB-C protection.
- **Storage & Timekeeping:** `Molex 503398-1892` push-push `microSD` (`J102`, `C428492`) with local `10 µF` (`C_SD1`, `C19702`) + `100 nF` (`C_SD2`, `C14663`) hot-plug decoupling; `RV-3028-C7` (`U104`, `C3019759`) + `CR2032-BS-6` (`BT101`, `C22363833`) via `1 kΩ R_BT1` (`C21190`) fault-current resistor; `0.96"` I2C OLED + `Restore` / `USB_MSC` buttons.
- **Dock `940 nm` Top-View Optics (`15.0 mm` pitch):** `VSMY2940GX01` (`D101`, `C3202699`) TX + `VEMT2020X01` (`Q101`, `C129153`) RX + `TLV3201` (`U105`, `C130037`).

### Tooling & Stack
- **EDA / PCB:** EasyEDA Pro (schematic capture & final 4-layer routing from [docs/pin_connections_netlist.md](docs/pin_connections_netlist.md)); JLCPCB Economic single-sided PCBA.
- **Enclosures:** JLC3DP multi-process (`SLM` metal unibody + `MJF PA12-HP` sled/door/Dock + inside-dyed clear `SLA` `940 nm`-transparent lens).
- **Firmware:** C/C++17 (`STM32L431` Vault + `RP2040` Dock) and Zephyr C / nRF Connect SDK (`nRF52840` Comms).

---

## Repository Map & Source-of-Truth Precedence

When documents overlap across revisions, follow this precedence order (top = most authoritative):

| Priority | Path | Status | Contents |
| :---: | :--- | :--- | :--- |
| **1** | [docs/pin_connections_netlist.md](docs/pin_connections_netlist.md) | **Latest Rev A Truth** | Pin-by-pin schematic netlist for EasyEDA Pro, 7 critical schematic traps, Dec 3 OVP/ESD/anti-back-powering protections, debug header pinouts, and `$0` Basic `0603` auxiliary passives. |
| **1** | [hardware/dev_board_mod/](hardware/dev_board_mod/) | **Dev Set Being Built** | Modular set v2: carrier, `U1`/`U2` breakouts, Key and Dock IR boards, and the `RX8900` clock adapter `rtc_adapter` (drawn and checked, not ordered). Netlists in `jlceda/spec/`, fab files in [exports/](hardware/dev_board_mod/exports/), design log in [PROGRESS.md](hardware/dev_board_mod/jlceda/PROGRESS.md). |
| **1** | [hardware/dev_board/](hardware/dev_board/) | **Circuit Reference (Not Ordered)** | Its boost divider and `LM66100` `CE` wiring are wrong; the netlist above has the corrected values. Unified `100.0 × 100.0 mm` snap-apart Dev Board: [dev_board_guide.md](hardware/dev_board/dev_board_guide.md), [dev_bom_jlc.csv](hardware/dev_board/dev_bom_jlc.csv) (`48` rows / `150` SMT parts), [dev_cpl_jlc.csv](hardware/dev_board/dev_cpl_jlc.csv), [generate_dev_board.py](hardware/dev_board/generate_dev_board.py), KiCad reference files, and preview renders. |
| **2** | [docs/hardware_architecture.md](docs/hardware_architecture.md) | **Rev 0.3 Architecture** | Power tree, current/battery budget (`> 12 months` daily carry), `22.5 × 52.0 mm` Key & `62.0 × 40.0 mm` Dock envelopes, Z-stackup (`19.70 mm`), frozen MCU pinouts, and Dec 3 protection addendum. |
| **2** | [docs/protocols.md](docs/protocols.md) | **Frozen Wire Spec** | `STM32L431CCT6` 256 KB flash memory map, `128 B` AEAD slot format, 1-way `115200` Vault → Comms UART frames, and `9600` `940 nm` Optical Backup/Restore/Check-In flows. |
| **2** | [firmware/](firmware/) | **Firmware & Host Tests** | [vault/](firmware/vault/) (`STM32L431`), [dock/](firmware/dock/) (`RP2040`), [comms/](firmware/comms/) (Zephyr, `nRF52840`), [bringup/](firmware/bringup/) (self-test images), [tools/](firmware/tools/) (build & flash scripts), [CMakeLists.txt](firmware/CMakeLists.txt), shared C++17 headers (`shared/include/knd/` [`hw_config.hpp`](firmware/shared/include/knd/hw_config.hpp), [`protocols.hpp`](firmware/shared/include/knd/protocols.hpp), [`vault_format.hpp`](firmware/shared/include/knd/vault_format.hpp)), and host tests ([test_protocols.cpp](firmware/shared/tests/test_protocols.cpp)). |
| **2** | [docs/day_one_checklist.md](docs/day_one_checklist.md), [docs/bringup_plan.md](docs/bringup_plan.md), [docs/ir_calibration_plan.md](docs/ir_calibration_plan.md), [docs/firmware_toolchain.md](docs/firmware_toolchain.md) | **Bench Plans** | Order of work at the bench, pass limits, IR calibration, building & flashing. |
| **2** | [docs/bench_guide/bench_guide.pdf](docs/bench_guide/bench_guide.pdf) | **Bench Guide Slides** | 65 slides for the modular v2 boards: placement and polarity maps, probe points, every test with its expected reading ([how to rebuild](docs/bench_guide/README.md)). |
| **3** | [docs/bom.csv](docs/bom.csv) & [hardware/key_pcb/](hardware/key_pcb/), [hardware/dock_pcb/](hardware/dock_pcb/) | **Rev 0.3 Miniature Baseline** | Final miniature `22.5 × 52.0 mm` Key PCB (`B.Cu` single-sided + split snap-off SWD tabs) and `62.0 × 40.0 mm` Dock PCB mechanical layouts (Phase 3 `#12`/`#13` will back-annotate Dec 3 protections). |
| **Draft** | [mechanical/key_housing/](mechanical/key_housing/) & [hardware/key_pcb_final/](hardware/key_pcb_final/) | **Draft v0.2** | Key housing CAD and the matching board outline (not routed), described in [docs/key_housing_draft.md](docs/key_housing_draft.md). |
| **Draft** | [mechanical/dock_housing/](mechanical/dock_housing/) & [hardware/dock_pcb_final/](hardware/dock_pcb_final/) | **Draft v0.1** | Final Dock case and cradle, and its two boards (drawn and routed, not ordered), described in [docs/dock_final_draft.md](docs/dock_final_draft.md). |
| **Ref** | [mechanical/printed/](mechanical/printed/) | **Printed Bench Parts** | Carrier base plate, IR frame, IR and header jigs, mock-ups, lens coupons. |
| **Ref** | [docs/security/](docs/security/) | **Paper Review** | [security_report.md](docs/security/security_report.md), the threat reviews behind it, and the `ATECC608B` try-limit design. |
| **Ref** | [docs/agent_handoff.md](docs/agent_handoff.md) | **Decisions Log** | Open questions and dated decisions. |
| **Ref** | [project_spec.md](project_spec.md) | **Phase 0 Baseline** | Original high-level product specification & UX/CAD vision (superseded on older part numbers by Rev 0.3 / Rev A docs above). |
| **Archive** | [docs/phase1_breadboard_guide.md](docs/phase1_breadboard_guide.md) & [docs/phase1_breadboard_bom.csv](docs/phase1_breadboard_bom.csv) | **Superseded** | Archived `$250` solderless breadboard plan — replaced by the unified `100.0 × 100.0 mm` Rev A Dev Board. |

*For AI coding and hardware agents onboarding to this repository, read [AGENTS.md](AGENTS.md) first.*

---

## Next Steps & Quick Commands

1. **Active Hardware Tasks (`#5`–`#7`):** The modular `dev_board_mod` set was ordered on 2026-12-18 (exports in [hardware/dev_board_mod/exports/](hardware/dev_board_mod/exports/)). When it arrives, solder it (`#5`) and follow [docs/day_one_checklist.md](docs/day_one_checklist.md).
2. **Run All Firmware Host Tests (C++17):**
   ```bash
   cmake -S firmware -B firmware/build
   cmake --build firmware/build
   ctest --test-dir firmware/build --output-on-failure
   ```
3. **Check Live Issues & Roadmap:**
   ```bash
   gh issue list --repo spinnyballs/KEY_N_DOCK --state all
   ```
