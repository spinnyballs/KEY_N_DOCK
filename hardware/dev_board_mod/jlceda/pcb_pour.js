// Add rectangular pours (mm) and rebuild them. Args: {board, pours:[{name, net, layer, rect:[x0,y0,x1,y1]}]}
const a = __CLI__.args; const M = v => v / 0.0254;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const names = new Set(a.pours.map(p => p.name));
for (const p of await eda.pcb_PrimitivePour.getAll()) if (names.has(p.getState_PourName?.())) await eda.pcb_PrimitivePour.delete(p.getState_PrimitiveId());
const out = [];
for (const p of a.pours) {
  const [x0, y0, x1, y1] = p.rect.map(M);
  const poly = eda.pcb_MathPolygon.createPolygon([x0, y0, 'L', x1, y0, x1, y1, x0, y1, x0, y0]);
  const r = await eda.pcb_PrimitivePour.create(p.net, p.layer, poly, 'solid', false, p.name);
  out.push(p.name + ':' + !!r);
}
for (const l of [...new Set(a.pours.map(p => p.layer))]) await eda.pcb_PrimitivePour.rebuildCopperRegionsByLayer(l);
const r = await eda.pcb_Drc.checkDetailed({ includeGroups: false }); const by = {}; for (const x of r.violations) { const k = x.ruleName + ' | ' + x.errorType + ' ' + x.obj1Type + '/' + (x.obj2Type || ''); by[k] = (by[k] || 0) + 1; }
await eda.pcb_Document.save?.();
return { out, drc: r.totalCount, by };
