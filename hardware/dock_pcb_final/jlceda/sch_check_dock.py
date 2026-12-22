"""Compare both drawn schematics with the specs, pin by pin, and mark the parts not to fit. Usage: py -3.12 -X utf8 sch_check_dock.py <session> [dock_main dock_ui]
Uses ../../dev_board_mod/jlceda/sch_dnp.js and sch_check.js. Saves picture (4800 px) and netlist into the project's exports folder. Exit code 1 on any difference."""
import json, pathlib, shutil, subprocess, sys
H = pathlib.Path(__file__).resolve().parent; G = H.parents[1] / "dev_board_mod/jlceda"; S = sys.argv[1]; bad = 0
def run(js, a):
    t = subprocess.run([shutil.which("lceda-pro"), "invoke", "--session", S, "--code-file", str(js), "--args", json.dumps(a, separators=(",", ":")), "--timeout", "600000"], capture_output=True, text=True, encoding="utf8").stdout
    v = json.loads(t[t.index("{"):t.rindex("}") + 1])
    if not v["ok"]: raise SystemExit(f"{js.name}: {v['error']}")
    return v["value"]
for k in sys.argv[2:] or ["dock_main", "dock_ui"]:
    a = json.loads((H.parent / f"spec/{k}.json").read_text("utf8")); dnp = [p["des"] for p in a["parts"] if p["dnp"]]
    for p in a["parts"]: p.pop("note", None); p.pop("half", None)
    print(k, "not in BOM:", dnp, run(G / "sch_dnp.js", {"schematic": a["schematic"], "dnp": dnp}))
    r = run(G / "sch_check.js", {**a, "saveDir": "KND dock_final/exports"}); print(k, r); bad += r["nBad"] or r["pinsWanted"] != r["pinsGot"]
sys.exit(bool(bad))
