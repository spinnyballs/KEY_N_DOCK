// Edit an existing schematic page without rebuilding it (parts keep their identity, so the PCB keeps its placement).
// Args: {schematic, page, remove:[DES...], swap:[{des, lcsc}], repin:[{des, nets:{pin: net | null}}]}  (null = No-Connect)
// swap puts another part on the same symbol and keeps the wires; run sch_dnp.js afterwards (the new part comes in as "in BOM").
const a = __CLI__.args; const STUB = 20;
const projectId = (await eda.dmt_Project.getCurrentProjectInfo()).uuid;
const id = { projectId, schematicName: a.schematic, pageName: a.page };
const out = []; const must = (r, what) => { if (!r.ok) throw new Error(`${what}: ${r.error.code} ${r.error.message}`); return r.value; };
const find = async des => { const g = must(await eda.sch_SourcePrimitiveComponent.get({ ...id, designator: des }), 'get ' + des); return g.primitiveId || g.id; };
for (const des of a.remove || []) {
  const pid = await find(des);
  for (const pin of must(await eda.sch_SourcePin.getGeometry({ ...id, primitiveId: pid }), 'pins ' + des)) must(await eda.sch_SourcePrimitiveWire.removePinWires({ ...id, primitiveId: pid, pinId: pin.pinId }), `wires ${des}.${pin.pinNumber}`);
  must(await eda.sch_SourcePrimitiveComponent.remove({ ...id, primitiveId: pid }), 'remove ' + des); out.push('removed ' + des);
}
for (const { des, lcsc } of a.swap || []) {
  const r = await eda.lib_Device.getByLcscIds(lcsc); const d = Array.isArray(r) ? r[0] : r; if (!d) throw new Error('LCSC not found ' + lcsc);
  must(await eda.sch_SourcePrimitiveComponent.replace({ ...id, primitiveId: await find(des), libraryUuid: d.libraryUuid, name: d.name }), `swap ${des} to ${lcsc}`);
  out.push(`${des} = ${d.name} (${lcsc})`);
}
for (const { des, nets } of a.repin || []) {
  const pid = await find(des); const pins = must(await eda.sch_SourcePin.getGeometry({ ...id, primitiveId: pid }), 'pins ' + des);
  for (const [num, net] of Object.entries(nets)) {
    const pin = pins.find(p => p.pinNumber === num); if (!pin) throw new Error(`${des}.${num} not on symbol`);
    must(await eda.sch_SourcePrimitiveWire.removePinWires({ ...id, primitiveId: pid, pinId: pin.pinId }), `wires ${des}.${num}`);
    must(await eda.sch_SourcePin.setNoConnect({ ...id, primitiveId: pid, pinId: pin.pinId, noConnect: net === null }), `nc ${des}.${num}`);
    if (net !== null) {
      const dx = pin.side === 'left' ? -STUB : pin.side === 'right' ? STUB : 0, dy = pin.side === 'top' ? STUB : pin.side === 'bottom' ? -STUB : 0;
      must(await eda.sch_SourcePrimitiveWire.add({ ...id, line: [[pin.x, pin.y], [pin.x + dx, pin.y + dy]], net }), `wire ${des}.${num}`);
    }
    out.push(`${des}.${num} -> ${net ?? 'NC'}`);
  }
}
must(await eda.sch_SourceDocument.waitForPersistReady({ projectId, timeoutMs: 120000 }), 'persist');
return out;
