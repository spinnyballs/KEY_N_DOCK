# Comms firmware (nRF52840, MDBT50Q-1MV2)

The untrusted radio side of the Key. It only ever receives (1-way UART from
the Vault, docs/protocols.md §2) and types keystrokes over BLE HID or USB HID.

| Part | Where | Builds on |
|---|---|---|
| Portable core: UART ring (512 B), frame parser (CRC-16, resync), command dispatcher, keystroke queue | `include/knd_comms/comms_core.h`, `src/comms_core.c` | PC (host tests) and Zephyr |
| Host tests: Vault `CommsLink` encoder into the parser, bad frames, ring overflow, queue expiry, fuzz | `tests/test_comms_core.cpp` | PC |
| Zephyr app: UART ISR, BLE HID (4 host slots = 4 identities, LESC only), USB HID, LED, devicetree overlay | `zephyr/` | nRF Connect SDK (Phase B, **not compiled yet**) |

## Rules the core enforces

- `TYPE_HID` is typed only when the chosen output is ready: USB HID configured
  by the host, or a BLE link at `BT_SECURITY_L4` (LESC, passkey). Keys that
  arrive first (the Vault sends right after `MODE_BLE`, before the host has
  reconnected) wait in RAM for at most `KND_COMMS_HOLD_MS` (8 s), then are
  wiped untyped. A `MODE_*` change to another output or slot, `PAIR` and
  `WIPE_BONDS` also wipe the queue.
- With no output chosen yet, `TYPE_HID` is refused.
- Keystroke bytes are zeroed when used: the ring slot when parsed, the frame
  buffer after dispatch, the queue entry after the HID report.
- No logging (`CONFIG_LOG=n`, `CONFIG_PRINTK=n`), no reply path; errors only
  show on the LED.
- Every length and value is checked (`MODE_BLE` slot 0..3, `PAIR` digits only,
  `TYPE_HID` length = 1 + 2·count, `WIPE_BONDS` magic `0xDEADBEEF`).

## Build and test (host)

```bash
cmake -S firmware -B build -G Ninja -DKND_SANITIZE=ON   # ASan/UBSan with gcc
ninja -C build && ctest --test-dir build
```

## Zephyr (Phase B)

```bash
west build -b <comms board> firmware/comms/zephyr
```

Needs a board definition for the MDBT50Q on Rev A (or start from
`nrf52840dk/nrf52840` plus `zephyr/app.overlay`). Things to check at
bring-up: the HID report characteristic index used for notify, that hosts
accept SC-only pairing with a fixed passkey, the `HID_0` device binding name,
and the reconnect time to a bonded host (the 8 s hold must cover it).
