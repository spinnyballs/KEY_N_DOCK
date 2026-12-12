// Carrier J1 hand fix after each autoroute: the router runs the USB_VBUS_RAW stub 0.02 mm off the J1 A1B12 GND pad
// and drops a GND line on In1 through the J1 shell slot. Move the stub to y 66.60 and delete In1 GND lines near the slot.
// Args: {board}
const a = __CLI__.args; const M = v => v / 0.0254, mm = v => v * 0.0254;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const t = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(t || b.pcb.uuid, 60000);
const out = [];
for (const l of await eda.pcb_PrimitiveLine.getAll()) {
  const n = l.getState_Net(), L = l.getState_Layer(); const [sx, sy, ex, ey] = [l.getState_StartX(), l.getState_StartY(), l.getState_EndX(), l.getState_EndY()].map(mm);
  const near = (x, y) => Math.abs(x - 7.0) < 0.05 && Math.abs(y - 66.75) < 0.05;
  if (n === 'USB_VBUS_RAW' && L === 1 && near(ex, ey)) { await eda.pcb_PrimitiveLine.modify(l.getState_PrimitiveId(), { endX: M(6.95), endY: M(66.60) }); out.push('stub end'); }
  else if (n === 'USB_VBUS_RAW' && L === 1 && near(sx, sy)) { await eda.pcb_PrimitiveLine.modify(l.getState_PrimitiveId(), { startX: M(6.95), startY: M(66.60), ...(Math.abs(ey - 66.75) < 0.05 ? { endY: M(66.60) } : {}) }); out.push('stub start'); }
  else if (n === 'GND' && L === 15 && Math.min(sx, ex) < 7.5 && Math.max(sx, ex) > 4.5 && Math.min(sy, ey) < 68.5 && Math.max(sy, ey) > 65.5) { await eda.pcb_PrimitiveLine.delete(l.getState_PrimitiveId()); out.push('In1 GND line'); }
}
await eda.pcb_Document.save?.(); return out;
