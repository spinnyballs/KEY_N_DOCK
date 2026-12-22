const out={}; for(const c of await eda.pcb_PrimitiveComponent.getAll()){ const id=c.getState_PrimitiveId(); const cx=c.getState_X(), cy=c.getState_Y(); const ps=await eda.pcb_PrimitiveComponent.getAllPinsByPrimitiveId(id);
 const mm=v=>+(v*0.0254).toFixed(3); const bb=await eda.pcb_Primitive.getPrimitivesBBox([id]).catch(()=>null);
 out[c.getState_Designator()]={rot:c.getState_Rotation(),layer:c.getState_Layer(),bb:bb&&[mm(bb.minX-cx),mm(bb.minY-cy),mm(bb.maxX-cx),mm(bb.maxY-cy)],pads:ps.map(p=>[p.getState_PadNumber(),p.getState_Net(),mm(p.getState_X()-cx),mm(p.getState_Y()-cy),p.getState_Rotation(),(p.getState_Pad()||[]).slice(0,3).map((v,i)=>i?mm(v):v).join(' '),p.getState_Layer(),!!p.getState_Hole()])}; }
return out;
