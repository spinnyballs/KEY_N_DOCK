// Moat check on the carrier Key half (y > 47 mm): a net whose pads are all left of the moat (x < 67) must have
// no copper right of x 72, and a net whose pads are all right of it (x > 72) none left of x 67. Nets with pads on
// both sides (the U7..U10 crossings) are listed with their pads. GND is skipped. Args: {board}
const a = __CLI__.args; const mm = v => v * 0.0254;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid); await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const side = {}; const pads = {};
for (const c of await eda.pcb_PrimitiveComponent.getAll()) for (const p of await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(c.getState_PrimitiveId())) {
  const n = p.getState_Net(); const x = mm(p.getState_X()), y = mm(p.getState_Y()); if (!n || n === 'GND' || y < 47) continue;
  (side[n] ??= new Set()).add(x < 67 ? 'V' : x > 72 ? 'C' : 'M'); (pads[n] ??= []).push(c.getState_Designator() + '.' + p.getState_PadNumber());
}
const bad = []; const cross = {};
const seg = [...await eda.pcb_PrimitiveLine.getAll(), ...await eda.pcb_PrimitiveVia.getAll()];
for (const s of seg) {
  const n = s.getState_Net(); if (!side[n]) continue;
  const xs = s.getState_StartX ? [s.getState_StartX(), s.getState_EndX()].map(mm) : [mm(s.getState_X())];
  const ys = s.getState_StartY ? [s.getState_StartY(), s.getState_EndY()].map(mm) : [mm(s.getState_Y())];
  if (Math.min(...ys) < 47) continue;
  const S = side[n]; const onlyV = !S.has('C'), onlyC = !S.has('V');
  if (onlyV && Math.max(...xs) > 72) bad.push(`${n} vault-only copper at x ${Math.max(...xs).toFixed(1)}`);
  if (onlyC && Math.min(...xs) < 67) bad.push(`${n} comms-only copper at x ${Math.min(...xs).toFixed(1)}`);
}
for (const [n, S] of Object.entries(side)) if (S.has('V') && S.has('C')) cross[n] = pads[n];
const segsChecked = seg.filter(s => side[s.getState_Net()]).length;
const sides = Object.fromEntries(Object.entries(side).map(([n, S]) => [n, [...S].sort().join("")]));
return { bad: [...new Set(bad)], crossingNets: cross, segsChecked, sides };
