"""Pictures for the clock adapter and base plate slides.

- rtca_top / rtca_bottom: the rtc_adapter (RX8900) board previews, cropped, with pin 1, cathode,
  SJ1, INT hole and flux-cleaning marks drawn from the adapter placement file.
- rtca_key_map / rtca_dock_map: the carrier around the empty clock footprint with the five
  wire landing pads tagged (positions from the carrier placement file).
- base_plate / base_board: the two base plate renders, cropped.
"""
import csv, io, os, sys
from PIL import Image, ImageDraw, ImageChops
sys.path.insert(0, os.path.dirname(__file__))
from maps import Board, crop_mm, font, dim, YEL, PINK, EXP
from cpl import load
from lib import DECK, REPO

OUT = DECK + '/img/'
ADP = REPO + '/hardware/dev_board_mod/exports/rtc_adapter/'
BASE = REPO + '/mechanical/printed/preview/'

TAG = {'3V3': (255, 96, 96), 'VBK': (255, 165, 48), 'GND': (238, 238, 238), 'SDA': (63, 224, 255), 'SCL': (255, 230, 0)}
GREEN = (124, 240, 106)
VIOLET = (201, 162, 255)
CYAN = (53, 208, 255)


def adapter_cpl():
    t = open(ADP + 'rtc_adapter_cpl.csv', 'rb').read().decode('utf-16')
    rows = list(csv.reader(io.StringIO(t), delimiter='\t'))
    out = {}
    for r in rows[1:]:
        d = dict(zip(rows[0], r))
        f = lambda k: float(d[k].replace('mm', ''))
        out[d['Designator']] = dict(x=f('Mid X'), y=f('Mid Y'), px=f('Pad X'), py=f('Pad Y'))
    return out


def ring(d, cx, cy, r, col, w=8):
    d.ellipse([cx - r - 3, cy - r - 3, cx + r + 3, cy + r + 3], outline=(0, 0, 0), width=w + 6)
    d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=col, width=w)


def cross(d, x0, y0, x1, y1, col=(255, 255, 255), w=6):
    for c, ww in (((0, 0, 0), w + 6), (col, w)):
        d.rectangle([x0, y0, x1, y1], outline=c, width=ww)
        d.line([x0, y0, x1, y1], fill=c, width=ww)
        d.line([x0, y1, x1, y0], fill=c, width=ww)


def box(d, x0, y0, x1, y1, col, w=8):
    d.rectangle([x0 - 3, y0 - 3, x1 + 3, y1 + 3], outline=(0, 0, 0), width=w + 6)
    d.rectangle([x0, y0, x1, y1], outline=col, width=w)


def adapter():
    c = adapter_cpl()
    S, M, H = 60, 120, 11.0
    P = lambda x, y: (M + x * S, M + (H - y) * S)
    im = Image.open(ADP + 'rtc_adapter_preview_top.png').convert('RGB')
    assert im.size == (int(14 * S + 2 * M), int(H * S + 2 * M)), im.size
    d = ImageDraw.Draw(im)
    u, i = c['U1'], c['TP_INT']
    # flux trap: the short side of U1 between pins 1 and 10, towards the INT hole
    x0, y0 = P(u['px'] - 0.52, u['y'] + 0.42)
    x1, y1 = P(u['px'] + 0.72, u['y'] - 0.42)
    d.rectangle([x0 - 4, y0 - 4, x1 + 4, y1 + 4], fill=(0, 0, 0))
    d.rectangle([x0, y0, x1, y1], fill=VIOLET)
    ring(d, *P(u['px'], u['py']), 42, YEL)
    for k in ('D1', 'D2'):
        ring(d, *P(c[k]['px'], c[k]['py']), 48, PINK)
    s = c['SJ1']
    x0, y0 = P(s['x'] - 0.72, s['y'] + 1.5)
    x1, y1 = P(s['x'] + 0.72, s['y'] - 1.5)
    box(d, x0, y0, x1, y1, GREEN)
    x0, y0 = P(i['x'] - 1.02, i['y'] + 1.02)
    x1, y1 = P(i['x'] + 1.02, i['y'] - 1.02)
    box(d, x0, y0, x1, y1, CYAN)
    im.crop((96, 96, im.width - 96, im.height - 96)).save(OUT + 'rtca_top.png')
    b = Image.open(ADP + 'rtc_adapter_preview_bottom.png').convert('RGB')
    b.crop((96, 96, b.width - 96, b.height - 96)).save(OUT + 'rtca_bottom.png')


def tag(d, b, off, K, name, pad, lab, r_mm=0.62):
    """Ring on the landing pad, a leader, and a name chip. pad and lab are board mm."""
    col = TAG[name]
    P = lambda x, y: ((b.px(x, y)[0] - off[0]) * K, (b.px(x, y)[1] - off[1]) * K)
    cx, cy = P(*pad)
    tx, ty = P(*lab)
    f = font(46)
    w = d.textlength(name, font=f) + 30
    h = 62
    # leader from the chip edge nearest the pad
    ex = min(max(cx, tx - w / 2), tx + w / 2)
    ey = min(max(cy, ty - h / 2), ty + h / 2)
    d.line([cx, cy, ex, ey], fill=(0, 0, 0), width=14)
    d.line([cx, cy, ex, ey], fill=col, width=7)
    r = r_mm * b.S * K
    ring(d, cx, cy, r, col, w=9)
    d.rounded_rectangle([tx - w / 2 - 4, ty - h / 2 - 4, tx + w / 2 + 4, ty + h / 2 + 4], radius=16, fill=(0, 0, 0))
    d.rounded_rectangle([tx - w / 2, ty - h / 2, tx + w / 2, ty + h / 2], radius=13, fill=col)
    d.text((tx, ty), name, font=f, fill=(0, 0, 0), anchor='mm')


def pad2(p):
    return (2 * p['x'] - p['px'], 2 * p['y'] - p['py'])


def wire_map(name, box, clock, tags, K=3):
    c = load('carrier')
    b = Board(EXP + 'carrier/carrier_preview_top.png', 20, 100)
    x0, y0, x1, y1 = box
    im = crop_mm(b, dim(b.im, 0.8), x0, y0, x1, y1)
    off = (int(b.px(x0, y1)[0]), int(b.px(x0, y1)[1]))
    im = im.resize((im.width * K, im.height * K), Image.LANCZOS)
    d = ImageDraw.Draw(im)
    P = lambda x, y: ((b.px(x, y)[0] - off[0]) * K, (b.px(x, y)[1] - off[1]) * K)
    u = c[clock]
    ax, ay = P(u['x'] - 2.0, u['y'] + 1.25)
    bx, by = P(u['x'] + 2.0, u['y'] - 1.25)
    cross(d, ax, ay, bx, by, w=5)
    for nm, des, which, lab in tags:
        p = c[des]
        pad = (p['px'], p['py']) if which == 1 else pad2(p)
        tag(d, b, off, K, nm, pad, lab)
    im.save(OUT + name + '.png')
    print(name, im.size)


def maps():
    wire_map('rtca_key_map', (45.6, 66.2, 65.6, 85.6), 'U11', [
        ('3V3', 'C_U11', 1, (47.75, 72.5)),
        ('GND', 'C_U11', 2, (54.1, 70.75)),
        ('SCL', 'R_I2C1', 2, (59.1, 75.55)),
        ('SDA', 'R_I2C2', 2, (60.7, 79.0)),
        ('VBK', 'C_VB1', 1, (47.75, 81.0)),
    ])
    wire_map('rtca_dock_map', (66.6, 27.3, 84.6, 39.3), 'U104', [
        ('3V3', 'C_U104', 1, (76.25, 38.65)),
        ('GND', 'C_U104', 2, (78.95, 38.65)),
        ('SCL', 'R_DI2C1', 2, (76.3, 33.75)),
        ('SDA', 'R_DI2C2', 2, (75.75, 32.35)),
        ('VBK', 'R_BT1', 2, (79.3, 32.45)),
    ])


def trim(src, dst, pad=30):
    im = Image.open(src).convert('RGB')
    bg = Image.new('RGB', im.size, im.getpixel((5, 5)))
    box = ImageChops.difference(im, bg).getbbox()
    box = (max(box[0] - pad, 0), max(box[1] - pad, 0), min(box[2] + pad, im.width), min(box[3] + pad, im.height))
    im.crop(box).save(dst)
    print(dst, im.crop(box).size)


def base():
    trim(BASE + 'carrier_base.png', OUT + 'base_plate.png')
    trim(BASE + 'carrier_base_with_board.png', OUT + 'base_board.png')


if __name__ == '__main__':
    adapter()
    maps()
    base()
