"""IR test rig slides: what to print (PLA), how to build it, checks, settings, other set-ups."""
from lib import slide, table, page, A


def plist(items):
    return '<div class="plist">' + ''.join('<p><b>%s</b>&nbsp; %s</p>' % it for it in items) + '</div>'


def build():
    K = 'IR LINK · TEST RIG'

    slide('rig-parts', K, 'The IR test rig: what to print', '''
<div class="fig">
<img src="%s" style="width:770px" alt="Exploded view of the printed IR test rig with twelve numbered parts. The grey base plate at the bottom has two towers at the back and two rails. The blue Dock holder with the Dock IR board stands at the back, its four screws entering from behind. The orange Key holder with the Key IR board lies in front of it, its four screws entering from the top. A yellow gap bar lies between them and a grey clamp bar with two screws sits at the front.">
<div class="txt">
<p class="note">The rig holds the two IR boards face to face at a set gap, offset and tilt. The files are in ir_frame_stl_v2.zip in the project files, each one already lying the way it prints.</p>
<div class="two">
<div>''' % A['rig_exploded'] + plist([
        ('1', 'base'), ('2', 'dock_tray'), ('3', 'Dock IR board'), ('4', 'dock_lid'),
        ('5', '4 screws M3 × 12'), ('6', 'key_tray'),
    ]) + '''</div>
<div>''' + plist([
        ('7', 'Key IR board'), ('8', 'key_lid'), ('9', '4 screws M3 × 8'),
        ('10', 'one of the gap_bars'), ('11', 'clamp_bar'), ('12', '2 screws M3 × 12'),
    ]) + '''</div>
</div>
<p class="note"><b>Print in black PLA:</b> 0.4 mm nozzle, 0.2 mm layers, 4 walls, 30 %% infill, no supports.</p>
<p class="note"><b>gap_bars and side_strips at 0.1 mm layers.</b> Their thickness is the measurement and it builds up in layers: at 0.2 mm a 1.5 mm bar comes out at 1.4 or 1.6.</p>
<p class="note"><b>Screws:</b> M3 pan head, 4 × 8 mm and 6 × 12 mm. They cut their own thread in the 2.7 mm holes, no nuts.</p>
<p class="note"><b>Also in the zip, for later runs:</b> side_strips, tilt_bar_5, tilt_bar_10, dock_lid_window, key_lid_3mm, dock_shim_3mm, key_upright, key_carriage. Slides %d and %d.</p>
<p class="note"><b>For a test fit before the real boards:</b> ir_key_board_test.stl and ir_dock_board_test.stl, next to the zip.</p>
</div>
</div>''' % (page('rig-settings'), page('rig-options')),
          notes='mechanical/printed/README.md, section "IR frame for the cabled IR boards". Drawn 17 December, not printed yet. The README names black PETG; the settings are carried over to PLA unchanged. The 0.1 mm layer advice for the bars and strips is an addition of this guide: the bars are 1.5, 2.5, 3.5, 4.5, 6.5 and 9.5 mm thick and the strips 4.9 to 8.9 mm, all measured in the layer direction. The base plate is 84 × 69 mm.')

    def step(pic, alt, head, items):
        return '''<div class="col">
<img src="%s" style="width:450px" alt="%s">
<h3>%s</h3>
<ul class="tight">%s</ul>
</div>''' % (A[pic], alt, head, ''.join('<li>%s</li>' % i for i in items))

    slide('rig-build', K, 'Build the rig in three steps', '''
<div class="grid3">
''' + step('rig_step_dock', 'The Dock holder taken apart: the blue tray at the back with four screws entering from behind, the Dock IR board in the middle with its cable plug at the top, and the lid with two square windows in front.',
           '1 · Dock holder', [
               'Dock IR board into dock_tray, parts facing out. The pin in the tray sits in the notch of the board.',
               'dock_lid on top: LED and receiver each look through a window, the plug sits in the cut-out.',
               '4 × M3 × 12 from the back, through the tray into the thick corners of the lid.',
           ]) + step('rig_step_key', 'The Key holder taken apart: the orange tray at the bottom, the Key IR board above it with its cable plug at the back, the lid above the board and four screws entering from the top.',
                     '2 · Key holder', [
               'Key IR board into key_tray, parts up, plug at the tail. The pin sits in the notch. The edge marked DOCK sticks out 6 mm.',
               'key_lid on top, its tongue between the LED and the receiver.',
               '4 × M3 × 8 from the top.',
           ]) + step('rig_step_done', 'The finished rig. The Dock holder stands in the two towers at the back with its cable plug pointing up. The Key holder lies in front of it between the rails with a yellow strip on each side and the yellow gap bar between it and the Dock holder. The grey clamp bar runs across the tail of the Key holder.',
                     '3 · On the base', [
               'Slide the Dock holder into the grooves of the two towers from above, plug up.',
               'Key holder between the rails, optics toward the Dock, a strip marked 7 on each side.',
               'Gap bar on its edge against the stop. Push the Key holder up to it. Then clamp_bar over the tail, 2 × M3 × 12.',
           ]) + '''
</div>
<p class="note"><span class="warn">Only cold boards go into the holders.</span> Both lids press only on the strips marked CLAMP. Stop turning when the screw head sits down: the thread is cut in plastic.</p>''',
          notes='Order from mechanical/printed/README.md: screw the Dock board into its holder first, then slide the holder into the towers. The pins stop a board going in the wrong way round: on the left edge of the Key board, on the right edge of the Dock board. There is 3 mm of room under each board for the solder joints of the plug.')

    slide('rig-checks', K, 'Check the rig before the first run', table(['Check', 'How', 'Pass'], [
        ['1 Plastic blocks IR', 'Print a flat about 1 mm thick from the same spool. Point a TV remote through it at a phone camera', ('pass', 'No blink through the flat. If it shows: paint the lid ribs and the faces round the optics matte black')],
        ['2 Bars and strips', 'Calipers on every gap bar and side strip', ('pass', 'Bar: its number + 1.5 mm. Strip: its number less 0.1 mm. Within 0.1 mm, or write the real size on it')],
        ['3 Board fit', 'Stand-in boards first, then the real ones. File the break-off stubs of the IR boards flush', ('pass', 'Drops in without force, one way round only. Lid on: the board cannot be pushed about')],
        ['4 Dock lenses', 'Look along the face of dock_lid', ('pass', 'Both domes stand about 0.4 mm proud of the lid')],
        ['5 Aim', 'Bar 3 in. Look from above and from the side', ('pass', 'Key LED D1 faces Dock receiver Q101, Dock LED D101 faces Key receiver Q1, at the same height')],
        ['6 Zero', 'Bar 0 in, clamp. Feeler gauge between the edge of the Key board and the tips of the domes', ('pass', '0 to 0.2 mm. Write it down and add it to every gap')],
        ['7 Repeat', 'Take the Key holder out and set bar 0 again, three times', ('pass', 'The same feeler reading each time')],
    ], ['17%', '45%', '38%']) + '''
<p class="note"><span class="warn">PLA goes soft near 60 °C.</span> Keep the rig away from the hot plate, the hot air and the iron, let a soldered board cool before it goes in, and keep the rig out of the sun. PLA also cracks sooner than PETG: turn the screws slowly, never force a board past the pin, and slacken the clamp bar when you stop for the day.</p>''',
          notes='Checks 1, 3, 4 and 6 follow mechanical/printed/README.md: the filament test, the stand-in boards ir_key_board_test.stl and ir_dock_board_test.stl, the dome tips 2.77 mm above the Dock board against a 2.4 mm lid, and the feeler gauge check of the 0 mm setting (printed parts can be 0.1 to 0.2 mm off). Checks 2, 5 and 7 and the PLA care note are additions of this guide. Check 5 was confirmed in the placement files: Key D1 and Dock Q101 both sit at x = 12.5 mm, Key Q1 and Dock D101 at x = 27.5 mm. For check 1, first make sure the camera sees the remote with nothing in between; a front camera usually shows infrared better.')

    slide('rig-settings', K, 'Set gap, offset and tilt', '''
<div class="fig">
<div class="col">
<img src="%s" style="width:500px" alt="The rig from above with six numbered points. The Dock holder is at the top, the Key holder in the middle and the clamp bar at the bottom. 1 marks the gap bar between the two holders, 2 and 3 the side strips right and left of the Key holder, 4 the clamp bar, 5 the right pair of optics and 6 the left pair.">
<img src="%s" style="width:500px" alt="The rig from above with a tilt bar in place of the gap bar. The Key holder sits turned by 10 degrees in front of the Dock holder, with no side strips.">
</div>
<div class="txt">
<p class="note"><b>Top picture:</b> 1 gap bar · 2 and 3 side strips · 4 clamp bar · 5 Key LED D1 into Dock receiver Q101 · 6 Dock LED D101 into Key receiver Q1. <b>Lower picture:</b> tilt_bar_10 in place of the gap bar.</p>
''' % (A['rig_top'], A['rig_tilt']) + table(['Setting', 'How', 'Values'], [
        ['Gap', 'Loosen the clamp bar. Stand the gap bar on its edge against the stop, push the Key holder against it, tighten', '0, 1, 2, 3, 5, 8 mm'],
        ['Sideways offset', 'Change the two side strips. A pair always adds up to 14. The Key moves toward the thinner strip', '7 + 7 centred · 6.5 + 7.5 is 0.5&nbsp;mm · 6 + 8 is 1&nbsp;mm · 5 + 9 is 2&nbsp;mm'],
        ['Tilt', 'tilt_bar_5 or tilt_bar_10 in place of the gap bar, no side strips. Turn the bar over to tilt the other way', '5° or 10°, at a 5 mm gap in the middle'],
    ], ['18%', '46%', '36%']) + '''
<p class="note"><b>What the gap means:</b> from the edge of the Key board to the tips of the Dock domes. The lenses of the surface-mount Key parts sit about 0.4 mm behind that edge, so the lens to lens distance is the gap plus 0.4 mm.</p>
<p class="note"><b>Write down with every run:</b> bar number, strips, tilt, and the zero reading from the check slide.</p>
</div>
</div>''',
          notes='mechanical/printed/README.md. Each gap bar is its number plus 1.5 mm thick. The side strips are 0.1 mm thinner than their number so the Key holder slides; the pair marked 7 is 6.9 mm. The collision check in tools/gen_ir_frame.py passes for all 23 set-ups: every gap, offset, tilt and LED type.')

    slide('rig-options', K, 'Other LEDs and lens windows', '''
<div class="fig">
<div class="col">
<img src="%s" style="width:600px" alt="The rig with the upright Key holder. The Key IR board stands upright in a tall orange holder on a carriage between the rails and faces the Dock holder at the back. The clamp bar runs across the carriage at the front.">
<p class="note">The upright holder: the Key board stands and faces the Dock.</p>
</div>
<div class="txt">
''' % A['rig_upright'] + table(['For', 'Print and fit', 'Limits'], [
        ['3 mm LED and receiver on the Key board', 'key_lid_3mm in place of key_lid, with 4 × M3 × 12. dock_shim_3mm under the Dock holder', 'The shim lifts the Dock by 0.85 mm, because the 3 mm parts sit that much higher. Their lenses sit about 1 mm behind the board edge'],
        ['LED with the lens on top, XYC-IR26C-LX4', 'key_upright on key_carriage, with key_lid and 4 × M3 × 8', 'From 5 mm gap up: closer in, the two cable plugs touch. The gap is then lens tip to lens tip'],
        ['Lens windows in the light path', 'dock_lid_window in place of dock_lid. One or two coupons of 21.7 × 12.2 mm in its pocket', 'From 2 mm gap with one 1.2&nbsp;mm coupon, from 3 mm with two'],
    ], ['24%', '38%', '38%']) + '''
<p class="note"><b>key_lid_3mm prints upside down</b>, as it lies in the file. It holds the two 3 mm parts flat and square during the runs. Solder them with the board out of the rig: the iron is too hot for PLA.</p>
<p class="note">The lens coupons are the clear SLA parts, not printed PLA: printed plastic scatters infrared.</p>
</div>
</div>''',
          notes='mechanical/printed/README.md. key_upright takes 4 × M3 × 8 of its own if the flat Key holder stays screwed together. The README says of printed PETG coupons that they are cloudy and only good for a fit check; the same is assumed for PLA. Soldering the 3 mm parts with the board out of the rig is an addition of this guide.')
