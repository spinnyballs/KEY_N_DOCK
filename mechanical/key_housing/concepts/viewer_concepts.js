// Concept comparison viewer: STLs injected by build_concepts.mjs as window.KND_CONCEPTS / KND_META / KND_REFS
import * as THREE from "three";
import { STLLoader } from "three/examples/jsm/loaders/STLLoader.js";
import { OrbitControls } from "three/examples/jsm/controls/OrbitControls.js";

const C = window.KND_CONCEPTS, META = window.KND_META, REFS = window.KND_REFS;
const params = new URLSearchParams(location.search);
const renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
renderer.setPixelRatio(window.devicePixelRatio);
renderer.setSize(innerWidth, innerHeight);
document.getElementById("view").appendChild(renderer.domElement);
const scene = new THREE.Scene();
scene.background = new THREE.Color(0xf3f3f1);
const camera = new THREE.PerspectiveCamera(30, innerWidth / innerHeight, 1, 2000);
const controls = new OrbitControls(camera, renderer.domElement);
controls.target.set(0, 33, -6);
scene.add(new THREE.HemisphereLight(0xffffff, 0x888888, 1.6));
const d1 = new THREE.DirectionalLight(0xffffff, 2.2); d1.position.set(60, 80, 120); scene.add(d1);
const d2 = new THREE.DirectionalLight(0xffffff, 1.0); d2.position.set(-80, -40, -100); scene.add(d2);

const MAT = {
  ti: { color: 0x8d8f94, metalness: 0.7, roughness: 0.38 },
  tipaint: { color: 0x7d7f84, metalness: 0.35, roughness: 0.5 },
  nylon: { color: 0x1c1c1e, roughness: 0.85 }, nylon2: { color: 0x34363a, roughness: 0.85 }, nylon3: { color: 0x55585e, roughness: 0.85 },
  glass: { color: 0x14171c, transparent: true, opacity: 0.55, roughness: 0.05, metalness: 0.2 },
  aaa: { color: 0xd7902a, metalness: 0.4 }, clear: { color: 0xa8d8f0, transparent: true, opacity: 0.6 }, btn: { color: 0x0b0b0b, roughness: 0.6 },
};
const REFMAT = { pcb: { color: 0x14361d }, module: { color: 0x1d4d8f }, glass: { color: 0x050508, roughness: 0.15 },
  aaa: { color: 0xd7902a, metalness: 0.4 }, mdbt: { color: 0xb8b8b0, metalness: 0.6 }, usb: { color: 0xc8c8c8, metalness: 0.8 },
  ir: { color: 0x6a2c8a }, switches: { color: 0xdddddd }, vault: { color: 0x2a2a2a } };
const loader = new STLLoader();
const mesh = (b64, style) => {
  const bin = Uint8Array.from(atob(b64), (c) => c.charCodeAt(0));
  const geo = loader.parse(bin.buffer); geo.computeVertexNormals();
  return new THREE.Mesh(geo, new THREE.MeshStandardMaterial({ metalness: 0, roughness: 0.6, side: THREE.DoubleSide, ...style }));
};
const refGroup = new THREE.Group(); scene.add(refGroup);
for (const [n, b64] of Object.entries(REFS)) {
  const k = Object.keys(REFMAT).find((k) => n.startsWith("ref_" + k));
  const m = mesh(b64, REFMAT[k] || {}); m.userData.ref = n; m.userData.dir = n.startsWith("ref_aaa") ? [0, 0, -0.5] : [0, 0, -0.18]; refGroup.add(m);
}
let group = null, pivot = null, cur = null;
function load(id) {
  if (group) scene.remove(group);
  cur = id; group = new THREE.Group(); pivot = null;
  const meta = META[id];
  if (meta.pivot) { pivot = new THREE.Group(); pivot.position.set(meta.pivot[0], meta.pivot[1], 0); group.add(pivot); }
  for (const [n, b64] of Object.entries(C[id])) {
    const m = mesh(b64, MAT[n.split("__")[0]] || {});
    m.userData.dir = meta.parts[n].explode; m.userData.cell = n.startsWith("aaa__"); m.userData.name = n;
    if (pivot && meta.swivel.includes(n)) { m.position.set(-meta.pivot[0], -meta.pivot[1], 0); m.userData.sw = true; pivot.add(m); } else group.add(m);
  }
  scene.add(group);
  document.getElementById("title").textContent = id + " · " + meta.title;
  document.getElementById("openrow").style.display = meta.pivot ? "" : "none";
  apply();
}
const ui = document.getElementById("ui");
ui.innerHTML = `<b>KEY_N_DOCK Key housing concepts</b> <span id="title"></span>
 <div>Concept: ${Object.keys(C).map((k) => `<button data-c="${k}">${k}</button>`).join("")}</div>
 <div>View: ${["front", "back", "side", "top", "bottom", "usb"].map((v) => `<button data-v="${v}">${v}</button>`).join("")}</div>
 <div>Explode <input id="ex" type="range" min="0" max="25" value="0"></div>
 <div id="openrow">Swing guard <input id="op" type="range" min="0" max="180" value="0"></div>
 <div><label><input type="checkbox" id="rf" checked>board, OLED module, AAA</label></div>
 <div class="k">Same board and inner stack in every concept. Grey metal = titanium, black = nylon, green = Key PCB, blue = OLED module, orange = AAA.</div>`;
const ex = ui.querySelector("#ex"), op = ui.querySelector("#op"), rf = ui.querySelector("#rf");
function apply() {
  const e = +ex.value;
  const mv = (m) => { if (m.userData.dir && !m.userData.sw) m.position.set(m.userData.dir[0] * e, m.userData.dir[1] * e, m.userData.dir[2] * e); };
  group.children.forEach(mv); refGroup.children.forEach(mv);
  if (pivot) pivot.rotation.z = (+op.value * Math.PI) / 180;
  refGroup.visible = rf.checked;
  const hide = META[cur].hide_refs || [];
  refGroup.children.forEach((m) => (m.visible = !hide.some((h) => m.userData.ref.startsWith(h))));
  const hp = (params.get("hide") || "").split(",").filter(Boolean);
  group.children.forEach((m) => { if (m.userData.cell) m.visible = rf.checked; if (hp.some((h) => (m.userData.name || "").includes(h))) m.visible = false; });
}
function setView(v) {
  const t = controls.target, r = +(params.get("r") || 190);
  const dirs = { front: [0.55, 0.25, 1], back: [-0.6, 0.25, -1], side: [1, 0.05, 0.001], top: [0.001, 1, 0.3], bottom: [0.25, -1, 0.35], usb: [-1, 0.1, 0.35] };
  const d = new THREE.Vector3(...dirs[v]).normalize().multiplyScalar(r);
  camera.position.set(t.x + d.x, t.y + d.y, t.z + d.z); controls.update();
}
ui.querySelectorAll("button[data-c]").forEach((b) => (b.onclick = () => load(b.dataset.c)));
ui.querySelectorAll("button[data-v]").forEach((b) => (b.onclick = () => setView(b.dataset.v)));
ex.oninput = op.oninput = rf.onchange = apply;
// URL presets: ?c=B&view=back&explode=14&open=180&norefs=1&hide=door&noui=1&ty=40
if (params.get("explode")) ex.value = params.get("explode");
if (params.get("open")) op.value = params.get("open");
if (params.get("norefs")) rf.checked = false;
if (params.get("ty")) controls.target.y = +params.get("ty");
load(params.get("c") || Object.keys(C)[0]);
setView(params.get("view") || "front");
if (params.get("noui")) ui.style.display = "none";
(function loop() { renderer.render(scene, camera); requestAnimationFrame(loop); })();
window.KND_READY = true;
addEventListener("resize", () => { camera.aspect = innerWidth / innerHeight; camera.updateProjectionMatrix(); renderer.setSize(innerWidth, innerHeight); });
