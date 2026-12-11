// Place footprints (mm, board origin bottom-left) and draw a rectangular board outline.
// Args: {board, outline:[w,h], parts:{DES:[x,y,rot]}, probe:[DES...]}
const a = __CLI__.args; const M = v => v / 0.0254;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const comps = await eda.pcb_PrimitiveComponent.getAll();
const byDes = Object.fromEntries(comps.map(c => [c.getState_Designator(), c]));
const log = [];
for (const [des, [x, y, rot, layer]] of Object.entries(a.parts)) {
  const c = byDes[des]; if (!c) { log.push('missing ' + des); continue; }
  await eda.pcb_PrimitiveComponent.modify(c.getState_PrimitiveId(), { x: M(x), y: M(y), rotation: rot || 0, ...(layer ? { layer } : {}) });
}
for (const d of Object.keys(byDes)) if (!(d in a.parts)) log.push('unplaced ' + d);
if (a.outline) {
  const old = await eda.pcb_PrimitivePolyline.getAll?.(undefined, 11);
  if (old) for (const o of old) await eda.pcb_PrimitivePolyline.delete(o.getState_PrimitiveId());
  const [w, h] = a.outline.map(M);
  const poly = eda.pcb_MathPolygon.createPolygon([0, 0, 'L', w, 0, w, h, 0, h, 0, 0]);
  const pl = await eda.pcb_PrimitivePolyline.create('', 11, poly, 10, false);
  log.push('outline ' + !!pl);
}
const probe = {};
for (const d of a.probe || []) {
  const c = (await eda.pcb_PrimitiveComponent.getAll()).find(c => c.getState_Designator() === d);
  const ps = await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(c.getState_PrimitiveId());
  probe[d] = ps.filter((p, i) => i < 2 || i === ps.length - 1).map(p => [p.getState_PadNumber(), +(p.getState_X() * 0.0254).toFixed(2), +(p.getState_Y() * 0.0254).toFixed(2)]);
}
await eda.pcb_Document.save?.();
return { log, probe };
