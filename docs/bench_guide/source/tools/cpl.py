import csv, io, os, sys
from lib import REPO
EXP=REPO + '/hardware/dev_board_mod/exports/'
FILES={'carrier':'carrier/carrier_100x100_cpl.csv','u1':'u1/u1_stm32l431_breakout_cpl.csv','u2':'u2/u2_mdbt50q_breakout_cpl.csv','irk':'ir_key/ir_key_module_cpl.csv','ird':'ir_dock/ir_dock_module_cpl.csv'}
def load(name):
    b=open(EXP+FILES[name],'rb').read()
    try: t=b.decode('utf-16')
    except Exception: t=b.decode('utf-8','replace')
    rows=list(csv.reader(io.StringIO(t),delimiter='\t'))
    hdr=rows[0]; out={}
    for r in rows[1:]:
        if len(r)<len(hdr): continue
        d=dict(zip(hdr,r))
        f=lambda k: float(d[k].replace('mm',''))
        out[d['Designator']]=dict(des=d['Designator'],dev=d['Device'],fp=d['Footprint'],x=f('Mid X'),y=f('Mid Y'),px=f('Pad X'),py=f('Pad Y'),pins=int(d['Pins']),layer=d['Layer'],rot=float(d['Rotation']),val=d['Value'],smd=d['SMD'])
    return out
if __name__=='__main__':
    for n in FILES:
        c=load(n); print('==',n,len(c))
        for k,v in sorted(c.items()):
            dx=v['px']-v['x']; dy=v['py']-v['y']
            print(f"{k:12s} {v['fp'][:34]:34s} mid({v['x']:.2f},{v['y']:.2f}) pin1 d({dx:+.2f},{dy:+.2f}) rot{v['rot']:.0f} {v['layer']} pins{v['pins']} {v['val']}")
