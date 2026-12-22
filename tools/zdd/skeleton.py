"""Give the target a skeleton of his own with a character's bone lengths, so that the character keeps its shape.

A person's skeleton is a fragment (.zft) of packs/base/models/metaped_fragments.rpf, named in his definition in
packs/base/data/metapeds.zmt. Jason's, ambient_malebody, is shared by 1,491 people. ambient_malebodyalien holds the same
560 bones in the same places, with the same physics file, and one person uses it: that one gets ambient_malebody, and
Jason gets the freed one, rewritten.

Only lengths change, never a bone's turn: the game's animations turn bones. A bone's place is in three tables (found by
checking all 560 against each other): its record (+0x10, under its parent), its place matrix and its inverse bind matrix.
SKEL_ROOT and SKEL_Pelvis stay where Jason has them, since animations may set their height; what hangs on them moves to the
character's joints, so his feet stay on the ground whatever the length of his legs.
"""
import math
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import writer  # noqa: E402
from zdd import Res  # noqa: E402

FRAGMENTS = "packs.rpf/packs/base/models/metaped_fragments.rpf"
PEDS_ENTRY = "packs.rpf/packs/base/data/metapeds.zmt"
SPARE, SHARED = "ambient_malebodyalien", "ambient_malebody"
SPARE_KEY, SHARED_KEY = "3c41489ae2cd4e27", "64c136f030398043"  # name64 of the two
TARGET = "0xAE2449EF"  # joaat of player_story000_01
KEEP = ("SKEL_ROOT", "SKEL_Pelvis")
# Non-SKEL_ROOT helper roots whose world Y/Z should follow the fitted character's eyeline & aim height.
SCALED_AUX_ROOTS = (
    "OH_EyelineDirection_01",
    "OH_FocusDirection_01",
    "OH_HipsDirection_01",
    "OH_PrimaryAimDirection_01",
    "OH_SecondaryAimDirection_01",
    "OH_TorsoDirection_01",
    "Camera_Attach_Helper",
)
# Each target's spare: Lucia's ambient_femalebody is shared by 906 people; ambient_femalebb has the same bones but 22
# jewellery ones (earrings, chokers, bracelets: hidden with her clothes) and one user (0x8FCB4234), who gets hers.
SKELETONS = {
    "jason": {"spare": SPARE, "shared": SHARED, "spare_key": SPARE_KEY, "shared_key": SHARED_KEY, "target": TARGET},
    "lucia": {"spare": "ambient_femalebb", "shared": "ambient_femalebody", "spare_key": "ce84ea910def056b",
              "shared_key": "c9888b65009b33b7", "target": "0xE472B687"},  # joaat of player_story000_00
}


def own_rest(glb, rest, bones):
    """Every bone's rest matrix (glTF axes) for the character's own skeleton. GLB: the importer's file, whose joints are
    the character's; REST: the game's; BONES: the importer's skeleton file's list, parents first."""
    g = writer.Glb(glb)
    joints = {}
    for _, _, skin in g.skinned_primitives():
        for j in (skin or {}).get("joints", ()):
            joints.setdefault(g.node_name(j), g.world_matrix(j))
    top, out = {}, {}
    for b in bones:
        name = b["n"]
        top[name] = top[bones[b["p"]]["n"]] if b["p"] >= 0 else name
        m = list(rest[name])
        if name == "OH_Root_IK":
            # Keep OH_Root_IK at its stock offset beneath pinned SKEL_ROOT so tall/short pelvis offsets never shift root IK.
            out[name] = m
            continue
        if (top[name] == "SKEL_ROOT" or name in SCALED_AUX_ROOTS) and name not in KEEP and name in joints:
            if max(abs(joints[name][k] - m[k]) for k in (0, 1, 2, 4, 5, 6, 8, 9, 10)) > 1e-3:
                raise SystemExit(f"{name} is turned in this file: export it from the importer again")
            m[12:15] = joints[name][12:15]
        out[name] = m
    return out


def missing(bones, names):
    """The importer's bones that the skeleton file lacks (clothes bring those, at Jason's places) -> the nearest one above
    that it has, which takes their weights."""
    has, out = set(names), {}
    for b in bones:
        at = b
        while at["n"] not in has and at["p"] >= 0:
            at = bones[at["p"]]
        if at is not b or b["n"] not in has:
            out[b["n"]] = at["n"] if at["n"] in has else "SKEL_ROOT"
    return out


def _matrix(q, t):
    """Row vectors: a point times it."""
    x, y, z, w = q
    return [1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0.0,
            2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0.0,
            2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0.0, *t, 1.0]


def _times(a, b):
    return [sum(a[4 * i + k] * b[4 * k + j] for k in range(4)) for i in range(4) for j in range(4)]


def tables(data, virt):
    """The skeleton in a fragment: where it and its tables are, and each bone's name."""
    r, found = Res(data, virt), []
    for at in range(0, virt - 0x70, 8):
        try:
            b, inv, loc, par = (r.v(at + o) for o in (0x28, 0x30, 0x38, 0x40))
        except Exception:  # noqa: BLE001  not a pointer here
            continue
        n = r.u16(at + 0x6C)
        if None in (b, inv, loc, par) or not 400 < n < 700 or max(b + 0x50 * n, inv + 64 * n, loc + 64 * n) > virt:
            continue
        if r.u32(b + 0x1C) == writer.joaat("SKEL_ROOT") and struct.unpack_from("<h", data, b + 0x46)[0] == -1:
            found.append((at, b, inv, loc, n))
    if len(found) != 1:
        raise SystemExit(f"the skeleton file holds {len(found)} skeletons, not one")
    at, b, inv, loc, n = found[0]
    names = []
    for i in range(n):
        s = r.v(b + 0x50 * i + 0x30)
        names.append(data[s:data.index(0, s)].decode("ascii"))
    return at, b, inv, loc, names


def write(data, virt, rest):
    """The fragment DATA with every bone that REST names at its place there. Returns it and how many bones moved."""
    out = bytearray(data)
    at, b, inv, loc, names = tables(data, virt)
    world, moved = [], 0
    for i, name in enumerate(names):
        rec = b + 0x50 * i
        q, t = struct.unpack_from("<4f", data, rec), struct.unpack_from("<3f", data, rec + 16)
        parent = struct.unpack_from("<h", data, rec + 0x46)[0]
        if name in rest:
            want = writer.to_game(rest[name][12:15])
            if parent >= 0:  # its place in the parent's frame
                p = world[parent]
                d = [want[k] - p[12 + k] for k in range(3)]
                new = tuple(sum(d[k] * p[4 * j + k] for k in range(3)) for j in range(3))
            else:
                new = want
            if math.dist(new, t) > 2e-5:
                t, moved = new, moved + 1
        m = _matrix(q, t)
        w = _times(m, world[parent]) if parent >= 0 else m
        world.append(w)
        struct.pack_into("<3f", out, rec + 16, *t)
        struct.pack_into("<3f", out, loc + 64 * i + 48, *t)
        # inverse of a turn and a move; its turn is the one already there
        struct.pack_into("<3f", out, inv + 64 * i + 48, *(-sum(w[12 + k] * w[4 * j + k] for k in range(3)) for j in range(3)))
    # the third checksum covers the places (the child and the infant differ in it alone); how it is made isn't known,
    # no data file scanned holds it, so any value of its own will do
    mark = zlib.crc32(b"".join(bytes(out[b + 0x50 * i + 16:b + 0x50 * i + 28]) for i in range(len(names))))
    struct.pack_into("<I", out, at + 0x68, mark)
    return bytes(out), moved


def check(data, virt, rest):
    """The largest distance, in metres, between a bone's place in DATA, by its records and by its inverse matrix, and REST."""
    _, b, inv, loc, names = tables(data, virt)
    world, worst = [], 0.0
    for i, name in enumerate(names):
        rec = b + 0x50 * i
        parent = struct.unpack_from("<h", data, rec + 0x46)[0]
        m = _matrix(struct.unpack_from("<4f", data, rec), struct.unpack_from("<3f", data, rec + 16))
        world.append(_times(m, world[parent]) if parent >= 0 else m)
        v = struct.unpack_from("<16f", data, inv + 64 * i)
        origin = [sum(world[i][12 + k] * v[4 * k + j] for k in range(3)) + v[12 + j] for j in range(3)]
        worst = max(worst, math.hypot(*origin), math.dist(struct.unpack_from("<3f", data, loc + 64 * i + 48), m[12:15]))
        if name in rest:
            worst = max(worst, math.dist(world[i][12:15], writer.to_game(rest[name][12:15])))
    return worst


def redefine(xml, target="jason"):
    """metapeds.zmt's XML with the target on the spare fragment and its one user on the shared one."""
    k = SKELETONS[target]
    SPARE, SPARE_KEY, SHARED_KEY, TARGET = k["spare"], k["spare_key"], k["shared_key"], k["target"]  # noqa: N806
    stored = {k: bytes.fromhex(k)[::-1].hex() for k in (SPARE_KEY, SHARED_KEY)}
    lines, spare, target = xml.split("\n"), [], []
    for i, line in enumerate(lines):
        if "<_0x93124EBD hex=" not in line:
            continue
        if stored[SPARE_KEY] in line:
            spare.append(i)
        if f"<_0xACEC22BE>{TARGET}<" in lines[i - 2]:
            target.append(i)
    if len(spare) != 1 or len(target) != 1 or stored[SHARED_KEY] not in lines[target[0]]:
        raise SystemExit(f"the definitions aren't as expected: {len(spare)} people on {SPARE}, {len(target)} for the target")
    lines[spare[0]] = lines[spare[0]].replace(stored[SPARE_KEY], stored[SHARED_KEY])
    lines[target[0]] = lines[target[0]].replace(stored[SHARED_KEY], stored[SPARE_KEY])
    return "\n".join(lines)
