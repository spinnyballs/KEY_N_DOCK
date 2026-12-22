// Bundle viewer.js + three.js and inline every STL into one self-contained HTML.
// Usage: npm install && npm run build
import { build } from "esbuild";
import fs from "fs"; import path from "path"; import { fileURLToPath } from "url";
const here = path.dirname(fileURLToPath(import.meta.url));
const out = path.join(here, "..", "out");
const parts = {};
for (const dir of ["stl", "stl_ref"]) for (const f of fs.readdirSync(path.join(out, dir)).sort())
  if (f.endsWith(".stl")) parts[f.replace(/\.stl$/, "")] = fs.readFileSync(path.join(out, dir, f)).toString("base64");
const res = await build({ entryPoints: [path.join(here, "viewer.js")], bundle: true, write: false, format: "iife", minify: true });
const js = res.outputFiles[0].text;
const html = `<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><title>KEY_N_DOCK Dock case draft v0.1</title>
<meta name="claude:search" content="Interactive 3D model of a small desk dock for a hardware password key: a black sloped case with a screen, a flat D-pad and a pocket the key stands in. Turn it, pull it apart, cut through it and hide parts.">
<meta name="viewport" content="width=device-width,initial-scale=1">
<style>html,body{margin:0;height:100%;overflow:hidden;font:14px/1.5 system-ui,sans-serif;color:#1d1e20;background:#ececea}
#view{position:fixed;inset:0;touch-action:none}
#ui{position:fixed;left:12px;top:12px;background:#fffffff2;padding:12px 14px;border-radius:10px;width:270px;max-width:calc(100vw - 52px);box-shadow:0 1px 6px #0003}
#ui summary{font-weight:600;cursor:pointer}
#ui .row{margin-top:8px;display:flex;flex-wrap:wrap;gap:6px;align-items:center}
#ui button,#ui select{font:inherit;padding:4px 10px;border:1px solid #b9babd;border-radius:6px;background:#fff;cursor:pointer}
#ui button:hover{background:#f0f1f3}#ui input[type=range]{flex:1;min-width:90px}
#ui label{display:inline-flex;gap:5px;align-items:center;white-space:nowrap}
#ui .k{font-size:12px;color:#55575c;margin-top:8px}
:focus-visible{outline:2px solid #1f6feb;outline-offset:2px}</style></head>
<body><div id="view"></div><div id="ui"></div><script>window.KND_PARTS=${JSON.stringify(parts)};</script><script>${js}</script></body></html>`;
fs.writeFileSync(path.join(out, "dock_housing_viewer.html"), html);
console.log("wrote dock_housing_viewer.html", (html.length / 1e6).toFixed(2), "MB");
