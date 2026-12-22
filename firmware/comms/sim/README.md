# Bluetooth simulation of the Comms firmware

Runs the real `ble_hid.c`, `ble_policy.c` and `comms_core.c`, with the
firmware's own `prj.conf`, on a simulated nRF52840 (Zephyr's `nrf52_bsim`)
against simulated phones and a stranger, over a simulated radio (BabbleSim).
Nordic's Bluetooth controller library is the simulator build of the one in the
real chip.

| Folder | What it is |
|---|---|
| `key/` | The Key: the real files above; `src/main.c` plays the Vault and checks what came out |
| `phone/` | A phone or PC that pairs, reconnects by itself and changes its own address |
| `stranger/` | Someone who never paired: scans, tries to connect, records addresses and sends from them |
| `common/` | Helpers for all three |

## Run it

Needs Linux, nRF Connect SDK v3.4.3 with BabbleSim, and a 32-bit PC compiler:
the steps are in [docs/firmware_toolchain.md](../../../docs/firmware_toolchain.md),
"Comms image and Bluetooth simulation on Linux". Not part of the host tests
(`ctest`), because those must run without the SDK.

```bash
export ZEPHYR_BASE=<sdk>/zephyr BSIM_OUT_PATH=<sdk>/tools/bsim
firmware/comms/sim/build.sh                 # about 1.5 minutes
firmware/comms/sim/run_all.sh               # about 1.5 minutes on 4 cores
firmware/comms/sim/run_all.sh replay cut    # only these
```

Programs and logs go to `firmware/build-comms-sim` (not in git), or to
`KND_SIM_OUT`. What happened in a scenario is in `run/<scenario>/all.log` there,
in the order of time. `KND_SIM_JOBS` sets how many run at once. The exit code is
0 only if every check passed.

## What each scenario shows

| Scenario | What it shows |
|---|---|
| `main` | After pairing, the Key's advert has no content and answers no scan. A stranger can't connect. Keys sent before the host is back wait and then arrive once. All of it again after a power cut |
| `replay` | A stranger who recorded a phone's old address and sends from it does get a link, but reads no value and is cut after 3 s each time. Once he is gone, the real phone connects and gets its keys |
| `cut` | Power cut 0.7 s after the host asked for the keys: the next power-up still types |
| `wipe` | `WIPE_BONDS` with four bonds, and 200 more on a filling flash, take less than half of the 1000 ms the Vault waits. Afterwards every slot is empty and an old host doesn't recognise the Key |
| `slow` | A host that listens for 11 ms every 1.28 s: at least 90 % of the reconnects are inside the 8 s that keys wait |
| `wrong` | A wrong code ends the pairing window, and nothing is on the air until the next `PAIR`, which works with the right code |
| `silent` | The same when the code is never typed |
| `idle` | A stranger who connects during the pairing window and does nothing can't keep it open: it closes after 180 s |
| `forgot` | A host that deleted its key can't pair again outside the pairing window |
| `slots` | Two hosts in two slots: only the one that belongs to the chosen slot connects and gets keys |
| `move` | A host paired again in another slot moves there |
| `reslot` | A slot given to a new host: the old one no longer recognises the Key |
| `storm` | Slots switched at random while keys are sent: none reaches the wrong host |

## What it can't show

- How real phones and PCs behave. The simulated ones use the same Zephyr
  Bluetooth stack as the Key, so a mistake both sides share stays hidden.
- Computing time: the simulated processor takes none. Only the radio, the flash
  and waiting cost time, so real times are a little longer.
- USB, the flash write lock and the debug-port lock.

Those need the boards: docs/bringup_plan.md C3 and C7 to C16.
