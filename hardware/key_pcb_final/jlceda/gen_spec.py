"""Derive the final Key's power and USB pages from the ordered v2 carrier's specs, so the circuit is copied, not retyped.
Run: py -3.12 -X utf8 gen_spec.py   (writes spec/key_power.json and spec/key_usb.json)"""
import json, pathlib
HERE = pathlib.Path(__file__).parent; CARRIER = HERE / '../../dev_board_mod/jlceda/spec'
src = {p['des']: p for f in ('carrier_key_power', 'carrier_key_moat') for p in json.loads((CARRIER / f'{f}.json').read_text('utf8'))['parts']}

# Bench-only parts that do not go on the final board. The jumpers' two nets become one.
MERGE = {'VAULT_3V3_PRE': 'VAULT_3V3', 'COMMS_3V3_PRE': 'COMMS_3V3', 'BOOST_FB_N2': 'BOOST_FB'}
DROPPED = {'JP_VAULT', 'R_JMP_V', 'JP_COMMS', 'R_JMP_C', 'JP_OVP', 'R_OVP1D', 'J_AAA', 'R_FB3', 'R_FB4', 'TP_KGND', 'TP_V33', 'TP_C33', 'TP_CGND', 'TP_CVB', 'J_LA_C'}
LATER = {'U9', 'C_U9', 'R_VTX', 'R_CRX_PD', 'LED_C', 'R_LC'}     # one-way buffer and Comms LED: Comms section
PAGES = {
 'key_power': 'C_BIN L1 U3 C_BOUT R_FB1 R_FB2 R_FB5 U5 U6 U4 C_LDO_IN C_LDO1 C_H1 C_H2 C_H3 C_H4 R_ADC C_ADC U7 C_U7IN R_PD1'.split(),
 'key_usb': 'J1 R_CC1 R_CC2 U15 R_OVP1A R_OVP1B R_OVP1C C_OVP1 D2 R_VS1 R_VS2 U8 C_U8IN R_PD2 U10 C_U10 Q3 R_MUX_PU'.split()}
# 0603 on the carrier (hand soldered) to 0402 here. R_FB2 stays 0603 (30k 0402 is an Extended part), so do the 5 V side 1 uF caps.
SMALL = {'C25804': 'C25744', 'C23186': 'C25905', 'C23178': 'C25790', 'C22961': 'C25767', 'C22975': 'C4109', 'C25803': 'C25741', 'C14663': 'C1525'}
OVERRIDE = {'C_U7IN': 'C52923',      # 1 uF 0402 on the 3.3 V rail
            'C_OVP1': 'C307331'}     # 100 nF 0402 rated 50 V: it sits on raw VBUS, C1525 is only 16 V
WIRE, TEST = {'lcsc': 'C20883035'}, {'dev': 'd45be48edf5f4f4eb9e20c75671b7f3b'}   # stock library parts used only for their bare pad
EXTRA = {
 'key_power': [dict(des='PAD_BATT+', **WIRE, value='WIRE PAD', bom=False, nets={'1': 'AAA_VIN'}), dict(des='PAD_BATT-', **WIRE, value='WIRE PAD', bom=False, nets={'1': 'GND'})]
            + [dict(des=f'TP_{n}', **TEST, value='TEST PAD', bom=False, nets={'1': n}) for n in ('BOOST_3V3', 'VAULT_3V3', 'COMMS_3V3')],
 'key_usb': [dict(des=f'TP_{n}', **TEST, value='TEST PAD', bom=False, nets={'1': n}) for n in ('USB_5V', 'COMMS_VBUS')]}
# Nets that end on one pin until the Vault and Comms sections are drawn.
OPEN = {'AAA_ADC', 'COMMS_EN', 'VBUS_SENSE', 'USB_EN', 'COMMS_USB_DP', 'COMMS_USB_DM', 'COMMS_3V3', 'COMMS_VBUS'}

used = {d for p in PAGES.values() for d in p}
assert not used & (DROPPED | LATER)
assert used | DROPPED | LATER == set(src), set(src) ^ (used | DROPPED | LATER)   # every carrier part is accounted for
count = {}
for page, names in PAGES.items():
    parts = []
    for d in names:
        p = src[d]
        parts.append(dict(des=d, lcsc=OVERRIDE.get(d) or SMALL.get(p['lcsc'], p['lcsc']), value=p['value'], nets={k: MERGE.get(n, n) for k, n in p['nets'].items()}))
    parts += EXTRA[page]
    for p in parts:
        for n in p['nets'].values(): count.setdefault(n, []).append(p['des'])
    (HERE / f'spec/{page}.json').write_text(json.dumps(dict(board='key_final', schematic='key_sch', page=page, generatedBy='gen_spec.py from the v2 carrier specs', parts=parts), indent=1, ensure_ascii=False) + '\n', 'utf8')
    print(page, len(parts), 'parts')
single = {n for n, c in count.items() if len([d for d in c if not d.startswith('TP_')]) == 1}
print('nets on one part only:', sorted(single)); assert single <= OPEN, single - OPEN
