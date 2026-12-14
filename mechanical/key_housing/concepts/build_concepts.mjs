// Bundle viewer_concepts.js + three.js and inline every concept STL into one HTML.
// Run from ../viewer (uses its node_modules):  node ../concepts/build_concepts.mjs
import { createRequire } from "module";
import fs from "fs"; import path from "path"; import { fileURLToPath } from "url";
const here = path.dirname(fileURLToPath(import.meta.url));
const viewer = path.join(here, "..", "viewer");
const { build } = createRequire(path.join(viewer, "x.js"))("esbuild");
const out = path.join(here, "..", "out");
const b64 = (f) => fs.readFileSync(f).toString("base64");
const stls = (d) => fs.readdirSync(d).filter((f) => f.endsWith(".stl")).sort();
const meta = JSON.parse(fs.readFileSync(path.join(out, "concepts", "meta.json")));
// Concept A = the detailed v0.2 housing in out/stl
const A_MAT = { frame: "ti", bail: "ti", sled: "nylon", cap: "tipaint", door: "nylon", lens: "glass", ir_window: "clear", button_cap: "btn" };
const A_EX = { cap: [0, 1, 0], bail: [0, 1.6, 0], door: [0, 0, -1], lens: [0, 0, 0.8], button_cap: [0.6, 0, 0], ir_window: [0, -0.6, 0], sled: [0, 0, -0.5] };
const concepts = { A: {} }; const allMeta = { A: { title: "Rails + glass (current v0.2 draft)", parts: {} } };
for (const f of stls(path.join(out, "stl"))) {
  const base = f.replace(/\.stl$/, ""); const k = Object.keys(A_MAT).sort((a, b) => b.length - a.length).find((k) => base.startsWith(k));
  const n = A_MAT[k] + "__" + base; concepts.A[n] = b64(path.join(out, "stl", f)); allMeta.A.parts[n] = { explode: A_EX[k] || [0, 0, 0] };
}
for (const id of Object.keys(meta)) {
  concepts[id] = {}; allMeta[id] = meta[id];
  for (const f of stls(path.join(out, "concepts", id))) concepts[id][f.replace(/\.stl$/, "")] = b64(path.join(out, "concepts", id, f));
}
const refs = {};
for (const f of stls(path.join(out, "stl_ref"))) refs[f.replace(/\.stl$/, "")] = b64(path.join(out, "stl_ref", f));
const res = await build({ entryPoints: [path.join(here, "viewer_concepts.js")], bundle: true, write: false, format: "iife", minify: true, nodePaths: [path.join(viewer, "node_modules")] });
const html = `<!DOCTYPE html><html><head><meta charset="utf-8"><title>KEY_N_DOCK Key housing concepts</title>
<meta name="viewport" content="width=device-width,initial-scale=1">
<style>html,body{margin:0;height:100%;overflow:hidden;font:13px system-ui,sans-serif;color:#222}#view{position:fixed;inset:0}
#ui{position:fixed;left:10px;top:10px;background:#fffd;padding:8px 10px;border-radius:8px;max-width:420px;line-height:1.9;box-shadow:0 1px 4px #0002}
#ui button{margin:0 2px;padding:1px 7px}.k{font-size:11px;color:#555;line-height:1.3}</style></head>
<body><div id="view"></div><div id="ui"></div><script>window.KND_CONCEPTS=${JSON.stringify(concepts)};window.KND_META=${JSON.stringify(allMeta)};window.KND_REFS=${JSON.stringify(refs)};</script><script>${res.outputFiles[0].text}</script></body></html>`;
fs.writeFileSync(path.join(out, "key_housing_concepts.html"), html);
console.log("wrote key_housing_concepts.html", (html.length / 1e6).toFixed(2), "MB");
