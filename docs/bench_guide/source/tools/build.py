import sys, os, json, re
sys.path.insert(0, os.path.dirname(__file__))
import lib
mods = [m for m in ('slides_a', 'slides_b', 'slides_c', 'slides_d', 'slides_e', 'slides_f', 'slides_g') if os.path.exists(os.path.join(os.path.dirname(__file__), m + '.py'))]
for m in mods:
    __import__(m).build()
have = sorted(f[:-5] for f in os.listdir(lib.ROOT + '/slides'))
print('slides written:', len(have), 'missing:', [s for s in lib.ORDER if s not in have])
# deck.json order
p = lib.ROOT + '/deck.json'
d = json.load(open(p, encoding='utf-8'))
d['order'] = lib.ORDER
json.dump(d, open(p, 'w', encoding='utf-8', newline='\n'), indent=2, ensure_ascii=False)
# local preview harness
css = open(lib.ROOT + '/deck.css', encoding='utf-8').read()
inv = {v: k for k, v in lib.A.items()}
secs = []
for s in lib.ORDER:
    f = lib.ROOT + '/slides/' + s + '.html'
    if os.path.exists(f):
        h = open(f, encoding='utf-8').read()
        h = re.sub(r'/_blob/[0-9a-f]+', lambda m: '../img/' + lib.IMG_FILE.get(inv[m.group(0)], inv[m.group(0)]) + '.png', h)
        h = re.sub(r'<aside>.*?</aside>', '', h, flags=re.S)
        secs.append(h)
os.makedirs(lib.DECK + '/preview', exist_ok=True)
open(lib.DECK + '/preview/index.html', 'w', encoding='utf-8').write('''<!doctype html><meta charset="utf-8">
<link href="https://fonts.googleapis.com/css2?family=Space+Grotesk:wght@400..700&family=Inter:wght@400;600&family=JetBrains+Mono:wght@400;600&display=swap" rel="stylesheet">
<style>*{margin:0;box-sizing:border-box} body{background:#888;counter-reset:page} section{width:1920px;height:1080px;position:relative;overflow:hidden;margin:0 0 20px 0}
table{border-collapse:collapse} %s td,th{vertical-align:top;border-bottom:1px solid #D9D4C7}</style>
%s''' % (css, '\n'.join(secs)))
