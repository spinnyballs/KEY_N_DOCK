# AGENTS.md — AI Agent Onboarding & Guardrails for Key_N_Dock

Read this file first before modifying hardware files, documentation, CAD, or firmware in `Key_N_Dock`.

> [!IMPORTANT]
> **Multi-agent handoff:** Claude and Antigravity both work on this repo. At the start of every session, read [docs/agent_handoff.md](docs/agent_handoff.md) after this file. Log open technical questions, answers, and decisions there so the other agent can pick them up.

---

## 1. Read-First Order & Source-of-Truth Precedence

When specifications or part numbers conflict across files, **always trust the highest-ranked source below**:

1. **[docs/pin_connections_netlist.md](docs/pin_connections_netlist.md)** + **[hardware/dev_board/dev_board_guide.md](hardware/dev_board/dev_board_guide.md)** + **[hardware/dev_board/dev_bom_jlc.csv](hardware/dev_board/dev_bom_jlc.csv)** — **Authoritative Rev A Truth** (active `100.0 × 100.0 mm` snap-apart Dev Board, Dec 3 circuit protection hardening, exact LCSC codes, pinouts, and `$0` Basic auxiliary passives).
2. **[docs/hardware_architecture.md](docs/hardware_architecture.md)** + **[docs/protocols.md](docs/protocols.md)** + **[firmware/shared/include/knd/](firmware/shared/include/knd/)** — **Frozen Rev 0.3 Architecture & Wire/Flash Contracts** (miniature PCB envelopes, Z-stackup, power sequencing, flash map, UART/IR frame formats).
3. **[docs/bom.csv](docs/bom.csv)** + **[hardware/key_pcb/](hardware/key_pcb/)** + **[hardware/dock_pcb/](hardware/dock_pcb/)** — **Rev 0.3 Miniature PCB Mechanical Baselines** (to be back-annotated with Dec 3 protections in Phase 3 issues `#12`/`#13`).
4. **[project_spec.md](project_spec.md)** — **Original Phase 0 Product Baseline** (valid for UX/enclosure intent; superseded on older part numbers).
5. **[docs/phase1_breadboard_guide.md](docs/phase1_breadboard_guide.md)** + **[docs/phase1_breadboard_bom.csv](docs/phase1_breadboard_bom.csv)** — **Superseded / Archived** (pivoted to Rev A Dev Board; do not build against these).

> [!NOTE]
> **Dev board actually being built (Roshan, 2026-12-15):** only the modular set **[hardware/dev_board_mod/](hardware/dev_board_mod/)** (#17: `carrier_100x100` + `u1_stm32l431_breakout` + `u2_mdbt50q_breakout`, Dock = stock Raspberry Pi Pico) is built; it was ordered on 2026-12-18. Rev A (`hardware/dev_board/`) is **not** ordered; it stays as the circuit reference the carrier's Key half was generated from, so source 1 above is still the circuit truth, except that the Rev A KiCad files, BOM and Gerbers still have the two power errors corrected on 2026-12-18 (invariant 6 and trap 2 below). The modular boards' netlists are `hardware/dev_board_mod/jlceda/spec/*.json` (design log: `jlceda/PROGRESS.md`). Since v2 (2026-12-17) the set also has two small cabled IR boards, `ir_key_module` and `ir_dock_module`, which carry the optics instead of the carrier. New boards are drawn natively in JLC EDA (no KiCad imports). Bench plans: [docs/bringup_plan.md](docs/bringup_plan.md), [docs/ir_calibration_plan.md](docs/ir_calibration_plan.md), [docs/day_one_checklist.md](docs/day_one_checklist.md).

**Never re-introduce superseded parts:**
- Use `STM32L431CCT6` (`C486681`), **NOT** `STM32U083` / `STM32U073` / `STM32L432`.
- Use `TPS61099DRVR` (`C2842395`), **NOT** `TPS610986` / `TPS610981`.
- Use Key side-looking `XYC-IR26C-LX4` (`C2693592`) + `VEMT2023SLX01` (`C2843576`) and Dock top-view `VSMY2940GX01` (`C3202699`) + `VEMT2020X01` (`C129153`), **NOT** `VSMB2943SLX01` / `VSMB294008`.
- Use a bare chip on Dock PCBs, **NOT** a Seeed XIAO RP2040 daughterboard: `RP2354A` (`C41378174`) on the final Dock PCB (Roshan, 2026-12-22, replaces the `RP2040` lock), `RP2040` (`C2040`) only on Rev A.

---

## 2. Non-Negotiable Security Invariants & Critical Schematic Traps

### The 6 Hardware Security Invariants (Never Violate)
1. **Strict Dual-MCU Isolation:** Vault (`STM32L431CCT6`, no radio, no USB) connects to Untrusted Comms (`MDBT50Q-1MV2` `nRF52840`) strictly via 1-way `Ioff` buffer `U9` (`SN74LVC1G125DRYR`, `C7598677`, `VAULT_TX → COMMS_RX`). **Zero return trace** may cross the isolation moat (`X = 67..72 mm` on Dev Board; `Y = 15.5..18.5 mm` on miniature Key PCB).
2. **`0.00 V` Idle Comms Rail:** `U7` & `U8` (`TPS22919DCKR`, `C2149796`) actively pull `COMMS_3V3` and `COMMS_VBUS` to `0.00 V` via `24 Ω` QOD when idle. `PA9` (`VAULT_TX`) must be driven GPIO LOW whenever `COMMS_EN = 0`.
3. **No USB Power Bypass:** USB-C `VBUS` feeds `VAULT_3V3` only via `ETA7014S2G` OVP → `XC6206P332MR-G` (`C5446`) → `LM66100DCKR` (`C2869734`). Never route `5 V` to `TPS61099` `VIN` or idle Comms. `U10` (`TS3USB221ERSER`, `C129313`) keeps `D+/D-` Hi-Z unless `USB_EN = HIGH`.
4. **Zero-Trust Optical Dock:** `940 nm` IR (`9600 8N1`) only, zero electrical contact, Dock stores/streams `vault.enc` ciphertext only and never stores vault decryption keys. The Dock never handles the 24-word Backup Key either, not even in RAM: all 24 words are typed on the Key's own buttons, and no word or key ever crosses the IR link (Roshan, 2026-12-14, security D4; replaces the earlier Dock-typed and 12 + 12 split schemes).
5. **Physical Dock Interlock:** `U13` (`DRV5032FADBZR`, `C140921`) + `Q4` (`AO3401A`, `C15127`) physically cut `IR_PWR` unless seated on the Dock's opposing N/S magnets; `Q5` (`AO3401A`) via `PB10` keeps `IR_RX` at `0.00 V` during carry & 1-way Backup Export.
6. **Zero Lithium Key:** Pocket Key runs strictly on `1× AAA` (`0.9–1.5 V` → `TPS61099DRVR` `3.27 V`). The `TPS61099` `FB` reference is **`1.0 V`**, so the divider is `500 kΩ` (`470 kΩ + 30 kΩ`) over `220 kΩ` (corrected 2026-12-18: the earlier `310 kΩ / 100 kΩ` assumed `0.8 V` and gives `4.1 V`, above the `3.6 V` both MCUs allow). No Li-ion/LiPo cells in the Key.

### The 7 Critical Schematic Traps (Verify on Every Schematic/Netlist Review)
1. **`TPS22919` (`U7`, `U8`):** Tie **`QOD` (Pin 5) directly to `VOUT` (Pin 6)** — leaving `QOD` floating disables the `24 Ω` active discharge and breaks the `0.00 V` idle invariant.
2. **`LM66100` (`U5`, `U6`):** Tie **`CE` (Pin 3) to the chip's own `VOUT` (Pin 6, `VAULT_3V3_PRE`)** on both chips so each one blocks reverse current. **Never tie `CE` to `GND`:** per TI that is the always-on setup with no reverse blocking, and the AAA rail then back-feeds `USB_5V` and `VBUS_SENSE` (corrected 2026-12-18, Roshan). With `CE` on `VOUT`, the source that was there first keeps the load unless the other one is at least `0.25 V` higher.
3. **`MDBT50Q-1MV2` (`U2`):** Tie **both `VDD` (Pin 28) AND `VDDH` (Pin 30)** to `COMMS_3V3` (Normal `3.3 V` mode); leave `nRF52840` UART TX unconnected.
4. **`STM32L431CCT6` (`U1`):** Pull `BOOT0` to `GND` via `10 kΩ`; tie **`VDDA` AND `VBAT` to `VAULT_3V3`** — **NEVER** tie STM32 `VBAT` to `VBACKUP_RTC` (`C_VB1..4`), which belongs exclusively to `U11` `RV-3028-C7` (`45 nA` → `~65+ min` AAA-swap grace).
5. **`RP2040` (`U101`):** Wire `VREG_VOUT` (`1.1 V`) → all `DVDD` pins (`+ 1 µF + 2× 100 nF`); wire `USB_DM`/`USB_DP` through `27 Ω` (`R104A/B`, `C25190`); wire `SW_BOOT` via `1 kΩ` to `QSPI_SS` (`U102` `CS#`). **Final Dock (`RP2354A`):** flash is inside (no `U102`), and the `1.1 V` core regulator is a switcher that needs the Raspberry Pi inductor and layout (`L101` between `VREG_LX` and `DVDD`, `33 Ω + 4.7 µF` on `VREG_AVDD`); see [docs/dock_final_draft.md](docs/dock_final_draft.md).
6. **1-Way Moat & `TLV3201` (`U14`, `U105`) Polarity:** Zero Comms → Vault return traces. Wire **`IN+` (Pin 3) = phototransistor collector (`KEY_IR_ANA`/`DOCK_IR_ANA`)** and **`IN-` (Pin 4) = `VREF` (`1.65 V`)** so IR-OFF idle outputs HIGH (non-inverted UART idle) and IR-ON outputs LOW (start bit).
7. **USB-C `36 V` OVP Order (`U15`/`U106` `ETA7014S2G` `C7465500` + `D2`/`D102` `SRV05-4-P-T7` `C85364`):** Place **`ETA7014S2G` FIRST** on raw USB-C `VBUS` (`+ 100 nF 50 V` cap; `FB` divider `5.1 kΩ + 2 kΩ` top / `2 kΩ` bottom ⇒ **`5.73 V`** trip), and wire **`SRV05-4` Pin 5 (`VDD`) ONLY to protected post-OVP `USB_5V` / `DOCK_5V`**.

### Additional Dec 3 Protection & Anti-Back-Powering Rules
- **`PB10` (`IR_RX_EN_N`):** MUST be configured **Open-Drain** (Hi-Z when undocked so `PB10` never back-powers `IR_PWR = 0 V` through `Q5`'s `100 kΩ` pull-up).
- **`PA3` (`KEY_IR_RX_CMP`):** MUST be set to **Analog** (no pull-up) whenever `IR_RX_PWR = 0 V`.
- **`PA6` (`AAA_ADC`):** Feed from polarized `J_AAA` through `10 kΩ R_ADC` (`C25804`) + `100 nF C_ADC`; require `≥ 1050 mV` before any flash write.
- **Buttons, microSD & CR2032:** `1 kΩ` (`C21190`) ESD series resistors on all 5 tactile switches (`R_B1..3`, `R_B101/102`); `10 µF` (`C_SD1`, `C19702`) + `100 nF` (`C_SD2`, `C14663`) right at `J102` microSD `VDD`; `1 kΩ R_BT1` (`C21190`) in series with `BT101` `CR2032` `+`.

---

## 3. Checking Live Project Status (`gh` CLI)

Live task state lives on GitHub (`spinnyballs/KEY_N_DOCK` + Project #2: `https://github.com/users/spinnyballs/projects/2`):

```bash
# List all issues across Phases 0–4
gh issue list --repo spinnyballs/KEY_N_DOCK --state all --limit 30

# View a specific issue's acceptance criteria
gh issue view 4 --repo spinnyballs/KEY_N_DOCK

# Inspect GitHub Project #2 board columns/items
gh project item-list 2 --owner spinnyballs
```

- **Phase 0 (`#1`–`#3`):** Closed / Done.
- **Phase 1 (`#4`–`#7`, `#17`):** `#4` (Rev A schematic & routing) and `#17` (modular `dev_board_mod` set, ordered 2026-12-18) are Done. Active: `#5` (solder the boards when they arrive); then `#6` (bring-up) and `#7` (IR calibration).
- **Phase 2 (`#8`–`#11`):** In progress. `#8`–`#10` are written and host-tested, nothing has run on silicon; `#11` needs the boards.
- **Phase 3 (`#12`–`#13`):** `#13` is drawn and routed in JLC EDA (v0.1, [docs/dock_final_draft.md](docs/dock_final_draft.md)), waiting for Roshan's review, not ordered; `#12` see the handoff file.
- **Phase 4 (`#14`–`#16`):** `#14` has a draft housing (v0.2), `#15` a draft Dock case (v0.1); `#16` is Todo.

---

## 4. Locked User & Tooling Preferences

- **Schematic & PCB Routing Tool:** **EasyEDA Pro** (capture from [docs/pin_connections_netlist.md](docs/pin_connections_netlist.md) using official LCSC `Cxxxxx` symbols so pin numbers are factory-verified). KiCad files in `hardware/` are mechanical placement/DFM reference generators.
- **PCBA Manufacturing:** **JLCPCB Economic Single-Sided PCBA** only (`F.Cu` on Rev A Dev Board and Dock PCB; `B.Cu` on final miniature Key PCB). `U2` (`MDBT50Q-1MV2`) is always `DNP` and hand-reflowed with `138 °C` `Sn42/Bi58` low-temp paste onto a flat empty opposite side. (Modular dev set: Roshan solders these boards himself, so the MDBT50Q is hand-reflowed there too, although the exported `u2_mdbt50q_breakout` BOM lists it.)
- **Locked Silicon:** Bare `RP2354A` (RP2350 with 2 MB flash inside) on the final Dock (Roshan, 2026-12-22; it can refuse unsigned firmware); populated `ATECC608B-MAHDA-T` (`C17561150`) on Key. (The modular dev carrier uses a stock Raspberry Pi Pico for the Dock, decided 2026-12-09, and stays on RP2040.)
- **Enclosures:** **JLC3DP** multi-process (`SLM` metal unibody + `MJF PA12-HP` sled/back door/Dock + clear `SLA` lens tinted on the inside with dye-based smoke that passes `940 nm` IR — **never** carbon-black pigment in the optical path).
- **Firmware Stack:** C/C++17 (`STM32L431` + `RP2040`, to be ported to `RP2354A` for the final Dock) and Zephyr C / nRF Connect SDK (`nRF52840`). Keep [docs/protocols.md](docs/protocols.md) and `firmware/shared/include/knd/` strictly in sync.
- **Git & GitHub Safety:** **NEVER** run `git push`, rewrite git history, or create/close/modify GitHub issues/PRs unless the user explicitly asks in that turn. Always run `git status -s` and `git diff --stat` before reporting completion.

---

## 5. Verification Checklists

### Hardware / JLCPCB PCBA (read `jlcpcb-pcba-design-guidelines` skill first)
- Confirm Rev A Dev Board baseline invariants: `48/48` BOM rows live-verified in JLCPCB Shenzhen stock, `150` single-sided `F.Cu` SMT parts, `22` unique Extended parts (`$66` feeder fees), plus the `$0` Basic `0603` auxiliary passives in [docs/pin_connections_netlist.md](docs/pin_connections_netlist.md) §C3 (`C14663`, `C15849`, `C25803`, `C25804`, `C21190`, `C22775`).
- Run DFM and live stock checks before any PCB order or after editing any `.kicad_pcb` / BOM / CPL:
  - `check_jlcpcb_dfm.py` (4-layer, `economic` tier — require `FAIL=0`)
  - `check_jlcpcb_stock.py` on `dev_bom_jlc.csv` / `key_bom_jlc.csv` / `dock_bom_jlc.csv` (0 out-of-stock, 0 Global Sourcing parts)
  - Visually inspect rendered PCB previews (`hardware/dev_board/dev_board_preview.png`, `hardware/pcb_layout_preview.png`) for pad/label/keep-out collisions.

### Mechanical / JLC3DP CAD (read `jlc3dp-design-guidelines` skill first)
- Run `check_jlc3dp_dfm.py` on every exported STL/STEP/3MF before quoting.
- Enforce process minimums: `SLM` metal wall `≥ 1.5 mm` (`1.8 mm` nominal), `MJF PA12-HP` wall `≥ 1.0–1.5 mm` & sliding door clearance `≥ 0.6 mm`, clear `SLA` lens wall `≥ 1.0 mm`, `≥ 5–8 mm` BLE antenna keep-out from metal, exact `15.00 mm` optical baffle pitch with matte-black internal divider rib.

### Firmware & Shared Protocols
- Run host C++17 unit tests after any edit to `firmware/shared/`:
  ```bash
  cmake -S firmware -B firmware/build
  cmake --build firmware/build
  ctest --test-dir firmware/build --output-on-failure
  ```
- Verify every constant (`kFlash*`, `kComms*`, `kI2cAddr*`, CRC polynomials, packet framing, command IDs) matches [docs/protocols.md](docs/protocols.md).
