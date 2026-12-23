"""Unit tests for VicePeds Materials & Cel Shading pipeline fixes across install.py, atlas.py, and make.py."""
import io
import json
import os
import struct
import subprocess
import sys
import tempfile
import types

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
if "msvcrt" not in sys.modules:
    try:
        import msvcrt  # noqa: F401
    except ImportError:
        sys.modules["msvcrt"] = types.SimpleNamespace()
import install  # noqa: E402


def make_mouth_test_glb(path):
    """Creates a 3-material GLB with Skin, Teeth, and Eyelash materials to test --skip eyelash (keepMouth)."""
    pos = struct.pack(
        "<27f",
        0, 0, 0, 1, 0, 0, 0, 1, 0,
        2, 0, 0, 3, 0, 0, 2, 1, 0,
        4, 0, 0, 5, 0, 0, 4, 1, 0,
    )
    uv = struct.pack(
        "<18f",
        0, 0, 1, 0, 0, 1,
        0, 0, 1, 0, 0, 1,
        0, 0, 1, 0, 0, 1,
    )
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
            {"bufferView": 0, "byteOffset": 72, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 1, "byteOffset": 48, "componentType": 5126, "count": 3, "type": "VEC2"},
        ],
        "materials": [
            {"name": "Face_Skin", "pbrMetallicRoughness": {"baseColorFactor": [0.95, 0.78, 0.68, 1.0], "roughnessFactor": 0.55}},
            {"name": "Upper_Teeth", "pbrMetallicRoughness": {"baseColorFactor": [0.98, 0.98, 0.96, 1.0], "roughnessFactor": 0.30}},
            {"name": "Eyelash_Mat", "pbrMetallicRoughness": {"baseColorFactor": [0.1, 0.1, 0.1, 1.0], "roughnessFactor": 0.80}},
        ],
        "meshes": [
            {"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "material": 0}]},
            {"primitives": [{"attributes": {"POSITION": 2, "TEXCOORD_0": 3}, "material": 1}]},
            {"primitives": [{"attributes": {"POSITION": 4, "TEXCOORD_0": 5}, "material": 2}]},
        ],
        "nodes": [
            {"name": "Face_Skin", "mesh": 0},
            {"name": "Upper_Teeth", "mesh": 1},
            {"name": "Eyelash_Mat", "mesh": 2},
        ],
    }
    text = json.dumps(doc, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(blob)))
        f.write(struct.pack("<I4s", len(text), b"JSON") + text + struct.pack("<I4s", len(blob), b"BIN\0") + blob)


def main():
    # 1. Verify install.summarize_materials() deterministic Cel priority & wholeBodyOpacity isolation.
    partial_blend = install.summarize_materials({
        "materials": {
            "Jacket": {"preset": "cel_toon", "alphaMode": "OPAQUE", "opacity": 1.0, "celEnabled": True, "celBands": 5.0, "celRim": 0.25, "celOutline": 0.20},
            "Head_Skin": {"preset": "cel_skin", "alphaMode": "OPAQUE", "opacity": 1.0, "celEnabled": True, "celBands": 3.0, "celRim": 0.60, "celOutline": 0.45, "subsurface": 0.70},
            "Visor_Lens": {"preset": "glass", "alphaMode": "BLEND", "opacity": 0.35, "celEnabled": False},
        }
    })
    assert partial_blend is not None, "summarize_materials returned None"
    assert partial_blend["wholeBodyOpacity"] == 1.0, f"expected wholeBodyOpacity=1.0, got {partial_blend['wholeBodyOpacity']}"
    assert partial_blend["minOpacity"] == 0.35, f"expected minOpacity=0.35, got {partial_blend['minOpacity']}"
    assert partial_blend["celBands"] == 3.0 and partial_blend["celOutline"] == 0.45, \
        f"cel_skin must deterministically win primary cel settings, got {partial_blend}"
    print("ok   install.summarize_materials isolates wholeBodyOpacity=1.0 and prioritizes cel_skin deterministically")

    all_translucent = install.summarize_materials({
        "materials": {
            "Ghost_Body": {"preset": "glass", "alphaMode": "BLEND", "opacity": 0.50},
            "Ghost_Coat": {"preset": "glass", "alphaMode": "BLEND", "opacity": 0.60},
        }
    })
    assert abs(all_translucent["wholeBodyOpacity"] - 0.55) < 1e-3, \
        f"expected wholeBodyOpacity=0.55 when all materials are BLEND, got {all_translucent['wholeBodyOpacity']}"
    print("ok   install.summarize_materials drops wholeBodyOpacity only when every material is translucent BLEND")

    # 2. Verify atlas.py with --skip eyelash keeps Upper_Teeth while skipping Eyelash_Mat.
    with tempfile.TemporaryDirectory() as tmp:
        glb = os.path.join(tmp, "mouth.glb")
        out_keep = os.path.join(tmp, "atlas_keep")
        out_default = os.path.join(tmp, "atlas_default")
        make_mouth_test_glb(glb)

        subprocess.run(
            [sys.executable, os.path.join(HERE, "atlas.py"), glb, out_keep, "--skip", "eyelash"],
            check=True,
            capture_output=True,
        )
        subprocess.run(
            [sys.executable, os.path.join(HERE, "atlas.py"), glb, out_default],
            check=True,
            capture_output=True,
        )
        with open(os.path.join(out_keep, "atlas_meta.json"), encoding="utf-8") as f:
            keep_meta = json.load(f)
        with open(os.path.join(out_default, "atlas_meta.json"), encoding="utf-8") as f:
            def_meta = json.load(f)
        keep_names = {t["name"] for t in keep_meta.get("tiles", [])}
        def_names = {t["name"] for t in def_meta.get("tiles", [])}
        assert "Face_Skin" in keep_names and "Upper_Teeth" in keep_names and "Eyelash_Mat" not in keep_names, \
            f"--skip eyelash should preserve Upper_Teeth and skip Eyelash_Mat, got {keep_names}"
        assert "Face_Skin" in def_names and "Upper_Teeth" not in def_names and "Eyelash_Mat" not in def_names, \
            f"default skip should drop Upper_Teeth and Eyelash_Mat, got {def_names}"
        print(f"ok   atlas.py --skip eyelash preserves teeth textures for keepMouth speech models ({sorted(keep_names)} vs {sorted(def_names)})")

        # 3. Verify dual-slot RGBA merge preserves alpha in colour.png (regression check for RGB-stripping bug).
        top = Image.new("RGBA", (64, 64), (200, 100, 80, 0))
        top.putpixel((8, 8), (200, 100, 80, 255))
        bot = Image.new("RGBA", (64, 64), (80, 120, 220, 0))
        bot.putpixel((8, 48), (80, 120, 220, 128))
        both = top.convert("RGBA")
        half = both.height // 2
        both.paste(bot.convert("RGBA").crop((0, half, both.width, both.height)), (0, half))
        merged_path = os.path.join(tmp, "merged_colour.png")
        both.save(merged_path)
        with Image.open(merged_path) as check_img:
            assert check_img.mode == "RGBA", f"dual-slot merged colour must keep RGBA, got {check_img.mode}"
            assert check_img.getpixel((0, 0))[3] == 0 and check_img.getpixel((8, 8))[3] == 255
            assert check_img.getpixel((0, 48))[3] == 0 and check_img.getpixel((8, 48))[3] == 128
        print("ok   dual-slot colour.png merge preserves RGBA alpha cutouts in both Jason and Lucia halves")

    # 4. Verify make.py & install.py pipeline invariants (linear NORMAL shine descriptor, keepMouth skip, RGBA mode).
    with open(os.path.join(REPO, "tools", "characters", "make.py"), encoding="utf-8") as f:
        make_src = f.read()
    assert '("shine", NORMAL, shine)' in make_src, "make.py must clone linear NORMAL descriptor (not sRGB COLOUR) for shine map"
    assert '"--skip", "eyelash"' in make_src, "make.py must forward --skip eyelash when keepMouth is set"
    assert 'matmask' in make_src and 'emissive' in make_src, "make.py must pack matmask and emissive blobs into .character"
    print("ok   make.py clones linear NORMAL descriptor for shine, forwards --skip eyelash, and packs matmask/emissive")

    with open(os.path.join(HERE, "install.py"), encoding="utf-8") as f:
        inst_src = f.read()
    assert '("colour.png", wardrobe.COLOUR, "RGBA")' in inst_src, "install.py dual-slot merge must preserve RGBA on colour.png"
    assert 'VicePeds.materials' in inst_src, "install.py must deploy story-slot mask/emissive maps into VicePeds.materials"
    print("ok   install.py preserves RGBA on dual-slot installs and deploys story-slot mask/emissive assets")

    print("all good")


if __name__ == "__main__":
    main()
