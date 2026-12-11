// Delete all pours on a board (before a full reroute). Args: {board}
const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const t = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(t || b.pcb.uuid, 60000);
const ps = await eda.pcb_PrimitivePour.getAll(); for (const p of ps) await eda.pcb_PrimitivePour.delete(p.getState_PrimitiveId());
await eda.pcb_Document.save?.(); return ps.length;
