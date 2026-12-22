"""Draw one schematic: py -3.12 -X utf8 run_sch.py <session> dock_main|dock_ui [dry]"""
import json, pathlib, shutil, subprocess, sys
H = pathlib.Path(__file__).resolve().parent; s, k = sys.argv[1:3]
a = json.loads((H.parent / f"spec/{k}.json").read_text("utf8")); a["layout"] = json.loads((H / "sch_groups.json").read_text("utf8"))[k]; a["dryRun"] = "dry" in sys.argv
for p in a["parts"]: p.pop("note", None); p.pop("half", None)
print(subprocess.run([shutil.which("lceda-pro"), "invoke", "--session", s, "--code-file", str(H / "sch_build_groups.js"), "--args", json.dumps(a, separators=(",", ":")), "--timeout", "600000"], capture_output=True, text=True, encoding="utf8").stdout.strip()[:3000])
