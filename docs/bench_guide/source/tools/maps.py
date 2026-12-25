"""Draw the placement and probe maps for the bench guide from the board previews and placement files."""
import json, os, sys
from PIL import Image, ImageDraw, ImageFont, ImageEnhance
sys.path.insert(0, os.path.dirname(__file__))
from cpl import load
from lib import DECK, REPO

EXP = REPO + '/hardware/dev_board_mod/exports/'
OUT = DECK + '/img/'
FONT = '/usr/share/fonts/opentype/inter/Inter-Bold.otf'
if not os.path.exists(FONT):
    FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'

def font(sz):
    return ImageFont.truetype(FONT, sz)

COL = {
    'A': (255, 210, 31), 'B': (53, 208, 255), 'C': (255, 111, 181), 'D': (124, 240, 106),
    'E': (255, 138, 61), 'F': (201, 162, 255), 'G': (255, 255, 255), 'H': (160, 232, 208),
    'J': (255, 156, 156),
}
YEL = (255, 230, 0)
PINK = (255, 90, 170)
CYAN = (63, 224, 255)

class Board:
    def __init__(self, img, S, H, margin=2.0, xoff=0):
        self.im = Image.open(img).convert('RGB')
        self.S, self.H, self.m, self.xoff = S, H, margin, xoff
    def px(self, x, y):
        return ((x + self.m) * self.S + self.xoff, (self.H - y + self.m) * self.S)

def dim(im, f):
    return ImageEnhance.Brightness(im).enhance(f)

def halfext(p, fp_special=True):
    dx, dy = abs(p['px'] - p['x']), abs(p['py'] - p['y'])
    fp = p['fp']
    if fp.startswith('LQFP'):
        return 4.9, 4.9
    if fp.startswith('COMM-SMD_MDBT50Q'):
        return 5.4, 8.1
    if fp.startswith('WSON'):
        return 1.45, 1.45
    return max(dx + 0.6, 0.75), max(dy + 0.6, 0.75)

def draw_pin1(d, b, p, ring=YEL, box=CYAN, r_mm=0.6, w=4):
    hx, hy = halfext(p)
    x0, y0 = b.px(p['x'] - hx, p['y'] + hy)
    x1, y1 = b.px(p['x'] + hx, p['y'] - hy)
    d.rectangle([x0, y0, x1, y1], outline=box, width=3)
    cx, cy = b.px(p['px'], p['py'])
    r = r_mm * b.S
    d.ellipse([cx - r - 2, cy - r - 2, cx + r + 2, cy + r + 2], outline=(0, 0, 0), width=w + 4)
    d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=ring, width=w)

def draw_cathode(d, b, p, r_mm=0.6, w=4):
    """LEDs: pad 1 is the anode, so the cathode pad is mirrored through the centre."""
    hx, hy = halfext(p)
    x0, y0 = b.px(p['x'] - hx, p['y'] + hy)
    x1, y1 = b.px(p['x'] + hx, p['y'] - hy)
    d.rectangle([x0, y0, x1, y1], outline=CYAN, width=3)
    kx, ky = 2 * p['x'] - p['px'], 2 * p['y'] - p['py']
    cx, cy = b.px(kx, ky)
    r = r_mm * b.S
    d.ellipse([cx - r - 2, cy - r - 2, cx + r + 2, cy + r + 2], outline=(0, 0, 0), width=w + 4)
    d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=PINK, width=w)

def passive_box(p):
    dx, dy = abs(p['px'] - p['x']), abs(p['py'] - p['y'])
    big = p['fp'] == 'C0805'
    L, W = (3.3, 1.9) if big else (2.5, 1.35)
    return (L / 2, W / 2) if dx >= dy else (W / 2, L / 2)

def draw_group(d, b, p, letter):
    hx, hy = passive_box(p)
    x0, y0 = b.px(p['x'] - hx, p['y'] + hy)
    x1, y1 = b.px(p['x'] + hx, p['y'] - hy)
    c = COL[letter]
    d.rounded_rectangle([x0 - 2, y0 - 2, x1 + 2, y1 + 2], radius=6, fill=(0, 0, 0))
    d.rounded_rectangle([x0, y0, x1, y1], radius=5, fill=c)
    f = font(int(min(x1 - x0, y1 - y0) * 0.95))
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    d.text((cx, cy), letter, font=f, fill=(0, 0, 0), anchor='mm')

def draw_dnp(d, b, p):
    hx, hy = passive_box(p)
    x0, y0 = b.px(p['x'] - hx, p['y'] + hy)
    x1, y1 = b.px(p['x'] + hx, p['y'] - hy)
    d.rectangle([x0 - 3, y0 - 3, x1 + 3, y1 + 3], outline=(255, 255, 255), width=3)
    d.line([x0 - 3, y0 - 3, x1 + 3, y1 + 3], fill=(255, 255, 255), width=3)
    d.line([x0 - 3, y1 + 3, x1 + 3, y0 - 3], fill=(255, 255, 255), width=3)

def number(d, b, x, y, n, dx=0, dy=0, r=25, col=YEL):
    cx, cy = b.px(x, y)
    tx, ty = cx + dx, cy + dy
    if dx or dy:
        d.line([cx, cy, tx, ty], fill=(0, 0, 0), width=7)
        d.line([cx, cy, tx, ty], fill=col, width=3)
        d.ellipse([cx - 7, cy - 7, cx + 7, cy + 7], fill=col, outline=(0, 0, 0), width=2)
    d.ellipse([tx - r, ty - r, tx + r, ty + r], fill=col, outline=(0, 0, 0), width=3)
    d.text((tx, ty), str(n), font=font(30 if len(str(n)) < 2 else 26), fill=(0, 0, 0), anchor='mm')

def crop_mm(b, im, x0, y0, x1, y1):
    ax, ay = b.px(x0, y1)
    bx, by = b.px(x1, y0)
    return im.crop((int(ax), int(ay), int(bx), int(by)))

KEY = (-1, 46.4, 101, 101)
DOCK = (-1, -1, 101, 47.6)

def carrier():
    c = load('carrier')
    net = {p['des']: p for p in json.load(open(EXP + '../jlceda/spec/carrier.json'))['parts']}
    src = EXP + 'carrier/carrier_preview_top.png'

    # 1. polarity maps
    pol = ['D2', 'Q2', 'Q3', 'Q4', 'Q5', 'Q_OLED', 'Q102', 'U3', 'U4', 'U5', 'U6', 'U7', 'U8', 'U9', 'U10', 'U11', 'U12',
           'U13', 'U14', 'U15', 'U104', 'U105']
    leds = ['LED_V', 'LED_C', 'LED_D']
    b = Board(src, 20, 100)
    im = dim(b.im, 0.8)
    d = ImageDraw.Draw(im)
    for k in pol:
        small = c[k]['fp'].startswith(('DFN', 'UQFN', 'WSON', 'SC-70', 'OSC', 'UDFN'))
        draw_pin1(d, b, c[k], r_mm=0.42 if small else 0.55)
    for k in leds:
        draw_cathode(d, b, c[k], r_mm=0.5)
    # battery holder plus end (pad 1 = CR2032_POS)
    cx, cy = b.px(c['BT101']['px'], c['BT101']['py'])
    d.ellipse([cx - 40, cy - 40, cx + 40, cy + 40], outline=(0, 0, 0), width=9)
    d.ellipse([cx - 38, cy - 38, cx + 38, cy + 38], outline=YEL, width=5)
    crop_mm(b, im, *KEY).save(OUT + 'key_ics.png')
    crop_mm(b, im, *DOCK).save(OUT + 'dock_ics.png')

    # 2. value maps
    def valmap(groups, half, name, dnp=()):
        b = Board(src, 20, 100)
        im = dim(b.im, 0.5)
        d = ImageDraw.Draw(im)
        listing = {}
        for letter, val, fp in groups:
            parts = sorted(k for k, p in c.items() if p['val'] == val and p['fp'] == fp and net[k].get('half') == half
                           and not net[k].get('dnp') and k[0] in 'CR')
            for k in parts:
                draw_group(d, b, c[k], letter)
            listing[letter] = (val, parts)
        for k in dnp:
            draw_dnp(d, b, c[k])
        crop_mm(b, im, *(KEY if half == 'key' else DOCK)).save(OUT + name)
        return listing

    out = {}
    out['key_caps'] = valmap([('A', '100nF', 'C0603'), ('B', '1uF', 'C0603'), ('C', '10uF', 'C0603'), ('D', '22uF', 'C0805')], 'key', 'key_caps.png')
    out['key_res_a'] = valmap([('A', '100k', 'R0603'), ('B', '1k', 'R0603'), ('C', '10k', 'R0603'), ('D', '4.7k', 'R0603'), ('E', '0R', 'R0603')], 'key', 'key_res_a.png')
    out['key_res_b'] = valmap([('A', '470k', 'R0603'), ('B', '30k', 'R0603'), ('C', '220k', 'R0603'), ('D', '5.1k', 'R0603'), ('E', '2k', 'R0603'), ('F', '68k', 'R0603'), ('G', '100R', 'R0603')], 'key', 'key_res_b.png', dnp=['R_KHYS'])
    out['dock_passives'] = valmap([('A', '10k', 'R0603'), ('B', '1k', 'R0603'), ('C', '4.7k', 'R0603'), ('D', '47k', 'R0603'), ('E', '2k', 'R0603'), ('F', '100R', 'R0603'), ('G', '0R', 'R0603'), ('H', '100nF', 'C0603'), ('J', '10uF', 'C0603')], 'dock', 'dock_passives.png', dnp=['R_DHYS'])
    # every fitted passive must be in exactly one group
    seen = [k for m in out.values() for _, ps in m.values() for k in ps]
    allp = [k for k, p in c.items() if k[0] in 'CR' and k[1] == '_' and not net[k].get('dnp')]
    missing = sorted(set(allp) - set(seen)); dup = sorted(k for k in set(seen) if seen.count(k) > 1)
    print('passives fitted', len(allp), 'mapped', len(seen), 'missing', missing, 'dup', dup)
    json.dump(out, open(OUT + 'groups.json', 'w'), indent=1)

    # 3. probe maps
    def pad(des, n):
        """position of 2.54 mm header pin n from pin 1 and the header centre"""
        p = c[des]
        if p['pins'] == 1:
            return p['x'], p['y']
        ux, uy = p['x'] - p['px'], p['y'] - p['py']          # pin1 -> centre
        half = (p['pins'] - 1) / 2
        return p['px'] + ux * (n - 1) / half, p['py'] + uy * (n - 1) / half

    b = Board(src, 20, 100)
    base = dim(b.im, 0.62)
    im = Image.new('RGB', (2180, base.height), base.getpixel((3, 3)))
    im.paste(base, (0, 0))
    d = ImageDraw.Draw(im)
    def cap(des, pin=1):
        p = c[des]
        return (p['px'], p['py']) if pin == 1 else (2 * p['x'] - p['px'], 2 * p['y'] - p['py'])
    key_pts = [
        (1, c['J_AAA']['px'], c['J_AAA']['py'], 62, -52),   # AAA + pin 1
        (2, c['TP_V33']['x'], c['TP_V33']['y'], -45, 60),
        (3, c['TP_KGND']['x'], c['TP_KGND']['y'], 45, 60),
        (4, *cap('C_BOUT'), 70, 20),
        (5, *cap('C_LDO_IN'), 78, 5),
        (6, *cap('C_LDO1'), 0, 62),
        (7, *cap('C_OVP1'), -70, -40),
        (8, *pad('J_U1L', 12), 44, -42),
        (9, *cap('C_VB4'), 55, 45),
        (10, c['Q4']['x'] - 1.15, c['Q4']['y'], -65, 35),      # drain = single pad side
        (11, *cap('C_U14'), 60, 55),
        (12, *pad('J_KOLED', 2), 0, 100),
        (13, c['TP_KIRA']['x'], c['TP_KIRA']['y'], 60, -50),
        (14, c['TP_KGND_IR']['x'], c['TP_KGND_IR']['y'], -62, -50),
        (15, c['TP_C33']['x'], c['TP_C33']['y'], 78, 0),
        (16, c['TP_CVB']['x'], c['TP_CVB']['y'], 78, 0),
        (17, c['TP_CGND']['x'], c['TP_CGND']['y'], 78, 0),
        (18, c['JP_VAULT']['x'], c['JP_VAULT']['y'], 70, -10),
        (19, c['JP_COMMS']['x'], c['JP_COMMS']['y'], 78, 0),
        (20, c['J_LA_K']['x'], c['J_LA_K']['y'] + 10.2, -65, -55),
        (21, c['J_LA_C']['x'], c['J_LA_C']['y'], 78, 0),
        (22, c['JP_OVP']['x'], c['JP_OVP']['y'], 95, -40),
        (23, c['JP_OI2C']['x'], c['JP_OI2C']['y'], -95, 35),
        (24, c['JP_KOLED']['x'], c['JP_KOLED']['y'], 0, 75),
        (25, c['U13']['x'], c['U13']['y'], -20, -75),
    ]
    for n, x, y, dx, dy in key_pts:
        number(d, b, x, y, n, dx, dy, r=22)
    crop_mm(b, im, KEY[0], KEY[1], 105, KEY[3]).save(OUT + 'key_probes.png')
    json.dump([(n, round(x, 2), round(y, 2)) for n, x, y, _, _ in key_pts], open(OUT + 'key_probes.json', 'w'))

    b = Board(src, 20, 100)
    im = dim(b.im, 0.62)
    d = ImageDraw.Draw(im)
    dock_pts = [
        (1, *pad('J_DOLED', 2), -60, -62),
        (2, c['JP_DOCK']['px'], c['JP_DOCK']['py'], -10, 70),
        (3, c['JP_DOCK']['x'], c['JP_DOCK']['y'] + 1.2, 30, -52),
        (4, c['TP_DIRA']['x'], c['TP_DIRA']['y'], -65, -45),
        (5, c['TP_DGND_IR']['x'], c['TP_DGND_IR']['y'], 65, -45),
        (6, c['J_LA_D']['x'] + 10.2, c['J_LA_D']['y'], 62, -45),
        (7, c['JP_SDPU']['x'], c['JP_SDPU']['y'], 88, -8),
        (8, *cap('R_BT1', 2), -40, -40),
        (9, c['LED_D']['x'], c['LED_D']['y'], 85, -45),
        (10, c['SW_RST']['x'], c['SW_RST']['y'], 0, 0),
        (11, c['SW_MSC']['x'], c['SW_MSC']['y'], 0, 0),
        (12, *pad('J_PICOR', 16), 0, -70),
    ]
    for n, x, y, dx, dy in dock_pts:
        number(d, b, x, y, n, dx, dy, r=22)
    crop_mm(b, im, *DOCK).save(OUT + 'dock_probes.png')
    json.dump([(n, round(x, 2), round(y, 2)) for n, x, y, _, _ in dock_pts], open(OUT + 'dock_probes.json', 'w'))

def chips():
    for name, pv, fitted_vals in (('u1', 'u1/u1_preview.png', None), ('u2', 'u2/u2_preview.png', None)):
        c = load(name)
        spec = json.load(open(EXP + '../jlceda/spec/' + ('u1_breakout.json' if name == 'u1' else 'u2_breakout.json')))['parts']
        net = {p['des']: p for p in spec}
        b = Board(EXP + pv, 26, 51)
        im = dim(b.im, 0.78)
        d = ImageDraw.Draw(im)
        draw_pin1(d, b, c['U1'], r_mm=0.55)
        vals = {}
        for k, p in sorted(c.items()):
            if net[k].get('dnp') and p['smd'] == 'Yes' and not k.startswith('J'):
                hx, hy = (passive_box(p) if p['fp'] in ('C0603', 'R0603') else halfext(p))
                if p['fp'].startswith('SW-SMD'):
                    hx, hy = 3.6, 2.7
                if p['fp'].startswith('OSC'):
                    hx, hy = 2.0, 1.0
                x0, y0 = b.px(p['x'] - hx, p['y'] + hy); x1, y1 = b.px(p['x'] + hx, p['y'] - hy)
                d.rectangle([x0, y0, x1, y1], outline=(255, 255, 255), width=3)
                d.line([x0, y0, x1, y1], fill=(255, 255, 255), width=3); d.line([x0, y1, x1, y0], fill=(255, 255, 255), width=3)
            elif p['fp'] in ('C0603', 'R0603'):
                vals.setdefault(p['val'], []).append(k)
        letters = iter('ABCDEFG')
        legend = {}
        for v in sorted(vals, key=lambda v: (-len(vals[v]), v)):
            L = next(letters); legend[L] = (v, vals[v])
            for k in vals[v]:
                draw_group(d, b, c[k], L)
        print(name, legend)
        json.dump(legend, open(OUT + name + '_groups.json', 'w'))
        im.crop((0, 0, 650, 1430)).save(OUT + name + '_top.png')
        Image.open(EXP + pv).convert('RGB').crop((650, 0, 1300, 1430)).save(OUT + name + '_bottom.png')

def ring(d, b, x, y, col, r_mm=1.25, w=6):
    cx, cy = b.px(x, y)
    r = r_mm * b.S
    d.ellipse([cx - r - 3, cy - r - 3, cx + r + 3, cy + r + 3], outline=(0, 0, 0), width=w + 6)
    d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=col, width=w)

def ir():
    # pink = LED cathode pad, yellow = receiver collector pad
    marks = {
        'irk': [(10.85, 1.8, PINK), (11.23, 9.0, PINK), (25.9, 1.8, YEL), (28.77, 9.0, YEL)],
        'ird': [(25.795, 17.0, PINK), (10.6, 17.0, YEL)],
    }
    for name, pv in (('irk', 'ir_key/ir_key_preview.png'), ('ird', 'ir_dock/ir_dock_preview.png')):
        b = Board(EXP + pv, 30, 26)
        im = b.im
        d = ImageDraw.Draw(im)
        for x, y, col in marks[name]:
            ring(d, b, x, y, col)
        im.crop((0, 0, 1320, 900)).save(OUT + name + '_top.png')

if __name__ == '__main__':
    carrier(); chips(); ir()
