"""Placement of both Dock boards as a model: draw it and check it before anything moves in the editor.
place_model.py <main.epcb2,ui.epcb2> <out folder> [geo_main.json geo_ui.json]
Positions: place_fixed.json (never moved) + place_main() / place_ui() below. Writes place_dock_main.json / place_dock_ui.json for pcb_place.js and one picture per board side.
With geo files (geo_dump.js) it also compares the model with the real pads in the editor. mm, y up, a bottom part is mirrored top to bottom and then turned."""
import json, math, pathlib, sys
from fp_read import docs, path, footprints, MM
from PIL import Image, ImageDraw, ImageFont
H = pathlib.Path(__file__).parent; FIX = json.loads((H / "place_fixed.json").read_text()); SPEC = {b: {p["des"]: p for p in json.loads((H.parent / "spec" / f"{b}.json").read_text("utf8"))["parts"]} for b in ("dock_main", "dock_ui")}
CASE = json.loads((H.parent / "placement.json").read_text())
SIZE = dict(dock_main=(62.0, 40.0), dock_ui=(62.0, 28.6))
# LCSC -> footprint name in the file, height above the board (mm, makers' maximum)
FP = {"C165948": ("TYPE-C-31", 3.31), "C7465500": ("SOT-23-6_L2.9-W1.6-P0.95-LS2.8-BL", 1.25), "C85364": ("SOT-23-6_L2.9-W1.6-P0.95-LS2.8-BR", 1.45), "C23380830": ("SOT-23-5", 1.45), "C41378174": ("QFN-60", 0.9),
      "C42411119": ("AOTA", 1.0), "C20625731": ("CRYSTAL-SMD", 0.9), "C318884": ("SW-SMD", 1.5), "C49257": ("HDR-TH_3P", 8.5), "C22363833": ("CR2032", 5.5), "C81598": ("SOD-123F", 1.35), "C46042255": ("RX8900", 1.0),
      "C3019759": ("OSC-SMD_8P", 0.8), "C3202699": ("LED-SMD_L2.3-W2.3-P2.8", 2.8), "C7420339": ("SOT-23-3", 1.15), "C129153": ("VEMT", 2.8), "C130037": ("SC-70-5", 1.1), "C428492": ("503398", 1.4), "C88360": ("FH12", 2.0), "C2286": ("LED-SMD_L1.6", 0.8), "C5116530": ("HDR-TH_4P", 11.0)}
def load(file):
    """footprints with the true pad polygons, also for pads with cut corners"""
    out = {}
    for k, lay in footprints(file).items():
        if k: out[k] = dict(body=[s for s, _ in lay.get(48, [])], silk=[s for s, _ in lay.get(3, [])], pads=[(s, n) for s, n in lay["pad"]])
    for head, items in docs(file):
        if head.get("docType") != "FOOTPRINT": continue
        k = next((b.get("title") for h, b in items if h["type"] == "META"), None); f = out[k]; f["pads"] = []
        for h, b in items:
            if h["type"] != "PAD": continue
            p = b["defaultPad"]
            if p.get("path"): q = path(p["path"])[0]
            else:
                w, t = p["width"] / 2, p["height"] / 2; a = math.radians(b.get("padAngle") or 0); q = [(b["centerX"] + u * math.cos(a) - v * math.sin(a), b["centerY"] + u * math.sin(a) + v * math.cos(a)) for u, v in ((-w, -t), (w, -t), (w, t), (-w, t))]
            f["pads"].append(([(x * MM, y * MM) for x, y in q], str(b["num"]), b["layerId"] == 12))
    return out
def fpof(F, p):
    l = p["lcsc"]
    if l is None: l = "C5116530"          # J202: holes only, the screen module is soldered in
    if l in FP:
        k = next((k for k in F if FP[l][0] in k), None)
        if k: return F[k], FP[l][1]
    return F["R0603" if p["des"].startswith("R") else "C0603"], 0.55 if p["des"].startswith("R") else 0.95
def place_main():
    P = dict(FIX["dock_main"]); cx, cy = 44.5, 9.9; c = lambda x, y, r=0: [round(cx + x, 3), round(cy + y, 3), r]
    # --- chip, regulator as in "Hardware design with RP2350" fig. 4: input capacitor over pins 47-49, output capacitor, coil on top
    P.update(U101=c(0, 0), C_VIN=c(2.2, 4.95), C_VOUT=c(2.2, 6.1), L101=c(2.2, 7.65, 180), C_AVDD=c(5.6, 3.9), R_AVDD=c(5.6, 5.05, 180), C_IO7=c(5.6, 6.2), C_BULK=c(5.6, 7.35),
             C_IO8=c(-1.0, 4.95, 180), R104A=c(-1.2, 7.1, 90), R104B=c(-0.1, 7.1, 90),
             C_IO1=c(-5.6, 3.3, 180), C_DV1=c(-5.6, 0.95, 180), C_IO2=c(-5.6, -1.3, 180),
             C_IO6=c(5.6, 2.6), C_DV3=c(5.6, 0.95), C_IO5=c(5.6, -0.25), C_IO4=c(5.6, -4.2),
             C_IO3=c(-2.6, -5.0, 180), C_DV2=c(1.1, -5.0), Y101=c(-1.7, -7.8, 270), R_XO=c(0.55, -7.15, 270), C_X1=c(-4.45, -6.5, 180), C_X2=c(2.35, -7.9))
    # --- boot button, reset, debug header
    P.update(SW_BOOT=[57.4, 8.3, 0], R_BOOT=[53.0, 11.7, 0], J_SWD=[57.2, 2.2, 0], R_RUN=[52.4, 4.0, 90])
    # --- USB power: raw VBUS stays between J101 and U106
    P.update(D102=[30.5, 28.9, 270], R101A=[32.7, 30.0, 270], R101B=[28.35, 29.6, 270], U106=[38.2, 30.2, 90], C_OVP2=[37.4, 32.55, 0], R_OVP2A=[36.05, 27.9, 0], R_OVP2B=[38.6, 27.9, 0], R_OVP2C=[40.1, 26.75, 0],
             C101A=[40.0, 34.6, 90], U103=[43.2, 35.2, 180], C101B=[46.4, 35.45, 270])
    # --- IR receiver: collector toward the comparator
    P.update(Q101=[23.5, 19.5, 90], U105=[24.15, 13.2, 270], R_DLD=[21.6, 14.6, 0], R_DHYS=[21.6, 13.4, 0], R_DTH1=[21.9, 11.9, 0], R_DTH2=[21.9, 10.75, 180], C_U105=[26.6, 11.9, 0])
    # --- IR LED
    P.update(D101=[38.5, 19.5, 90], Q102=[35.4, 13.2, 270], R_TXPD=[33.7, 10.6, 180], R_DIR=[38.5, 24.4, 0])
    # --- microSD
    P.update(R_SDD2=[46.1, 23.6, 0], R_SDCS_PU=[46.1, 24.75, 0], C_SD2=[46.1, 26.7, 180], C_SD1=[46.1, 27.85, 180], R_SDMISO_PU=[46.1, 30.2, 0], R_SDD1=[46.1, 31.35, 0])
    # --- clock: two positions, only one is fitted
    P.update(U104=[7.6, 28.6, 0], U107=[13.6, 28.6, 180], C_U104=[7.6, 25.8, 0], C_VBAT=[10.6, 25.8, 180], C_U107=[13.6, 26.3, 180], D103=[13.4, 23.6, 0], D104=[7.6, 23.6, 0], R_BT1=[17.4, 25.8, 270],
             R_INT=[17.6, 33.4, 90], R_DI2C1=[8.6, 35.6, 0], R_DI2C2=[13.4, 35.6, 180])
    P.update(C_J103=[18.6, 1.6, 0])
    return P
def place_ui():
    P = dict(FIX["dock_ui"])
    for i, (r, k) in enumerate((("R201", "C211"), ("R204", "C214"), ("R203", "C213"), ("R205", "C215"), ("R202", "C212"))): P[r] = [42.9, 18.6 - 2.7 * i, 180]; P[k] = [39.9, 18.6 - 2.7 * i, 180]
    P.update(R_LD=[11.8, 12.8, 180], C201=[15.0, 3.4, 0], C202=[28.46, 23.6, 180])
    return P
PLACE = dict(dock_main=place_main(), dock_ui=place_ui())
class Part:
    def __init__(s, d, spec, F, at):
        s.d, s.x, s.y, s.r, s.layer = d, *at[:3], (at[3] if len(at) > 3 else 1); f, s.h = fpof(F, spec); s.spec = spec
        if f is None: s.pads = [([(s.x + 2.54 * i - 3.81 + u, s.y + v) for u, v in ((-.85, -.85), (.85, -.85), (.85, .85), (-.85, .85))], str(i + 1), True) for i in range(4)]; s.body = [(s.x - 5.1, s.y - 1.27), (s.x + 5.1, s.y + 1.27)]; s.silk = []
        else: s.pads = [([s.T(p) for p in q], n, th) for q, n, th in f["pads"]]; s.body = [s.T(p) for q in f["body"] for p in q]; s.silk = [[s.T(p) for p in q] for q in f["silk"]]
        X, Y = [p[0] for p in s.body], [p[1] for p in s.body]; s.box = (min(X), min(Y), max(X), max(Y)); s.net = lambda n: spec["nets"].get(n, "")
    def T(s, p):
        x, y = p; y = -y if s.layer == 2 else y; a = math.radians(s.r); return s.x + x * math.cos(a) - y * math.sin(a), s.y + x * math.sin(a) + y * math.cos(a)
bx = lambda q: (min(p[0] for p in q), min(p[1] for p in q), max(p[0] for p in q), max(p[1] for p in q))
def gap(a, b): dx, dy = max(a[0] - b[2], b[0] - a[2]), max(a[1] - b[3], b[1] - a[3]); return math.hypot(max(dx, 0), max(dy, 0)) if max(dx, dy) > 0 else max(dx, dy)
def far(b, c): return math.hypot(max(b[0] - c[0], 0, c[0] - b[2]), max(b[1] - c[1], 0, c[1] - b[3]))      # nearest point of a box to a centre
def check(board, parts):
    W, Hh = SIZE[board]; bad = []; case = CASE["main" if board == "dock_main" else "front"]; N = list(parts.values())
    for i, a in enumerate(N):
        for b in N[i + 1:]:
            th = any(t for *_, t in a.pads + b.pads)
            if a.layer != b.layer and not th: continue
            if a.layer == b.layer:
                g = gap(a.box, b.box); lim = 0.25
                if g < lim: bad.append(f"bodies {a.d} {b.d} {g:.2f} < {lim}")
                for p, q in ((a, b), (b, a)):
                    g = min(gap(p.box, bx(s)) for s, *_ in q.pads)
                    if g < 0.15: bad.append(f"body {p.d} over pad of {q.d} {g:.2f}")
            for s, n, t in a.pads:
                for u, m, v in b.pads:
                    if a.layer != b.layer and not (t or v): continue
                    g = gap(bx(s), bx(u))
                    if g < (0.2 if a.net(n) != b.net(m) else 0.15): bad.append(f"pads {a.d}.{n} {b.d}.{m} {g:.2f}")
        for s, n, t in a.pads:
            q = bx(s); e = min(q[0], q[1], W - q[2], Hh - q[3])
            if e < 0.2: bad.append(f"pad {a.d}.{n} {e:.2f} from the edge")
            for h in case["holes_d2_4"]:
                if far(q, h) < 3.2 and board == "dock_main": bad.append(f"pad {a.d}.{n} {far(q, h):.2f} from hole {h}")
        for h in case["holes_d2_4"]:
            if far(a.box, h) < (3.2 if board == "dock_main" else 2.5): bad.append(f"body {a.d} {far(a.box, h):.2f} from hole {h}")
        if a.layer == 1 and board == "dock_main" and a.d not in ("Q101", "D101", "J103"):   # J103 holds the cable itself
            for k in case["keepout"]:
                m = float(k["what"].split(" mm")[0].split()[-1])
                hit = far(a.box, k["at"]) < k["d"] / 2 if "d" in k else gap(a.box, (k["x"][0], k["y"][0], k["x"][1], k["y"][1])) < 0
                if hit and a.h > m and a.d != "J_SWD": bad.append(f"{a.d} is {a.h} high, limit {m}: {k['what']}")
        if a.layer == 1 and board == "dock_ui" and a.d not in ("J202", "LED_D") and a.spec["value"][:3] != "PAD" and gap(a.box, (17.3, 0, 44.7, 28.6)) < 0 and a.h > 1.0: bad.append(f"{a.d} too high under the screen")
    return bad
def dist(parts, a, n, b, m): A = next(s for s, k, _ in parts[a].pads if k == n); B = next(s for s, k, _ in parts[b].pads if k == m); return round(max(gap(bx(A), bx(B)), 0), 2)
def draw(board, parts, side, file, S=22):
    W, Hh = SIZE[board]; m = 2; im = Image.new("RGB", (int((W + 2 * m) * S), int((Hh + 2 * m) * S)), "#202020"); d = ImageDraw.Draw(im); X = (lambda x: x) if side == 1 else (lambda x: W - x); T = lambda p: ((X(p[0]) + m) * S, (Hh - p[1] + m) * S)
    f = ImageFont.truetype("arial.ttf", 13); fs = ImageFont.truetype("arial.ttf", 9); case = CASE["main" if board == "dock_main" else "front"]
    d.polygon([T(p) for p in ((0, 0), (W, 0), (W, Hh), (0, Hh))], fill="#0d2a1a", outline="white")
    circ = lambda c, r, **k: d.ellipse([T(c)[0] - r * S, T(c)[1] - r * S, T(c)[0] + r * S, T(c)[1] + r * S], **k)
    for h in case["holes_d2_4"]: circ(h, 3.2, outline="#aa3333"); circ(h, 1.2, fill="black", outline="white")
    for k in case.get("keepout", []) if side == 1 else []:
        if "d" in k: circ(k["at"], k["d"] / 2, outline="#777700")
        else: d.rectangle([T((k["x"][0], k["y"][1])), T((k["x"][1], k["y"][0]))], outline="#555577")
    if board == "dock_ui" and side == 1: d.rectangle([T((17.3, 28.5)), T((44.7, 0.1))], outline="#555577")
    pw = {"DOCK_GND": "#707070", "DOCK_3V3": "#cc4444", "DOCK_5V": "#dd8800", "DOCK_VBUS_RAW": "#dd00dd", "DOCK_1V1": "#4488ff", "DOCK_VBACKUP": "#33aa33"}
    P = [p for p in parts.values() if p.layer == side]
    for p in parts.values():
        for s, n, t in p.pads:
            if p.layer == side or t: d.polygon([T(q) for q in s], fill=pw.get(p.net(n), "#c8a040"))
    for p in P:
        d.rectangle([T((p.box[0], p.box[3])) if side == 1 else T((p.box[2], p.box[3])), T((p.box[2], p.box[1])) if side == 1 else T((p.box[0], p.box[1]))], outline="#ff6666" if p.spec["dnp"] else "#66ddff")
        s, *_ = next(q for q in p.pads if q[1] in ("1", "A1B12")); c = T((sum(q[0] for q in s) / len(s), sum(q[1] for q in s) / len(s))); d.ellipse([c[0] - 3, c[1] - 3, c[0] + 3, c[1] + 3], fill="white")
        c = T(((p.box[0] + p.box[2]) / 2, (p.box[1] + p.box[3]) / 2)); ff = fs if len(p.pads) == 2 and p.h < 1 else f; w = d.textlength(p.d, font=ff); d.text((c[0] - w / 2, c[1] - 6), p.d, fill="white", font=ff)
    d.text((8, 6), f"{board}  {'top' if side == 1 else 'bottom (seen from below)'}   white dot = pin 1, pink box = not fitted", fill="white", font=f); im.save(file)
if __name__ == "__main__":
    F = {k: v for f in sys.argv[1].split(",") for k, v in load(f).items()}; out = pathlib.Path(sys.argv[2]); tot = 0
    for i, b in enumerate(PLACE):
        miss = set(SPEC[b]) ^ set(PLACE[b]); assert not miss, (b, miss)
        parts = {d: Part(d, SPEC[b][d], F, at) for d, at in PLACE[b].items()}; bad = check(b, parts); tot += len(bad)
        print(b, len(parts), "parts,", len(bad), "breaches"); [print("  ", x) for x in bad]
        if len(sys.argv) > 4:
            G = json.load(open(sys.argv[3 + i], encoding="utf8")); e = 0
            for d, p in parts.items():
                for s, n, _ in p.pads:
                    q = bx(s); c = (q[0] + q[2]) / 2, (q[1] + q[3]) / 2; m = min(math.hypot(c[0] - r[2], c[1] - r[3]) for r in G[d]["pads"] if r[0] == n); e = max(e, m)
                    if m > 0.05: print("   model and editor differ:", d, n, round(m, 2))
            print("   largest difference between model and editor pads:", round(e, 3), "mm"); tot += e > 0.05
        (out / f"place_{b}.json").write_text(json.dumps(dict(board=b, parts=PLACE[b])))
        for side in (1, 2): draw(b, parts, side, out / f"{b}_placement_{'top' if side == 1 else 'bottom'}.png")
        if b == "dock_main":
            for a, n, c, k in (("U104", "2", "C_U104", "1"), ("U104", "3", "C_VBAT", "1"), ("U107", "7", "C_U107", "1"), ("U107", "6", "C_VBAT", "1"), ("U101", "21", "Y101", "1"), ("U101", "22", "R_XO", "1"), ("Q101", "1", "U105", "3"), ("U105", "5", "C_U105", "1"), ("U101", "49", "C_VIN", "1"), ("U101", "48", "L101", "1"), ("U101", "46", "C_AVDD", "1"), ("U101", "52", "R104A", "1"), ("U101", "51", "R104B", "1"),
                               *((("U101", str(p), f"C_IO{j + 1}", "1")) for j, p in enumerate((1, 11, 20, 30, 38, 45, 49, 53))), *((("U101", str(p), f"C_DV{j + 1}", "1")) for j, p in enumerate((6, 23, 39)))): print("   ", a, n, "-", c, k, dist(parts, a, n, c, k), "mm")
    sys.exit(tot > 0)
