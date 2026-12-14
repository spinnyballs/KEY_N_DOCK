# 940 nm IR Link Calibration Plan (#7)

Status: **plan, not run yet.** Written 2026-12-11 for the Rev A board, retargeted 2026-12-15 to the modular set (#17), the only dev board being ordered. Needs a modular set that passed stages 0–3 of [bringup_plan.md](bringup_plan.md), plus the cabled IR modules in §1a (planned, not designed yet).

Goal: prove the Key ↔ Dock IR link works with margin in every realistic condition, pick the final threshold/load/LED resistor values for #12/#13, and decide whether IR message layout V0 ([protocols.md](protocols.md) §3.1a, decision D8) can stay as it is.

What changed with the modular set: the carrier's Key half can't be brought closer than about 9.5 mm to the Dock optics (its U1 breakout lands on the Pico, see [mechanical/printed/README.md](../mechanical/printed/README.md) "Known limits"), and Rev A, which could go down to 0.5 mm, is not ordered. So the link is measured on small **cabled IR modules** (§1a) that hold the same optical parts. They give the circuit values (resistors, LED current, threshold, lens dye level). The spacing on the real boards (lowest gap, reflections off the boards and mask, the cradle window) is confirmed later on the final Key and Dock boards (#12/#13) and the cradle (#14); see [bringup_plan.md](bringup_plan.md#deferred-to-the-final-boards).

---

## 1. The circuit being tuned

Both ends are the same circuit (netlist §A3, §B2; the carrier was generated from the Rev A netlist and keeps these designators):

| | Key half | Dock half |
| :--- | :--- | :--- |
| Emitter | `D1` `XYC-IR26C-LX4` (side-looking), anode via `R_KIR` 100 Ω to `IR_PWR`, switched by `Q2` `BSS138` from `PA2` (`USART2_TX`, `TXINV = 1`) | `D101` `VSMY2940GX01` (top view, ±10°), `R_DIR` 100 Ω to `DOCK_3V3`, `Q102` from GP0 (UART0 TX, output inverted) |
| Detector | `Q1` `VEMT2023SLX01` collector = `KEY_IR_ANA` (`TP_KIRA`), `R_KLD` 2 kΩ to `IR_RX_PWR` | `Q101` `VEMT2020X01` collector = `DOCK_IR_ANA` (`TP_DIRA`), `R_DLD` 2 kΩ to `DOCK_3V3` |
| Comparator | `U14` `TLV3201`: `IN+` = `KEY_IR_ANA`, `IN−` = `KEY_IR_VREF` (`R_KTH1/2` 10k/10k ⇒ 1.65 V), out → `PA3` | `U105`: same, `R_DTH1/2`, out → GP1 |
| Power gating | `IR_PWR` only with the magnet on `U13` (`Q4`); `IR_RX_PWR` only when `PB10` pulls `Q5` on | Always on (Dock power isn't limited). On the modular set `DOCK_3V3` comes from the Pico's switching regulator. |
| Scope ground | `TP_KGND_IR` next to `TP_KIRA` | `TP_DGND_IR` next to `TP_DIRA` |

How it decides a bit: the collector sits at `V = Vcc − I_c × R_LD`. The comparator output goes LOW (a UART "0", IR on) when `V < VREF`, i.e. when the photocurrent `I_c > (Vcc − VREF) / R_LD = 1.65 V / 2 kΩ ≈ 0.83 mA`. The photocurrent is the sum of the **signal** (LED on) and **ambient** (sunlight, lamps). So:

- **Off margin:** ambient alone must stay well below 0.83 mA, or the line reads "0" with the LED off (break condition, garbage bytes).
- **On margin:** signal + the lowest ambient must stay well above 0.83 mA.
- **Speed:** the phototransistor's edges slow down as `R_LD` grows. Falling (LED on) edges are fast; rising (LED off) edges are slower, which stretches every "0" bit.

The three knobs: `R_LD` (gain and speed), the `R_TH1/R_TH2` ratio (where the threshold sits), and `R_IR` (LED current; ~20 mA now, `(3.28 − ~1.3 V) / 100 Ω`). Check each LED's datasheet pulse rating before going below ~47 Ω.

Known risk: `TLV3201` has only a very small built-in hysteresis, so slow edges plus noise can make the output chatter at each transition (extra short pulses). If that shows up, the bench fix is a ~1 MΩ resistor from `OUT` to `IN+` (adds hysteresis); if needed, add the footprint on #12/#13.

---

## 1a. Cabled IR modules (planned, not designed yet)

**Plan (2026-12-15):** move the optics off the carrier onto small modules on short cables, so the Key and Dock optics can face each other at any gap without the carrier halves getting in the way. They still need to be drawn in JLC EDA on Roshan's PC (UwU), so details may change; update this section when they exist.

- **Per side, two modules:** an LED module and a receiver module, each on its own **10–20 cm cable**, with GND twisted with each signal. Four modules per set: Key LED, Key receiver, Dock LED, Dock receiver.
- **What stays on the carrier:** the LED driver transistor and its resistor (`Q2` + `R_KIR`, `Q102` + `R_DIR`), so the knobs in §1 are still swapped on the carrier.
- **What goes on the modules:** the LED (LED module); the phototransistor and the receiver's decoupling cap (receiver module). Which of `R_LD`, `R_TH1/2` and the comparator sit on the receiver module is settled when it is drawn. If the analog collector node runs down the cable, check its noise in §5.1.
- **How they attach to the carrier** (a connector, or wires on the `D1`/`Q1`/`D101`/`Q101` pads with those parts left off) is decided with the module design. If the carrier needs a change for it, that change has to happen before the order.

What the modules should keep so the numbers carry over to #12/#13:

| Keep | Why |
| :--- | :--- |
| The same parts and orientation as the final boards: Key LED and receiver side-looking at a board edge, Dock LED and receiver facing up | Beam angle and acceptance angle set the margins |
| Black solder mask around the optics | Same reflections and stray light as the final boards (decided black for #12/#13) |
| A way to hold them in the jig at the 15.00 mm pitch, with the divider rib between LED and receiver | Same geometry as the cradle; see §2 |
| Separate LED and receiver cables, run apart | The LED's 20 mA edges must not couple into the receiver wire (checked in §5.4) |

What the modules can't tell (moved to #12/#13/#14): the lowest gap with the optics on their real boards, reflections off the boards, the housing windows and the cradle, and so the final cradle window. §6 says what to repeat there.

The Hall interlock (`U13`, `Q4`) stays on the carrier, away from the modules. Tape a magnet on `U13` for the link runs; the interlock itself is tested by hand in §3 step 1.

---

## 2. Equipment and fixtures

- Everything in [bringup_plan.md](bringup_plan.md) §1, especially the scope (10× probes, short ground springs on `TP_KIRA`/`TP_KGND_IR` and `TP_DIRA`/`TP_DGND_IR`) and the logic analyzer on `J_LA_K` 6–7 and `J_LA_D` 1–2.
- **The cabled IR modules** (§1a), two sets of cables if you want to compare 10 and 20 cm.
- **Alignment jig** (3D-printed, decision I3, [`mechanical/printed/`](../mechanical/printed/README.md)). It was built to hold a snapped Key half over the Dock half's optics, which the carrier can't do below ~9.5 mm. For the modules it needs a **module holder**, to be designed together with the modules: for example the Dock modules on a plate where the Dock half's optics sat (y = 29 mm line, 15.00 mm pitch, under the existing bridge with its rib and lens slot), and the Key modules on a plate that screws into the frame in place of the Key half. Then the jig's existing settings still work:
  - gap 0 / 1 / 2 / 3 / 5 / 8 mm (spacer shims),
  - lateral offset ±0.5 / ±1 / ±2 mm and tilt 0 / 5 / 10°,
  - a slot for lens coupons in the light path, and a matte-black divider rib between TX and RX like the final cradle.
- **Lens coupons** (decision I2): 21.7 × 12.2 mm (or two 10.1 mm halves with an air gap at the divider rib) to fit the jig's bridge; clear SLA, 1.0 and 1.2 mm, and smoked with 2–3 dye levels (inside-dyed, never carbon black, AGENTS.md §4). Make two of each so the path can have both the Key window and the Dock window.
- Light sources: dark box (cardboard box lined black), office ceiling light (LED, note its flicker), incandescent or halogen desk lamp (strong 940 nm), a window with direct sun, a phone flashlight. A lux meter or phone app to note visible light (it doesn't measure 940 nm, so the TP readings are what count).
- A TV remote (940 nm, 38 kHz bursts) and a phone camera that shows IR: quick checks that a receiver or LED works before the jig is ready.
- N52 magnet and tape for `U13`.
- 0603 resistor kit for `R_KLD`/`R_DLD`/`R_KTH*`/`R_DTH*`/`R_KIR`/`R_DIR` swaps.

---

## 3. Before the link tests

Each end on its own first:

1. **Hall interlock** (#7 item 1, invariant 5), on the carrier: no magnet ⇒ `IR_PWR` < 10 mV, `HALL_DOCK_N` high. Bring a magnet to `U13` from both faces and both poles; note the trip distance and release distance for each. Then `PB10` low ⇒ `IR_RX_PWR` ≈ `IR_PWR`; `PB10` released (open-drain, Hi-Z) ⇒ `IR_RX_PWR` < 10 mV. Also check nothing trips from a phone, a laptop lid magnet or a magnetic bag clasp at a few cm (note the distances; a false trip only powers IR, but it costs battery).
2. **Cables:** continuity and pinout of each module cable; no short between a signal and GND; the right module on the right side (Key modules on the Key half, Dock modules on the Dock half: the two halves have separate grounds).
3. **Emitters:** `ir tx pattern` on each side; the phone camera sees the module's LED blink. Scope the `R_KIR`/`R_DIR` voltage to measure LED current (`V / 100 Ω`), and check `VAULT_3V3` droop during Key TX at 0.90 V AAA input.
4. **Detectors:** point the TV remote at each receiver module; `TP_KIRA`/`TP_DIRA` show the 38 kHz bursts and the comparator output toggles. Record dark and room-light DC levels on each. If the collector node runs down the cable, compare the waveform at the module end with the carrier end once (pickup, edge speed).
5. **No snapping.** The carrier stays whole: the modules carry the optics, so decision I1 (snap board A) no longer applies.

**If the modules are late:** the carrier's own optics still allow steps 1, 3 and 4. A link test with them needs the carrier snapped and the Key half held at least ~10 mm above the Dock optics (past the jig's 8.5 mm shim range, so print extra shims or hold it by hand). That gives a rough "the link works" check only; snapping can't be undone, so ask Roshan before doing it.

---

## 4. Calibration firmware (`ir_cal` mode)

Lives in `key_bringup` and `dock_bringup` ([bringup_plan.md](bringup_plan.md) §6). The Dock does the logging because it has USB. On the modular set the Dock images are the Pico build (`-Dock pico`).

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

## 5. Procedure (modules in the jig's module holder)

Run each direction: **Key → Dock** (Backup, Check-In request) and **Dock → Key** (Restore, Check-In response). Fill one row of the results table (§7) per combination. The gap is measured from the Key module's optics to the top of the Dock module's optics, as on the boards.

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
| Noise on the collector node with the LED off (peak-to-peak) | `V_noise` |

Convert to currents: `I = (Vcc − V) / R_LD`. Pass at the nominal position:
- **Off margin:** `V_amb − VREF ≥ 0.4 V` in every ambient condition, LED off.
- **On margin:** `VREF − V_on ≥ 0.4 V` in every condition, LED on (or the collector saturates near 0 V).
- **Pulse-width distortion ≤ 15 %** of a bit at 9600 baud, and no chatter (no extra edges) on the comparator output.

On the Dock side, `DOCK_3V3` comes from the Pico's switching regulator; note its ripple on the scope next to `V_noise`.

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
| Cable length | 10 and 20 cm (if both were made), at the nominal and the worst-case position |
| Baud | 9600, then the higher rates at the nominal position and the worst-case position |

Record the **edges of the working region**: the largest gap, offset and tilt that still pass, for each lens. These are module numbers: the cradle design (#14) takes them as a first guess and confirms them on the final boards (§6).

**Shared ground check:** the Key and Dock halves have separate grounds on the carrier, but the debug probe and the Pico's USB both tie them to the PC. Run one 2-minute PRBS pass Dock → Key with the Key on the AAA and its probe unplugged, and read the totals on the Key's OLED, to make sure the link doesn't rely on the shared ground.

### 5.3 Idle false triggers (Dock receiver is always on)

`ir idle watch` for 10 minutes in each ambient condition, Key absent and Key docked but quiet. Record junk bytes per minute. The Dock parser must cope with them (sync bytes + CRC-32 already reject garbage), but a high rate means `R_DLD`/threshold needs changing. Pass: **< 1 junk byte per minute** in office light; any rate is acceptable in direct sun if it stops when the Key is docked (the Key shades the receiver).

### 5.4 Own-echo and cable crosstalk

`ir echo 9600` on each side, docked, with and without lenses. Half-duplex is assumed: if the receiver sees its own transmission, the firmware must ignore received bytes while it is sending and for a short guard time after (record how long the echo lasts after the last stop bit). Black solder mask and the divider rib should keep it low; record whether any bytes come back at all.

Then repeat `ir echo` with the receiver module **covered** (an opaque cap or black tape over the phototransistor). Any byte that still comes back is electrical crosstalk between the cables, not light: separate the cables and repeat. Crosstalk is a bench artefact (the final boards have no cables), so it must be gone before the optical echo numbers count.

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
| Noise on the Dock collector node that follows the Pico's regulator ripple | Drive the Pico's GP23 HIGH (its regulator's power-save pin: forces PWM mode, much lower ripple at light load; firmware change, not in the images yet) | A modular-set artefact: the final Dock (#13) has its own regulator |
| Noise on a collector node that runs down a cable | Move the comparator (or at least `R_LD`) onto the receiver module; separate the LED and receiver cables | Keeps the high-impedance node short |
| Echo bytes | Firmware guard time first; then cradle rib/baffle | Cheaper than a hardware change |

Then repeat on set B with the chosen values to confirm part-to-part spread.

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

Hardware results go to **#12/#13** (final Key/Dock boards): final `R_KLD`, `R_DLD`, `R_KTH1/2`, `R_DTH1/2`, `R_KIR`, `R_DIR` values, whether a hysteresis footprint is needed, the lens dye level that passes, and the module gap/offset/tilt window as the starting point for the cradle (#14). Record them in `docs/ir_calibration_results.md` (create it from the template in §7 when the first measurement is taken) and add one line to the Decisions Log in [agent_handoff.md](agent_handoff.md). That closes gap 6 of the 2026-12-09 IR handoff entry.

**Still to do on the final boards** (the modules can't): with the optics on the real Key and Dock boards, repeat §5.2 gap/offset/tilt with 2 smoked windows, §5.3 and §5.4, and pick the cradle gap (I4) from that window, before the cradle (#14) is frozen.

---

## 7. Results template (copy into `docs/ir_calibration_results.md`)

Set, setup (modules + cable length, or "final boards"), direction and part values (`R_LD`, `R_TH1/R_TH2`, `R_IR`) on every row.

| Set | Setup | Dir | Gap mm | Offset mm | Tilt ° | Windows | Ambient | AAA V | Baud | `V_dark` | `V_amb` | `V_on` | `t_f` / `t_r` µs | PW dist % | Frames ok / bad | Bit err | Pass |
| :--- | :--- | :--- | ---: | ---: | ---: | :--- | :--- | ---: | ---: | ---: | ---: | ---: | :--- | ---: | :--- | ---: | :--- |
| A | modules, 20 cm | K→D | 2 | 0 | 0 | none | dark | 1.20 | 9600 | | | | | | | | |

Summary table: Hall trip/release distances, LED current each side, idle junk bytes/min per ambient, echo yes/no + duration, cable crosstalk yes/no, Restore RTT min/median/max, full image times, chosen resistor values.

---

## 8. Decisions for Roshan

**Decided by Roshan, 2026-12-12:** I1, I4 and I5 as recommended. I2: yes, clear and smoked SLA coupons from JLC3DP with the PCB order (STLs in [`mechanical/printed/stl/lens_coupons_sla/`](../mechanical/printed/stl/lens_coupons_sla/)). I3: yes, printed locally in black PETG; design, STLs and how to set gap/offset/tilt in [`mechanical/printed/README.md`](../mechanical/printed/README.md).

**Changed 2026-12-15** (only the modular set is ordered): I1 no longer applies, since the carrier isn't snapped for the IR tests. The jig (I3) needs a module holder. The link is calibrated on cabled IR modules (M1), and the cradle gap (I4) is confirmed on the final boards.

| # | Question | Recommendation |
| :--- | :--- | :--- |
| I1 | ~~Snap board A for IR tests and keep board B whole until A passes?~~ | Superseded 2026-12-15: the modules carry the optics; the carrier stays whole. |
| I2 | Order SLA lens coupons (clear + 2–3 smoke dye levels, 1.0/1.2 mm) from JLC3DP with the PCB order, so they arrive together? | Yes; small cost, and #7 can't finish without them. |
| I3 | Print the alignment jig (adjustable gap, offset, tilt, lens slot, magnet pockets)? Locally or JLC3DP? | Done (printed locally). Add a module holder once the modules are drawn. |
| I4 | Nominal Key-to-Dock gap in the final cradle: not specified anywhere yet. | Test 0–8 mm on the modules, then pick the cradle gap (#14) from the middle of the passing window measured on the final boards. |
| I5 | Bit rate stays at 9600 even if the link has margin for more? | Yes (invariant 4 and your "speed doesn't matter"); higher rates are measured only as margin. |
| M1 | Cabled IR modules (§1a): LED and receiver modules on 10–20 cm cables, driver on the carrier. | Planned 2026-12-15; to be designed in JLC EDA on the UwU PC, together with how they attach to the carrier and the jig's module holder. |
