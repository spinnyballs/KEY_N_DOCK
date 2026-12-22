// Plain rectangular outline, optional round-ended edge notches, plus M3 screw holes (3.2 mm NPTH). mm, origin bottom-left, y up. Re-runnable.
// v2: the v1 snap seam and its mouse bites are gone (the IR parts moved to cabled boards); git history has the seam version.
// Args: {board, size:[w,h], holeD (screw hole, default 3.2), holes:[[x,y],...], notches:[{edge:"left"|"right"|"top"|"bottom", at, w, depth}]}   at = x or y of the notch centre
const a = __CLI__.args; const M = v => v / 0.0254; const [W, H] = a.size;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const log = [];
// Walk the four edges counter-clockwise; s = distance along the edge, d = distance into the board.
const edges = { bottom: [W, (s, d) => [s, d], v => v], right: [H, (s, d) => [W - d, s], v => v], top: [W, (s, d) => [W - s, H - d], v => W - v], left: [H, (s, d) => [d, H - s], v => H - v] };
const pts = [];
for (const [name, [, P, toS]] of Object.entries(edges)) {
  pts.push(P(0, 0));
  for (const q of (a.notches || []).filter(q => q.edge === name).map(q => ({ ...q, s: toS(q.at) })).sort((m, n) => m.s - n.s)) {
    const r = q.w / 2; pts.push(P(q.s - r, 0));
    for (let i = 0; i <= 16; i++) { const t = Math.PI * (1 - i / 16); pts.push(P(q.s + r * Math.cos(t), q.depth - r + r * Math.sin(t))); }
    pts.push(P(q.s + r, 0));
  }
}
pts.push([0, 0]);
for (const o of (await eda.pcb_PrimitivePolyline.getAll(undefined, 11)) || []) await eda.pcb_PrimitivePolyline.delete(o.getState_PrimitiveId());
const [p0, ...rest] = pts.map(p => p.map(M));
log.push('outline ' + !!(await eda.pcb_PrimitivePolyline.create('', 11, eda.pcb_MathPolygon.createPolygon([...p0, 'L', ...rest.flat()]), 10, false)) + ', notches ' + (a.notches || []).length);
let gone = 0;   // free pads made by this script: H = screw hole, MB = v1 mouse bite
for (const p of (await eda.pcb_PrimitivePad.getAll()) || []) if (/^(MB|H)\d+$/.test(p.getState_PadNumber())) { await eda.pcb_PrimitivePad.delete(p.getState_PrimitiveId()); gone++; }
let i = 0;
for (const [x, y] of a.holes || []) await eda.pcb_PrimitivePad.create(12, 'H' + (++i), M(x), M(y), 0, ['ELLIPSE', M(a.holeD || 3.2), M(a.holeD || 3.2)], '', ['ROUND', M(a.holeD || 3.2)], 0, 0, 0, false, 0);
log.push(`removed ${gone} free pads, made ${i} holes`);
await eda.pcb_Document.save?.();
return log;
