// Draw the board outline from a list of points (mm, origin bottom-left, y up). Re-runnable. Args: {board, points:[[x,y],...]}
const a = __CLI__.args, M = v => v / 0.0254;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
for (const o of (await eda.pcb_PrimitivePolyline.getAll(undefined, 11)) || []) await eda.pcb_PrimitivePolyline.delete(o.getState_PrimitiveId());
const [p0, ...rest] = [...a.points, a.points[0]].map(p => p.map(M));
const ok = !!(await eda.pcb_PrimitivePolyline.create('', 11, eda.pcb_MathPolygon.createPolygon([...p0, 'L', ...rest.flat()]), 10, false));
await eda.pcb_Document.save?.(); return { ok, points: a.points.length };
