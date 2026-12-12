#!/usr/bin/env python3
"""Final miniature Key PCB (#12), DRAFT v0.2: the mechanical interface only.

What this board file fixes (because the housing in mechanical/key_housing/
is built around it and will be ordered before Rev A bring-up):
  * outline 26.6 x 57.0 mm (rounded antenna-end corners) with four notches for the titanium screw ears,
    plus the two snap-off SWD tabs on the -X (left) edge
  * positions of every part that touches the housing: USB-C J1, the three
    side switches, IR TX/RX (15.00 mm pitch on the bottom edge), Hall U13,
    the MDBT50Q-1MV2 module and its antenna keep-out, the OLED module's
    4 wire pads, PAD_BATT+/-, the two status LEDs, the sled rest pads
  * the isolation moat band (same place as Rev 0.3)

What it does NOT do yet: the rest of the electronics. Those get placed and
routed from the Rev A netlist after bring-up (#6/#7), inside the free zones
drawn on Dwgs.User. Nothing here is routed.

Parameters come straight from mechanical/key_housing/key_housing.py so the
board and the housing cannot drift apart.

Coordinates: KiCad board coords, origin = top-left of the finished board
(antenna end), Y down.  Housing coords (X right, Y up from the IR edge):
  kx = X + pcb_w/2,  ky = pcb_l - Y

Run:  python3 generate_key_final_draft.py
"""
from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(REPO / "hardware" / "scripts"))
from generate_rough_pcbs import Comp, check_collisions, write_kicad_pcb  # noqa: E402


def load_housing_params() -> dict:
    """Read P from key_housing.py without needing cadquery installed."""
    src = (REPO / "mechanical" / "key_housing" / "key_housing.py").read_text()
    start = src.index("P = dict(")
    end = src.index("\n)\n", start) + 3
    ns: dict = {}
    exec(src[start:end], ns)  # plain literal dict
    return ns["P"]


P = load_housing_params()
W, L = P["pcb_w"], P["pcb_l"]


def k(x: float, y: float) -> tuple[float, float]:
    """Housing (X, Y) -> KiCad (kx, ky)."""
    return round(x + W / 2, 3), round(L - y, 3)


def outline() -> list[tuple[float, float]]:
    """Edge.Cuts polygon (KiCad coords), clockwise from the top-left arc."""
    import math
    nx = W / 2 - P["notch_x"]               # notch depth from each long edge
    t0, t1 = L - P["notch_top_y1"], L - P["notch_top_y0"]   # top notches in KiCad Y
    b0 = L - P["notch_bot_y"]
    r = P["pcb_top_r"]
    arc_l = [(round(r - r * math.cos(math.radians(a)), 3), round(r - r * math.sin(math.radians(a)), 3))
             for a in range(0, 91, 10)]                     # left top corner, from (0, r) to (r, 0)
    arc_r = [(round(W - r + r * math.sin(math.radians(a)), 3), round(r - r * math.cos(math.radians(a)), 3))
             for a in range(0, 91, 10)]                     # right top corner, from (W-r, 0) to (W, r)
    pts = arc_l + arc_r + [
        (W, t0), (W - nx, t0), (W - nx, t1), (W, t1),          # right top notch
        (W, b0), (W - nx, b0), (W - nx, L),                    # right bottom notch
        (nx, L), (nx, b0), (0.0, b0),                          # left bottom notch
        # left edge going up: Vault tab (bridge ky 23.5..28.5), top notch, Comms tab (bridge ky 8.2..11.2)
        (0.0, 28.5), (-2.0, 28.5), (-2.0, 31.5), (-8.5, 31.5), (-8.5, 19.5), (-2.0, 19.5), (-2.0, 23.5), (0.0, 23.5),
        (0.0, t1), (nx, t1), (nx, t0), (0.0, t0),
        (0.0, 11.2), (-2.0, 11.2), (-2.0, 16.5), (-8.5, 16.5), (-8.5, 4.0), (-2.0, 4.0), (-2.0, 8.2), (0.0, 8.2),
    ]
    return pts


def mousebites():
    return [("MB_COMMS", 0.0, [8.7, 9.7, 10.7], 0.50),
            ("MB_VAULT", 0.0, [24.0, 25.0, 26.0, 27.0, 28.0], 0.50)]


def comps() -> list[Comp]:
    c: list[Comp] = []
    hw = W / 2
    # MDBT50Q-1MV2 at the antenna end, antenna edge flush with the board edge
    x, y = k(0, L - 15.5 / 2)
    c.append(Comp("U2", "MDBT50Q-1MV2", "DNP", "Raytac_MDBT50Q", x, y, 10.5, 15.5, "B.Cu", 0, dnp=True, kind="module",
                  note="antenna end flush with board top edge; top 3.8 mm = all-layer RF keep-out"))
    # USB-C on the -X edge, 0.77 mm overhang (housing recess is designed for this)
    ux = -hw - P["usb_overhang"] + P["usb_body"][0] / 2
    x, y = k(ux, P["usb_y"])
    c.append(Comp("J1", "TYPE-C-31-M-12", "C165948", "USB_C_16P", x, y, P["usb_body"][0], P["usb_body"][1], "B.Cu", 90,
                  kind="usbc", note="mouth 0.77 mm past the board edge"))
    # three side switches, actuator at the +X board edge
    for i, yy in enumerate(P["btn_y"]):
        x, y = k(hw - 3.55 / 2, yy)
        c.append(Comp(f"SW{i + 1}", "EVQP7C01P", "C388883", "SW_EVQP7", x, y, 3.55, 3.5, "B.Cu", 0, kind="switch",
                      note=["DOWN", "SELECT", "UP"][i] + " (actuator flush with +X edge)"))
    # IR on the bottom edge, exactly 15.00 mm apart, facing out of the edge
    x, y = k(-P["ir_x"], 0.8)
    c.append(Comp("D1", "XYC-IR26C-LX4", "C2693592", "IR_1206_Side", x, y, 3.2, 1.6, "B.Cu", 0, kind="ir", note="IR_TX"))
    x, y = k(P["ir_x"], 2.55 / 2)
    c.append(Comp("Q1", "VEMT2023SLX01", "C2843576", "VEMT_SideLook", x, y, 2.3, 2.55, "B.Cu", 0, kind="ir", note="IR_RX"))
    x, y = k(0, 2.2)
    c.append(Comp("U13", "DRV5032", "C140921", "SOT-23-3", x, y, 2.92, 2.2, "B.Cu", 0, kind="sot23_3",
                  note="Hall: Dock magnets sit under the bottom face"))
    # OLED module wire pads (4 PTH, 2.54 mm, GND VCC SCL SDA top to bottom). The module's own
    # header holes overhang the board edge, so 4 short wires (30 AWG) go to these.
    pin_y = P["mod_y0"] + P["mod_y"] / 2
    for i, name in enumerate(["GND", "VCC", "SCL", "SDA"]):
        x, y = k(-hw + 3.2, pin_y + 3.81 - 2.54 * i)
        c.append(Comp(f"J_OLED{i + 1}", f"OLED_{name}", "DNP", "WirePad_PTH_0.8", x, y, 1.6, 1.6, "B.Cu", 0, dnp=True,
                      through_hole=True, kind="pads4", note=f"OLED module {name} wire"))
    # battery wire pads (no paste)
    for ref, pos in (("PAD_BATT+", P["batt_plus_pad"]), ("PAD_BATT-", P["batt_minus_pad"])):
        x, y = k(*pos)
        c.append(Comp(ref, ref.split("_")[1], "DNP", "SolderPad_3.0x2.5mm_ENIG", x, y, 3.0, 2.5, "B.Cu", 0, dnp=True,
                      board_only=True, kind="batt_pad", note="wire from the AAA contact through the sled floor"))
    # status LEDs: reverse-mount through a 1.2 mm PCB hole (part TBD at #12)
    for ref, pos, note in (("LED1", P["led_vault"], "Vault LED, visible through the lens"),
                           ("LED2", P["led_comms"], "Comms LED, visible through the cap light hole")):
        x, y = k(*pos)
        c.append(Comp(ref, "LED_reverse_mount", "TBD", "LED_0603", x, y, 1.6, 0.8, "B.Cu", 0, kind="led", note=note))
    # SWD headers on the snap-off tabs
    c.append(Comp("J_SWD_COMMS", "SWD_COMMS_1x5", "DNP", "PinHeader_1x5_P2.54mm", -4.6, 10.25, 2.54, 11.6, "B.Cu", 0,
                  dnp=True, through_hole=True, kind="swd_th", pin_labels=["3V3", "DIO", "CLK", "RST", "GND"],
                  note="Comms SWD tab (north of moat)"))
    c.append(Comp("J_SWD_VAULT", "SWD_VAULT_1x5", "DNP", "PinHeader_1x5_P2.54mm", -4.6, 25.5, 2.54, 11.6, "B.Cu", 0,
                  dnp=True, through_hole=True, kind="swd_th", pin_labels=["3V3", "DIO", "CLK", "NRST", "GND"],
                  note="Vault SWD tab (south of moat)"))
    return c


def sled_pads() -> list[tuple[float, float]]:
    """2 x 2 mm B.Cu keep-outs where the sled's rest pads touch the board (housing coords)."""
    return [tuple(q) for q in P["sled_pads"]]


def drawings() -> list[str]:
    """Dwgs.User / Cmts.User lines + B.Cu keep-out zones for the constraints."""
    out = []

    def rect(x0, y0, x1, y1, layer="Dwgs.User", w=0.1):
        return f'  (gr_rect (start {x0:.3f} {y0:.3f}) (end {x1:.3f} {y1:.3f}) (stroke (width {w}) (type solid)) (fill none) (layer "{layer}"))'

    def text(s, x, y, layer="Dwgs.User", size=0.6):
        return f'  (gr_text "{s}" (at {x:.3f} {y:.3f}) (layer "{layer}") (effects (font (size {size} {size}) (thickness 0.1))))'

    def keepout_b(x0, y0, x1, y1, name):
        return (f'  (zone (net 0) (net_name "") (layers "B.Cu") (name "{name}") (hatch edge 0.5) '
                f'(keepout (tracks allowed) (vias allowed) (pads not_allowed) (copperpour allowed) (footprints not_allowed)) '
                f'(polygon (pts (xy {x0:.3f} {y0:.3f}) (xy {x1:.3f} {y0:.3f}) (xy {x1:.3f} {y1:.3f}) (xy {x0:.3f} {y1:.3f}))))')

    # isolation moat
    m0, m1 = L - P["moat_y"][1], L - P["moat_y"][0]
    out.append(rect(0, m0, W, m1))
    out.append(text("ISOLATION MOAT (only VAULT_3V3, COMMS_3V3, COMMS_VBUS, D+/D-, VAULT_TX cross)", W / 2, (m0 + m1) / 2, size=0.45))
    # OLED module footprint on F side (overhangs 0.6 mm each side) and glass
    mx0, my0 = k(-P["mod_x"] / 2, P["mod_y0"] + P["mod_y"])
    mx1, my1 = k(P["mod_x"] / 2, P["mod_y0"])
    out.append(rect(mx0, my0, mx1, my1, "F.Fab"))
    out.append(text("OLED MODULE (F side, 1.5 mm stand-off, Kapton under it)", W / 2, my0 + 1.0, "F.Fab", 0.5))
    gx0, gy0 = k(P["glass_off_x"] - P["glass_x"] / 2, P["mod_y0"] + P["mod_y"] / 2 + P["glass_y"] / 2)
    gx1, gy1 = k(P["glass_off_x"] + P["glass_x"] / 2, P["mod_y0"] + P["mod_y"] / 2 - P["glass_y"] / 2)
    out.append(rect(gx0, gy0, gx1, gy1, "F.Fab"))
    # frame metal stop line
    out.append(f'  (gr_line (start -1 {L - P["frame_y_top"]:.3f}) (end {W + 1} {L - P["frame_y_top"]:.3f}) '
               f'(stroke (width 0.15) (type dash)) (layer "Dwgs.User"))')
    out.append(text("Ti frame ends here; cap (nylon) above", W / 2, L - P["frame_y_top"] - 0.6, size=0.45))
    # sled rest pads: no B.Cu parts
    for (x, y) in sled_pads():
        kx, ky = k(x, y)
        out.append(keepout_b(kx - 1.1, ky - 1.1, kx + 1.1, ky + 1.1, "SLED_PAD"))
    # USB-C keep the -X edge strip around J1 free for the shell
    # height limits
    out.append(text("B.Cu height limit 2.05 mm (sled floor at -3.4 mm); USB-C 3.26 mm only in its sled cut-out", W / 2, 20.5, size=0.4))
    return out


def main():
    cs = comps()
    regions = [("main", 0.0, 0.0, W, L), ("tab_c", -8.5, 4.0, 0.0, 16.5), ("tab_v", -8.5, 19.5, 0.0, 31.5),
               # J1's mouth deliberately overhangs the -X edge by usb_overhang (whole J1 box allowed here)
               ("usb_lip", -P["usb_overhang"] - 0.01, L - P["usb_y"] - P["usb_body"][1] / 2 - 0.01,
                P["usb_body"][0], L - P["usb_y"] + P["usb_body"][1] / 2 + 0.01)]
    pads = [Comp(f"SLEDPAD{i}", "keepout", "DNP", "-", *k(x, y), 2.0, 2.0, "B.Cu", 0, dnp=True)
            for i, (x, y) in enumerate(sled_pads())]
    check_collisions("Key final draft v0.2 (+ sled pads)", regions, cs + pads, margin=0.2)
    pcb = HERE / "key_final_draft.kicad_pcb"
    write_kicad_pcb(pcb, W, L, cs, traces=[], vias=[], keepout=(W / 2 - 5.75, 0.0, W / 2 + 5.75, 3.8),
                    outline_pts=outline(), mousebites=mousebites())
    txt = pcb.read_text().rstrip()
    assert txt.endswith(")")
    txt = txt[:-1] + "\n".join(drawings()) + "\n)\n"
    txt = txt.replace('(generator "key_n_dock_rev03_layout")', '(generator "key_n_dock_key_final_draft_v0_2")')
    pcb.write_text(txt)
    # placement table (KiCad coords) for #12
    rows = ["| Ref | Part | Side | KiCad X | KiCad Y | Rot | Note |", "| :-- | :-- | :-- | --: | --: | --: | :-- |"]
    for c in cs:
        rows.append(f"| {c.ref} | {c.val} | {c.layer} | {c.x:.2f} | {c.y:.2f} | {int(c.rot)} | {c.note} |")
    (HERE / "placement_v0_2.md").write_text(
        "# Final Key PCB draft v0.2: fixed placements\n\n"
        f"Board {W} x {L} mm (finished, after snapping off the SWD tabs). Generated by "
        "`generate_key_final_draft.py` from the housing parameters. Origin = top-left (antenna end), Y down.\n\n"
        + "\n".join(rows) + "\n\nSled rest pads (2 x 2 mm, no B.Cu parts; KiCad coords): "
        + ", ".join(f"({k(x, y)[0]:.1f}, {k(x, y)[1]:.1f})" for x, y in sled_pads()) + "\n")
    (HERE / "outline_v0_2.json").write_text(json.dumps({"w": W, "l": L, "outline": outline()}, indent=1))
    print("wrote", pcb.name, "placement_v0_2.md", "outline_v0_2.json")


if __name__ == "__main__":
    main()


def preview_png(path: Path) -> None:
    """2D preview (looking at the B side through the board, X not mirrored). Needs matplotlib."""
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    from matplotlib.patches import Polygon, Rectangle

    fig, ax = plt.subplots(figsize=(6.2, 9), dpi=130)
    ax.add_patch(Polygon(outline(), closed=True, fc="#1d1f24", ec="#e8e8e8", lw=1.2))
    ax.add_patch(Rectangle((W / 2 - 5.75, 0), 11.5, 3.8, fc="none", ec="#ef4444", hatch="////", lw=0.8))
    ax.text(W / 2, 2.2, "RF keep-out", color="#fca5a5", ha="center", fontsize=6)
    m0, m1 = L - P["moat_y"][1], L - P["moat_y"][0]
    ax.add_patch(Rectangle((0, m0), W, m1 - m0, fc="#f59e0b33", ec="#f59e0b", lw=0.6))
    ax.text(W / 2, (m0 + m1) / 2 + 0.4, "isolation moat", color="#fbbf24", ha="center", fontsize=6)
    mx0, my0 = k(-P["mod_x"] / 2, P["mod_y0"] + P["mod_y"])
    ax.add_patch(Rectangle((mx0, my0), P["mod_x"], P["mod_y"], fc="none", ec="#60a5fa", ls="--", lw=0.8))
    ax.text(W / 2, my0 + 1.6, "OLED module outline (F side)", color="#93c5fd", ha="center", fontsize=6)
    fy = L - P["frame_y_top"]
    ax.axhline(fy, color="#a3a3a3", ls=":", lw=0.8)
    ax.text(W + 0.3, fy, "Ti frame ends\n(cap above)", color="#d4d4d4", fontsize=5.5, va="center")
    for (x, y) in sled_pads():
        kx, ky = k(x, y)
        ax.add_patch(Rectangle((kx - 1, ky - 1), 2, 2, fc="#22c55e55", ec="#22c55e", lw=0.5))
    for c in comps():
        col = {"module": "#94a3b8", "usbc": "#cbd5e1", "switch": "#e5e7eb", "ir": "#a855f7", "pads4": "#facc15",
               "batt_pad": "#facc15", "led": "#f87171", "swd_th": "#fde68a", "sot23_3": "#64748b"}.get(c.kind, "#888")
        ax.add_patch(Rectangle((c.x - c.w / 2, c.y - c.h / 2), c.w, c.h, fc=col + "aa", ec=col, lw=0.6))
        ax.text(c.x, c.y, c.ref.replace("J_SWD_", "SWD\n"), color="black", ha="center", va="center", fontsize=4.6)
    ax.set_xlim(-10, W + 5)
    ax.set_ylim(L + 2, -2)
    ax.set_aspect("equal")
    ax.set_facecolor("#0f172a")
    ax.set_title(f"Final Key PCB draft v0.2, {W} x {L} mm (B side seen through the board)\n"
                 "green = sled rest pads (no parts), yellow = wire pads", fontsize=7.5)
    ax.tick_params(labelsize=6)
    fig.tight_layout()
    fig.savefig(path, facecolor="white")
    plt.close(fig)


if __name__ == "__main__" and "--png" in sys.argv:
    preview_png(HERE / "key_final_draft_preview.png")
    print("wrote key_final_draft_preview.png")
