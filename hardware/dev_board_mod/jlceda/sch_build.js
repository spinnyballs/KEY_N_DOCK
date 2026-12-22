// Build a schematic page from a spec: places each part by LCSC code and gives every pin a short
// labelled wire stub (net by name). Args: the spec JSON ({schematic, page, parts:[{des,lcsc,value,nets,dnp}]}).
// A part may name a system-library device by uuid instead ({dev: uuid}).
const spec = __CLI__.args;
const projectId = (await eda.dmt_Project.getCurrentProjectInfo()).uuid;
const id = { projectId, schematicName: spec.schematic, pageName: spec.page };
const STUB = 20, PADX = spec.padX ?? 60, PADY = spec.padY ?? 12, ROWW = spec.rowWidth || 1100;
const log = [];
// 1. remove parts with the same designators (re-run safety)
for (const p of spec.parts) {
  const g = await eda.sch_SourcePrimitiveComponent.get({ ...id, designator: p.des });
  if (g.ok && g.value) {
    const pid = g.value.primitiveId || g.value.id;
    await eda.sch_SourcePin.getGeometry({ ...id, primitiveId: pid }).then(async gg => { if (gg.ok) for (const pin of gg.value) await eda.sch_SourcePrimitiveWire.removePinWires?.({ ...id, primitiveId: pid, pinId: pin.pinId }); });
    const rm = await eda.sch_SourcePrimitiveComponent.remove({ ...id, primitiveId: pid });
    log.push(`removed ${p.des}: ${rm.ok}`);
  }
}
// 2. resolve devices + geometry
const devs = {};
const SYS = await eda.lib_LibrariesList.getSystemLibraryUuid(), key = p => p.dev || p.lcsc;
for (const p of spec.parts) {
  if (!devs[key(p)]) {
    const r = p.dev ? await eda.lib_Device.get(p.dev, SYS) : await eda.lib_Device.getByLcscIds(p.lcsc); const d = Array.isArray(r) ? r[0] : r;
    if (!d) throw new Error('part not found ' + key(p));
    const sym = d.symbol || d.association.symbol;
    const g = await eda.lib_Symbol.getGeometry(sym.uuid, sym.libraryUuid);
    devs[key(p)] = { d, g };
  }
}
// 3. shelf layout (largest first keeps rows tidy)
const order = [...spec.parts].sort((a, b) => { const A = devs[key(a)].g.bodyBBox, B = devs[key(b)].g.bodyBBox; return (B.maxY - B.minY) - (A.maxY - A.minY); });
const X0 = spec.originX ?? 40, Y0 = spec.originY ?? 800; let cx = 0, cy = 0, rowH = 0; const pos = {};
for (const p of order) {
  const bb = devs[key(p)].g.fullBBox || devs[key(p)].g.bodyBBox;
  const w = (bb.maxX - bb.minX) + 2 * (STUB + PADX), h = (bb.maxY - bb.minY) + 2 * (STUB + PADY);
  if (cx > 0 && cx + w > ROWW) { cx = 0; cy -= rowH; rowH = 0; }
  const x = X0 + Math.round((cx + STUB + PADX - bb.minX) / 10) * 10, y = Y0 + Math.round((cy - STUB - PADY - bb.maxY) / 10) * 10;
  pos[p.des] = [x, y]; cx += w; rowH = Math.max(rowH, h);
}
// 4. place + stubs
const placed = {};
for (const p of spec.parts) {
  const { d } = devs[key(p)]; const [x, y] = pos[p.des];
  const props = {}; if (p.value) props['Value'] = p.value;
  let r = await eda.sch_SourcePrimitiveComponent.add({ ...id, libraryUuid: d.libraryUuid, name: d.name, x, y, designator: p.des, properties: props });
  if (!r.ok) { r = await eda.sch_SourcePrimitiveComponent.add({ ...id, libraryUuid: d.libraryUuid, name: d.name, x, y, designator: p.des }); log.push(`${p.des}: props rejected`); }
  if (!r.ok) throw new Error(`add ${p.des}: ${r.error.code} ${r.error.message}`);
  const pid = r.value.primitiveId; placed[p.des] = pid;
  const gg = await eda.sch_SourcePin.getGeometry({ ...id, primitiveId: pid });
  if (!gg.ok) throw new Error(`pins ${p.des}: ${gg.error.code}`);
  const seen = new Set();
  for (const pin of gg.value) {
    const net = p.nets[pin.pinNumber] ?? p.nets['name:' + pin.pinName];
    if (net === undefined) { await eda.sch_SourcePin.setNoConnect({ ...id, primitiveId: pid, pinId: pin.pinId, noConnect: true }); seen.add(pin.pinNumber); continue; }
    seen.add(pin.pinNumber);
    const dx = pin.side === 'left' ? -STUB : pin.side === 'right' ? STUB : 0;
    const dy = pin.side === 'top' ? STUB : pin.side === 'bottom' ? -STUB : 0;
    const w = await eda.sch_SourcePrimitiveWire.add({ ...id, line: [[pin.x, pin.y], [pin.x + dx, pin.y + dy]], net });
    if (!w.ok) throw new Error(`wire ${p.des}.${pin.pinNumber}: ${w.error.code} ${w.error.message}`);
  }
  for (const k of Object.keys(p.nets)) if (!k.startsWith('name:') && !seen.has(k)) log.push(`WARN ${p.des} pin ${k} not on symbol`);
}
const pr = await eda.sch_SourceDocument.waitForPersistReady({ projectId, timeoutMs: 120000 });
return { placed: Object.keys(placed).length, persisted: pr.ok, log };
