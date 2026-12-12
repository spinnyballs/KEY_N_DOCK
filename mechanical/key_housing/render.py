#!/usr/bin/env python3
"""Mesh sanity report (watertight, volume) for out/stl, and STL copies of the
reference bodies (PCB, OLED module, AAA, ...) in out/stl_ref for the viewer.

Run after key_housing.py:  python render.py   then  node viewer/build.mjs
"""
import json
import sys
import tempfile
from pathlib import Path

import trimesh

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import key_housing as kh  # noqa: E402
import cadquery as cq  # noqa: E402

OUT = HERE / "out"

def load_meshes(with_refs=True):
    meshes = {}
    for f in sorted((OUT / "stl").glob("*.stl")):
        meshes[f.stem] = trimesh.load(f)
    if with_refs:
        refs = kh.ref_bodies()
        with tempfile.TemporaryDirectory() as td:
            for n, w in refs.items():
                ws = w if isinstance(w, list) else [w]
                for i, x in enumerate(ws):
                    fn = Path(td) / f"ref_{n}{i}.stl"
                    cq.exporters.export(x, str(fn), tolerance=0.05)
                    meshes[f"ref_{n}{i}"] = trimesh.load(fn)
    return meshes


def main():
    meshes = load_meshes()
    report = {}
    for n, m in meshes.items():
        if not n.startswith("ref_"):
            report[n] = dict(watertight=bool(m.is_watertight), volume_mm3=round(float(m.volume), 1),
                             extents=[round(float(e), 2) for e in m.extents])
    (OUT / "mesh_check.json").write_text(json.dumps(report, indent=1))
    print(json.dumps(report, indent=1))
    refdir = OUT / "stl_ref"
    refdir.mkdir(exist_ok=True)
    for n, m in meshes.items():
        if n.startswith("ref_"):
            m.export(refdir / f"{n}.stl")


if __name__ == "__main__":
    main()
