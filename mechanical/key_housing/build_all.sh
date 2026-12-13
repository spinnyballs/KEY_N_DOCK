#!/usr/bin/env bash
# Rebuild the Key housing draft: CAD -> STEP/STL -> mesh check -> PCB draft -> viewer -> previews.
# Needs: python with cadquery + trimesh (+ matplotlib for the PCB preview), node 18+ with npm,
# Playwright's Chromium for the screenshots.
set -euo pipefail
cd "$(dirname "$0")"
PY=${PY:-python3}
$PY key_housing.py
$PY render.py > /dev/null
$PY ../../hardware/key_pcb_final/generate_key_final_draft.py --png
(cd viewer && { [ -d node_modules ] || npm install --silent; } && npm run --silent build && node shoot.cjs)
echo done
