#!/bin/bash
# Route one board from scratch (1-2 minutes): wipe copper, keep-outs, hand-drawn links, In1 ground planes, fast router, all pours, DRC,
# and on the carrier the isolation check. Usage: ./route_board.sh <session id> carrier|u1|u2   (reads spec/<k>_region, _preroute, _pour, _route, _patch)
# The In1 planes must exist before the router starts: without them it stalls at 20 %, or adds its own GND pour over the Dock half.
S=$1; K=$2; B="{\"board\":\"$(py -3.12 -I -c "import json,sys; print(json.load(open(sys.argv[1]))['board'])" spec/${K}_route.json | tr -d '\r')\"}"
run(){ lceda-pro invoke --session "$S" --code-file "$1" --args "$2" --timeout 300000 | tr -d '\n' | cut -c1-"${3:-220}"; echo; }
planes(){ py -3.12 -I -c "import json; d=json.load(open('spec/$K''_pour.json')); d['pours']=[p for p in d['pours'] if p['layer']==15]; print(json.dumps(d))"; }
run pour_clear.js "$B"; run wipe_tracks.js "$B"
[ -f spec/${K}_region.json ] && run pcb_region.js "$(cat spec/${K}_region.json)"
[ -f spec/${K}_preroute.json ] && run pcb_draw.js "$(cat spec/${K}_preroute.json)"
grep -q '"plane"' spec/${K}_route.json && run pcb_pour.js "$(planes)" 120
J=$(run route_start.js "$(cat spec/${K}_route.json)" | grep -o 'fe-auto[^"]*'); echo "job $J"
for i in $(seq 1 40); do sleep 5; o=$(run route_status.js "{\"jobId\":\"$J\"}" | grep -o '"state":"[a-z]*","progress":[0-9]*'); case "$o" in *running*) ;; *) echo "$o"; break;; esac; done
run route_status.js "{\"jobId\":\"$J\",\"log\":true}" 4000 | grep -o '已写回[^\\"]*' | tail -1   # vias, tracks, new pours (must be 0), rebuilt pours
[ -f spec/${K}_patch.json ] && run pcb_draw.js "$(cat spec/${K}_patch.json)"
run pour_clear.js "$B"; run pcb_pour.js "$(cat spec/${K}_pour.json)" 600
run drc_list.js "$B" 3000; [ $K = carrier ] && run moat_check.js "$B" 900; exit 0
