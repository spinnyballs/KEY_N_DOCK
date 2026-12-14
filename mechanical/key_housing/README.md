# Pocket Key housing, draft v0.2

Pill-shaped fob after Roshan's render: titanium SLM side rails + keyring loop, MJF PA12 sled, antenna cap and pebble back door, full-height clear SLA glass and IR windows, around the final Key PCB envelope (26.6 x 57 mm). Design notes, decisions and the order plan: [docs/key_housing_draft.md](../../docs/key_housing_draft.md).

| Folder / file | What |
| :--- | :--- |
| `key_housing.py` | The model. All dimensions live in the `P` dict at the top. |
| `render.py` | Mesh check (`out/mesh_check.json`) + reference-body STLs for the viewer |
| `viewer/` | three.js viewer source; `npm run build` makes `out/key_housing_viewer.html`, `node shoot.cjs` the PNGs in `preview/` |
| `out/step/`, `out/stl/` | One file per part, in assembly position (rotate to print orientation in the slicer) |
| `out/key_housing_assembly.step` | Everything incl. the PCB, OLED module and AAA as reference bodies |
| `out/report.json` | Bounding boxes, volumes, interference results, antenna distances |
| `build_all.sh` | Rebuilds all of the above and the PCB draft in `hardware/key_pcb_final/` |

Setup: `pip install cadquery trimesh matplotlib shapely networkx`, node 18+, Playwright Chromium for the screenshots. Run `PY=python ./build_all.sh`.

Coordinates: X across (+X = button side), Y along (0 = PCB bottom/IR edge, + toward the keyring), Z through (0 = PCB front face, + toward the lens).

PETG fit print: the STLs print fine on a 0.4 mm nozzle for fit checks. Lay the frame on its front face, the door on its rim, the sled on its floor's front face; supports only under the cap's keyring slot.

## Alternative concepts (2026-12-14)

`concepts/` holds three concept-level alternatives around the same board and inner stack (B slab, C sleeve,
D swivel guard). See [docs/key_housing_concepts.md](../../docs/key_housing_concepts.md).

```
$PY concepts/concepts.py && node concepts/build_concepts.mjs && node concepts/shoot_concepts.cjs && $PY concepts/sheet.py
```
