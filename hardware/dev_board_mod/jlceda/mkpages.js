const a = __CLI__.args; const pid = (await eda.dmt_Project.getCurrentProjectInfo()).uuid;
let sch = (await eda.dmt_Schematic.getAllSchematicsInfo()).find(s => s.name === a.schematic);
const names = a.pages; const out = [];
for (let i = 0; i < names.length; i++) {
  sch = (await eda.dmt_Schematic.getAllSchematicsInfo()).find(s => s.name === a.schematic);
  if (sch.page.find(p => p.name === names[i])) continue;
  let pg = sch.page[i];
  if (!pg) { const u = await eda.dmt_Schematic.createSchematicPage(sch.uuid); await eda.dmt_Project.waitForReady(pid, 60000); pg = { uuid: u }; }
  out.push(await eda.dmt_Schematic.modifySchematicPageName(pg.uuid, names[i]));
}
await eda.dmt_Project.waitForReady(pid, 60000);
return { out, pages: (await eda.dmt_Schematic.getAllSchematicsInfo()).find(s => s.name === a.schematic).page.map(p => p.name) };
