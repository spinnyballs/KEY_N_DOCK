"""Pictures of the printed IR frame for the bench guide. Uses the repo's own generator (mechanical/printed/tools/gen_ir_frame.py)
for the geometry and adds numbered markers like the board maps."""
import math, sys, importlib.util
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from lib import DECK, REPO

SRC = REPO + '/mechanical/printed/tools/gen_ir_frame.py'
spec = importlib.util.spec_from_file_location('gen_ir_frame', SRC)
g = importlib.util.module_from_spec(spec); spec.loader.exec_module(g)
OUT = DECK + '/img/'
g.COLOR.update({'side_strip': (235, 205, 70), 'dock_screws': (175, 175, 182), 'key_screws': (175, 175, 182), 'bar_screws': (175, 175, 182)})


def render(bodies, file, size=(1500, 1000), az=-50, el=32, pull=None, marks=(), r=30, bg=246):
    """Copy of gen_ir_frame.render with numbered markers. marks: (number, world point, part whose pull applies or None, dx, dy)."""
    pull0 = pull or {}
    pullx = {**pull0, 'optics': None, 'plug': None} if pull else None; last = (0, 0, 0); bodies = g.dress(bodies)
    S = 2; w, h = size[0] * S, size[1] * S; a, e = math.radians(az), math.radians(el)
    fwd = -np.array([math.cos(e) * math.cos(a), math.cos(e) * math.sin(a), math.sin(e)]); right = np.cross(fwd, [0, 0, 1]); right /= np.linalg.norm(right); up = np.cross(right, fwd)
    tris, cols = [], []
    for p, M, o in bodies:
        last = (pullx.get(p.name, (0, 0, 0)) or last) if pullx else last
        t = p.mesh() @ M.T + o + np.array(last)
        if np.linalg.det(M) < 0: t = t[:, ::-1]
        n = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]); n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        light = .42 + .38 * np.clip(n @ np.array([.35, -.45, .82]), 0, 1) + .2 * np.clip(n @ -fwd, 0, 1); tris.append(t); cols.append(light[:, None] * np.array(g.COLOR.get(p.name, (190, 190, 195))))
    t, c = np.vstack(tris), np.vstack(cols); uv = np.stack([t @ right, t @ up, t @ fwd], -1)
    lo, hi = uv.reshape(-1, 3).min(0), uv.reshape(-1, 3).max(0); k = min(w * .92 / (hi[0] - lo[0]), h * .92 / (hi[1] - lo[1]))
    px = (uv[..., 0] - (lo[0] + hi[0]) / 2) * k + w / 2; py = h / 2 - (uv[..., 1] - (lo[1] + hi[1]) / 2) * k
    img = np.full((h, w, 3), bg, np.float32); zb = np.full((h, w), np.inf, np.float32)
    for i in range(len(t)):
        x, y, z = px[i], py[i], uv[i, :, 2]; d = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])
        if d >= -1e-9: continue
        x0, x1, y0, y1 = max(int(x.min()), 0), min(int(x.max()) + 2, w), max(int(y.min()), 0), min(int(y.max()) + 2, h)
        if x0 >= x1 or y0 >= y1: continue
        X, Y = np.meshgrid(np.arange(x0, x1) + .5, np.arange(y0, y1) + .5)
        b1 = ((X - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (Y - y[0])) / d; b2 = ((x[1] - x[0]) * (Y - y[0]) - (X - x[0]) * (y[1] - y[0])) / d
        m = (b1 >= -1e-6) & (b2 >= -1e-6) & (b1 + b2 <= 1 + 1e-6); Z = z[0] + b1 * (z[1] - z[0]) + b2 * (z[2] - z[0]); m &= Z < zb[y0:y1, x0:x1] - 1e-4
        zb[y0:y1, x0:x1][m] = Z[m]; img[y0:y1, x0:x1][m] = c[i]
    f = np.where(np.isinf(zb), 1e4, zb); edge = np.zeros_like(f, bool)
    edge[:, 1:] |= np.abs(f[:, 1:] - f[:, :-1]) > .9; edge[1:] |= np.abs(f[1:] - f[:-1]) > .9; img[edge] *= .35
    im = Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).resize(size, Image.LANCZOS); d = ImageDraw.Draw(im)
    font = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', int(r * 1.05))
    for num, q, part, dx, dy in marks:
        q = np.array(q, float) + np.array(pull0.get(part, (0, 0, 0)) if part else (0, 0, 0))
        u = ((q @ right - (lo[0] + hi[0]) / 2) * k + w / 2) / S, (h / 2 - (q @ up - (lo[1] + hi[1]) / 2) * k) / S
        cx, cy = u[0] + dx, u[1] + dy
        if dx or dy:
            d.line([u, (cx, cy)], fill=(20, 20, 20), width=4); d.ellipse([u[0] - 7, u[1] - 7, u[0] + 7, u[1] + 7], fill=(20, 20, 20))
        d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=(255, 230, 0), outline=(20, 20, 20), width=3)
        d.text((cx, cy), str(num), font=font, fill=(20, 20, 20), anchor='mm')
    im.save(file); print('wrote', file, size)
    return im
