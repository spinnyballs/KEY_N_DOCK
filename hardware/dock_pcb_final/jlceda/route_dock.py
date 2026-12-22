"""Draw one board from scratch: wipe, keep-outs, all copper from pre_<board>.json (hand_copper.py + grid_route.py), planes and pours, rule check.
route_dock.py <session> <folder with pre_*.json> dock_main|dock_ui [pour]      pour = only pours and rule check"""
import json, pathlib, shutil, subprocess, sys
H = pathlib.Path(__file__).parent; J = H.parents[1] / "dev_board_mod" / "jlceda"; S, W, B = sys.argv[1], pathlib.Path(sys.argv[2]), sys.argv[3]; ONLY = sys.argv[4] if len(sys.argv) > 4 else ""; C = json.loads((H / "route_cfg.json").read_text())[B]
def run(js, args, t=300000):
    r = subprocess.run([shutil.which("lceda-pro"), "invoke", "--session", S, "--code-file", str(J / js), "--args", json.dumps(args, separators=(",", ":")), "--timeout", str(t)], capture_output=True, text=True, encoding="utf8"); o = r.stdout; v = json.loads(o[o.index("{"):o.rindex("}") + 1])
    if not v["ok"]: sys.exit(f"{js}: {v['error']}")
    return v["value"]
b = dict(board=B)
if ONLY != "pour":
    print("cleared", run("pour_clear.js", b), run("wipe_tracks.js", b)); print("keep-outs", run("pcb_region.js", C["region"]))
    pre = json.loads((W / f"pre_{B}.json").read_text()); n = 60; vs = [dict(v, at=v["at"][i:i + n]) for v in pre["vias"] for i in range(0, len(v["at"]), n)]
    for i in range(0, max(len(pre["tracks"]), len(vs)), n): print("hand copper", {k: v for k, v in run("pcb_draw.js", dict(board=B, tracks=pre["tracks"][i:i + n], vias=vs[i:i + n])).items() if v} if pre["tracks"][i:i + n] or vs[i:i + n] else "")
run("pour_clear.js", b); print("pours", run("pcb_pour.js", C["pours"]))
L = run("drc_list.js", dict(board=B, max=400)); print("rule check:", len(L)); [print("  ", l) for l in L[:40]]
