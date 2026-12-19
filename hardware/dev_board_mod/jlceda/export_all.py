"""Check all six boards, then write their order files and pictures (about 5 minutes). Exit code 1 if any check fails.

Usage: py -3.12 -X utf8 export_all.py <session id>      then ./sync_to_repo.sh

Checks: schematic pages against spec/*.json, DNP flags (spec/dnp.json), DRC, the net of every pad against spec/*.json,
isolation on the carrier, both chip boards against their sockets, and that each BOM lists exactly the parts JLC should fit.
RTC adapter (drawn by hand, soldered by hand): also conn_check.py (every net really joined) and spacing_check.py (0.8 mm between parts).
Writes: schematic pictures and netlists, Gerber, BOM, CPL, PDF and a picture drawn from the Gerber.
"""
import csv
import json
import pathlib
import shutil
import subprocess
import sys
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
REL = "KND dev_board_mod/exports"
OUT = pathlib.Path.home() / "Documents/LCEDA-Pro/projects" / REL
CLI = shutil.which("lceda-pro")
BOARDS = {  # export folder: board, design files (one per schematic page), preview px per mm
    "carrier": ("carrier_100x100", ["carrier_key_power", "carrier_key_vault", "carrier_key_moat", "carrier_dock", "carrier_sockets"], 20),
    "u1": ("u1_stm32l431_breakout", ["u1_breakout"], 26),
    "u2": ("u2_mdbt50q_breakout", ["u2_breakout"], 26),
    "ir_key": ("ir_key_module", ["ir_key"], 30),
    "ir_dock": ("ir_dock_module", ["ir_dock"], 30),
    "rtc_adapter": ("rtc_adapter", ["rtc_adapter"], 60),
}
DNP = json.loads((HERE / "spec/dnp.json").read_text("utf8"))
failed = []


def run(script, args):
    r = subprocess.run([CLI, "invoke", "--session", sys.argv[1], "--code-file", str(HERE / script), "--args", json.dumps(args), "--timeout", "300000"],
                       capture_output=True, text=True, encoding="utf8")
    t = r.stdout
    v = json.loads(t[t.index("{"):t.rindex("}") + 1])
    if not v["ok"]:
        raise SystemExit(f"{script}: {v['error']}")
    return v["value"]


def check(name, ok, detail=""):
    print(("ok    " if ok else "FAIL  ") + name, "" if ok else detail, flush=True)
    if not ok:
        failed.append(name)


def pictures(sch):
    """The editor saves a schematic with several pages as a zip that is named .png: unpack it to one picture per page."""
    f = OUT / f"{sch}.png"
    if zipfile.is_zipfile(f):
        with zipfile.ZipFile(f) as z:
            for i in z.namelist():
                page = i.rsplit("_", 1)[0].split(sch + "_", 1)[1].replace("-", "_")  # SCH_carrier_sch_1-key_power_<date>.png
                (OUT / f"{sch}_{page}.png").write_bytes(z.read(i))
        f.unlink()


for folder, (board, pages, ppm) in BOARDS.items():
    print(f"== {board}")
    specs = [json.loads((HERE / f"spec/{p}.json").read_text("utf8")) for p in pages]
    for i, s in enumerate(specs):  # the last page also saves the pictures and the netlist of the whole schematic
        r = run("sch_check.js", {**s, **({"saveDir": REL} if i == len(specs) - 1 else {})})
        check(f"schematic {s['page']}: {r['pinsWanted']} pins", r["nBad"] == 0, r["bad"])
    pictures(specs[0]["schematic"])
    run("pcb_dnp.js", {"board": board, "dnp": DNP[board]})
    drc = run("drc_list.js", {"board": board})
    check("DRC", drc == [], drc)
    want = {f"{p['des']}.{pin}": net or "" for s in specs for p in s["parts"] for pin, net in p.get("nets", {}).items()}
    got = {}
    copper = run("copper_dump.js", {"board": board})
    for pad in copper["pads"]:
        got.setdefault(pad[0], set()).add(pad[1] or "")
    bad = [f"{k}: {got.get(k)} instead of {n}" for k, n in want.items() if got.get(k) != {n}]
    check(f"net of {len(want)} pads", not bad, bad[:10])
    if folder == "carrier":
        m = run("moat_check.js", {"board": board})
        check("isolation: Key/Dock gap and vault/comms moat", m["bad"] == [] and not m["crossingNets"], m)
    else:
        (OUT / folder).mkdir(exist_ok=True)
    if folder == "rtc_adapter":
        dump = OUT / folder / "copper.json"
        dump.write_text(json.dumps({"value": copper}), "utf8")
        for script, arg in (("conn_check.py", []), ("spacing_check.py", [pages[0]])):
            r = subprocess.run([sys.executable, "-I", "-X", "utf8", str(HERE / script), *arg, str(dump)], capture_output=True, text=True, encoding="utf8", cwd=HERE)
            check(f"{script}: {r.stdout.strip().splitlines()[-1]}", r.returncode == 0, r.stdout[-600:])
        dump.unlink()
    if folder in ("u1", "u2"):
        k = folder.upper()
        r = run("socket_check.js", {"pairs": [{"board": board, "des": ["J1", "J2"], "carrier": [f"J_{k}L", f"J_{k}R"]}]})[board]
        check(f"socket pins by position: {r['matched']} of {r['of']}", r["matched"] == r["of"] == 40, r)
    files = run("pcb_export.js", {"board": board, "dir": f"{REL}/{folder}", "what": ["pdf", "gerber", "bom", "cpl"]})
    check("order files written", all(str(v).startswith("true") for v in files.values()), files)
    with open(OUT / folder / f"{board}_bom.csv", encoding="utf-16") as f:
        fitted = sorted(d for row in csv.DictReader(f, delimiter="\t") for d in row["Designator"].split(","))
    should = sorted(p["des"] for s in specs for p in s["parts"] if p["des"] not in DNP[board])
    check(f"BOM lists the {len(should)} parts to fit", fitted == should, sorted(set(fitted) ^ set(should)))
    gerber = OUT / folder / f"{board}_gerber.zip"
    for name, side in ([("_top", "top"), ("_bottom", "bottom")] if folder in ("carrier", "rtc_adapter") else [("", "both")]):
        subprocess.run([sys.executable, "-X", "utf8", str(HERE / "gerber_preview.py"), str(gerber), str(OUT / folder / f"{folder}_preview{name}.png"), side, str(ppm)], check=True)
print("ALL CHECKS PASSED" if not failed else f"{len(failed)} FAILED: {failed}")
sys.exit(bool(failed))
