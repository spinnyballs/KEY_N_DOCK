# Firmware toolchain, builds and flashing (Windows laptop)

Set up on 2026-12-11 for Phase B of [key_firmware_plan.md](key_firmware_plan.md): the three images build for their chips and are ready to flash when the dev boards arrive (since 2026-12-15 only the modular set, #17, is ordered: carrier + U1/U2 breakouts + a stock Pico, so the Dock always uses the `pico` build). Nothing here has run on silicon yet; the bring-up order and pass/fail tests are in [bringup_plan.md](bringup_plan.md).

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
| Host tests | `cmake -S firmware -B firmware/build-host -G Ninja` then `cmake --build firmware/build-host` and `ctest --test-dir firmware/build-host` | 37 test programs |
| Key / Vault (STM32L431) | `cmake -S firmware -B firmware/build-vault -G Ninja -DCMAKE_TOOLCHAIN_FILE=firmware/cmake/arm-none-eabi-stm32l431.cmake -DCMAKE_BUILD_TYPE=MinSizeRel` then `cmake --build firmware/build-vault` | `build-vault/vault/knd_vault_fw.elf` / `.hex` / `.bin` |
| Dock (RP2040) | `cmake -S firmware/dock/target/rp2040 -B firmware/build-dock -G Ninja -Dpicotool_DIR=$env:USERPROFILE/embedded/picotool/picotool -Dpioasm_DIR=$env:USERPROFILE/embedded/pico-tools/pioasm` then `cmake --build firmware/build-dock` | `build-dock/knd_dock_fw.uf2` / `.elf` |
| Comms (nRF52840) | in an NCS shell (`nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 --shell`): `west build --no-sysbuild -b knd_comms_reva firmware/comms/zephyr -d firmware/build-comms` (no MCUboot, so no sysbuild; sysbuild also can't see the app's own board folder) | `build-comms/zephyr/zephyr.hex` (185 KB of the 992 KB program area, 40 KB of 256 KB RAM). Real Keys: add `-- -DEXTRA_CONF_FILE=release.conf` and use `-d firmware/build-comms-release` |

Vault build options: `-DKND_RTT=OFF` drops the RTT console (default ON for bring-up). `-DKND_INSECURE_DEV_BINDER=ON` replaces the ATECC608B with a software key derived from the STM32 unique ID, **for dev board A only** (its ATECC608B is never locked, bring-up §4.4); it gives no protection against offline PIN guessing and prints a CMake warning. `-DKND_ATECC_LOCK=ON` puts the commands that lock an ATECC608B into the bring-up image, **for bring-up E4 only**: a lock is permanent.

Flash use of the Key images on 2026-12-22, `MinSizeRel`, GCC 13.2, of the 122,880 B in pages 0..59:

| Image | Flash | RAM (of 65,536 B) |
| :--- | ---: | ---: |
| Key app | 90,168 B | 24,168 B |
| Key release app | 88,032 B | 22,940 B |
| Key bring-up | 42,132 B | 2,532 B |
| Key bring-up that can lock an ATECC608B | 70,396 B | 2,532 B |

Dock on 2026-12-11: 130 KB (data area starts at `0x3EC000`).

### One command for everything (2026-12-12)

`powershell -ExecutionPolicy Bypass -File firmware\tools\knd_build.ps1` runs the host tests and builds every image below, then copies the flashable files into `firmware\out\` with a `BUILD_INFO.txt` (commit, sizes, hashes). `-Only key,dock` builds a subset, `-SkipTests` skips the host tests, and `-AteccLock` also builds the image that can lock an ATECC608B.

| Image | Output in `firmware/out/` | What it is |
| :--- | :--- | :--- |
| Key app | `key/knd_vault_fw.hex` / `.elf` | Product Vault image (ATECC608B binder) |
| Key release app | `key/knd_vault_fw_release.*` | For Keys that hold real passwords (`KND_RELEASE`): no RTT, no dev binder, `NOT LOCKED` on a chip that is not at RDP 2 |
| Key app, dev binder | `key/knd_vault_fw_devbinder.*` | Board A only (`KND_INSECURE_DEV_BINDER`) |
| Key bring-up | `key/knd_key_bringup.*` | RTT shell + boot self-test ([day_one_checklist.md](day_one_checklist.md) B3). Can't lock an ATECC608B |
| Key bring-up, ATECC608B lock | `key/knd_key_bringup_atecclock.*` | Only with `-AteccLock`. The one image that can lock an ATECC608B, **for good** ([bringup_plan.md](bringup_plan.md) §4.4, E4) |
| Dock app / bring-up, Rev A | `dock-reva/knd_dock_fw.uf2` (production: no USB reset, no `IR` commands), `dock-reva/knd_dock_fw_dev.uf2` (bench / IR calibration), `dock-reva/knd_dock_bringup.uf2` | `KND_DOCK_BOARD=reva` (default) |
| Dock app / bring-up, modular | `dock-pico/...` | `KND_DOCK_BOARD=pico`: stock Raspberry Pi Pico, 2 MB flash, data area `0x1EC000`, `LED_D` on GP17 |
| Comms app / bring-up | `comms/knd_comms_fw.hex`, `comms/knd_comms_bringup.hex` | Bring-up = `-DEXTRA_CONF_FILE=bringup.conf` (RTT counters). Neither closes the debug port; `knd_flash.ps1` also tells newer chips to leave it open (§3) |
| Comms release | `comms/knd_comms_fw_release.hex` | For Keys that hold real passwords (`release.conf`, `KND_RELEASE`): the first boot closes the SWD port. The build stops if printk, RTT, logging or a bring-up option is on |

Flashing is `firmware\tools\knd_flash.ps1 <key|comms|dock> <bringup|bringup-atecclock|app|app-dev|app-release|lock|recover> [-Probe cmsis-dap|stlink|jlink] [-Dock reva|pico] [-Build] [-Rtt]` (`bringup-atecclock` and `lock` are for the Key only and ask first, because both are permanent steps), and the RTT console is `firmware\tools\knd_rtt.ps1 <key|comms>`. The raw OpenOCD commands below are what these scripts run.

The cloud container can also build the Key and Dock images: `apt-get install gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib`, plus a Pico SDK clone from GitHub (GCC 13 there, 15.2 on the laptop). The Comms image needs the nRF Connect SDK, next.

### Comms image and Bluetooth simulation on Linux

Tried on Ubuntu 24.04 (2026-12-22). About 1.5 GB for the SDK with only the modules the Comms image and the simulation use, plus the compiler.

```bash
apt-get install git curl wget xz-utils cmake ninja-build device-tree-compiler gperf python3-venv   # as root, like /opt below

# Compiler: Zephyr SDK 1.0.1, minimal bundle + Arm toolchain
cd /opt
curl -LO https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v1.0.1/zephyr-sdk-1.0.1_linux-x86_64_minimal.tar.xz
tar xf zephyr-sdk-1.0.1_linux-x86_64_minimal.tar.xz
./zephyr-sdk-1.0.1/setup.sh -t arm-zephyr-eabi

# nRF Connect SDK v3.4.3
mkdir ~/ncs && cd ~/ncs
python3 -m venv .venv && . .venv/bin/activate && pip install west
git clone --depth 1 -b v3.4.3 https://github.com/nrfconnect/sdk-nrf nrf
west init -l nrf
west config manifest.project-filter -- '-.*,+zephyr,+nrfxlib,+hal_nordic,+cmsis,+cmsis_6,+mbedtls,+oberon-psa-crypto,+tf-psa-crypto,+segger,+picolibc,+zcbor,+bsim,+babblesim_.*,+nrf_hw_models'
west config manifest.group-filter -- +babblesim
west update --narrow -o=--depth=1
pip install -r zephyr/scripts/requirements-base.txt

# In every new shell
. ~/ncs/.venv/bin/activate
export ZEPHYR_BASE=~/ncs/zephyr ZEPHYR_TOOLCHAIN_VARIANT=zephyr ZEPHYR_SDK_INSTALL_DIR=/opt/zephyr-sdk-1.0.1

# Build, from the SDK folder (<repo> = this repo, <build> = any folder outside firmware/comms)
cd ~/ncs && west build --no-sysbuild -b knd_comms_reva <repo>/firmware/comms/zephyr -d <build>
```

`setup.sh -h` is not help: it installs the host tools, which this build does not need. `-?` is help.

The simulation runs the real Bluetooth code of the Comms image against simulated phones on the PC. It needs a 32-bit PC compiler and BabbleSim, which the `west update` above has already fetched:

```bash
apt-get install gcc-multilib libc6-dev-i386 libfftw3-dev
make -C ~/ncs/tools/bsim everything
export BSIM_OUT_PATH=~/ncs/tools/bsim          # in every new shell
<repo>/firmware/comms/sim/build.sh && <repo>/firmware/comms/sim/run_all.sh
```

What it shows is in [firmware/comms/sim/README.md](../firmware/comms/sim/README.md).

## 3. Flashing (when the boards arrive)

Probe choice is still open (bring-up decision R3). Replace `cmsis-dap.cfg` with `stlink.cfg` for an ST-Link or `jlink.cfg` for a J-Link.

**Key / Vault** on `J_SWD_V` (modular set: the U1 breakout's `J3`):

```powershell
openocd -f interface/cmsis-dap.cfg -f target/stm32l4x.cfg -c "reset_config srst_only srst_nogate connect_assert_srst" -c "program firmware/build-vault/vault/knd_vault_fw.elf verify reset exit"
```

RTT console (bring-up V2): start OpenOCD without `exit`, then in its telnet port (4444): `rtt setup 0x20000000 0x10000 "SEGGER RTT"`, `rtt start`, `rtt server start 9090 0`, and connect a terminal to `localhost:9090`. Never set RDP Level 2 on a dev board.

**Dock**: hold `SW_BOOT` while plugging `J101` (modular set: the Pico's BOOTSEL while plugging its USB), then copy `knd_dock_fw.uf2` to the `RPI-RP2` drive, or `picotool load -x firmware/build-dock/knd_dock_fw.uf2`. The USB CDC console shows a banner with the flash JEDEC ID (expect `EF 40 16` on Rev A, `EF 40 15` on the Pico). Set the clock with a `TIME <unix_s>` line.

**Comms** on `J_SWD_C` (modular set: the U2 breakout's `J4`; needs `COMMS_EN = 1` from the Vault, or 3.3 V into `JP_COMMS`, bring-up §4.5):

```powershell
openocd -f interface/cmsis-dap.cfg -f target/nordic/nrf52.cfg -c "program firmware/build-comms/zephyr/zephyr.hex verify" -c "if {[mrw 0x10000130] == 8 && [mrw 0x10000134] >= 5 && [mrw 0x10001208] == 0xffffffff} {flash fillw 0x10001208 0xffffff5a 1}" -c "reset run" -c "shutdown"
```

The second command keeps the debug port open. Newer nRF52840s (build code F on, revision 3) close it at every power-up unless `UICR.APPROTECT` (`0x10001208`) holds `0x5A` **and** the program opens it too, which the development images do. An erased chip holds `0xFF` there, so without this each power cycle would lock the debugger out until the next full erase. Older chips are left alone: they want `0xFF`. `knd_flash.ps1` does the same for `comms bringup` and `comms app`, never for `app-release`.

A new nRF52840 may already have the port closed. `knd_flash.ps1 comms recover` (OpenOCD `nrf52_recover`; with a J-Link also `nrfutil device recover`) erases the chip and opens it (bring-up C3). Flash an image right after, before the Comms power is cut: an empty newer chip has no program to open the port, so it is closed again at the next power-up, whatever the register holds.

**Release image** (`knd_flash.ps1 comms app-release`): its first boot writes `0x00` to `UICR.APPROTECT` and resets, and from then on SWD is closed. That works from an erased chip (`0xFF`) and from one that had a development image (`0x5A`), since flash bits can always go from 1 to 0. The lock is not permanent, unlike the Key's RDP 2: `knd_flash.ps1 comms recover` opens the port again, but it erases the program, the settings and the Bluetooth bonds first. So nobody can read or change a chip in place, but someone with a probe can still erase it and load other firmware.
