# One-command flashing for the KEY_N_DOCK dev boards. Uses the images that
# knd_build.ps1 put in firmware/out/ (run that first, or pass -Build).
#
#   knd_flash.ps1 key   bringup            # Key STM32 over SWD (J_SWD_V)
#   knd_flash.ps1 key   bringup-atecclock  # bring-up E4 only: the image that can lock the ATECC608B
#                                          # (atecc setup / sparetest). Build it with knd_build.ps1 -AteccLock.
#                                          # A lock is PERMANENT. Flash bringup or app again afterwards.
#   knd_flash.ps1 key   app                # product Vault image (ATECC608B binder)
#   knd_flash.ps1 key   app-dev            # board A only: software binder (unlocked ATECC)
#   knd_flash.ps1 key   app-release        # real Keys: release image (security D3)
#   knd_flash.ps1 key   lock -IUnderstandPermanent
#                                          # real Keys, after app-release: RDP 2 + boot from flash.
#                                          # PERMANENT: no SWD and no reflashing ever again.
#   knd_flash.ps1 comms bringup            # nRF52840 over SWD (J_SWD_C); Comms must be powered
#   knd_flash.ps1 comms app
#   knd_flash.ps1 comms app-release        # real Keys: closes the debug port at its first boot
#   knd_flash.ps1 dock  bringup            # RP2040 over USB (BOOTSEL), Rev A
#   knd_flash.ps1 dock  app -Dock pico     # modular carrier: stock Pico
#   knd_flash.ps1 dock  app-dev            # bench / IR calibration Dock image (IR commands on)
#   knd_flash.ps1 comms recover            # nRF52840: reopen a closed debug port (erases the chip)
#
# Options: -Probe cmsis-dap|stlink|jlink (default cmsis-dap: Raspberry Pi
# Debug Probe / DAPLink, decision R3), -Dock reva|pico, -Build (build first),
# -Rtt (after flashing, open the RTT console: Key and Comms only).

param(
  [Parameter(Mandatory = $true, Position = 0)][ValidateSet('key', 'comms', 'dock')][string]$Board,
  [Parameter(Position = 1)][ValidateSet('bringup', 'bringup-atecclock', 'app', 'app-dev', 'app-release', 'lock', 'recover')][string]$Image = 'bringup',
  [switch]$IUnderstandPermanent,
  [ValidateSet('cmsis-dap', 'stlink', 'jlink')][string]$Probe = 'cmsis-dap',
  [ValidateSet('reva', 'pico')][string]$Dock = 'reva',
  [switch]$Build,
  [switch]$Rtt
)
$ErrorActionPreference = 'Stop'
$fw = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'knd_env.ps1') | Out-Null
$out = Join-Path $fw 'out'

if ($Build) {
  & (Join-Path $PSScriptRoot 'knd_build.ps1') -Only $Board -SkipTests -AteccLock:($Image -eq 'bringup-atecclock')
  if ($LASTEXITCODE -ne 0) { throw 'build failed' }
}

# Were the images built from the commit that is checked out? An old image can
# hold an old plan for the ATECC608B. Never more than a warning, and no proof:
# building one board rewrites BUILD_INFO.txt for all of them.
if ($Image -notin @('lock', 'recover')) {
  try {
    $line = Get-Content (Join-Path $out 'BUILD_INFO.txt') | Where-Object { $_ -like 'commit: *' } | Select-Object -First 1
    $built = (("$line" -replace '^commit:\s*', '') -split ' ')[0]
    $head = "$(git -C (Split-Path -Parent $fw) rev-parse HEAD)".Trim()
    if (-not $built -or -not $head) {
      Write-Warning 'Can not tell which commit the images in firmware/out were built from.'
    } elseif (-not $head.StartsWith($built)) {
      Write-Warning "The images in firmware/out are from commit $built, but $($head.Substring(0, 7)) is checked out. To be up to date: knd_build.ps1 first."
    }
  } catch {
    Write-Warning "Can not tell which commit the images in firmware/out were built from: $($_.Exception.Message)"
  }
}

function Need([string]$path) {
  if (-not (Test-Path $path)) { throw "missing $path : run firmware\tools\knd_build.ps1 first (or add -Build)" }
  return ($path -replace '\\', '/')
}
$iface = "interface/$Probe.cfg"
# SWD at 1 MHz is plenty and tolerant of long probe wires.
$speed = @('-c', 'adapter speed 1000')
if ($Probe -eq 'cmsis-dap' -or $Probe -eq 'jlink') { $speed = @('-c', 'transport select swd') + $speed }
# nRF52840s from build code F on (revision 3) close the debug port again at every
# power-up, unless UICR.APPROTECT (0x10001208) holds 0x5A and the program opens
# the port too, which our development images do. An erased chip has 0xFF there.
# - Only on those chips: older ones want 0xFF, and Nordic does not say what 0x5A
#   does to them. 0x10000130/134 is how Nordic's own code tells them apart
#   (nrfx, nrf52_configuration_249).
# - Only while it is still 0xFF: a word may be written twice between two erases,
#   and the release image needs the second time for its lock.
$keepPortOpen = 'if {[mrw 0x10000130] == 8 && [mrw 0x10000134] >= 5 && [mrw 0x10001208] == 0xffffffff} ' +
                '{echo {Keeping the debug port open}; flash fillw 0x10001208 0xffffff5a 1}'

switch ($Board) {
  'key' {
    if ($Image -eq 'lock') {
      # Security D3: RDP Level 2 + nSWBOOT0 = 0 + nBOOT0 = 1 (FLASH_OPTR offset
      # 0x20, value 0x080000CC, mask 0x0C0000FF: knd/vault/release_check.hpp).
      # This cannot be undone: SWD is gone and the chip can never be reflashed.
      if (-not $IUnderstandPermanent) {
        throw 'key lock is PERMANENT (RDP 2). Flash app-release first, check it works, then add -IUnderstandPermanent.'
      }
      $answer = Read-Host 'Type LOCK to set RDP Level 2 on this Key forever'
      if ($answer -ne 'LOCK') { throw 'Not locked.' }
      & openocd -f $iface @speed -f target/stm32l4x.cfg -c 'init' -c 'reset halt' `
        -c 'stm32l4x option_write 0 0x20 0x080000CC 0x0C0000FF' -c 'stm32l4x option_load 0' -c 'exit'
      Write-Host 'Locked. SWD no longer answers (expected). Power-cycle the Key: it must NOT show "NOT LOCKED".' -ForegroundColor Yellow
      break
    }
    $file = switch ($Image) {
      'bringup' { Need "$out/key/knd_key_bringup.elf" }
      'bringup-atecclock' {
        Write-Warning 'This image can lock the ATECC608B FOR GOOD. Spare chip first (bringup_plan.md 4.4, E4).'
        $answer = Read-Host 'Type ATECCLOCK to flash the image that can lock the ATECC608B forever'
        if ($answer -ne 'ATECCLOCK') { throw 'Not flashed.' }
        Need "$out/key/knd_key_bringup_atecclock.elf"
      }
      'app' { Need "$out/key/knd_vault_fw.elf" }
      'app-dev' {
        Write-Warning 'DEV BINDER image: board A only, never a real vault (no offline PIN-guessing protection).'
        Need "$out/key/knd_vault_fw_devbinder.elf"
      }
      'app-release' {
        Write-Host 'Release image: shows NOT LOCKED until "knd_flash.ps1 key lock" sets RDP 2.' -ForegroundColor Yellow
        Need "$out/key/knd_vault_fw_release.elf"
      }
      default { throw 'key: use bringup, bringup-atecclock, app, app-dev, app-release or lock' }
    }
    Write-Host "Flashing Key (STM32L431) with $file via $Probe ..." -ForegroundColor Cyan
    # connect-under-reset: works even if the running firmware sleeps in STOP2.
    & openocd -f $iface @speed -f target/stm32l4x.cfg -c 'reset_config srst_only srst_nogate connect_assert_srst' `
      -c "program `"$file`" verify reset exit"
    if ($LASTEXITCODE -ne 0) {
      Write-Host 'Retrying without NRST (probe reset wire not connected?) ...' -ForegroundColor Yellow
      & openocd -f $iface @speed -f target/stm32l4x.cfg -c "program `"$file`" verify reset exit"
    }
  }
  'comms' {
    if ($Image -eq 'recover') {
      Write-Warning 'APPROTECT recovery erases the whole nRF52840 (bring-up C3).'
      & openocd -f $iface @speed -f target/nordic/nrf52.cfg -c 'init' -c 'nrf52_recover' -c 'exit'
      # Nothing written here on purpose: an empty chip has no program to open the
      # port, so on a newer one no setting would keep it open.
      Write-Host 'Flash an image now, before the Comms power is cut: a newer chip closes the port again while it is empty.' -ForegroundColor Yellow
    } else {
      $file = switch ($Image) {
        'bringup' { Need "$out/comms/knd_comms_bringup.hex" }
        'app' { Need "$out/comms/knd_comms_fw.hex" }
        'app-release' {
          Write-Host 'Release image: its first boot closes the debug port. "knd_flash.ps1 comms recover" reopens it and erases the chip.' -ForegroundColor Yellow
          Need "$out/comms/knd_comms_fw_release.hex"
        }
        default { throw 'comms: use bringup, app, app-release or recover' }
      }
      Write-Host "Flashing Comms (nRF52840) with $file via $Probe ..." -ForegroundColor Cyan
      Write-Host 'Comms must be powered: Key bring-up "comms on", or 3.3 V into JP_COMMS (bring-up 4.5).'
      if ($Image -eq 'app-release') {
        & openocd -f $iface @speed -f target/nordic/nrf52.cfg -c "program `"$file`" verify reset exit"
      } else {
        & openocd -f $iface @speed -f target/nordic/nrf52.cfg -c "program `"$file`" verify" -c $keepPortOpen -c 'reset run' -c 'shutdown'
      }
      if ($LASTEXITCODE -ne 0) { Write-Host 'If it says the chip is protected: knd_flash.ps1 comms recover' -ForegroundColor Yellow }
    }
  }
  'dock' {
    $name = switch ($Image) {
      'bringup' { 'knd_dock_bringup.uf2' }
      'app'     { 'knd_dock_fw.uf2' }
      'app-dev' { 'knd_dock_fw_dev.uf2' }
      default   { throw 'dock: use bringup, app or app-dev' }
    }
    $file = Need "$out/dock-$Dock/$name"
    Write-Host "Flashing Dock ($Dock) with $file over USB ..." -ForegroundColor Cyan
    # The bring-up and app-dev images can be rebooted into BOOTSEL by picotool (-f).
    # The production app image cannot (USB reset is off, security_report.md F5),
    # nor can a blank or crashed chip: hold SW_BOOT (Rev A) / BOOTSEL (Pico) while plugging USB.
    & picotool load -f -x $file
    if ($LASTEXITCODE -ne 0) {
      Write-Host 'Hold SW_BOOT (Rev A) or BOOTSEL (Pico) while plugging USB in, then run this again.' -ForegroundColor Yellow
      Write-Host "Or copy $file to the RPI-RP2 drive."
    }
  }
}
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Write-Host 'Done.' -ForegroundColor Green

if ($Rtt) {
  if ($Board -eq 'dock') { Write-Host 'The Dock console is USB serial: open its COM port at any baud (e.g. PuTTY).' }
  else { & (Join-Path $PSScriptRoot 'knd_rtt.ps1') -Board $Board -Probe $Probe }
}
