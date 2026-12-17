// Create a board (schematic + PCB pair) and name all of it. Skips boards that already exist.
// Args: {boards:[{board, schematic, pcb, page}]}
const a = __CLI__.args; const pid = (await eda.dmt_Project.getCurrentProjectInfo()).uuid; const out = [];
for (const w of a.boards) {
  if ((await eda.dmt_Board.getAllBoardsInfo()).find(b => b.name === w.board)) { out.push(w.board + ' exists'); continue; }
  const name = await eda.dmt_Board.createBoard(); await eda.dmt_Project.waitForReady(pid, 60000);
  const bi = await eda.dmt_Board.getBoardInfo(name);
  const r = [await eda.dmt_Schematic.modifySchematicName(bi.schematic.uuid, w.schematic), await eda.dmt_Pcb.modifyPcbName(bi.pcb.uuid, w.pcb),
    await eda.dmt_Schematic.modifySchematicPageName(bi.schematic.page[0].uuid, w.page || 'P1'), await eda.dmt_Board.modifyBoardName(name, w.board)];
  await eda.dmt_Project.waitForReady(pid, 60000); out.push(w.board + ' ' + r.join(','));
}
return { out, boards: (await eda.dmt_Board.getAllBoardsInfo()).map(b => [b.name, b.schematic?.name, b.schematic?.page.map(p => p.name).join('/'), b.pcb?.name]) };
