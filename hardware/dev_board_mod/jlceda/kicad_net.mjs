// Parse a KiCad .net (s-expression) into {comps:{ref:{value,lcsc,sheet,fp}}, pins:{"REF.PIN":net}}
import fs from 'node:fs';
export function parseNet(path) {
  const s = fs.readFileSync(path, 'utf8').replace(/\s+/g, ' ');
  const comps = {}, pins = {};
  const compsPart = s.slice(s.indexOf('(components'), s.indexOf('(libparts') > 0 ? s.indexOf('(libparts') : s.indexOf('(nets'));
  for (const blk of compsPart.split('(comp (ref "').slice(1)) {
    const ref = blk.slice(0, blk.indexOf('"'));
    const g = re => (blk.match(re) || [])[1];
    comps[ref] = { value: g(/\(value "([^"]*)"\)/), lcsc: g(/\(field \(name "LCSC Part"\) "([^"]*)"\)/) || g(/\(field \(name "LCSC"\) "([^"]*)"\)/), sheet: g(/\(sheetpath \(names "([^"]*)"\)/), fp: g(/\(footprint "([^"]*)"\)/), dnp: /\(property \(name "dnp"\)/i.test(blk) || /exclude_from_bom/.test(blk) };
  }
  const netsPart = s.slice(s.indexOf('(nets'));
  for (const blk of netsPart.split('(net (code "').slice(1)) {
    const name = (blk.match(/\(name "([^"]*)"\)/) || [])[1].replace(/^\//, '');
    const re = /\(node \(ref "([^"]+)"\) \(pin "([^"]+)"\)/g; let n;
    while ((n = re.exec(blk))) pins[`${n[1]}.${n[2]}`] = name;
  }
  return { comps, pins };
}
if (import.meta.main && process.argv[2]) { const r = parseNet(process.argv[2]); console.log(Object.entries(r.comps).map(([k, v]) => `${k}\t${v.value}\t${v.lcsc}\t${v.sheet}\t${v.fp}${v.dnp ? '\tDNP' : ''}`).join('\n')); console.log('pins', Object.keys(r.pins).length); }
