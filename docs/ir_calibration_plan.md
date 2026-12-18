# 940 nm IR Link Calibration Plan (#7)

Status: **plan, not run yet.** Written 2026-12-11 for the Rev A board, retargeted 2026-12-15 to the modular set (#17), the only dev board being ordered, and updated 2026-12-17 for its v2, which moves the optics onto two small cabled IR boards (§1a, drawn, not ordered yet). Needs a modular set that passed stages 0–3 of [bringup_plan.md](bringup_plan.md).

Goal: prove the Key ↔ Dock IR link works with margin in every realistic condition, pick the final threshold/load/LED resistor values for #12/#13, and decide whether IR message layout V0 ([protocols.md](protocols.md) §3.1a, decision D8) can stay as it is.

What changed with the modular set: on the v1 carrier (12 Dec) the Key half couldn't be brought closer than about 9.5 mm to the Dock optics. The v2 carrier has **no optics of its own**: it ends in two 4-pin plugs, `J_KIR` and `J_DIR`, and the LED and receiver of each side sit on a small board on a cable (§1a), so they can face each other at any gap. That gives the circuit values (resistors, LED current, threshold, lens dye level). The spacing on the real boards (lowest gap, reflections off the boards and mask, the cradle window) is confirmed later on the final Key and Dock boards (#12/#13) and the cradle (#14); see [bringup_plan.md](bringup_plan.md#deferred-to-the-final-boards).

---

## 1. The circuit being tuned

Both ends are the same circuit (netlist §A3, §B2; the carrier was generated from the Rev A netlist and keeps these designators):

| | Key half | Dock half |
| :--- | :--- | :--- |
| Emitter | `D1` on the Key IR board, one of three to compare (§1b); anode via `R_KIR` 100 Ω to `IR_PWR`, switched by `Q2` `BSS138` from `PA2` (`USART2_TX`, `TXINV = 1`) | `D101` `VSMY2940GX01` (top view, ±10°) on the Dock IR board, `R_DIR` 100 Ω to `DOCK_3V3`, `Q102` from GP0 (UART0 TX, output inverted) |
| Detector | `Q1` `VEMT2023SLX01` (side view, ±35°) collector = `KEY_IR_ANA` (`TP_KIRA`), `R_KLD` 2 kΩ to `IR_RX_PWR` | `Q101` `VEMT2020X01` (top view, ±15°) collector = `DOCK_IR_ANA` (`TP_DIRA`), `R_DLD` 2 kΩ to `DOCK_3V3` |
| On the IR board | Only `D1` and `Q1` (and the plug); everything else in this table stays on the carrier | Only `D101` and `Q101` (and the plug) |
| Comparator | `U14` `TLV3201`: `IN+` = `KEY_IR_ANA`, `IN−` = `KEY_IR_VREF` (`R_KTH1/2` 10k/10k ⇒ 1.65 V), out → `PA3` | `U105`: same, `R_DTH1/2`, out → GP1 |
| Power gating | `IR_PWR` only with the magnet on `U13` (`Q4`); `IR_RX_PWR` only when `PB10` pulls `Q5` on | Always on (Dock power isn't limited). On the modular set `DOCK_3V3` comes from the Pico's switching regulator. |
| Scope ground | `TP_KGND_IR` next to `TP_KIRA` | `TP_DGND_IR` next to `TP_DIRA` |

How it decides a bit: the collector sits at `V = Vcc − I_c × R_LD`. The comparator output goes LOW (a UART "0", IR on) when `V < VREF`, i.e. when the photocurrent `I_c > (Vcc − VREF) / R_LD = 1.65 V / 2 kΩ ≈ 0.83 mA`. The photocurrent is the sum of the **signal** (LED on) and **ambient** (sunlight, lamps). So:

- **Off margin:** ambient alone must stay well below 0.83 mA, or the line reads "0" with the LED off (break condition, garbage bytes).
- **On margin:** signal + the lowest ambient must stay well above 0.83 mA.
- **Speed:** the phototransistor's edges slow down as `R_LD` grows. Falling (LED on) edges are fast; rising (LED off) edges are slower, which stretches every "0" bit.

The three knobs: `R_LD` (gain and speed), the `R_TH1/R_TH2` ratio (where the threshold sits), and `R_IR` (LED current; ~20 mA now, `(3.27 − ~1.3 V) / 100 Ω`). Check each LED's datasheet pulse rating before going below ~47 Ω.

Known risk: `TLV3201` has only a very small built-in hysteresis, so slow edges plus noise can make the output chatter at each transition (extra short pulses). If that shows up, the bench fix is a ~1 MΩ resistor from `OUT` to `IN+` (adds hysteresis); if needed, add the footprint on #12/#13.

---

## 1a. The two IR boards (v2, drawn 2026-12-17)

Roshan's idea (14 Dec): make the IR part modular too, on wires, so the two sides can come into close contact. Settled 17 Dec: the LED and the receiver of one side sit **on the same board**, 15.00 mm apart as in the cradle, so there is one board and one cable per side. Both are native JLC EDA designs in `hardware/dev_board_mod/` (exports in `exports/ir_key/` and `exports/ir_dock/`).

| | Key IR board `ir_key_module` | Dock IR board `ir_dock_module` |
| :--- | :--- | :--- |
| Size | 40 × 26 mm, 2 layers, black mask | same |
| Optics | At the edge opposite the cable, looking **sideways out of that edge**, like the final Key | In the middle of the board, looking **straight up**, like the final Dock |
| LED | `D1`: two SMD LEDs share the same pads, plus holes for a 3 mm LED (§1b). Fit **one** | `D101` `VSMY2940GX01` |
| Receiver | `Q1` `VEMT2023SLX01`, or a 3 mm `PT204-6B` in the holes `Q1_TH`. Fit **one** | `Q101` `VEMT2020X01` |
| Plug | `J_IR`, JST-PH 4-pin side entry (`S4B-PH-K-S`), in the middle of the cable edge | same |
| To the carrier | `J_KIR` (upright `B4B-PH-K-S`), Key half only | `J_DIR`, Dock half only |

**The boards are passive.** LED driver, LED resistor, load resistor and comparator stay on the carrier, so every knob in §1 is swapped there. (The 15 Dec plan had a decoupling cap on the receiver board; nothing on these boards needs a supply, so there is none.)

**One 4-wire cable per side, 10–20 cm.** The pins carry the same letters on every board:

| Pin | Letter | Wire |
| ---: | :---: | :--- |
| 1 | `S` | Receiver signal (phototransistor collector, `KEY_IR_ANA` / `DOCK_IR_ANA`) |
| 2 | `G` | Ground of that side (it also sits between the signal and the LED wires) |
| 3 | `K` | LED cathode (switched) |
| 4 | `A` | LED anode (through the 100 Ω on the carrier) |

**Check the cable against the letters before soldering `J_KIR` / `J_DIR`.** Ready-made PH cables come in two kinds: with the ribs of both plugs on the same side the cable is crossed (1 ↔ 4), with the ribs on opposite sides it is straight. A crossed cable damages nothing (100 Ω and 2 kΩ are in series) but the link is dead. The fix is to solder the carrier plug turned by 180°; there is room on both sides of its pins.

**Clamping (Roshan's idea, 17 Dec):** a printed three-sided frame holds the board instead of screws, the optics face the open side, the cable leaves through an opening in the opposite wall, and a top plate with screws presses it down so the exact thickness doesn't matter. For that each IR board has:
- 7 mm strips at the left and right with no parts and no solder joints on either face, marked `CLAMP`. The frame and the top plate may only press there.
- A half-round notch, 3 mm wide and 2.5 mm deep, in one side edge (Key: left, Dock: right), 10 mm from the cable edge, for a locating pin. It also stops the board going in the wrong way round.
- Four M3 holes at the corners (33 × 19 mm apart) in case screws turn out handier.

The frame is drawn and ready to print: [`mechanical/printed/`](../mechanical/printed/README.md#ir-frame-for-the-cabled-ir-boards).

What the IR boards can't tell (moved to #12/#13/#14): the lowest gap with the optics on their real boards, reflections off those boards, the housing windows and the cradle, and so the final cradle window. §6 says what to repeat there.

The Hall interlock (`U13`, `Q4`) stays on the carrier, away from the IR boards. Tape a magnet on `U13` for the link runs (the spot is marked `MAGNET` on the back of the carrier); the interlock itself is tested by hand in §3 step 1.

### 1b. Which Key LED (open, Roshan wants to compare them)

The locked Key LED `XYC-IR26C-LX4` is called side-looking in our documents, but its datasheet (page 7) shows the lens on **top**: soldered flat it shines out of the face of the board, not out of the edge. The Key IR board takes all three options so they can be measured against each other. The AGENTS.md part lock and the final boards stay as they are until Roshan decides on the results.

| | `XYC-IR26C-LX4` (locked part) | `VSMB2943SLX01` | `IR204C-A-L`, 3 mm through-hole |
| :--- | :--- | :--- | :--- |
| LCSC | `C2693592` | `C511094` | `C98863` |
| Looks | Out of the board face (top lens) | Out of the edge (side view, made to match `VEMT2023SLX01`) | Wherever it is bent; the printed frame holds it at the right angle |
| Intensity (datasheet, typical) | 10 mW/sr at 20 mA | 20 mW/sr at 100 mA, so about 4 at 20 mA | 7.8 mW/sr at 20 mA |
| Beam | see datasheet curve | ±25° | ±20° |
| On the board | `D1_ALT`, same pads as `D1` | `D1` (in the BOM) | `D1_TH` |

- **Polarity.** The pads and holes are marked with `K` (cathode) and `A` (anode), `C` (collector) and `E` (emitter). With the 3 mm parts the **long lead goes into `A` for the LED but into `E` for the receiver** (Everlight datasheets: the flat side of the rim is the LED's cathode and the receiver's collector).
- The two SMD LEDs share pads, so comparing them means desoldering one, or building two Key IR boards (recommended: five bare boards come in one order anyway).
- Test the locked LED twice: once flat, the way it would sit in the Key (its beam then goes past the Dock), and once with its board turned by 90° so the lens faces the Dock. The first run shows whether the final Key could work with it at all, the second compares the parts fairly.
- The 3 mm parts are for the bench only: they are too tall for the final Key.

---

## 2. Equipment and fixtures

- Everything in [bringup_plan.md](bringup_plan.md) §1, especially the scope (10× probes, short ground springs on `TP_KIRA`/`TP_KGND_IR` and `TP_DIRA`/`TP_DGND_IR`) and the logic analyzer on `J_LA_K` 6–7 and `J_LA_D` 1–2.
- **The two IR boards** (§1a) with their 4-wire cables; two cable lengths if you want to compare 10 and 20 cm.
- **The printed IR frame** ([README](../mechanical/printed/README.md#ir-frame-for-the-cabled-ir-boards)): the Key board lies flat in a three-sided holder, the Dock board stands upright in front of it, both pressed down by a top plate. It gives:
  - gap 0 / 1 / 2 / 3 / 5 / 8 mm (Key edge to the Dock's lens tips) with marked gap bars,
  - sideways offset ±0.5 / ±1 / ±2 mm with strips, and 5° or 10° tilt to either side with a tilt bar (always at a 5 mm gap in the middle, so compare it with the straight 5 mm run). Tilt is around the vertical axis only,
  - a top plate with slots that hold the 3 mm LED and receiver flat and square,
  - an upright holder for the LED with its lens on top, from a 5 mm gap up (closer, the two cable plugs touch),
  - a second Dock plate with a pocket for one or two lens coupons (gap 2 mm and up with one 1.2 mm coupon, 3 mm and up with two), and a divider rib between LED and receiver on both sides.
  The older alignment jig (decision I3) was built for a snapped Key half and doesn't fit these boards.
- **Lens coupons** (decision I2): 21.7 × 12.2 mm (or two 10.1 mm halves with an air gap at the divider rib) to fit the existing jig's bridge; clear SLA, 1.0 and 1.2 mm, and smoked with 2–3 dye levels (inside-dyed, never carbon black, AGENTS.md §4). Make two of each so the path can have both the Key window and the Dock window.
- Light sources: dark box (cardboard box lined black), office ceiling light (LED, note its flicker), incandescent or halogen desk lamp (strong 940 nm), a window with direct sun, a phone flashlight. A lux meter or phone app to note visible light (it doesn't measure 940 nm, so the TP readings are what count).
- A TV remote (940 nm, 38 kHz bursts) and a phone camera that shows IR: quick checks that a receiver or LED works before the jig is ready.
- N52 magnet and tape for `U13`.
- 0603 resistor kit for `R_KLD`/`R_DLD`/`R_KTH*`/`R_DTH*`/`R_KIR`/`R_DIR` swaps.

---

## 3. Before the link tests

Each end on its own first:

1. **Hall interlock** (#7 item 1, invariant 5), on the carrier: no magnet ⇒ `IR_PWR` < 10 mV, `HALL_DOCK_N` high. Bring a magnet to `U13` from both faces and both poles; note the trip distance and release distance for each. Then `PB10` low ⇒ `IR_RX_PWR` ≈ `IR_PWR`; `PB10` released (open-drain, Hi-Z) ⇒ `IR_RX_PWR` < 10 mV. Also check nothing trips from a phone, a laptop lid magnet or a magnetic bag clasp at a few cm (note the distances; a false trip only powers IR, but it costs battery).
2. **Cables:** with the cable plugged in, check letter to letter from the IR board to the carrier (`S`, `G`, `K`, `A`); no short between `S` and `G`. The Key IR board goes to the Key half and the Dock IR board to the Dock half: the two halves have separate grounds, and nothing may connect them.
3. **Emitters:** `ir tx pattern` on each side; the phone camera sees the IR board's LED blink. Scope the `R_KIR`/`R_DIR` voltage to measure LED current (`V / 100 Ω`), and check `VAULT_3V3` droop during Key TX at 0.90 V AAA input.
4. **Detectors:** point the TV remote at each receiver; `TP_KIRA`/`TP_DIRA` show the 38 kHz bursts and the comparator output toggles. Record dark and room-light DC levels on each. The collector node (`S`) runs down the cable, so compare the waveform at the IR board's plug with the carrier end once (pickup, edge speed).
5. **No snapping.** The v2 carrier is one solid board; decision I1 (snap board A) no longer applies.

Without the IR boards only step 1 can be done: the carrier has no optics of its own.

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

## 5. Procedure (IR boards in their frames)

Run each direction: **Key → Dock** (Backup, Check-In request) and **Dock → Key** (Restore, Check-In response). Fill one row of the results table (§7) per combination. The gap is measured from the Key IR board's optics to the top of the Dock IR board's optics.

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
| Key LED (§1b) | `VSMB2943SLX01`, `XYC-IR26C-LX4`, 3 mm `IR204C-A-L`; Key → Dock only, at the nominal position, then each one's largest gap, offset and tilt |
| Baud | 9600, then the higher rates at the nominal position and the worst-case position |

Record the **edges of the working region**: the largest gap, offset and tilt that still pass, for each lens. These are numbers from the IR boards: the cradle design (#14) takes them as a first guess and confirms them on the final boards (§6).

**Shared ground check:** the Key and Dock halves have separate grounds on the carrier, but the debug probe and the Pico's USB both tie them to the PC. Run one 2-minute PRBS pass Dock → Key with the Key on the AAA and its probe unplugged, and read the totals on the Key's OLED, to make sure the link doesn't rely on the shared ground.

### 5.3 Idle false triggers (Dock receiver is always on)

`ir idle watch` for 10 minutes in each ambient condition, Key absent and Key docked but quiet. Record junk bytes per minute. The Dock parser must cope with them (sync bytes + CRC-32 already reject garbage), but a high rate means `R_DLD`/threshold needs changing. Pass: **< 1 junk byte per minute** in office light; any rate is acceptable in direct sun if it stops when the Key is docked (the Key shades the receiver).

### 5.4 Own-echo and cable crosstalk

`ir echo 9600` on each side, docked, with and without lenses. Half-duplex is assumed: if the receiver sees its own transmission, the firmware must ignore received bytes while it is sending and for a short guard time after (record how long the echo lasts after the last stop bit). Black solder mask and the divider rib should keep it low; record whether any bytes come back at all.

Then repeat `ir echo` with the receiver **covered** (an opaque cap or black tape over the phototransistor). Any byte that still comes back is electrical crosstalk, not light. The LED and receiver wires share one cable with the ground wire between them, so this is worth checking: with the LED switching about 20 mA, shorten the cable, or twist `S` with `G` and `K` with `A`, and repeat. Crosstalk is a bench artefact (the final boards have no cables), so it must be gone before the optical echo numbers count.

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
| Noise on a collector node that comes from the cable | Shorter cable; twist `S` with `G`; keep it away from the Pico's USB and the boost coil | The collector node is the only sensitive wire in the cable |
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

Hardware results go to **#12/#13** (final Key/Dock boards): final `R_KLD`, `R_DLD`, `R_KTH1/2`, `R_DTH1/2`, `R_KIR`, `R_DIR` values, whether a hysteresis footprint is needed, **which Key LED** (§1b; a change means updating the AGENTS.md part lock, `docs/bom.csv` and #12), the lens dye level that passes, and the gap/offset/tilt window as the starting point for the cradle (#14). Record them in `docs/ir_calibration_results.md` (create it from the template in §7 when the first measurement is taken) and add one line to the Decisions Log in [agent_handoff.md](agent_handoff.md). That closes gap 6 of the 2026-12-09 IR handoff entry.

**Still to do on the final boards** (the IR boards can't): with the optics on the real Key and Dock boards, repeat §5.2 gap/offset/tilt with 2 smoked windows, §5.3 and §5.4, and pick the cradle gap (I4) from that window, before the cradle (#14) is frozen.

---

## 7. Results template (copy into `docs/ir_calibration_results.md`)

Set, setup (IR boards + cable length, or "final boards"), Key LED, direction and part values (`R_LD`, `R_TH1/R_TH2`, `R_IR`) on every row.

| Set | Setup | Dir | Gap mm | Offset mm | Tilt ° | Windows | Ambient | AAA V | Baud | `V_dark` | `V_amb` | `V_on` | `t_f` / `t_r` µs | PW dist % | Frames ok / bad | Bit err | Pass |
| :--- | :--- | :--- | ---: | ---: | ---: | :--- | :--- | ---: | ---: | ---: | ---: | ---: | :--- | ---: | :--- | ---: | :--- |
| A | IR boards, 20 cm, `VSMB2943SLX01` | K→D | 2 | 0 | 0 | none | dark | 1.20 | 9600 | | | | | | | | |

Summary table: Hall trip/release distances, LED current each side, idle junk bytes/min per ambient, echo yes/no + duration, cable crosstalk yes/no, Restore RTT min/median/max, full image times, chosen resistor values.

---

## 8. Decisions for Roshan

**Decided by Roshan, 2026-12-12:** I1, I4 and I5 as recommended. I2: yes, clear and smoked SLA coupons from JLC3DP with the PCB order (STLs in [`mechanical/printed/stl/lens_coupons_sla/`](../mechanical/printed/stl/lens_coupons_sla/)). I3: yes, printed locally in black PETG; design, STLs and how to set gap/offset/tilt in [`mechanical/printed/README.md`](../mechanical/printed/README.md).

**Changed 2026-12-15** (only the modular set is ordered): I1 no longer applies, since the carrier isn't snapped for the IR tests. The link is calibrated on cabled IR boards (M1), and the cradle gap (I4) is confirmed on the final boards.

**Decided by Roshan, 2026-12-17:** LED and receiver on the same board, one board per side (M1). Test the old and the new Key LED, and 3 mm through-hole parts, against each other (M2). Hold the boards in a printed three-sided frame with a top plate instead of screws (M3).

| # | Question | Recommendation |
| :--- | :--- | :--- |
| I1 | ~~Snap board A for IR tests and keep board B whole until A passes?~~ | Superseded 2026-12-15: the IR boards carry the optics; the carrier is one solid board. |
| I2 | Order SLA lens coupons (clear + 2–3 smoke dye levels, 1.0/1.2 mm) from JLC3DP with the PCB order, so they arrive together? | Yes; small cost, and #7 can't finish without them. |
| I3 | Print the alignment jig (adjustable gap, offset, tilt, lens slot, magnet pockets)? Locally or JLC3DP? | Done (printed locally), but built for a snapped board. The IR boards get their own frames (M3). |
| I4 | Nominal Key-to-Dock gap in the final cradle: not specified anywhere yet. | Test 0–8 mm on the IR boards, then pick the cradle gap (#14) from the middle of the passing window measured on the final boards. |
| I5 | Bit rate stays at 9600 even if the link has margin for more? | Yes (invariant 4 and your "speed doesn't matter"); higher rates are measured only as margin. |
| M1 | IR parts on cables instead of on the carrier? | Done: `ir_key_module` and `ir_dock_module` (§1a), one 4-wire cable each, driver and comparator on the carrier. |
| M2 | Which Key LED goes on the final Key? | **Open**, decided on the §5.2 results (§1b). Until then the part lock in AGENTS.md stands. |
| M3 | Printed frame for the IR boards (three-sided, cable opening at the back, top plate). | Drawn 2026-12-17, not printed yet ([README](../mechanical/printed/README.md#ir-frame-for-the-cabled-ir-boards)). |
