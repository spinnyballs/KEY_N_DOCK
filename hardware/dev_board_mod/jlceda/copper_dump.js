// All copper of a board in mm, for offline checks (place_check.py, the label scripts). Args: {board}
// Returns {tracks:[[net,layer,x0,y0,x1,y1,w,id]], vias:[[net,x,y,dia,hole,id]], pads:[[des.pad,net,layer,x,y,[w,h],rot,hole]]}   hole only on through pads: for a polygon pad the editor also reports one that does not exist
// A pad with cut corners comes as ["POLYGON", [x,y,"L",x,y,...]]: its outline on the board, in mil.
const a = __CLI__.args; const mm = v => +(v * 0.0254).toFixed(4);
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board); const t = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(t || b.pcb.uuid, 60000);
const tracks = [], vias = [], pads = [];
for (const l of await eda.pcb_PrimitiveLine.getAll()) tracks.push([l.getState_Net(), l.getState_Layer(), mm(l.getState_StartX()), mm(l.getState_StartY()), mm(l.getState_EndX()), mm(l.getState_EndY()), mm(l.getState_LineWidth()), l.getState_PrimitiveId()]);
for (const v of await eda.pcb_PrimitiveVia.getAll()) vias.push([v.getState_Net(), mm(v.getState_X()), mm(v.getState_Y()), mm(v.getState_Diameter()), mm(v.getState_HoleDiameter()), v.getState_PrimitiveId()]);
for (const c of await eda.pcb_PrimitiveComponent.getAll()) for (const p of await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(c.getState_PrimitiveId())) {
  const s = p.getState_Pad(); pads.push([c.getState_Designator() + '.' + p.getState_PadNumber(), p.getState_Net(), p.getState_Layer(), mm(p.getState_X()), mm(p.getState_Y()), [s[0], ...s.slice(1).map(v => typeof v === 'number' ? mm(v) : v)], p.getState_Rotation(), p.getState_Layer() === 12 && p.getState_Hole?.() ? p.getState_Hole().map(v => typeof v === 'number' ? mm(v) : v) : null]); }
return { tracks, vias, pads };
