// Delete every copper track and via on a board (pours, outline, text and parts stay). Args: {board}
const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const t = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(t || b.pcb.uuid, 60000);
const L = (await eda.pcb_PrimitiveLine.getAll()).filter(l => [1, 2, 15, 16].includes(l.getState_Layer())).map(l => l.getState_PrimitiveId());
const V = (await eda.pcb_PrimitiveVia.getAll()).map(v => v.getState_PrimitiveId());
if (L.length) await eda.pcb_PrimitiveLine.delete(L); if (V.length) await eda.pcb_PrimitiveVia.delete(V);
await eda.pcb_Document.save?.(); return { tracks: L.length, vias: V.length, left: [(await eda.pcb_PrimitiveLine.getAll()).length, (await eda.pcb_PrimitiveVia.getAll()).length] };
