"""Carrier base plate (19 December) and RX8900 clock adapter slides (22 December, they replace the PCF8563 ones)."""
from lib import slide, table, page, A


def key(sw, text):
    return '<div class="key"><div class="sw %s"></div><p>%s</p></div>' % (sw, text)


def build():
    # ------------------------------------------------------------ base plate
    slide('base', 'ASSEMBLY · BASE PLATE', 'A printed base plate under the carrier', '''
<div class="fig">
<div class="col w5">
<img src="%s" style="width:500px" alt="The printed base plate seen from above at an angle: a square tray with a low rim, a screw post in each corner, two more posts on the left edge, one in the middle and one on the right edge, and three plain rest posts. KEY SIDE, KND carrier v2 and DOCK SIDE are sunk into the floor.">
<img src="%s" style="width:500px" alt="The same base plate with the carrier board on it, shown as a green plate held by eight screws. The board sits on the posts, clear of the floor.">
</div>
<div class="txt">
<p class="note">The plate keeps the solder joints off the bench and holds the carrier flat when a chip board is pushed into its sockets. It is 104 × 104 × 8.4 mm, with a screw post under each of the eight M3 holes and a rest post under the middle of the STM32, nRF and Pico sockets. The board sits 6 mm above the floor.</p>
''' % (A['base_plate'], A['base_board']) + table(['Item', 'What to do'], [
        ['Print', 'printed/carrier_base/carrier_base.stl in the project files. PLA, floor down, no supports, the same settings as the rig parts. About 36 g, one plate per carrier'],
        ['Screws', '8 × M3 × 8 pan head, straight into the plastic. Nothing longer: the holes are closed at the bottom'],
        ['Which way', 'KEY SIDE and DOCK SIDE are sunk into the floor. The Key half goes over KEY SIDE'],
        ['Feet', 'Four shallow pockets underneath take 10 mm stick-on rubber feet'],
    ], ['16%', '84%']) + '''
<ul class="tight">
<li><b>First finish the soldering, the inspection and the wash.</b> The underside cannot be reached once the plate is on. Every probe point in this guide is on the top side.</li>
<li><b>Lay the board on without screws:</b> all eight holes line up, it does not rock, and no solder tail touches a post.</li>
<li><b>Turn each screw slowly</b> and stop when its head sits down. The thread is cut in plastic.</li>
</ul>
<p class="note"><span class="warn">Board off the plate before any hot air or hot plate work.</span> PLA goes soft near 60 °C. A short touch of the iron on a top-side pad is fine.</p>
</div>
</div>''',
          notes='Drawn on 19 December in mechanical/printed/scad/carrier_base.scad and checked against the carrier drill file: all eight holes match and no post touches a solder joint; the closest is 0.8 mm, next to the nRF socket. It has not been printed or test-fitted yet. The floor is 2.4 mm thick and the plate is 2 mm wider than the board all round. The screw holes are 2.7 mm, self-tapping. The longest solder tail is about 2 mm, so 6 mm of room is plenty. The three checks before the screws go in, and the remark about the iron, are additions of this guide.')

    # ------------------------------------------------------------ clock adapter
    K = 'STAGE 2 · CLOCK ADAPTER'

    slide('rtca-build', K, 'The clock adapter: build two', '''
<div class="fig">
<div class="col w5">
<img src="%s" style="width:500px" alt="Top view of the clock adapter board. The clock chip U1, with ten pads and no legs, is at the left with a yellow ring on its top right pad, pin 1, and a violet block just below that ring. Capacitor C1 is above it and C2 is at the top. The square INT hole in the middle has a blue box. The diodes D2 and D1 stand side by side right of it, each with a pink ring on its upper pad. SJ1, in a green box, is at the top right and R1 is below it. Five wire holes run along the bottom edge, named SCL, SDA, GND, VBK and 3V3 from left to right.">
''' % A['rtca_top'] + key('ring-y', '<b>Yellow ring</b> = pin 1 of U1, at the white dot')
          + key('f', '<b>Violet</b> = no flux may stay here, on the side of U1 that faces INT')
          + key('ring-p', '<b>Pink ring</b> = cathode of D1 and D2')
          + key('d', '<b>Green box</b> = SJ1, Key adapter only')
          + key('b', '<b>Blue box</b> = INT hole, only for step 3.6a') + '''
</div>
<div class="txt">
<p class="note"><b>Why:</b> U11 and U104 stay empty, and the final Key uses this same Epson RX8900 clock. The 14.0 × 11.0 mm board joins the carrier with five wires. Build one for each half. The crystal is inside the chip.</p>
''' + table(['Position', 'Part', 'Remember'], [
        ['U1', 'RX8900CE:UB3 clock, 3.2 × 2.5 mm, no legs', 'Pin 1 mark at the ring. Solder it first'],
        ['C1', '100 nF', 'Either way round'],
        ['C2', '1 µF', 'Either way round'],
        ['R1', '100 Ω', 'Either way round'],
        ['D1, D2', '1N4148W diode', 'Bar up, at the ringed pad'],
        ['SJ1', '0 Ω, or a blob of solder', ('stop', 'Key adapter only')],
    ], ['15%', '47%', '38%']) + '''
<p class="note"><b>U1 needs solder paste and hot air,</b> 260 °C at most: its pads are under the body. The other parts can go on with it or with the iron. Then clean with IPA and a brush. <span class="warn">No ultrasonic bath:</span> it can break the crystal.</p>
<p class="note"><span class="warn">Mark the two boards K and D with the paint pen.</span> A closed SJ1 on the Dock charges the coin cell, and a CR2032 is not rechargeable.</p>
<p class="note"><b>Not ordered yet.</b> Parts first, then the boards. Choose a lead-free finish: the low-temperature paste must not meet leaded solder. Files: clock_adapter/rx8900 in the project files. The ones in the folder above it are the old board.</p>
</div>
</div>''',
          notes='docs/bringup_plan.md section 4.2a (on main since 22 December, pull request 50). This board replaces the PCF8563 adapter of 19 December, which was never ordered; its old files still lie one folder up in clock_adapter, do not order those. LCSC numbers: U1 C46042255, C1 C14663, C2 C15849, R1 C22775, D1 and D2 C2099, SJ1 C21189. All were in stock at LCSC on 22 December; DigiKey had 56 of the clock chip. Check again at both on the day of the order. The circuit: 3V3 through R1 and D1 to the chip, VBK through D2 to the chip, SJ1 across D2, the same as on the final boards. Two test pads of the crystal sit on the short sides of U1 at pins 1 and 10, and Epson warns about leakage between them, so that side must be clean. Epson prints a pin 1 mark on the chip but its manual does not describe the shape, so look for it under the loupe. The lead-free finish is advice of this guide: the cheapest JLC finish is leaded tin, and with Sn42/Bi58 paste that makes a mix that melts near 96 °C. Marking the boards K and D is also an addition of this guide.')

    slide('rtca-key', K, 'Wire the adapter to the Key half', '''
<div class="fig">
<div class="col w6">
<img src="%s" style="width:600px" alt="The Key half of the carrier between the two socket rows of the STM32 board, seen from the top. The empty clock footprint U11 at the lower left is crossed out. Five coloured tags mark the pads for the wires: VBK on the lower pad of C_VB1 at the top left, SDA on the right pad of R_I2C2, SCL on the right pad of R_I2C1, 3V3 on the left pad of C_U11 and GND on the right pad of C_U11.">
<p class="note">The Key half from the top, between the socket rows of the STM32 board. Crossed: the empty U11.</p>
</div>
<div class="txt">
''' % A['rtca_key_map'] + table(['Hole', 'Solder the wire to', 'Then check with the meter'], [
        ['3V3', 'C_U11, left pad', '0 Ω to TP_V33 (2)'],
        ['VBK', 'C_VB1, lower pad', '0 Ω to C_VB4, lower pad (9)'],
        ['GND', 'C_U11, right pad', '0 Ω to TP_KGND (3)'],
        ['SDA', 'R_I2C2, right pad', '0 Ω to J_LA_K pin 5 (20)'],
        ['SCL', 'R_I2C1, right pad', '0 Ω to J_LA_K pin 4 (20)'],
    ], ['14%', '38%', '48%']) + '''
<p class="note">The holes are listed as they read from the right, seen from the part side. Numbers in brackets are the probe points of slides %d and %d. Also check that the 3V3 hole is not shorted to the GND hole.</p>
<p class="note"><span class="ok">SJ1 is fitted on this adapter.</span> The backup capacitors C_VB1 to C_VB4 then charge through it and carry the clock through an AAA swap.</p>
<p class="note"><b>Wire:</b> thin enamelled or wire-wrap wire, 20 to 30 mm. Power off, AAA out, STM32 board unplugged. Solder the carrier end first. A sixth wire, from INT, is only for step 3.6a: add it now if you want that test, the hole is hard to reach later.</p>
<p class="note"><b>Where it sits:</b> U11 is under the STM32 board. There are 15 mm between the socket rows and 8.5 mm of height, and the adapter is 14 mm wide: lay it flat on Kapton tape, parts up, or put it beside the sockets on longer wires.</p>
</div>
</div>''' % (page('probes'), page('probes-2')),
          notes='Landing pads from docs/bringup_plan.md section 4.2a, checked against the carrier netlist and placement file: C_U11 pad 1 is VAULT_3V3 and pad 2 is GND, R_I2C1 pad 2 is K_I2C_SCL, R_I2C2 pad 2 is K_I2C_SDA, C_VB1 pad 1 is VBACKUP_RTC. They are the same nets as U11 pads 7, 5, 3, 4 and 6, and they did not change with the new chip. The plan checks each wire against the U11 pad; the meter points in the table are on the same nets and are easier to touch, which is a choice of this guide. The wire length and the tip to add the INT wire early are suggestions. The far end of the INT wire goes to PC13, see the last adapter slide.')

    slide('rtca-dock', K, 'Wire the adapter to the Dock half', '''
<div class="fig">
<div class="col w6">
<img src="%s" style="width:600px" alt="The Dock half of the carrier around the empty clock footprint U104, seen from the top. U104 at the top left is crossed out. Five coloured tags mark the pads for the wires: 3V3 on the left pad of C_U104 and GND on its right pad, SCL on the right pad of R_DI2C1, SDA on the right pad of R_DI2C2 and VBK on the right pad of R_BT1.">
<div class="row">
<img src="%s" style="width:290px" alt="Back of the clock adapter board. It is printed with KND RTC ADAPTER, RX8900 I2C 0x32, SJ1: KEY = 0R, DOCK = OPEN, INT, v2 2026-12, and the hole names 3V3, VBK, GND, SDA and SCL from left to right.">
<p class="note">The back of the adapter repeats the rule for SJ1. From the back the holes read from the left: 3V3, VBK, GND, SDA, SCL.</p>
</div>
</div>
<div class="txt">
''' % (A['rtca_dock_map'], A['rtca_bottom']) + table(['Hole', 'Solder the wire to', 'Then check with the meter'], [
        ['3V3', 'C_U104, left pad', '0 Ω to J_DOLED pin 2, marked VCC (1)'],
        ['VBK', 'R_BT1, right pad (8)', ('stop', '1 kΩ to the + contact of the cell holder. 0 Ω means the wrong pad')],
        ['GND', 'C_U104, right pad', '0 Ω to TP_DGND_IR (5)'],
        ['SDA', 'R_DI2C2, right pad', '0 Ω to J_DOLED pin 4, marked SDA'],
        ['SCL', 'R_DI2C1, right pad', '0 Ω to J_DOLED pin 3, marked SCL'],
    ], ['12%', '34%', '54%']) + '''
<p class="note">Numbers in brackets are the Dock probe points of slide %d. Also check that the 3V3 hole is not shorted to the GND hole. The INT hole stays empty.</p>
<p class="note"><span class="warn">SJ1 stays empty on this adapter.</span> The CR2032 then feeds the clock only while the 3.3 V supply is off, and nothing flows back into the cell. The first test on the next slide proves it.</p>
<p class="note"><b>Before soldering:</b> Pico unplugged from USB and the coin cell out of its holder.</p>
<p class="note"><b>Where it sits:</b> U104 is in the open, below the OLED socket. Fix the adapter beside it with tape, parts up.</p>
</div>
</div>''' % page('probes-dock'),
          notes='Landing pads from docs/bringup_plan.md section 4.2a, checked against the carrier netlist and placement file: C_U104 pad 1 is DOCK_3V3 and pad 2 is DOCK_GND, R_DI2C1 pad 2 is D_I2C_SCL, R_DI2C2 pad 2 is D_I2C_SDA, R_BT1 pad 2 is DOCK_VBACKUP and its pad 1 goes to the cell. They are the same nets as U104 pads 7, 5, 3, 4 and 6, and they did not change with the new chip. The meter points are a choice of this guide, on the same nets. With SJ1 open the cell reaches the clock through D2 only.')

    slide('rtca-first', K, 'Clock adapter: first power', '''
<p class="note">Every image looks for an RV-3028 at 0x52 and then for this adapter at 0x32, so nothing has to be set. The firmware for this chip is on main since 22 December: pull main, run knd_build.ps1 and flash the test images as on slide %d.</p>
''' % page('swd') + table(['Test', 'Do', 'Pass'], [
        ['RA5 Dock cell is not charged', '<b>Do this first on the Dock.</b> CR2032 in, SJ1 empty. Meter on millivolts across R_BT1. Plug the Pico\'s USB in, then unplug it',
         ('pass', 'USB in: under 0.5 mV, either sign. USB out: about 0.7 mV, cell side positive')],
        ['', 'The meter shows volts while USB is in', ('stop', 'SJ1 is bridged. Unplug at once')],
        ['RA1 Supply, address', 'Power on, meter from the barred end of D1 to GND. Key: do this before the STM32 board goes in. Then i2c in each console', ('pass', '2.6 V or more, about 2.8 V expected. 0x32 is named RX8900, nothing at 0x52')],
        ['RA2 Self-test', 'Reset, read the self-test, then type rtc', ('pass', 'rtc_cfg: RX8900, ext 0x02, ctrl 0x40, backup 0x08 on the Key, 0x0c on the Dock. rtc_tick passes. rtc: NOT SET, and a temperature within 5 °C of the room')],
        ['RA3 Keeps the time', 'rtc set and the unix seconds. Restart the chip with the clock still powered: NRST (J3 pin 4) to GND for a moment on the Key, replug USB on the Dock with the cell in', ('pass', 'rtc shows the same time running on, and set. rtc_cfg does not say written now')],
    ], ['20%', '43%', '37%']) + '''
<p class="note"><b>The first self-test can pause for 3 s</b> while the crystal starts. A new clock counts up from 946684800, which is 1 January 2000, and stays NOT SET until you set it. <b>Under 2.6 V, or no 0x32:</b> check R1, D1 and the wires. <b>rtc_tick fails:</b> type rtc fix, then clean the violet spot of slide %d, then reflow U1.</p>''' % page('rtca-build'),
          pills=('adapter',),
          notes='docs/bringup_plan.md section 4.2a, tests RA1, RA2, RA3 and RA5; the plan lists RA5 fifth, this guide puts it first because it protects the coin cell. 0.7 mV across the 1 kΩ of R_BT1 is the 0.7 µA the clock draws from the cell. RA1 matters because a new chip ignores I2C below 2.3 to 2.5 V until the firmware has set it up once; 2.8 V is 3.3 V less one diode, an estimate. On the Key the barred end of D1 is the same net as VBACKUP_RTC (9), because SJ1 is fitted; measuring it before the STM32 board goes in is a tip of this guide, the adapter sits under that board. The Dock console adds a reminder to keep SJ1 open. PowerShell gives the unix time with [DateTimeOffset]::UtcNow.ToUnixTimeSeconds(). The RX8900 takes times from 2000 to 2099. The firmware has been tested on a PC only, not yet on the chips. The fix order in the last line is advice of this guide.')

    slide('rtca-more', K, 'Clock adapter: battery swap, accuracy, alarm', table(['Test', 'Do', 'Pass'], [
        ['RA4 Key battery swap', 'SJ1 fitted. Leave the Key powered for 10 min or more. Then, with USB unplugged, pull the AAA and put it back after 1 min. Repeat with 2, 3 and 5 min. Each time: read VBACKUP_RTC (9), then type rtc',
         ('pass', 'Write down the longest gap that leaves the time set. Expect 1.5 to 3 min. Under 1 min: check SJ1 and the VBK wire')],
        ['RA6 Accuracy', 'Set the time from the PC and compare after a week. On the Dock, leave USB unplugged for part of it', ('pass', 'Within 3 s after the week')],
        ['3.6a Alarm wire, optional', 'Key only. Wire from the INT hole to PC13, the top pin of the left header row of the STM32 board. Logic analyzer on it, rtc alarm 5. Stop with rtc alarm 0',
         ('pass', 'PC13 sits HIGH and goes LOW for 7.8 ms every 5 s')],
        ['3.6a Alarm wake', 'rtc alarm 10, then stop2, and touch nothing',
         ('pass', 'After about 10 s: woke: RTC alarm')],
    ], ['20%', '48%', '32%']) + '''
<div class="two">
<div><p class="note"><b>Battery swap:</b> the final Key keeps the same 88 µF. If a swap takes longer, the Key shows no 2FA codes until it has been docked again. <b>Accuracy:</b> about 10 s a month, against 3 s for an RV-3028.</p></div>
<div><p class="note"><b>Sleep:</b> about 0.7 µA more in step 3.1, 1.4 µA at most. <b>Not tested here:</b> a clock that stops counting locks the Key. The crystal is inside the chip, so it cannot be stopped at the bench. <b>lse</b> prints SKIP with this adapter.</p></div>
</div>''',
          pills=('adapter',),
          notes='docs/bringup_plan.md section 4.2a, tests RA4 and RA6, and step 3.6a of section 5. The 1.5 to 3 min estimate: 88 µF from about 2.9 V down to 1.6 V at 0.7 µA typical, 1.4 µA at most. Roshan accepted the short hold-up for the final Key on 22 December. 5 ppm is 3.0 s a week, and setting and reading by hand adds up to 1 s. RA7, the stopped clock test of the older adapter, is dropped; the rule itself is tested on a PC. The alarm wake is switched off in the product image. The chip pulls INT LOW for only 7.8 ms, so the text that rtc alarm prints always shows PC13 HIGH: use the logic analyzer. The test image keeps the pull-up of the STM32 on PC13 on while an alarm is set (changed 22 December, commit 9a17385), so no resistor is needed. If PC13 does not sit HIGH with an alarm set, the image is older than that. An RV-3028 pulses once, the RX8900 every 5 s until rtc alarm 0. Nothing here has run on real boards yet.')
