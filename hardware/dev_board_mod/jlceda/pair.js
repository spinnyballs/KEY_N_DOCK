// Joined boards (made by mk_pair.py): fill the ground pours, run the DRC, dump the copper, write the order files.
// Args: {pcb:"pair_chips"|"pair_ir", do:["pour","drc","dump","export"], dir:"KND dev_board_mod/exports/<pcb>"}
const a = __CLI__.args; const out = {}; const mm = v => +(v * 0.0254).toFixed(4);
for (let i = 0; i < 40 && !(await eda.dmt_Pcb.getAllPcbsInfo())?.length; i++) await new Promise(r => setTimeout(r, 1000));
const p = (await eda.dmt_Pcb.getAllPcbsInfo()).find(x => x.name === a.pcb); if (!p) throw new Error('no PCB ' + a.pcb);
const tab = await eda.dmt_EditorControl.openDocument(p.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || p.uuid, 60000);
if (a.do.includes('pour')) {
  for (const l of [...new Set((await eda.pcb_PrimitivePour.getAll()).map(q => q.getState_Layer()))]) await eda.pcb_PrimitivePour.rebuildCopperRegionsByLayer(l);
  out.saved = await eda.pcb_Document.save?.();
}
if (a.do.includes('drc')) { const r = await eda.pcb_Drc.checkDetailed({ includeGroups: false }); out.drc = r.violations.slice(0, 40); out.drcTotal = r.totalCount; }
if (a.do.includes('dump')) {
  out.tracks = (await eda.pcb_PrimitiveLine.getAll()).map(l => [l.getState_Net(), l.getState_Layer(), mm(l.getState_StartX()), mm(l.getState_StartY()), mm(l.getState_EndX()), mm(l.getState_EndY()), mm(l.getState_LineWidth())]);
  out.vias = (await eda.pcb_PrimitiveVia.getAll()).map(v => [v.getState_Net(), mm(v.getState_X()), mm(v.getState_Y()), mm(v.getState_Diameter()), mm(v.getState_HoleDiameter())]);
  out.pads = [];
  for (const c of await eda.pcb_PrimitiveComponent.getAll()) for (const q of await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(c.getState_PrimitiveId())) out.pads.push([c.getState_Designator() + '.' + q.getState_PadNumber(), q.getState_Net(), q.getState_Layer(), mm(q.getState_X()), mm(q.getState_Y()), q.getState_Rotation()]);
}
if (a.do.includes('export')) {
  const dir = (await eda.sys_FileSystem.getProjectsPaths())[0].replace(/\\/g, '/') + '/' + a.dir + '/'; const n = a.pcb;
  const save = async (f, name) => f ? (await eda.sys_FileSystem.saveFileToFileSystem(dir, f, name)) + ' ' + f.size : 'null';
  out.files = [await save(await eda.pcb_ManufactureData.getGerberFile(n + '_gerber'), n + '_gerber.zip'), await save(await eda.pcb_ManufactureData.getBomFile(n + '_bom', 'csv'), n + '_bom.csv'),
    await save(await eda.pcb_ManufactureData.getPickAndPlaceFile(n + '_cpl', 'csv'), n + '_cpl.csv'), await save(await eda.pcb_ManufactureData.getPdfFile(n, 'paged'), n + '_pcb.pdf')];
}
return out;
