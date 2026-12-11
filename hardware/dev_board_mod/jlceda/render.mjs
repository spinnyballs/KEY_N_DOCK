// node render.mjs geo.json W H out.svg  -> SVG preview (top red, bottom blue, pads gold, vias)
import fs from 'node:fs';
const [, , gf, W, H, out] = process.argv; const g = JSON.parse(fs.readFileSync(gf)).value; const w = +W, h = +H, S = 20, m = 2;
const X = x => ((x + m) * S).toFixed(1), Y = y => ((h - y + m) * S).toFixed(1);
let s = `<svg xmlns="http://www.w3.org/2000/svg" width="${(w + 2 * m) * S}" height="${(h + 2 * m) * S}" style="background:#111"><rect x="${X(0)}" y="${Y(h)}" width="${w * S}" height="${h * S}" fill="#1b2b1b" stroke="#ff0" stroke-width="2"/>`;
for (const [L, x1, y1, x2, y2, lw] of g.lines.filter(l => l[0] === 2)) s += `<line x1="${X(x1)}" y1="${Y(y1)}" x2="${X(x2)}" y2="${Y(y2)}" stroke="#3a6cff" stroke-opacity="0.8" stroke-width="${lw * S}" stroke-linecap="round"/>`;
for (const [L, x1, y1, x2, y2, lw] of g.lines.filter(l => l[0] === 1)) s += `<line x1="${X(x1)}" y1="${Y(y1)}" x2="${X(x2)}" y2="${Y(y2)}" stroke="#e33" stroke-opacity="0.8" stroke-width="${lw * S}" stroke-linecap="round"/>`;
for (const [des, L, x, y, pd, rot] of g.pads) { let pw = 1, ph = 1, sh = 'RECT'; try { const a = JSON.parse(pd); sh = a[0]; pw = a[1] * 0.0254; ph = a[2] * 0.0254; } catch {} ;
  s += sh === 'ELLIPSE' || sh === 'OVAL' ? `<ellipse cx="${X(x)}" cy="${Y(y)}" rx="${pw * S / 2}" ry="${ph * S / 2}" fill="${L === 12 ? '#c9a227' : '#e8c547'}" transform="rotate(${-(rot || 0)} ${X(x)} ${Y(y)})"/>` : `<rect x="${(+X(x) - pw * S / 2).toFixed(1)}" y="${(+Y(y) - ph * S / 2).toFixed(1)}" width="${pw * S}" height="${ph * S}" fill="${L === 12 ? '#c9a227' : '#e8c547'}" transform="rotate(${-(rot || 0)} ${X(x)} ${Y(y)})"/>`; }
for (const [x, y, d] of g.vias) s += `<circle cx="${X(x)}" cy="${Y(y)}" r="${d * S / 2}" fill="#aaa"/><circle cx="${X(x)}" cy="${Y(y)}" r="${d * S / 4}" fill="#111"/>`;
for (const [des, x, y] of g.comps) s += `<text x="${X(x)}" y="${Y(y)}" fill="#fff" font-size="${S * 0.7}" font-family="Arial" text-anchor="middle">${des}</text>`;
fs.writeFileSync(out, s + '</svg>');
