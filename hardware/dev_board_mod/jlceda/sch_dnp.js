// Mark DNP parts as not-in-BOM in the schematic too (so PCB and schematic netlists agree after import).
// Args: {schematic, dnp:[designators]} — walks every page of the schematic.
const a = __CLI__.args;
const sch = (await eda.dmt_Schematic.getAllSchematicsInfo()).find(s => s.name === a.schematic);
const out = [];
for (const page of sch.page) {
  const tab = await eda.dmt_EditorControl.openDocument(page.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || page.uuid, 60000);
  for (const c of await eda.sch_PrimitiveComponent.getAll()) {
    const d = c.getState_Designator?.(); if (!d) continue;
    const want = !a.dnp.includes(d);
    if (c.getState_AddIntoBom?.() !== want) { await eda.sch_PrimitiveComponent.modify(c.getState_PrimitiveId(), { addIntoBom: want }); out.push(d + '=' + want); }
  }
  await eda.sch_Document.save?.();
}
return out;
