#!/usr/bin/env bash
# Runs the simulated scenarios (README.md says what each one shows) and prints
# one line each. Build first: build.sh. Usage: run_all.sh [scenario ...]
#   KND_SIM_OUT    where build.sh put the programs (default: firmware/build-comms-sim)
#   KND_SIM_JOBS   scenarios at the same time (default: half the processors)
# Everything a scenario printed is in $KND_SIM_OUT/run/<scenario>/all.log.
set -uo pipefail
: "${BSIM_OUT_PATH:?set BSIM_OUT_PATH to the BabbleSim folder of the SDK, normally <sdk>/tools/bsim (see README.md)}"
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
export KND_SIM_OUT=$(realpath -m -- "${KND_SIM_OUT:-$here/../../build-comms-sim}")
jobs=${KND_SIM_JOBS:-$(( ($(nproc) + 1) / 2 ))}
all=(main replay cut wipe slow wrong silent idle forgot slots move reslot storm)

# sim <name> <power-up> <simulated seconds> <key test> <other device's test> ...
# One power-up of the Key and the devices around it. A test starting with p_ is
# the phone's, with s_ the stranger's. The flash contents stay for the next
# power-up of the same scenario. "<test>:<option>" hands an option to it.
sim() {
  local name=$1 n=$2 secs=$3 dir="$KND_SIM_OUT/run/$1" id="knd-$1-$2-$$" d=0 pids=() rc=0 t exe args
  shift 3
  local count=$#
  # BabbleSim finds its encryption and radio plug-ins relative to this folder;
  # without them it only warns and simulates no encryption.
  cd "$BSIM_OUT_PATH/bin" || return 2
  for t in "$@"; do
    case $t in k_*) exe=key ;; p_*) exe=phone ;; s_*) exe=stranger ;; esac
    args=()
    [ "$t" = "${t%%:*}" ] || args=(-argstest "${t#*:}")
    timeout "$limit" "$KND_SIM_OUT/$exe/zephyr/zephyr.exe" -s="$id" -d=$d -rs=$((77 * d + 1)) -RealEncryption=1 \
      -flash="$dir/flash-$d.bin" -testid="${t%%:*}" "${args[@]}" >"$dir/$n-$d.log" 2>&1 &
    pids+=($!)
    d=$((d + 1))
  done
  timeout "$limit" ./bs_2G4_phy_v1 -s="$id" -D=$count -sim_length=$((secs * 1000000)) >"$dir/$n-radio.log" 2>&1 &
  pids+=($!)
  for t in "${pids[@]}"; do wait "$t" || rc=1; done
  # One story in the order of time: drop BabbleSim's own prefix, sort by ours.
  { echo "--- power-up $n: $* ---"
    cat "$dir/$n"-[0-9].log | sed -E 's/^d_[0-9]+: @[0-9:.]+ +//' | sort -s -n -k1,1 | grep -v '^[[:space:]]*$'
  } >>"$dir/all.log"
  return $rc
}

scenario() {
  local name=$1 rc=0
  limit=${KND_SIM_TIMEOUT:-900} # real seconds, only against a hang
  rm -rf -- "$KND_SIM_OUT/run/${name:?}"
  mkdir -p "$KND_SIM_OUT/run/$name"
  case $name in
    main)   sim main 1 60 k_main p_main s_main && sim main 2 26 k_again p_again s_again ;;
    replay) sim replay 1 80 k_replay p_replay s_replay ;;
    cut)    sim cut 1 30 k_cut:cut=700 p_cut && sim cut 2 12 k_after p_after ;;
    wipe)   sim wipe 1 64 k_bonds p_bond0 p_bond1 p_bond2 p_bond3 && sim wipe 2 60 k_wipe && sim wipe 3 32 k_wiped p_wiped_old p_wiped_new ;;
    slow)   sim slow 1 620 k_slow p_slow ;;
    wrong)  sim wrong 1 90 k_wrong p_wrong ;;
    silent) sim silent 1 82 k_silent p_silent ;;
    idle)   sim idle 1 197 k_idle s_idle ;;
    forgot) sim forgot 1 57 k_forgot p_forgot ;;
    slots)  sim slots 1 97 k_slots p_slot0 p_slot1 ;;
    move)   sim move 1 67 k_move p_move ;;
    reslot) sim reslot 1 67 k_reslot p_reslot_old p_reslot_new ;;
    storm)  sim storm 1 185 k_storm p_storm0 p_storm1 ;;
    *) echo "unknown scenario: $name" >&2; return 2 ;;
  esac || rc=1
  local log="$KND_SIM_OUT/run/$name/all.log"
  if [ $rc -eq 0 ]; then echo "PASS  $name"; else echo "FAIL  $name   ($log)"; fi
  sed -n 's/^ *[0-9]* [A-Z0-9]* *\(RESULT .*\)/      \1/p' "$log"
  grep -h ' BAD:' "$log"
  return $rc
}

[ $# -gt 0 ] || set -- "${all[@]}"
for exe in key phone stranger; do
  [ -x "$KND_SIM_OUT/$exe/zephyr/zephyr.exe" ] || { echo "error: $exe is not built, run build.sh first" >&2; exit 2; }
done
export -f sim scenario
printf '%s\n' "$@" | xargs -P "$jobs" -I{} bash -c 'scenario "$1"' _ {}
rc=$?
[ $rc -eq 0 ] && echo "all passed" || echo "FAILED"
exit $rc
