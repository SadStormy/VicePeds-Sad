"""Read-only GTA VI metaped First-Person carrier layer probe.

Inspects vanilla Jason, Lucia, and Lance (`cs_lance_the_dancer.zkit`) outfit XMLs via `vicerpf`
on Windows to verify which metaped kit layers (`_0x1D52BC91`) carry head/hair/hat/eyewear pieces
that RAGE natively hides from the First-Person main camera while keeping shadows & mirror reflections.

Usage:
    python -I tools/zdd/fp_probe.py --game "C:\\Games\\GTA6\\GTA6 Xbox"
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
OUTFITS = "packs.rpf/packs/base/data/character_kits_streamed.rpf"
KNOWN_LAYERS = {
    "0x64B4D967": "trousers (body carrier — visible in FP)",
    "0x9C572C78": "eyewear (FP-culled head accessory — shadows & mirror kept)",
    "0xF0ACEDC1": "hat / headwear (FP-culled — shadows & mirror kept)",
    "0xC31870ED": "head / hair (FP-culled — shadows & mirror kept)",
    "0xB4D9D470": "torso / upper skin",
    "0xE0622B84": "arms / hands",
    "0xD23C8F39": "feet / legs",
    "0xFE838E0E": "face / lower head",
}


def inspect_zkit_xml(xml_text):
    """Parse kit items from a converted .zkit.xml and return [(kit_id, layer_hex, piece_hex)]."""
    out = []
    for m in re.finditer(r'<Item type="_0xF795E8BA">(.*?)</Item>', xml_text, flags=re.S):
        block = m.group(1)
        kid = re.search(r'<_0x65121749>0x([0-9A-F]{8})<', block)
        lay = re.search(r'<_0x1D52BC91>(0x[0-9A-F]{8})<', block)
        piece = re.search(r'<_0x41ACF8EB hex="1">([0-9a-f]{16})<', block)
        out.append((
            kid.group(1) if kid else "????????",
            lay.group(1) if lay else "none",
            piece.group(1) if piece else "0" * 16,
        ))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", required=True, help="GTA VI game folder holding packs.rpf")
    ap.add_argument("--vicerpf", default=os.path.join(ROOT, "external", "vicerpf", "target", "release", "vicerpf.exe"))
    ap.add_argument("--kits", nargs="+", default=["cs_lance_the_dancer.zkit", "player_story000_01.zkit", "player_story000_00.zkit"])
    a = ap.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        for zkit in a.kits:
            print(f"=== {zkit} ===")
            p = subprocess.run([a.vicerpf, "convert", "-o", tmp, f"{OUTFITS}/{zkit}"], cwd=a.game, capture_output=True)
            if p.returncode:
                print(f"  (skipped: {p.stderr.decode(errors='replace').strip()})")
                continue
            xml_path = next((os.path.join(d, f) for d, _, fs in os.walk(tmp) for f in fs if f.startswith(zkit)), None)
            if not xml_path:
                print("  (no xml emitted)")
                continue
            rows = inspect_zkit_xml(open(xml_path, encoding="utf-8").read())
            for kid, lay, piece in rows:
                if lay in KNOWN_LAYERS or kid in ("CBEF8B73", "72D00C4B", "6A563352"):
                    desc = KNOWN_LAYERS.get(lay, "other layer")
                    print(f"  kit 0x{kid}  layer={lay} ({desc})  piece={piece}")


if __name__ == "__main__":
    main()
