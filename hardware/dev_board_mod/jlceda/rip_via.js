// Delete vias by id plus the copper lines that end on them, so a 'keep' reroute can redo that link.
// Args: {board, vias:[id...]}
const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const vias = (await eda.pcb_PrimitiveVia.getAll()).filter(v => a.vias.includes(v.getState_PrimitiveId()));
const lines = await eda.pcb_PrimitiveLine.getAll(); const out = [];
for (const v of vias) {
  const x = v.getState_X(), y = v.getState_Y(), net = v.getState_Net();
  const hit = lines.filter(l => l.getState_Net() === net && [[l.getState_StartX(), l.getState_StartY()], [l.getState_EndX(), l.getState_EndY()]].some(([px, py]) => Math.hypot(px - x, py - y) < 1));
  for (const l of hit) await eda.pcb_PrimitiveLine.delete(l.getState_PrimitiveId());
  await eda.pcb_PrimitiveVia.delete(v.getState_PrimitiveId());
  out.push({ net, x: +(x * 0.0254).toFixed(2), y: +(y * 0.0254).toFixed(2), lines: hit.length });
}
await eda.pcb_Document.save?.();
return out;
