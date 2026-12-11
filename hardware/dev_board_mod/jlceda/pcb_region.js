// Keep-out regions (mm). Args: {board, regions:[{name, layer, rect:[x0,y0,x1,y1], rules:[5,6,7]}]}
const a = __CLI__.args; const M = v => v / 0.0254;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const names = new Set(a.regions.map(r => r.name));
for (const r of await eda.pcb_PrimitiveRegion.getAll()) if (names.has(r.getState_RegionName?.())) await eda.pcb_PrimitiveRegion.delete(r.getState_PrimitiveId());
const out = [];
for (const r of a.regions) { const [x0, y0, x1, y1] = r.rect.map(M);
  const poly = eda.pcb_MathPolygon.createPolygon([x0, y0, 'L', x1, y0, x1, y1, x0, y1, x0, y0]);
  const p = await eda.pcb_PrimitiveRegion.create(r.layer, poly, r.rules, r.name); out.push(r.name + ':' + !!p); }
await eda.pcb_Document.save?.();
return out;
