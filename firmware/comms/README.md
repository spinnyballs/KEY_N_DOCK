# Comms firmware (nRF52840, MDBT50Q-1MV2)

The untrusted radio side of the Key. It only ever receives (1-way UART from
the Vault, docs/protocols.md §2) and types keystrokes over BLE HID or USB HID.

| Part | Where | Builds on |
|---|---|---|
| Portable core: UART ring (512 B), frame parser (CRC-16, resync), command dispatcher, keystroke queue | `include/knd_comms/comms_core.h`, `src/comms_core.c` | PC (host tests) and Zephyr |
| Bluetooth rules: who may connect, who may pair, when a link is cut | `include/knd_comms/ble_policy.h`, `src/ble_policy.c` | PC (host tests) and Zephyr |
| Host tests: Vault `CommsLink` encoder into the parser, bad frames, ring overflow, queue expiry, refused modes, Bluetooth rules, fuzz | `tests/` | PC |
| Zephyr app: UART ISR, BLE HID (4 host slots, each with a Bluetooth identity of its own, LESC only), USB HID, LED, flash and debug-port locks (`lockdown.c`), devicetree overlay | `zephyr/` | nRF Connect SDK v3.4.3 (builds; not run on hardware yet) |
| Simulation: the real Bluetooth code against simulated phones and a stranger | `sim/` ([README](sim/README.md)) | Linux with the same SDK and BabbleSim |

## Rules the core enforces

- `TYPE_HID` is typed only when the chosen output is ready: USB HID configured
  by the host, or a BLE link at `BT_SECURITY_L4` (LESC, passkey). Keys that
  arrive first (the Vault sends right after `MODE_BLE`, before the host has
  reconnected) wait in RAM for at most `KND_COMMS_HOLD_MS` (8 s), then are
  wiped untyped. A `MODE_*` change to another output or slot, `PAIR` and
  `WIPE_BONDS` also wipe the queue.
- With no output chosen yet, `TYPE_HID` is refused. The same after a mode that
  could not start (a slot with no bond, a radio that failed) and after a failed
  pairing: keys are wiped and the LED blinks fast.
- Keystroke bytes are zeroed when used: the ring slot when parsed, the frame
  buffer after dispatch, the queue entry after the HID report.
- No logging (`CONFIG_LOG=n`, `CONFIG_PRINTK=n`), no reply path; errors only
  show on the LED.
- Every length and value is checked (`MODE_BLE` slot 0..3, `PAIR` digits only,
  `TYPE_HID` length = 1 + 2·count, `WIPE_BONDS` magic `0xDEADBEEF`).

## Who can see and reach the Key over Bluetooth

| | Normal use (`MODE_BLE`) | PAIR HOST (`PAIR`) |
|---|---|---|
| On the air | An advert with no name, no service and no "discoverable" flag, from an address that changes | Name, keyboard icon, HID service, discoverable |
| Who can connect | Only the host bonded to that slot; the radio ignores everyone else (one exception below) | Anyone |
| What can be read | Nothing before the link is LESC L4, not even the name | Name, maker and device type; the keyboard part only at L4 |
| Pairing | Refused | One attempt, with the 6-digit code on the Key's OLED |
| Ends | A link that is not LESC L4 in 3 s is cut. A dropped host can come back | After success, after one failure, or after 180 s |

- The Key knows a phone that changes its own address by the key the phone gave
  it when pairing (resolving list), so those still reconnect.
- One host sits in one slot. Pairing it again in another slot moves it there.
- `PAIR` and `WIPE_BONDS` give the slot a new Bluetooth identity, so a host that
  was paired before no longer recognises the Key and can't follow it. Its old
  `KEY_N_DOCK` entry is dead; remove it from that host's Bluetooth list, or it
  has two with the same name after pairing again.
- Not covered: someone who recorded any address a bonded host has used since it
  was paired can send from that address and connect, for up to 3 s at a time and
  as often as they like. Changing addresses don't help here, because the radio
  only checks that an address was made with the host's key, not when. They get
  no keys, can't pair, and can read no value: they only see the list of
  services, which is that of a plain Bluetooth keyboard (someone who has studied
  a Key could still recognise it). But they can keep the real host out while
  they are near. If a slot won't connect, use USB or go elsewhere.
- Not covered: a deleted bond is never used again, but its bytes stay in the
  chip's flash until the storage reuses that page. Reading them needs the debug
  port, which the release image closes, or an attack on the chip itself.

## Locks

- **Program flash:** made read-only at every power-up, before Bluetooth or USB
  start; only the settings (last 32 KB) stay writable. If that fails, neither
  starts and the LED blinks fast. What it does and doesn't stop is at the top
  of `zephyr/src/lockdown.c`.
- **Stack canaries**, and RAM that can't run code.
- **Debug port:** closed by the release image only. `knd_flash.ps1 comms
  recover` opens it again and erases the chip. Newer chips also close it by
  themselves at every power-up unless told not to; `knd_flash.ps1` does that
  when it flashes a development image (docs/firmware_toolchain.md §3).

## Build and test (host)

```bash
cmake -S firmware -B build -G Ninja -DKND_SANITIZE=ON   # ASan/UBSan with gcc
ninja -C build && ctest --test-dir build
```

## Zephyr build

In an NCS shell (`nrfutil sdk-manager toolchain launch --ncs-version v3.4.3 --shell`;
for Linux see docs/firmware_toolchain.md):

```bash
west build --no-sysbuild -b knd_comms_reva firmware/comms/zephyr -d firmware/build-comms
```

| Image | Add after `--` | For |
|---|---|---|
| app | nothing | development; leaves the debug port open |
| bring-up | `-DEXTRA_CONF_FILE=bringup.conf` | RTT counters; add `-DCONFIG_KND_FLASH_TEST=y` for the flash lock test |
| release | `-DEXTRA_CONF_FILE=release.conf` | Keys that hold real passwords; the first boot closes the debug port |

- Board `knd_comms_reva` lives in `zephyr/boards/knd/` (pins from
  pin_connections_netlist.md A4): UART0 RX only on P0.08, LED `COMMS_LED_N` on
  P0.13 active low, internal RC as the 32 kHz clock (the module has no
  crystal), DC/DC on.
- BLE pairing: `CONFIG_BT_APP_PASSKEY`. `PAIR` stores the Vault's passkey and
  the stack asks for it through `app_passkey` (IO capability Display Only, so
  the host types it). It is handed out once; with no passkey the stack picks a
  random one nobody sees, so pairing fails safely. The host has 30 s to answer
  (a Bluetooth limit), so have the code screen open before you type.
- USB: Zephyr's new device stack (`USB_DEVICE_STACK_NEXT`) with a boot
  keyboard HID interface (`knd_hid` in `app.overlay`). VID/PID are Zephyr's
  **test** IDs `0x2FE3:0x0100`; a real pair is needed before shipping.

Check at bring-up (docs/bringup_plan.md C7 to C16): the HID report
characteristic index used for notify (`hids.attrs[5]`), that hosts accept
SC-only passkey pairing, that they reconnect to a hidden advert, how long that
takes (the 8 s hold must cover it), that the link is encrypted well inside the
3 s limit, and that they keep showing the name `KEY_N_DOCK`.
