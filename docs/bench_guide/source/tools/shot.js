// Screenshot each slide of the local preview and report overflow.
const { chromium } = require('playwright');
const path = require('path');
const { pathToFileURL } = require('url');
const PREVIEW = path.join(__dirname, '..', 'preview');
(async () => {
  const only = process.argv.slice(2);
  const b = await chromium.launch();
  const p = await b.newPage({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: 1 });
  await p.goto(pathToFileURL(path.join(PREVIEW, 'index.html')).href);
  await p.waitForTimeout(1500);
  const ids = await p.$$eval('section', s => s.map(x => x.id));
  for (const id of ids) {
    const info = await p.evaluate((id) => {
      const s = document.getElementById(id);
      const r = s.getBoundingClientRect();
      const foot = s.querySelector('.foot');
      const limit = foot ? foot.getBoundingClientRect().top - 8 : r.bottom - 40;
      let worst = 0, small = [], wide = 0;
      s.querySelectorAll('*').forEach(e => {
        if (e.closest('.foot')) return;
        const q = e.getBoundingClientRect();
        if (q.height === 0) return;
        worst = Math.max(worst, q.bottom - limit);
        wide = Math.max(wide, q.right - (r.right - 60));
        const fs = parseFloat(getComputedStyle(e).fontSize);
        if (fs < 24 && e.childNodes.length && [...e.childNodes].some(n => n.nodeType === 3 && n.textContent.trim())) small.push(e.tagName + ':' + fs);
      });
      return { worst: Math.round(worst), wide: Math.round(wide), small: [...new Set(small)] };
    }, id);
    const flag = (info.worst > 0 || info.wide > 0 || info.small.length) ? '  <-- CHECK' : '';
    console.log(id.padEnd(20), 'overflow', String(info.worst).padStart(5), 'wide', String(info.wide).padStart(5), info.small.join(','), flag);
    if (!only.length || only.includes(id)) {
      const el = await p.$('#' + id);
      await el.screenshot({ path: path.join(PREVIEW, id + '.png') });
    }
  }
  await b.close();
})();
