const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const lines = await eda.pcb_PrimitiveLine.getAll(); const vias = await eda.pcb_PrimitiveVia.getAll();
let rats = null; try { rats = (await eda.pcb_Document.getRatlines())?.length; } catch (e) { rats = 'ERR ' + e.message; }
let drc = null;
if (a.drc) { const r = await eda.pcb_Drc.checkDetailed({ includeGroups: false }); const by = {}; for (const x of r.violations) { const k = x.ruleName + ' | ' + x.obj1Type + '/' + (x.obj2Type || ''); by[k] = (by[k] || 0) + 1; } drc = { total: r.totalCount, by, sample: r.violations.slice(0, 5) }; }
return { lines: lines.length, copperLines: lines.filter(l => [1, 2].includes(l.getState_Layer())).length, vias: vias.length, rats, drc };
