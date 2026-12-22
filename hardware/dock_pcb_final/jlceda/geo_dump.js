// Real geometry of every part on a board, mm, board coordinates: pads (number, net, x, y, turn, shape, layer, hole) and the outline box. Args: {board, only:[DES...]}
const a = __CLI__.args; const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const mm = v => +(v * 0.0254).toFixed(3), out = {};
for (const c of await eda.pcb_PrimitiveComponent.getAll()) {
  const des = c.getState_Designator(); if (a.only && !a.only.includes(des)) continue;
  const id = c.getState_PrimitiveId(), ps = await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(id), bb = await eda.pcb_Primitive.getPrimitivesBBox([id]).catch(() => null);
  out[des] = { at: [mm(c.getState_X()), mm(c.getState_Y())], rot: c.getState_Rotation(), layer: c.getState_Layer(), box: bb && [mm(bb.minX), mm(bb.minY), mm(bb.maxX), mm(bb.maxY)],
    pads: ps.map(p => [p.getState_PadNumber(), p.getState_Net() || '', mm(p.getState_X()), mm(p.getState_Y()), p.getState_Rotation(), (p.getState_Pad() || []).slice(0, 3).map((v, i) => i ? mm(v) : v).join(' '), p.getState_Layer(), p.getState_Hole() ? 1 : 0]) };
}
return out;
