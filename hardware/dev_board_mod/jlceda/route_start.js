const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const job = await eda.pcb_Document.startAutoRouting({ cornerStyle: 0, existingPrimitiveMode: a.keep ? 'keep' : 'remove', optimization: a.opt ?? 1, ...(a.layers ? { layers: a.layers } : {}), ...(a.ignoreNets ? { ignoreNets: a.ignoreNets } : {}), ...(a.engineConfig ? { engineConfig: a.engineConfig } : {}) });
return job;
