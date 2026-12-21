"""Unit tests for tools/zdd/atlas.py Material Presets & PBR shine.png packing."""
import json
import os
import struct
import subprocess
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))


def make_test_glb(path):
    # Minimal 2-triangle GLB with two distinct materials: Cloth (matte) and Armor (metal)
    pos = struct.pack("<18f",
                      0, 0, 0, 1, 0, 0, 0, 1, 0,
                      2, 0, 0, 3, 0, 0, 2, 1, 0)
    uv = struct.pack("<12f",
                     0, 0, 1, 0, 0, 1,
                     0, 0, 1, 0, 0, 1)
    blob = pos + uv
    blob += b"\x00" * (-len(blob) % 4)
    doc = {
        "asset": {"version": "2.0"},
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": len(pos)},
            {"buffer": 0, "byteOffset": len(pos), "byteLength": len(uv)},
        ],
        "accessors": [
            {"bufferView": 0, "byteOffset": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 1, "byteOffset": 0, "componentType": 5126, "count": 3, "type": "VEC2"},
            {"bufferView": 0, "byteOffset": 36, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 1, "byteOffset": 24, "componentType": 5126, "count": 3, "type": "VEC2"},
        ],
        "materials": [
            {"name": "JacketCloth", "pbrMetallicRoughness": {"baseColorFactor": [0.2, 0.3, 0.5, 1.0], "roughnessFactor": 0.9, "metallicFactor": 0.0}},
            {"name": "ChromeArmor", "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.8, 0.8, 1.0], "roughnessFactor": 0.2, "metallicFactor": 0.95}},
        ],
        "meshes": [
            {
                "primitives": [
                    {"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "material": 0},
                    {"attributes": {"POSITION": 2, "TEXCOORD_0": 3}, "material": 1},
                ]
            }
        ],
        "nodes": [
            {
                "name": "hero",
                "mesh": 0,
                "extras": {
                    "characterswap": {
                        "target": "male",
                        "materials": {
                            "JacketCloth": {"preset": "cloth", "roughness": 0.88, "metalness": 0.0, "specular": 0.2, "emissive": 0.0, "carrier": "opaque_pbr"},
                            "ChromeArmor": {"preset": "metal", "roughness": 0.22, "metalness": 0.95, "specular": 0.95, "emissive": 0.0, "carrier": "opaque_pbr"},
                        },
                    }
                },
            }
        ],
    }
    text = json.dumps(doc, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(blob)))
        f.write(struct.pack("<I4s", len(text), b"JSON") + text + struct.pack("<I4s", len(blob), b"BIN\0") + blob)


def main():
    with tempfile.TemporaryDirectory() as tmp:
        glb = os.path.join(tmp, "hero.glb")
        out = os.path.join(tmp, "atlas")
        make_test_glb(glb)
        r = subprocess.run([sys.executable, os.path.join(HERE, "atlas.py"), glb, out], capture_output=True, text=True)
        assert r.returncode == 0, f"atlas.py failed: {r.stderr}"
        for fn in ("colour.png", "normal.png", "shine.png", "atlas.glb", "atlas_meta.json"):
            assert os.path.isfile(os.path.join(out, fn)), f"missing {fn}"
        meta = json.load(open(os.path.join(out, "atlas_meta.json"), encoding="utf-8"))
        assert meta["shine_profile"] == "rage9_pbr"
        assert len(meta["tiles"]) == 2
        by_name = {t["name"]: t for t in meta["tiles"]}
        assert by_name["JacketCloth"]["preset"] == "cloth"
        assert by_name["ChromeArmor"]["preset"] == "metal"

        shine = Image.open(os.path.join(out, "shine.png"))
        assert shine.size == (2048, 2048)
        cx, cy = by_name["JacketCloth"]["at"]
        mx, my = by_name["ChromeArmor"]["at"]
        cloth_px = shine.getpixel((cx + 32, cy + 32))
        metal_px = shine.getpixel((mx + 32, my + 32))
        # rage9_pbr packs (gloss, metalness, specular): metal tile must have much higher gloss & metalness than cloth
        assert metal_px[0] > cloth_px[0] + 100, f"expected metal gloss > cloth gloss: {metal_px} vs {cloth_px}"
        assert metal_px[1] > 220 and cloth_px[1] == 0, f"expected metal G>220, cloth G==0: {metal_px} vs {cloth_px}"
        print(f"ok   atlas shine packing: cloth={cloth_px} metal={metal_px}")
    print("all good")


if __name__ == "__main__":
    main()
