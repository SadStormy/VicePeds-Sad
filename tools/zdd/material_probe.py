"""Read-only diagnostic probe for GTA VI ped material / shine maps and Tier 2 shader templates.

Run once against your local GTA VI Xbox 1.0.2.1 folder on Windows:

    python tools/zdd/material_probe.py --game "C:\\Games\\GTA6\\GTA6 Xbox"

Reports:
  1. Per-channel RGBA histograms of known _0x9D1000D8 shine/material maps (e.g. Jason's cotton henley
     535e13f28ae835fe and other ped clothing/boot/metallic textures) to verify channel layout for atlas.py.
  2. Candidate unreferenced 2048x2048 texture keys in data/ttdb/peds/ttdb_peds_3_3.ttpf for story shine swaps.
  3. Single-geometry shader hashes found in packs.rpf/packs/base/models/metapeds_player.rpf to identify
     candidate Tier 2 carriers (alpha-cutout, glass/translucent, emissive).
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
from zdd import Res  # noqa: E402

DEFAULT_VICERPF = os.path.join(ROOT, "external", "vicerpf", "target", "release", "vicerpf.exe")
ARCHIVE = "packs.rpf/packs/base/models/metapeds_player.rpf"
KNOWN_SHINES = {
    "henley_cloth": "535e13f28ae835fe",
    "boots_wear": "b46fb7c500240862",
}


def run_vrpf(exe, game, *args):
    p = subprocess.run([exe, *args], cwd=game, capture_output=True)
    if p.returncode != 0:
        raise RuntimeError(f"vicerpf {' '.join(args)} failed: {p.stderr.decode(errors='replace').strip()}")
    return p.stdout


def channel_stats(im):
    im = im.convert("RGBA")
    out = {}
    for name, ch in zip(("R", "G", "B", "A"), im.split()):
        lo, hi = ch.getextrema()
        hist = ch.histogram()
        total = sum(hist) or 1
        mean = sum(i * c for i, c in enumerate(hist)) / total
        out[name] = {"min": lo, "max": hi, "mean": round(mean, 1)}
    return out


def probe_shines(exe, game):
    print("=== 1. Known _0x9D1000D8 Shine / Material Maps ===")
    with tempfile.TemporaryDirectory() as tmp:
        for label, key in KNOWN_SHINES.items():
            found = False
            for store_idx in ("3_3", "2_3", "1_3", "0_3"):
                store = f"data/ttdb/peds/ttdb_peds_{store_idx}.ttpf"
                out_dir = os.path.join(tmp, f"{label}_{store_idx}")
                try:
                    run_vrpf(exe, game, "convert", "-o", out_dir, f"{store}/{key}")
                except RuntimeError:
                    continue
                for root_d, _, files in os.walk(out_dir):
                    for fn in files:
                        if fn.lower().endswith(".png"):
                            im = Image.open(os.path.join(root_d, fn))
                            print(f"  {label} ({key} in {store}): {im.size} {im.mode} -> {channel_stats(im)}")
                            found = True
                            break
                if found:
                    break
            if not found:
                print(f"  {label} ({key}): not found in ttdb_peds_*_3.ttpf")


def probe_shaders(exe, game, limit=80):
    print("\n=== 2. Shader Hashes in metapeds_player.rpf (single-geometry pieces) ===")
    lines = run_vrpf(exe, game, "--json", "ls", ARCHIVE).decode(errors="replace").splitlines()
    entries = [json.loads(l) for l in lines if l.strip()]
    by_shader = {}
    scanned = 0
    for e in entries:
        if e.get("type") != "zdd" or e["name"].endswith(("+hi", "+lo")):
            continue
        if scanned >= limit:
            break
        scanned += 1
        try:
            raw = run_vrpf(exe, game, "cat", f"{ARCHIVE}/{e['name']}.zdd")
        except RuntimeError:
            continue
        virt = e["virtual"]
        r = Res(raw, virt)
        for m in re.finditer(b"atem", raw[:virt]):
            sh = m.start() - 4
            if sh < 0:
                continue
            sh_hash = f"0x{r.u32(sh):08X}"
            by_shader.setdefault(sh_hash, []).append(e["name"])
    for sh_hash, names in sorted(by_shader.items(), key=lambda kv: -len(kv[1])):
        sample = ", ".join(names[:4])
        print(f"  {sh_hash}: {len(names)} piece(s)  (e.g. {sample})")


def probe_texture_tables(exe, game):
    print("\n=== 3. metaped_textures_*.zmt Lookup for Shine Hash (535e13f28ae835fe) ===")
    target = bytes.fromhex("535e13f28ae835fe")[::-1]
    for zmt in ("packs.rpf/packs/base/models/metaped_textures_g.zmt", "packs.rpf/packs/base/models/metaped_textures_player.zmt"):
        try:
            raw = run_vrpf(exe, game, "cat", zmt)
            hits = raw.count(target)
            print(f"  {zmt}: {len(raw):,} bytes, shine hash occurrences = {hits}")
        except RuntimeError as e:
            print(f"  {zmt}: unavailable ({e})")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", required=True, help="Path to GTA6 Xbox 1.0.2.1 folder")
    ap.add_argument("--vicerpf", default=DEFAULT_VICERPF)
    ap.add_argument("--limit", type=int, default=80, help="Max player .zdd entries to scan")
    a = ap.parse_args()
    probe_shines(a.vicerpf, a.game)
    probe_shaders(a.vicerpf, a.game, a.limit)
    probe_texture_tables(a.vicerpf, a.game)


if __name__ == "__main__":
    main()
