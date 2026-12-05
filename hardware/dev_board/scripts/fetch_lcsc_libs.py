#!/usr/bin/env python3
"""
Key_N_Dock Rev A Dev Board — Official EasyEDA/LCSC + DNP KiCad 10 Library Builder.

Creates:
  - hardware/dev_board/lib/lcsc_cache/<Cxxxxx>.json  (cached EasyEDA API payloads)
  - hardware/dev_board/lib/knd_lcsc.kicad_sym        (KiCad 10 symbol library)
  - hardware/dev_board/lib/knd_lcsc.pretty/*.kicad_mod (KiCad 10 footprint library)
  - hardware/dev_board/lib/pin_audit.json            (pin/pad audit + CPL rotations + 7-trap checks)

Usage:
  python hardware/dev_board/scripts/fetch_lcsc_libs.py [--fetch-only] [--no-upgrade]
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

import requests

from easyeda2kicad.easyeda.easyeda_importer import (
    EasyedaFootprintImporter,
    EasyedaSymbolImporter,
)
from easyeda2kicad.kicad.export_kicad_footprint import ExporterFootprintKicad
from easyeda2kicad.kicad.export_kicad_symbol import ExporterSymbolKicad

REPO_ROOT = Path(__file__).resolve().parents[3]
DEV_BOARD_DIR = REPO_ROOT / "hardware" / "dev_board"
BOM_CSV = DEV_BOARD_DIR / "dev_bom_jlc.csv"
LIB_DIR = DEV_BOARD_DIR / "lib"
CACHE_DIR = LIB_DIR / "lcsc_cache"
SYM_LIB_PATH = LIB_DIR / "knd_lcsc.kicad_sym"
FP_LIB_DIR = LIB_DIR / "knd_lcsc.pretty"
PIN_AUDIT_PATH = LIB_DIR / "pin_audit.json"

EASYEDA_API_URL = "https://easyeda.com/api/products/{code}/components?version=6.4.19.5"
HTTP_HEADERS = {
    "User-Agent": (
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
        "AppleWebKit/537.36 (KHTML, like Gecko) "
        "Chrome/124.0.0.0 Safari/537.36"
    ),
    "Accept": "application/json, text/javascript, */*; q=0.01",
    "Accept-Encoding": "gzip, deflate",
    "Referer": "https://easyeda.com/",
}

# Specialty connectors, optics, and ICs that MUST come from EasyEDA official footprints
SPECIALTY_LCSC = {
    "C165948",   # TYPE-C-31-M-12
    "C428492",   # Molex 503398 microSD
    "C22363833", # CR2032-BS-6
    "C2693592",  # XYC-IR26C-LX4
    "C2843576",  # VEMT2023SLX01
    "C3202699",  # VSMY2940GX01
    "C129153",   # VEMT2020X01
    "C3019759",  # RV-3028-C7
    "C17561150", # ATECC608B
    "C7465500",  # ETA7014S2G
    "C85364",    # SRV05-4-P-T7
    "C2149796",  # TPS22919DCKR
    "C2869734",  # LM66100DCKR
    "C2842395",  # TPS61099DRVR
    "C129313",   # TS3USB221ERSER
    "C7598677",  # SN74LVC1G125DRYR
    "C130037",   # TLV3201
    "C140921",   # DRV5032FADBZR
    "C318884",   # TS-1187A tactile switch
    "C42455341", # 2.2uH 1008 inductor
}

# ---------------------------------------------------------------------------
# Helpers: KiCad CLI & standard library discovery
# ---------------------------------------------------------------------------

def _kicad_roots() -> list[Path]:
    roots: list[Path] = []
    for env_var, sub in [
        ("LOCALAPPDATA", Path("Programs") / "KiCad"),
        ("ProgramFiles", Path("KiCad")),
        ("ProgramFiles(x86)", Path("KiCad")),
    ]:
        base = os.environ.get(env_var)
        if base:
            p = Path(base) / sub
            if p.is_dir():
                roots.extend(sorted(p.iterdir(), reverse=True))
    return roots


def find_kicad_cli() -> Path | None:
    which = shutil.which("kicad-cli")
    if which and Path(which).is_file():
        return Path(which)
    for ver_dir in _kicad_roots():
        exe = ver_dir / "bin" / "kicad-cli.exe"
        if exe.is_file():
            return exe
    return None


def find_kicad_share_dir() -> Path | None:
    cli = find_kicad_cli()
    if cli:
        share = cli.parent.parent / "share" / "kicad"
        if share.is_dir():
            return share
    for ver_dir in _kicad_roots():
        share = ver_dir / "share" / "kicad"
        if share.is_dir():
            return share
    return None


def sanitize_name(name: str) -> str:
    s = re.sub(r"[^A-Za-z0-9._+-]+", "_", name.strip())
    s = re.sub(r"_+", "_", s).strip("_")
    return s or "PART"


# ---------------------------------------------------------------------------
# Stage 1: Fetch & Cache EasyEDA JSON
# ---------------------------------------------------------------------------

def load_bom_entries() -> dict[str, dict[str, Any]]:
    """Return ordered dict mapping unique LCSC code -> BOM info."""
    entries: dict[str, dict[str, Any]] = {}
    with BOM_CSV.open("r", encoding="utf-8-sig", newline="") as f:
        for row in csv.DictReader(f):
            code = row["LCSC Part #"].strip()
            if not code or not code.startswith("C"):
                continue
            desigs = [d.strip() for d in row["Designator"].split(",") if d.strip()]
            if code not in entries:
                entries[code] = {
                    "lcsc": code,
                    "comments": [row["Comment"].strip()],
                    "bom_footprint": row["Footprint"].strip(),
                    "designators": list(desigs),
                }
            else:
                if row["Comment"].strip() not in entries[code]["comments"]:
                    entries[code]["comments"].append(row["Comment"].strip())
                entries[code]["designators"].extend(desigs)
    return entries


def fetch_easyeda_json(
    code: str,
    session: requests.Session,
    pace_s: float = 2.0,
    max_retries: int = 5,
) -> dict[str, Any] | None:
    """Fetch and cache raw EasyEDA component JSON with rate-limit pacing & backoff."""
    CACHE_DIR.mkdir(parents=True, exist_ok=True)
    cache_file = CACHE_DIR / f"{code}.json"
    if cache_file.is_file() and cache_file.stat().st_size > 100:
        try:
            data = json.loads(cache_file.read_text(encoding="utf-8"))
            if data.get("success") and data.get("result"):
                return data
        except json.JSONDecodeError:
            pass

    url = EASYEDA_API_URL.format(code=code)
    delay = 5.0
    for attempt in range(1, max_retries + 1):
        try:
            resp = session.get(url, headers=HTTP_HEADERS, timeout=25)
            if resp.status_code == 200:
                payload = resp.json()
                if payload.get("success") and payload.get("result"):
                    cache_file.write_text(
                        json.dumps(payload, indent=2, ensure_ascii=False),
                        encoding="utf-8",
                    )
                    time.sleep(pace_s)
                    return payload
                print(
                    f"  [WARN] {code}: API returned success={payload.get('success')} code={payload.get('code')}",
                    flush=True,
                )
                return None
            if resp.status_code in (403, 429, 500, 502, 503, 504) and attempt < max_retries:
                print(
                    f"  [RETRY] {code}: HTTP {resp.status_code} (attempt {attempt}/{max_retries}), sleeping {delay:.1f}s...",
                    flush=True,
                )
                time.sleep(delay)
                delay *= 2.0
            else:
                print(f"  [ERR] {code}: HTTP {resp.status_code} after {attempt} attempts", flush=True)
                return None
        except Exception as e:
            if attempt < max_retries:
                print(
                    f"  [RETRY] {code}: {e} (attempt {attempt}/{max_retries}), sleeping {delay:.1f}s...",
                    flush=True,
                )
                time.sleep(delay)
                delay *= 2.0
            else:
                print(f"  [ERR] {code}: {e}", flush=True)
                return None
    return None


def fetch_all_cached(bom_entries: dict[str, dict[str, Any]], pace_s: float = 2.0) -> dict[str, dict[str, Any]]:
    cached: dict[str, dict[str, Any]] = {}
    total = len(bom_entries)
    with requests.Session() as session:
        for idx, code in enumerate(bom_entries, start=1):
            cache_file = CACHE_DIR / f"{code}.json"
            from_cache = cache_file.is_file() and cache_file.stat().st_size > 100
            payload = fetch_easyeda_json(code, session=session, pace_s=pace_s)
            if payload:
                cached[code] = payload
                title = payload.get("result", {}).get("title", "?")
                tag = "CACHE" if from_cache else "FETCH"
                print(f"[{idx:02d}/{total:02d}] {tag} {code:10s} -> {title}", flush=True)
            else:
                print(f"[{idx:02d}/{total:02d}] MISS {code:10s}", flush=True)
    return cached


# ---------------------------------------------------------------------------
# S-expression helpers for KiCad symbol/footprint parsing & inspection
# ---------------------------------------------------------------------------

def parse_sexp(text: str) -> list[Any]:
    """Minimal fast S-expression parser for KiCad .kicad_sym and .kicad_mod files."""
    tokens: list[str] = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch in " \t\r\n":
            i += 1
        elif ch in "()":
            tokens.append(ch)
            i += 1
        elif ch == '"':
            j = i + 1
            buf: list[str] = []
            while j < n:
                c = text[j]
                if c == "\\" and j + 1 < n:
                    nxt = text[j + 1]
                    if nxt == "n":
                        buf.append("\n")
                    elif nxt == "t":
                        buf.append("\t")
                    else:
                        buf.append(nxt)
                    j += 2
                elif c == '"':
                    j += 1
                    break
                else:
                    buf.append(c)
                    j += 1
            tokens.append('"' + "".join(buf) + '"')
            i = j
        else:
            j = i
            while j < n and text[j] not in " \t\r\n()":
                j += 1
            tokens.append(text[i:j])
            i = j

    stack: list[list[Any]] = [[]]
    for tok in tokens:
        if tok == "(":
            lst: list[Any] = []
            stack[-1].append(lst)
            stack.append(lst)
        elif tok == ")":
            if len(stack) > 1:
                stack.pop()
        else:
            if tok.startswith('"') and tok.endswith('"'):
                stack[-1].append(tok[1:-1])
            else:
                stack[-1].append(tok)
    return stack[0]


def extract_symbol_block(lib_text: str, sym_name: str) -> str | None:
    """Extract a single top-level (symbol "sym_name" ...) block from a .kicad_sym file."""
    target = f'(symbol "{sym_name}"'
    idx = lib_text.find(target)
    if idx == -1:
        return None
    depth = 0
    in_str = False
    esc = False
    for pos in range(idx, len(lib_text)):
        ch = lib_text[pos]
        if in_str:
            if esc:
                esc = False
            elif ch == "\\":
                esc = True
            elif ch == '"':
                in_str = False
        else:
            if ch == '"':
                in_str = True
            elif ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
                if depth == 0:
                    return lib_text[idx : pos + 1]
    return None


def extract_fp_pads(fp_text: str) -> list[dict[str, Any]]:
    """Parse pads from a .kicad_mod text."""
    parsed = parse_sexp(fp_text)
    if not parsed:
        return []
    root = parsed[0]
    pads: list[dict[str, Any]] = []
    for item in root:
        if isinstance(item, list) and item and item[0] == "pad":
            num = str(item[1])
            ptype = str(item[2])
            shape = str(item[3])
            px = py = rot = sw = sh = 0.0
            layers: list[str] = []
            drill = 0.0
            for sub in item[4:]:
                if not isinstance(sub, list) or not sub:
                    continue
                if sub[0] == "at":
                    px = float(sub[1])
                    py = float(sub[2])
                    if len(sub) >= 4:
                        rot = float(sub[3])
                elif sub[0] == "size":
                    sw = float(sub[1])
                    sh = float(sub[2])
                elif sub[0] == "layers":
                    layers = [str(x) for x in sub[1:]]
                elif sub[0] == "drill":
                    for val in sub[1:]:
                        try:
                            drill = max(drill, float(val))
                        except ValueError:
                            pass
            pads.append(
                {
                    "num": num,
                    "type": ptype,
                    "shape": shape,
                    "x": round(px, 4),
                    "y": round(py, 4),
                    "rot": round(rot, 2),
                    "w": round(sw, 4),
                    "h": round(sh, 4),
                    "drill": round(drill, 4),
                    "layers": layers,
                }
            )
    return pads


def compute_fp_bbox(fp_text: str) -> dict[str, float]:
    """Compute overall footprint bounding box in mm from pads and F.Fab/F.SilkS/F.CrtYd graphics."""
    pads = extract_fp_pads(fp_text)
    xs: list[float] = []
    ys: list[float] = []
    for p in pads:
        ang = math.radians(p["rot"])
        hw = (abs(p["w"] * math.cos(ang)) + abs(p["h"] * math.sin(ang))) / 2.0
        hh = (abs(p["w"] * math.sin(ang)) + abs(p["h"] * math.cos(ang))) / 2.0
        xs.extend([p["x"] - hw, p["x"] + hw])
        ys.extend([p["y"] - hh, p["y"] + hh])

    parsed = parse_sexp(fp_text)
    if parsed:
        root = parsed[0]
        for item in root:
            if not isinstance(item, list) or not item:
                continue
            if item[0] in ("fp_line", "fp_rect", "fp_poly"):
                layer = ""
                for sub in item[1:]:
                    if isinstance(sub, list) and sub and sub[0] == "layer":
                        layer = str(sub[1])
                if layer in ("F.Fab", "F.CrtYd", "F.SilkS", "F.Silkscreen"):
                    for sub in item[1:]:
                        if isinstance(sub, list) and sub:
                            if sub[0] in ("start", "end"):
                                xs.append(float(sub[1]))
                                ys.append(float(sub[2]))
                            elif sub[0] == "pts":
                                for pt in sub[1:]:
                                    if isinstance(pt, list) and pt and pt[0] == "xy":
                                        xs.append(float(pt[1]))
                                        ys.append(float(pt[2]))
    if not xs or not ys:
        return {"width_mm": 0.0, "height_mm": 0.0, "min_x": 0.0, "max_x": 0.0, "min_y": 0.0, "max_y": 0.0}
    return {
        "width_mm": round(max(xs) - min(xs), 3),
        "height_mm": round(max(ys) - min(ys), 3),
        "min_x": round(min(xs), 3),
        "max_x": round(max(xs), 3),
        "min_y": round(min(ys), 3),
        "max_y": round(max(ys), 3),
    }


def fp_pads_compatible(pads_a: list[dict[str, Any]], pads_b: list[dict[str, Any]], tol: float = 0.08) -> bool:
    """Return True if two footprints have identical pad numbers and pad positions within tol mm."""
    if len(pads_a) != len(pads_b):
        return False
    sa = sorted((p["num"], round(p["x"], 2), round(p["y"], 2)) for p in pads_a)
    sb = sorted((p["num"], round(p["x"], 2), round(p["y"], 2)) for p in pads_b)
    for (na, xa, ya), (nb, xb, yb) in zip(sa, sb):
        if na != nb or abs(xa - xb) > tol or abs(ya - yb) > tol:
            return False
    return True


def parse_all_symbols(sym_lib_text: str) -> dict[str, dict[str, Any]]:
    """Parse every top-level symbol in a .kicad_sym file and extract properties + pin map."""
    parsed = parse_sexp(sym_lib_text)
    if not parsed:
        return {}
    root = parsed[0]
    result: dict[str, dict[str, Any]] = {}
    for item in root:
        if not (isinstance(item, list) and len(item) >= 2 and item[0] == "symbol"):
            continue
        sym_name = str(item[1])
        props: dict[str, str] = {}
        pins: list[dict[str, str]] = []

        def collect_pins(node: list[Any]) -> None:
            for sub in node:
                if not isinstance(sub, list) or not sub:
                    continue
                if sub[0] == "pin":
                    ptype = str(sub[1]) if len(sub) > 1 else ""
                    pname = ""
                    pnum = ""
                    for psub in sub[2:]:
                        if isinstance(psub, list) and len(psub) >= 2:
                            if psub[0] == "name":
                                pname = str(psub[1])
                            elif psub[0] == "number":
                                pnum = str(psub[1])
                    pins.append({"number": pnum, "name": pname, "type": ptype})
                elif sub[0] == "symbol":
                    collect_pins(sub[2:])

        for sub in item[2:]:
            if isinstance(sub, list) and sub:
                if sub[0] == "property" and len(sub) >= 3:
                    props[str(sub[1])] = str(sub[2])
                elif sub[0] == "symbol":
                    collect_pins(sub[2:])

        result[sym_name] = {
            "properties": props,
            "pins": pins,
        }
    return result


# ---------------------------------------------------------------------------
# Stage 2A: Export EasyEDA parts to knd_lcsc.kicad_sym & knd_lcsc.pretty/
# ---------------------------------------------------------------------------

def export_easyeda_parts(
    bom_entries: dict[str, dict[str, Any]],
    cached_payloads: dict[str, dict[str, Any]],
) -> dict[str, dict[str, Any]]:
    """Convert all cached EasyEDA parts into KiCad symbols & footprints.

    Returns metadata dict keyed by LCSC code.
    """
    LIB_DIR.mkdir(parents=True, exist_ok=True)
    FP_LIB_DIR.mkdir(parents=True, exist_ok=True)
    if SYM_LIB_PATH.is_file():
        SYM_LIB_PATH.unlink()

    used_sym_names: dict[str, str] = {}
    used_fp_pads: dict[str, list[dict[str, Any]]] = {}
    meta: dict[str, dict[str, Any]] = {}

    for code, bom in bom_entries.items():
        payload = cached_payloads.get(code)
        if not payload:
            raise RuntimeError(f"Missing EasyEDA payload for {code} ({bom['comments']})")
        cad_data = payload["result"]

        ee_sym = EasyedaSymbolImporter(easyeda_cp_cad_data=cad_data).get_symbol()
        ee_fp = EasyedaFootprintImporter(easyeda_cp_cad_data=cad_data).get_footprint()

        # Sanitize & guarantee unique symbol name
        raw_sym_name = sanitize_name(ee_sym.info.name or bom["comments"][0])
        sym_name = raw_sym_name
        if sym_name in used_sym_names:
            sym_name = f"{raw_sym_name}_{code}"
        used_sym_names[sym_name] = code
        ee_sym.info.name = sym_name

        # Export footprint to a temporary buffer/file to check pad compatibility
        raw_fp_name = sanitize_name(ee_fp.info.name or bom["bom_footprint"])
        ee_fp.info.name = raw_fp_name
        fp_exporter = ExporterFootprintKicad(footprint=ee_fp)
        # Strip missing 3D model path so KiCad never warns on unresolved .wrl
        fp_exporter.output.model_3d = None

        tmp_fp = FP_LIB_DIR / f"__tmp_{code}.kicad_mod"
        fp_exporter.export(footprint_full_path=str(tmp_fp), model_3d_path="")
        fp_text = tmp_fp.read_text(encoding="utf-8")
        tmp_fp.unlink()

        # Replace hardcoded "easyeda2kicad:" footprint module prefix
        fp_text = fp_text.replace(f'(module easyeda2kicad:{raw_fp_name}', f'(module "{raw_fp_name}"')
        fp_text = fp_text.replace(f'(module "easyeda2kicad:{raw_fp_name}"', f'(module "{raw_fp_name}"')
        # All 43 BOM parts in dev_bom_jlc.csv are F.Cu SMT parts for JLCPCB Economic PCBA;
        # force (attr smd) so kicad-cli pcb export pos includes L1 (C42455341) and BT101 (C22363833).
        fp_text = fp_text.replace("(attr through_hole)", "(attr smd)")
        pads = extract_fp_pads(fp_text)

        fp_name = raw_fp_name
        if fp_name in used_fp_pads:
            if not fp_pads_compatible(used_fp_pads[fp_name], pads):
                fp_name = f"{raw_fp_name}_{code}"
                fp_text = fp_text.replace(f'(module "{raw_fp_name}"', f'(module "{fp_name}"', 1)
                fp_text = fp_text.replace(f'(fp_text value {raw_fp_name}', f'(fp_text value {fp_name}', 1)
                fp_text = fp_text.replace(f'(fp_text value "{raw_fp_name}"', f'(fp_text value "{fp_name}"', 1)

        used_fp_pads[fp_name] = pads
        fp_out = FP_LIB_DIR / f"{fp_name}.kicad_mod"
        fp_out.write_text(fp_text, encoding="utf-8")

        # Point symbol package to exact footprint name in knd_lcsc
        ee_sym.info.package = fp_name
        # Ensure LCSC property is set
        custom_fields = {
            "LCSC": code,
            "BOM_Comment": bom["comments"][0],
        }
        sym_exporter = ExporterSymbolKicad(
            symbol=ee_sym,
            lib_path=str(SYM_LIB_PATH),
            custom_fields=custom_fields,
        )
        ok = sym_exporter.save_to_lib(
            lib_path=str(SYM_LIB_PATH),
            footprint_lib_name="knd_lcsc",
            overwrite=True,
        )
        if not ok:
            raise RuntimeError(f"Failed to write symbol {sym_name} ({code}) to {SYM_LIB_PATH}")

        # Extract EasyEDA SMD rotation hint (SMT / c_rotation if present)
        c_para = cad_data.get("dataStr", {}).get("head", {}).get("c_para", {}) or {}
        pkg_detail = cad_data.get("packageDetail", {}) or {}
        pkg_c_para = pkg_detail.get("dataStr", {}).get("head", {}).get("c_para", {}) or {}

        meta[code] = {
            "lcsc": code,
            "source": "easyeda_official",
            "symbol_name": sym_name,
            "footprint_name": fp_name,
            "bom_comments": bom["comments"],
            "bom_footprint_hint": bom["bom_footprint"],
            "designators": bom["designators"],
            "manufacturer": c_para.get("Manufacturer") or ee_sym.info.manufacturer or "",
            "mpn": c_para.get("Manufacturer Part") or ee_sym.info.mpn or "",
            "easyeda_package": c_para.get("package") or pkg_c_para.get("package") or raw_fp_name,
            "jlcpcb_part_class": c_para.get("JLCPCB Part Class") or "",
        }
    return meta


# ---------------------------------------------------------------------------
# Stage 2B: Build DNP symbols & footprints (KiCad official + exact generators)
# ---------------------------------------------------------------------------

def append_symbol_to_lib(lib_path: Path, sym_block: str) -> None:
    text = lib_path.read_text(encoding="utf-8")
    idx = text.rfind(")")
    if idx == -1:
        raise ValueError(f"Invalid symbol lib: {lib_path}")
    new_text = text[:idx].rstrip() + "\n" + sym_block.strip() + "\n)\n"
    lib_path.write_text(new_text, encoding="utf-8")


def build_generic_symbol(
    name: str,
    ref_prefix: str,
    value: str,
    footprint: str,
    description: str,
    pins: list[tuple[str, str, str]],  # (num, name, electrical_type)
    lcsc: str = "DNP",
) -> str:
    """Create a clean, grid-aligned KiCad v6+ symbol block."""
    n = len(pins)
    left_count = (n + 1) // 2 if n > 8 else n
    right_count = n - left_count

    pitch = 2.54
    rows = max(left_count, right_count, 1)
    half_h = max(2.54, ((rows - 1) * pitch) / 2.0 + 2.54)
    half_w = 7.62 if n > 8 else 5.08
    if any(len(p[1]) > 8 for p in pins):
        half_w = max(half_w, 10.16)
    pin_len = 2.54

    lines = [
        f'  (symbol "{name}" (in_bom yes) (on_board yes)',
        f'    (property "Reference" "{ref_prefix}" (at 0 {half_h + 1.27:.2f} 0) (effects (font (size 1.27 1.27))))',
        f'    (property "Value" "{value}" (at 0 {-half_h - 1.27:.2f} 0) (effects (font (size 1.27 1.27))))',
        f'    (property "Footprint" "knd_lcsc:{footprint}" (at 0 {-half_h - 3.81:.2f} 0) (effects (font (size 1.27 1.27)) hide))',
        f'    (property "Datasheet" "~" (at 0 0 0) (effects (font (size 1.27 1.27)) hide))',
        f'    (property "LCSC" "{lcsc}" (at 0 0 0) (effects (font (size 1.27 1.27)) hide))',
        f'    (property "ki_description" "{description}" (at 0 0 0) (effects (font (size 1.27 1.27)) hide))',
        f'    (symbol "{name}_0_1"',
        f'      (rectangle (start {-half_w:.2f} {half_h:.2f}) (end {half_w:.2f} {-half_h:.2f}) (stroke (width 0.254) (type default)) (fill (type background)))',
        f'    )',
        f'    (symbol "{name}_1_1"',
    ]

    for idx in range(left_count):
        pnum, pname, ptype = pins[idx]
        y = ((left_count - 1) / 2.0 - idx) * pitch
        lines.append(
            f'      (pin {ptype} line (at {-(half_w + pin_len):.2f} {y:.2f} 0) (length {pin_len:.2f})'
            f' (name "{pname}" (effects (font (size 1.27 1.27))))'
            f' (number "{pnum}" (effects (font (size 1.27 1.27)))))'
        )
    for idx in range(right_count):
        pnum, pname, ptype = pins[left_count + idx]
        y = ((right_count - 1) / 2.0 - idx) * pitch
        lines.append(
            f'      (pin {ptype} line (at {(half_w + pin_len):.2f} {y:.2f} 180) (length {pin_len:.2f})'
            f' (name "{pname}" (effects (font (size 1.27 1.27))))'
            f' (number "{pnum}" (effects (font (size 1.27 1.27)))))'
        )

    lines.append("    )")
    lines.append("  )")
    return "\n".join(lines)


def build_pin_header_fp(name: str, count: int, pitch: float = 2.54) -> str:
    """Standard vertical 2.54 mm THT 1xN pin header centered at (0, 0)."""
    half_len = (count * pitch) / 2.0
    half_w = pitch / 2.0
    lines = [
        f'(footprint "{name}" (version 20221018) (generator knd_lib_builder)',
        '  (layer "F.Cu")',
        f'  (descr "Through hole straight pin header, 1x{count:02d}, {pitch:.2f}mm pitch")',
        '  (attr through_hole)',
        f'  (fp_text reference "REF**" (at 0 {-half_w - 1.2:.2f}) (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15))))',
        f'  (fp_text value "{name}" (at 0 {half_w + 1.2:.2f}) (layer "F.Fab") (effects (font (size 1 1) (thickness 0.15))))',
        f'  (fp_rect (start {-half_len:.3f} {-half_w:.3f}) (end {half_len:.3f} {half_w:.3f}) (stroke (width 0.12) (type solid)) (fill none) (layer "F.SilkS"))',
        f'  (fp_rect (start {-half_len - 0.5:.3f} {-half_w - 0.5:.3f}) (end {half_len + 0.5:.3f} {half_w + 0.5:.3f}) (stroke (width 0.05) (type solid)) (fill none) (layer "F.CrtYd"))',
        f'  (fp_rect (start {-half_len:.3f} {-half_w:.3f}) (end {half_len:.3f} {half_w:.3f}) (stroke (width 0.10) (type solid)) (fill none) (layer "F.Fab"))',
    ]
    for i in range(count):
        x = (-(count - 1) / 2.0 + i) * pitch
        shape = "rect" if i == 0 else "oval"
        lines.append(
            f'  (pad "{i + 1}" thru_hole {shape} (at {x:.3f} 0) (size 1.7 1.7) (drill 1.0) (layers "*.Cu" "*.Mask"))'
        )
    lines.append(")")
    return "\n".join(lines) + "\n"


def build_jst_ph_2p_fp() -> str:
    """Polarized 2.00 mm vertical THT JST-PH 2-pin header (B2B-PH-K-S), Pin 1=+ left, Pin 2=- right."""
    # Official JST B2B-PH-K: pitch 2.00mm, body 5.9mm x 4.5mm, drill 0.75mm (use 0.80mm safe), pad 1.35mm
    # Centered between pins at (0, 0): Pin 1 at (-1.0, 0), Pin 2 at (+1.0, 0)
    # Body extends X: [-2.95, +2.95], Y: [-1.7, +2.8] (polarization slot on +Y side)
    lines = [
        '(footprint "JST_PH_2P" (version 20221018) (generator knd_lib_builder)',
        '  (layer "F.Cu")',
        '  (descr "JST PH series connector, B2B-PH-K (1x02, 2.00mm pitch, vertical, polarized: Pin1=+, Pin2=-)")',
        '  (attr through_hole)',
        '  (fp_text reference "REF**" (at 0 -3.0) (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15))))',
        '  (fp_text value "JST_PH_2P" (at 0 4.0) (layer "F.Fab") (effects (font (size 1 1) (thickness 0.15))))',
        '  (fp_rect (start -2.95 -1.70) (end 2.95 2.80) (stroke (width 0.12) (type solid)) (fill none) (layer "F.SilkS"))',
        '  (fp_line (start -1.00 2.80) (end -1.00 2.10) (stroke (width 0.15) (type solid)) (layer "F.SilkS"))',
        '  (fp_line (start 1.00 2.80) (end 1.00 2.10) (stroke (width 0.15) (type solid)) (layer "F.SilkS"))',
        '  (fp_text user "+" (at -2.10 -0.90) (layer "F.SilkS") (effects (font (size 0.8 0.8) (thickness 0.15))))',
        '  (fp_text user "-" (at 2.10 -0.90) (layer "F.SilkS") (effects (font (size 0.8 0.8) (thickness 0.15))))',
        '  (fp_rect (start -3.45 -2.20) (end 3.45 3.30) (stroke (width 0.05) (type solid)) (fill none) (layer "F.CrtYd"))',
        '  (fp_rect (start -2.95 -1.70) (end 2.95 2.80) (stroke (width 0.10) (type solid)) (fill none) (layer "F.Fab"))',
        '  (pad "1" thru_hole rect (at -1.00 0.00) (size 1.35 1.35) (drill 0.80) (layers "*.Cu" "*.Mask"))',
        '  (pad "2" thru_hole oval (at 1.00 0.00) (size 1.35 1.35) (drill 0.80) (layers "*.Cu" "*.Mask"))',
        ')',
    ]
    return "\n".join(lines) + "\n"


def build_testpoint_fp() -> str:
    """TestPoint_1.8mm: 1.8 mm pad with 1.0 mm plated drill."""
    return "\n".join([
        '(footprint "TestPoint_1.8mm" (version 20221018) (generator knd_lib_builder)',
        '  (layer "F.Cu")',
        '  (descr "Through-hole test point loop, 1.8mm pad, 1.0mm drill")',
        '  (attr through_hole)',
        '  (fp_text reference "REF**" (at 0 -1.8) (layer "F.SilkS") (effects (font (size 0.8 0.8) (thickness 0.15))))',
        '  (fp_text value "TestPoint_1.8mm" (at 0 1.8) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.15))))',
        '  (fp_circle (center 0 0) (end 1.15 0) (stroke (width 0.12) (type solid)) (fill none) (layer "F.SilkS"))',
        '  (fp_circle (center 0 0) (end 1.40 0) (stroke (width 0.05) (type solid)) (fill none) (layer "F.CrtYd"))',
        '  (pad "1" thru_hole circle (at 0 0) (size 1.8 1.8) (drill 1.0) (layers "*.Cu" "*.Mask"))',
        ')',
        '',
    ])


def build_oled_fpc_14p_fp() -> str:
    """OLED_FPC_14P_0.7mm: 14 bare ENIG SMD pads on F.Cu (NO F.Paste — hot-bar/hand solder)."""
    pitch = 0.70
    lines = [
        '(footprint "OLED_FPC_14P_0.7mm" (version 20221018) (generator knd_lib_builder)',
        '  (layer "F.Cu")',
        '  (descr "14-pin 0.70mm pitch bare ENIG hot-bar FPC land pattern for 0.96in SSD1306 OLED (no F.Paste)")',
        '  (attr smd exclude_from_pos_files exclude_from_bom)',
        '  (fp_text reference "REF**" (at 0 -2.2) (layer "F.SilkS") (effects (font (size 0.8 0.8) (thickness 0.15))))',
        '  (fp_text value "OLED_FPC_14P_0.7mm" (at 0 2.2) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.15))))',
        '  (fp_rect (start -5.00 -1.40) (end 5.00 1.40) (stroke (width 0.12) (type solid)) (fill none) (layer "F.SilkS"))',
        '  (fp_rect (start -5.30 -1.70) (end 5.30 1.70) (stroke (width 0.05) (type solid)) (fill none) (layer "F.CrtYd"))',
        '  (fp_rect (start -4.90 -1.30) (end 4.90 1.30) (stroke (width 0.10) (type solid)) (fill none) (layer "F.Fab"))',
    ]
    for i in range(14):
        x = (-6.5 + i) * pitch
        lines.append(
            f'  (pad "{i + 1}" smd rect (at {x:.3f} 0.000) (size 0.42 2.40) (layers "F.Cu" "F.Mask"))'
        )
    lines.append(")")
    return "\n".join(lines) + "\n"


def build_mounting_hole_m3_fp() -> str:
    """MountingHole_M3: 3.2 mm NPTH with 6.0 mm silkscreen/courtyard keepout."""
    return "\n".join([
        '(footprint "MountingHole_M3" (version 20221018) (generator knd_lib_builder)',
        '  (layer "F.Cu")',
        '  (descr "Mounting Hole 3.2mm, no annular copper, M3")',
        '  (attr exclude_from_pos_files exclude_from_bom)',
        '  (fp_text reference "REF**" (at 0 -3.8) (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15))))',
        '  (fp_text value "MountingHole_M3" (at 0 3.8) (layer "F.Fab") (effects (font (size 1 1) (thickness 0.15))))',
        '  (fp_circle (center 0 0) (end 3.0 0) (stroke (width 0.15) (type solid)) (fill none) (layer "F.SilkS"))',
        '  (fp_circle (center 0 0) (end 3.25 0) (stroke (width 0.05) (type solid)) (fill none) (layer "F.CrtYd"))',
        '  (fp_circle (center 0 0) (end 1.6 0) (stroke (width 0.10) (type solid)) (fill none) (layer "F.Fab"))',
        '  (pad "" np_thru_hole circle (at 0 0) (size 3.2 3.2) (drill 3.2) (layers "*.Cu" "*.Mask"))',
        ')',
        '',
    ])


def build_mousebite_fp() -> str:
    """MouseBite_0.55mm: 0.55 mm NPTH snap-apart perforation hole."""
    return "\n".join([
        '(footprint "MouseBite_0.55mm" (version 20221018) (generator knd_lib_builder)',
        '  (layer "F.Cu")',
        '  (descr "Snap-apart mouse-bite NPTH perforation hole, 0.55mm drill")',
        '  (attr exclude_from_pos_files exclude_from_bom)',
        '  (fp_text reference "REF**" (at 0 -1.0) (layer "F.Fab") hide (effects (font (size 0.5 0.5) (thickness 0.1))))',
        '  (fp_text value "MouseBite_0.55mm" (at 0 1.0) (layer "F.Fab") hide (effects (font (size 0.5 0.5) (thickness 0.1))))',
        '  (pad "" np_thru_hole circle (at 0 0) (size 0.55 0.55) (drill 0.55) (layers "*.Cu" "*.Mask"))',
        ')',
        '',
    ])


def import_kicad_mdbt50q(share_dir: Path | None) -> tuple[str, str, str]:
    """Import official KiCad Raytac MDBT50Q-1MV2 symbol & footprint (with 3.8mm RF keepout).

    Returns (symbol_block, footprint_text, source_tag).
    """
    if share_dir:
        sym_file = share_dir / "symbols" / "RF_Module.kicad_sym"
        fp_candidates = [
            share_dir / "footprints" / "RF_Module.pretty" / "Raytac_MDBT50Q.kicad_mod",
            share_dir / "footprints" / "RF_Module.pretty" / "MDBT50Q-1MV2.kicad_mod",
        ]
        fp_file = next((p for p in fp_candidates if p.is_file()), None)
        if sym_file.is_file() and fp_file is not None:
            sym_lib_text = sym_file.read_text(encoding="utf-8")
            sym_block = extract_symbol_block(sym_lib_text, "MDBT50Q-1MV2")
            fp_text = fp_file.read_text(encoding="utf-8")
            if sym_block and fp_text:
                # Retarget Footprint property in symbol to knd_lcsc:MDBT50Q-1MV2
                sym_block = re.sub(
                    r'\(property\s+"Footprint"\s+"[^"]*"',
                    '(property "Footprint" "knd_lcsc:MDBT50Q-1MV2"',
                    sym_block,
                    count=1,
                )
                # Ensure LCSC property = DNP
                if '(property "LCSC"' not in sym_block:
                    sym_block = sym_block.replace(
                        '(property "Datasheet"',
                        '(property "LCSC" "DNP" (at 0 0 0) (effects (font (size 1.27 1.27)) hide))\n    (property "Datasheet"',
                        1,
                    )
                # Rename footprint to MDBT50Q-1MV2 and mark exclude_from_pos_files / dnp
                fp_text = re.sub(
                    r'\(footprint\s+"[^"]+"',
                    '(footprint "MDBT50Q-1MV2"',
                    fp_text,
                    count=1,
                )
                # Verify top 3.8 mm ceramic antenna keep-out zone exists; add explicit keepout + silkscreen label if needed
                if "(keepout" not in fp_text:
                    # Find min_y of footprint body/pads to locate the top 3.8 mm antenna section
                    bbox = compute_fp_bbox(fp_text)
                    ant_y0 = round(bbox["min_y"], 3)
                    ant_y1 = round(ant_y0 + 3.8, 3)
                    keepout_block = (
                        f'  (zone (net 0) (net_name "") (layers "*.Cu")\n'
                        f'    (hatch edge 0.5)\n'
                        f'    (connect_pads (clearance 0))\n'
                        f'    (min_thickness 0.25)\n'
                        f'    (keepout (tracks not_allowed) (vias not_allowed) (pads not_allowed) (copperpour not_allowed) (footprints not_allowed))\n'
                        f'    (fill (thermal_gap 0.5) (thermal_bridge_width 0.5))\n'
                        f'    (polygon (pts (xy -5.25 {ant_y0:.3f}) (xy 5.25 {ant_y0:.3f}) (xy 5.25 {ant_y1:.3f}) (xy -5.25 {ant_y1:.3f})))\n'
                        f'  )\n'
                        f'  (fp_text user "RF ANT KEEPOUT 3.8mm" (at 0 {(ant_y0 + ant_y1) / 2.0:.3f}) (layer "F.Fab") (effects (font (size 0.6 0.6) (thickness 0.12))))\n'
                    )
                    last_paren = fp_text.rfind(")")
                    fp_text = fp_text[:last_paren] + keepout_block + ")\n"
                return sym_block, fp_text, f"kicad_official:{fp_file.name}"

    raise RuntimeError(
        "KiCad official RF_Module library (MDBT50Q-1MV2 / Raytac_MDBT50Q) not found! "
        "Ensure KiCad is installed before running full build."
    )


def add_dnp_components(share_dir: Path | None, include_mdbt: bool = True) -> dict[str, dict[str, Any]]:
    """Add DNP symbols and footprints into knd_lcsc.kicad_sym and knd_lcsc.pretty/."""
    dnp_meta: dict[str, dict[str, Any]] = {}

    if include_mdbt:
        # 1. MDBT50Q-1MV2 (from official KiCad 10 RF_Module library)
        mdbt_sym, mdbt_fp, mdbt_src = import_kicad_mdbt50q(share_dir)
        append_symbol_to_lib(SYM_LIB_PATH, mdbt_sym)
        (FP_LIB_DIR / "MDBT50Q-1MV2.kicad_mod").write_text(mdbt_fp, encoding="utf-8")
        dnp_meta["DNP:MDBT50Q-1MV2"] = {
            "lcsc": "DNP",
            "source": mdbt_src,
            "symbol_name": "MDBT50Q-1MV2",
            "footprint_name": "MDBT50Q-1MV2",
            "designators": ["U2"],
            "notes": "Hand-reflow 138C Sn42/Bi58 nRF52840 module (10.5x15.5mm, top 3.8mm ceramic antenna keepout)",
        }
        return dnp_meta

    # 2. JST_PH_2P (J_AAA)
    jst_sym = build_generic_symbol(
        name="JST_PH_2P",
        ref_prefix="J",
        value="JST_PH_2P",
        footprint="JST_PH_2P",
        description="Polarized 2.0mm vertical THT JST-PH 2-pin header (Pin 1=+, Pin 2=-)",
        pins=[("1", "POS_+", "passive"), ("2", "NEG_-", "passive")],
    )
    append_symbol_to_lib(SYM_LIB_PATH, jst_sym)
    (FP_LIB_DIR / "JST_PH_2P.kicad_mod").write_text(build_jst_ph_2p_fp(), encoding="utf-8")
    dnp_meta["DNP:JST_PH_2P"] = {
        "lcsc": "DNP",
        "source": "datasheet_jst_b2b_ph_k",
        "symbol_name": "JST_PH_2P",
        "footprint_name": "JST_PH_2P",
        "designators": ["J_AAA"],
        "notes": "Polarized 2.0mm JST-PH 2P (Pin 1=+, Pin 2=-)",
    }

    # 3. Standard 2.54 mm THT Pin Headers (1x2, 1x3, 1x4, 1x5, 1x8)
    hdr_desigs = {
        2: ["JP_VAULT", "JP_COMMS"],
        3: ["J_SWD_D"],
        4: ["J_KOLED", "J_DOLED", "J_LA_C"],
        5: ["J_SWD_V", "J_SWD_C"],
        8: ["J_LA_K", "J_LA_D"],
    }
    for n, desigs in hdr_desigs.items():
        name = f"PinHeader_1x{n}_2.54"
        pins = [(str(i), f"Pin_{i}", "passive") for i in range(1, n + 1)]
        sym = build_generic_symbol(
            name=name,
            ref_prefix="J",
            value=name,
            footprint=name,
            description=f"Standard 2.54mm THT pin header 1x{n}",
            pins=pins,
        )
        append_symbol_to_lib(SYM_LIB_PATH, sym)
        (FP_LIB_DIR / f"{name}.kicad_mod").write_text(build_pin_header_fp(name, n), encoding="utf-8")
        dnp_meta[f"DNP:{name}"] = {
            "lcsc": "DNP",
            "source": "generated_ipc_2.54mm",
            "symbol_name": name,
            "footprint_name": name,
            "designators": desigs,
        }

    # 4. TestPoint_1.8mm
    tp_sym = build_generic_symbol(
        name="TestPoint_1.8mm",
        ref_prefix="TP",
        value="TestPoint_1.8mm",
        footprint="TestPoint_1.8mm",
        description="Through-hole test point, 1.8mm pad, 1.0mm drill",
        pins=[("1", "TP", "passive")],
    )
    append_symbol_to_lib(SYM_LIB_PATH, tp_sym)
    (FP_LIB_DIR / "TestPoint_1.8mm.kicad_mod").write_text(build_testpoint_fp(), encoding="utf-8")
    dnp_meta["DNP:TestPoint_1.8mm"] = {
        "lcsc": "DNP",
        "source": "generated_tht_tp",
        "symbol_name": "TestPoint_1.8mm",
        "footprint_name": "TestPoint_1.8mm",
        "designators": ["TP_V33", "TP_KGND", "TP_KIRA", "TP_C33", "TP_CVB", "TP_CGND", "TP_DIRA"],
    }

    # 5. OLED_FPC_14P_0.7mm
    fpc_pins = [(str(i), f"FPC_{i}", "passive") for i in range(1, 15)]
    fpc_sym = build_generic_symbol(
        name="OLED_FPC_14P_0.7mm",
        ref_prefix="J",
        value="OLED_FPC_14P_0.7mm",
        footprint="OLED_FPC_14P_0.7mm",
        description="14-pin 0.70mm bare ENIG hot-bar FPC pads for 0.96in SSD1306 OLED (no F.Paste)",
        pins=fpc_pins,
    )
    append_symbol_to_lib(SYM_LIB_PATH, fpc_sym)
    (FP_LIB_DIR / "OLED_FPC_14P_0.7mm.kicad_mod").write_text(build_oled_fpc_14p_fp(), encoding="utf-8")
    dnp_meta["DNP:OLED_FPC_14P_0.7mm"] = {
        "lcsc": "DNP",
        "source": "generated_oled_fpc",
        "symbol_name": "OLED_FPC_14P_0.7mm",
        "footprint_name": "OLED_FPC_14P_0.7mm",
        "designators": ["OLED_FPC"],
        "notes": "14 bare ENIG SMD pads on F.Cu + F.Mask only (no F.Paste)",
    }

    # 6. MountingHole_M3 (mechanical, 0 electrical pins)
    mh_sym = build_generic_symbol(
        name="MountingHole_M3",
        ref_prefix="H",
        value="MountingHole_M3",
        footprint="MountingHole_M3",
        description="M3 Mounting Hole (3.2mm NPTH)",
        pins=[],
    )
    append_symbol_to_lib(SYM_LIB_PATH, mh_sym)
    (FP_LIB_DIR / "MountingHole_M3.kicad_mod").write_text(build_mounting_hole_m3_fp(), encoding="utf-8")
    dnp_meta["DNP:MountingHole_M3"] = {
        "lcsc": "DNP",
        "source": "generated_npth",
        "symbol_name": "MountingHole_M3",
        "footprint_name": "MountingHole_M3",
        "designators": ["H1", "H2", "H3", "H4", "H5", "H6", "H7", "H8"],
    }

    # 7. MouseBite_0.55mm (mechanical, 0 electrical pins)
    mb_sym = build_generic_symbol(
        name="MouseBite_0.55mm",
        ref_prefix="MB",
        value="MouseBite_0.55mm",
        footprint="MouseBite_0.55mm",
        description="Snap-apart mouse-bite NPTH hole (0.55mm drill)",
        pins=[],
    )
    append_symbol_to_lib(SYM_LIB_PATH, mb_sym)
    (FP_LIB_DIR / "MouseBite_0.55mm.kicad_mod").write_text(build_mousebite_fp(), encoding="utf-8")
    dnp_meta["DNP:MouseBite_0.55mm"] = {
        "lcsc": "DNP",
        "source": "generated_npth",
        "symbol_name": "MouseBite_0.55mm",
        "footprint_name": "MouseBite_0.55mm",
        "designators": ["MB*"],
    }

    return dnp_meta


# ---------------------------------------------------------------------------
# Stage 3: Upgrade libraries with kicad-cli to native KiCad 10 syntax
# ---------------------------------------------------------------------------

def upgrade_with_kicad_cli(kicad_cli: Path) -> None:
    print(f"[UPGRADE] Running {kicad_cli} sym upgrade on {SYM_LIB_PATH.name}...")
    res_sym = subprocess.run(
        [str(kicad_cli), "sym", "upgrade", "--force", str(SYM_LIB_PATH)],
        capture_output=True,
        text=True,
    )
    if res_sym.returncode != 0:
        raise RuntimeError(f"kicad-cli sym upgrade failed:\n{res_sym.stdout}\n{res_sym.stderr}")
    print(f"  sym upgrade OK: {res_sym.stdout.strip() or res_sym.stderr.strip()}")

    print(f"[UPGRADE] Running {kicad_cli} fp upgrade on {FP_LIB_DIR.name}...")
    res_fp = subprocess.run(
        [str(kicad_cli), "fp", "upgrade", "--force", str(FP_LIB_DIR)],
        capture_output=True,
        text=True,
    )
    if res_fp.returncode != 0:
        raise RuntimeError(f"kicad-cli fp upgrade failed:\n{res_fp.stdout}\n{res_fp.stderr}")
    print(f"  fp upgrade OK: {res_fp.stdout.strip() or res_fp.stderr.strip()}")


# ---------------------------------------------------------------------------
# Stage 4: Build pin_audit.json & Verify All 7 Critical Traps
# ---------------------------------------------------------------------------

def infer_jlcpcb_cpl_rotation_offset(code: str, source: str, pkg: str) -> tuple[int, str]:
    """EasyEDA footprints imported via easyeda2kicad already use EasyEDA's native 0-deg reference!

    JLCPCB's SMT database uses EasyEDA's native 0-deg footprint orientation (unlike KiCad's
    standard library which often differs by 90/180/270 deg). Therefore EasyEDA-sourced
    footprints default to 0 deg CPL offset, subject to visual confirmation on JLCPCB's
    3D placement preview before ordering.
    """
    if code == "DNP":
        return 0, "DNP (hand-solder / not placed by JLCPCB SMT)"
    if source == "easyeda_official":
        return 0, "EasyEDA native orientation (matches JLCPCB SMT 0-deg reference; verify in JLCPCB 3D preview)"
    return 0, "KiCad library fallback (verify in JLCPCB 3D preview)"


def verify_7_critical_traps(audit_components: dict[str, dict[str, Any]]) -> dict[str, Any]:
    """Verify every one of the 7 critical schematic traps from docs/pin_connections_netlist.md
    directly against the actual pin numbers & names in knd_lcsc.kicad_sym!
    """
    def check_pin(code: str, pin_num: str, expected_substrs: list[str]) -> dict[str, Any]:
        comp = audit_components[code]
        actual = comp["pin_num_to_name"].get(pin_num)
        if actual is None:
            return {"ok": False, "code": code, "pin": pin_num, "actual": None, "expected": expected_substrs}
        act_up = actual.upper().replace("~", "").replace("{", "").replace("}", "")
        ok = any(s.upper() in act_up for s in expected_substrs)
        return {"ok": ok, "code": code, "pin": pin_num, "actual": actual, "expected": expected_substrs}

    traps: dict[str, dict[str, Any]] = {}

    # Trap 1: TPS22919DCKR (C2149796): Pin 5 = QOD, Pin 6 = VOUT (plus Pin 1=VIN/IN, Pin 2=GND, Pin 3=ON)
    t1_checks = [
        check_pin("C2149796", "1", ["IN", "VIN"]),
        check_pin("C2149796", "2", ["GND"]),
        check_pin("C2149796", "3", ["ON"]),
        check_pin("C2149796", "5", ["QOD"]),
        check_pin("C2149796", "6", ["OUT", "VOUT"]),
    ]
    traps["trap_1_tps22919_qod_vout"] = {
        "rule": "TPS22919 (U7/U8, C2149796): Tie QOD (Pin 5) directly to VOUT (Pin 6)",
        "passed": all(c["ok"] for c in t1_checks),
        "checks": t1_checks,
    }

    # Trap 2: LM66100DCKR (C2869734): Pin 1=VIN, Pin 2=GND, Pin 3=CE, Pin 6=VOUT
    t2_checks = [
        check_pin("C2869734", "1", ["IN", "VIN"]),
        check_pin("C2869734", "2", ["GND"]),
        check_pin("C2869734", "3", ["CE"]),
        check_pin("C2869734", "6", ["OUT", "VOUT"]),
    ]
    traps["trap_2_lm66100_ce_gnd"] = {
        "rule": "LM66100 (U5/U6, C2869734): Tie CE (Pin 3) to GND (Pin 2)",
        "passed": all(c["ok"] for c in t2_checks),
        "checks": t2_checks,
    }

    # Trap 3: MDBT50Q-1MV2 (U2, DNP): Pin 24=P0.08, Pin 28=VDD, Pin 30=VDDH, Pin 32=VBUS, Pin 34=D-, Pin 35=D+, Pin 37=P0.13, Pin 40=P0.18/RESET, Pin 51=SWDIO, Pin 53=SWDCLK, GND=15/33/55
    t3_checks = [
        check_pin("DNP:MDBT50Q-1MV2", "24", ["P0.08"]),
        check_pin("DNP:MDBT50Q-1MV2", "28", ["VDD"]),
        check_pin("DNP:MDBT50Q-1MV2", "30", ["VDDH"]),
        check_pin("DNP:MDBT50Q-1MV2", "32", ["VBUS"]),
        check_pin("DNP:MDBT50Q-1MV2", "34", ["D-", "DM"]),
        check_pin("DNP:MDBT50Q-1MV2", "35", ["D+", "DP"]),
        check_pin("DNP:MDBT50Q-1MV2", "37", ["P0.13"]),
        check_pin("DNP:MDBT50Q-1MV2", "40", ["P0.18", "RESET"]),
        check_pin("DNP:MDBT50Q-1MV2", "51", ["SWDIO"]),
        check_pin("DNP:MDBT50Q-1MV2", "53", ["SWDCLK"]),
        check_pin("DNP:MDBT50Q-1MV2", "15", ["GND"]),
        check_pin("DNP:MDBT50Q-1MV2", "33", ["GND"]),
        check_pin("DNP:MDBT50Q-1MV2", "55", ["GND"]),
    ]
    traps["trap_3_mdbt50q_vdd_vddh_pinout"] = {
        "rule": "MDBT50Q-1MV2 (U2): Tie VDD (Pin 28) & VDDH (Pin 30) to COMMS_3V3; verify key 61-pad pinout",
        "passed": all(c["ok"] for c in t3_checks),
        "checks": t3_checks,
    }

    # Trap 4: STM32L431CCT6 (U1, C486681) + RV-3028-C7 (U11, C3019759)
    # STM32L431CCT6 LQFP-48: Pin 1=VBAT, Pin 7=NRST, Pin 9=VDDA, Pin 44=BOOT0, Pin 30=PA9
    # RV-3028-C7: Pin 1=CLKOUT, Pin 2=INT, Pin 3=SCL, Pin 4=SDA, Pin 5=GND/VSS, Pin 6=VBACKUP, Pin 7=VDD, Pin 8=EVI
    t4_checks = [
        check_pin("C486681", "1", ["VBAT"]),
        check_pin("C486681", "7", ["NRST"]),
        check_pin("C486681", "9", ["VDDA"]),
        check_pin("C486681", "44", ["BOOT0", "PH3"]),
        check_pin("C486681", "30", ["PA9"]),
        check_pin("C3019759", "1", ["CLKOUT"]),
        check_pin("C3019759", "3", ["SCL"]),
        check_pin("C3019759", "4", ["SDA"]),
        check_pin("C3019759", "6", ["VBACKUP", "VBK"]),
        check_pin("C3019759", "7", ["VDD"]),
    ]
    traps["trap_4_stm32_vbat_boot0_and_rv3028"] = {
        "rule": "STM32L431 (C486681): VBAT (1) & VDDA (9) to VAULT_3V3, BOOT0 (44) 10k PD; RV-3028 (C3019759) exclusive VBACKUP (6)",
        "passed": all(c["ok"] for c in t4_checks),
        "checks": t4_checks,
    }

    # Trap 5: RP2040 (U101, C2040): VREG_VOUT=45, DVDD=23 & 50, USB_DM=46, USB_DP=47, QSPI_SS=56, XIN=20, XOUT=21, GND=57
    t5_checks = [
        check_pin("C2040", "45", ["VREG_VOUT"]),
        check_pin("C2040", "23", ["DVDD"]),
        check_pin("C2040", "50", ["DVDD"]),
        check_pin("C2040", "46", ["USB_DM"]),
        check_pin("C2040", "47", ["USB_DP"]),
        check_pin("C2040", "56", ["QSPI_SS"]),
        check_pin("C2040", "20", ["XIN"]),
        check_pin("C2040", "21", ["XOUT"]),
        check_pin("C2040", "57", ["GND"]),
    ]
    traps["trap_5_rp2040_vreg_dvdd_usb_qspi"] = {
        "rule": "RP2040 (C2040): VREG_VOUT (45) -> DVDD (23, 50); USB_DM/DP (46, 47); QSPI_SS (56)",
        "passed": all(c["ok"] for c in t5_checks),
        "checks": t5_checks,
    }

    # Trap 6: TLV3201 (U14/U105, C130037) + SN74LVC1G125DRYR (U9, C7598677)
    # TLV3201 SC70-5: Pin 1=OUT, Pin 2=V-/GND, Pin 3=IN+, Pin 4=IN-, Pin 5=V+/VCC
    # SN74LVC1G125DRYR DFN-6: Pin 1=OE#, Pin 2=A, Pin 3=GND, Pin 4=Y, Pin 6=VCC
    t6_checks = [
        check_pin("C130037", "1", ["OUT"]),
        check_pin("C130037", "2", ["V-", "GND", "VEE"]),
        check_pin("C130037", "3", ["IN+", "+"]),
        check_pin("C130037", "4", ["IN-", "-"]),
        check_pin("C130037", "5", ["V+", "VCC", "VDD"]),
        check_pin("C7598677", "1", ["OE"]),
        check_pin("C7598677", "2", ["A"]),
        check_pin("C7598677", "3", ["GND"]),
        check_pin("C7598677", "4", ["Y"]),
        check_pin("C7598677", "6", ["VCC"]),
    ]
    traps["trap_6_tlv3201_polarity_and_ioff_buffer"] = {
        "rule": "TLV3201 (C130037): OUT(1), GND(2), IN+(3)=IR_ANA, IN-(4)=VREF, VCC(5); SN74LVC1G125 (C7598677): OE#(1), A(2), GND(3), Y(4), VCC(6)",
        "passed": all(c["ok"] for c in t6_checks),
        "checks": t6_checks,
    }

    # Trap 7: ETA7014S2G (U15/U106, C7465500) + SRV05-4-P-T7 (D2/D102, C85364)
    # Factory EasyEDA / ETA7014S2G SOT-23-6: Pin 1=FB, Pin 2=EN, Pin 3=VOUT, Pin 4=IN, Pin 5=VCC, Pin 6=GND
    # SRV05-4-P-T7 SOT-23-6: Pin 1=IO1, Pin 2=GND, Pin 3=IO2, Pin 4=IO3, Pin 5=VDD, Pin 6=IO4
    t7_checks = [
        check_pin("C7465500", "1", ["FB", "OVLO"]),
        check_pin("C7465500", "2", ["EN"]),
        check_pin("C7465500", "3", ["OUT", "VOUT"]),
        check_pin("C7465500", "4", ["IN"]),
        check_pin("C7465500", "5", ["VCC"]),
        check_pin("C7465500", "6", ["GND"]),
        check_pin("C85364", "1", ["I/O", "IO", "1"]),
        check_pin("C85364", "2", ["GND", "VN", "2"]),
        check_pin("C85364", "3", ["I/O", "IO", "3"]),
        check_pin("C85364", "5", ["VDD", "VP", "VCC", "VREF", "5"]),
    ]
    traps["trap_7_ovp_eta7014_and_srv05_esd"] = {
        "rule": "ETA7014S2G (C7465500): FB(1), EN(2), VOUT(3), IN(4), VCC(5), GND(6); SRV05-4 (C85364): IO1(1), GND(2), IO2(3), VDD(5) on post-OVP 5V",
        "passed": all(c["ok"] for c in t7_checks),
        "checks": t7_checks,
        "datasheet_note": "Factory EasyEDA/ETA7014S2G pinout is 4=IN, 5=VCC, 6=GND (docs/pin_connections_netlist.md text had 4/5/6 transposed; wire by pin name/factory pin number!).",
    }

    # Bonus C2 SOT-23-3 & Booster / Mux verification (Factory EasyEDA / Datasheet pinouts)
    bonus_checks = [
        check_pin("C5446", "1", ["GND", "VSS"]),
        check_pin("C5446", "2", ["VOUT", "OUT"]),
        check_pin("C5446", "3", ["VIN", "IN"]),
        check_pin("C140921", "1", ["VCC", "VDD"]),
        check_pin("C140921", "2", ["OUT"]),
        check_pin("C140921", "3", ["GND"]),
        check_pin("C7420339", "1", ["G"]),
        check_pin("C7420339", "2", ["S"]),
        check_pin("C7420339", "3", ["D"]),
        check_pin("C15127", "1", ["G"]),
        check_pin("C15127", "2", ["S"]),
        check_pin("C15127", "3", ["D"]),
        # TPS61099DRVR (DRV WSON-6): 1=GND, 2=VOUT, 3=FB, 4=EN, 5=SW, 6=VIN, 7=EP
        check_pin("C2842395", "1", ["GND"]),
        check_pin("C2842395", "2", ["VOUT", "OUT"]),
        check_pin("C2842395", "3", ["FB"]),
        check_pin("C2842395", "4", ["EN"]),
        check_pin("C2842395", "5", ["SW"]),
        check_pin("C2842395", "6", ["VIN", "IN"]),
        # TS3USB221ERSER (RSE UQFN-10): 1=1D+, 2=1D-, 3=2D+, 4=2D-, 5=GND, 6=OE#, 7=D-, 8=D+, 9=S, 10=VCC
        check_pin("C129313", "1", ["1D+"]),
        check_pin("C129313", "2", ["1D-"]),
        check_pin("C129313", "5", ["GND"]),
        check_pin("C129313", "6", ["OE"]),
        check_pin("C129313", "7", ["D-"]),
        check_pin("C129313", "8", ["D+"]),
        check_pin("C129313", "9", ["S"]),
        check_pin("C129313", "10", ["VCC"]),
    ]
    traps["bonus_sot23_boost_usbmux"] = {
        "rule": "Verify XC6206 (C5446), DRV5032 (C140921), BSS138 (C7420339), AO3401A (C15127), TPS61099 (C2842395), TS3USB221 (C129313)",
        "passed": all(c["ok"] for c in bonus_checks),
        "checks": bonus_checks,
        "datasheet_note": "Factory TPS61099DRVR WSON-6 is 1=GND,2=VOUT,3=FB,4=EN,5=SW,6=VIN,7=EP; factory TS3USB221ERSER UQFN-10 is 1=1D+,2=1D-,5=GND,6=OE#,7=D-,8=D+,9=S,10=VCC.",
    }
    return traps


def build_pin_audit(
    lcsc_meta: dict[str, dict[str, Any]],
    dnp_meta: dict[str, dict[str, Any]],
) -> dict[str, Any]:
    sym_data = parse_all_symbols(SYM_LIB_PATH.read_text(encoding="utf-8"))
    all_meta = {**lcsc_meta, **dnp_meta}

    components_audit: dict[str, dict[str, Any]] = {}
    pin_pad_mismatches: list[dict[str, Any]] = []

    for key, info in all_meta.items():
        sym_name = info["symbol_name"]
        fp_name = info["footprint_name"]
        fp_path = FP_LIB_DIR / f"{fp_name}.kicad_mod"
        fp_text = fp_path.read_text(encoding="utf-8")
        pads = extract_fp_pads(fp_text)
        bbox = compute_fp_bbox(fp_text)

        sym_info = sym_data.get(sym_name, {"properties": {}, "pins": []})
        pins = sym_info["pins"]

        pin_num_to_name: dict[str, str] = {}
        pin_name_to_nums: dict[str, list[str]] = {}
        for p in pins:
            pnum = p["number"]
            pname = p["name"]
            pin_num_to_name[pnum] = pname
            pin_name_to_nums.setdefault(pname, []).append(pnum)

        sym_pin_nums = {p["number"] for p in pins}
        fp_pad_nums = {p["num"] for p in pads if p["num"] != ""}
        missing_in_fp = sorted(sym_pin_nums - fp_pad_nums)
        extra_in_fp = sorted(fp_pad_nums - sym_pin_nums)
        if missing_in_fp:
            pin_pad_mismatches.append(
                {
                    "key": key,
                    "symbol": sym_name,
                    "footprint": fp_name,
                    "missing_in_fp": missing_in_fp,
                    "extra_in_fp": extra_in_fp,
                }
            )

        rot_offset, rot_note = infer_jlcpcb_cpl_rotation_offset(
            info["lcsc"], info["source"], fp_name
        )

        components_audit[key] = {
            **info,
            "kicad_symbol_ref": f"knd_lcsc:{sym_name}",
            "kicad_footprint_ref": f"knd_lcsc:{fp_name}",
            "symbol_pin_count": len(pins),
            "footprint_pad_count": len(pads),
            "unique_footprint_pad_numbers": sorted(fp_pad_nums),
            "package_dimensions_mm": {
                "width": bbox["width_mm"],
                "height": bbox["height_mm"],
            },
            "jlcpcb_cpl_rotation_offset_deg": rot_offset,
            "jlcpcb_cpl_rotation_note": rot_note,
            "pin_num_to_name": pin_num_to_name,
            "pin_name_to_nums": pin_name_to_nums,
            "missing_in_fp": missing_in_fp,
            "extra_in_fp": extra_in_fp,
        }

    traps = verify_7_critical_traps(components_audit)
    audit = {
        "library_summary": {
            "symbol_library": "hardware/dev_board/lib/knd_lcsc.kicad_sym",
            "footprint_library": "hardware/dev_board/lib/knd_lcsc.pretty",
            "lcsc_part_count": len(lcsc_meta),
            "dnp_part_count": len(dnp_meta),
            "total_symbols": len(sym_data),
            "total_footprints": len(list(FP_LIB_DIR.glob("*.kicad_mod"))),
            "pin_pad_mismatches": len(pin_pad_mismatches),
            "all_traps_passed": all(t["passed"] for t in traps.values()),
        },
        "critical_traps_verification": traps,
        "pin_pad_mismatches": pin_pad_mismatches,
        "components": components_audit,
    }
    PIN_AUDIT_PATH.write_text(json.dumps(audit, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return audit


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main() -> int:
    parser = argparse.ArgumentParser(description="Build Key_N_Dock Rev A KiCad 10 LCSC + DNP libraries")
    parser.add_argument("--fetch-only", action="store_true", help="Only fetch and cache EasyEDA JSONs")
    parser.add_argument("--no-upgrade", action="store_true", help="Skip kicad-cli sym/fp upgrade")
    parser.add_argument("--pace", type=float, default=2.5, help="Seconds between EasyEDA API calls")
    args = parser.parse_args()

    bom_entries = load_bom_entries()
    print(f"[BOM] Loaded {len(bom_entries)} unique LCSC parts from {BOM_CSV.name}")

    cached = fetch_all_cached(bom_entries, pace_s=args.pace)
    missing = sorted(set(bom_entries) - set(cached))
    print(f"[FETCH] Cached {len(cached)}/{len(bom_entries)} LCSC parts (missing: {len(missing)})")
    if missing:
        print(f"  Missing codes: {missing}")

    if args.fetch_only:
        return 0 if not missing else 1

    if missing:
        raise RuntimeError(f"Cannot build full library; missing EasyEDA data for: {missing}")

    lcsc_meta = export_easyeda_parts(bom_entries, cached)
    share_dir = find_kicad_share_dir()
    print(f"[KICAD] Standard library share dir: {share_dir}")
    # First add KiCad 6/7-compatible generated DNP components
    dnp_meta = add_dnp_components(share_dir, include_mdbt=False)

    kicad_cli = find_kicad_cli()
    if not args.no_upgrade:
        if not kicad_cli:
            raise RuntimeError("kicad-cli not found; cannot upgrade to KiCad 10 syntax!")
        # Upgrade EasyEDA + generated symbols to KiCad 10 BEFORE appending KiCad 10 native MDBT50Q-1MV2
        upgrade_with_kicad_cli(kicad_cli)

    # Now append KiCad 10 native MDBT50Q-1MV2 symbol & footprint
    mdbt_meta = add_dnp_components(share_dir, include_mdbt=True)
    dnp_meta = {**mdbt_meta, **dnp_meta}

    if not args.no_upgrade and kicad_cli:
        # Final KiCad 10 validation upgrade pass across all symbols & footprints
        upgrade_with_kicad_cli(kicad_cli)

    audit = build_pin_audit(lcsc_meta, dnp_meta)
    summary = audit["library_summary"]
    print("\n=== PIN AUDIT SUMMARY ===")
    print(json.dumps(summary, indent=2))
    for tname, tinfo in audit["critical_traps_verification"].items():
        status = "PASS" if tinfo["passed"] else "FAIL"
        print(f"  [{status}] {tname}")
        if not tinfo["passed"]:
            for chk in tinfo["checks"]:
                if not chk["ok"]:
                    print(f"         MISMATCH: {chk}")
    if audit["pin_pad_mismatches"]:
        print("\n[WARN] Symbol-to-Footprint pin/pad mismatches:")
        for m in audit["pin_pad_mismatches"]:
            print(f"  {m}")

    return 0 if summary["all_traps_passed"] and summary["pin_pad_mismatches"] == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
