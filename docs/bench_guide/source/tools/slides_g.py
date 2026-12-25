"""PIN limit in the secure element: set up, lock and test a spare ATECC608B (docs/bringup_plan.md 4.4, E4; main since 22 December, pull request 53)."""
from lib import *

def cmd(*lines):
    return '\n'.join('<p class="cmd">%s</p>' % l for l in lines)

K = 'FINISH · PIN LIMIT'
SN = '&lt;serial&gt;'

def build():
    slide('atecc-spare', K, 'The PIN limit: a spare chip goes first', '''
<p class="note">The secure element (ATECC608B) counts the PIN tries itself. After 10 without a right PIN it stops answering. Its settings are <b>locked once and for good</b>, and so far they have only run on a simulated chip. So test E4 uses up a spare first, and the chip of a real Key comes last.</p>
<div class="fig">
<img src="%s" style="width:836px" alt="Wiring of a loose ATECC608B on an adapter to the STM32 board. 3V3 goes to pin 8, GND to pin 4, B7 is SDA and goes to pin 5, B6 is SCL and goes to pin 6. SDA and SCL each have a 4.7 kilo-ohm resistor to 3.3 V, and a 100 nF capacitor sits between 3.3 V and ground at the chip.">
<div class="txt">
<h3>Which chip</h3>
<p class="note"><b>Best: loose chips.</b> 3 to 5 ATECC608B-MAHDA-T (LCSC C17561150) and a UDFN-8 adapter for each. One or two get used up. Not a Trust type (TNGTLS, TFLXTLS): those arrive locked.</p>
<p class="note"><b>Or U12 of a second carrier.</b> If a test goes wrong, that carrier needs a new U12.</p>
<p class="note"><span class="warn">Never the chip on your first carrier.</span></p>
<h3>Wire a loose chip</h3>
<p class="note">On a breadboard, not on a carrier that has its own U12: both chips answer at 0x60. Pin 1 is at the dot. Feed 3.3 V from the bench supply, limit 50 mA, never 5 V. The probe goes on J3 as always: SWDIO, SWCLK, GND.</p>
<p class="note">Use a steady supply for the whole test, the bench supply or USB, not an old AAA.</p>
</div>
</div>''' % A['spare_wiring'],
          pills=('spare',),
          notes='docs/bringup_plan.md section 4.4, on main since 22 December (pull request 53). How the limit works: docs/security/atecc_try_limit.md. Chip pins from the carrier netlist (U12: 4 GND, 5 SDA, 6 SCL, 8 3.3 V, the pad underneath is ground too); 3V3, B7 and B6 are pins 40, 37 and 36 of the STM32 board, GND is pin 19. The adapter in the picture numbers its pins like the chip: check that with the meter on yours. The 50 mA limit is advice of this guide. Nobody has run the STM32 board on a breadboard yet; expect the self-test to fail for the missing OLED, clock and buttons, only the atecc commands matter here. With one carrier built, that is carrier A of the plan, and its chip stays unlocked.')

    slide('atecc-lock', K, 'Set up and lock the spare chip', table(['Step', 'Do', 'Pass'], [
        ['1 Normal image', 'knd_flash.ps1 key bringup, then knd_rtt.ps1 key -Log atecc_spare1.txt', 'The log file keeps everything'],
        ['2 Look', 'atecc', ('pass', 'Revision ends in 03, SN starts with 0123, LockValue and LockConfig 0x55')],
        ['3 Plan', 'atecc plan. It changes nothing. Compare the new bytes with section 3 of docs/security/atecc_try_limit.md', ('pass', 'planned 0x8aa5, and no line that says REFUSE')],
        ['4 Lock image', 'knd_build.ps1 -Only key -AteccLock, then knd_flash.ps1 key bringup-atecclock and type ATECCLOCK. Start the log again, type atecc', ('pass', 'The whole answer shows. No warning about another commit')],
        ['5 Lock settings', 'atecc setup config %s 8aa5' % SN, ('pass', 'OK the config zone is LOCKED, as planned')],
        ['6 Lock contents', 'atecc setup data %s. Takes about 11 s' % SN, ('pass', 'OK chip is set up: both zones LOCKED, factory key, 10 tries')],
    ], ['16%', '48%', '36%']) + '''
<p class="note"><span class="warn">Steps 5 and 6 are permanent.</span> The serial is the 18 characters after SN. You type it so that you cannot lock the wrong chip. 8aa5 is the check number of the plan from step 3: without it, or with another one, nothing is written.</p>
<div class="two">
<div><p class="note"><b>Stop and send the log to Claude</b> if the lock values are not 0x55, the plan says REFUSE, or the planned number is not 0x8aa5. In that last case the image is older or newer than this guide.</p></div>
<div><p class="note"><b>Step 7, only if the power fails in 5 or 6:</b> run the same command again. <b>It says This firmware does not fit this chip yet?</b> Lock no other chip, run the spare test on the next slide and send the log.</p></div>
</div>''',
          pills=('spare',),
          notes='docs/bringup_plan.md section 4.4, E4 steps 1 to 7, with the same step numbers. The scripts are in firmware\\tools. The normal image cannot lock a chip; the lock commands are only in the image built with -AteccLock, and the next normal build deletes it. knd_flash.ps1 warns when the images come from another commit than the one checked out; that warning can miss an old image, so the check number in step 5 is the real check. knd_flash.ps1 and knd_rtt.ps1 were changed on 22 December and have not been run on Windows since: step 4 types atecc first to see that the last lines of an answer show up. Step 6 also tests the chip: 10 answers, the 11th refused, and one hand-over to a test owner and back. It uses 54 counts on the simulated chip.')

    slide('atecc-test', K, 'Test the spare chip: read the last line', cmd('atecc sparetest %s' % SN) + '''
<p class="note">Step 8, still with the lock image. 27 tests in 1 to 2 minutes. Each prints PASS, FAIL, NOT TESTED or a value. It uses about 450 of the 2 million counts of the chip. If the power fails, run it again. Then read the last line:</p>
''' + table(['Last line', 'What it means', 'Do'], [
        [('pass', 'OK every test passed'), 'All 27 ran, none failed', 'Go on with the cut test, next slide'],
        ['NOT DONE', 'A test got no clear answer. That says nothing against the chip', 'Check the wires and run it again. Lock no other chip before it says OK'],
        ['... failed that are no hard stop', 'Something is off, but not the limit itself', 'Stop until the reason is found'],
        [('stop', 'HARD STOP: lock no real chip yet'), 'Maybe only the firmware has to change', 'Stop. Keep this chip'],
        [('stop', 'HARD STOP: lock no real chip with this plan'), 'The chip has a hole that the plan does not close', 'Stop. Keep this chip'],
    ], ['31%', '35%', '34%']) + '''
<div class="two">
<div><p class="note"><b>Step 9: send the log to Claude every time,</b> also when everything passed. The lines marked HAND at the end are for you: P17 is step 3 on every new chip, CUT is the next slide, the other four are optional.</p></div>
<div><p class="note"><b>Write down:</b> the serial, the counts for one HMAC in line P1 (1 is planned), and every hard stop. Hard stops are P1 to P8 with P6b and P8b, P13, P14 and P23 to P29. P28b and P28c only measure.</p></div>
</div>''',
          pills=('spare',),
          notes='docs/bringup_plan.md section 4.4, E4 steps 8 and 9; every test is explained in docs/security/atecc_try_limit.md section 8.2. In square brackets the log shows how the chip refused: 0f is not allowed, 01 is a wrong key, 03 means it could not read our packet, which is not a pass. P15 compares the hash of the chip with the STM32, that is test E3. At the end the chip has the factory key and 10 tries again. The results go into the row E4 spare chip of the results table in section 9 of the plan. Times and counts are from the simulated chip.')

    slide('atecc-cut', K, 'Cut test, then the real chip', '''
<div class="two">
<div>
<h3>Step 10: pull the power 30 times, spare chip only</h3>
<ol class="tight">
<li>Type <b>atecc cuttest</b>. It checks the chip, prints 8 digits and starts to count. Write the 8 digits down.</li>
<li>While it counts, cut the supply of the whole Key, not only of the chip. Use one supply, so that nothing else keeps it alive.</li>
<li>Power on, start the log again, type <b>atecc cuttest</b> and the 8 digits. It repairs the chip and counts again.</li>
<li>Do this about 30 times. <b>half written</b> in the line found: means you hit a write. If you never see it, cut more often.</li>
<li>Let the last run end by itself, about 3 minutes.</li>
</ol>
<p class="note"><span class="ok">Pass:</span> every start says OK slot 2 answers with the same 8 digits, the count never goes down, and the last run ends with OK 200 hand-overs.</p>
<p class="note"><span class="warn">slot 2 has CHANGED, or an ERR that comes again without a cut:</span> lock no real chip, keep this one, send the log.</p>
</div>
<div>
<h3>Step 11: only if the spare is U12 of a carrier</h3>
<p class="note">Flash key app and make a test vault. A wrong PIN shows 9 LEFT. The right PIN, then lock: 10 TRIES. Power off for a minute and unlock again. SETTINGS, WIPE ALL must show WIPED without KEEP WORDS.</p>
<h3>Step 12: the chip of the real Key</h3>
<p class="note">Only after OK every test passed, a good cut test, and a log that Claude has checked. Then steps 1 to 7 with its own log file. The check number must again be 0x8aa5. <b>No spare test and no cut test on this chip.</b></p>
<p class="note">Flash key bringup or key app afterwards, so that no board keeps the lock image.</p>
<p class="note"><b>Until step 6 is done on a chip,</b> key app shows CHIP / NOT SET UP at NEW VAULT and makes no vault. Your first carrier stays unlocked and uses key app-dev, which has no PIN limit from the chip.</p>
</div>
</div>''',
          pills=('spare',),
          notes='docs/bringup_plan.md section 4.4, E4 steps 10 to 12. The reason for the cut test: after a cut the firmware repairs a half-written slot with the help of another one, which works only if a cut never damages a second slot, and no data sheet promises that. Cutting only the chip is no real cut, because the I2C pull-ups still feed it. test owner in the line found: means the cut fell between two writes. Wear is small: at most 302 writes to one slot and about 32 counts for each start; the chip is made for 400,000 writes and 2 million counts. The normal image has atecc cuttest too, and it cannot lock anything. The advice to use one supply is from this guide: with USB and the AAA both in, pulling one does not cut the Key.')
