# Dock case and cradle, draft v0.1 (#15)

Parametric CadQuery model of the desk Dock: shell, bottom plate, coin cell door and D-pad, built around the two final Dock boards (#13) and the Key from [`../key_housing`](../key_housing/). Design notes, open choices and checks are in [docs/dock_final_draft.md](../../docs/dock_final_draft.md).

- `./build_all.sh` rebuilds everything (`PY=/path/to/python` picks the Python that has cadquery).
- All sizes are in the `P` dict at the top of `dock_housing.py`. The script stops nothing by itself: read `checks` in `out/report.json` after a change. Every list of overlaps must be empty.
- It also writes `hardware/dock_pcb_final/placement.json`, the hole, plug and IR positions for the boards.
- `out/dock_housing_viewer.html` opens in any browser.
