#!/usr/bin/env bash
# Rebuild the Dock case draft: CAD -> STEP/STL + board positions -> mesh checks -> viewer -> previews.
# Needs: python with cadquery, trimesh, shapely, rtree; node 18+ with npm; Playwright's Chromium.
set -euo pipefail
cd "$(dirname "$0")"
PY=${PY:-python3}
$PY dock_housing.py
$PY mesh_check.py walls > /dev/null
$PY mesh_check.py assembly > /dev/null
(cd viewer && { [ -d node_modules ] || npm install --silent; } && npm run --silent build && node shoot.cjs)
echo done
