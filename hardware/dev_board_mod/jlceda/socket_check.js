// Check a breakout's edge headers against its carrier sockets, module IC side up, pins down (no flip):
// pads matched by position relative to the column centre; reports pin pairs, positions and nets.
// Args: {pairs:[{board, des:[J1,J2], carrier:[J_U1L,J_U1R]}], toBottom: bool}
const a = __CLI__.args; const mm = v => v * 0.0254;
const open = async name => { const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === name); const t = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(t || b.pcb.uuid, 60000); };
const padsOf = async des => { const out = []; for (const c of await eda.pcb_PrimitiveComponent.getAll()) { if (!des.includes(c.getState_Designator())) continue;
  for (const p of await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(c.getState_PrimitiveId())) out.push({ id: c.getState_Designator() + '.' + p.getState_PadNumber(), x: mm(p.getState_X()), y: mm(p.getState_Y()), net: p.getState_Net(), layer: c.getState_Layer() }); } return out; };
const norm = ps => { const cx = ps.reduce((s, p) => s + p.x, 0) / ps.length, cy = ps.reduce((s, p) => s + p.y, 0) / ps.length; return ps.map(p => ({ ...p, rx: +(p.x - cx).toFixed(2), ry: +(p.y - cy).toFixed(2) })); };
const res = {};
for (const pr of a.pairs) {
  await open(pr.board);
  if (a.toBottom) { for (const c of await eda.pcb_PrimitiveComponent.getAll()) if (pr.des.includes(c.getState_Designator())) await eda.pcb_PrimitiveComponent.modify(c.getState_PrimitiveId(), { layer: 2 }); await eda.pcb_Document.save?.(); }
  const m = norm(await padsOf(pr.des));
  let drc = null; if (a.toBottom) { const r = await eda.pcb_Drc.checkDetailed({ includeGroups: false }); drc = r.totalCount; }
  await open('carrier_100x100');
  const c = norm(await padsOf(pr.carrier));
  const rows = []; let miss = 0;
  for (const p of m) { const q = c.find(q => Math.abs(q.rx - p.rx) < 0.05 && Math.abs(q.ry - p.ry) < 0.05); if (!q) miss++; rows.push(`${p.id}(${p.net}) -> ${q ? q.id + '(' + q.net + ')' : 'NONE'}`); }
  res[pr.board] = { layer: m[0].layer, drc, matched: m.length - miss, of: m.length, rows };
}
return res;
