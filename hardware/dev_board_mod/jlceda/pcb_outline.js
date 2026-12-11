// Draw the carrier outline as Rev A: Key y 47..100, Dock y 0..45, 2 mm routed seam with mouse-bite tabs,
// plus NPTH mouse bites (0.55 mm) and M3 mounting holes (3.2 mm). mm, origin bottom-left, y up.
// Args: {board, holes:[[x,y],...], bites:[[x,y],...]}
const a = __CLI__.args; const M = v => v / 0.0254;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const log = [];
const old = await eda.pcb_PrimitivePolyline.getAll?.(undefined, 11);
if (old) for (const o of old) await eda.pcb_PrimitivePolyline.delete(o.getState_PrimitiveId());
// semicircle points around centre (cx, 46), r 1, from angle a0 to a1 (deg)
const arc = (cx, a0, a1) => { const p = []; for (let i = 1; i < 8; i++) { const t = (a0 + (a1 - a0) * i / 8) * Math.PI / 180; p.push(cx + Math.cos(t), 46 + Math.sin(t)); } return p; };
// outer path, counter-clockwise from (0,0)
const outer = [0, 0, 100, 0, 100, 45, 86, 45, ...arc(86, 270, 90), 86, 47, 100, 47, 100, 100, 0, 100, 0, 47, 14, 47, ...arc(14, 90, -90), 14, 45, 0, 45, 0, 0];
const slot = (x0, x1) => [x0, 45, x1, 45, ...arc(x1, -90, 90), x1, 47, x0, 47, ...arc(x0, 90, 270), x0, 45];
for (const pts of [outer, slot(22, 46), slot(54, 78)]) {
  const m = pts.map(M); const src = [m[0], m[1], 'L', ...m.slice(2)];
  const pl = await eda.pcb_PrimitivePolyline.create('', 11, eda.pcb_MathPolygon.createPolygon(src), 10, false);
  log.push('outline ' + !!pl);
}
// clear earlier free NPTH pads we made (padNumber starts with MB/H)
const pads = (await eda.pcb_PrimitivePad.getAll?.()) || [];
for (const p of pads) { const n = p.getState_PadNumber(); if (/^(MB|H)\d+$/.test(n)) await eda.pcb_PrimitivePad.delete(p.getState_PrimitiveId()); }
let i = 0;
for (const [x, y] of a.bites || []) { await eda.pcb_PrimitivePad.create(12, 'MB' + (++i), M(x), M(y), 0, ['ELLIPSE', M(0.55), M(0.55)], '', ['ROUND', M(0.55)], 0, 0, 0, false, 0); }
i = 0;
for (const [x, y] of a.holes || []) { await eda.pcb_PrimitivePad.create(12, 'H' + (++i), M(x), M(y), 0, ['ELLIPSE', M(3.2), M(3.2)], '', ['ROUND', M(3.2)], 0, 0, 0, false, 0); }
log.push('bites ' + (a.bites || []).length + ' holes ' + (a.holes || []).length);
await eda.pcb_Document.save?.();
return { log };
