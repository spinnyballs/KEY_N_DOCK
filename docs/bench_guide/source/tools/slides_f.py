"""Slides for the security tests added to docs/bringup_plan.md on 22 December: V7a, C9 to C16, 3.6b."""
from lib import *

def cmd(*lines):
    return '\n'.join('<p class="cmd">%s</p>' % l for l in lines)

def build():
    slide('rng', 'STAGE 2 · KEY', 'The Key app and its random numbers', '''
<p class="note">Everything secret in the Key starts as a random number. The Key app mixes three sources, the STM32, the secure element and the chip's own ID, and tests them at every start. This needs the Key app, not the test image:</p>
''' + cmd('.\\firmware\\tools\\knd_flash.ps1 key app -Rtt') + table(['Test', 'Do', 'Pass'], [
        ['V7a First start', 'Read the start-up lines in the RTT window', ('pass', 'RNG self-test ok (fault 0), ATECC608B random counts: no')],
        ['V7a 20 resets', 'NRST (J3 pin 4) to GND for a moment, 20 times', ('pass', 'ok (fault 0) every time')],
        ['V7a No vault yet', 'Pick NEW VAULT once', ('pass', 'CHIP / NOT SET UP, before it asks for a PIN')],
        ['V7a Later, once', 'After the secure element of a Key is locked (E4, slide %d), before key app-release: flash key app again' % page('atecc-lock') + '', ('pass', 'counts: yes. A real Key must say yes')],
    ], ['20%', '46%', '34%']) + '''
<div class="two">
<div><p class="note"><b>Why no and NOT SET UP are right for now:</b> until its settings are locked for good, the secure element only gives a fixed pattern and counts no PIN tries. The Key then uses the numbers of the STM32 alone, which is fine on a test board.</p></div>
<div><p class="note"><span class="warn">FAILED instead of ok:</span> fault 1 is the random generator of the STM32 itself, the next request tries again. Faults 2 to 6 mean the numbers repeat or lean to one side. Write the number down.</p></div>
</div>
<p class="note">Then flash key bringup again: the next slides need the test image.</p>''',
          pills=('any',),
          notes='docs/bringup_plan.md test V7a, added 22 December. The boot line is printed by firmware/vault/target/stm32l431/main.cpp; the fault numbers are in firmware/vault/include/knd/vault/entropy.hpp: 1 the TRNG reported an error, 2 the same byte too often in a row, 3 one byte too often in a window, 4 too many ones or zeros, 5 a bit that never changes, 6 the same bytes over again. If the test fails, the Key refuses everything that needs a new number: setup, new passwords, pairing. The release image has no RTT window, so the check for counts: yes has to happen before it. The lock of the secure element (E4) is permanent; the normal test image cannot do it. Since pull request 53 the Key checks the secure element before the PIN and the 24 words, so on an unlocked chip NEW VAULT stops at once; before, setup failed at its very end. Nothing here has run on real boards yet.')

    slide('ble', 'STAGE 2 · NRF BOARD', 'Bluetooth: who can see and join the Key', '''
<p class="note">Test images on both chips, comms on, and C7 passed, so phone A is paired in slot 0. Phone B is a stranger. The test sheets name the menus of the Key app: PAIR HOST is pair here, slot 1 is ble 0.</p>
''' + table(['Test', 'Do', 'Pass'], [
        ['C9 Reconnect time', 'comms off, comms on, ble 0, and type hello straight after. 20 times per host, on a phone and on a PC', ('pass', 'hello arrives every time. Write down the middle and the longest time. After 8 s the text is dropped')],
        ['C10 Hidden', 'Bluetooth off on phone A, then ble 0. Look with phone B: its Bluetooth settings, then the nRF Connect app with its filters off', ('pass', 'Settings lists nothing. The app shows at most one advert with no name, at a new address after each power-up. CONNECT never works')],
        ['C11 Private addresses', 'C9 with a recent iPhone or Android phone and a Windows PC. Once more than 15 min after pairing, once with all four slots paired', ('pass', 'All reconnect, and the host still lists KEY_N_DOCK')],
        ['C12 No way in', 'ble 0, forget the Key on phone A, try to pair again. Then ble 3 with nothing paired there', ('pass', 'Never pairs, types nothing. Empty slot: LED_C blinks fast at once')],
        ['C13 One try', 'pair 0 123456 three times: a wrong code on the phone, then the right one, then leave it alone', ('pass', 'Wrong: thrown out, LED_C blinks fast, name gone. Right: LED_C stays on. Alone: gone after 180 s')],
    ], ['18%', '45%', '37%']) + '''
<p class="note"><b>Forget the old KEY_N_DOCK entry on a phone before you pair it again.</b> Each pairing gives the slot a new identity, so the old entry is dead. A phone sits in one slot only, so four slots need four hosts.</p>''',
          pills=('nrf',),
          notes='docs/bringup_plan.md tests C9 to C13, added or reworded on 22 December. The plan describes them with PAIR HOST in the Key app; this slide uses the commands of the test image, which send the same frames: pair is PAIR HOST, ble is choosing a slot. With the Key app: SETTINGS, OUT: BLE1, PAIR HOST. C9: the plan also wants the time from connecting to encrypted, which should stay under 1.5 s because the nRF cuts a link that takes longer than 3 s; the 8 s the nRF keeps text waiting must stay clear of the longest time. C10: the advert also carries no service and no discoverable flag. C11: if only hosts with changing addresses fail, suspect the resolving list in ble_hid.c. This has run in a Bluetooth simulation on a PC, not on real boards.')

    slide('comms-lock', 'STAGE 2 · NRF BOARD', 'nRF board: flash lock, saved pairings, release image', table(['Test', 'Do', 'Pass'], [
        ['C14 Program is read-only', 'Flash the special test image (see below). comms off, comms on, then read the nRF window: knd_rtt.ps1 comms', ('pass', 'flash test: write ignored, PASS. Or it stops right after writing, also a pass. WROTE CODE FLASH is a fail')],
        ['C15 Pairings stay', 'key app-dev on the Key. Pair a phone with PAIR HOST, power off for a minute, type a password to it', ('pass', 'Reconnects without pairing again')],
        ['C15 A wipe clears them', 'SETTINGS, WIPE ALL. Set up again and use the slot. Do it once more and pull the battery while the screen still hangs on YES', ('pass', 'The slot is empty: LED_C blinks fast. Also after the pulled battery: the next start finishes the wipe')],
        ['C16 Release image, once', 'Key test image back on, comms on. Flash comms bringup, then comms app-release. comms off, comms on, and try to connect the probe', ('pass', 'Works like the app image. The probe cannot read the chip')],
        ['C16 And back', 'comms recover, then comms bringup at once, without cutting the Comms power. Then comms off, comms on', ('pass', 'The probe connects again. Write down the build code of the chip (INFO.VARIANT)')],
    ], ['20%', '45%', '35%']) + '''
<div class="two">
<div><p class="note"><b>The C14 image</b> is the test image built with CONFIG_KND_FLASH_TEST=y. The build script does not make it: ask Claude for the file, copy it over firmware/out/comms/knd_comms_bringup.hex and flash comms bringup. Put the normal file back afterwards.</p></div>
<div><p class="note"><span class="warn">C16 is the one planned exception to rule 7 of slide %d.</span> The release image closes the debug port of the nRF. comms recover opens it, but erases the program and all pairings. Only on a chip you may erase, never on the STM32.</p></div>
</div>''' % page('rules'),
          pills=('nrf',),
          notes='docs/bringup_plan.md tests C14 to C16, added 22 December. comms app-release is short for .\\firmware\\tools\\knd_flash.ps1 comms app-release, and so on. The nRF must be powered while you flash it: comms on in the Key test image. C14 build, in an nRF Connect SDK shell: west build --no-sysbuild -b knd_comms_reva firmware/comms/zephyr -d firmware/build-comms-flashtest -- -DEXTRA_CONF_FILE=bringup.conf -DCONFIG_KND_FLASH_TEST=y. Afterwards the normal image must still flash as usual. C16 starts from comms bringup on purpose, so the lock has to work from the open setting: UICR.APPROTECT at 0x10001208 reads 0xFFFFFF5A on a newer chip, 0xFFFFFFFF on an older one. FICR INFO.VARIANT matters because older and newer chips are locked in different ways. An empty newer chip closes its port at the next power-up, so flash an image right after comms recover. The STM32 lock (RDP 2) is different: that one is permanent.')

    slide('sleep-lock', 'STAGE 3 · SLEEP', 'An open vault locks while the Key sleeps', '''
<p class="note">A Key that falls asleep with its vault open wakes itself to lock it. The µA meter across JP_VAULT (18) shows this, not to scale:</p>
<img src="%s" alt="Current over 4 minutes: display on until 30 s, asleep with the vault open until 2 min, one short pulse, then asleep and locked" style="width:1728px">
''' % A['sleep_line'] + table(['3.6b', 'Do', 'Pass'], [
        ['The timer alone', 'Test image: stop2 10, then stop2 100, and touch nothing', ('pass', 'woke: timer after 9.7 to 10.4 s, and after 97 to 104 s. sleep timer: ran out')],
        ['The real thing', 'key app-dev. Vault open, no magnet, Comms off. Wait 4 min', ('pass', 'Display off at 30 s, one pulse at 2 min, ± 4 s')],
        ['The log', 'After the 4 min press a button, then read the RTT window', ('pass', 'lock due in about 90000 ms: sleep timer set. Then woke by the sleep timer: vault locked')],
        ['A short press', 'Run it again and tap a button once at about 1 min', ('pass', 'Display stays dark. Locks at 2 min, or at this press with no clock fitted')],
    ], ['16%', '43%', '41%']) + '''
<p class="note"><b>With no clock fitted the PIN screen proves nothing,</b> because then any wake locks the Key: go by the pulse and the log. <span class="warn">No pulse, or pulse after pulse,</span> is a fault. With a clock, two or three within the last few seconds are fine.</p>''',
          pills=('any',),
          notes='docs/bringup_plan.md step 3.6b and the text below the table, added 22 December. The timer is LPTIM1 on the internal 32 kHz oscillator of the STM32, so no clock chip is needed. Over the whole temperature range the 100 s sleep can take 94 to 109 s. The sleep level before the pulse is about 0.1 to 0.5 uA higher than after it, because the oscillator and the timer run (estimate). The probe cannot read a chip that is in STOP2, so wait and then wake it. No pulse at all means the timer did not start: then the Key must have locked at 30 s already, and the log says sleep timer FAILED. Tested on a PC only so far.')
