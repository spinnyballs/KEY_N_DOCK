// real extents (mm) of every part, incl. silk/courtyard, plus pads only
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === __CLI__.args.board); const t = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(t || b.pcb.uuid, 60000);
const mm = v => +(v * 0.0254).toFixed(2), out = [];
for (const c of await eda.pcb_PrimitiveComponent.getAll()) { const id = c.getState_PrimitiveId(); let bb = null; try { bb = await eda.pcb_Primitive.getPrimitivesBBox([id]); } catch (e) { bb = String(e.message); }
  const ps = await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(id); const xs = ps.map(p => mm(p.getState_X())), ys = ps.map(p => mm(p.getState_Y()));
  out.push([c.getState_Designator(), bb && bb.minX !== undefined ? [mm(bb.minX), mm(bb.minY), mm(bb.maxX), mm(bb.maxY)] : bb, 'pins', Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)]); }
return out;
