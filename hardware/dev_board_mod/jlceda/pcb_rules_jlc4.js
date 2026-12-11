// Make a board 4-layer (In1 = layer 15, In2 = 16) and apply JLCPCB's published multilayer limits.
// Args: {board, layers: 4}
const a = __CLI__.args;
const b = (await eda.dmt_Board.getAllBoardsInfo()).find(x => x.name === a.board);
const tab = await eda.dmt_EditorControl.openDocument(b.pcb.uuid);
await eda.dmt_EditorControl.waitForDocumentReady(tab || b.pcb.uuid, 60000);
const nl = a.layers ? await eda.pcb_Layer.setTheNumberOfCopperLayers(a.layers) : 'kept';
const cur = await eda.pcb_Drc.getCurrentRuleConfiguration();
const c = JSON.parse(JSON.stringify(cur.config));
// JLCPCB published multilayer limits (jlcpcb.com/capabilities/pcb-capabilities, 2026-12-11), mm
const rows = ["Track","SMD Pad","TH Pad","SMD Test Point","TH Test Point","Via","Fill Region/Teardrop","Copper/Plane Zone","Slot Region","Line","Text/Image","Board Outline","Hole"];
const v = (r, col) => {
  const a = rows[r], b = rows[col]; const s = new Set([a, b]);
  if (s.has('Hole')) return (a === 'Hole' && b === 'Hole') ? 0.2 : 0.2;   // via/NPTH hole to copper 0.2
  if (s.has('Board Outline')) return 0.2;                                // copper to routed edge 0.2
  if (s.has('Copper/Plane Zone')) return 0.2;                            // inner via hole to copper 0.2
  if (a === 'SMD Pad' && b === 'SMD Pad') return 0.15;                   // SMD pad to pad, different nets
  if (s.has('SMD Pad') || s.has('TH Pad')) return 0.1;                   // pad to track 0.1
  return 0.09;                                                           // track/via/fill spacing 0.09
};
const tbl = c.Spacing['Safe Spacing'].copperThickness1oz.tables['1'];
tbl.content = tbl.content.map((row, r) => row.map((_, col) => v(r, col)));
c.Spacing['Other Spacing'].otherClearance.form.hole2Hole = 0.2;          // via hole-to-hole 0.2
const vs = c.Physics['Via Size'].viaSize.form;
vs.viaInnerdiameterMin = 0.15; vs.viaInnerdiameterMax = 6.3; vs.viaInnerdiameterDefault = 0.3;   // hole
vs.viaOuterdiameterMin = 0.25; vs.viaOuterdiameterMax = 10; vs.viaOuterdiameterDefault = 0.6;    // diameter
const tr = c.Physics.Track.copperThickness1oz.form.data['1']; tr.minValue = 0.09;
const ok = await eda.pcb_Drc.overwriteCurrentRuleConfiguration(c);
const r = await eda.pcb_Drc.checkDetailed({ includeGroups: false });
const by = {}; const sample = {};
for (const x of r.violations) { const k = x.ruleName + ' | ' + x.obj1Type + '/' + (x.obj2Type || ''); by[k] = (by[k] || 0) + 1; if (!sample[k]) sample[k] = x; }
await eda.pcb_Document.save?.();
return { nl, ok, state: r.state, total: r.totalCount, by, sample };
