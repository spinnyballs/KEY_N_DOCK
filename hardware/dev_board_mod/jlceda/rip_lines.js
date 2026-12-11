// Delete copper lines by primitive id (for a keep-mode reroute). Args: {board, ids:[...]}
const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const r = await eda.pcb_PrimitiveLine.delete(a.ids); await eda.pcb_Document.save?.(); return r;
