// Hand-drawn copper and silkscreen from a spec (mm). Re-runnable.
// Args: {board, clear:["tracks","vias","text","silk"], tracks:[{net,layer,w,pts:[[x,y],...]}], vias:[{net,hole,dia,at:[[x,y],...]}],
//        text:[{t,x,y,h,w,rot,align,layer}], silk:[{w,layer,pts:[[x,y],...]}], names:{DES:[x,y,rot?,h?]|null}}
//        rip:[{net, rect:[x0,y0,x1,y1], layers?}]} first deletes the vias of that net inside the rectangle and the tracks lying fully in it.
// align: 2 left, 5 centre, 8 right (middle height). names moves a part's own designator text (centred), null hides it.
const a = __CLI__.args; const M = v => v / 0.0254; const clear = new Set(a.clear || []);
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const n = { delTracks: 0, delVias: 0, delText: 0, delSilk: 0, tracks: 0, vias: 0, text: 0, silk: 0 };
const isSilk = L => L === 3 || L === 4;
if (clear.has('tracks')) for (const l of await eda.pcb_PrimitiveLine.getAll()) if (!isSilk(l.getState_Layer())) { await eda.pcb_PrimitiveLine.delete(l.getState_PrimitiveId()); n.delTracks++; }
if (clear.has('silk')) for (const L of [3, 4]) for (const p of (await eda.pcb_PrimitivePolyline.getAll(undefined, L)) || []) { await eda.pcb_PrimitivePolyline.delete(p.getState_PrimitiveId()); n.delSilk++; }
if (clear.has('vias')) for (const v of await eda.pcb_PrimitiveVia.getAll()) { await eda.pcb_PrimitiveVia.delete(v.getState_PrimitiveId()); n.delVias++; }
if (clear.has('text')) for (const s of await eda.pcb_PrimitiveString.getAll()) { await eda.pcb_PrimitiveString.delete(s.getState_PrimitiveId()); n.delText++; }
for (const r of a.rip || []) { const [x0, y0, x1, y1] = r.rect.map(M), inR = (x, y) => x >= x0 && x <= x1 && y >= y0 && y <= y1;
  for (const l of await eda.pcb_PrimitiveLine.getAll()) if (l.getState_Net() === r.net && (!r.layers || r.layers.includes(l.getState_Layer())) && inR(l.getState_StartX(), l.getState_StartY()) && inR(l.getState_EndX(), l.getState_EndY())) { await eda.pcb_PrimitiveLine.delete(l.getState_PrimitiveId()); n.delTracks++; }
  for (const v of await eda.pcb_PrimitiveVia.getAll()) if (v.getState_Net() === r.net && inR(v.getState_X(), v.getState_Y())) { await eda.pcb_PrimitiveVia.delete(v.getState_PrimitiveId()); n.delVias++; } }
for (const t of a.tracks || []) for (let i = 1; i < t.pts.length; i++) { const [p, q] = [t.pts[i - 1], t.pts[i]].map(r => r.map(M));
  if (await eda.pcb_PrimitiveLine.create(t.net, t.layer || 1, p[0], p[1], q[0], q[1], M(t.w), false)) n.tracks++; }
for (const s of a.silk || []) { const [p, ...r] = s.pts.map(q => q.map(M));   // PrimitiveLine.create throws on the silkscreen layers, so silk is polylines
  if (await eda.pcb_PrimitivePolyline.create('', s.layer || 3, eda.pcb_MathPolygon.createPolygon([...p, 'L', ...r.flat()]), M(s.w || 0.15), false)) n.silk++; }
for (const v of a.vias || []) for (const [x, y] of v.at) if (await eda.pcb_PrimitiveVia.create(v.net, M(x), M(y), M(v.hole || 0.3), M(v.dia || 0.6))) n.vias++;
for (const s of a.text || []) { const L = s.layer || 3;
  if (await eda.pcb_PrimitiveString.create(L, M(s.x), M(s.y), s.t, 'default', M(s.h || 1), M(s.w || 0.15), s.align || 5, s.rot || 0, false, 0, false, false)) n.text++; }   // bottom text is mirrored by the editor; the mirror flag would undo that
if (a.names) { const at = {}; for (const x of await eda.pcb_PrimitiveAttribute.getAll()) if (x.getState_Key() === 'Designator') at[x.getState_Value()] = x.getState_PrimitiveId();
  n.names = 0; for (const [des, q] of Object.entries(a.names)) { if (!at[des]) throw new Error('no designator text ' + des);
    await eda.pcb_PrimitiveAttribute.modify(at[des], q ? { valueVisible: true, x: M(q[0]), y: M(q[1]), rotation: q[2] || 0, alignMode: 5, fontSize: M(q[3] || 1), lineWidth: M(0.15) } : { valueVisible: false }); n.names++; } }
await eda.pcb_Document.save?.();
// Count what is really on the board: DRC does not notice missing stitching vias, text or silk.
const want = { vias: (a.vias || []).reduce((k, v) => k + v.at.length, 0), text: (a.text || []).length, silk: (a.silk || []).length, tracks: (a.tracks || []).reduce((k, t) => k + t.pts.length - 1, 0) };
for (const [k, v] of Object.entries(want)) if (n[k] !== v) throw new Error(`${k}: made ${n[k]} of ${v}`);
return n;
