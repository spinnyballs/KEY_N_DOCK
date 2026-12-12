// Bundle viewer.js + three.js and inline every STL into one self-contained HTML.
// Usage: npm install && npm run build
import { build } from "esbuild";
import fs from "fs"; import path from "path"; import { fileURLToPath } from "url";
const here = path.dirname(fileURLToPath(import.meta.url));
const out = path.join(here, "..", "out");
const parts = {};
for (const dir of ["stl", "stl_ref"]) for (const f of fs.readdirSync(path.join(out, dir)).sort())
  if (f.endsWith(".stl")) parts[f.replace(/\.stl$/, "").replace(/0$/, "")] = fs.readFileSync(path.join(out, dir, f)).toString("base64");
const res = await build({ entryPoints: [path.join(here, "viewer.js")], bundle: true, write: false, format: "iife", minify: true });
const js = res.outputFiles[0].text;
const html = `<!DOCTYPE html><html><head><meta charset="utf-8"><title>KEY_N_DOCK Key housing draft v0.2</title>
<meta name="viewport" content="width=device-width,initial-scale=1">
<style>html,body{margin:0;height:100%;overflow:hidden;font:13px system-ui,sans-serif;color:#222}#view{position:fixed;inset:0}
#ui{position:fixed;left:10px;top:10px;background:#fffd;padding:8px 10px;border-radius:8px;max-width:420px;line-height:1.9;box-shadow:0 1px 4px #0002}
#ui button{margin:0 2px;padding:1px 7px}.k{font-size:11px;color:#555;line-height:1.3}label{white-space:nowrap}</style></head>
<body><div id="view"></div><div id="ui"></div><script>window.KND_PARTS=${JSON.stringify(parts)};</script><script>${js}</script></body></html>`;
fs.writeFileSync(path.join(out, "key_housing_viewer.html"), html);
console.log("wrote", path.join(out, "key_housing_viewer.html"), (html.length / 1e6).toFixed(2), "MB");
