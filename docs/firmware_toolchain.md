# Firmware toolchain, builds and flashing (Windows laptop)

Set up on 2026-12-11 for Phase B of [key_firmware_plan.md](key_firmware_plan.md): the three images build for their chips and are ready to flash when the Rev A boards arrive. Nothing here has run on silicon yet; the bring-up order and pass/fail tests are in [rev_a_bringup_plan.md](rev_a_bringup_plan.md).

## 1. What is installed where

| Tool | Version | Location | Used for |
| :--- | :--- | :--- | :--- |
| WinLibs GCC (host), CMake, Ninja | GCC 16.2, from `winget BrechtSanders.WinLibs.POSIX.UCRT` | `%LOCALAPPDATA%\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT_*\mingw64\bin` | Host unit tests, CMake/Ninja for every build |
| Arm GNU Toolchain `arm-none-eabi` | 15.2.Rel1 (SHA-256 checked against Arm's `.sha256asc`) | `%USERPROFILE%\embedded\arm-gnu-toolchain` | STM32L431 Vault, RP2040 Dock |
| Raspberry Pi Pico SDK (+ TinyUSB submodule) | 2.3.1 | `%USERPROFILE%\embedded\pico-sdk` | RP2040 Dock |
| picotool, pioasm (prebuilt, `raspberrypi/pico-sdk-tools`) | 2.3.1 | `%USERPROFILE%\embedded\picotool`, `...\pico-tools` | UF2 output, loading the Dock over USB |
| OpenOCD (Raspberry Pi build) | 0.12.0+dev | `%USERPROFILE%\embedded\openocd-rpi` | SWD flashing/debug of all three chips (ST-Link, CMSIS-DAP / Pi Debug Probe, J-Link) |
| nrfutil (+ `sdk-manager`, `device`) | 9.0.0 | `winget NordicSemiconductor.nrfutil` | Installs and runs the nRF Connect SDK |
| nRF Connect SDK + toolchain bundle (west, Zephyr SDK, CMake, Python) | v3.4.3 | `C:\ncs` (Nordic's default) | nRF52840 Comms |

Not installed: STM32CubeProgrammer / CubeIDE (needs an ST account; OpenOCD covers flashing), SEGGER J-Link software (only needed with a J-Link probe), nRF Connect for Desktop / VS Code extension (optional GUI).

To put everything on `PATH` in a PowerShell window:

```powershell
. .\firmware\tools\knd_env.ps1
```

## 2. Builds

| Image | Command (from the repo root, after `knd_env.ps1`) | Output |
| :--- | :--- | :--- |
| Host tests | `cmake -S firmware -B firmware/build-host -G Ninja` then `cmake --build firmware/build-host` and `ctest --test-dir firmware/build-host` | 18 test programs |
| Key / Vault (STM32L431) | `cmake -S firmware -B firmware/build-vault -G Ninja -DCMAKE_TOOLCHAIN_FILE=firmware/cmake/arm-none-eabi-stm32l431.cmake -DCMAKE_BUILD_TYPE=MinSizeRel` then `cmake --build firmware/build-vault` | `build-vault/vault/knd_vault_fw.elf` / `.hex` / `.bin` |
| Dock (RP2040) | `cmake -S firmware/dock/target/rp2040 -B firmware/build-dock -G Ninja -Dpicotool_DIR=$env:USERPROFILE/embedded/picotool/picotool -Dpioasm_DIR=$env:USERPROFILE/embedded/pico-tools/pioasm` then `cmake --build firmware/build-dock` | `build-dock/knd_dock_fw.uf2` / `.elf` |
| Comms (nRF52840) | in an NCS shell (`nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 --shell`): `west build --no-sysbuild -b knd_comms_reva firmware/comms/zephyr -d firmware/build-comms` (no MCUboot, so no sysbuild; sysbuild also can't see the app's own board folder) | `build-comms/zephyr/zephyr.hex` (176 KB of 1 MB flash, 37 KB of 256 KB RAM) |

Vault build options: `-DKND_RTT=OFF` drops the RTT console (default ON for bring-up). `-DKND_INSECURE_DEV_BINDER=ON` replaces the ATECC608B with a software key derived from the STM32 unique ID, **for dev board A only** (its ATECC608B is never locked, bring-up §4.4); it gives no protection against offline PIN guessing and prints a CMake warning.

Sizes on 2026-12-11: Vault 62.0 KB of the 120 KB firmware area (pages 0..59), 22.4 KB of 64 KB RAM; Dock 130 KB (data area starts at `0x3EC000`).

## 3. Flashing (when the boards arrive)

Probe choice is still open (bring-up decision R3). Replace `cmsis-dap.cfg` with `stlink.cfg` for an ST-Link or `jlink.cfg` for a J-Link.

**Key / Vault** on `J_SWD_V`:

```powershell
openocd -f interface/cmsis-dap.cfg -f target/stm32l4x.cfg -c "reset_config srst_only srst_nogate connect_assert_srst" -c "program firmware/build-vault/vault/knd_vault_fw.elf verify reset exit"
```

RTT console (bring-up V2): start OpenOCD without `exit`, then in its telnet port (4444): `rtt setup 0x20000000 0x10000 "SEGGER RTT"`, `rtt start`, `rtt server start 9090 0`, and connect a terminal to `localhost:9090`. Never set RDP Level 2 on a dev board.

**Dock**: hold `SW_BOOT` while plugging `J101`, then copy `knd_dock_fw.uf2` to the `RPI-RP2` drive, or `picotool load -x firmware/build-dock/knd_dock_fw.uf2`. The USB CDC console shows a banner with the flash JEDEC ID (expect `EF 40 16`). Set the clock with a `TIME <unix_s>` line.

**Comms** on `J_SWD_C` (needs `COMMS_EN = 1` from the Vault, or 3.3 V into `JP_COMMS`, bring-up §4.5):

```powershell
openocd -f interface/cmsis-dap.cfg -f target/nordic/nrf52.cfg -c "program firmware/build-comms/zephyr/zephyr.hex verify reset exit"
```

A new nRF52840 may have `APPROTECT` on; `nrfutil device recover` (J-Link) or OpenOCD `nrf52_recover` erases it once (bring-up C3).
