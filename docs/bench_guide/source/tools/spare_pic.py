"""Draws img/spare_wiring.png: a loose ATECC608B on an adapter, wired to the STM32 board on a breadboard
(docs/bringup_plan.md 4.4, E4). Pins: U12 in hardware/dev_board_mod/jlceda/spec/carrier.json, header in u1_breakout.json."""
import json, os, pathlib, subprocess
from lib import DECK
W, H = 860, 700
RED, BLK, BLU, ORG = '#B3261E', '#171C1F', '#1E5FA8', '#A8551F'
def hole(x, y, fill='#C98B5E'):
    return f'<circle cx="{x}" cy="{y}" r="11" fill="{fill}" stroke="#F5F3EE" stroke-width="2"/><circle cx="{x}" cy="{y}" r="4.5" fill="#171C1F"/>'
def dot(x, y, c):
    return f'<circle cx="{x}" cy="{y}" r="7" fill="{c}"/>'
def wire(d, c):
    return f'<path d="{d}" fill="none" stroke="{c}" stroke-width="5" stroke-linejoin="round" stroke-linecap="round"/>'
def res(x, y, label):   # vertical 4.7 k resistor, centre x,y
    return (f'<rect x="{x-14}" y="{y-36}" width="28" height="72" rx="5" fill="#FFFFFF" stroke="{BLK}" stroke-width="3"/>'
            f'<text class="b" transform="translate({x+8.5} {y}) rotate(-90)" text-anchor="middle" style="font-size:24px">{label}</text>')
bx, bw = 40, 230            # STM32 board
right = bx + bw - 24
rail, gnd = 70, 640         # 3.3 V line on top, ground line below
ys = {'3V3': 150, 'B9': 206, 'B8': 262, 'B7': 318, 'B6': 374}
ax, aw, ay, ah = 590, 230, 250, 300   # adapter
pins = [(1, ''), (2, ''), (3, ''), (4, 'GND')], [(8, 'VCC'), (7, ''), (6, 'SCL'), (5, 'SDA')]
py = [ay + 52 + 66 * i for i in range(4)]
s = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">',
     '<style>text{font-family:Inter,Arial,sans-serif;font-size:24px;fill:#49535A} .b{font-weight:600;fill:#171C1F} .w{font-weight:600;fill:#F5F3EE}</style>',
     f'<rect width="{W}" height="{H}" rx="12" fill="#FFFFFF"/>']
# lines
rx1, rx2, cx = 360, 440, 520
s += [wire(f'M{right} {ys["3V3"]} H320 V{rail} H{ax+aw+20} V{py[0]} H{ax+aw-24}', RED),
      wire(f'M{rx1} {rail} V150', RED), wire(f'M{rx2} {rail} V150', RED),
      wire(f'M{rx1} 150 V{ys["B7"]}', BLU), wire(f'M{rx2} 150 V{ys["B6"]}', ORG),
      wire(f'M{bx+24} 590 V{gnd} H{ax-30} V{py[3]} H{ax+24}', BLK)]
# signals: SDA B7 to pin 5, SCL B6 to pin 6; they run below the adapter to its right side
s += [wire(f'M{right} {ys["B7"]} H{rx1} V570 H{ax+aw+5} V{py[3]} H{ax+aw-24}', BLU),
      wire(f'M{right} {ys["B6"]} H{rx2} V600 H{ax+aw+20} V{py[2]} H{ax+aw-24}', ORG)]
# capacitor between 3.3 V and GND next to the chip
s += [wire(f'M{cx} {rail} V150', RED), wire(f'M{cx} 176 V{gnd}', BLK),
      f'<path d="M{cx-26} 152 H{cx+26} M{cx-26} 172 H{cx+26}" stroke="{BLK}" stroke-width="6"/>',
      f'<text class="b" x="{cx+38}" y="171">100 nF</text>']
s += [res(rx1, 150, '4.7 kΩ').replace('width="28" height="72"', 'width="28" height="100"').replace(f'y="{150-36}"', f'y="{150-50}"'),
      res(rx2, 150, '4.7 kΩ').replace('width="28" height="72"', 'width="28" height="100"').replace(f'y="{150-36}"', f'y="{150-50}"')]
s += [dot(rx1, rail, RED), dot(rx2, rail, RED), dot(cx, rail, RED), dot(cx, gnd, BLK), dot(rx1, ys['B7'], BLU), dot(rx2, ys['B6'], ORG)]
# STM32 board
s += [f'<rect x="{bx}" y="110" width="{bw}" height="510" rx="8" fill="#20272B"/>',
      f'<text class="w" x="{bx+bw/2-14}" y="470" text-anchor="middle">STM32</text><text class="w" x="{bx+bw/2-14}" y="502" text-anchor="middle">board</text>']
for n, y in ys.items():
    used = n in ('3V3', 'B7', 'B6')
    s += [hole(right, y), f'<text class="{"w" if used else ""}" x="{right-22}" y="{y+9}" text-anchor="end" style="{"" if used else "fill:#8E999E"}">{n}</text>']
s += [hole(bx + 24, 590), f'<text class="w" x="{bx+46}" y="599">GND</text>']
# adapter
s += [f'<rect x="{ax}" y="{ay}" width="{aw}" height="{ah}" rx="8" fill="#0C4A4E"/>',
      f'<rect x="{ax+76}" y="{ay+92}" width="78" height="112" rx="4" fill="#171C1F" stroke="#7FD6D0" stroke-width="2"/><circle cx="{ax+90}" cy="{ay+108}" r="6" fill="#F5F3EE"/>']
for i in range(4):
    n, t = pins[0][i]; s += [hole(ax + 24, py[i]), f'<text class="w" x="{ax+42}" y="{py[i]+9}">{n}</text>']
    n, t = pins[1][i]; s += [hole(ax + aw - 24, py[i]), f'<text class="w" x="{ax+aw-42}" y="{py[i]+9}" text-anchor="end">{n}</text>']
s += [f'<text class="b" x="{ax+aw/2}" y="{ay-16}" text-anchor="middle">ATECC608B</text>',
      f'<text class="b" x="620" y="{rail-18}" style="fill:{RED}">3.3 V supply</text>',
      f'<text class="b" x="300" y="{gnd+34}">Ground, supply minus</text>',
      f'<text class="b" x="286" y="{ys["B7"]-12}" style="fill:{BLU}">SDA</text>', f'<text class="b" x="286" y="{ys["B6"]+32}" style="fill:{ORG}">SCL</text>', '</svg>']
html = '<!doctype html><meta charset="utf-8"><link href="https://fonts.googleapis.com/css2?family=Inter:wght@400;600&display=swap" rel="stylesheet"><style>body{margin:0;background:transparent}svg{display:block}</style>' + '\n'.join(s)
os.makedirs(DECK + '/preview', exist_ok=True)
page = pathlib.Path(DECK, 'preview', 'spare_wiring.html'); page.write_text(html, encoding='utf-8')
js = "const{chromium}=require('playwright');(async()=>{const b=await chromium.launch();const p=await b.newPage({viewport:{width:%d,height:%d},deviceScaleFactor:2});await p.goto(%s);await p.waitForTimeout(800);await p.screenshot({path:%s,omitBackground:true});await b.close()})()" % (W, H, json.dumps(page.as_uri()), json.dumps(DECK + '/img/spare_wiring.png'))
subprocess.run(['node', '-e', js], check=True)
print('img/spare_wiring.png')
