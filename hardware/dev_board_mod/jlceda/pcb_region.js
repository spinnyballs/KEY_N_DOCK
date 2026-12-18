// Keep-out regions (mm), replacing every region on the board. Rules: 5 no tracks, 6 no fills, 7 no pours.
// Args: {board, regions:[{name, layer, rect:[x0,y0,x1,y1] | circle:[x,y,r], rules:[5,6,7]}]}
const a = __CLI__.args; const M = v => v / 0.0254;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
for (const r of await eda.pcb_PrimitiveRegion.getAll()) await eda.pcb_PrimitiveRegion.delete(r.getState_PrimitiveId());
const out = [];
for (const r of a.regions) {
  const pts = r.circle ? Array.from({ length: 25 }, (_, i) => [r.circle[0] + r.circle[2] * Math.cos(i * Math.PI / 12), r.circle[1] + r.circle[2] * Math.sin(i * Math.PI / 12)])
    : [[0, 1], [2, 1], [2, 3], [0, 3], [0, 1]].map(([i, j]) => [r.rect[i], r.rect[j]]);
  const [p0, ...rest] = pts.map(p => p.map(M)); const poly = eda.pcb_MathPolygon.createPolygon([...p0, 'L', ...rest.flat()]);
  const p = await eda.pcb_PrimitiveRegion.create(r.layer, poly, r.rules, r.name); out.push(r.name + ':' + !!p); }
await eda.pcb_Document.save?.();
return out;
