const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const R = v => Math.round(v * 0.0254 * 1000) / 1000;
const lines = (await eda.pcb_PrimitiveLine.getAll()).map(l => [l.getState_Layer(), R(l.getState_StartX()), R(l.getState_StartY()), R(l.getState_EndX()), R(l.getState_EndY()), R(l.getState_LineWidth())]);
const vias = (await eda.pcb_PrimitiveVia.getAll()).map(v => [R(v.getState_X()), R(v.getState_Y()), R(v.getState_Diameter())]);
const pads = [];
for (const c of await eda.pcb_PrimitiveComponent.getAll()) for (const p of await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(c.getState_PrimitiveId())) {
  const pd = p.getState_Pad?.(); pads.push([c.getState_Designator(), p.getState_Layer(), R(p.getState_X()), R(p.getState_Y()), pd ? JSON.stringify(pd).slice(0, 60) : null, p.getState_Rotation?.()]);
}
const comps = (await eda.pcb_PrimitiveComponent.getAll()).map(c => [c.getState_Designator(), R(c.getState_X()), R(c.getState_Y())]);
return a.probe ? { l: lines.slice(0, 2), v: vias.slice(0, 2), p: pads.slice(0, 3) } : { lines, vias, pads, comps };
