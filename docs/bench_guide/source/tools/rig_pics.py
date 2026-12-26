import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
from rig import g, render, OUT
I = g.I
B = [(g.base(), I, np.zeros(3))]
which = sys.argv[1:]
z = g.KF + g.UNDER + g.T          # top face of the Key board = 11.1
KY = g.DOME + 3                   # world Y of the Key board edge at a 3 mm gap

def strips(gap, left=7.0, right=7.0):
    """Side strips standing on edge between the rails and the Key holder (illustration)."""
    y0 = g.DOME + gap + g.SET + 2
    out = []
    for x0, t in ((g.CH[0], left), (g.CH[1] - right, right)):
        out.append((g.Part('side_strip').add(g.rect(x0 + .05, y0, x0 + t - .15, y0 + 24), 0, 6), I, np.zeros(3)))
    return out

if not which or 'exploded' in which:
    pull = {"dock_tray": (0, -12, 34), "dock_board": (0, 2, 34), "dock_lid": (0, 16, 34), "dock_screws": (0, -28, 34), "key_tray": (0, 34, 8), "key_board": (0, 34, 26),
            "key_lid": (0, 34, 42), "key_screws": (0, 34, 56), "clamp_bar": (0, 62, 8), "bar_screws": (0, 62, 18), "gap_bar": (0, 10, 8)}
    marks = [
        (1, (58, 30, 6), None, -110, 90),                          # base (rail)
        (2, (20, -3.5, 32.5), 'dock_tray', -40, -110),             # dock_tray, top edge
        (3, (3, 0, 26.5), 'dock_board', 60, -120),                 # Dock board
        (4, (44, 2.4, 9), 'dock_lid', -150, 60),                   # dock_lid
        (5, (43.6, -7.8, 5.25), 'dock_screws', -10, 120),          # Dock screws
        (6, (20, KY + 45, 3), 'key_tray', 40, 130),                # key_tray (tail)
        (7, (4, KY + 12, z), 'key_board', 150, -20),               # Key board
        (8, (-3, KY + 22, z + g.T + 2.4), 'key_lid', 150, 0),      # key_lid
        (9, (-3.6, KY + 25, z + 2.4 + 2.4), 'key_screws', 130, -60),
        (10, (40, 9.5, 6), 'gap_bar', -150, 30),                   # gap bar
        (11, (10, 47, g.KF + 4), 'clamp_bar', 110, 90),            # clamp bar
        (12, (-18, 47, g.KF + 4 + 2.4), 'bar_screws', 60, -110),
    ]
    render(B + g.dock_side() + g.key_side(3), OUT + 'rig_exploded.png', (1500, 1300), az=40, el=30, pull=pull, marks=marks, r=44)
if not which or 'dock' in which:
    pull = {"dock_tray": (0, -14, 0), "dock_board": (0, 0, 0), "dock_lid": (0, 14, 0), "dock_screws": (0, -30, 0)}
    render(g.dock_side(), OUT + 'rig_step_dock.png', (1100, 800), az=40, el=28, pull=pull)
if not which or 'key' in which:
    pull = {"key_tray": (0, 0, 0), "key_board": (0, 0, 14), "key_lid": (0, 0, 28), "key_screws": (0, 0, 40)}
    bodies = [b for b in g.key_side(3) if b[0].name in ('key_tray', 'key_board', 'key_lid', 'key_screws')]
    render(bodies, OUT + 'rig_step_key.png', (1100, 800), az=40, el=28, pull=pull)
if not which or 'done' in which:
    render(B + g.dock_side() + g.key_side(3) + strips(3), OUT + 'rig_step_done.png', (1100, 800), az=38, el=38)
if not which or 'top' in which:
    marks = [
        (1, (20, 6.3, 6), None, 0, -70) if False else (1, (-11, 9.5, 6), None, 110, 0),   # gap bar
        (2, (-10.5, KY + 20, 6), None, 110, 30),                 # side strip (right in the picture)
        (3, (50.5, KY + 20, 6), None, -110, 30),                 # side strip (left)
        (4, (20, 47, g.KF + 4), None, 0, 0),                     # clamp bar
        (5, (12.5, 4.3, 12), None, 280, -115),                      # Key LED into Dock receiver
        (6, (27.5, 4.3, 12), None, -280, -115),                      # Dock LED into Key receiver
    ]
    render(B + g.dock_side() + g.key_side(3) + strips(3), OUT + 'rig_top.png', (1040, 720), az=90, el=80, marks=marks, r=44)
if not which or 'tilt' in which:
    render(B + g.dock_side() + g.key_side(g.TILT_GAP, tilt=10), OUT + 'rig_tilt.png', (1040, 720), az=90, el=80)
if not which or 'upright' in which:
    render(B + g.dock_side() + g.key_side_up(5), OUT + 'rig_upright.png', (1100, 800), az=30, el=42)
