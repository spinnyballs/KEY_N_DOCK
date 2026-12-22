#!/usr/bin/env bash
# Builds the simulated Key, phone and stranger for BabbleSim. README.md says
# what has to be installed. Usage: build.sh [key|phone|stranger ...]
#   KND_SIM_OUT   where to put everything (default: firmware/build-comms-sim)
set -euo pipefail
: "${ZEPHYR_BASE:?set ZEPHYR_BASE to the zephyr folder of nRF Connect SDK v3.4.3 (see README.md)}"
: "${BSIM_OUT_PATH:?set BSIM_OUT_PATH to the BabbleSim folder of the SDK, normally <sdk>/tools/bsim (see README.md)}"
export BSIM_COMPONENTS_PATH="${BSIM_COMPONENTS_PATH:-$BSIM_OUT_PATH/components}"
[ -x "$BSIM_OUT_PATH/bin/bs_2G4_phy_v1" ] || { echo "error: BabbleSim is not built: run 'make everything' in $BSIM_OUT_PATH" >&2; exit 2; }
for tool in cmake ninja; do
  command -v "$tool" >/dev/null || { echo "error: $tool is not on the PATH" >&2; exit 2; }
done

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out=$(realpath -m -- "${KND_SIM_OUT:-$here/../../build-comms-sim}")
mkdir -p "$out"
[ $# -gt 0 ] || set -- key phone stranger
for app in "$@"; do
  log="$out/$app.log"
  echo "building $app ..."
  if ! { cmake -GNinja -S "$here/$app" -B "$out/$app" -DBOARD=nrf52_bsim/native && ninja -C "$out/$app"; } >"$log" 2>&1; then
    grep -E -A3 'error|undefined reference|FAILED' "$log" | head -40 >&2 || true
    echo "error: $app did not build, see $log" >&2
    exit 1
  fi
done
echo "built in $out"
