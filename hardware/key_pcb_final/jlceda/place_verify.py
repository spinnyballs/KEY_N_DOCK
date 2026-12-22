"""Compare where JLC EDA really put every pad (geo dump, argument 1) with place.py's model."""
import json, sys, io, contextlib, runpy
sys.argv, dump = sys.argv[:1], json.loads(open(sys.argv[1], encoding='utf8').read())['value']
try:
    with contextlib.redirect_stdout(io.StringIO()): m = runpy.run_path('place.py')
except SystemExit: pass
import importlib.util
src = open('place.py', encoding='utf8').read().split('bad = []')[0]; ns = {'__file__': 'place.py'}; exec(src, ns)
worst = 0; n = 0
for des, at in ns['P'].items():
    c = dump[des]; assert c['layer'] == 2, des
    model = sorted((p[1], *[round((p[3][i] + p[3][i + 2]) / 2, 2) for i in (0, 1)]) for p in ns['pads'](des))
    real = sorted((p[0], round(p[2] + at[0], 2), round(p[3] + at[1], 2)) for p in c['pads'])
    for a, b in zip(model, real): assert a[0] == b[0]; worst = max(worst, abs(a[1] - b[1]), abs(a[2] - b[2])); n += 1
print(n, 'pads, all on the back, largest difference', round(worst, 3), 'mm'); sys.exit(worst > .02)
