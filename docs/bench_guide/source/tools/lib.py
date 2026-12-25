import json, os, re
DECK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # docs/bench_guide/source
REPO = os.path.abspath(os.path.join(DECK, '..', '..', '..'))
ROOT = DECK + '/project'
A = json.load(open(DECK + '/assets.json', encoding='utf-8'))
ORDER = [
    "cover", "kit", "rules", "roadmap", "late",
    "asm-flow", "paste", "polarity", "chips", "map-ics-key", "map-ics-dock", "map-caps", "map-res-a", "map-res-b",
    "map-dock-passives", "tht", "u1", "u2", "irboards", "inspect", "base",
    "probes", "probes-2", "probes-dock", "s0-rails", "s0-isolation",
    "p-aaa", "p-usb", "p-ovp", "p-plug",
    "swd", "selftest", "vault", "rng", "rtca-build", "rtca-key", "rtca-dock", "rtca-first", "rtca-more", "rtc", "oled-atecc", "comms", "ble", "comms-lock", "dock", "sd",
    "sleep", "sleep-lock",
    "rig-parts", "rig-build", "rig-checks", "rig-settings", "rig-options",
    "ir-setup", "ir-first", "ir-levels", "ir-sweeps", "ir-tune",
    "product", "atecc-spare", "atecc-lock", "atecc-test", "atecc-cut", "blocked", "record",
]
SECTION_START = [("cover", "Start"), ("asm-flow", "Assembly"), ("probes", "Stage 0, unpowered"), ("p-aaa", "Stage 1, power"),
                 ("swd", "Stage 2, chip tests"), ("sleep", "Stage 3, sleep"), ("rig-parts", "IR link"), ("product", "Finish")]

def section_of(sid):
    i = ORDER.index(sid)
    name = SECTION_START[0][1]
    for start, label in SECTION_START:
        if ORDER.index(start) <= i:
            name = label
    return name

def page(sid):
    return ORDER.index(sid) + 1

PILL = {
    'rtc': ('rtc', 'Needs the RTC'),
    'nrf': ('nrf', 'Needs the nRF board'),
    'any': ('any', 'Runs without the RTC and the nRF board'),
    'rtc-part': ('rtc', 'Marked rows need the RTC'),
    'nrf-part': ('nrf', 'Marked rows need the nRF board'),
    'mixed': ('any', 'Runs without them, except the marked rows'),
    'adapter': ('rtc', 'Needs the clock adapter'),
    'rv3028': ('rtc', 'Needs an RV-3028'),
    'spare': ('rtc', 'Needs a spare chip'),
}

def table(head, rows, widths=None):
    # Slides format: widths go on the first-row cells, a first <th> row is the header.
    out = ['<table>']
    ths = []
    for i, h in enumerate(head):
        w = ' style="width:%s"' % widths[i] if widths else ''
        ths.append('<th%s>%s</th>' % (w, h))
    out.append('<tr>' + ''.join(ths) + '</tr>')
    for r in rows:
        cells = []
        for i, c in enumerate(r):
            cls = 'k' if i == 0 else ''
            if isinstance(c, tuple):
                cls, c = (cls + ' ' + c[0]).strip(), c[1]
            cells.append('<td%s>%s</td>' % (' class="%s"' % cls if cls else '', c))
        out.append('<tr>' + ''.join(cells) + '</tr>')
    out.append('</table>')
    return '\n'.join(out)

IMG_FILE = {'cover': 'cover_carrier', 'stencil': 'stencil_crop'}
_INV = {v: k for k, v in A.items()}

def _img_size(m):
    """Give every picture an explicit width and height, worked out from the file."""
    from PIL import Image
    tag = m.group(0)
    src = re.search(r'src="([^"]+)"', tag).group(1)
    st = re.search(r'style="([^"]*)"', tag)
    if not st:
        return tag
    name = _INV[src]
    w0, h0 = Image.open(DECK + '/img/%s.png' % IMG_FILE.get(name, name)).size
    style = st.group(1)
    mw = re.search(r'width:(\d+)px', style); mh = re.search(r'height:(\d+)px', style)
    if mw and not mh:
        style = 'width:%spx; height:%dpx' % (mw.group(1), round(int(mw.group(1)) * h0 / w0))
    elif mh and not mw:
        style = 'width:%dpx; height:%spx' % (round(int(mh.group(1)) * w0 / h0), mh.group(1))
    return tag.replace(st.group(0), 'style="%s"' % style)

def slide(sid, kicker, title, body, pills=(), notes='', dark=False):
    pills_html = ''.join('<p class="pill %s">%s</p>' % PILL[p] for p in pills)
    body = re.sub(r'<span class="(warn|ok)">(.*?)</span>', r'<b><span class="\1">\2</span></b>', body, flags=re.S)
    body = re.sub(r'<img [^>]*>', _img_size, body)
    html = '''<section id="%s"%s>
<div class="top"><p class="eyebrow">%s</p><div class="pills">%s</div></div>
<h2>%s</h2>
%s
<div class="foot"><p>KEY_N_DOCK bench guide · %s</p><p class="pn"></p></div>
<aside>%s</aside>
</section>
''' % (sid, ' class="dark"' if dark else '', kicker, pills_html, title, body.strip(), section_of(sid), notes)
    assert sid in ORDER, sid
    with open(os.path.join(ROOT, 'slides', sid + '.html'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(html)
    return sid
