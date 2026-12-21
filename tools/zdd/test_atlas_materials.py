"""Unit tests for tools/zdd/atlas.py Material Presets, RGBA Alpha preservation, Skin SSS, Emissive, and Cel Shading."""
import io
import json
import os
import struct
import subprocess
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))


def make_test_glb(path):
    # Minimal 2-triangle GLB with two distinct opaque materials: Cloth (matte) and Armor (metal)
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


def make_anime_alpha_sss_emissive_glb(path):
    # 3-triangle GLB exercising Alpha MASK texture, Anime Skin (Cel + SSS), and Emissive Neon Visor
    hair_img = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
    for y in range(32):
        for x in range(64):
            hair_img.putpixel((x, y), (220, 80, 140, 255))
    buf = io.BytesIO()
    hair_img.save(buf, format="PNG")
    png_bytes = buf.getvalue()

    pos = struct.pack("<27f",
                      0, 0, 0, 1, 0, 0, 0, 1, 0,
                      2, 0, 0, 3, 0, 0, 2, 1, 0,
                      4, 0, 0, 5, 0, 0, 4, 1, 0)
    uv = struct.pack("<18f",
                     0, 0, 1, 0, 0, 1,
                     0, 0, 1, 0, 0, 1,
                     0, 0, 1, 0, 0, 1)
    blob = pos + uv + png_bytes
    blob += b"\x00" * (-len(blob) % 4)
    doc = {
        "asset": {"version": "2.0"},
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": len(pos)},
            {"buffer": 0, "byteOffset": len(pos), "byteLength": len(uv)},
            {"buffer": 0, "byteOffset": len(pos) + len(uv), "byteLength": len(png_bytes)},
        ],
        "images": [{"bufferView": 2, "mimeType": "image/png"}],
        "textures": [{"source": 0}],
        "accessors": [
            {"bufferView": 0, "byteOffset": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 1, "byteOffset": 0, "componentType": 5126, "count": 3, "type": "VEC2"},
            {"bufferView": 0, "byteOffset": 36, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 1, "byteOffset": 24, "componentType": 5126, "count": 3, "type": "VEC2"},
            {"bufferView": 0, "byteOffset": 72, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 1, "byteOffset": 48, "componentType": 5126, "count": 3, "type": "VEC2"},
        ],
        "materials": [
            {"name": "AnimeHair", "alphaMode": "MASK", "alphaCutoff": 0.5, "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}},
            {"name": "AnimeSkin", "pbrMetallicRoughness": {"baseColorFactor": [0.95, 0.80, 0.72, 1.0]}},
            {"name": "NeonVisor", "pbrMetallicRoughness": {"baseColorFactor": [0.1, 0.9, 1.0, 1.0]}},
        ],
        "meshes": [
            {
                "primitives": [
                    {"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "material": 0},
                    {"attributes": {"POSITION": 2, "TEXCOORD_0": 3}, "material": 1},
                    {"attributes": {"POSITION": 4, "TEXCOORD_0": 5}, "material": 2},
                ]
            }
        ],
        "nodes": [
            {
                "name": "anime_hero",
                "mesh": 0,
                "extras": {
                    "characterswap": {
                        "target": "female",
                        "materials": {
                            "AnimeHair": {"preset": "cel_hair", "alphaMode": "MASK", "alphaCutoff": 0.45, "opacity": 1.0, "celEnabled": True, "celBands": 3, "celRim": 0.65, "celOutline": 0.45, "carrier": "cel_cutout"},
                            "AnimeSkin": {"preset": "cel_skin", "subsurface": 0.68, "sssRadius": 0.55, "sssTint": [1.0, 0.38, 0.28], "celEnabled": True, "celBands": 3, "celRim": 0.45, "celOutline": 0.40, "carrier": "cel_skin"},
                            "NeonVisor": {"preset": "emissive", "emissive": 2.4, "emissiveColor": [0.1, 0.95, 1.0], "carrier": "emissive"},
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
        # 1. Pure opaque PBR test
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
        assert Image.open(os.path.join(out, "colour.png")).mode == "RGB"

        shine = Image.open(os.path.join(out, "shine.png"))
        assert shine.size == (2048, 2048)
        cx, cy = by_name["JacketCloth"]["at"]
        mx, my = by_name["ChromeArmor"]["at"]
        cloth_px = shine.getpixel((cx + 32, cy + 32))
        metal_px = shine.getpixel((mx + 32, my + 32))
        assert metal_px[0] > cloth_px[0] + 100, f"expected metal gloss > cloth gloss: {metal_px} vs {cloth_px}"
        assert metal_px[1] > 220 and cloth_px[1] == 0, f"expected metal G>220, cloth G==0: {metal_px} vs {cloth_px}"
        print(f"ok   atlas shine packing: cloth={cloth_px} metal={metal_px}")

        # 2. Alpha MASK + Anime Skin SSS + Cel Shading + Emissive atlas test
        glb2 = os.path.join(tmp, "anime.glb")
        out2 = os.path.join(tmp, "atlas_anime")
        make_anime_alpha_sss_emissive_glb(glb2)
        r2 = subprocess.run([sys.executable, os.path.join(HERE, "atlas.py"), glb2, out2], capture_output=True, text=True)
        assert r2.returncode == 0, f"atlas.py anime failed: {r2.stderr}"
        for fn in ("colour.png", "normal.png", "shine.png", "emissive.png", "material_mask.png", "atlas_meta.json"):
            assert os.path.isfile(os.path.join(out2, fn)), f"missing {fn}"

        col2 = Image.open(os.path.join(out2, "colour.png"))
        assert col2.mode == "RGBA", f"expected RGBA colour.png for Alpha MASK character, got {col2.mode}"
        meta2 = json.load(open(os.path.join(out2, "atlas_meta.json"), encoding="utf-8"))
        s2 = meta2["summary"]
        assert s2["hasAlpha"] and s2["alphaMode"] == "MASK"
        assert s2["hasSss"] and s2["sssStrength"] >= 0.65
        assert s2["hasEmissive"] and s2["emissiveScale"] >= 2.0
        assert s2["hasCel"] and s2["celBands"] == 3 and s2["celRim"] >= 0.6

        tiles2 = {t["name"]: t for t in meta2["tiles"]}
        hx, hy = tiles2["AnimeHair"]["at"]
        hsz = tiles2["AnimeHair"]["size"]
        solid_px = col2.getpixel((hx + hsz // 2, hy + hsz // 4))
        clear_px = col2.getpixel((hx + hsz // 2, hy + (3 * hsz) // 4))
        assert solid_px[3] == 255 and clear_px[3] == 0, f"expected preserved alpha 255/0, got {solid_px} / {clear_px}"
        # Edge-bleed dilation keeps transparent pixels tinted to hair RGB (not black 0,0,0)
        assert clear_px[0] > 150, f"expected RGB bleed dilation in transparent pixel, got {clear_px}"

        mask_im = Image.open(os.path.join(out2, "material_mask.png"))
        sx, sy = tiles2["AnimeSkin"]["at"]
        vx, vy = tiles2["NeonVisor"]["at"]
        skin_mask = mask_im.getpixel((sx + 32, sy + 32))
        visor_mask = mask_im.getpixel((vx + 32, vy + 32))
        assert skin_mask[0] > 150 and skin_mask[2] > 100, f"expected SSS (R) + Cel (B) in skin mask, got {skin_mask}"
        assert visor_mask[1] > 200, f"expected Emissive (G) in visor mask, got {visor_mask}"
        print(f"ok   atlas RGBA alpha + SSS + Cel + Emissive: hair_clear={clear_px} skin_mask={skin_mask} visor_mask={visor_mask}")
    print("all good")


if __name__ == "__main__":
    main()
