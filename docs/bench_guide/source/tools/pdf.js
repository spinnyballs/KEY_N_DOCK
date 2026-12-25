// Print the local preview (preview/index.html, written by build.py) to ../bench_guide.pdf, one slide per page.
const { chromium } = require('playwright');
const path = require('path');
const { pathToFileURL } = require('url');
(async () => {
  const b = await chromium.launch();
  const p = await b.newPage({ viewport: { width: 1920, height: 1080 } });
  await p.goto(pathToFileURL(path.join(__dirname, '..', 'preview', 'index.html')).href, { waitUntil: 'networkidle' });
  await p.evaluate(() => document.fonts.ready);
  const missing = await p.evaluate(() => ['Space Grotesk', 'Inter', 'JetBrains Mono'].filter(f => ![...document.fonts].some(x => x.family.includes(f) && x.status === 'loaded')));
  if (missing.length) console.warn('fonts not loaded:', missing.join(', '));
  await p.addStyleTag({ content: '@page{size:1920px 1080px;margin:0} body{background:none!important} section{margin:0!important;break-after:page;break-inside:avoid} section:last-of-type{break-after:auto}' });
  await p.evaluate(() => { document.title = 'KEY_N_DOCK modular v2 bench guide'; });
  await p.pdf({ path: path.join(__dirname, '..', '..', 'bench_guide.pdf'), width: '1920px', height: '1080px', printBackground: true, outline: true, tagged: true });
  await b.close();
})();
