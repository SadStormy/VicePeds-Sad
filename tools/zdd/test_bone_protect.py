"""Tests that build.py fewer_bones() protects physics and facial bones under the 210-bone cap."""
import json
import os
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import build  # noqa: E402
import writer  # noqa: E402


def main():
    skel_path = os.path.join(ROOT, "importer", "data", "skeleton_male.json")
    bones = json.load(open(skel_path, encoding="utf-8"))["bones"]

    # Create a synthetic character using 240 bones, where our physics & facial bones have tiny weights
    # (0.001) so naive pruning would drop them immediately, while regular bones have weight 1.0.
    protected = {"Ponytail_Root", "SEC_L_Full_Breast", "SEC_R_Full_Breast", "FB_Jaw", "FB_L_Eyeball", "FB_R_Eyeball"}
    chosen = [b["n"] for b in bones[:234]]
    for p in sorted(protected):
        if p not in chosen:
            chosen.append(p)

    ch = writer.Character()
    for name in chosen:
        w = 0.001 if name in protected else 1.0
        ch.positions.append((0.0, 0.0, 0.0))
        ch.normals.append((0.0, 0.0, 1.0))
        ch.uvs.append((0.0, 0.0))
        ch.influences.append([(name, w)])

    # 1. Without protection, tiny-weight protected bones get pruned.
    unprotected_into = build.fewer_bones(ch, skel_path, most=210)
    assert any(p in unprotected_into for p in protected), "baseline test should prune tiny-weight bones"

    # 2. With protection, ALL protected physics/facial bones survive intact!
    protected_into = build.fewer_bones(ch, skel_path, most=210, keep=protected)
    for p in protected:
        assert p not in protected_into, f"protected bone {p} was pruned!"
    remaining = set(ch.bones) - set(protected_into.keys())
    assert len(remaining) <= 210, f"expected <= 210 bones remaining, got {len(remaining)}"

    # 3. Verify read_protected_bones() parses unlimited physics + 19 ARKit facial + Hand/Finger/Foot/Toe IK bones from GLB extras.
    doc = {
        "asset": {"version": "2.0"},
        "nodes": [{
            "name": "root",
            "extras": {
                "characterswap": {
                    "physics": [{"bone": "Ponytail_Root", "stiffness": 10}, {"bone": "SEC_L_Full_Breast"}],
                    "facial": {
                        "jaw": "FB_Jaw",
                        "chin": "BM_Chin",
                        "eyeL": "FB_L_Eyeball",
                        "nose": "FB_Retargeting_NoseTip",
                        "tongue": "FB_Tongue_Root",
                        "bones": ["FB_Retargeting_L_EyeLid", "FB_Retargeting_L_Cheek"],
                    },
                }
            }
        }],
    }
    raw_json = json.dumps(doc).encode("utf-8")
    pad = (-len(raw_json)) % 4
    raw_json += b" " * pad
    glb = b"glTF" + struct.pack("<II", 2, 12 + 8 + len(raw_json)) + struct.pack("<I4s", len(raw_json), b"JSON") + raw_json
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "test.glb")
        open(path, "wb").write(glb)
        got = build.read_protected_bones(path)
        want_subset = {
            "Ponytail_Root", "SEC_L_Full_Breast",
            "FB_Jaw", "BM_Chin", "FB_L_Eyeball", "FB_Retargeting_NoseTip",
            "FB_Tongue_Root", "FB_Retargeting_L_EyeLid", "FB_Retargeting_L_Cheek",
            "SKEL_L_Hand", "SKEL_R_Hand", "SKEL_L_Foot", "SKEL_R_Foot",
            "SKEL_L_Finger11", "SKEL_R_Toe0",
        }
        missing = want_subset - got
        assert not missing, f"missing protected bones (v1): {missing}"

        # 4. Verify v2 object & v3 ViceCloth components + Mesh Cloth proxyNodes protection under 210-bone cap!
        doc_v3 = {
            "asset": {"version": "2.0"},
            "nodes": [{
                "name": "root",
                "extras": {
                    "characterswap": {
                        "physics": {
                            "version": 3,
                            "mode": "advanced",
                            "bones": [{"bone": "SEC_R_Full_Breast"}],
                            "components": [
                                {"id": "c_hair", "simType": "bone_cloth", "bones": [{"bone": "Ponytail_Root"}, {"bone": "MH_Choker_Spr_01"}]},
                                {"id": "c_skirt", "simType": "mesh_cloth", "proxyNodes": [
                                    {"index": 0, "bone": "", "driverBone": "SKEL_Pelvis", "isFixed": True},
                                    {"index": 1, "bone": "BM_Stomach_low", "driverBone": "SKEL_Pelvis", "isFixed": False},
                                    {"index": 2, "bone": "BM_Stomach_L_low", "driverBone": "SKEL_L_Thigh", "isFixed": False},
                                ]},
                            ],
                        },
                    }
                },
            }],
        }
        raw_v3 = json.dumps(doc_v3).encode("utf-8")
        raw_v3 += b" " * ((-len(raw_v3)) % 4)
        glb_v3 = b"glTF" + struct.pack("<II", 2, 12 + 8 + len(raw_v3)) + struct.pack("<I4s", len(raw_v3), b"JSON") + raw_v3
        path_v3 = os.path.join(tmp, "test_v3.glb")
        open(path_v3, "wb").write(glb_v3)
        got_v3 = build.read_protected_bones(path_v3)
        want_v3 = {"SEC_R_Full_Breast", "Ponytail_Root", "MH_Choker_Spr_01", "BM_Stomach_low", "BM_Stomach_L_low", "SKEL_Pelvis", "SKEL_L_Thigh"}
        missing_v3 = want_v3 - got_v3
        assert not missing_v3, f"missing protected v3 ViceCloth bones: {missing_v3}"

    print(f"ok   bone protection: v1/v2/v3 ViceCloth + Mesh Cloth proxy + facial + IK bones preserved under 210-bone cap ({len(remaining)} kept)")
    print("all good")


if __name__ == "__main__":
    main()
