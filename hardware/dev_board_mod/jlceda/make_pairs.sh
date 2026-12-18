#!/bin/bash
# Make both joined boards from the finished single boards, check them and write their order files (about 2 minutes).
# Usage: ./make_pairs.sh      with the project closed in JLC EDA. Run it after changing u1, u2 or an IR board (and after export_all.py).
set -e; cd "$(dirname "$0")"; P="$HOME/Documents/LCEDA-Pro/projects/KND dev_board_mod"; P="$(cygpath -m "$P")"; T="$(mktemp -d)"
py -3.12 -X utf8 mk_pair.py "$P"; mkdir -p "$P/exports/pair_chips" "$P/exports/pair_ir"
S=$(lceda-pro open --headless true --path "$P/KND dev_board_mod.eprj3" | py -3.12 -I -c "import sys,json;print(json.loads(sys.stdin.read())['value']['sessionId'])"); trap 'lceda-pro session close --session $S --destroy >/dev/null' EXIT; sleep 12
for n in pair_chips pair_ir; do
  echo "== $n"; lceda-pro invoke --session $S --code-file pair.js --args "{\"pcb\":\"$n\",\"do\":[\"pour\",\"drc\",\"export\"],\"dir\":\"KND dev_board_mod/exports/$n\"}" --timeout 300000 > "$T/$n.json"
  py -3.12 -I -X utf8 -c "
import sys,json; t=open(sys.argv[1],encoding='utf8').read(); v=json.loads(t[t.index('{'):t.rindex('}')+1]); v['ok'] or sys.exit(str(v['error'])); v=v['value']
print('DRC errors:',v['drcTotal'],v['drc'][:5] or '','| files:',v['files']); sys.exit(v['drcTotal']>0 or not all(f.startswith('true') for f in v['files']))" "$(cygpath -m "$T/$n.json")"
  py -3.12 -X utf8 gerber_preview.py "$P/exports/$n/${n}_gerber.zip" "$P/exports/$n/${n}_preview.png" both 26
  py -3.12 -X utf8 pair_check.py "$P/exports" $n "$1"
done; rm -rf __pycache__
