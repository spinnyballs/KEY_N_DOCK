# 940 nm IR Link Calibration Plan (#7)

Status: **plan, not run yet** (written 2026-12-11; needs Rev A boards that passed stages 0–3 of [rev_a_bringup_plan.md](rev_a_bringup_plan.md)).

Goal: prove the Key ↔ Dock IR link works with margin in every realistic condition, pick the final threshold/load/LED resistor values for #12/#13, and decide whether IR message layout V0 ([protocols.md](protocols.md) §3.1a, decision D8) can stay as it is.

---

## 1. The circuit being tuned

Both ends are the same circuit (netlist §A3, §B2; checked against `hardware/dev_board/fab/key_n_dock_dev.net`):

| | Key half | Dock half |
| :--- | :--- | :--- |
| Emitter | `D1` `XYC-IR26C-LX4` (side-looking), anode via `R_KIR` 100 Ω to `IR_PWR`, switched by `Q2` `BSS138` from `PA2` (`USART2_TX`, `TXINV = 1`) | `D101` `VSMY2940GX01` (top view, ±10°), `R_DIR` 100 Ω to `DOCK_3V3`, `Q102` from `GPIO0` (UART0 TX, output inverted) |
| Detector | `Q1` `VEMT2023SLX01` collector = `KEY_IR_ANA` (`TP_KIRA`), `R_KLD` 2 kΩ to `IR_RX_PWR` | `Q101` `VEMT2020X01` collector = `DOCK_IR_ANA` (`TP_DIRA`), `R_DLD` 2 kΩ to `DOCK_3V3` |
| Comparator | `U14` `TLV3201`: `IN+` = `KEY_IR_ANA`, `IN−` = `KEY_IR_VREF` (`R_KTH1/2` 10k/10k ⇒ 1.65 V), out → `PA3` | `U105`: same, `R_DTH1/2`, out → `GPIO1` |
| Power gating | `IR_PWR` only with the magnet on `U13` (`Q4`); `IR_RX_PWR` only when `PB10` pulls `Q5` on | Always on (Dock power isn't limited) |

How it decides a bit: the collector sits at `V = Vcc − I_c × R_LD`. The comparator output goes LOW (a UART "0", IR on) when `V < VREF`, i.e. when the photocurrent `I_c > (Vcc − VREF) / R_LD = 1.65 V / 2 kΩ ≈ 0.83 mA`. The photocurrent is the sum of the **signal** (LED on) and **ambient** (sunlight, lamps). So:

- **Off margin:** ambient alone must stay well below 0.83 mA, or the line reads "0" with the LED off (break condition, garbage bytes).
- **On margin:** signal + the lowest ambient must stay well above 0.83 mA.
- **Speed:** the phototransistor's edges slow down as `R_LD` grows. Falling (LED on) edges are fast; rising (LED off) edges are slower, which stretches every "0" bit.

The three knobs: `R_LD` (gain and speed), the `R_TH1/R_TH2` ratio (where the threshold sits), and `R_IR` (LED current; ~20 mA now, `(3.28 − ~1.3 V) / 100 Ω`). Check each LED's datasheet pulse rating before going below ~47 Ω.

Known risk: `TLV3201` has only a very small built-in hysteresis, so slow edges plus noise can make the output chatter at each transition (extra short pulses). If that shows up, the bench fix is a ~1 MΩ resistor from `OUT` to `IN+` (adds hysteresis); if needed, add the footprint on #12/#13.

---

## 2. Equipment and fixtures

- Everything in [rev_a_bringup_plan.md](rev_a_bringup_plan.md) §1, especially the scope (10× probes, short ground springs on `TP_KIRA`/`TP_DIRA`) and the logic analyzer on `J_LA_K` 6–7 and `J_LA_D` 1–2.
- **Alignment jig** (3D-printed, decision I3, [`mechanical/printed/`](../mechanical/printed/README.md)): holds the snapped Key half upright with its bottom edge over the Dock half's optics, with
  - the 15.00 mm optical pitch lined up (`D1`/`Q1` at X = 42.5/57.5 mm above `Q101`/`D101`),
  - a gap setting of 0 / 1 / 2 / 3 / 5 / 8 mm (spacer shims),
  - lateral offset ±0.5 / ±1 / ±2 mm and tilt 0 / 5 / 10°,
  - a slot for lens coupons in the light path, and a matte-black divider rib between TX and RX like the final cradle,
  - two N52 Ø5 × 2 mm magnets placed like the Dock cradle so `U13` trips.
- **Lens coupons** (decision I2): 21.7 × 12.2 mm (or two 10.1 mm halves with an air gap at the divider rib) to fit the jig's bridge; clear SLA, 1.0 and 1.2 mm, and smoked with 2–3 dye levels (inside-dyed, never carbon black, AGENTS.md §4). Make two of each so the path can have both the Key window and the Dock window.
- Light sources: dark box (cardboard box lined black), office ceiling light (LED, note its flicker), incandescent or halogen desk lamp (strong 940 nm), a window with direct sun, a phone flashlight. A lux meter or phone app to note visible light (it doesn't measure 940 nm, so the TP readings are what count).
- A TV remote (940 nm, 38 kHz bursts) and a phone camera that shows IR: quick checks that a receiver or LED works before the jig is ready.
- 0603 resistor kit for `R_KLD`/`R_DLD`/`R_KTH*`/`R_DTH*`/`R_KIR`/`R_DIR` swaps.

---

## 3. Before snapping the board

All on the unsnapped board (the two halves can't see each other while flat, so these test each end alone):

1. **Hall interlock** (#7 item 1, invariant 5): no magnet ⇒ `IR_PWR` < 10 mV, `HALL_DOCK_N` high. Bring a magnet to `U13` from both faces and both poles; note the trip distance and release distance for each. Then `PB10` low ⇒ `IR_RX_PWR` ≈ `IR_PWR`; `PB10` released (open-drain, Hi-Z) ⇒ `IR_RX_PWR` < 10 mV. Also check nothing trips from a phone, a laptop lid magnet or a magnetic bag clasp at a few cm (note the distances; a false trip only powers IR, but it costs battery).
2. **Emitters:** `ir tx pattern` on each side; the phone camera sees the LED blink. Scope the `R_KIR`/`R_DIR` voltage to measure LED current (`V / 100 Ω`), and check `VAULT_3V3` droop during Key TX at 0.90 V AAA input.
3. **Detectors:** point the TV remote at `Q1` and `Q101`; `TP_KIRA`/`TP_DIRA` show the 38 kHz bursts and the comparator output toggles. Record dark and room-light DC levels on each.
4. Only then **snap board A** along Y = 54 mm (decision I1). Board B stays whole until board A passes §5.

---

## 4. Calibration firmware (`ir_cal` mode)

Lives in `key_bringup` and `dock_bringup` ([rev_a_bringup_plan.md](rev_a_bringup_plan.md) §6). The Dock does the logging because it has USB.

| Command | What it does |
| :--- | :--- |
| `ir tx square <baud>` | Continuous 0x55 (alternating bits): clean square wave for the scope. |
| `ir tx prbs <baud> <seconds>` | Sends PRBS-9 bytes in real IR frames (`0xD0 0xC5`, CRC-32, 64 B payload) so the frame parser is exercised too. |
| `ir rx stats <baud>` | Counts bytes, framing errors, frame CRC failures, and compares PRBS payloads bit by bit. Dock prints one CSV line per second over USB: `time_s, baud, frames_ok, frames_bad, bit_errors, framing_errors, junk_bytes_idle`. The Key shows totals on the OLED and RTT. |
| `ir idle watch` | With nobody sending, counts bytes the UART receives anyway (false triggers from ambient light). |
| `ir echo <baud>` | Sends frames with the local receiver on, counts bytes received from its own transmitter (reflections through the lens/cradle). |
| `ir rtt` | Dock sends a 64 B chunk, Key ACKs as fast as the real Restore receiver can (including staging into flash); Dock logs the time from end of chunk to end of ACK, min/median/max over 1,000 rounds. |
| `ir image` | Runs the real Backup (Key → Dock, 63,712 B, 996 chunks) and Restore (Dock → Key) with the real code and V0 layout, and reports time and retries. |

**As built (2026-12-12):** all of the above except `ir image` are in `key_bringup` / `dock_bringup`. `ir rtt` runs on the Dock while the Key runs `ir ack <baud> <s>`. For `ir image`, use the product images (Backup and Restore from the menus; on the Dock, the `knd_dock_fw_dev` image) and tune their timing live with `IR <name> <value>` on the Dock USB console / Key RTT console (`knd/ir_tuning.hpp`). The per-second CSV also has a `lost` column (test frames that never arrived). Step-by-step commands: [day_one_checklist.md](day_one_checklist.md) B6.

Baud rates to try: **9600** (the spec), 19200, 38400, 57600, 115200. Higher rates are only to measure margin: a link that still works at 38400 has a lot of margin at 9600.

---

## 5. Procedure (board A snapped, in the jig)

Run each direction: **Key → Dock** (Backup, Check-In request) and **Dock → Key** (Restore, Check-In response). Fill one row of the results table (§7) per combination.

### 5.1 Analog levels at the nominal position (gap 2 mm, aligned, no lens)

On `TP_KIRA` / `TP_DIRA`, with `ir tx square 9600` from the other side:

| Reading | Name |
| :--- | :--- |
| LED off, dark box | `V_dark` |
| LED off, each ambient source | `V_amb` (lowest value seen) |
| LED on, dark | `V_on_dark` |
| LED on, worst ambient | `V_on_amb` |
| Fall time 90→10 % and rise time 10→90 % | `t_f`, `t_r` |
| Comparator output: width of a single "0" bit vs 104.2 µs | pulse-width distortion % |

Convert to currents: `I = (Vcc − V) / R_LD`. Pass at the nominal position:
- **Off margin:** `V_amb − VREF ≥ 0.4 V` in every ambient condition, LED off.
- **On margin:** `VREF − V_on ≥ 0.4 V` in every condition, LED on (or the collector saturates near 0 V).
- **Pulse-width distortion ≤ 15 %** of a bit at 9600 baud, and no chatter (no extra edges) on the comparator output.

### 5.2 Error-rate sweeps

For each condition below, run `ir tx prbs 9600 120` and log `ir rx stats`. **Pass: 0 frame CRC failures and 0 bit errors in 2 minutes** (≈ 1.1 Mbit). Do the matrix one variable at a time from the nominal setup, then the worst combinations together:

| Variable | Values |
| :--- | :--- |
| Gap | 0, 1, 2, 3, 5, 8 mm |
| Lateral offset | 0, ±0.5, ±1, ±2 mm |
| Tilt | 0, 5, 10° |
| Ambient | dark, office LED light, incandescent/halogen at 30 cm, direct sun through a window, phone flashlight aimed into the gap |
| Windows in the path | none, 1 clear, 2 clear, 1 smoked (each dye level), 2 smoked |
| Key supply | AAA at 0.90, 1.20, 1.50 V (via the bench PSU) |
| Baud | 9600, then the higher rates at the nominal position and the worst-case position |

Record the **edges of the working region**: the largest gap, offset and tilt that still pass, for each lens. The cradle design (#14) should sit well inside them.

### 5.3 Idle false triggers (Dock receiver is always on)

`ir idle watch` for 10 minutes in each ambient condition, Key absent and Key docked but quiet. Record junk bytes per minute. The Dock parser must cope with them (sync bytes + CRC-32 already reject garbage), but a high rate means `R_DLD`/threshold needs changing. Pass: **< 1 junk byte per minute** in office light; any rate is acceptable in direct sun if it stops when the Key is docked (the Key shades the receiver).

### 5.4 Own-echo check

`ir echo 9600` on each side, docked, with and without lenses. Half-duplex is assumed: if the receiver sees its own transmission, the firmware must ignore received bytes while it is sending and for a short guard time after (record how long the echo lasts after the last stop bit). Black solder mask and the divider rib should keep it low; record whether any bytes come back at all.

### 5.5 Restore round-trip timing

`ir rtt` at the nominal position: the Dock retries a chunk after `kRetryMs = 150 ms` without an ACK (`firmware/dock/include/knd/dock/restore.hpp`). At 9600 baud a 64 B chunk frame (76 B) takes **79 ms** and an ACK frame (12 B) takes **12.5 ms**, so ~58 ms are left for the Key to stage the chunk (including a 2 KB page erase every 32 chunks) and turn around. Pass: the **worst** round trip measured is ≤ 100 ms (≥ 1.5× margin to 150 ms). If not, raise `kRetryMs` (it is a firmware constant, not part of the frame layout).

### 5.6 Full image transfers

`ir image` 3× each way at the nominal position with 2 smoked windows and office light, and 1× at the worst passing corner from 5.2. Expected time per Backup loop ≈ 79 s (996 × 76 B + HELLO); Restore ≈ 100 s with ACKs. Pass: Backup saved and verified (`SAVED NNN-NNN` matches), Restore commits, Check-In OK, retries ≤ 1 % of chunks.

### 5.7 Tuning loop

If any pass limit fails at the nominal position, change one part at a time and repeat 5.1–5.3:

| Symptom | First change | Why |
| :--- | :--- | :--- |
| Off margin too small (ambient pulls the line below `VREF`) | Lower `R_LD` (2 kΩ → 1 kΩ) or move `VREF` down (`R_TH2` smaller) | Needs more photocurrent to trip, so ambient matters less; also speeds up edges |
| On margin too small (weak signal, e.g. 2 smoked windows) | Lower `R_IR` (100 → 68 Ω, check LED rating) or raise `R_LD` / move `VREF` up | More light or more gain |
| Pulse stretching > 15 %, or chatter | Lower `R_LD`; add ~1 MΩ `OUT`→`IN+` hysteresis | Faster edges; hysteresis stops chatter |
| Echo bytes | Firmware guard time first; then cradle rib/baffle | Cheaper than a hardware change |

Then repeat on board B (snapped) with the chosen values to confirm part-to-part spread.

---

## 6. How results feed the IR message layout and later boards

Layout V0 is frozen (D8) and changes only if calibration shows a need. Decision rules:

| Result | Change |
| :--- | :--- |
| All of §5 passes at 9600 | **Keep V0 as it is.** Write "confirmed by #7" next to §3.1a in protocols.md. |
| Frame errors > 1 % at a realistic cradle position, even after tuning | Smaller chunks (64 → 32 B payload) so each lost frame costs less; this changes `total_chunks` (1,991) and transfer time. Needs a protocols.md + `protocols.hpp` + both firmwares change. |
| Restore worst round trip > 100 ms | Raise `kRetryMs` (Dock firmware only; not a layout change). |
| Echo seen | Firmware guard time after TX in both receivers (not a layout change); note it in protocols.md §3. |
| The Key's receiver needs time after `PB10` switches it on before it reads correctly | Add a minimum wait before the Dock's first frame (HELLO repeat already covers Restore; Check-In response needs a check). |
| Large margin at 38400+ | Still keep 9600: invariant 4 names `9600 8N1`, and Roshan said backup speed doesn't matter. Only revisit if Roshan asks. |

Hardware results go to **#12/#13** (final Key/Dock boards): final `R_KLD`, `R_DLD`, `R_KTH1/2`, `R_DTH1/2`, `R_KIR`, `R_DIR` values, whether a hysteresis footprint is needed, the usable gap/offset/tilt window for the cradle design (#14), and the lens dye level that passes. Record them in `docs/ir_calibration_results.md` (create it from the template in §7 when the first measurement is taken) and add one line to the Decisions Log in [agent_handoff.md](agent_handoff.md). That closes gap 6 of the 2026-12-09 IR handoff entry.

---

## 7. Results template (copy into `docs/ir_calibration_results.md`)

Board, direction, part values (`R_LD`, `R_TH1/R_TH2`, `R_IR`) on every row.

| Board | Dir | Gap mm | Offset mm | Tilt ° | Windows | Ambient | AAA V | Baud | `V_dark` | `V_amb` | `V_on` | `t_f` / `t_r` µs | PW dist % | Frames ok / bad | Bit err | Pass |
| :--- | :--- | ---: | ---: | ---: | :--- | :--- | ---: | ---: | ---: | ---: | ---: | :--- | ---: | :--- | ---: | :--- |
| A | K→D | 2 | 0 | 0 | none | dark | 1.20 | 9600 | | | | | | | | |

Summary table: Hall trip/release distances, LED current each side, idle junk bytes/min per ambient, echo yes/no + duration, Restore RTT min/median/max, full image times, chosen resistor values.

---

## 8. Decisions for Roshan

**Decided by Roshan, 2026-12-12:** I1, I4 and I5 as recommended. I2: yes, clear and smoked SLA coupons from JLC3DP with the PCB order (STLs in [`mechanical/printed/stl/lens_coupons_sla/`](../mechanical/printed/stl/lens_coupons_sla/)). I3: yes, printed locally in black PETG; design, STLs and how to set gap/offset/tilt in [`mechanical/printed/README.md`](../mechanical/printed/README.md).

| # | Question | Recommendation |
| :--- | :--- | :--- |
| I1 | Snap board A for IR tests and keep board B whole until A passes? (Snapping can't be undone.) | Yes. |
| I2 | Order SLA lens coupons (clear + 2–3 smoke dye levels, 1.0/1.2 mm) from JLC3DP with the PCB order, so they arrive together? | Yes; small cost, and #7 can't finish without them. |
| I3 | Print the alignment jig (adjustable gap, offset, tilt, lens slot, magnet pockets)? Locally or JLC3DP? | Yes; I can draft it in the repo once you say where it'll be printed. |
| I4 | Nominal Key-to-Dock gap in the final cradle: not specified anywhere yet. | Test 0–8 mm and pick the cradle gap (#14) from the middle of the passing window. |
| I5 | Bit rate stays at 9600 even if the link has margin for more? | Yes (invariant 4 and your "speed doesn't matter"); higher rates are measured only as margin. |
