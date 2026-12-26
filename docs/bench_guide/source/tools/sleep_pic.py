"""Draws img/sleep_line.png: what the current meter shows in test 3.6b (docs/bringup_plan.md, 'Lock while asleep')."""
import json, os, pathlib, subprocess
from lib import DECK
W, H = 1728, 226
X0, X1 = 20, 1708
def x(s): return X0 + (X1 - X0) * s / 240.0
base, hi = 176, 20
l1, l2 = 150, 164   # asleep with the timer on, asleep without it (not to scale)
svg = f'''<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">
<style>text{{font-family:'Inter',Arial,sans-serif;font-size:24px;fill:#49535A}} .b{{font-weight:600;fill:#171C1F}} .t{{font-weight:600;fill:#0C6A70}} .c{{font-weight:600;fill:#A8551F}}</style>
<rect width="{W}" height="{H}" rx="12" fill="#FFFFFF"/>
<path d="M{x(0)} {base} V{hi} H{x(30)} V{base} Z" fill="#F3DCCB"/>
<path d="M{x(30)} {base} V{l1} H{x(120)} V{base} Z" fill="#CFE7E5"/>
<path d="M{x(120)} {base} V{l2} H{x(240)} V{base} Z" fill="#E2E6D5"/>
<rect x="{x(120)-4}" y="{hi}" width="8" height="{base-hi}" fill="#A8551F"/>
<path d="M{x(0)} {hi} H{x(30)} V{l1} H{x(120)-4} V{hi} H{x(120)+4} V{l2} H{x(240)}" fill="none" stroke="#171C1F" stroke-width="3" stroke-linejoin="round"/>
<line x1="{X0}" x2="{X1}" y1="{base}" y2="{base}" stroke="#D9D4C7" stroke-width="2"/>
<text class="c" x="{x(0)+14}" y="{hi+36}">Display on,</text><text class="c" x="{x(0)+14}" y="{hi+68}">vault open</text>
<text class="b" x="{x(30)+22}" y="{l1-52}">Asleep, vault still open</text><text x="{x(30)+22}" y="{l1-20}">the sleep timer runs: a touch above step 3.1</text>
<text class="c" x="{x(120)+22}" y="{hi+24}">One short pulse, about 0.1 s: the vault locks, display dark</text>
<text class="b" x="{x(120)+22}" y="{l1-52}">Asleep and locked</text><text x="{x(120)+22}" y="{l1-20}">the reading of step 3.1, and no more pulses</text>
<text x="{x(0)}" y="{base+34}">0</text><text x="{x(30)}" y="{base+34}" text-anchor="middle">30 s</text>
<text x="{x(120)}" y="{base+34}" text-anchor="middle">2 min</text><text x="{x(240)}" y="{base+34}" text-anchor="end">4 min</text>
</svg>'''
html = '<!doctype html><meta charset="utf-8"><link href="https://fonts.googleapis.com/css2?family=Inter:wght@400;600&display=swap" rel="stylesheet"><style>body{margin:0;background:transparent}svg{display:block}</style>' + svg
os.makedirs(DECK + '/preview', exist_ok=True)
page = pathlib.Path(DECK, 'preview', 'sleep_line.html'); page.write_text(html, encoding='utf-8')
js = "const{chromium}=require('playwright');(async()=>{const b=await chromium.launch();const p=await b.newPage({viewport:{width:%d,height:%d},deviceScaleFactor:2});await p.goto(%s);await p.waitForTimeout(800);await p.screenshot({path:%s,omitBackground:true});await b.close()})()" % (W, H, json.dumps(page.as_uri()), json.dumps(DECK + '/img/sleep_line.png'))
subprocess.run(['node', '-e', js], check=True)
print('img/sleep_line.png')
