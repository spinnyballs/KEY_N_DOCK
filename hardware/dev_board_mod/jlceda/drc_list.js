const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const r = await eda.pcb_Drc.checkDetailed({ includeGroups: false });
// map pad positions -> des.pad/net
const pads = [];
for (const c of await eda.pcb_PrimitiveComponent.getAll()) for (const p of await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(c.getState_PrimitiveId())) pads.push([c.getState_Designator() + '.' + p.getState_PadNumber(), p.getState_Net(), p.getState_X(), p.getState_Y()]);
const near = (x, y) => { let best = null, bd = 1e9; for (const p of pads) { const d = Math.hypot(p[2] - x, p[3] - y); if (d < bd) { bd = d; best = p; } } return best ? `${best[0]}(${best[1]}) d=${(bd*0.0254).toFixed(2)}` : null; };
return r.violations.slice(0, a.max || 60).map(v => `${v.errorType} L${v.layerIds} @${(v.position.x*0.0254).toFixed(2)},${(v.position.y*0.0254).toFixed(2)} ${near(v.position.x, v.position.y)}`);
