"""Unit tests for v4 .character config pipeline: 6 config sections (materials, physics Simple/Advanced,
rig, facial, firstPerson, ik), ViceMaterials loader deployment, and GTA6CHAR header round-trip."""
import hashlib
import json
import os
import struct
import subprocess
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(REPO, "tools", "characters"))
if "msvcrt" not in sys.modules:
    try:
        import msvcrt  # noqa: F401
    except ImportError:
        sys.modules["msvcrt"] = types.SimpleNamespace()

import install  # noqa: E402
import make  # noqa: E402


def write_test_glb(path, characterswap_meta):
    doc = {
        "asset": {"version": "2.0"},
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": "CharacterRoot", "extras": {"characterswap": characterswap_meta}}],
    }
    text = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    text += b" " * (-len(text) % 4)
    blob = b"\x00\x00\x00\x00"
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(blob)))
        f.write(struct.pack("<I4s", len(text), b"JSON") + text + struct.pack("<I4s", len(blob), b"BIN\0") + blob)


def build_character_file(path, about_obj, blobs, fmt=2):
    about = dict(about_obj)
    about["parts"] = {}
    data = bytearray()
    for key, payload in blobs.items():
        data += bytes(-len(data) % 16)
        about["parts"][key] = [len(data), len(payload), hashlib.sha256(payload).hexdigest()]
        data += payload
    head = json.dumps(about, ensure_ascii=False).encode("utf-8")
    header = b"GTA6CHAR" + struct.pack("<II", fmt, len(head)) + head
    with open(path, "wb") as f:
        f.write(header + bytes(-len(header) % 16) + data)


def main():
    meta = {
        "target": "female",
        "height": 1.66,
        "source": "vrm",
        "rig": {
            "target": "female",
            "height": 1.66,
            "source": "vrm",
            "hasOwnSkeleton": True,
            "mappedCount": 42,
            "boneMap": {"SKEL_Head": "Head", "SKEL_Pelvis": "Hips"},
            "placed": ["SKEL_Pelvis"],
        },
        "physics": {
            "version": 2,
            "mode": "simple",
            "simple": {
                "preset": "anime_flow",
                "bounciness": 1.15,
                "softness": 1.25,
                "gravity": 0.95,
                "wind": 1.3,
                "regions": {"head": True, "chest": True, "cloth": True, "accessory": True},
                "autoColliders": True,
                "clothCohesion": True,
                "antiClipSafety": True,
            },
            "bones": [
                {"bone": "Ponytail_Root", "region": "head", "preset": "ponytail", "stiffness": 9.0, "damping": 0.28},
                {"bone": "SEC_L_Full_Breast", "region": "chest", "preset": "soft_tissue", "stiffness": 20.0, "damping": 0.42},
            ],
            "colliders": [
                {"name": "Head", "type": "sphere", "bone": "SKEL_Head", "offset": [0, 0.05, 0], "radius": 0.11},
            ],
            "boneConstraints": [],
        },
        "materials": {
            "Face_Skin": {
                "preset": "cel_skin",
                "alphaMode": "OPAQUE",
                "opacity": 1.0,
                "subsurface": 0.68,
                "celEnabled": True,
                "celBands": 3.0,
                "celRim": 0.55,
                "celOutline": 0.40,
            },
            "Visor_Glass": {
                "preset": "glass",
                "alphaMode": "BLEND",
                "opacity": 0.35,
                "emissive": 0.60,
                "emissiveColor": [0.2, 0.85, 1.0],
                "celEnabled": False,
            },
        },
        "facial": {
            "preset": "arkit",
            "keepMouth": True,
            "bindings": [{"arkit": "jawOpen", "bone": "FACIAL_jaw", "weight": 1.0}],
        },
        "firstPerson": {
            "enabled": True,
            "hideHead": True,
            "fpLayer": "eyewear",
            "hiddenParts": ["Hair_Front", "Face_Mesh"],
        },
        "ik": {
            "handGripOffset": [0.012, -0.018, 0.024],
            "footSoleOffset": 0.015,
            "upperArmTwist": 0.25,
            "handSpread": 0.1,
        },
    }

    with tempfile.TemporaryDirectory() as tmp:
        # 1. Verify install.model_info() extracts all 6 sections from GLB extras.characterswap.
        sources_dir = os.path.join(tmp, "sources")
        mods_dir = os.path.join(tmp, "mods")
        os.makedirs(sources_dir)
        os.makedirs(os.path.join(mods_dir, "rpf"))
        os.makedirs(os.path.join(mods_dir, "VicePeds.materials"))
        glb_path = os.path.join(sources_dir, "lucia_v4.glb")
        write_test_glb(glb_path, meta)

        read_meta = install.model_info(glb_path)
        for sec in ("rig", "physics", "materials", "facial", "firstPerson", "ik"):
            assert sec in read_meta, f"model_info missing section '{sec}'"
        assert read_meta["physics"]["mode"] == "simple"
        assert read_meta["physics"]["simple"]["preset"] == "anime_flow"
        assert read_meta["rig"]["mappedCount"] == 42
        assert read_meta["ik"]["footSoleOffset"] == 0.015
        print("ok   install.model_info reads all 6 config sections from GLB")

        # 2. Verify install.write_runtime_profiles() emits all 6 VicePeds.*.json files for story slots.
        with open(os.path.join(mods_dir, "VicePeds.materials", "lucia_mask.png"), "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n")
        saved_globals = {
            "SOURCES": install.SOURCES,
            "RPF": install.RPF,
            "PHYSICS_PROFILES": install.PHYSICS_PROFILES,
            "FACIAL_PROFILES": install.FACIAL_PROFILES,
            "MATERIAL_PROFILES": install.MATERIAL_PROFILES,
            "FIRSTPERSON_PROFILES": install.FIRSTPERSON_PROFILES,
            "RIG_PROFILES": install.RIG_PROFILES,
            "IK_PROFILES": install.IK_PROFILES,
        }
        try:
            install.SOURCES = sources_dir
            install.RPF = os.path.join(mods_dir, "rpf")
            install.PHYSICS_PROFILES = os.path.join(mods_dir, "VicePeds.physics.json")
            install.FACIAL_PROFILES = os.path.join(mods_dir, "VicePeds.facial.json")
            install.MATERIAL_PROFILES = os.path.join(mods_dir, "VicePeds.materials.json")
            install.FIRSTPERSON_PROFILES = os.path.join(mods_dir, "VicePeds.firstperson.json")
            install.RIG_PROFILES = os.path.join(mods_dir, "VicePeds.rig.json")
            install.IK_PROFILES = os.path.join(mods_dir, "VicePeds.ik.json")

            entry = {
                "name": "Anime Lucia",
                "slots": {
                    "lucia": {"name": "Anime Lucia", "own": True, "height": 1.66, "source": "lucia_v4.glb"},
                },
            }
            install.write_runtime_profiles(entry)

            for fname, check_fn in (
                ("VicePeds.physics.json", lambda d: d["lucia"]["mode"] == "simple" and len(d["lucia"]["bones"]) == 2),
                ("VicePeds.facial.json", lambda d: d["lucia"]["preset"] == "arkit" and d["lucia"]["keepMouth"] is True),
                ("VicePeds.materials.json", lambda d: d["lucia"]["hasCel"] is True and d["lucia"]["wholeBodyOpacity"] == 1.0 and d["lucia"]["maskPath"].endswith("lucia_mask.png")),
                ("VicePeds.firstperson.json", lambda d: d["lucia"]["hideHead"] is True and d["lucia"]["ik"]["footSoleOffset"] == 0.015),
                ("VicePeds.rig.json", lambda d: d["lucia"]["target"] == "female" and d["lucia"]["mappedCount"] == 42),
                ("VicePeds.ik.json", lambda d: d["lucia"]["footSoleOffset"] == 0.015 and d["lucia"]["handGripOffset"][2] == 0.024),
            ):
                p = os.path.join(mods_dir, fname)
                assert os.path.isfile(p), f"write_runtime_profiles did not create {fname}"
                with open(p, encoding="utf-8") as f:
                    parsed = json.load(f)
                assert check_fn(parsed), f"{fname} validation failed: {parsed}"
            print("ok   install.write_runtime_profiles writes all 6 VicePeds.*.json files accurately")
        finally:
            for k, v in saved_globals.items():
                setattr(install, k, v)

        # 3. Verify install.place_vicematerials_loader() copies ViceMaterials.dll, .asi, and .manifest.ini.
        fake_src = os.path.join(tmp, "bin")
        os.makedirs(fake_src)
        fake_dll = os.path.join(fake_src, "ViceMaterials.dll")
        fake_asi = os.path.join(fake_src, "ViceMaterials.asi")
        fake_ini = os.path.join(fake_src, "ViceMaterials.manifest.ini")
        for fp, payload in ((fake_dll, b"DLL_BYTES"), (fake_asi, b"ASI_BYTES"), (fake_ini, b"[plugin]\nmin_vicehook=33\n")):
            with open(fp, "wb") as f:
                f.write(payload)
        saved_vm = (install.VICEMATERIALS_DLL, install.VICEMATERIALS_ASI, install.VICEMATERIALS_MANIFEST)
        try:
            install.VICEMATERIALS_DLL = fake_dll
            install.VICEMATERIALS_ASI = fake_asi
            install.VICEMATERIALS_MANIFEST = fake_ini
            assert install.place_vicematerials_loader(mods_dir) is True
            for name, expected in (("ViceMaterials.dll", b"DLL_BYTES"), ("ViceMaterials.asi", b"ASI_BYTES"), ("ViceMaterials.manifest.ini", b"[plugin]\nmin_vicehook=33\n")):
                dst = os.path.join(mods_dir, name)
                assert os.path.isfile(dst) and open(dst, "rb").read() == expected, f"missing or corrupt deployed {name}"
            print("ok   install.place_vicematerials_loader deploys ViceMaterials.dll, .asi, and manifest")
        finally:
            install.VICEMATERIALS_DLL, install.VICEMATERIALS_ASI, install.VICEMATERIALS_MANIFEST = saved_vm

        # 4. Verify GTA6CHAR round-trip via make.about() with all 6 sections and embedded matmask/emissive/atlasmeta parts.
        char_path = os.path.join(tmp, "Sakura.character")
        about_in = {
            "id": "sakura",
            "name": "Sakura",
            "height": 1.66,
            "body": "female",
            "rig": meta["rig"],
            "physics": meta["physics"],
            "materials": install.summarize_materials(meta),
            "facial": meta["facial"],
            "firstPerson": {**meta["firstPerson"], "hasFpHead": True},
            "ik": meta["ik"],
        }
        build_character_file(
            char_path,
            about_in,
            {
                "matmask": b"\x89PNG\r\n\x1a\nMASK_BLOB",
                "emissive": b"\x89PNG\r\n\x1a\nEMIS_BLOB",
                "atlasmeta": b'{"tiles":[{"name":"Face_Skin"}]}',
            },
        )
        about_out = make.about(char_path)
        for sec in ("rig", "physics", "materials", "facial", "firstPerson", "ik"):
            assert sec in about_out, f"make.about() missing section '{sec}'"
        assert about_out["physics"]["mode"] == "simple"
        assert about_out["materials"]["hasCel"] is True
        assert about_out["firstPerson"]["hasFpHead"] is True
        assert {"matmask", "emissive", "atlasmeta"}.issubset(set(about_out["parts"].keys()))
        print("ok   make.about() reads all 6 config sections and embedded material parts from .character")

        # 4b. Verify v3 ViceCloth & Hybrid PBR+Cel summary round-trip in install.summarize_materials().
        hybrid_meta = {
            "materials": {
                "Armor_Hybrid": {
                    "preset": "cel_toon",
                    "shadingModel": "hybrid",
                    "specular": 0.76,
                    "aoStrength": 0.85,
                    "clearcoat": 0.55,
                    "celEnabled": True,
                    "celBands": 3.0,
                    "celRim": 0.65,
                    "celOutline": 0.45,
                    "celRimColor": [0.90, 0.85, 1.0],
                    "celOutlineColor": [0.10, 0.05, 0.14],
                },
            },
        }
        hs = install.summarize_materials(hybrid_meta)
        assert hs["shadingModel"] == "hybrid" and hs["clearcoat"] == 0.55 and hs["pbrSpecular"] == 0.76
        assert hs["aoStrength"] == 0.85 and hs["celRimColor"] == [0.9, 0.85, 1.0] and hs["celOutlineColor"] == [0.1, 0.05, 0.14]
        print("ok   install.summarize_materials emits shadingModel, pbrSpecular, aoStrength, clearcoat, and custom Cel colors")

    # 5. Source invariants for make.py, install.py, and manifests.
    with open(os.path.join(REPO, "tools", "characters", "make.py"), encoding="utf-8") as f:
        make_src = f.read()
    assert 'about["rig"]' in make_src and 'about["ik"]' in make_src, "make.py must emit rig and ik sections into .character"
    for manifest in (
        os.path.join(REPO, "materials", "ViceMaterials.manifest.ini"),
        os.path.join(REPO, "celshading", "ViceCel.manifest.ini"),
        os.path.join(REPO, "plugin", "VicePeds.manifest.ini"),
    ):
        assert os.path.isfile(manifest), f"missing ViceHook B33 manifest: {manifest}"
        txt = open(manifest, encoding="utf-8").read()
        assert "[plugin]" in txt and "min_vicehook" in txt, f"malformed ViceHook manifest: {manifest}"
    print("ok   make.py emits rig/ik and all 3 ViceHook B33 .manifest.ini files are present")
    print("all good")


if __name__ == "__main__":
    main()
