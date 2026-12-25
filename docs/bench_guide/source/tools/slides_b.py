"""Stage 0, stage 1 and stage 2 slides."""
from lib import slide, table, page, A


def plist(items):
    return '<div class="plist">' + ''.join('<p><b>%s</b>&nbsp; %s</p>' % (n, t) for n, t in items) + '</div>'


def cmd(*lines):
    return ''.join('<p class="cmd">%s</p>' % l for l in lines)


def build():
    # ---------------------------------------------------------------- stage 0
    slide('probes', 'STAGE 0 · WHERE TO PROBE', 'Key half probe points, 1 to 13', '''
<div class="map">
<div class="col">
<img src="''' + A['key_probes'] + '''" style="width:1170px" alt="Key half of the carrier with 25 numbered yellow markers on the test points, capacitor pads, jumpers and headers named in the list beside it.">
<p class="note">Black probe on TP_KGND (3) for every reading on the Key half. The back of the carrier names every socket and header pin, so you can also probe from below with the boards plugged in.</p>
</div>
<div class="legend">''' + plist([
        ('1', 'J_AAA, right pin: AAA_VIN (+)'),
        ('2', 'TP_V33: VAULT_3V3'),
        ('3', 'TP_KGND: Key ground'),
        ('4', 'C_BOUT, top pad: BOOST_3V3'),
        ('5', 'C_LDO_IN, left pad: USB_5V'),
        ('6', 'C_LDO1, left pad: USB_LDO_3V3'),
        ('7', 'C_OVP1, left pad: USB_VBUS_RAW'),
        ('8', 'Socket J_U1L pin 12: VBUS_SENSE'),
        ('9', 'C_VB4, lower pad: VBACKUP_RTC'),
        ('10', 'Q4, single-leg side: IR_PWR'),
        ('11', 'C_U14, left pad: IR_RX_PWR'),
        ('12', 'J_KOLED pin 2: KOLED_VCC'),
        ('13', 'TP_KIRA: Key IR receiver signal'),
    ]) + '''</div>
</div>''', pills=('any',),
          notes='Probe points and nets from carrier.json; positions from the placement file. Socket pin 12 is the pin marked A5 on the STM32 board.')

    slide('probes-2', 'STAGE 0 · WHERE TO PROBE', 'Key half probe points, 14 to 25', '''
<div class="map">
<div class="col">
<img src="''' + A['key_probes'] + '''" style="width:1170px" alt="The same Key half map with its 25 numbered markers; this slide lists markers 14 to 25: the Comms test points, the current jumpers, the logic headers and the test jumpers.">
<p class="note">J_LA_K from the bottom pin up: 1 V_TX, 2 C_EN, 3 U_EN, 4 SCL, 5 SDA, 6 IR_TX, 7 IR_RX, 8 GND. J_LA_C from the bottom: 1 3V3, 2 5V, 3 RX, 4 GND.</p>
</div>
<div class="legend">''' + plist([
        ('14', 'TP_KGND_IR: scope ground for 13'),
        ('15', 'TP_C33: COMMS_3V3'),
        ('16', 'TP_CVB: COMMS_VBUS'),
        ('17', 'TP_CGND: ground, Comms side'),
        ('18', 'JP_VAULT: µA meter, vault side'),
        ('19', 'JP_COMMS: µA meter, Comms side'),
        ('20', 'J_LA_K: logic header, Key'),
        ('21', 'J_LA_C: logic header, Comms'),
        ('22', 'JP_OVP: cut-off 5.73 or 5.51 V'),
        ('23', 'JP_OI2C: OLED bus, I2C1 or I2C2'),
        ('24', 'JP_KOLED: OLED power bypass'),
        ('25', 'U13 Hall sensor: magnet goes here'),
    ]) + '''</div>
</div>''', pills=('any',),
          notes='The µA meter goes across JP_VAULT or JP_COMMS only after the matching 0 Ω link (R_JMP_V, R_JMP_C) is removed.')

    slide('probes-dock', 'STAGE 0 · WHERE TO PROBE', 'Dock half probe points', '''
<div class="map">
<div class="col">
<img src="''' + A['dock_probes'] + '''" style="width:1170px" alt="Dock half of the carrier with 12 numbered yellow markers on the OLED socket, the current jumper, the IR test points, the logic header, the pull-up jumper, the cell resistor, the LED, the two buttons and the Pico socket.">
<p class="note">Black probe on TP_DGND_IR (5) for every reading on the Dock half. The two halves have separate grounds: never clip the Key ground to the Dock half. J_LA_D from the left: 1 IR_TX, 2 IR_RX, 3 SCK, 4 MOSI, 5 MISO, 6 CS, 7 SCL, 8 GND.</p>
</div>
<div class="legend">''' + plist([
        ('1', 'J_DOLED pin 2: DOCK_3V3'),
        ('2', 'JP_DOCK, left pin: PICO_3V3'),
        ('3', 'JP_DOCK: µA or mA meter, Dock'),
        ('4', 'TP_DIRA: Dock IR receiver signal'),
        ('5', 'TP_DGND_IR: Dock ground'),
        ('6', 'J_LA_D: logic header, Dock'),
        ('7', 'JP_SDPU: microSD pull-ups'),
        ('8', 'R_BT1, right pad: DOCK_VBACKUP'),
        ('9', 'LED_D'),
        ('10', 'SW_RST: Restore button'),
        ('11', 'SW_MSC: USB drive button'),
        ('12', 'Pico socket pin 36: 3V3 out'),
    ]) + '''</div>
</div>''', pills=('any',),
          notes='Pico pin 36 is J_PICOR pin 16, the fifth pin from the left in the upper socket row.')

    slide('s0-rails', 'STAGE 0 · NO POWER', 'Short-circuit check on every rail', '''
<p class="lead">Meter on resistance. Measure each rail to its ground with both probe polarities and write both values down.</p>
<div class="two">
<div>''' + table(['Key half rail', 'Probe point'], [
        ['AAA_VIN', '1'], ['BOOST_3V3', '4'], ['VAULT_3V3', '2'], ['USB_VBUS_RAW', '7'], ['USB_5V', '5'], ['USB_LDO_3V3', '6'],
    ], ['62%', '38%']) + '''</div>
<div>''' + table(['Key half rail', 'Probe point'], [
        ['COMMS_3V3', '15'], ['COMMS_VBUS', '16'], ['VBACKUP_RTC', '9'], ['IR_PWR', '10'], ['IR_RX_PWR', '11'], ['KOLED_VCC', '12'],
    ], ['62%', '38%']) + '''</div>
<div>''' + table(['Dock half and chip boards', 'Probe point'], [
        ['DOCK_3V3', 'Dock 1'], ['PICO_3V3', 'Dock 2'], ['DOCK_VBACKUP', 'Dock 8'],
        ['STM32 board 3V3', 'Pin 40 to pin 19'], ['nRF board 3V3', 'Pin 40 to pin 19'], ['nRF board VBUS', 'Pin 18 to pin 19'],
    ], ['56%', '44%']) + '''</div>
</div>
<p><span class="ok">Pass:</span> nothing below about 100 Ω once the reading settles. The big capacitors charge first, so wait for the number to stop moving.</p>
<p class="note">Repeat this slide after the sockets and headers are soldered, and once more for COMMS_3V3, COMMS_VBUS and COMMS_RX after the nRF board is plugged in.</p>''',
          pills=('any',), notes='docs/bringup_plan.md stage 0 step 3. With a second set built later, the two carriers should read alike; a rail that differs is a fault.')

    slide('s0-isolation', 'STAGE 0 · NO POWER', 'Isolation checks', table(
        ['Check', 'Probe between', 'Pass'],
        [
            ['One-way buffer U9', 'U9 pin 1 and pin 3, each to TP_KGND', ('pass', '0 Ω on both')],
            ['Vault to Comms, supply', 'TP_V33 (2) and TP_C33 (15)', ('pass', 'Open')],
            ['Vault to Comms, USB', 'USB_5V (5) and TP_CVB (16)', ('pass', 'Open')],
            ['Vault to Comms, data', 'J_LA_K pin 1 (V_TX) and J_LA_C pin 3 (RX)', ('pass', 'Open, not a short')],
            ['Shared Key ground', 'TP_KGND (3) and TP_CGND (17)', ('pass', '0 Ω, as designed')],
            ['Key to Dock', 'TP_KGND (3) and TP_DGND_IR (Dock 5)', ('pass', 'Open')],
            ['STM32 board', 'BOOT0 (J4 pin 1) to GND, J4 open', ('pass', 'About 10 kΩ')],
            ['nRF board', 'Pin 18 (5V) and pin 40 (3V3)', ('pass', 'Open')],
            ['Cell holder BT101, no cell in', 'The contact that touches the cell face marked +, to the left pad of R_BT1', ('pass', '0 Ω. The other contact reads 0 Ω to Dock ground')],
        ], ['24%', '50%', '26%']) + '''
<p class="note">U9 is a second-source copy of the TI part. Its pin 1 (enable) and pin 3 (ground) must both sit on ground, or the one-way link does not work as designed.</p>''',
          pills=('any',), notes='docs/bringup_plan.md stage 0 steps 2, 4, 5 and 6. The cell holder row is an addition for hand assembly: a holder soldered the wrong way round would put the cell on the RTC backwards.')

    # ---------------------------------------------------------------- stage 1
    slide('p-aaa', 'STAGE 1 · CARRIER ALONE', 'First power: the AAA boost', '''
<p class="note">Carrier alone: no chip boards, no Pico, no OLED, no IR boards. With the STM32 socket empty, every switch on the board is off.</p>
''' + table(['Step', 'Do', 'Probe', 'Pass'], [
        ['1.1', 'Supply 1.2 V, limit 100 mA, into J_AAA (+ on the right pin). Watch the current while it starts', 'TP_V33 (2)', ('pass', '3.19 to 3.40 V, 3.27 nominal. Current settles well under 1 mA')],
        ['1.2', 'Scope the rail while you switch the supply on', 'TP_V33 (2)', ('pass', 'Rises once, no restart loop. Note the ripple')],
        ['1.3', 'Still on the AAA supply alone: meter on each switched rail', '15, 16, 10, 11, 12, then 5 and 8', ('pass', 'Under 10 mV each. USB_5V (5) and VBUS_SENSE (8) under 0.1 V')],
        ['1.4', 'Start again from 0.90 V. Then lower the supply slowly', 'TP_V33 (2)', ('pass', 'Starts cleanly. Note where the rail drops out')],
        ['1.5', 'Load TP_V33 with about 550 Ω, cut the supply, scope the rail', 'TP_V33 (2)', ('pass', 'Stays at 1.8 V or more for at least 15 ms')],
    ], ['7%', '44%', '18%', '31%']) + '''
<p><span class="warn">Above 3.6 V at step 1.1: stop.</span> That is the limit of both chips. Check R_FB1, R_FB2, R_FB5 and pin 1 of U3 before any chip board goes in.</p>
<p class="note">About 2.8 V on USB_5V at step 1.3 means U6 is not blocking: check which way round it sits.</p>''',
          pills=('any',), notes='docs/bringup_plan.md stage 1, steps 1.1 to 1.5. The 3.27 V comes from the 1.0 V reference of the TPS61099 and the 500 kΩ over 220 kΩ divider.')

    slide('p-usb', 'STAGE 1 · CARRIER ALONE', 'USB power and the hand-over', table(['Step', 'Do', 'Probe', 'Pass'], [
        ['1.6', 'Remove the AAA supply. 5 V into J1 through the USB power meter', '2, 15, 16, 4, 8', ('pass', 'TP_V33 about 3.3 V. TP_C33 and TP_CVB under 10 mV. BOOST_3V3 (4) under 0.1 V. VBUS_SENSE (8) about 2.5 V')],
        ['1.7', 'AAA supply at 1.2 V and USB together. Pull each one in turn, and try both plug-in orders', 'TP_V33 (2) on the scope', ('pass', 'No dip below 2.9 V on either pull. The source that was connected first keeps the load')],
        ['1.7', 'With both in: read the AAA input current and the voltage at J_AAA', 'J_AAA (1)', ('pass', 'J_AAA never rises above the supply setting. Write down the AAA current')],
    ], ['7%', '41%', '19%', '33%']) + '''
<p class="note"><b>What 1.6 proves:</b> USB power reaches the vault through U15, U4 and U6, nothing leaks to the Comms side, and U5 stops current flowing back into the boost.</p>
<p class="note"><b>What 1.7 is for:</b> the boost (3.27 V) and the regulator (3.3 V) are only about 30 mV apart, so the AAA keeps feeding the vault when USB is plugged in second. That is expected. The current you record here decides later whether the final Key needs a fix.</p>''',
          pills=('any',), notes='docs/bringup_plan.md steps 1.6 and 1.7. Repeat the 1.7 current reading later with the STM32 running (step 3.5).')

    slide('p-ovp', 'STAGE 1 · CARRIER ALONE', 'Over-voltage cut-off on USB', table(['Step', 'Do', 'Probe', 'Pass'], [
        ['1.8', 'JP_OVP open. Supply into J1 through a USB-C breakout, limit 100 mA. Ramp 5.0 to 6.5 V in 0.1 V steps', 'USB_5V (5)', ('pass', 'Follows the input, then drops to 0 V between 5.5 and 6.0 V (5.73 nominal). Returns when you ramp down')],
        ['1.8', 'JP_OVP closed. Same ramp', 'USB_5V (5)', ('pass', 'Drops out between 5.3 and 5.75 V (5.51 nominal)')],
        ['1.8', 'JP_OVP still closed. Plug in each charger and PC port you plan to use', 'USB_5V (5)', ('pass', 'Stays on with every one of them')],
        ['1.9', 'Hot plug: supply preset to 9 V, then 12 V. Then a PD trigger board at 9, 12, 15 and 20 V', 'USB_5V (5) on the scope, TP_V33 (2)', ('pass', 'Peak under 6.0 V, then 0 V. TP_V33 stays up from the AAA. Afterwards 5 V works again')],
    ], ['7%', '43%', '18%', '32%']) + '''
<p class="note"><b>Why two settings:</b> open, the cut-off sits 0.2 V above the 5.5 V rating of the two load switches. Closed, it comes down to about that rating, but a charger that idles above 5.25 V could then trip it. Your result picks the value for the final Key.</p>
<p class="note">The carrier's USB-C socket has 5.1 kΩ resistors on both CC pins, so a plain plug breakout is enough to feed it from the bench supply.</p>''',
          pills=('any',), notes='docs/bringup_plan.md steps 1.8 and 1.9. The 6.0 V peak limit is the absolute maximum of the TPS22919.')

    slide('p-plug', 'STAGE 1 · FIRST BOARDS IN', 'Plug in the STM32 board, then the Pico', table(['Step', 'Do', 'Probe', 'Pass'], [
        ['1.10', 'All power off. STM32 board into the U1 sockets, SWD header towards the top edge of the carrier. Repeat 1.1 and 1.3', '2, then 15, 16, 10, 11, 12', ('pass', 'TP_V33 unchanged. Current rises by a few mA. The switched rails still under 10 mV')],
        ['1.11', 'All power off. Pico into its sockets, USB end to the left. Hold BOOTSEL and plug its USB into a PC port', 'J_DOLED pin 2 (Dock 1)', ('pass', 'DOCK_3V3 3.25 to 3.35 V. The PC shows a drive named RPI-RP2')],
        ['Cell', 'Put the CR2032 into BT101', 'R_BT1 right pad (Dock 8)', ('pass', 'About +3 V against Dock ground')],
    ], ['7%', '45%', '18%', '30%']) + '''
<div class="two">
<div>
<p class="note"><b>Which way round:</b> the carrier prints SWD PLUG THIS END at the top of the U1 socket, ANTENNA THIS END at the top of the U2 socket and USB THIS END at the left of the Pico socket.</p>
</div>
<div>
<p class="note"><b>The Pico's USB has no over-voltage protection.</b> Feed it only from a PC port or a plain 5 V charger, and keep the Dock half under about 300 mA.</p>
</div>
</div>''',
          pills=('any',), notes='docs/bringup_plan.md steps 1.10 and 1.11. A blank STM32 leaves its pins floating, so the switched rails stay off.')

    # ---------------------------------------------------------------- stage 2
    slide('swd', 'STAGE 2 · FLASHING', 'Connect the probe and flash', table(
        ['Header', 'Pin 1', 'Pin 2', 'Pin 3', 'Pin 4', 'Pin 5'],
        [
            ['STM32 board, J3', '3V3, leave free', 'SWDIO', 'SWCLK', 'NRST', 'GND'],
            ['nRF board, J4', '3V3, leave free', 'SWDIO', 'SWDCLK', 'RESET', 'GND'],
            ['Pico, 3 pads', 'SWCLK', 'GND', 'SWDIO', '', ''],
        ], ['22%', '18%', '15%', '15%', '15%', '15%']) + '''
<div class="two">
<div>
''' + cmd('. .\\firmware\\tools\\knd_env.ps1', '.\\firmware\\tools\\knd_flash.ps1 key bringup -Rtt', '.\\firmware\\tools\\knd_flash.ps1 dock bringup -Dock pico', '.\\firmware\\tools\\knd_flash.ps1 comms bringup -Rtt') + '''
</div>
<div>
<p class="note"><b>First:</b> pull main and run knd_build.ps1 once, even if you have built before: the images changed several times, last on 22 December (clock adapter, Bluetooth, PIN limit). knd_flash.ps1 warns if your build is from another commit.</p>
<p class="note"><b>Dock:</b> hold BOOTSEL while plugging the Pico in, and always pass -Dock pico. The default builds for a different board.</p>
<p class="note"><b>Consoles:</b> the Key talks through the probe (RTT window). The Dock talks on its COM port: open it in PuTTY at any baud rate.</p>
<p class="note"><b>Keep a log:</b> knd_rtt.ps1 key -Log key_A.txt saves the session to a file.</p>
</div>
</div>''',
          pills=('any',), notes='docs/day_one_checklist.md B3 to B5. The Pi Debug Probe has no reset or power wire.')

    slide('selftest', 'STAGE 2 · KEY', 'The Key self-test, line by line', '''
<p class="note">Runs at every reset. The OLED shows SELFTEST PASS or the number that FAILED, LED_V on means all passed, and typing selftest runs it again. <b>With no clock fitted it shows 2 FAILED, the two RTC lines, and LED_V stays off.</b> That is expected.</p>
''' + table(['Line', 'What it checks', 'If it fails, look at'], [
        ['mcu', 'Chip ID reads 0x435', 'Wrong part, or the probe wiring'],
        ['vdda', 'Supply is 3.2 to 3.4 V', 'Boost, regulator, U5 and U6: back to stage 1'],
        ['aaa', 'Battery input reads 800 to 1650 mV', 'R_ADC, C_ADC, J_AAA polarity. Skipped on USB power'],
        ['trng', 'Two random blocks differ', 'The 48 MHz clock'],
        ['rtc_cfg · RTC', 'A clock answers and holds its settings. The line names it: adapter (RX8900) at 0x32 or RV-3028 at 0x52', 'Adapter: its five wires, R1, D1. Then R_I2C1, R_I2C2'],
        ['rtc_tick · RTC', 'The seconds counter advances', 'Adapter: flux at U1 on the INT side, then the joints of U1'],
        ['atecc', 'Secure element wakes, shows serial and lock state', 'Which way round U12 sits'],
        ['oled', 'Display answers at 0x3C; names its bus', 'Module pin order, JP_OI2C caps, Q_OLED'],
        ['buttons', 'No button reads as stuck', 'The button, its resistor and capacitor'],
        ['comms_off', 'COMMS_EN, USB_EN and PA9 are all LOW', 'Stop here and find the cause'],
        ['hall, flash, flash_ecc', 'Docked or not, flash write and verify, no flash errors', 'hall is information only'],
    ], ['20%', '42%', '38%']),
          pills=('rtc-part',), notes='docs/day_one_checklist.md B3. This image never locks the secure element. The firmware has been tested on a PC only, not yet on the chip. With U11 empty the two RTC lines fail with the message no clock chip at 0x52 (RV-3028) or 0x32 (RX8900 adapter). With the adapter the first self-test after power-up can pause for up to 3.5 s while the crystal starts. With an RV-3028, a failing rtc_tick points at U11 itself.')

    slide('vault', 'STAGE 2 · KEY', 'Key checks by hand', table(['Test', 'Type in the Key console, or do', 'Pass'], [
        ['V3 Buttons', 'btn, then press each button, long-press each, and Up with Down together', ('pass', 'One event per press, none repeated')],
        ['V4 Battery reading', 'adc with the supply at 0.90, 1.05, 1.20 and 1.50 V', ('pass', 'Within 20 mV of the meter at J_AAA')],
        ['V5 USB detect', 'Plug and unplug a cable in J1', ('pass', 'One event each time. Reads LOW on the AAA alone')],
        ['V6 I2C bus', 'i2c', ('pass', '0x60 (secure element), and 0x3C with the OLED in. With a clock also 0x32 (adapter) or 0x52 (RV-3028)')],
        ['V7, V8 Random, flash', 'trng, then flash erase, flash prog, flash time', ('pass', 'No errors. Write down the times')],
        ['V10 PIN stretching', 'pbkdf2 16384', ('pass', 'Write down the ms. Target about 1 s or less')],
        ['V11 Link held off', 'Logic analyzer on J_LA_K pins 1 and 2 while you reset and power-cycle', ('pass', 'V_TX is LOW whenever C_EN is LOW')],
        ['V12 OLED power', 'oled pwr 0, then oled pwr 1, with JP_KOLED open', ('pass', 'KOLED_VCC (12) under 10 mV off, about 3.3 V on')],
        ['V12 OLED bus', 'Power off, move both JP_OI2C caps to the I2C2 end, then oled bus', ('pass', 'Prints I2C2. No rebuild needed')],
    ], ['21%', '47%', '32%']) + '''
<p class="note">Nothing on this slide needs a clock.</p>''',
          pills=('any',), notes='docs/bringup_plan.md 4.1. V9, the torn flash write test (cut power during a write at least 20 times, no crash after reboot), is worth doing once the rest passes.')

    slide('rtc', 'STAGE 2 · RV-3028', 'If an RV-3028 is fitted later', '''
<p class="note"><b>U11 and U104 are empty for now, so this slide waits.</b> With the clock adapter, use the two slides before this one. The final Key takes only the RX8900, the final Dock takes either chip. From the factory the RV-3028 has its backup supply switched off. The self-test writes the settings once: on the Key (U11) the trickle charger is ON so the backup capacitors charge. <span class="warn">On the Dock (U104) it must stay OFF:</span> the CR2032 is not rechargeable.</p>
''' + table(['Test', 'Do', 'Pass'], [
        ['R1 Settings', 'rtc set, rtc fix, then power off and on and type rtc', ('pass', 'Time and settings survive. Clock output shows 0x40 (off)')],
        ['R2 Clock output', 'lse', ('pass', 'Prints LSE ready')],
        ['R3 Key battery swap', 'Charge 10 min or more. Pull the AAA with USB unplugged, wait 65 min, put it back. Note VBACKUP_RTC (9) at start and end', ('pass', 'Time still valid. Fail below 60 min')],
        ['R4 Dock coin cell', 'CR2032 in, Pico unplugged for 24 h', ('pass', 'Time kept, drift a few seconds a day at most')],
        ['R5 Dock clock from the PC', 'On the Dock COM port: TIME followed by the unix seconds, then TIME?', ('pass', 'Time set and read back')],
    ], ['22%', '50%', '28%']) + '''
<p class="note">R3 may fall short: the December review expects 20 to 45 minutes from these capacitors, not 65. Record what you measure; it is a design question, not a soldering fault.</p>''',
          pills=('rv3028',), notes='docs/bringup_plan.md 4.2. With the clock adapter, R2 is skipped (its clock output is tied off, and lse prints SKIP), RA4 takes the place of R3 and RA6 the place of R4; R5 works with either clock in the product image. PowerShell gives the unix time with [DateTimeOffset]::UtcNow.ToUnixTimeSeconds().')

    slide('oled-atecc', 'STAGE 2 · OLED AND SECURE ELEMENT', 'OLED modules and the secure element', table(['Test', 'Do', 'Pass'], [
        ['O1 Pin order', 'Before plugging a module in: read its pin labels against the socket', ('pass', 'GND, VCC, SCL, SDA. Many modules swap the first two')],
        ['O2 Picture', 'oled on the Key, oled test on the Dock', ('pass', 'Test pattern readable on both')],
        ['O3 Sleep current', 'µA meter across JP_VAULT (18), stop2. Three readings: module asleep with JP_KOLED closed, JP_KOLED open, no module. Then JP_KOLED open again with the caps on I2C2', ('pass', 'Write down all four. On I2C2 the open reading should be within 1 µA of no module')],
        ['E1 Wake', 'atecc, several times', ('pass', 'Every time a revision that ends in 03, an SN that starts with 0123, both lock values 0x55')],
        ['E2 Settings', 'atecc plan. It changes nothing', ('pass', 'planned 0x8aa5, and no line that says REFUSE')],
        ['E3 Random', 'atecc rand', ('pass', 'ffff0000 over and over is normal before the lock')],
        ['E4 PIN limit', 'Later, on a spare chip: slides %d to %d' % (page('atecc-spare'), page('atecc-cut')), ('stop', 'Never lock the chip on this carrier')],
    ], ['20%', '50%', '30%']) + '''
<p class="note"><b>What O3 decides:</b> if the sleeping module costs more than 3 to 5 µA, the final Key needs the power switch, and the I2C2 reading shows whether the OLED should get its own bus pins there.</p>''',
          pills=('any',), notes='docs/bringup_plan.md 4.3 and 4.4. atecc prints the revision, the serial number and the two lock values, and only when the checksum was right. 0x8aa5 is the check number of the planned settings: write down what the image shows, step 5 of the lock needs it. The hash (E3) has no command of its own; test P15 of the spare test compares it. The normal image cannot lock a chip.')

    slide('comms', 'STAGE 2 · NRF BOARD', 'The nRF board and the one-way link', '''
<p class="note">Power off, plug the nRF board into the U2 sockets with the antenna end at the top, repeat the short-circuit check on 15 and 16. Then, in the Key console:</p>
''' + table(['Test', 'Do', 'Pass'], [
        ['C1 Rail on', 'comms on', ('pass', 'TP_C33 (15) 3.2 to 3.35 V. TP_V33 (2) does not dip below 3.0 V')],
        ['C2 Rail off', 'comms off, scope TP_C33. Same with usb on and usb off on TP_CVB (16)', ('pass', 'Under 10 mV within 10 ms')],
        ['C3 Flash', 'Second probe on J4 of the nRF board: knd_flash.ps1 comms bringup -Rtt', ('pass', 'LED_C blinks 3 times. If protected: comms recover once, then flash again before you cut the Comms power')],
        ['C4 No back-feed', 'comms off, then pa9 high yes', ('pass', 'TP_C33 stays under 10 mV')],
        ['C5 Link', 'comms on, then ping 1000', ('pass', 'nRF console shows ok=1000 crc=0')],
        ['C7 Bluetooth', 'pair 0 123456, pair a phone with that code within 3 min, type hello', ('pass', 'KEY_N_DOCK shows up from 1 m away. hello appears on the phone')],
        ['C8 USB keyboard', 'Cable in J1. comms on usb, usb, type hello', ('pass', 'hello appears on the PC. With usb off the PC sees no device')],
    ], ['19%', '47%', '34%']) + '''
<p class="note">Keep hands and probe leads away from the antenna end during the Bluetooth tests. The next two slides test who can join and what is locked. When all pass, knd_flash.ps1 comms app puts the product image on the nRF board.</p>''',
          pills=('nrf',), notes='docs/bringup_plan.md 4.5 and day_one_checklist.md B5. The full C5 run is 100,000 frames with no checksum errors. C3: a newer nRF chip that is empty closes its debug port again at the next power-up, so flash an image right after comms recover. C7: since 22 December the Key is visible only while pairing is open, for 180 s, so the test goes straight to pair; ble 0 on a slot with no phone only gives the fast error blink of LED_C. Note the signal strength at 1 m if you use the nRF Connect app.')

    slide('dock', 'STAGE 2 · DOCK', 'The Pico as the Dock', '''
<p class="note">Flash the test image with -Dock pico and open the COM port. The banner shows the self-test. LED_D steady means passed, blinking means failed. <b>With no clock fitted it blinks: 2 FAILED, the two RTC lines.</b> That is expected.</p>
''' + table(['Line or test', 'What it checks', 'Pass'], [
        ['qspi_id, qspi_rw', 'The Pico\'s flash chip, and a write and read-back', ('pass', 'ID reads EF 40 15')],
        ['rtc_cfg · RTC', 'A clock answers and holds its settings', ('pass', 'Adapter: RX8900, backup 0x0c. RV-3028: trickle charger OFF')],
        ['rtc_tick · RTC', 'The seconds counter advances', ('pass', 'Advances by 1 s')],
        ['oled', 'Display on J_DOLED', ('pass', 'Found at 0x3C')],
        ['sd', '64 KB write, read and compare. Needs a FAT32 card', ('pass', 'Data matches')],
        ['buttons', 'SW_RST and SW_MSC', ('pass', 'None stuck. btn shows short and 1 s presses')],
        ['ir_idle', 'The IR comparator rests HIGH', ('pass', 'No stray bytes')],
        ['D3 BOOTSEL', 'Hold BOOTSEL while plugging in', ('pass', 'RPI-RP2 drive appears even with firmware on it')],
        ['D7 Storage', 'flash erase and flash prog on the staging area', ('pass', 'Data survives a power cut. Nothing below 0x1EC000 is touched')],
    ], ['22%', '48%', '30%']),
          pills=('rtc-part',), notes='docs/bringup_plan.md 4.6 and day_one_checklist.md B4. The Pico is the original 2 MB one; picotool info -a shows the flash size.')

    slide('sd', 'STAGE 2 · DOCK', 'microSD card socket', table(['Test', 'Do', 'Pass'], [
        ['S1 Card detect', 'Insert and remove a card', ('pass', 'One event per insert')],
        ['S2 Hot plug', 'Scope DOCK_3V3 (Dock 1) while you push a card in with the Dock running', ('pass', 'No reset. Write down the dip')],
        ['S3 Speed', 'sd init, then sd bench. First with JP_SDPU closed, then once with it open', ('pass', 'Every card starts. Note the fastest clock with no errors, and any card that needs the pull-ups')],
        ['S4 Files', 'sd write and sd read of a backup-sized file, 100 times, also on a nearly full card', ('pass', '100 of 100 match')],
        ['S5 Card pulled', 'Pull the card in the middle of a write', ('pass', 'Older files intact. The Dock reports it and retries')],
        ['S6 Large cards', 'A 64 GB card as it comes from the shop', ('pass', 'Rejected with a clear message')],
    ], ['20%', '50%', '30%']) + '''
<p class="note">Use an 8 to 32 GB card formatted FAT32 for normal work. Larger cards come as exFAT, which the Dock does not read by design.</p>
<p class="note">microSD writes are the biggest load on the Dock half, and all of it comes through the Pico's 3.3 V pin.</p>''',
          pills=('any',), notes='docs/bringup_plan.md 4.7. The backup file is 63,712 bytes.')
