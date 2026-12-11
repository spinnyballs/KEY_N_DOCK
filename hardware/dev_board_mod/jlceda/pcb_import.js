// Open a board's PCB and import changes from its schematic (headless force mode); report components.
const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const ok = a.noImport ? 'skipped' : await eda.pcb_Document.importChanges(b.schematic.uuid, true);
const comps = await eda.pcb_PrimitiveComponent.getAll();
const out = comps.map(c => [c.getState_Designator(), c.getState_X(), c.getState_Y(), c.getState_Rotation(), c.getState_Layer(), c.getState_SupplierId?.()]);
let pads = null;
if (a.padsOf) { const c = comps.find(c => c.getState_Designator() === a.padsOf); const ps = await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(c.getState_PrimitiveId()); pads = ps.slice(0, 4).map(p => [p.getState_PadNumber?.(), p.getState_X(), p.getState_Y(), p.getState_Net?.()]); }
return { ok, n: comps.length, out, pads };
