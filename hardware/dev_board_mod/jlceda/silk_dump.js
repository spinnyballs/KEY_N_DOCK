// Real boxes (mm) of every silkscreen text and visible part name on a board: [text, layer, height, rotation, x0, y0, x1, y1]. Args: {board}
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === __CLI__.args.board); const t = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(t || b.pcb.uuid, 60000);
const m = v => +(v * 0.0254).toFixed(3), out = [];
const add = async (s, text) => { const q = await eda.pcb_Primitive.getPrimitivesBBox([s.getState_PrimitiveId()]); if (q) out.push([text, s.getState_Layer(), m(s.getState_FontSize()), Math.round(s.getState_Rotation() || 0), m(q.minX), m(q.minY), m(q.maxX), m(q.maxY)]); };
for (const s of await eda.pcb_PrimitiveString.getAll()) await add(s, s.getState_Text());
for (const s of await eda.pcb_PrimitiveAttribute.getAll()) if (s.getState_Key() === 'Designator' && s.getState_ValueVisible()) await add(s, s.getState_Value());
return out;
