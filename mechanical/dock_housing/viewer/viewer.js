// Dock case draft viewer: STLs are injected by build.mjs as window.KND_PARTS
import * as THREE from "three";
import { STLLoader } from "three/examples/jsm/loaders/STLLoader.js";
import { OrbitControls } from "three/examples/jsm/controls/OrbitControls.js";
import { RoomEnvironment } from "three/examples/jsm/environments/RoomEnvironment.js";
import { toCreasedNormals } from "three/examples/jsm/utils/BufferGeometryUtils.js";

const params = new URLSearchParams(location.search);
const renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
renderer.setPixelRatio(window.devicePixelRatio);
renderer.setSize(innerWidth, innerHeight);
renderer.localClippingEnabled = true;
renderer.toneMapping = THREE.ACESFilmicToneMapping;
document.getElementById("view").appendChild(renderer.domElement);
const scene = new THREE.Scene();
scene.background = new THREE.Color(0xececea);
scene.environment = new THREE.PMREMGenerator(renderer).fromScene(new RoomEnvironment(), 0.04).texture;
scene.environmentIntensity = 0.75;
const camera = new THREE.PerspectiveCamera(28, innerWidth / innerHeight, 1, 2000);
camera.up.set(0, 0, 1);
const controls = new OrbitControls(camera, renderer.domElement);
const d1 = new THREE.DirectionalLight(0xffffff, 2.4); d1.position.set(-70, -90, 140); scene.add(d1);
const d2 = new THREE.DirectionalLight(0xffffff, 0.9); d2.position.set(120, 60, 60); scene.add(d2);
const d3 = new THREE.DirectionalLight(0xffffff, 0.7); d3.position.set(0, 0, -100); scene.add(d3);

const BLACK = { color: 0x2b2c2f, roughness: 0.82 }, TI = { color: 0xa09d96, metalness: 0.85, roughness: 0.38 };
const STYLE = {
  shell: BLACK, base: { color: 0x3a3b3f, roughness: 0.85 }, hatch: { color: 0x55575c, roughness: 0.85 }, dpad: { color: 0x17181a, roughness: 0.6 }, dpad_ok: { color: 0x3b3d42, roughness: 0.6 },
  key_frame: TI, key_bail: TI, key_cap: { color: 0x8d8b86, metalness: 0.5, roughness: 0.5 }, key_sled: BLACK, key_door: BLACK,
  key_lens: { color: 0x08090b, roughness: 0.12, metalness: 0.1 }, key_ir_window: { color: 0xa8d8f0, transparent: true, opacity: 0.6 }, key_button_cap: { color: 0x121212, roughness: 0.6 },
  ref_pcb: { color: 0x1a3d25, roughness: 0.6 }, ref_ui: { color: 0x1a3d25, roughness: 0.6 }, ref_module: { color: 0x1d4d8f, roughness: 0.6 }, ref_glass: { color: 0x050508, roughness: 0.12 },
  ref_usb: { color: 0xc8c8c8, metalness: 0.8, roughness: 0.35 }, ref_sd: { color: 0xc8c8c8, metalness: 0.8, roughness: 0.35 }, ref_card: { color: 0xd23b2f }, ref_ir: { color: 0x8a3cb8 },
  ref_holder: { color: 0xd8c27a, metalness: 0.7, roughness: 0.4 }, ref_cell: { color: 0xd0d0d2, metalness: 0.9, roughness: 0.3 }, ref_chip: { color: 0x0d0d0d }, ref_ffc: { color: 0xe6e1d2 }, ref_cable: { color: 0xf3f1ea, roughness: 0.7 },
  ref_ballast: { color: 0x8c9096, metalness: 0.8, roughness: 0.45 }, ref_header: { color: 0xc9a74a, metalness: 0.8, roughness: 0.4 }, ref_switch: { color: 0x9a9da3, metalness: 0.6, roughness: 0.4 },
};
// how far each group moves when the slider pulls the case apart (x, y, z)
const PULL = { key: [0, 0, 1.6], shell: [0, 0, 0.55], dpad: [0, -0.35, 0.95], dpad_ok: [0, -0.5, 1.15], base: [0, 0, -1.0], hatch: [0, 0, -1.5], ref_cell: [0, 0, -1.25], ref_ballast: [0, 0, -0.7], ref_holder: [0, 0, 0], ref_pcb: [0, 0, 0],
  ref_ui: [0, -0.75, 0.1], ref_module: [0, -1.05, 0.35], ref_glass: [0, -1.05, 0.35], ref_header: [0, -0.9, 0.25], ref_switch: [0, -0.75, 0.1], ref_ffc2: [0, -0.75, 0.1], ref_cable: [-1.2, 0, 0] };
const pick = (table, n, other) => { for (const k of Object.keys(table).sort((a, b) => b.length - a.length)) if (n.startsWith(k)) return table[k]; return other; };

const clip = new THREE.Plane(new THREE.Vector3(0, 0, 0), 0);
const loader = new STLLoader(), objs = {};
for (const [name, b64] of Object.entries(window.KND_PARTS)) {
  const bin = Uint8Array.from(atob(b64), (c) => c.charCodeAt(0));
  const geo = toCreasedNormals(loader.parse(bin.buffer), 0.6);
  const mat = new THREE.MeshStandardMaterial({ metalness: 0, roughness: 0.6, side: THREE.DoubleSide, clippingPlanes: [clip], ...pick(STYLE, name, { color: 0x888888 }) });
  const m = new THREE.Mesh(geo, mat);
  m.userData.dir = pick(PULL, name, [0, 0, 0]);
  scene.add(m); objs[name] = m;
}
// lit text on the two screens, so the front reads as a product
function label(lines, w, h) {
  const c = document.createElement("canvas"); c.width = 512; c.height = 256;
  const g = c.getContext("2d"); g.fillStyle = "#050508"; g.fillRect(0, 0, 512, 256); g.fillStyle = "#dff3ff"; g.textAlign = "center"; g.textBaseline = "middle";
  g.font = "600 84px ui-monospace, Menlo, Consolas, monospace"; lines.forEach((t, i) => g.fillText(t, 256, 128 + (i - (lines.length - 1) / 2) * 104));
  const t = new THREE.CanvasTexture(c); t.colorSpace = THREE.SRGBColorSpace; t.anisotropy = 8;
  return new THREE.Mesh(new THREE.PlaneGeometry(w, h), new THREE.MeshBasicMaterial({ map: t, clippingPlanes: [clip], toneMapped: false }));
}
{
  const th = (40 * Math.PI) / 180, s = 15.2, d = 0.95;
  const m = label(["SAVED", "482-917"], 21.74, 10.86);
  m.position.set(0, s * Math.cos(th) + d * Math.sin(th), 7.5 + s * Math.sin(th) - d * Math.cos(th));
  m.rotation.set(th, 0, 0); m.userData.dir = [0, -1.05, 0.35]; m.userData.base = m.position.clone();
  scene.add(m); objs.ref_glass_text = m;
}
const FULL = { x: 34, y: 63, z: 95 };
function setPull(e) { for (const m of Object.values(objs)) { const d = m.userData.dir, b = m.userData.base || new THREE.Vector3(); m.position.set(b.x + d[0] * e, b.y + d[1] * e, b.z + d[2] * e); } }
function setSection(a, v) { if (a === "none") { clip.normal.set(0, 0, 0); clip.constant = 0; return; } clip.normal.set(...{ x: [-1, 0, 0], y: [0, 1, 0], z: [0, 0, -1] }[a]); clip.constant = a === "y" ? -v : v; }
const VIEWS = { front: [-0.55, -1, 0.55], straight: [0, -1, 0.35], right: [1, -0.35, 0.35], back: [-0.6, 1, 0.45], top: [0, -0.25, 1], bottom: [-0.35, -0.8, -0.9], side: [1, 0, 0.02] };
function setView(v) {
  const k = objs.key_frame?.visible, t = new THREE.Vector3(0, 31, k ? 38 : 20); controls.target.copy(t);
  const narrow = Math.max(1, 1.25 / camera.aspect), r = (k ? 260 : 185) * narrow * (+params.get("dist") || 1);
  camera.position.copy(t).add(new THREE.Vector3(...VIEWS[v]).normalize().multiplyScalar(r)); controls.update();
}
const show = (g, on) => { for (const [n, m] of Object.entries(objs)) if (n.startsWith(g)) m.visible = on; };
const GROUPS = [["key", "Key"], ["shell", "Case"], ["base", "Bottom"], ["hatch", "Cell door"], ["ref_", "Boards and parts"]];
const ui = document.getElementById("ui");
ui.innerHTML = `<details ${innerWidth > 700 ? "open" : ""}><summary>Dock case, draft v0.1</summary>
 <div class="row">${["front", "right", "back", "top", "bottom"].map((v) => `<button data-v="${v}">${v[0].toUpperCase() + v.slice(1)}</button>`).join("")}</div>
 <div class="row"><label for="ex">Pull apart</label><input id="ex" type="range" min="0" max="40" value="0"></div>
 <div class="row"><label for="sa">Cut</label><select id="sa"><option value="none">off</option><option value="x">left to right</option><option value="y">front to back</option><option value="z">height</option></select><input id="sv" aria-label="Cut position" type="range" min="0" max="100" value="50"></div>
 <div class="row">${GROUPS.map(([g, t]) => `<label><input type="checkbox" data-g="${g}" checked>${t}</label>`).join("")}</div>
 <div class="k">Drag to turn, scroll or pinch to zoom.</div></details>`;
const $ = (q) => ui.querySelector(q);
ui.querySelectorAll("button").forEach((b) => (b.onclick = () => setView(b.dataset.v)));
$("#ex").oninput = (e) => setPull(+e.target.value);
const upd = () => { const a = $("#sa").value, f = +$("#sv").value / 100; setSection(a, a === "x" ? -34 + 68 * f : (FULL[a] || 0) * f); };
$("#sa").onchange = upd; $("#sv").oninput = upd;
ui.querySelectorAll("input[type=checkbox]").forEach((c) => (c.onchange = () => show(c.dataset.g, c.checked)));

// URL presets for headless screenshots: ?view=front&pull=20&sec=x:0&hide=key,shell&noui=1
for (const g of (params.get("hide") || "").split(",").filter(Boolean)) { show(g, false); const c = ui.querySelector(`[data-g="${g}"]`); if (c) c.checked = false; }
setView(params.get("view") || "front");
if (params.get("pull")) { setPull(+params.get("pull")); $("#ex").value = params.get("pull"); }
if (params.get("sec")) { const [a, v] = params.get("sec").split(":"); setSection(a, +v); }
if (params.get("noui")) ui.style.display = "none";
const draw = () => renderer.render(scene, camera);
if (params.get("noui")) { draw(); window.KND_READY = true; } else (function loop() { draw(); requestAnimationFrame(loop); })();
addEventListener("resize", () => { camera.aspect = innerWidth / innerHeight; camera.updateProjectionMatrix(); renderer.setSize(innerWidth, innerHeight); });
