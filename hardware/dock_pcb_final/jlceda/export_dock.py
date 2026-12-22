"""Check both Dock boards, then write their order files and pictures. export_dock.py <session>, then ./sync_to_repo.sh. Exit code 1 if a check fails.
Checks: rule check, every pad's net and every connection from the Gerber (gerber_nets.py), and that BOM and CPL list exactly the parts JLC fits.
Unfitted parts and the ones soldered by hand on the back (HAND) are taken out of both, so that an order stays one-sided."""
import csv, json, pathlib, shutil, subprocess, sys
H = pathlib.Path(__file__).resolve().parent; J = H.parents[1] / "dev_board_mod" / "jlceda"; REL = "KND dock_final/exports"; OUT = pathlib.Path.home() / "Documents/LCEDA-Pro/projects" / REL; failed = []; HAND = {"BT101", "J201"}
def drop(f, out):
    """Take the rows of these parts out of a file of the editor (one part per row)."""
    L = f.read_bytes().decode("utf-16").splitlines(keepends=True); i = L[0].split("\t").index("Designator")
    f.write_bytes("".join(l for l in L if l.split("\t")[i].strip('"') not in out).encode("utf-16"))
def run(js, a):
    o = subprocess.run([shutil.which("lceda-pro"), "invoke", "--session", sys.argv[1], "--code-file", str(J / js), "--args", json.dumps(a), "--timeout", "300000"], capture_output=True, text=True, encoding="utf8").stdout; v = json.loads(o[o.index("{"):o.rindex("}") + 1])
    if not v["ok"]: sys.exit(f"{js}: {v['error']}")
    return v["value"]
def check(name, ok, detail=""): print(("ok    " if ok else "FAIL  ") + name, "" if ok else detail, flush=True); failed.extend([] if ok else [name])
def table(f, key):
    with open(f, encoding="utf-16") as h: return sorted(d for r in csv.DictReader(h, delimiter="\t") for d in r[key].split(","))
for B in ("dock_main", "dock_ui"):
    print("==", B); D = OUT / B; D.mkdir(parents=True, exist_ok=True); P = json.loads((H.parent / f"spec/{B}.json").read_text("utf8"))["parts"]; fit = sorted(p["des"] for p in P if not p["dnp"] and p["des"] not in HAND); run("pcb_dnp.js", dict(board=B, dnp=[p["des"] for p in P if p["dnp"]]))
    d = run("drc_list.js", dict(board=B, max=400)); check("rule check: 0 errors", d == [], d[:10])
    f = run("pcb_export.js", dict(board=B, dir=f"{REL}/{B}", what=["pdf", "gerber", "bom", "cpl"])); check("order files written", all(str(v).startswith("true") for v in f.values()), f)
    drop(D / f"{B}_cpl.csv", HAND | {p["des"] for p in P if p["dnp"]}); drop(D / f"{B}_bom.csv", HAND)      # the CPL lists unfitted parts too
    tmp = D / "copper.json"; tmp.write_text(json.dumps(run("copper_dump.js", dict(board=B))), "utf8"); r = subprocess.run([sys.executable, "-X", "utf8", str(H / "gerber_nets.py"), str(D / f"{B}_gerber.zip"), str(tmp), str(H.parent / f"spec/{B}.json"), "40"], capture_output=True, text=True, encoding="utf8"); tmp.unlink(); print(r.stdout.strip()); check("connections read from the Gerber", r.returncode == 0, r.stderr[-400:])
    b = table(D / f"{B}_bom.csv", "Designator"); check(f"BOM lists the {len(fit)} parts for JLC", b == fit, sorted(set(b) ^ set(fit))); c = table(D / f"{B}_cpl.csv", "Designator"); check(f"CPL lists the {len(fit)} parts for JLC", c == fit, sorted(set(c) ^ set(fit)))
    for side in ("top", "bottom"): subprocess.run([sys.executable, "-X", "utf8", str(J / "gerber_preview.py"), str(D / f"{B}_gerber.zip"), str(OUT / f"{B}_{side}.png"), side, "32"], check=True, capture_output=True)
print("ALL CHECKS PASSED" if not failed else f"{len(failed)} FAILED: {failed}"); sys.exit(bool(failed))
