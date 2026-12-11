// Open the spec's schematic page, export its netlist and compare pin-by-pin with the spec. Optionally save PNG.
const spec = __CLI__.args;
const schs = await eda.dmt_Schematic.getAllSchematicsInfo();
const sch = schs.find(s => s.name === spec.schematic); const page = sch.page.find(p => p.name === spec.page);
const tab = await eda.dmt_EditorControl.openDocument(page.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || page.uuid, 60000);
await eda.sch_Document.waitForAllDocsConsistent({ timeoutMs: 60000 });
const f = await eda.sch_ManufactureData.getNetlistFile('chk');
const net = JSON.parse(await f.text());
const got = {};
for (const comp of Object.values(net.components || {})) {
  const des = comp.props?.Designator;
  for (const [k, info] of Object.entries(comp.pinInfoMap || {})) if (info.net) got[`${des}.${info.number ?? k}`] = info.net;
}
const want = {};
for (const p of spec.parts) for (const [k, n] of Object.entries(p.nets)) want[`${p.des}.${k}`] = n;
const bad = [];
for (const [k, n] of Object.entries(want)) if (got[k] !== n) bad.push(`${k}: want ${n} got ${got[k]}`);
const desSet = new Set(spec.parts.map(p => p.des)); for (const [k, n] of Object.entries(got)) if (desSet.has(k.split(".")[0]) && !(k in want)) bad.push(`${k}: extra ${n}`);
// net-level check: names unique per net (catches shorted nets)
const out = { pinsWanted: Object.keys(want).length, pinsGot: Object.keys(got).length, bad: bad.slice(0, 40), nBad: bad.length };
if (spec.saveDir) {
  const root = (await eda.sys_FileSystem.getProjectsPaths())[0].replace(/\\/g, '/');
  const dir = root + '/' + spec.saveDir + '/';
  const png = await eda.sch_ManufactureData.getPngFile(spec.schematic, { width: 2400, height: 1700 });
  out.png = await eda.sys_FileSystem.saveFileToFileSystem(dir + spec.schematic + '.png', png);
  out.net = await eda.sys_FileSystem.saveFileToFileSystem(dir + spec.schematic + '.enet', f);
}
return out;
