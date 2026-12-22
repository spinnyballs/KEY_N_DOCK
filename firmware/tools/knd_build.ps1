# Builds every KEY_N_DOCK firmware image and copies them into firmware/out/,
# so flashing on day one needs no build step.
#
#   powershell -ExecutionPolicy Bypass -File firmware\tools\knd_build.ps1            # everything
#   ... knd_build.ps1 -Only key,dock                                                   # a subset
#   ... knd_build.ps1 -SkipTests                                                       # no host tests
#   ... knd_build.ps1 -Only key -AteccLock                                             # also the image below
#
# Parts: tests (host unit tests), key (Vault app + key_bringup), dock (Rev A
# and Pico builds, app + bring-up), comms (app + bring-up + release; needs the
# nRF Connect SDK v3.4.3 toolchain, see docs/firmware_toolchain.md).
# Output (firmware/out/):
#   key/knd_vault_fw.hex  key/knd_vault_fw_release.hex  key/knd_vault_fw_devbinder.hex  key/knd_key_bringup.hex
#   key/knd_key_bringup_atecclock.hex  (only with -AteccLock: bring-up image that can lock an ATECC608B FOR GOOD, E4)
#   dock-reva/knd_dock_fw.uf2  dock-reva/knd_dock_fw_dev.uf2  dock-reva/knd_dock_bringup.uf2
#   dock-pico/knd_dock_fw.uf2  dock-pico/knd_dock_fw_dev.uf2  dock-pico/knd_dock_bringup.uf2
#   (knd_dock_fw = production: no USB reset to BOOTSEL, no IR commands;
#    knd_dock_fw_dev = bench / IR calibration only)
#   comms/knd_comms_fw.hex  comms/knd_comms_fw_release.hex  comms/knd_comms_bringup.hex
#   BUILD_INFO.txt (git commit, date, sizes)

param(
  [string[]]$Only = @('tests', 'key', 'dock', 'comms'),
  [switch]$SkipTests,
  [switch]$AteccLock,
  [string]$NcsVersion = 'v3.4.3',
  [string]$NcsWorkspace = ''
)
if (-not $NcsWorkspace) { $NcsWorkspace = "C:\ncs\$NcsVersion" }
$ErrorActionPreference = 'Stop'
$fw = Split-Path -Parent $PSScriptRoot          # firmware/
$repo = Split-Path -Parent $fw
. (Join-Path $PSScriptRoot 'knd_env.ps1') | Out-Null
$out = Join-Path $fw 'out'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$results = [ordered]@{}
if ($Only.Count -eq 1 -and $Only[0] -like '*,*') { $Only = $Only[0] -split ',' }

function Step($name, [scriptblock]$body) {
  Write-Host "`n=== $name ===" -ForegroundColor Cyan
  try {
    & $body
    if ($LASTEXITCODE -and $LASTEXITCODE -ne 0) { throw "exit code $LASTEXITCODE" }
    $results[$name] = 'OK'
  } catch {
    $results[$name] = "FAILED: $_"
    Write-Host "FAILED: $name ($_)" -ForegroundColor Red
  }
}
function Run([string]$exe, [string[]]$argv) {
  & $exe @argv
  if ($LASTEXITCODE -ne 0) { throw "$exe exited with $LASTEXITCODE" }
}
function Copy-Out([string]$src, [string]$sub, [string]$name) {
  $d = Join-Path $out $sub
  New-Item -ItemType Directory -Force -Path $d | Out-Null
  Copy-Item -Force $src (Join-Path $d $name)
}

if (($Only -contains 'tests') -and -not $SkipTests) {
  Step 'host tests' {
    Run cmake @('-S', $fw, '-B', "$fw/build-host", '-G', 'Ninja')
    Run cmake @('--build', "$fw/build-host")
    Run ctest @('--test-dir', "$fw/build-host", '--output-on-failure')
  }
}

if ($Only -contains 'key') {
  $tc = "$fw/cmake/arm-none-eabi-stm32l431.cmake"
  Step 'key: app + bring-up' {
    Run cmake @('-S', $fw, '-B', "$fw/build-vault", '-G', 'Ninja', "-DCMAKE_TOOLCHAIN_FILE=$tc", '-DCMAKE_BUILD_TYPE=MinSizeRel', '-DKND_INSECURE_DEV_BINDER=OFF', '-DKND_ATECC_LOCK=OFF')
    Run cmake @('--build', "$fw/build-vault")
    Copy-Out "$fw/build-vault/vault/knd_vault_fw.hex" 'key' 'knd_vault_fw.hex'
    Copy-Out "$fw/build-vault/vault/knd_vault_fw.elf" 'key' 'knd_vault_fw.elf'
    Copy-Out "$fw/build-vault/vault/knd_key_bringup.hex" 'key' 'knd_key_bringup.hex'
    Copy-Out "$fw/build-vault/vault/knd_key_bringup.elf" 'key' 'knd_key_bringup.elf'
  }
  # Security D3: the image for a Key that holds real passwords. No RTT, no dev
  # binder; it shows NOT LOCKED and never opens a vault unless the chip is at
  # RDP 2 with the BOOT0 pin ignored (knd_flash.ps1 key lock).
  Step 'key: release app (real Keys)' {
    Run cmake @('-S', $fw, '-B', "$fw/build-vault-release", '-G', 'Ninja', "-DCMAKE_TOOLCHAIN_FILE=$tc", '-DCMAKE_BUILD_TYPE=MinSizeRel',
                '-DKND_RELEASE=ON', '-DKND_RTT=OFF', '-DKND_INSECURE_DEV_BINDER=OFF')
    Run cmake @('--build', "$fw/build-vault-release", '--target', 'knd_vault_fw')
    Copy-Out "$fw/build-vault-release/vault/knd_vault_fw.hex" 'key' 'knd_vault_fw_release.hex'
    Copy-Out "$fw/build-vault-release/vault/knd_vault_fw.elf" 'key' 'knd_vault_fw_release.elf'
  }
  # Board A only: its ATECC608B is never locked (bring-up §4.4), so the app
  # needs the software stand-in. Never ship this image.
  Step 'key: app with dev binder (board A only)' {
    Run cmake @('-S', $fw, '-B', "$fw/build-vault-dev", '-G', 'Ninja', "-DCMAKE_TOOLCHAIN_FILE=$tc", '-DCMAKE_BUILD_TYPE=MinSizeRel', '-DKND_INSECURE_DEV_BINDER=ON')
    Run cmake @('--build', "$fw/build-vault-dev", '--target', 'knd_vault_fw')
    Copy-Out "$fw/build-vault-dev/vault/knd_vault_fw.hex" 'key' 'knd_vault_fw_devbinder.hex'
    Copy-Out "$fw/build-vault-dev/vault/knd_vault_fw.elf" 'key' 'knd_vault_fw_devbinder.elf'
  }
  # Bring-up E4 (bringup_plan.md 4.4): the only image that can lock an ATECC608B, which is
  # PERMANENT. Built on request only, and an old one does not stay in out/.
  Remove-Item -Force -ErrorAction SilentlyContinue "$out/key/knd_key_bringup_atecclock.hex", "$out/key/knd_key_bringup_atecclock.elf"
  if ($AteccLock) {
    Step 'key: bring-up that can lock the ATECC608B' {
      Run cmake @('-S', $fw, '-B', "$fw/build-vault-atecclock", '-G', 'Ninja', "-DCMAKE_TOOLCHAIN_FILE=$tc", '-DCMAKE_BUILD_TYPE=MinSizeRel', '-DKND_ATECC_LOCK=ON')
      Run cmake @('--build', "$fw/build-vault-atecclock", '--target', 'knd_key_bringup')
      Copy-Out "$fw/build-vault-atecclock/vault/knd_key_bringup.hex" 'key' 'knd_key_bringup_atecclock.hex'
      Copy-Out "$fw/build-vault-atecclock/vault/knd_key_bringup.elf" 'key' 'knd_key_bringup_atecclock.elf'
    }
  }
}

if ($Only -contains 'dock') {
  foreach ($b in @('reva', 'pico')) {
    Step "dock ($b): app + bring-up" {
      $bd = "$fw/build-dock-$b"
      Run cmake @('-S', "$fw/dock/target/rp2040", '-B', $bd, '-G', 'Ninja', "-DKND_DOCK_BOARD=$b",
                  "-Dpicotool_DIR=$env:USERPROFILE/embedded/picotool/picotool", "-Dpioasm_DIR=$env:USERPROFILE/embedded/pico-tools/pioasm")
      Run cmake @('--build', $bd)
      Copy-Out "$bd/knd_dock_fw.uf2" "dock-$b" 'knd_dock_fw.uf2'
      Copy-Out "$bd/knd_dock_fw_dev.uf2" "dock-$b" 'knd_dock_fw_dev.uf2'
      Copy-Out "$bd/knd_dock_bringup.uf2" "dock-$b" 'knd_dock_bringup.uf2'
    }
  }
}

if ($Only -contains 'comms') {
  $app = "$fw/comms/zephyr"
  # The release image is for a Key that holds real passwords: its first boot
  # closes the nRF52840's debug port. The other two leave it as it is.
  foreach ($v in @(@{ name = 'app'; dir = 'build-comms'; extra = @(); file = 'knd_comms_fw.hex' },
                   @{ name = 'release app (real Keys)'; dir = 'build-comms-release'; extra = @('--', '-DEXTRA_CONF_FILE=release.conf'); file = 'knd_comms_fw_release.hex' },
                   @{ name = 'bring-up'; dir = 'build-comms-bringup'; extra = @('--', '-DEXTRA_CONF_FILE=bringup.conf'); file = 'knd_comms_bringup.hex' })) {
    Step "comms: $($v.name)" {
      # west only finds its workspace (and the build command) from inside it.
      $argv = @('sdk-manager', 'toolchain', 'launch', '--ncs-version', $NcsVersion, '--chdir', $NcsWorkspace, '--', 'west', 'build', '--no-sysbuild', '-p', 'auto',
                '-b', 'knd_comms_reva', $app, '-d', "$fw/$($v.dir)") + $v.extra
      Run nrfutil $argv
      Copy-Out "$fw/$($v.dir)/zephyr/zephyr.hex" 'comms' $v.file
    }
  }
}

# Build record next to the images.
$commit = (git -C $repo rev-parse --short HEAD) 2>$null
$dirty = if ((git -C $repo status --porcelain) 2>$null) { ' (uncommitted changes)' } else { '' }
$info = @("KEY_N_DOCK firmware build", "date: $(Get-Date -Format s)", "commit: $commit$dirty", '')
foreach ($k in $results.Keys) { $info += "{0,-40} {1}" -f $k, $results[$k] }
$info += ''
Get-ChildItem -Recurse -File $out -Include *.hex, *.uf2 | ForEach-Object {
  $info += "{0,-45} {1,8} B  {2}" -f $_.FullName.Substring($out.Length + 1), $_.Length, (Get-FileHash $_.FullName -Algorithm SHA256).Hash.Substring(0, 16)
}
$info | Set-Content (Join-Path $out 'BUILD_INFO.txt')
Write-Host ''
$info | ForEach-Object { Write-Host $_ }
if ($results.Values | Where-Object { $_ -ne 'OK' }) { exit 1 }
