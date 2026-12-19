// Add pours (mm) and rebuild them. Args: {board, pours:[{name, net, layer, rect:[x0,y0,x1,y1] | poly:[[x,y],...]}]}   poly = any closed outline, first point not repeated
const a = __CLI__.args; const M = v => v / 0.0254;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const names = new Set(a.pours.map(p => p.name));
for (const p of await eda.pcb_PrimitivePour.getAll()) if (names.has(p.getState_PourName?.())) await eda.pcb_PrimitivePour.delete(p.getState_PrimitiveId());
const out = [];
for (const p of a.pours) {
  const q = (p.poly || [[p.rect[0], p.rect[1]], [p.rect[2], p.rect[1]], [p.rect[2], p.rect[3]], [p.rect[0], p.rect[3]]]).map(r => r.map(M));
  const poly = eda.pcb_MathPolygon.createPolygon([...q[0], 'L', ...q.slice(1).flat(), ...q[0]]);
  const r = await eda.pcb_PrimitivePour.create(p.net, p.layer, poly, 'solid', false, p.name);
  out.push(p.name + ':' + !!r);
}
for (const l of [...new Set(a.pours.map(p => p.layer))]) await eda.pcb_PrimitivePour.rebuildCopperRegionsByLayer(l);
const r = await eda.pcb_Drc.checkDetailed({ includeGroups: false }); const by = {}; for (const x of r.violations) { const k = x.ruleName + ' | ' + x.errorType + ' ' + x.obj1Type + '/' + (x.obj2Type || ''); by[k] = (by[k] || 0) + 1; }
await eda.pcb_Document.save?.();
return { out, drc: r.totalCount, by };
