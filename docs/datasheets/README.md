# Datasheets: Rev A Dev Board

Reference datasheets for every active part (ICs, transistors, IR emitters and detectors) and the connectors, crystal and inductor on the Rev A Dev Board, from [hardware/dev_board/dev_bom_jlc.csv](../../hardware/dev_board/dev_bom_jlc.csv). Resistors and capacitors are left out.

Downloaded 2026-12-09. **The PDFs are gitignored** (Roshan, 2026-12-09); only this index is tracked. On a fresh clone, re-download each file from its source link below. **Source** says where each PDF came from: *Official* is the manufacturer's site; *LCSC* is the PDF LCSC links from the part page (for most parts that is the manufacturer's own PDF, re-hosted). Every PDF was checked to start with `%PDF` and its first page names the right part.

The `#17` modular suite (`hardware/dev_board_mod/`) reuses these silicon parts (U1 STM32L431, U2 MDBT50Q, the Pico's RP2040), so it mostly needs no extra datasheets. Its IR test boards (v2, 2026-12-17) add three parts, listed at the end of the Shared section.

## Key side (Vault, power, Comms, optics)

| Refdes | Part | Maker | LCSC | File | Source |
| :--- | :--- | :--- | :--- | :--- | :--- |
| U1 | STM32L431CCT6 (Vault MCU) | ST | C486681 | [STM32L431CCT6_vault-MCU_datasheet.pdf](STM32L431CCT6_vault-MCU_datasheet.pdf) | Official: <https://www.st.com/resource/en/datasheet/stm32l431cc.pdf> |
| U2 (DNP) | MDBT50Q-1MV2 (nRF52840 BLE module) | Raytac | n/a (hand-reflowed) | [MDBT50Q-1MV2_nRF52840-BLE-module_datasheet.pdf](MDBT50Q-1MV2_nRF52840-BLE-module_datasheet.pdf) | Official: <https://www.raytac.com/download/index.php?index_id=43> (spec Ver. L, 2023-05-24) |
| U3 | TPS61099DRVR (AAA boost) | TI | C2842395 | [TPS61099_boost-converter_datasheet.pdf](TPS61099_boost-converter_datasheet.pdf) | Official: <https://www.ti.com/lit/ds/symlink/tps61099.pdf> |
| U4 | XC6206P332MR-G (3.3 V LDO) | Torex | C5446 | [XC6206P332MR_3V3-LDO_datasheet.pdf](XC6206P332MR_3V3-LDO_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/221c990eb3a74b8a8233f22168ce0d59.pdf?productCode=C5446> (Torex site returned 403) |
| U5, U6 | LM66100DCKR (ideal diode) | TI | C2869734 | [LM66100_ideal-diode_datasheet.pdf](LM66100_ideal-diode_datasheet.pdf) | Official: <https://www.ti.com/lit/ds/symlink/lm66100.pdf> |
| U7, U8 | TPS22919DCKR (load switch, QOD) | TI | C2149796 | [TPS22919_load-switch_datasheet.pdf](TPS22919_load-switch_datasheet.pdf) | Official: <https://www.ti.com/lit/ds/symlink/tps22919.pdf> |
| U9 | SN74LVC1G125DRYR (1-way moat buffer) | **UMW** (second source) | C7598677 | [SN74LVC1G125DRYR-UMW_buffer_datasheet.pdf](SN74LVC1G125DRYR-UMW_buffer_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/8e1bbabd9384b45e8b6f53a838ce6d6e.pdf?productCode=C7598677> |
| U9 (ref) | SN74LVC1G125 (original) | TI | n/a | [SN74LVC1G125-TI-original_buffer_datasheet.pdf](SN74LVC1G125-TI-original_buffer_datasheet.pdf) | Official: <https://www.ti.com/lit/ds/symlink/sn74lvc1g125.pdf> |
| U10 | TS3USB221ERSER (USB D+/D- switch) | TI | C129313 | [TS3USB221E_USB-switch_datasheet.pdf](TS3USB221E_USB-switch_datasheet.pdf) | Official: <https://www.ti.com/lit/ds/symlink/ts3usb221e.pdf> |
| U11, U104 | RV-3028-C7 (RTC) | Micro Crystal | C3019759 | **missing**, see below | Official: <https://www.microcrystal.com/fileadmin/Media/Products/RTC/Datasheet/RV-3028-C7.pdf> and App Manual <https://www.microcrystal.com/fileadmin/Media/Products/RTC/App.Manual/RV-3028-C7_App-Manual.pdf> |
| U12 | ATECC608B-MAHDA-T (secure element) | Microchip | C17561150 | [ATECC608B_secure-element_summary-datasheet.pdf](ATECC608B_secure-element_summary-datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/2c66bd8a9b625ebf19385e67ca20526c.pdf?productCode=C17561150> (public *summary*; the full datasheet is under NDA from Microchip) |
| U13 | DRV5032FADBZR (Hall switch, dock interlock) | TI | C140921 | [DRV5032_hall-switch_datasheet.pdf](DRV5032_hall-switch_datasheet.pdf) | Official: <https://www.ti.com/lit/ds/symlink/drv5032.pdf> |
| U14, U105 | TLV3201AIDCKR (IR comparator) | TI | C130037 | [TLV3201_comparator_datasheet.pdf](TLV3201_comparator_datasheet.pdf) | Official: <https://www.ti.com/lit/ds/symlink/tlv3201.pdf> |
| U15, U106 | ETA7014S2G (36 V USB OVP) | ETA Solutions | C7465500 | [ETA7014S2G_USB-OVP_datasheet.pdf](ETA7014S2G_USB-OVP_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/eaefa0007780882d8a1bbc092e687218.pdf?productCode=C7465500> |
| D2, D102 | SRV05-4-P-T7 (USB ESD array) | ProTek | C85364 | [SRV05-4-P-T7_USB-ESD_datasheet.pdf](SRV05-4-P-T7_USB-ESD_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/0b2cf2fdd2f14e66be3175076b23ed3e.pdf?productCode=C85364> |
| Q2, Q3, Q102 | BSS138 (N-MOSFET) | R+O | C7420339 | [BSS138-R+O_N-MOSFET_datasheet.pdf](BSS138-R+O_N-MOSFET_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/514e3e5ec4f4cdec2b1076b59af25652.pdf?productCode=C7420339> |
| Q4, Q5 | AO3401A (P-MOSFET, IR power cut) | AOS | C15127 | [AO3401A_P-MOSFET_datasheet.pdf](AO3401A_P-MOSFET_datasheet.pdf) | Official: <https://www.aosmd.com/res/datasheets/AO3401A.pdf> |
| D1 | XYC-IR26C-LX4 (Key 940 nm IR LED; page 7 shows the lens on **top**, so it is not side-looking, see [ir_calibration_plan.md](../ir_calibration_plan.md) §1b) | Newopto | C2693592 | [XYC-IR26C-LX4_key-IR-LED_datasheet.pdf](XYC-IR26C-LX4_key-IR-LED_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/1b82d13347bc8c7110532714ac50aaf6.pdf?productCode=C2693592> |
| Q1 | VEMT2023SLX01 (Key side phototransistor) | Vishay | C2843576 | [VEMT2023SLX01_key-IR-phototransistor_datasheet.pdf](VEMT2023SLX01_key-IR-phototransistor_datasheet.pdf) | LCSC (Vishay PDF): <https://datasheet.lcsc.com/datasheet/pdf/c8d00512e47524637a99f5ec90062a76.pdf?productCode=C2843576> |
| L1 | APH252010C2R2MP01 (2.2 µH boost inductor) | APV | C42455341 | [APH252010C2R2MP01_2u2H-inductor_datasheet.pdf](APH252010C2R2MP01_2u2H-inductor_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/a551daae3b7727d54ff6d7de7e21cfd7.pdf?productCode=C42455341> |

## Dock side

| Refdes | Part | Maker | LCSC | File | Source |
| :--- | :--- | :--- | :--- | :--- | :--- |
| U101 | RP2040 (Dock MCU) | Raspberry Pi | C2040 | [RP2040_dock-MCU_datasheet.pdf](RP2040_dock-MCU_datasheet.pdf) | Official: <https://datasheets.raspberrypi.com/rp2040/rp2040-datasheet.pdf> |
| U101 (ref) | Hardware design with RP2040 | Raspberry Pi | n/a | [RP2040_hardware-design-guide.pdf](RP2040_hardware-design-guide.pdf) | Official: <https://datasheets.raspberrypi.com/rp2040/hardware-design-with-rp2040.pdf> |
| U102 | W25Q32JVSSIQ (32 Mbit QSPI flash) | Winbond | C82344 | [W25Q32JV_QSPI-flash_datasheet.pdf](W25Q32JV_QSPI-flash_datasheet.pdf) | LCSC (Winbond PDF, Rev C): <https://datasheet.lcsc.com/datasheet/pdf/db5e59c6ef1e440d90f12b9374568187.pdf?productCode=C82344> |
| U103 | AP2112K-3.3TRG1 (3.3 V LDO) | **TECH PUBLIC** (second source) | C23380830 | [AP2112K-3.3-TECHPUBLIC_LDO_datasheet.pdf](AP2112K-3.3-TECHPUBLIC_LDO_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/6334215d19505e864d16d9e12e383172.pdf?productCode=C23380830> |
| U103 (ref) | AP2112 (original) | Diodes Inc. | n/a | [AP2112-Diodes-original_LDO_datasheet.pdf](AP2112-Diodes-original_LDO_datasheet.pdf) | Official: <https://www.diodes.com/assets/Datasheets/AP2112.pdf> |
| Y101 | X322512MSB4SI (12 MHz crystal) | YXC | C9002 | [X322512MSB4SI_12MHz-crystal_datasheet.pdf](X322512MSB4SI_12MHz-crystal_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/a84bd8d530dd46e4b0f6d0ee59d8a89c.pdf?productCode=C9002> |
| D101 | VSMY2940GX01 (Dock 940 nm top IR LED) | Vishay | C3202699 | [VSMY2940GX01_dock-IR-LED_datasheet.pdf](VSMY2940GX01_dock-IR-LED_datasheet.pdf) | LCSC (Vishay PDF): <https://datasheet.lcsc.com/datasheet/pdf/dee5c1a7b2c5e6fb5fe5c7e18fb77b99.pdf?productCode=C3202699> |
| Q101 | VEMT2020X01 (Dock top phototransistor) | Vishay | C129153 | [VEMT2020X01_dock-IR-phototransistor_datasheet.pdf](VEMT2020X01_dock-IR-phototransistor_datasheet.pdf) | LCSC (Vishay PDF): <https://datasheet.lcsc.com/datasheet/pdf/d0ae2b3a97534501ad72c66fe5521344.pdf?productCode=C129153> |
| J102 | 503398-1892 (microSD push-push) | Molex | C428492 | **missing**, see below | Official: <https://www.molex.com/content/dam/molex/molex-dot-com/products/automated/en-us/salesdrawingpdf/503/503398/5033981892_sd.pdf> |
| BT101 | CR2032-BS-6 (coin cell holder) | Lian Xin | C22363833 | [CR2032-BS-6_coin-cell-holder_datasheet.pdf](CR2032-BS-6_coin-cell-holder_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/77e002a0853f5a785aad9598d819c694.pdf?productCode=C22363833> |

## Shared (both halves)

| Refdes | Part | Maker | LCSC | File | Source |
| :--- | :--- | :--- | :--- | :--- | :--- |
| J1, J101 | TYPE-C-31-M-12 (USB-C receptacle) | Korean Hroparts | C165948 | [TYPE-C-31-M-12_USB-C-receptacle_datasheet.pdf](TYPE-C-31-M-12_USB-C-receptacle_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/9e56b777c022540fcce7c7f67825f55e.pdf?productCode=C165948> |
| SW_UP, SW_SEL, SW_DN, SW_BOOT, SW_RST, SW_MSC | TS-1187A-B-A-B (tactile switch) | XKB | C318884 | [TS-1187A-B-A-B_tactile-switch_datasheet.pdf](TS-1187A-B-A-B_tactile-switch_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/56c8799ae5193945a16a1ffbe378246a.pdf?productCode=C318884> |
| LED_V, LED_C, LED_D | KT-0603R (red 0603 LED) | KENTO | C2286 | [KT-0603R_red-LED_datasheet.pdf](KT-0603R_red-LED_datasheet.pdf) | LCSC: <https://datasheet.lcsc.com/datasheet/pdf/011ec3e8cb1e825f6961d29bc4db4c7a.pdf?productCode=C2286> |
| `ir_key_module` D1 | VSMB2943SLX01 (940 nm side-looking IR LED, for comparison) | Vishay | C511094 | not stored | Official: <https://www.vishay.com/docs/83479/vsmb2943slx01.pdf> |
| `ir_key_module` D1_TH | IR204C-A-L (3 mm 940 nm IR LED, for comparison) | Everlight | C98863 | not stored | LCSC part page: <https://www.lcsc.com/product-detail/C98863.html> |
| `ir_key_module` Q1_TH | PT204-6B (3 mm phototransistor, long lead = **emitter**) | Everlight | C5133 | not stored | Everlight PDF: <https://media.digikey.com/pdf/Data%20Sheets/Everlight%20PDFs/PT204-6B.pdf> |

## Missing (download by hand)

Both sites timed out from this machine on 2026-12-09 (`microcrystal.com` and `molex.com` did not answer at all). Open the official links in a browser and save them here under these names:

- `RV-3028-C7_RTC_datasheet.pdf` and `RV-3028-C7_RTC_application-manual.pdf` (the App Manual has the register map the firmware needs).
- `Molex-503398-1892_microSD-socket_drawing.pdf`.

## Notes

- **U9 and U103 are second-source parts, not TI / Diodes silicon.** LCSC C7598677 is UMW's SN74LVC1G125DRYR and C23380830 is TECH PUBLIC's AP2112K-3.3. Both datasheets are kept with the original for comparison. The UMW buffer's ordering table lists `SN74LVC1G125DRYR` in DFN6 1×1.5 mm, the same body size as TI's DRY package. Its DFN6 pinout has not yet been checked pin by pin against TI's DRY pinout and the board footprint; do that before bring-up, since U9 is the isolation moat buffer.
- Not stored here because they are large and change often: STM32L4 reference manual RM0394 and the nRF52840 Product Specification. Get them from st.com and docs.nordicsemi.com when doing firmware.
