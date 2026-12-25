"""Stage 3, IR link and finish slides."""
from lib import slide, table, page, A


def cmd(*lines):
    return ''.join('<p class="cmd">%s</p>' % l for l in lines)


def build():
    slide('sleep', 'STAGE 3 · SLEEP', 'Sleep currents and boot state', '''
<p class="note">Take the 0 Ω link R_JMP_V off with the iron and put the µA meter across JP_VAULT (18). For 3.3, do the same with R_JMP_C and JP_COMMS (19). Type stop2 in the Key console to send the Key to sleep.</p>
''' + table(['Step', 'Measure', 'Pass'], [
        ['3.1', 'Vault asleep, OLED unplugged, Comms off, across JP_VAULT', ('pass', 'Under 6 µA. About 4 µA expected')],
        ['3.3 · nRF', 'Comms off with the nRF board in, across JP_COMMS', ('pass', 'At the floor of the meter, under 0.1 µA')],
        ['3.4', 'Whole Key half from the AAA side at 1.2 V, asleep', ('pass', 'About 30 to 40 µA. A fault above about 60 µA')],
        ['3.5', 'Awake: display on, flash write, Comms with Bluetooth, IR sending', ('pass', 'Write them all down')],
        ['3.6', 'Wake from sleep, one at a time: Up, Enter, Down, magnet on U13, USB plug', ('pass', 'Each one wakes the Key and the console names it, such as woke: Down. No wake by itself in 1 h')],
        ['3.6a · clock', 'Clock alarm wake, with one extra wire: rtc alarm 10, then stop2, and touch nothing', ('pass', 'After about 10 s: woke: RTC alarm')],
        ['3.7', '20 power cycles with the logic analyzer on J_LA_K, meter on 10 and 11', ('pass', 'C_EN and U_EN never pulse high. IR_PWR and IR_RX_PWR under 10 mV with no magnet')],
    ], ['11%', '52%', '37%']) + '''
<div class="two">
<div><p class="note"><b>Reading about 33 µA too high in 3.1?</b> The OLED enable pin is LOW. <b>About 1.6 µA too high with an RV-3028?</b> Its clock output is on: rtc should show 0x40.</p></div>
<div><p class="note"><b>No clock fitted:</b> 3.1 reads a hair lower. <b>Clock adapter:</b> about 0.7 µA more, 1.4 µA at most. <b>Without the nRF board:</b> only 3.3 waits. <b>3.6a</b> waits for a clock and a wire from the INT hole of the adapter to PC13, the top pin of the left header row of the STM32 board.</p></div>
</div>''',
          pills=('mixed',), notes='docs/bringup_plan.md stage 3. The 4 µA estimate: sleep 1.3 µA, Hall sensor 1.6 µA, USB switch about 1 µA, RTC 0.05 µA. The boost and its divider sit before JP_VAULT and show up only in 3.4. Rows 3.6 and 3.6a follow the firmware on main after PR 46 (merged 20 December NZ time): every button wakes the Key, Down (PA4) too, and the console prints woke: Up, Enter, Down, Hall or VBUS. In the product image a button wake also needs the 0.8 s hold. The clock alarm wake is in the firmware but switched off (board::kRtcAlarmWake = false); the bring-up console switches it on for one sleep with rtc alarm. It listens on PC13, which is pin 1 of the left header of the STM32 board: the top pin of the left row with the SWD header at the top, next to PC14. The carrier does not use that pin. The carrier does not connect the INT pin of a clock, so it takes one hand wire. The RX8900 adapter has a hole for it, the square one in the middle; on an RV-3028 it is pad 2 of U11, under the STM32 board and hard to reach. No resistor is needed: the STM32 switches its own pull-up on while it sleeps and while an alarm is set with rtc alarm. Both chips pull INT LOW for only 7.8 ms, too short for rtc alarm to show. The easiest place for the STM32 end of the wire is the solder joint of that header pin on top of the STM32 board; that is a suggestion of this guide, the plan only names the pin. What the product will use an alarm wake for is not decided.')

    # ---------------------------------------------------------------- IR
    slide('ir-setup', 'IR LINK · SETUP', 'Cables, magnet and consoles', '''
<div class="two">
<div>
''' + table(['Pin', 'Letter', 'Wire'], [
        ['1', 'S', 'Receiver signal'],
        ['2', 'G', 'Ground of that side'],
        ['3', 'K', 'LED cathode'],
        ['4', 'A', 'LED anode'],
    ], ['18%', '22%', '60%']) + '''
<p class="note">The letters are printed at both ends. Key IR board to J_KIR, Dock IR board to J_DIR, never crossed over: the two halves have separate grounds.</p>
<p class="note"><b>Check the cable before soldering J_KIR and J_DIR.</b> Ready-made cables come straight or crossed. Ribs of both plugs on the same side of the cable: crossed. A crossed cable breaks nothing, but the link is dead. Fix: solder the carrier plug turned by half a turn.</p>
</div>
<div>
<ul class="tight">
<li><b>Meter check with the cable in:</b> S to S, G to G, K to K, A to A, and no short between S and G.</li>
<li><b>Tape a magnet on U13</b> (Key probe point 25). The Key powers its IR parts only while the magnet is there.</li>
<li><b>Key console:</b> the RTT window. <b>Dock console:</b> its COM port.</li>
<li><b>Hold the boards</b> in the printed test rig, slides ''' + '%d to %d' % (page('rig-parts'), page('rig-options')) + ''': the Key IR board lies flat, the Dock IR board stands in front of it, gap bars set 0 to 8 mm. For a first try, Blu Tack is enough.</li>
<li><b>Scope:</b> TP_KIRA (13) against TP_KGND_IR (14) on the Key, TP_DIRA (Dock 4) against TP_DGND_IR (Dock 5) on the Dock.</li>
</ul>
</div>
</div>''',
          pills=('any',), notes='docs/ir_calibration_plan.md section 1a. The IR boards are passive: the LED driver, the resistors and the comparator stay on the carrier.')

    slide('ir-first', 'IR LINK · EACH END ALONE', 'First checks, one end at a time', table(['Check', 'Do', 'Pass'], [
        ['1 Hall interlock', 'No magnet, then magnet on U13, from both faces and with both poles. Meter on IR_PWR (10)', ('pass', 'Under 10 mV with no magnet, about 3.3 V with it. Note the distance where it trips and where it lets go')],
        ['2 Receiver power', 'Magnet on. Run a receive mode on the Key, for example ir rx 9600 60. Meter on IR_RX_PWR (11)', ('pass', 'About 3.3 V while it runs, under 10 mV after')],
        ['3 LEDs', 'ir tx square 9600 30 on each side. Look at the LED with a phone camera. Scope across R_KIR and R_DIR', ('pass', 'LED glows on the camera. Voltage across the 100 Ω gives about 20 mA')],
        ['4 Receivers', 'Point a TV remote at each receiver. Scope TP_KIRA (13) and TP_DIRA (Dock 4)', ('pass', 'Bursts visible on the scope. Write down the level in the dark and in room light')],
        ['5 Stray magnets', 'Phone, laptop lid, bag clasp near U13', ('pass', 'Note the distance where each trips it')],
    ], ['17%', '48%', '35%']) + '''
<p class="note">Without the IR boards only check 1 can be done: the carrier has no optics of its own.</p>''',
          pills=('any',), notes='docs/ir_calibration_plan.md section 3. The Hall sensor reacts to either pole, so any magnet close enough enables the Key IR supply. The exact receive command that powers the Key receiver is an assumption until it is tried.')

    slide('ir-levels', 'IR LINK · LEVELS', 'Signal levels at 2 mm', '''
<p class="note">Boards aligned, 2 mm apart, nothing in between. One side sends ir tx square 9600 30, the scope sits on the receiver test point of the other side. The comparator switches at 1.65 V.</p>
''' + table(['Reading', 'Condition', 'Pass'], [
        ['Level with the LED off', 'In a dark box, then under each light: office light, halogen lamp at 30 cm, sun through a window, phone torch', ('pass', '2.05 V or higher in every light')],
        ['Level with the LED on', 'Dark, then the worst light', ('pass', '1.25 V or lower')],
        ['Edge times', 'Fall and rise time of the receiver signal', ('pass', 'Write them down')],
        ['Width of one bit', 'One 0 bit at the comparator output, J_LA_K pin 7 or J_LA_D pin 2, against 104.2 µs', ('pass', 'Within 15 %, and no extra edges')],
        ['Noise', 'Peak to peak on the receiver signal, LED off', ('pass', 'Write it down. On the Dock, note the Pico supply ripple next to it')],
    ], ['20%', '50%', '30%']) + '''
<p class="note"><b>Why these numbers:</b> both levels must stay 0.4 V clear of the 1.65 V threshold. Do it in both directions: Key sends and Dock receives, then the other way round.</p>''',
          pills=('any',), notes='docs/ir_calibration_plan.md section 5.1. The threshold is 0.83 mA of receiver current through the 2 kΩ load resistor.')

    slide('ir-sweeps', 'IR LINK · ERROR RATE', 'Link tests and what to vary', table(['Test', 'Key console', 'Dock console', 'Pass'], [
        ['Key to Dock', 'ir tx prbs 9600 120', 'ir rx 9600 120', ('pass', '0 bad frames, 0 bit errors in 2 min')],
        ['Dock to Key', 'ir rx 9600 120', 'ir tx prbs 9600 120', ('pass', 'Same')],
        ['Stray light', 'Key IR board moved away', 'ir idle 60', ('pass', 'Under 1 junk byte a minute in office light')],
        ['Own echo', 'ir echo 9600 100', 'ir echo 9600 100', ('pass', 'Note whether any byte comes back')],
        ['Cable crosstalk', 'ir echo with its receiver covered', 'The same', ('pass', '0 bytes')],
        ['Round trip', 'ir ack 9600 120', 'ir rtt 9600 1000', ('pass', 'Worst case 100 ms or less')],
    ], ['17%', '29%', '24%', '30%']) + '''
<p class="note"><b>Then change one thing at a time</b> from the 2 mm setup and repeat the first two rows: gap 0, 1, 2, 3, 5, 8 mm. Sideways offset 0.5, 1, 2 mm. Tilt 5° and 10°. Each light source. AAA supply at 0.90, 1.20 and 1.50 V. Each Key LED you built. Write down the largest gap, offset and tilt that still pass.</p>
<p class="note">Higher speeds (19200, 38400, 57600) only measure margin. The product stays at 9600. Run one pass with the Key on the AAA and its probe unplugged, to be sure the link does not lean on the PC's shared ground.</p>''',
          pills=('any',), notes='docs/ir_calibration_plan.md 5.2 to 5.5 and day_one_checklist.md B6. Copy the Dock CSV lines into docs/ir_calibration_results.md.')

    slide('ir-tune', 'IR LINK · TUNING', 'If a limit fails: one part at a time', table(['Symptom', 'First change', 'Parts'], [
        ['Room light pulls the level low with the LED off', 'Lower the load resistor from 2 kΩ to 1 kΩ', 'R_KLD on the Key, R_DLD on the Dock'],
        ['Weak signal with the LED on', 'Lower the LED resistor from 100 Ω to 68 Ω. Check the LED rating first', 'R_KIR, R_DIR'],
        ['Stretched bits, or extra edges', 'Lower the load resistor. Then fit 1 MΩ in the empty position', 'R_KHYS, R_DHYS'],
        ['Threshold in the wrong place', 'Change the lower divider resistor', 'R_KTH2, R_DTH2 (10 kΩ now)'],
        ['Noise from the cable', 'Shorter cable. Twist S with G. Keep it away from the Pico and the boost coil', 'The cable'],
        ['Echo bytes', 'A guard time in the firmware first', 'No part'],
    ], ['33%', '42%', '25%']) + '''
<p class="note"><b>Timing without rebuilding:</b> flash the Dock with knd_flash.ps1 dock app-dev -Dock pico. Its console then takes IR? to list every timeout, and IR name value to change one. The Key's console takes the same lines. Values reset at power-off.</p>
<p class="note">After each change, repeat the levels slide and the first three rows of the link tests.</p>''',
          pills=('any',), notes='docs/ir_calibration_plan.md 5.7. The two empty 1 MΩ positions were added in the 18 December fixes for exactly this.')

    # ---------------------------------------------------------------- finish
    slide('product', 'FINISH · THE REAL IMAGES', 'Product images and the whole flow', '''
<div class="two">
<div>
''' + cmd('.\\firmware\\tools\\knd_flash.ps1 key app-dev', '.\\firmware\\tools\\knd_flash.ps1 dock app -Dock pico', '.\\firmware\\tools\\knd_flash.ps1 comms app') + '''
<p class="note"><span class="warn">key app-dev is for testing only.</span> It works with an unlocked secure element and must never hold a real vault. The real key app image comes only after the PIN limit is set up in the secure element, slides %d to %d. Until then NEW VAULT shows CHIP / NOT SET UP.</p>''' % (page('atecc-spare'), page('atecc-cut')) + '''
<p class="note">The product Dock image cannot be restarted into BOOTSEL over USB: hold the BOOTSEL button to flash it again.</p>
</div>
<div>
<ol class="tight">
<li><b>Set the Dock clock</b> from the PC: TIME and the unix seconds on its COM port, then confirm on the Dock.</li>
<li><b>Key first start:</b> choose the PIN, write down the 24 words, pass the quiz.</li>
<li><b>Pair:</b> magnet on, IR boards facing. On the Key: menu Dock, then Pair.</li>
<li><b>Check-in,</b> then <b>backup</b> to the microSD card.</li>
<li><b>Restore</b> from the card.</li>
<li><b>Type a password</b> to a PC over USB and to a phone over Bluetooth.</li>
</ol>
</div>
</div>
<p class="note">Steps 1 to 5 need a clock on both halves: the adapters or RV-3028s. With no clock the Key locks at every wake and the Dock answers a check-in with CLOCK NOT SET. Step 6 needs the nRF board. The Key and Dock talk to each other without the nRF board.</p>''',
          pills=('rtc', 'nrf'), notes='docs/day_one_checklist.md B7. The plan restores onto the Key of a second set; with one set, restore onto the same Key.')

    slide('blocked', 'FINISH · WHEN STUCK', 'If something blocks you', table(['What you see', 'Likely cause', 'Do'], [
        ['Probe cannot reach the STM32', 'The chip is asleep, or J4 has a cap on it', 'Hold reset (J3 pin 4 to GND) while it connects. Take the cap off J4'],
        ['No RPI-RP2 drive', 'BOOTSEL was not held', 'Hold it while plugging in. Or copy the .uf2 file to the drive'],
        ['nRF says protected', 'Factory read protection, or a newer chip that was left empty', 'knd_flash.ps1 comms recover, then flash at once'],
        ['Key says CHIP / NOT SET UP', 'The secure element is not locked yet', 'Tests: key app-dev. Real Key: slide %d' % page('atecc-spare')],
        ['TP_V33 wrong in 1.1', 'U3 turned, or a wrong R_FB value', 'Do not plug any chip board in until it reads 3.19 to 3.40 V'],
        ['USB_5V about 2.8 V on AAA alone', 'U6 is not blocking', 'Check which way round U6 sits'],
        ['OLED stays dark', 'Module pin order, or the two JP_OI2C caps on different ends', 'oled bus shows where it was found'],
        ['Sleep current too high', 'Flux, OLED pin LOW, or RTC clock output on', 'Wash the board. See the sleep slide'],
        ['rtc_tick fails with the adapter', 'Flux at U1 on the INT side, or a bad joint under U1', 'Type rtc fix. Clean with IPA, reflow U1 with hot air'],
        ['IR link dead, nothing hot', 'Crossed cable, no magnet, or an LED the wrong way round', 'Meter check letter to letter. Diode test on the LED'],
    ], ['27%', '33%', '40%']) + '''
<p class="note">Save the console to a file with knd_rtt.ps1 key -Log key_A.txt and paste it to Claude with the readings you took.</p>''',
          pills=(), notes='docs/day_one_checklist.md part D, plus the likely hand-assembly faults.')

    slide('record', 'FINISH · RESULTS', 'What to write down, and what it decides', '''
<div class="two">
<div>
<h3>Power bring-up is done when these have passed</h3>
<p>Steps 1.1 to 1.9 and 1.11. Sleep steps 3.1, 3.3, 3.4 and 3.7. Comms tests C1, C2, C4 and the no-device half of C8. The four O3 readings recorded.</p>
<p class="note">Readings go into the results table at the end of docs/bringup_plan.md. IR results go into docs/ir_calibration_results.md.</p>
<h3>Numbers the firmware is waiting for</h3>
<p class="note">PIN stretching time (V10), flash times (V8), torn-write behaviour (V9), Bluetooth reconnect time (C9), OLED sleep current (O3), sleep current (3.1), clock backup time (RA4, or R3 with an RV-3028), clock drift (RA6), AAA current with USB in (1.7).</p>
</div>
<div>
<h3>Decisions your measurements make</h3>
''' + table(['Measurement', 'Decides'], [
        ['1.8, both jumper settings', 'USB cut-off value on the final Key'],
        ['1.7 AAA current with USB in', 'Whether the boost should drop to 3.0 V'],
        ['O3 on I2C1 and I2C2', 'Which pins the OLED gets'],
        ['RA1 to RA6 with the adapter', 'Whether the clock circuit of the final Key and Dock works as drawn'],
        ['RA4 backup time', 'How long a battery swap may take on the final Key'],
        ['E4 on a spare chip', 'Whether the chip of a real Key may be locked'],
        ['IR runs with each LED', 'Which Key LED is used'],
        ['IR levels and sweeps', 'Resistor values, gap for the cradle'],
    ], ['48%', '52%']) + '''
</div>
</div>''',
          pills=(), notes='docs/bringup_plan.md sections 6 and 7. The plan asks for these on both carriers; with one set built they are recorded once.')
