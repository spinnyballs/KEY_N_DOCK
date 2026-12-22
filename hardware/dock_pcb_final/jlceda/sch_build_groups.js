// Build a schematic page from a spec, one titled frame per circuit block. Same idea as ../../dev_board_mod/jlceda/sch_build.js (parts by
// LCSC code or {dev: uuid}, every pin gets a labelled wire stub, unlisted pins No-Connect), but with stubs long enough for the net names.
// Args: spec JSON + {layout: entry of sch_groups.json}. Re-runnable: wipes the page's parts, wires, frames and texts first.
const spec = __CLI__.args, L = spec.layout, STUB = 100, GX = 20, GY = 12;
const projectId = (await eda.dmt_Project.getCurrentProjectInfo()).uuid;
const id = { projectId, schematicName: spec.schematic, pageName: spec.page };
const page = (await eda.dmt_Schematic.getAllSchematicsInfo()).find(s => s.name === spec.schematic).page.find(p => p.name === spec.page);
const tab = await eda.dmt_EditorControl.openDocument(page.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || page.uuid, 60000);
const log = [];
// 1. empty page, sheet size
for (const cls of ['sch_PrimitiveWire', 'sch_PrimitiveText', 'sch_PrimitiveRectangle']) { const ids = await eda[cls].getAllPrimitiveId(); if (ids?.length) { await eda[cls].delete(ids); log.push(`${cls} -${ids.length}`); } }
const old = (await eda.sch_PrimitiveComponent.getAll()).filter(c => c.getState_Designator?.()); if (old.length) { await eda.sch_PrimitiveComponent.delete(old.map(c => c.getState_PrimitiveId())); log.push('parts -' + old.length); }
await eda.dmt_Schematic.modifySchematicPageTitleBlock(true, { Size: { showTitle: false, showValue: false, value: L.size } });
await eda.sch_Document.save();
const ready = async () => { const r = await eda.sch_SourceDocument.waitForPersistReady({ projectId, timeoutMs: 120000 }); await eda.sch_Document.waitForAllDocsConsistent({ timeoutMs: 60000 }); return r.ok; };
await ready();
// 2. library parts
const devs = {}, SYS = await eda.lib_LibrariesList.getSystemLibraryUuid(), key = p => p.dev || p.lcsc, by = Object.fromEntries(spec.parts.map(p => [p.des, p]));
const again = async f => { for (let i = 0; ; i++) try { const v = await f(); if (v) return v; throw new Error('empty answer'); } catch (e) { if (i > 5) throw e; await new Promise(r => setTimeout(r, 1500 * (i + 1))); } };   // the online library drops a request now and then
for (const p of spec.parts) if (!devs[key(p)]) {
  const d = await again(async () => { const r = p.dev ? await eda.lib_Device.get(p.dev, SYS) : await eda.lib_Device.getByLcscIds(p.lcsc); return Array.isArray(r) ? r[0] : r; });
  const sym = d.symbol || d.association.symbol; devs[key(p)] = { d, g: await again(() => eda.lib_Symbol.getGeometry(sym.uuid, sym.libraryUuid)) };
}
const listed = L.groups.flatMap(g => g.des), miss = spec.parts.filter(p => !listed.includes(p.des)).map(p => p.des).concat(listed.filter(d => !by[d])); if (miss.length) throw new Error('sch_groups.json does not match the spec: ' + miss);
// 3. shelf layout inside each block, then blocks on the sheet (y up, from the top left)
const pos = {}, frames = [], blocks = [];
for (const g of L.groups) {
  let cx = 0, cy = 0, h1 = 0, wmax = 0; const at = {};
  for (const des of g.des) { const p = by[des], q = devs[key(p)].g, b = q.fullBBox || q.bodyBBox;
    const sides = new Set((q.pins || []).map(x => x.side)); const top = sides.has('top') ? STUB : 0, bot = sides.has('bottom') ? STUB : 0;
    const w = b.maxX - b.minX + 2 * (STUB + GX), h = b.maxY - b.minY + 2 * GY + top + bot + 20;
    if (cx > 0 && cx + w > g.w) { cx = 0; cy -= h1; h1 = 0; }
    at[des] = [cx + STUB + GX - b.minX, cy - GY - 10 - top - b.maxY]; cx += w; wmax = Math.max(wmax, cx); h1 = Math.max(h1, h); }
  blocks.push({ g, at, W: Math.max(wmax, g.title.length * 8 + 20), H: h1 - cy + 30 });
}
let x0 = 50;
for (const col of [...new Set(L.groups.map(g => g.col))].sort()) { let y0 = L.sheet[1] - 50, wide = 0;      // col, row from sch_groups.json; blocks of one row stand side by side
  for (const row of [...new Set(L.groups.filter(g => g.col === col).map(g => g.row))].sort()) { let bx = x0, tall = 0;
    for (const { g, at, W, H } of blocks.filter(q => q.g.col === col && q.g.row === row)) {
      for (const [d, [x, y]] of Object.entries(at)) pos[d] = [Math.round((bx + x) / 10) * 10, Math.round((y0 - 30 + y) / 10) * 10];
      frames.push([g.title, bx, y0, W, H]); bx += W + 15; tall = Math.max(tall, H); }
    wide = Math.max(wide, bx - x0); y0 -= tall + 15; }
  x0 += wide; }
const low = Math.min(...frames.map(f => f[2] - f[4])); const right = Math.max(...frames.map(f => f[1] + f[3])); if (low < 20 || right > L.sheet[0] - 20) log.push(`WARN blocks run off the sheet: ${low} ${right}`);
if (spec.dryRun) return { frames, low, right, log };
// 4. parts, stubs, frames
let wires = 0, nc = 0;
for (const p of spec.parts) {
  const { d } = devs[key(p)], [x, y] = pos[p.des], base = { ...id, libraryUuid: d.libraryUuid || SYS, name: d.name, x, y, designator: p.des };
  let r; for (let i = 0; i < 6; i++) { try { r = await eda.sch_SourcePrimitiveComponent.add({ ...base, properties: p.value ? { Value: p.value } : {} }); } catch (e) { r = { ok: false, error: { code: 'THROWN', message: String(e.message) } }; } if (r.ok || !/THROWN|NETWORK|FETCH|TIMEOUT|NOT_FOUND|INTERNAL/.test(r.error.code)) break; log.push(`${p.des}: ${r.error.code}, again`); await new Promise(q => setTimeout(q, 1500 * (i + 1))); }
  if (!r.ok) { log.push(`${p.des}: value rejected, ${r.error.code}`); r = await eda.sch_SourcePrimitiveComponent.add(base); }
  if (!r.ok) throw new Error(`add ${p.des}: ${r.error.code} ${r.error.message}`);
  const pid = r.value.primitiveId, gg = await eda.sch_SourcePin.getGeometry({ ...id, primitiveId: pid }); if (!gg.ok) throw new Error(`pins ${p.des}: ${gg.error.code}`);
  const seen = new Set();
  for (const pin of gg.value) { const net = p.nets[pin.pinNumber]; seen.add(pin.pinNumber);
    if (net === undefined) { await eda.sch_SourcePin.setNoConnect({ ...id, primitiveId: pid, pinId: pin.pinId, noConnect: true }); nc++; continue; }
    const dx = pin.side === 'left' ? -STUB : pin.side === 'right' ? STUB : 0, dy = pin.side === 'top' ? STUB : pin.side === 'bottom' ? -STUB : 0;
    const w = await eda.sch_SourcePrimitiveWire.add({ ...id, line: [[pin.x, pin.y], [pin.x + dx, pin.y + dy]], net }); if (!w.ok) throw new Error(`wire ${p.des}.${pin.pinNumber}: ${w.error.code} ${w.error.message}`); wires++; }
  for (const k of Object.keys(p.nets)) if (!seen.has(k)) log.push(`WARN ${p.des} pin ${k} not on symbol`);
}
const persisted = await ready();
for (const [t, x, y, w, h] of frames) { await eda.sch_PrimitiveRectangle.create(x, y, w, h, 0, 0, '#888888', 'none', 1); await eda.sch_PrimitiveText.create(x + 8, y - 6, t, 0, '#333333', null, 14, true, false, false, 1); }
await eda.sch_Document.save(); await ready();
return { placed: spec.parts.length, wires, noConnect: nc, persisted, frames: frames.length, low, log };
