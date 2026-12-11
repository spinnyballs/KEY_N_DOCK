// Export a board's PCB fab data into projects/<dir>/. Args: {board, dir, what:["pdf","gerber","bom","cpl"]}
const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const root = (await eda.sys_FileSystem.getProjectsPaths())[0].replace(/\\/g, '/');
const dir = root + '/' + a.dir + '/'; const out = {};
const save = async (f, name) => { if (!f) return 'null'; return (await eda.sys_FileSystem.saveFileToFileSystem(dir, f, name)) + ' ' + f.size; };
const w = a.what || ['pdf', 'gerber', 'bom', 'cpl'];
if (w.includes('pdf')) out.pdf = await save(await eda.pcb_ManufactureData.getPdfFile(a.board, 'paged'), a.board + '_pcb.pdf');
if (w.includes('gerber')) out.gerber = await save(await eda.pcb_ManufactureData.getGerberFile(a.board + '_gerber'), a.board + '_gerber.zip');
if (w.includes('bom')) out.bom = await save(await eda.pcb_ManufactureData.getBomFile(a.board + '_bom', 'csv'), a.board + '_bom.csv');
if (w.includes('cpl')) out.cpl = await save(await eda.pcb_ManufactureData.getPickAndPlaceFile(a.board + '_cpl', 'csv'), a.board + '_cpl.csv');
return out;
