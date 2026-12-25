"""Start and assembly slides."""
import json
from lib import slide, table, page, A, DECK

G = json.load(open(DECK + '/img/groups.json'))
UNIT = {'100nF': '100 nF', '1uF': '1 µF', '10uF': '10 µF', '22uF': '22 µF, size 0805', '4.7uF': '4.7 µF',
        '100k': '100 kΩ', '1k': '1 kΩ', '10k': '10 kΩ', '4.7k': '4.7 kΩ', '0R': '0 Ω link', '470k': '470 kΩ',
        '30k': '30 kΩ', '220k': '220 kΩ', '5.1k': '5.1 kΩ', '2k': '2 kΩ', '68k': '68 kΩ', '100R': '100 Ω', '47k': '47 kΩ'}


def legend(name, extra=''):
    rows = []
    for letter, (val, parts) in G[name].items():
        rows.append('<div class="key"><div class="sw %s"></div><p><b>%s = %s</b> (%d): %s</p></div>'
                    % (letter.lower(), letter, UNIT[val], len(parts), ', '.join(parts)))
    return '\n'.join(rows) + extra


def build():
    # ---------------------------------------------------------------- start
    slide('kit', 'START · WHAT IS ON THE BENCH', 'Five boards and a Pico', table(
        ['Board', 'Paste and reflow, top side', 'Then solder by hand'],
        [
            ['Carrier, 100 × 100 mm', '117 parts, with the two clock chips left off for now. Key half above the isolation gap, Dock half below it', '30 sockets, headers, plugs and test pins'],
            ['STM32 board (U1), 21 × 51 mm', 'The STM32L431 and 8 small parts', 'Two 1×20 headers underneath, SWD header J3, BOOT0 pins J4'],
            ['nRF board (U2), 21 × 51 mm', 'The MDBT50Q module and 5 capacitors', 'Two 1×20 headers underneath, SWD header J4'],
            ['Key IR board, 40 × 26 mm', 'One LED (D1) and one receiver (Q1), looking out of the board edge', 'Side-entry cable plug J_IR'],
            ['Dock IR board, 40 × 26 mm', 'LED D101 and receiver Q101, looking straight up', 'Side-entry cable plug J_IR'],
            ['Raspberry Pi Pico', 'Nothing, it comes finished', 'Two 1×20 headers'],
        ], ['24%', '42%', '34%']) + '''
<p class="note">No board has surface-mount parts underneath, so every board is one stencil pass and one reflow. The only things that go on a bottom side are the header rows of the two chip boards. This guide assumes you build one set first; the bare boards left over are spares. Two extras come later: the printed base plate (slide %d) and the two clock adapter boards (slides %d to %d).</p>''' % (page('base'), page('rtca-build'), page('rtca-more')),
          notes='Counts come from the placement files and dnp.json in hardware/dev_board_mod. The carrier files list 119 fitted surface-mount parts and 30 through-hole parts; with U11 and U104 left empty (decided 19 December) 117 are placed.')

    slide('rules', 'START · BEFORE YOU TOUCH ANYTHING', 'Ten rules that protect the boards', '''
<div class="two">
<div><ol>
<li><b>Power off before you plug or unplug a board.</b> That means the AAA supply, USB on J1, the Pico's USB and the probes.</li>
<li><b>Mark pin 1 with a paint pen</b> on every board and socket. The sockets are not keyed.</li>
<li><b>Never put a Pico into the U1 or U2 socket.</b> With its USB in, it puts 5 V on the 3.3 V rail.</li>
<li><b>First power is always current-limited.</b> Note the current at every step. A jump is the first sign of a fault.</li>
<li><b>Never bridge the isolation gap</b> between the Key half and the Dock half. Key IR board to J_KIR, Dock IR board to J_DIR, never crossed.</li>
</ol></div>
<div><ol start="6">
<li><b>Debug probe: SWDIO, SWCLK and GND only.</b> Never connect its 3V3 pin.</li>
<li><b>Never set STM32 RDP Level 2. Never write nRF APPROTECT.</b> The first locks the chip for good, the second until a full erase.</li>
<li><b>The secure element lock is permanent.</b> The normal test image cannot do it. A spare chip goes first, and the chip on your first carrier is never locked.</li>
<li><b>BOOT0 pins J4 on the STM32 board stay open.</b> A jumper there starts the chip in its bootloader.</li>
<li><b>Write every reading down.</b> A step has passed only when its number is recorded.</li>
</ol></div>
</div>
<p class="note">One more for later: if you remove the 0 Ω link R_JMP_D to measure the Dock current, keep the meter or a jumper across JP_DOCK whenever the Pico runs.</p>''',
          dark=True, notes='From the ground rules in docs/bringup_plan.md. Test E4 locks a spare secure element with a separate image, on the PIN limit slides near the end. The plan names a loose chip or the one on a second carrier as the spare.')

    slide('roadmap', 'START · ORDER OF WORK', 'From bare boards to a working Key and Dock', table(
        ['Stage', 'What you do', 'Time in the plan', 'Slides'],
        [
            ['Assembly', 'Paste, place and reflow each board. Inspect. Then solder sockets and headers, and screw the carrier onto its base plate', 'Not timed', '%d to %d' % (page('asm-flow'), page('base'))],
            ['Stage 0', 'No power: shorts, isolation, jumper start positions', 'About 1 h', '%d to %d' % (page('probes'), page('s0-isolation'))],
            ['Stage 1', 'Power the carrier alone: AAA boost, USB path, over-voltage cut-off. Then plug in the STM32 board and the Pico', 'About 1 h', '%d to %d' % (page('p-aaa'), page('p-plug'))],
            ['Stage 2', 'Flash and test chip by chip: Key self-test, the clock adapter, OLED, secure element, nRF board, Pico, microSD', '10 min per self-test, 30 min for the first nRF tests', '%d to %d' % (page('swd'), page('sd'))],
            ['Stage 3', 'Sleep currents, the boot state of the security pins, and the lock while asleep', 'Not timed', '%d to %d' % (page('sleep'), page('sleep-lock'))],
            ['IR link', 'Build and check the printed test rig. Then the IR boards on their cables: levels, error rate, gap, timing', 'Not timed', '%d to %d' % (page('rig-parts'), page('ir-tune'))],
            ['Finish', 'Product images and the whole flow: setup, pair, backup, restore. Then the PIN limit, on a spare chip first', 'Not timed', '%d to %d' % (page('product'), page('record'))],
        ], ['12%', '54%', '22%', '12%']) + '''
<p class="note">Each stage protects the next one: the carrier is powered alone first, so a power fault cannot reach the STM32 or the nRF52840.</p>''',
          notes='Order and times from docs/day_one_checklist.md part B.')

    slide('late', 'START · MISSING PARTS', 'No clock chip for now, and a late nRF module', table(
        ['Missing', 'What to do now', 'Still runs', 'Has to wait'],
        [
            ['Clock chips U11 and U104 (RV-3028)',
             'Left empty on purpose: the chip costs about ¥250 now. Tape over their two stencil openings so the pads stay flat',
             'All of stage 0 and stage 1. Buttons, battery reading, OLED, secure element, flash, nRF board, Pico, microSD, IR link, sleep current',
             'Self-test lines rtc_cfg and rtc_tick show FAILED. The Key locks at every wake and shows no TOTP codes. The Dock cannot do a check-in'],
            ['nRF module (the whole nRF board)',
             'Build the nRF board when the module arrives. Nothing on the carrier changes',
             'Everything on the Key vault side and the whole Dock, including the IR link. C1, C2 and C4 also run on the empty socket',
             'C3 and C5 to C16, Comms idle current 3.3, Bluetooth and USB typing'],
            ['Spare secure element chips',
             'Order 3 to 5 loose ATECC608B and an adapter for each, slide %d' % page('atecc-spare'),
             'Everything else, with the test images and key app-dev',
             'The PIN limit (E4), and with it key app and a real vault'],
        ], ['17%', '25%', '31%', '27%']) + '''
<div class="row">
<p class="pill any">Runs without the RTC and the nRF board</p><p class="pill rtc">Needs the RTC</p><p class="pill nrf">Needs the nRF board</p>
<p class="note">Every test slide carries a label like these at the top right. RTC means a clock on that half, of either kind.</p>
</div>
<p class="note"><b>Two ways to a clock.</b> Now: the clock adapter, a small board on five wires with the Epson RX8900, the clock of the final Key, slides %d to %d. Later: an RV-3028 when it can be bought, slide %d. Take the adapter off first, then a small dot of paste on each of the 8 pads, pin 1 at the ring on the map, and hot air with low airflow until it settles.</p>''' % (page('rtca-build'), page('rtca-more'), page('rtc')),
          notes='Decided on 19 December: the boards are built with no clock chip for now, because the RV-3028 was quoted at ¥250 to ¥272 each. What runs without a clock is from docs/bringup_plan.md section 4.2a and the firmware: the Key locks when the clock cannot be read, and the Dock shows CLOCK NOT SET at a check-in. The firmware has not run on hardware yet, so treat the expected FAILED lines as a prediction. Taking the adapter off before an RV-3028 goes on is advice of this guide: two clocks on one bus has not been tested. Decided on 22 December: the final Key uses the RX8900 only and the final Dock has places for the RX8900 and the RV-3028, one fitted, so the adapter now carries the RX8900 instead of the PCF8563.')

    # ---------------------------------------------------------------- assembly
    def card(n, h, t):
        return '<div class="card"><p class="num">%s</p><h3>%s</h3><p class="body">%s</p></div>' % (n, h, t)
    slide('asm-flow', 'ASSEMBLY · THE SIX STEPS', 'Paste, place, check, reflow', '<div class="grid3">' + ''.join([
        card('1', 'Prepare', 'Take the paste out of the fridge an hour early and stir it. Wipe the boards with IPA. Sort the parts into cups labelled with the letters from the map slides.'),
        card('2', 'Paste', 'Tape spare bare boards around the board as a frame. Line the stencil up on the pads, hold it flat, one firm pass with the card at about 45°. Lift straight up.'),
        card('3', 'Place', 'Flat 0603 parts first, then the chips, then the tall parts: coil L1, buttons, USB-C, microSD socket, cell holder. Work from the middle outwards.'),
        card('4', 'Check', 'Before any heat: every ringed part against its pin 1 mark, all three red LEDs, and U5 against U6. They are the same part facing opposite ways.'),
        card('5', 'Reflow', 'Hot plate or hot air. The paste melts at 138 °C. Aim for 165 to 172 °C on the board and hold about 30 s after the last joint turns shiny. Cool it flat.'),
        card('6', 'Finish', 'Inspect under the loupe. Fix bridges with flux and wick. Solder the through-hole parts with lead-free wire, wash off the flux, mark pin 1.'),
    ]) + '''</div>
<p class="note">A good order: the IR boards first (two parts each, good practice), then the STM32 board, the carrier, and the nRF board last. Keep the IR parts and the nRF module sealed until the moment you place them.</p>''',
          notes='Assumes the Sn42/Bi58 low-temperature paste and the hot plate or hot-air station from the Taobao list. The 165 to 172 °C peak is the figure the hardware architecture document gives for this paste with the MDBT50Q.')

    slide('paste', 'ASSEMBLY · STENCIL AND PASTE', 'One stencil, four board outlines', '''
<div class="fig">
<div class="txt">
<ul class="tight">
<li><b>Paste one board at a time.</b> Tape over the neighbouring outlines so stray paste stays off them.</li>
<li><b>The two IR boards are pasted as the joined pair.</b> Snap them apart after reflow and file the stubs flush.</li>
<li><b>Some openings are for parts you leave off.</b> Paste there melts into a small dome and does no harm: R_KHYS and R_DHYS on the carrier, C8, C9, Y1, D1, R2, SW1 on the STM32 board, C6, C7, Y1, D1, R1, SW1 on the nRF board.</li>
<li><b>Fine pads:</b> USB-C J1, U9, U10, the STM32 and the nRF module. A thin bridge of paste usually pulls back when it melts. A pad with no paste does not fix itself: wipe and print again.</li>
<li><b>This paste is low-temperature.</b> Keep it cold. Never mix it with leaded solder, the mix melts near 96 °C. Its joints are more brittle than normal solder, so do not flex a board, and hold the USB-C socket when you plug a cable.</li>
<li><b>Hot plate size:</b> the carrier is 100 × 100 mm. A small plate suits the chip and IR boards; finish the carrier's edges with hot air if the plate is smaller than the board.</li>
</ul>
</div>
<img src="%s" style="width:700px" alt="The combined top-paste stencil: the carrier outline on the left with all its pad openings, the joined IR pair at the top right, and the STM32 board and nRF board outlines at the bottom right.">
</div>''' % A['stencil'],
          notes='The stencil picture is the combined top-paste Gerber from project files stencil/. Panel 172 × 120 mm.')

    slide('polarity', 'ASSEMBLY · WHICH WAY ROUND', 'How to read pin 1 and polarity', table(
        ['Part', 'Mark on the part', 'On the maps'],
        [
            ['Resistors, capacitors, coil L1', 'No polarity. Either way round. Every capacitor here is ceramic', 'Letter = value'],
            ['3-leg SOT-23 and 5-leg SC-70: Q2 to Q5, Q_OLED, Q102, U4, U13, U14, U105', 'Fit one way only: the legs are not the same on both sides', 'Yellow ring = pin 1'],
            ['6-leg SOT-23 and SC-70: D2, U15, U5, U6, U7, U8', 'Dot or dimple at pin 1. No dot: turn the part until its print reads normally, pin 1 is then bottom left', 'Yellow ring = pin 1'],
            ['Leadless chips: U3, U9, U10, U12', 'Dot on top at the pin 1 corner', 'Yellow ring = pin 1'],
            ['RTC: U11, U104. Left empty for now', 'Pin 1 mark on the metal lid. Check it under the loupe', 'Ring at the bottom left'],
            ['STM32 and nRF module', 'STM32: small round dimple at pin 1. Module: the end without the metal can is the antenna', 'Chip board slides'],
            ['Red LEDs: LED_V, LED_C, LED_D', 'Green mark on top = cathode end. Underneath, the arrow points to the cathode', 'Pink ring = cathode pad'],
            ['Cell holder BT101', 'The end marked + goes to the right-hand pad', 'Ring on the + pad'],
        ], ['34%', '48%', '18%']) + '''
<p class="note">Not sure about an LED? Use the meter's diode test: a red LED glows faintly with the red probe on its anode. An IR LED reads about 1.2 V that way and shows as a faint glow on a phone camera.</p>''',
          notes='LED marks checked against the Kento KT-0603R drawing; the pin 1 rings come from the placement files. The print-reads-normally rule is the usual convention for SOT and SC-70 parts; the datasheet top view is the final word.')

    slide('chips', 'ASSEMBLY · LOOK-ALIKES', 'Same package, different part', '''
<div class="two">
<div>''' + table(['Position', 'Part', 'Package'], [
        ['Q2, Q3, Q102', 'BSS138', 'SOT-23'],
        ['Q4, Q5, Q_OLED', 'AO3401A', 'SOT-23'],
        ['U4', 'XC6206, 3.3 V regulator', 'SOT-23'],
        ['U13', 'DRV5032, Hall sensor', 'SOT-23'],
        ['U5, U6', 'LM66100, ideal diode', 'SC-70, 6 legs'],
        ['U7, U8', 'TPS22919, load switch', 'SC-70, 6 legs'],
        ['U14, U105', 'TLV3201, comparator', 'SC-70, 5 legs'],
    ], ['34%', '40%', '26%']) + '''</div>
<div>''' + table(['Position', 'Part', 'Package'], [
        ['D2', 'SRV05-4, USB protection', 'SOT-23, 6 legs'],
        ['U15', 'ETA7014, over-voltage switch', 'SOT-23, 6 legs'],
        ['U3', 'TPS61099, boost', 'WSON-6, 2 × 2 mm'],
        ['U9', '74LVC1G125, one-way buffer', 'DFN-6, 1 × 1.5 mm'],
        ['U10', 'TS3USB221E, USB switch', 'UQFN-10'],
        ['U12', 'ATECC608B, secure element', 'UDFN-8, 2 × 3 mm'],
        ['U11, U104', 'RV-3028-C7, RTC. Empty for now', '8 pads, 3.2 × 1.5 mm'],
    ], ['24%', '46%', '30%']) + '''</div>
</div>
<p class="note"><span class="warn">Four different parts share the 3-leg SOT-23 shape, and two share each 6-leg shape.</span> Open one bag at a time, place all of that part, close the bag, then open the next. A BSS138 in an AO3401A position will not show up until the power tests.</p>''',
          notes='Parts and packages from the carrier BOM in hardware/dev_board_mod/exports/carrier.')

    slide('map-ics-key', 'ASSEMBLY · KEY HALF', 'Chips and LEDs on the Key half', '''
<div class="map">
<img src="%s" style="width:1280px" alt="Key half of the carrier seen from the top. Each chip has a cyan box and a yellow ring on its pin 1 pad. The two red LEDs have a pink ring on the cathode pad.">
<div class="legend">
<div class="key"><div class="sw ring-y"></div><p><b>Yellow ring = pin 1</b> of the chip in the cyan box</p></div>
<div class="key"><div class="sw ring-p"></div><p><b>Pink ring = LED cathode.</b> LED_V: cathode on the left. LED_C: cathode at the bottom</p></div>
<p class="note"><b>U5 and U6</b> are the same part, turned opposite ways: U5 pin 1 top right, U6 pin 1 bottom left.</p>
<p class="note"><b>U3</b> (boost): pin 1 at the lower right, towards C_BOUT.</p>
<p class="note"><b>U11</b> (RTC, left empty for now) and <b>U12</b>: pin 1 at the lower left.</p>
<p class="note"><b>U9</b> is the smallest part on the board, 1 × 1.5 mm. Pin 1 lower left.</p>
</div>
</div>''' % A['key_ics'],
          notes='Pin 1 positions are the Pad X / Pad Y columns of the carrier placement file, drawn onto the board preview.')

    slide('map-ics-dock', 'ASSEMBLY · DOCK HALF', 'Chips, LED and cell holder on the Dock half', '''
<div class="map">
<img src="%s" style="width:1280px" alt="Dock half of the carrier seen from the top. U104, U105 and Q102 have a yellow ring on pin 1, LED_D has a pink ring on its cathode pad, and the right-hand pad of the CR2032 holder is ringed.">
<div class="legend">
<div class="key"><div class="sw ring-y"></div><p><b>Yellow ring = pin 1.</b> U104 (RTC, left empty for now): lower left. U105: lower right. Q102 fits one way</p></div>
<div class="key"><div class="sw ring-p"></div><p><b>Pink ring = LED cathode.</b> LED_D: cathode on the left</p></div>
<p class="note"><b>Cell holder BT101:</b> the ringed pad on the right is +. The holder is polarised, so match its + end to that pad.</p>
<p class="note"><b>microSD socket J102</b> and the two buttons locate themselves on their pads. Solder the socket's shell tabs as well as its contacts.</p>
<p class="note">The Dock half has no USB socket of its own. The Pico brings power and USB.</p>
</div>
</div>''' % A['dock_ics'],
          notes='BT101 pad 1 is CR2032_POS in the carrier netlist; it is the pad at x = 96.9 mm.')

    slide('map-caps', 'ASSEMBLY · KEY HALF', 'Capacitors on the Key half', '''
<div class="map">
<img src="%s" style="width:1280px" alt="Key half of the carrier with every capacitor covered by a coloured box holding a letter: A for 100 nF, B for 1 µF, C for 10 µF and D for the larger 22 µF parts in two rows of four.">
<div class="legend">
%s
<p class="note">The eight 22 µF parts are the only 0805 size on the board. Everything else is 0603.</p>
</div>
</div>''' % (A['key_caps'], legend('key_caps')),
          notes='Generated from the carrier placement file and BOM. 25 capacitors on the Key half.')

    slide('map-res-a', 'ASSEMBLY · KEY HALF', 'Resistors on the Key half, part 1', '''
<div class="map">
<img src="%s" style="width:1280px" alt="Key half of the carrier with the common resistor values covered by coloured lettered boxes: A for 100 kΩ, B for 1 kΩ, C for 10 kΩ, D for 4.7 kΩ and E for 0 Ω links.">
<div class="legend">
%s
</div>
</div>''' % (A['key_res_a'], legend('key_res_a')),
          notes='The 0 Ω links R_JMP_V and R_JMP_C are removed later for the sleep-current readings.')

    slide('map-res-b', 'ASSEMBLY · KEY HALF', 'Resistors on the Key half, part 2', '''
<div class="map">
<img src="%s" style="width:1280px" alt="Key half of the carrier with the remaining resistor values covered by coloured lettered boxes, and a white crossed box on R_KHYS, which stays empty.">
<div class="legend">
%s
<div class="key"><div class="sw x"></div><p><b>Crossed box = leave empty:</b> R_KHYS</p></div>
<p class="note"><span class="warn">R_FB1, R_FB2 and R_FB5 set the 3.27 V rail.</span> A wrong value there can put more than 3.6 V on both chips, so check these three twice.</p>
</div>
</div>''' % (A['key_res_b'], legend('key_res_b')),
          notes='Boost output = 1.0 V × (1 + 500 kΩ / 220 kΩ) = 3.27 V with R_FB1 470 kΩ, R_FB2 30 kΩ and R_FB5 220 kΩ.')

    slide('map-dock-passives', 'ASSEMBLY · DOCK HALF', 'Resistors and capacitors on the Dock half', '''
<div class="map">
<img src="%s" style="width:1280px" alt="Dock half of the carrier with every resistor and capacitor covered by a coloured lettered box, and a white crossed box on R_DHYS, which stays empty.">
<div class="legend">
%s
<div class="key"><div class="sw x"></div><p><b>Crossed box = leave empty:</b> R_DHYS</p></div>
</div>
</div>''' % (A['dock_passives'], legend('dock_passives')),
          notes='22 fitted resistors and capacitors on the Dock half.')

    slide('tht', 'ASSEMBLY · BY HAND', 'Through-hole parts and jumper start positions', '''
<div class="two">
<div>
<h3>Solder after reflow</h3>
<ul class="tight">
<li><b>Six 1×20 sockets</b> for U1, U2 and the Pico. Plug a board with loose headers into each pair to hold them square while you solder.</li>
<li><b>Chip board headers go underneath.</b> Solder them while the board sits in the carrier's sockets, so they mate exactly.</li>
<li><b>J_KOLED, J_DOLED:</b> 1×4 sockets for the OLED modules.</li>
<li><b>J_AAA:</b> 2-pin JST. The + pin is the right-hand one, marked + on the board.</li>
<li><b>J_KIR, J_DIR:</b> 4-pin JST. Check your cable first, see the IR setup slide.</li>
<li><b>Pin headers:</b> J_LA_K, J_LA_D (1×8), J_LA_C (1×4), six 1×2 jumpers, JP_OI2C (2×3), nine single test pins.</li>
</ul>
</div>
<div>
<h3>Jumper caps at the start</h3>
''' + table(['Jumper', 'Start position'], [
        ['JP_OI2C', 'Both caps on the I2C1 end (pins 1 to 3 and 2 to 4)'],
        ['JP_OVP', 'Open (cut-off at 5.73 V)'],
        ['JP_SDPU', 'Closed'],
        ['JP_KOLED', 'Open'],
        ['JP_VAULT, JP_COMMS, JP_DOCK', 'Open. The 0 Ω links carry the current'],
        ['J4 on the STM32 board', 'Open, always'],
    ], ['42%', '58%']) + '''
</div>
</div>
<p class="note">When everything is soldered, mark pin 1 on each board and socket, then repeat the short-circuit check of stage 0: a socket is the easiest place to leave a bridge.</p>''',
          notes='Start positions from docs/bringup_plan.md stage 0 step 7. The printed carrier header jig of 12 December does not fit the v2 carrier.')

    U1G = json.load(open(DECK + '/img/u1_groups.json'))
    U2G = json.load(open(DECK + '/img/u2_groups.json'))

    def small_legend(g):
        return '\n'.join('<div class="key"><div class="sw %s"></div><p><b>%s = %s:</b> %s</p></div>'
                         % (k.lower(), k, UNIT.get(v[0], v[0]), ', '.join(v[1])) for k, v in g.items())

    slide('u1', 'ASSEMBLY · STM32 BOARD', 'The STM32 board (U1)', '''
<div class="fig">
<img src="%s" style="height:740px" alt="Top view of the STM32 board. The STM32 sits in the middle with a yellow ring at its top left corner for pin 1. Lettered boxes mark the capacitors and the resistor, and white crosses mark the parts left empty: C8, C9, Y1, D1, R2 and the reset button SW1.">
<div class="txt">
<div class="key"><div class="sw ring-y"></div><p><b>Pin 1 of the STM32 is top left</b> when the SWD header J3 is at the top. Find the small round dimple on the chip</p></div>
%s
<div class="key"><div class="sw x"></div><p><b>Crossed = leave empty:</b> C8, C9, crystal Y1, D1, R2, button SW1</p></div>
<p class="note"><b>By hand:</b> the two 1×20 headers underneath, SWD header J3 on top. J4 (BOOT0) can stay unfitted; if you fit it, never put a cap on it.</p>
<p class="note"><b>The STM32 has 48 legs at 0.5 mm.</b> Bridges after reflow: flux, then drag a clean iron tip outwards along the legs, or lift the extra solder with wick.</p>
<p class="note"><b>Check before plugging in:</b> BOOT0 (J4 pin 1) to GND reads about 10 kΩ. 3V3 (pin 40, top right) to GND (pin 19) is not a short.</p>
</div>
</div>''' % (A['u1_top'], small_legend(U1G)),
          notes='Left row runs 1 to 20 from the top (C13 at the top), right row 21 to 40 from the bottom, so 3V3 on pin 40 is at the top right.')

    slide('u2', 'ASSEMBLY · NRF BOARD', 'The nRF board (U2)', '''
<div class="fig">
<img src="%s" style="height:740px" alt="Top view of the nRF board. The MDBT50Q module sits at the top with its antenna end over the bare area and a yellow ring on its pin 1 pad at the top left. Lettered boxes mark the five capacitors and white crosses mark the parts left empty.">
<div class="txt">
<div class="key"><div class="sw ring-y"></div><p><b>The module's antenna end points to the top of the board,</b> over the area with no copper. Its pin 1 pad is ringed at the top left</p></div>
%s
<div class="key"><div class="sw x"></div><p><b>Crossed = leave empty:</b> C6, C7, crystal Y1, D1, R1, button SW1</p></div>
<p class="note"><b>Most of the module's pads are under its body,</b> so it needs the hot plate or hot air, not an iron. Do not press on its metal can while the solder is liquid.</p>
<p class="note"><b>By hand:</b> the two 1×20 headers underneath and SWD header J4 (3V3, DIO, CLK, RST, GND). The 2×8 header J3 is optional.</p>
<p class="note"><b>Check before plugging in:</b> pin 18 (marked 5V) to pin 40 (3V3) is open. 3V3 to GND (pin 19) is not a short.</p>
</div>
</div>''' % (A['u2_top'], small_legend(U2G)),
          pills=('nrf',),
          notes='The board has no USB socket or regulator of its own. On the carrier it gets 3.3 V only through the load switch U7.')

    slide('irboards', 'ASSEMBLY · IR BOARDS', 'The two IR boards', '''
<div class="two">
<div>
<img src="%s" style="width:620px" alt="Key IR board from the top. The LED D1 and the receiver Q1 sit at the bottom edge, which faces the Dock. A pink ring marks the cathode pad of D1 on the left and a yellow ring marks the collector pad of Q1 on the left. Holes for the 3 mm parts sit above them.">
<p class="note"><b>Key IR board. Fit one LED and one receiver.</b> Start with the two side-looking parts at the edge marked DOCK: D1 (VSMB2943) and Q1 (VEMT2023), domes facing out over the edge.</p>
<p class="note">Looking into the dome, the left leg is the cathode on D1 and the collector on Q1. 3 mm parts: LED long leg into A, receiver long leg into E.</p>
</div>
<div>
<img src="%s" style="width:620px" alt="Dock IR board from the top. The receiver Q101 is on the left with a yellow ring on its collector pad, and the LED D101 on the right with a pink ring on its cathode pad. The cable plug is at the bottom edge.">
<p class="note"><b>Dock IR board.</b> Both parts look straight up. D101 (VSMY2940): its cut corner is on the anode side, at the corner mark on the board. Q101 (VEMT2020): its cut corner is on the collector side, also at its corner mark.</p>
<p class="note">Pink ring = LED cathode pad (K). Yellow ring = receiver collector pad (C). Plug J_IR on both boards: side entry, pins S G K A.</p>
</div>
</div>
<p class="note"><span class="warn">These four parts take up moisture.</span> Open their bags just before placing and reflow them once.</p>''' % (A['irk_top'], A['ird_top']),
          notes='Polarity checked against the Vishay drawings for VSMB2943SLX01, VEMT2023SLX01, VSMY2940GX01 and VEMT2020X01. The second Key LED to compare, XYC-IR26C-LX4, goes on the same D1 pads of another Key IR board; check its polarity with the diode test.')

    slide('inspect', 'ASSEMBLY · INSPECTION', 'Look before you power', '''
<div class="two">
<div>
<h3>Under the loupe</h3>
<ul class="tight">
<li><b>Bridges</b> on U10, U9, U12, U3, the USB-C pins of J1, the STM32's legs and the edge pads of the nRF module.</li>
<li><b>Pin 1</b> of every ringed part, once more against the maps.</li>
<li><b>The three red LEDs</b> and the IR parts: cathode on the ringed pad.</li>
<li><b>0603 parts standing on one end</b> or lying off their pads.</li>
<li><b>Solder balls and splashes,</b> above all in the isolation gap and in the strip between the two chip sockets.</li>
<li><b>USB-C socket J1:</b> its four shell legs are soldered. They take the plugging force.</li>
</ul>
</div>
<div>
<h3>Fixes</h3>
<ul class="tight">
<li><b>Bridge:</b> flux, then wick or a clean iron tip.</li>
<li><b>Dull or grainy joint:</b> flux and reheat. Low-temperature joints look a little duller than normal ones; that alone is fine.</li>
<li><b>Chip turned the wrong way:</b> hot air, lift it straight up, clean the pads with wick, fresh paste, place again.</li>
<li><b>Leadless chip you cannot see under:</b> the meter decides. Stage 0 finds shorts, the power tests find open pins.</li>
</ul>
<p class="note">Wash off flux with IPA before measuring. Flux residue leaks a few microamps and spoils the sleep-current readings.</p>
<p class="note"><span class="warn">Do not use an ultrasonic cleaner.</span> It can break the quartz crystal inside the clock chip, the RX8900 on the adapter or an RV-3028.</p>
</div>
</div>''',
          notes='Inspection list from docs/bringup_plan.md stage 0 step 1, widened for hand assembly.')
