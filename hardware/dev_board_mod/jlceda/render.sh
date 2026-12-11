#!/bin/bash
# render.sh <board> <w_mm> <h_mm> <out.png>
cd "$(dirname "$0")"; S=${SESSION:?}; T=$(mktemp -d)
lceda-pro invoke --session $S --code-file geo.js --args "{\"board\":\"$1\"}" --timeout 120000 > $T/geo.json
node render.mjs $T/geo.json $2 $3 $T/b.svg
W=$(( ($2 + 4) * 20 )); H=$(( ($3 + 4) * 20 ))
"C:/Program Files/Google/Chrome/Application/chrome.exe" --headless --disable-gpu --screenshot="$(cygpath -w "$4")" --window-size=$W,$H "file:///$(cygpath -m $T/b.svg)" 2>/dev/null
ls -la "$4"
