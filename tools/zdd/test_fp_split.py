"""Tests First-Person dual-carrier ZDD vertex/triangle splitting (_VICEPEDS_FP_HIDE),
outfit.py --fp-head native FP-culled layer mounting (eyewear/hat/hair), fp_probe XML inspection,
and skeleton.py OH_Root_IK + height-scaled aim/eyeline root preservation."""
import json
import os
import re
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path[:0] = [HERE, os.path.join(ROOT, "tools", "characters")]
import fp_probe  # noqa: E402
import outfit  # noqa: E402
import skeleton  # noqa: E402
import writer  # noqa: E402
from hashes import name64  # noqa: E402


def build_synthetic_fp_glb(path, rest):
    """Build a minimal valid skinned GLB with 2 body tris (_VICEPEDS_FP_HIDE=0) and 2 head tris (_VICEPEDS_FP_HIDE=1)."""
    # 6 verts for body (SKEL_Spine3), 6 verts for head (SKEL_Head)
    positions = [
        # Body (y = 0.0..0.3)
        (-0.2, 0.0, 0.0), (0.2, 0.0, 0.0), (0.0, 0.3, 0.0),
        (-0.2, 0.0, 0.1), (0.2, 0.0, 0.1), (0.0, 0.3, 0.1),
        # Head (y = 0.6..0.9)
        (-0.1, 0.6, 0.0), (0.1, 0.6, 0.0), (0.0, 0.9, 0.0),
        (-0.1, 0.6, 0.1), (0.1, 0.6, 0.1), (0.0, 0.9, 0.1),
    ]
    normals = [(0.0, 0.0, 1.0)] * 12
    uvs = [(0.5, 0.5)] * 12
    joints = [(0, 0, 0, 0)] * 6 + [(1, 0, 0, 0)] * 6
    weights = [(1.0, 0.0, 0.0, 0.0)] * 12
    fp_hide = [0.0] * 6 + [1.0] * 6
    indices = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]

    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    ibms = ident * 4

    blob = bytearray()
    bvs = []
    accs = []

    def push(raw, comp, typ, count):
        while len(blob) % 4:
            blob.append(0)
        off = len(blob)
        blob.extend(raw)
        bv = len(bvs)
        bvs.append({"buffer": 0, "byteOffset": off, "byteLength": len(raw)})
        acc = len(accs)
        accs.append({"bufferView": bv, "componentType": comp, "count": count, "type": typ})
        return acc

    acc_pos = push(b"".join(struct.pack("<3f", *p) for p in positions), 5126, "VEC3", 12)
    acc_nrm = push(b"".join(struct.pack("<3f", *n) for n in normals), 5126, "VEC3", 12)
    acc_uv = push(b"".join(struct.pack("<2f", *u) for u in uvs), 5126, "VEC2", 12)
    acc_jnt = push(b"".join(struct.pack("<4H", *j) for j in joints), 5123, "VEC4", 12)
    acc_wgt = push(b"".join(struct.pack("<4f", *w) for w in weights), 5126, "VEC4", 12)
    acc_fp = push(b"".join(struct.pack("<f", v) for v in fp_hide), 5126, "SCALAR", 12)
    acc_idx = push(b"".join(struct.pack("<H", i) for i in indices), 5123, "SCALAR", 12)
    acc_ibm = push(b"".join(struct.pack("<f", v) for v in ibms), 5126, "MAT4", 4)

    def mat_with_y(name, new_y):
        m = list(rest[name])
        m[13] = new_y
        return m

    doc = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [
            {"name": "root", "children": [1, 2, 3, 4, 5], "extras": {"characterswap": {"firstPerson": {"enabled": True, "fpLayer": "eyewear"}}}},
            {"name": "SKEL_Spine3", "matrix": list(rest["SKEL_Spine3"])},
            {"name": "SKEL_Head", "matrix": list(rest["SKEL_Head"])},
            {"name": "OH_Root_IK", "matrix": mat_with_y("OH_Root_IK", 0.42)},
            {"name": "OH_EyelineDirection_01", "matrix": mat_with_y("OH_EyelineDirection_01", 0.65)},
            {"name": "CharacterMesh", "mesh": 0, "skin": 0},
        ],
        "skins": [{"joints": [1, 2, 3, 4], "inverseBindMatrices": acc_ibm}],
        "meshes": [{
            "name": "CharacterMesh",
            "primitives": [{
                "attributes": {
                    "POSITION": acc_pos,
                    "NORMAL": acc_nrm,
                    "TEXCOORD_0": acc_uv,
                    "JOINTS_0": acc_jnt,
                    "WEIGHTS_0": acc_wgt,
                    "_VICEPEDS_FP_HIDE": acc_fp,
                },
                "indices": acc_idx,
            }],
        }],
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": bvs,
        "accessors": accs,
    }

    jbytes = json.dumps(doc).encode("utf-8")
    while len(jbytes) % 4:
        jbytes += b" "
    while len(blob) % 4:
        blob.append(0)
    total = 12 + 8 + len(jbytes) + 8 + len(blob)
    out = b"glTF" + struct.pack("<II", 2, total) + struct.pack("<I4s", len(jbytes), b"JSON") + jbytes + struct.pack("<I4s", len(blob), b"BIN\x00") + bytes(blob)
    with open(path, "wb") as f:
        f.write(out)


def build_synthetic_lance_xml(path):
    """Minimal XML matching Lance's 45 kits + 1 outfit structure so outfit.py assertions run in full."""
    items = []
    # Fixed ids needed by outfit.py
    special = [
        outfit.PANTS, outfit.PANTS_BASE, outfit.PANTS_ITEM,
        *outfit.CLOTHES, *outfit.HAIR,
    ]
    used = set(special)
    extras = []
    n = 1
    while len(special) + len(extras) < 45:
        h = f"{0xA0000000 + n:08X}"
        n += 1
        if h not in used:
            extras.append(h)
            used.add(h)

    def kit_xml(kid):
        extra_tags = ""
        if kid == outfit.PANTS:
            extra_tags = (
                "          <slot>0x1A271DE4</slot><slot>0x1A271DE4</slot>"
                "<slot>0x1D543995</slot><slot>0x1D543995</slot>\n"
                "          <_0x7DEBA6F8 hex=\"1\">1111111111111111</_0x7DEBA6F8>\n"
                "          <_0x41ACF8EB hex=\"1\">2222222222222222</_0x41ACF8EB>\n"
                "          <_0x41ACF8EB hex=\"1\">2222222222222222</_0x41ACF8EB>\n"
                "          <_0x41ACF8EB hex=\"1\">2222222222222222</_0x41ACF8EB>\n"
                "          <_0xEAD733FC hex=\"1\">3333333333333333</_0xEAD733FC>\n"
                "          <_0xD689B17F hex=\"1\">4444444444444444</_0xD689B17F>\n"
                "          <_0x9D1000D8 hex=\"1\">5555555555555555</_0x9D1000D8>\n"
            )
        elif kid == outfit.PANTS_BASE:
            extra_tags = (
                "          <_0x1D52BC91>0x12345678</_0x1D52BC91>\n"
                "          <_0x41ACF8EB hex=\"1\">2222222222222222</_0x41ACF8EB>\n"
                "          <_0x41ACF8EB hex=\"1\">2222222222222222</_0x41ACF8EB>\n"
                "          <_0xEAD733FC hex=\"1\">3333333333333333</_0xEAD733FC>\n"
                "          <_0xD689B17F hex=\"1\">4444444444444444</_0xD689B17F>\n"
                "          <_0x9D1000D8 hex=\"1\">5555555555555555</_0x9D1000D8>\n"
                + "".join(
                    f"          <_0x35FF19D7 n=\"2\"><_0x6098A50E>0x00000001</_0x6098A50E><_0x6098A50E>0x00000002</_0x6098A50E><m>{'0'*64}</m></_0x35FF19D7>\n"
                    f"          <_0x83698D93 n=\"1\"><Item>0x00000001</Item></_0x83698D93>\n"
                    for _ in range(3)
                )
            )
        elif kid == outfit.PANTS_ITEM:
            extra_tags = "          <_0xE13EBAF8>0x12345678</_0xE13EBAF8>\n"
        else:
            extra_tags = (
                "          <_0x1D52BC91>0xAABBCCDD</_0x1D52BC91>\n"
                "          <_0x41ACF8EB hex=\"1\">2222222222222222</_0x41ACF8EB>\n"
                "          <_0xEAD733FC hex=\"1\">3333333333333333</_0xEAD733FC>\n"
                "          <_0xD689B17F hex=\"1\">4444444444444444</_0xD689B17F>\n"
                "          <_0x9D1000D8 hex=\"1\">5555555555555555</_0x9D1000D8>\n"
            )
        return (
            f'        <Item type="_0xF795E8BA">\n'
            f'          <_0x65121749>0x{kid}</_0x65121749>\n'
            f'{extra_tags}'
            f'        </Item>'
        )

    for kid in special + extras:
        items.append(kit_xml(kid))
    items.append(
        '        <Item type="_0xA9D57751">\n'
        '          <_0x65121749>0x56E21FF9</_0x65121749>\n'
        '        </Item>'
    )
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("<root>\n" + "\n".join(items) + "\n</root>\n")


def main():
    skel_path = os.path.join(ROOT, "importer", "data", "skeleton_male.json")
    rest = writer.game_rest(skel_path)
    bones = json.load(open(skel_path, encoding="utf-8"))["bones"]

    with tempfile.TemporaryDirectory() as tmp:
        glb_path = os.path.join(tmp, "fp_test.glb")
        build_synthetic_fp_glb(glb_path, rest)

        # 1. Verify fp_split_counts and disjoint body/head partitioning with vertex compaction.
        b_cnt, h_cnt = writer.fp_split_counts(glb_path)
        assert (b_cnt, h_cnt) == (2, 2), f"expected (2, 2) split counts, got {(b_cnt, h_cnt)}"

        ch_all = writer.load_character(glb_path, rest, keep_shape=True, fp_filter="all")
        ch_body = writer.load_character(glb_path, rest, keep_shape=True, fp_filter="body")
        ch_head = writer.load_character(glb_path, rest, keep_shape=True, fp_filter="head")
        assert len(ch_all.triangles) == 4
        assert len(ch_body.triangles) == 2 and len(ch_body.positions) == 6 and ch_body.bones == ["SKEL_Spine3"]
        assert len(ch_head.triangles) == 2 and len(ch_head.positions) == 6 and ch_head.bones == ["SKEL_Head"]
        print("ok   writer.load_character splits _VICEPEDS_FP_HIDE into disjoint compacted body & head meshes")

        # 2. Verify skeleton.own_rest keeps OH_Root_IK grounded and scales OH_EyelineDirection_01 cleanly.
        own = skeleton.own_rest(glb_path, rest, bones)
        assert "OH_Root_IK" in own and "OH_EyelineDirection_01" in own
        assert abs(own["OH_Root_IK"][13] - rest["OH_Root_IK"][13]) < 1e-4, f"OH_Root_IK drifted from stock rest: {own['OH_Root_IK'][13]} vs {rest['OH_Root_IK'][13]}"
        assert abs(own["OH_EyelineDirection_01"][13] - 0.65) < 1e-4, "OH_EyelineDirection_01 kept model's height-scaled Y"
        print("ok   skeleton.own_rest preserves OH_Root_IK stock anchor and scales OH_EyelineDirection_01")

        # 3. Verify outfit.py --fp-head mounts fphead on CBEF8B73 with native FP-culled layer hash.
        src_xml = os.path.join(tmp, "lance.xml")
        dst_xml = os.path.join(tmp, "custom.xml")
        build_synthetic_lance_xml(src_xml)
        outfit.main(src_xml, dst_xml, "csw_hero_10", "csw_hero_piece", "csw_hero_colour", "csw_hero_normal",
                    "--fp-head", "csw_hero_fphead", "--fp-layer", "eyewear")
        out_text = open(dst_xml, encoding="utf-8").read()
        fp_piece_hex = name64("csw_hero_fphead").to_bytes(8, "little").hex()
        rows = fp_probe.inspect_zkit_xml(out_text)
        fp_rows = [r for r in rows if r[2] == fp_piece_hex]
        assert len(fp_rows) == 1 and fp_rows[0][1] == "0x9C572C78", f"expected 1 eyewear-layered fphead slot, got {fp_rows}"
        pants_rows = [r for r in rows if r[1] == "0x64B4D967"]
        assert len(pants_rows) == 1, f"expected 1 trousers body carrier slot, got {pants_rows}"
        print("ok   outfit.py --fp-head mounts csw_hero_fphead on native FP-culled eyewear layer 0x9C572C78")

        # Also test hat layer override.
        dst_hat = os.path.join(tmp, "custom_hat.xml")
        outfit.main(src_xml, dst_hat, "csw_hero_10", "csw_hero_piece", "csw_hero_colour", "csw_hero_normal",
                    "--fp-head", "csw_hero_fphead", "--fp-layer", "hat")
        hat_rows = [r for r in fp_probe.inspect_zkit_xml(open(dst_hat, encoding="utf-8").read()) if r[2] == fp_piece_hex]
        assert len(hat_rows) == 1 and hat_rows[0][1] == "0xF0ACEDC1", f"expected hat layer 0xF0ACEDC1, got {hat_rows}"
        print("ok   outfit.py --fp-layer hat switches FP head carrier to 0xF0ACEDC1")

    print("all good")


if __name__ == "__main__":
    main()
