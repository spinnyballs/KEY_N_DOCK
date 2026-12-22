"""Placement of the power and USB parts, checked offline and drawn, before it goes into JLC EDA.
Run: py -3.12 -X utf8 place.py      writes spec/key_place.json, spec/key_outline.json and placement.png; exit code 1 on a clash.
Coordinates: mm, origin bottom-left of the finished board, y up (KiCad draft y = 57 - y). All parts are on the back; the picture looks through
the board from the front, like the KiCad draft. The editor flips a back-side part top to bottom, then turns it counter-clockwise."""
import json, pathlib, subprocess, sys, tempfile
H = pathlib.Path(__file__).parent; W, L = 26.6, 57.0
FP = json.loads((H / 'spec/footprints.json').read_text('utf8'))
FP['U1'] = {'bb': [-5, -5, 5, 5], 'pads': []}
BY = 29.9                                    # middle line of the boost converter
P = {
 # USB port and protection. J1 is 0.35 mm nearer the antenna end than the housing draft (11.0), see PROGRESS.md
 'J1': (4.30, 11.35, 90), 'D2': (10.0, 11.35, 180), 'R_CC1': (9.0, 8.8, 0), 'R_CC2': (9.0, 13.7, 0),
 'C_OVP1': (7.3, 17.35, 90), 'U15': (10.0, 17.0, 270), 'R_OVP1A': (7.84, 19.6, 0), 'R_OVP1B': (9.9, 19.6, 0), 'R_OVP1C': (11.96, 19.6, 0),
 # USB 3.3 V path
 'C_LDO_IN': (12.75, 14.9, 90), 'U4': (15.4, 14.5, 0), 'C_LDO1': (18.2, 14.3, 90), 'U6': (21.0, 14.0, 90), 'C_H3': (20.6, 11.7, 180), 'C_H4': (20.6, 9.7, 180),
 'R_VS1': (13.3, 11.9, 0), 'R_VS2': (15.5, 11.9, 0), 'TP_USB_5V': (12.3, 10.6, 0),
 # battery and boost
 'PAD_BATT+': (4.30, 31.0, 90), 'PAD_BATT-': (17.5, 5.5, 90), 'L1': (8.2, BY, 180), 'U3': (11.4, BY, 180), 'C_BIN': (11.07, BY + 2.1, 0), 'C_BOUT': (14.05, BY + .5, 90),
 'R_FB5': (11.1, BY - 2, 180), 'R_FB2': (13.5, BY - 2, 180), 'R_FB1': (15.7, BY - 1.5, 270), 'U5': (17.2, 30.7, 90), 'C_H1': (20.0, 30.3, 90), 'C_H2': (22.1, 30.3, 90),
 'R_ADC': (6.9, 27.6, 0), 'C_ADC': (9.0, 27.6, 0), 'TP_BOOST_3V3': (15.2, 32.3, 0), 'TP_VAULT_3V3': (18.3, 32.5, 0),
 # moat row: Vault side south, Comms side north
 'U10': (7.0, 40.0, 0), 'C_U10': (4.45, 40.0, 180), 'Q3': (4.3, 36.6, 180), 'R_MUX_PU': (7.0, 36.5, 180),
 'U8': (10.3, 40.0, 270), 'C_U8IN': (10.95, 37.3, 180), 'R_PD2': (8.75, 37.4, 270), 'TP_COMMS_VBUS': (12.37, 40.9, 0),
 'U7': (14.2, 40.0, 270), 'C_U7IN': (14.75, 37.7, 180), 'R_PD1': (12.98, 37.4, 270), 'TP_COMMS_3V3': (16.3, 40.9, 0)}
# Parts that are not drawn yet, kept clear at their draft spots (or the spot this layout leaves for them).
GHOST = {'U1 (MCU, room)': (13.0, 16.6, 23.0, 26.6), 'U2 (radio)': (8.05, 41.5, 18.55, 57.0), **{f'SW{i}': (23.37, y - 2.35, 26.6, y + 2.35) for i, y in ((1, 14), (2, 22), (3, 30))},
 **{f'OLED{i + 1}': (2.375, y - .825, 4.025, y + .825) for i, y in enumerate((27.46, 24.92, 22.38, 19.84))}, 'LED1': (12.45, 6.6, 14.15, 7.4), 'U13': (12.05, .56, 14.55, 3.84), 'D1': (4.1, 0, 8.15, 1.6), 'Q1': (18.7, .6, 22.5, 1.9)}
REST = {f'rest{i}': (x - 1, L - y - 1, x + 1, L - y + 1) for i, (x, y) in enumerate(((9.8, 54.5), (16.8, 54.5), (1.3, 39.4), (25.3, 39), (1.3, 23), (25.3, 23), (5.8, 2), (20.8, 2)))}

def turn(x, y, r): return {0: (x, y), 90: (-y, x), 180: (-x, -y), 270: (y, -x)}[r % 360]
def box(b, at):
    x, y, r = at; pts = [turn(b[i], -b[j], r) for i in (0, 2) for j in (1, 3)]
    return (x + min(p[0] for p in pts), y + min(p[1] for p in pts), x + max(p[0] for p in pts), y + max(p[1] for p in pts))
def pads(des):
    out = []
    for num, net, px, py, pr, shape, hole in FP[des]['pads']:
        s = shape.split(); w, h = (float(s[1]), float(s[2])) if s[0] != 'POLYGON' else (.6, 1.3)
        if pr % 180 == 90 and s[0] != 'POLYGON': w, h = h, w
        out.append((des, num, net, box((px - w / 2, py - h / 2, px + w / 2, py + h / 2), P[des])))
    return out
def gap(a, b):
    dx, dy = max(a[0] - b[2], b[0] - a[2]), max(a[1] - b[3], b[1] - a[3])
    return max(dx, dy) if dx < 0 or dy < 0 else (dx * dx + dy * dy) ** .5
bad = []; allp = [p for d in P for p in pads(d)]; body = {d: box(FP[d]['bb'], P[d]) for d in P}
assert set(P) == set(FP) - {'U1'}, set(P) ^ (set(FP) - {'U1'})
for i, a in enumerate(allp):
    for b in allp[i + 1:]:
        if a[0] != b[0] and (g := gap(a[3], b[3])) < (.15 if a[2] != b[2] else 0.05): bad.append(f'pads {a[0]}.{a[1]} ({a[2]}) and {b[0]}.{b[1]} ({b[2]}) are {g:.2f} mm apart')
ds = list(P)
for i, a in enumerate(ds):
    for b in ds[i + 1:]:
        if (g := gap(body[a], body[b])) < -.1: bad.append(f'outlines {a} and {b} overlap {-g:.2f} mm')
    for k, r in {**GHOST, **REST}.items():
        if (g := gap(body[a], r)) < 0: bad.append(f'{a} is {-g:.2f} mm into {k}')
raw = json.loads((H / '../outline_v0_2.json').read_text('utf8'))['outline']; o = [(x, L - y) for x, y in raw]
def edge(b):       # smallest distance from a pad box to the outline
    best = 99
    for (x0, y0), (x1, y1) in zip(o, o[1:] + o[:1]):
        for k in range(101):
            x, y = x0 + (x1 - x0) * k / 100, y0 + (y1 - y0) * k / 100; best = min(best, (max(b[0] - x, 0, x - b[2]) ** 2 + max(b[1] - y, 0, y - b[3]) ** 2) ** .5)
    return best
for p in allp:
    if (g := edge(p[3])) < .3: bad.append(f'pad {p[0]}.{p[1]} is {g:.2f} mm from the board edge')
(H / 'spec/key_place.json').write_text(json.dumps({'board': 'key_final', 'parts': {d: [*map(lambda v: round(v, 3), P[d][:2]), P[d][2], 2] for d in P}}, indent=1) + '\n', 'utf8')
(H / 'spec/key_outline.json').write_text(json.dumps({'board': 'key_final', 'points': [[round(x, 3), round(y, 3)] for x, y in o]}) + '\n', 'utf8')

S = 26; X0, Y0, WW, HH = -9.5, -1.5, 39, 60; X = lambda x: (x - X0) * S; Y = lambda y: (HH + Y0 - y) * S
def R(b, st, t='', fs=11, col='#cfd6d4'):
    s = f'<rect x="{X(b[0]):.1f}" y="{Y(b[3]):.1f}" width="{(b[2]-b[0])*S:.1f}" height="{(b[3]-b[1])*S:.1f}" {st}/>'
    if t: s += f'<text x="{X((b[0]+b[2])/2):.1f}" y="{Y((b[1]+b[3])/2)+fs*.35:.1f}" font-size="{fs}" fill="{col}" text-anchor="middle">{t}</text>'
    return s
NC = {'GND': '#5f6b68', 'AAA_VIN': '#e0a030', 'BOOST_SW': '#e05050', 'BOOST_3V3': '#d9d050', 'VAULT_3V3': '#58b368', 'USB_VBUS_RAW': '#d05fc0', 'USB_5V': '#b07fe8', 'USB_CONN_DP': '#4aa3e0', 'USB_CONN_DM': '#4aa3e0', 'COMMS_USB_DP': '#4aa3e0', 'COMMS_USB_DM': '#4aa3e0', 'USB_LDO_3V3': '#8fd0a0', 'COMMS_3V3': '#e88a60', 'COMMS_VBUS': '#e88a60'}
svg = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{WW*S}" height="{HH*S}" font-family="Arial"><rect width="100%" height="100%" fill="#0f1514"/><path d="M' + 'L'.join(f'{X(x):.1f},{Y(y):.1f}' for x, y in o) + 'Z" fill="#1d2725" stroke="#e8eceb" stroke-width="2"/>']
svg.append(R((0, 38.5, W, 41.5), 'fill="#3a2f14"')); svg.append(f'<text x="{X(24.3)}" y="{Y(39.8)}" font-size="12" fill="#e8b85a" text-anchor="middle">moat</text>')
for k, r in GHOST.items(): svg.append(R(r, 'fill="#2a3448" stroke="#7288b0" stroke-dasharray="5 4"', k, 12, '#a9bbe0'))
for r in REST.values(): svg.append(R(r, 'fill="#1f4a2c"', 'rest', 10, '#8fcf9f'))
for p in allp: svg.append(R(p[3], f'fill="{NC.get(p[2], "#9a8f80") if p[2] else "#444"}"'))
for d, b in body.items():
    if d.startswith('TP_'): continue
    fs = 9 if b[2] - b[0] < 2.2 and b[3] - b[1] < 2.2 else 12
    svg.append(R(b, 'fill="none" stroke="#cfd6d4" stroke-width="1"')); svg.append(f'<text x="{X((b[0]+b[2])/2):.1f}" y="{Y((b[1]+b[3])/2)+fs*.35:.1f}" font-size="{fs}" font-weight="bold" fill="#fff" stroke="#0f1514" stroke-width="2.5" paint-order="stroke" text-anchor="middle">{d}</text>')
lx = X(27.6)
for i, (n, c) in enumerate([('AAA +', '#e0a030'), ('boost switch', '#e05050'), ('boost 3.27 V', '#d9d050'), ('Vault 3.3 V', '#58b368'), ('raw USB 5 V', '#d05fc0'), ('safe USB 5 V', '#b07fe8'), ('USB data', '#4aa3e0'), ('to Comms', '#e88a60'), ('ground', '#5f6b68')]):
    if i < 9: svg.append(f'<rect x="{X(-9)}" y="{Y(17)+i*20}" width="12" height="12" fill="{c}"/><text x="{X(-9)+18}" y="{Y(17)+i*20+11}" font-size="13" fill="#cfd6d4">{n}</text>')
svg.append('</svg>'); f = pathlib.Path(tempfile.mkdtemp()) / 'p.html'; f.write_text('<body style="margin:0">' + ''.join(svg), 'utf8')
subprocess.run([r'C:\Program Files\Google\Chrome\Application\chrome.exe', '--headless', '--disable-gpu', '--hide-scrollbars', f'--window-size={WW*S},{HH*S}', f'--screenshot={H / "placement.png"}', f.as_uri()], capture_output=True, timeout=60)
print('\n'.join(bad) or 'placement: no clashes'); print(len(P), 'parts,', len(allp), 'pads'); sys.exit(bool(bad))
