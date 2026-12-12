// Key housing draft viewer: STLs are injected by build.mjs as window.KND_PARTS
import * as THREE from "three";
import { STLLoader } from "three/examples/jsm/loaders/STLLoader.js";
import { OrbitControls } from "three/examples/jsm/controls/OrbitControls.js";

const P = window.KND_PARTS;
const params = new URLSearchParams(location.search);
const W = window.innerWidth, H = window.innerHeight;
const renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
renderer.setPixelRatio(window.devicePixelRatio);
renderer.setSize(W, H);
renderer.localClippingEnabled = true;
document.getElementById("view").appendChild(renderer.domElement);
const scene = new THREE.Scene();
scene.background = new THREE.Color(0xf3f3f1);
const camera = new THREE.PerspectiveCamera(30, W / H, 1, 2000);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 33, -6);
scene.add(new THREE.HemisphereLight(0xffffff, 0x888888, 1.6));
const d1 = new THREE.DirectionalLight(0xffffff, 2.2); d1.position.set(60, 80, 120); scene.add(d1);
const d2 = new THREE.DirectionalLight(0xffffff, 1.0); d2.position.set(-80, -40, -100); scene.add(d2);

const STYLE = {
  frame: { color: 0x8d8f94, metalness: 0.7, roughness: 0.38 },
  bail: { color: 0x8d8f94, metalness: 0.7, roughness: 0.38 },
  sled: { color: 0x1c1c1e, roughness: 0.85 }, cap: { color: 0x7d7f84, metalness: 0.35, roughness: 0.5 },
  door: { color: 0x262628, roughness: 0.85 },
  lens: { color: 0x14171c, transparent: true, opacity: 0.55, roughness: 0.05, metalness: 0.2 },
  ir_window: { color: 0xa8d8f0, transparent: true, opacity: 0.6 },
  button_cap: { color: 0x0b0b0b, roughness: 0.6 },
  ref_pcb: { color: 0x14361d }, ref_module: { color: 0x1d4d8f }, ref_glass: { color: 0x050508, roughness: 0.15 },
  ref_aaa: { color: 0xd7902a, metalness: 0.4 }, ref_mdbt: { color: 0xb8b8b0, metalness: 0.6 },
  ref_usb: { color: 0xc8c8c8, metalness: 0.8 }, ref_ir: { color: 0x6a2c8a }, ref_switches: { color: 0xdddddd },
  ref_vault: { color: 0x2a2a2a },
};
const EXPLODE = { cap: [0, 1, 0], bail: [0, 1.6, 0], door: [0, 0, -1], lens: [0, 0, 0.8], button_cap: [0.6, 0, 0],
  ir_window: [0, -0.6, 0], sled: [0, 0, -0.5], ref_aaa: [0, 0, -0.5] };
const styleFor = (n) => { for (const k of Object.keys(STYLE).sort((a, b) => b.length - a.length)) if (n.startsWith(k)) return STYLE[k]; return { color: 0x888888 }; };
const explodeFor = (n) => { for (const k of Object.keys(EXPLODE).sort((a, b) => b.length - a.length)) if (n.startsWith(k)) return EXPLODE[k]; return n.startsWith("ref_") ? [0, 0, -0.18] : [0, 0, 0]; };

const clip = new THREE.Plane(new THREE.Vector3(0, 0, 0), 0);
const loader = new STLLoader();
const objs = {};
for (const [name, b64] of Object.entries(P)) {
  const bin = Uint8Array.from(atob(b64), (c) => c.charCodeAt(0));
  const geo = loader.parse(bin.buffer);
  geo.computeVertexNormals();
  const mat = new THREE.MeshStandardMaterial({ metalness: 0.0, roughness: 0.6, side: THREE.DoubleSide, clippingPlanes: [clip], ...styleFor(name) });
  const m = new THREE.Mesh(geo, mat);
  m.userData.dir = explodeFor(name);
  scene.add(m); objs[name] = m;
}
const ui = document.getElementById("ui");
function setExplode(e) { for (const m of Object.values(objs)) { const d = m.userData.dir; m.position.set(d[0] * e, d[1] * e, d[2] * e); } }
function setSection(axis, v) {
  if (axis === "none") { clip.normal.set(0, 0, 0); clip.constant = 0; return; }
  const n = { x: [-1, 0, 0], y: [0, -1, 0], z: [0, 0, -1] }[axis];
  clip.normal.set(...n); clip.constant = v;
}
function setView(v) {
  const t = controls.target; const r = 175;
  const dirs = { front: [0.55, 0.25, 1], back: [-0.6, 0.25, -1], side: [1, 0.05, 0.001], top: [0.001, 1, 0.3], bottom: [0.25, -1, 0.35], usb: [-1, 0.1, 0.35] };
  const d = new THREE.Vector3(...dirs[v]).normalize().multiplyScalar(r);
  camera.position.set(t.x + d.x, t.y + d.y, t.z + d.z); controls.update();
}
function setVisible(group, on) { for (const [n, m] of Object.entries(objs)) if (group === "refs" ? n.startsWith("ref_") : n.startsWith(group)) m.visible = on; }
ui.innerHTML = `
 <b>KEY_N_DOCK Key housing, draft v0.2</b>
 <div>View: ${["front", "back", "side", "top", "bottom", "usb"].map((v) => `<button data-v="${v}">${v}</button>`).join("")}</div>
 <div>Explode <input id="ex" type="range" min="0" max="25" value="0"></div>
 <div>Section <select id="sa"><option>none</option><option>x</option><option>y</option><option>z</option></select>
   <input id="sv" type="range" min="-20" max="65" step="0.5" value="0"> <span id="svv">0</span> mm</div>
 <div>${["frame", "bail", "sled", "cap", "door", "lens", "button_cap", "ir_window", "refs"].map((g) => `<label><input type="checkbox" data-g="${g}" checked>${g}</label>`).join(" ")}</div>
 <div class="k">Ti frame + loop · nylon cap in Ti-grey paint · nylon sled/door (black) · smoked glass · green = Key PCB, blue = OLED module, orange = AAA</div>`;
ui.querySelectorAll("button").forEach((b) => (b.onclick = () => setView(b.dataset.v)));
ui.querySelector("#ex").oninput = (e) => setExplode(+e.target.value);
const sa = ui.querySelector("#sa"), sv = ui.querySelector("#sv");
const upd = () => { ui.querySelector("#svv").textContent = sv.value; setSection(sa.value, +sv.value); };
sa.onchange = upd; sv.oninput = upd;
ui.querySelectorAll("input[type=checkbox]").forEach((c) => (c.onchange = () => setVisible(c.dataset.g, c.checked)));

// URL presets for headless screenshots: ?view=front&explode=12&sec=y:24&hide=lens,door&noui=1
setView(params.get("view") || "front");
if (params.get("explode")) { setExplode(+params.get("explode")); ui.querySelector("#ex").value = params.get("explode"); }
if (params.get("sec")) { const [a, v] = params.get("sec").split(":"); sa.value = a; sv.value = v; upd(); }
for (const g of (params.get("hide") || "").split(",").filter(Boolean)) { setVisible(g, false); const c = ui.querySelector(`[data-g="${g}"]`); if (c) c.checked = false; }
if (params.get("noui")) ui.style.display = "none";
if (params.get("zoom")) { camera.zoom = +params.get("zoom"); camera.updateProjectionMatrix(); }
(function loop() { renderer.render(scene, camera); requestAnimationFrame(loop); })();
window.KND_READY = true;
addEventListener("resize", () => { camera.aspect = innerWidth / innerHeight; camera.updateProjectionMatrix(); renderer.setSize(innerWidth, innerHeight); });
