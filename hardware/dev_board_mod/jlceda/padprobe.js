const a = __CLI__.args; const R = v => Math.round(v * 0.0254 * 100) / 100;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const out = {};
for (const c of await eda.pcb_PrimitiveComponent.getAll()) { const d = c.getState_Designator(); if (!a.des.includes(d)) continue; const cx = c.getState_X(), cy = c.getState_Y();
  const ps = await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(c.getState_PrimitiveId());
  const xs = ps.map(p => p.getState_X()), ys = ps.map(p => p.getState_Y());
  out[d] = { rot: c.getState_Rotation(), bbox: [R(Math.min(...xs) - cx), R(Math.min(...ys) - cy), R(Math.max(...xs) - cx), R(Math.max(...ys) - cy)], pads: ps.filter(p => (a.pads || []).includes(p.getState_PadNumber())).map(p => [p.getState_PadNumber(), R(p.getState_X() - cx), R(p.getState_Y() - cy)]) }; }
return out;
