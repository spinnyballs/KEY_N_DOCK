# Puts the KEY_N_DOCK embedded toolchains on PATH for this PowerShell session.
#   . .\firmware\tools\knd_env.ps1        (note the leading dot)
# Install locations are listed in docs/firmware_toolchain.md. Override any of
# them with the matching environment variable before dot-sourcing.

$emb = if ($env:KND_EMBEDDED) { $env:KND_EMBEDDED } else { Join-Path $env:USERPROFILE 'embedded' }
$winlibs = Get-ChildItem (Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages') -Directory -Filter 'BrechtSanders.WinLibs*' -ErrorAction SilentlyContinue |
  Select-Object -First 1

$paths = @(
  (Join-Path $emb 'arm-gnu-toolchain\bin'),   # arm-none-eabi-gcc 15.2 (STM32 + RP2040)
  (Join-Path $emb 'picotool\picotool'),       # picotool 2.3.1
  (Join-Path $emb 'pico-tools\pioasm'),       # pioasm 2.3.1
  (Join-Path $emb 'openocd-rpi')              # OpenOCD (Raspberry Pi build: ST-Link, CMSIS-DAP, J-Link)
)
if ($winlibs) { $paths += (Join-Path $winlibs.FullName 'mingw64\bin') }  # host gcc/cmake/ninja

foreach ($p in $paths) {
  if ((Test-Path $p) -and -not (($env:Path -split ';') -contains $p)) { $env:Path = "$p;$env:Path" }
}
if (-not $env:PICO_SDK_PATH) { $env:PICO_SDK_PATH = Join-Path $emb 'pico-sdk' }
$env:ARM_GCC_ROOT = Join-Path $emb 'arm-gnu-toolchain'

Write-Host "KEY_N_DOCK toolchains on PATH. PICO_SDK_PATH=$env:PICO_SDK_PATH"
Write-Host "Zephyr/nRF: run 'nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 --shell' for a west shell."
