// Set addIntoBom=false for DNP designators. Args: {board, dnp:[...]}
const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const d = new Set(a.dnp); const out = [];
for (const c of await eda.pcb_PrimitiveComponent.getAll()) { const des = c.getState_Designator(); const want = !d.has(des); if (c.getState_AddIntoBom() !== want) { await eda.pcb_PrimitiveComponent.modify(c.getState_PrimitiveId(), { addIntoBom: want }); out.push(des + '=' + want); } }
await eda.pcb_Document.save?.();
return out;
