"""VicePeds model writer: put a fitted character (the importer's .glb) into a GTA VI ped part (.zdd).

The game's own part is the template: its drawable, models, shaders and declarations stay, and every geometry
of every level of detail gets the character's mesh. What changes is listed in tools/zdd/NOTES.md ("The
writer"). The result is a sized resource file (`VRES`, see vicerpf's mod pack), which vicerpf builds into
the game's archive even though its blocks change length.

    python -I writer.py part <character.glb> <template.zdd> <template virtual size> <out file> [options]
    python -I writer.py zfid <template.zfid> <vertex count> <out file>

Options of `part`:
    --skeleton <importer/data/skeleton_male.json>   the game skeleton the character is skinned to
    --keep-shape     keep the character's own shape (by default it is re-skinned onto the game's rest pose,
                     so it bends at the game's joints)
    --blank          write an empty mesh (one triangle of zero area) instead of the character
"""
import argparse
import json
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zdd import Res, Geometry, VBASE, PBASE  # noqa: E402
from gltf import Glb, trs, mat_mul, mat_point, mat_dir  # noqa: E402

MAX_VERTS = 65536          # the meshlets' vertex references are u16 in every part of the player archive
MESHLET_VERTS = 128        # a meshlet's triangles index its references with 7 bits
COUNT_AT = 0x138           # in the declaration: the vertex count << 10
MESHLET_TRIS = 128


def joaat(s):
    h = 0
    for c in s.lower().encode():
        h = (h + c) & 0xFFFFFFFF
        h = (h + (h << 10)) & 0xFFFFFFFF
        h ^= h >> 6
    h = (h + (h << 3)) & 0xFFFFFFFF
    h ^= h >> 11
    return (h + (h << 15)) & 0xFFFFFFFF


# ---------- the character: one mesh on the game skeleton, in the part's space ----------

class Character:
    """Vertices in the part's space (the game's axes: x right, y back, z up; feet near z = -1), their normals,
    first texture coordinates and bone influences (bone name, weight), and triangles."""

    def __init__(self):
        self.positions, self.normals, self.uvs, self.influences, self.triangles = [], [], [], [], []

    @property
    def bones(self):
        """The bones the mesh uses, in the order of a part's list: by joaat hash."""
        names = {b for inf in self.influences for b, w in inf}
        return sorted(names, key=joaat)


def to_game(v):
    """glTF axes (y up, facing +z) to the game's (z up, facing -y)."""
    return (v[0], -v[2], v[1])


def game_rest(skeleton_path):
    """Each bone's rest matrix in the part's space, glTF axes, from the importer's skeleton file."""
    data = json.load(open(skeleton_path, encoding="utf-8"))
    world = []
    out = {}
    for b in data["bones"]:
        local = trs(b["t"], b["r"], b.get("s", (1, 1, 1)))
        m = local if b["p"] < 0 else mat_mul(world[b["p"]], local)
        world.append(m)
        out[b["n"]] = m
    return out


def fp_split_counts(glb_path, only=None, skip=()):
    """Return (body_tris, head_tris) based on per-vertex _VICEPEDS_FP_HIDE attributes in GLB."""
    g = Glb(glb_path)
    body_tris = head_tris = 0
    for node, prim, skin in g.skinned_primitives():
        if only and only not in g.node_name(node) or any(x.lower() in (g.node_name(node) or "").lower() for x in skip):
            continue
        attrs = prim["attributes"]
        if "POSITION" not in attrs or skin is None or "JOINTS_0" not in attrs or "WEIGHTS_0" not in attrs:
            continue
        nverts = g.json["accessors"][attrs["POSITION"]]["count"]
        fp = [float(x[0]) for x in g.accessor(attrs["_VICEPEDS_FP_HIDE"])] if "_VICEPEDS_FP_HIDE" in attrs else None
        idx = [x[0] for x in g.accessor(prim["indices"])] if "indices" in prim else list(range(nverts))
        for t in range(0, len(idx) - 2, 3):
            a, b, c = idx[t], idx[t + 1], idx[t + 2]
            if a == b or b == c or a == c:
                continue
            if fp is not None and ((fp[a] >= 0.5) + (fp[b] >= 0.5) + (fp[c] >= 0.5)) >= 2:
                head_tris += 1
            else:
                body_tris += 1
    return body_tris, head_tris


def load_character(glb_path, rest, keep_shape=False, only=None, skip=(), whole=True, fp_filter="all"):
    """The skinned meshes of a .glb as one character. SKIP: leave out meshes whose node name holds one of these.
    WHOLE False: don't refuse a character with too many vertices (it will be reduced).
    FP_FILTER: 'all' (default), 'body' (keep _VICEPEDS_FP_HIDE < 0.5 tris), or 'head' (keep _VICEPEDS_FP_HIDE >= 0.5 tris)."""
    if fp_filter not in ("all", "body", "head"):
        raise ValueError(f"invalid fp_filter: {fp_filter}")
    g = Glb(glb_path)
    ch = Character()
    missing = set()
    unskinned = []
    for node, prim, skin in g.skinned_primitives():
        if only and only not in g.node_name(node) or any(x.lower() in (g.node_name(node) or "").lower() for x in skip):
            continue
        attrs = prim["attributes"]
        if "POSITION" not in attrs:
            continue
        if skin is None or "JOINTS_0" not in attrs or "WEIGHTS_0" not in attrs:
            unskinned.append(g.node_name(node))
            continue
        P = g.accessor(attrs["POSITION"])
        idx = [x[0] for x in g.accessor(prim["indices"])] if "indices" in prim else list(range(len(P)))
        fp_vals = [float(x[0]) for x in g.accessor(attrs["_VICEPEDS_FP_HIDE"])] if (fp_filter != "all" and "_VICEPEDS_FP_HIDE" in attrs) else None

        tris = []
        for t in range(0, len(idx) - 2, 3):
            a, b, c = idx[t], idx[t + 1], idx[t + 2]
            if a == b or b == c or a == c:
                continue
            if fp_filter != "all":
                is_head = fp_vals is not None and ((fp_vals[a] >= 0.5) + (fp_vals[b] >= 0.5) + (fp_vals[c] >= 0.5)) >= 2
                if (fp_filter == "head" and not is_head) or (fp_filter == "body" and is_head):
                    continue
            tris.append((a, b, c))
        if not tris:
            continue

        N = g.accessor(attrs["NORMAL"]) if "NORMAL" in attrs else None
        UV = g.accessor(attrs["TEXCOORD_0"]) if "TEXCOORD_0" in attrs else [(0.0, 0.0)] * len(P)
        sets = [(g.accessor(attrs[f"JOINTS_{k}"]), g.accessor(attrs[f"WEIGHTS_{k}"])) for k in range(4)
                if f"JOINTS_{k}" in attrs and f"WEIGHTS_{k}" in attrs]
        names = [g.node_name(j) for j in skin["joints"]]
        ibm = g.accessor(skin["inverseBindMatrices"]) if "inverseBindMatrices" in skin else [tuple(trs((0, 0, 0), (0, 0, 0, 1), (1, 1, 1)))] * len(names)
        # a joint's matrix from the mesh's bind space to the rest pose the game draws it in
        jm = []
        for j, name in enumerate(names):
            if keep_shape:
                target = g.world_matrix(skin["joints"][j])
            elif name in rest:
                target = rest[name]
            else:
                target = g.world_matrix(skin["joints"][j])
            jm.append(mat_mul(target, list(ibm[j])))

        if fp_filter == "all":
            used_verts = list(range(len(P)))
            base = len(ch.positions)
            remap = None
        else:
            remap = {}
            used_verts = []
            for a, b, c in tris:
                for vi in (a, b, c):
                    if vi not in remap:
                        remap[vi] = len(ch.positions) + len(used_verts)
                        used_verts.append(vi)

        for i in used_verts:
            p = P[i]
            inf = {}
            for J, W in sets:
                for k in range(len(J[i])):
                    w = float(W[i][k])
                    if w > 0:
                        inf[J[i][k]] = inf.get(J[i][k], 0.0) + w
            total = sum(inf.values())
            if total <= 0:
                inf, total = {0: 1.0}, 1.0
            m = [0.0] * 16
            for j, w in inf.items():
                wj = w / total
                mj = jm[j]
                for e in range(16):
                    m[e] += wj * mj[e]
            ch.positions.append(to_game(mat_point(m, p)))
            n = mat_dir(m, N[i]) if N else (0.0, 1.0, 0.0)
            ln = math.sqrt(sum(c * c for c in n)) or 1.0
            ch.normals.append(to_game(tuple(c / ln for c in n)))
            ch.uvs.append((float(UV[i][0]), float(UV[i][1])))
            named = {}
            for j, w in inf.items():
                if names[j] not in rest:
                    missing.add(names[j])
                named[names[j]] = named.get(names[j], 0.0) + w / total
            ch.influences.append(sorted(named.items(), key=lambda x: -x[1]))

        if remap is None:
            for a, b, c in tris:
                ch.triangles.append((base + a, base + b, base + c))
        else:
            for a, b, c in tris:
                ch.triangles.append((remap[a], remap[b], remap[c]))

    if unskinned:
        raise ValueError(f"meshes without a skin (fit them in the importer first): {', '.join(unskinned[:6])}")
    if missing:
        raise ValueError(f"bones the game skeleton does not have: {', '.join(sorted(missing)[:10])}")
    if not ch.triangles:
        raise ValueError(f"{glb_path} has no skinned triangles" + (f" for fp_filter={fp_filter}" if fp_filter != "all" else ""))
    if whole and len(ch.positions) > MAX_VERTS:
        raise ValueError(f"{len(ch.positions):,} vertices; a part takes at most {MAX_VERTS:,}: reduce the model")
    return ch


def blank_character(bone):
    """One triangle of zero area at the origin: a part that draws nothing."""
    ch = Character()
    for _ in range(3):
        ch.positions.append((0.0, 0.0, 0.0))
        ch.normals.append((0.0, 0.0, 1.0))
        ch.uvs.append((0.0, 0.0))
        ch.influences.append([(bone, 1.0)])
    ch.triangles.append((0, 1, 2))
    return ch


# ---------- vertex streams ----------

def octahedral(n):
    """Format 0x29: the 10-bit octahedral form (bit 31 set); the bits above the fields are left 0."""
    x, y, z = n
    s = abs(x) + abs(y) + abs(z) or 1.0
    x, y, z = x / s, y / s, z / s
    if z < 0:
        x, y = (1 - abs(y)) * (1 if x >= 0 else -1), (1 - abs(x)) * (1 if y >= 0 else -1)
    fx = max(0, min(1023, round((x * 0.5 + 0.5) * 1023)))
    fy = max(0, min(1023, round((y * 0.5 + 0.5) * 1023)))
    return fx | fy << 10 | 1 << 31


def unorm1010102(v, w):
    f = [max(0, min(1023, round((c * 0.5 + 0.5) * 1023))) for c in v]
    return f[0] | f[1] << 10 | f[2] << 20 | (3 if w >= 0 else 0) << 30


def tangents(ch):
    """Per-vertex tangents from the first texture coordinates, and their handedness."""
    n = len(ch.positions)
    t1 = [[0.0, 0.0, 0.0] for _ in range(n)]
    t2 = [[0.0, 0.0, 0.0] for _ in range(n)]
    P, U = ch.positions, ch.uvs
    for a, b, c in ch.triangles:
        e1 = [P[b][k] - P[a][k] for k in range(3)]
        e2 = [P[c][k] - P[a][k] for k in range(3)]
        du1, dv1 = U[b][0] - U[a][0], U[b][1] - U[a][1]
        du2, dv2 = U[c][0] - U[a][0], U[c][1] - U[a][1]
        det = du1 * dv2 - du2 * dv1
        if abs(det) < 1e-12:
            continue
        r = 1.0 / det
        sd = [(dv2 * e1[k] - dv1 * e2[k]) * r for k in range(3)]
        td = [(du1 * e2[k] - du2 * e1[k]) * r for k in range(3)]
        for v in (a, b, c):
            for k in range(3):
                t1[v][k] += sd[k]
                t2[v][k] += td[k]
    out = []
    for i in range(n):
        nn = ch.normals[i]
        t = t1[i]
        d = sum(nn[k] * t[k] for k in range(3))
        t = [t[k] - nn[k] * d for k in range(3)]
        ln = math.sqrt(sum(c * c for c in t))
        if ln < 1e-8:
            # any direction across the normal
            a = (1.0, 0.0, 0.0) if abs(nn[0]) < 0.9 else (0.0, 1.0, 0.0)
            d = sum(nn[k] * a[k] for k in range(3))
            t = [a[k] - nn[k] * d for k in range(3)]
            ln = math.sqrt(sum(c * c for c in t))
        t = [c / ln for c in t]
        cr = (nn[1] * t[2] - nn[2] * t[1], nn[2] * t[0] - nn[0] * t[2], nn[0] * t[1] - nn[1] * t[0])
        w = 1.0 if sum(cr[k] * t2[i][k] for k in range(3)) >= 0 else -1.0
        out.append((t, w))
    return out


def quantize(points, order):
    """24/24/16-bit position fields over each axis's own range, as the game stores them (zdd.py's reader)."""
    axes = {0: (2, 1, 0), 1: (2, 0, 1), 2: (0, 1, 2)}[order]
    bits = (24, 24, 16)
    offs, scales = [], []
    for k in range(3):
        vals = [p[axes[k]] for p in points]
        lo, hi = min(vals), max(vals)
        offs.append(lo)
        scales.append((hi - lo) / ((1 << bits[k]) - 1) if hi > lo else 1.0)
    words = []
    for p in points:
        f = [min((1 << bits[k]) - 1, max(0, round((p[axes[k]] - offs[k]) / scales[k]))) for k in range(3)]
        a, b, c = f
        words.append((b & 0xFF) | (a & 0xFFFFFF) << 8 | ((b >> 8) & 0xFFFF) << 32 | (c & 0xFFFF) << 48)
    decoded = []
    for p in points:
        f = [min((1 << bits[k]) - 1, max(0, round((p[axes[k]] - offs[k]) / scales[k]))) for k in range(3)]
        q = [0.0] * 3
        for k in range(3):
            q[axes[k]] = f[k] * scales[k] + offs[k]
        decoded.append(tuple(q))
    return words, offs, scales, decoded


def skin_slots(inf, nslots, index):
    """Up to nslots (bone number, weight byte) pairs whose weights add up to 255."""
    inf = inf[:nslots]
    total = sum(w for b, w in inf) or 1.0
    raw = [w / total * 255 for b, w in inf]
    q = [int(x) for x in raw]
    for k in sorted(range(len(raw)), key=lambda k: -(raw[k] - q[k]))[:255 - sum(q)]:
        q[k] += 1
    pairs = [(index[b], q[k]) for k, (b, w) in enumerate(inf)]
    while len(pairs) < nslots:
        pairs.append((pairs[0][0], 0))
    return pairs


def most_common(r, gm, off, size):
    counts = {}
    for i in range(gm.nverts):
        v = bytes(r.d[gm.vd + off + size * i:gm.vd + off + size * (i + 1)])
        counts[v] = counts.get(v, 0) + 1
    return max(counts, key=counts.get) if counts else bytes(size)


def encode_streams(ch, r, gm, bone_index):
    """Every stream of the template geometry's declaration, for the character. Returns {slot: bytes} and the
    position header values (offsets, order, scales) and the positions as the game will decode them."""
    n = len(ch.positions)
    slots = {s: (off, size, fmt) for s, off, size, fmt in gm.slots}
    order = r.u32(gm.vd + 0x6C)
    out = {}
    tan = None
    skin_sets = [s for s in (16, 17) if s in slots]
    nslots = 4 * len(skin_sets)
    pairs = [skin_slots(ch.influences[i], nslots, bone_index) for i in range(n)]
    pos = None
    for s, (off, size, fmt) in slots.items():
        if s == 0:
            if (size, fmt) != (8, 0x10):
                raise ValueError(f"positions of format 0x{fmt:x}, size {size}: only packed ones are written")
            words, offs, scales, decoded = quantize(ch.positions, order)
            pos = (offs, order, scales, decoded)
            out[s] = b"".join(struct.pack("<Q", w) for w in words)
        elif s == 4:
            if (size, fmt) == (4, 0x29):
                out[s] = b"".join(struct.pack("<I", octahedral(v)) for v in ch.normals)
            elif (size, fmt) == (4, 0x18):
                out[s] = b"".join(struct.pack("<I", unorm1010102(v, 1.0)) for v in ch.normals)
            elif (size, fmt) == (12, 6):
                out[s] = b"".join(struct.pack("<3f", *v) for v in ch.normals)
            else:
                raise ValueError(f"normals of format 0x{fmt:x}, size {size}")
        elif s in (8, 9, 10, 11):
            if (size, fmt) != (4, 0x18):
                raise ValueError(f"tangents of format 0x{fmt:x}: only 0x18 is written")
            tan = tan or tangents(ch)
            out[s] = b"".join(struct.pack("<I", unorm1010102(t, w)) for t, w in tan)
        elif s in (16, 17):
            if (size, fmt) != (4, 0x1C):
                raise ValueError(f"weights of format 0x{fmt:x}")
            k0 = 4 * skin_sets.index(s)
            out[s] = b"".join(bytes(p[k0 + k][1] for k in range(4)) for p in pairs)
        elif s in (20, 21):
            k0 = 4 * (s - 20)
            if k0 >= nslots:
                raise ValueError("bone numbers without weights")
            if (size, fmt) == (16, 0x03):
                out[s] = b"".join(struct.pack("<4I", *(p[k0 + k][0] for k in range(4))) for p in pairs)
            elif (size, fmt) == (4, 0x1E):
                if len(bone_index) > 256:
                    raise ValueError("more than 256 bones in a part whose bone numbers are bytes")
                out[s] = b"".join(bytes(p[k0 + k][0] for k in range(4)) for p in pairs)
            else:
                raise ValueError(f"bone numbers of format 0x{fmt:x}, size {size}")
        elif s in (28, 29, 30, 31):
            if (size, fmt) == (4, 0x26):
                out[s] = b"".join(struct.pack("<2h", *(max(-32768, min(32767, round(c * 8192))) for c in uv)) for uv in ch.uvs)
            elif (size, fmt) == (8, 0x10):
                out[s] = b"".join(struct.pack("<2f", *uv) for uv in ch.uvs)
            else:
                raise ValueError(f"texture coordinates of format 0x{fmt:x}, size {size}")
        elif s == 26 and (size, fmt) == (4, 0x1C):
            # byte 0 is the vertex's cull region + 1 (a garment's hide lists switch regions off), 0 is none: no
            # garment can hide part of the character. Byte 1 is 0 in most of the game's parts as well.
            out[s] = b"\0\0" + most_common(r, gm, off, size)[2:]
            out[s] *= n
        else:
            # colours (24 and 25) and slot 33: not decoded; every vertex gets the template's most common value
            out[s] = most_common(r, gm, off, size) * n
    return out, pos


# ---------- meshlets ----------

def half_up(x):
    """The smallest half float >= x (x >= 0)."""
    h = struct.unpack("<H", struct.pack("<e", x))[0]
    while struct.unpack("<e", struct.pack("<H", h))[0] < x:
        h += 1
    return h


def morton(p, lo, span):
    code = 0
    q = [min(1023, max(0, int((p[k] - lo[k]) / span[k] * 1023))) for k in range(3)]
    for bit in range(10):
        for k in range(3):
            code |= ((q[k] >> bit) & 1) << (3 * bit + k)
    return code


def build_meshlets(triangles, decoded):
    """Meshlets of at most 128 vertices and 128 triangles, triangles taken in Morton order of their centres.
    Returns the buffer's bytes (padded to 16) and its counts."""
    lo = [min(p[k] for p in decoded) for k in range(3)]
    hi = [max(p[k] for p in decoded) for k in range(3)]
    span = [max(hi[k] - lo[k], 1e-6) for k in range(3)]
    order = sorted(triangles, key=lambda t: morton([sum(decoded[v][k] for v in t) / 3 for k in range(3)], lo, span))
    meshlets = []
    refs, local, tris = [], {}, []
    for t in order:
        new = [v for v in dict.fromkeys(t) if v not in local]
        if tris and (len(refs) + len(new) > MESHLET_VERTS or len(tris) >= MESHLET_TRIS):
            meshlets.append((refs, tris))
            refs, local, tris = [], {}, []
            new = list(dict.fromkeys(t))
        for v in new:
            local[v] = len(refs)
            refs.append(v)
        tris.append(tuple(local[v] for v in t))
    if tris:
        meshlets.append((refs, tris))
    if len(meshlets) >= 1 << 11:
        raise ValueError(f"{len(meshlets)} meshlets: a geometry takes at most 2,047")
    nt = sum(len(t) for _, t in meshlets)
    nr = sum(len(r) for r, _ in meshlets)
    out = bytearray(struct.pack("<HHII", len(meshlets), 0x8000, nt, nr))
    vpos = tpos = 0
    for refs, tris in meshlets:
        pts = [decoded[v] for v in refs]
        c = [(min(p[k] for p in pts) + max(p[k] for p in pts)) / 2 for k in range(3)]
        cell = [math.floor(c[k] * 16) for k in range(3)]
        if not all(-2048 <= x < 2048 for x in cell):
            raise ValueError("a meshlet more than 128 m from the part's origin")
        centre = [(cell[k] + 0.5) / 16 for k in range(3)]
        radius = max(math.dist(centre, p) for p in pts)
        a = (len(tris) - 1) << 7 | (len(refs) - 1)
        b = half_up(radius)
        cw = (cell[0] + 2048) | (cell[1] + 2048) << 12
        d = cell[2] + 2048
        out += struct.pack("<HHHHIHH", a, b, vpos & 0xFFFF, tpos & 0xFFFF, cw, d, 0)  # no normal cone
        vpos += len(refs)
        tpos += len(tris)
    for k, (refs, tris) in enumerate(meshlets):
        out += b"".join(struct.pack("<I", x | y << 7 | z << 14 | k << 21) for x, y, z in tris)
    for refs, tris in meshlets:
        out += b"".join(struct.pack("<H", v) for v in refs)
    used = len(out)
    out += bytes(-len(out) % 16)
    return bytes(out), used, len(meshlets), nt, nr


# ---------- the part ----------

def blocks(virt, phys):
    return (bool(virt & 0x7FFF0000) + bool(virt & 0xFFF0), bool(phys & 0xFFFF0000) + bool(phys & 0xFFF0))


def physical_size(need, template):
    """A physical length of at least `need` (a multiple of 16) taking as many memory blocks as `template`, with
    the data (the first `need` bytes) inside one block: the game maps a 64 KiB-multiple part and a remainder as
    two separate blocks, and nothing may lie across them."""
    big, rest = bool(template & 0xFFFF0000), bool(template & 0xFFF0)
    whole = -(-need // 0x10000) * 0x10000
    if big and rest:
        return whole + 16          # everything in the first block, 16 zero bytes in the second
    if rest and need <= 0xFFF0:
        return max(need, 16)       # the remainder block alone
    return whole


def aabb(points):
    lo = [min(p[k] for p in points) for k in range(3)]
    hi = [max(p[k] for p in points) for k in range(3)]
    return lo, hi


def tilted_boxes(r, dr):
    """Where a drawable keeps a box for each of its geometries (in the order of its levels and models): low corner, high
    corner and three axes, 0x50 bytes each. A corner is the least or most of axis . vertex; so in all 1,698 geometries of
    the player archive. The game squeezes what it draws from 15 m on into this box: a character that sticks out of the
    template's is drawn flat against its sides."""
    ext = r.v(dr + 0xB0)
    at = r.v(ext + 0x40) if ext is not None else None
    if at is None:
        raise ValueError("the drawable has no boxes")
    return at, r.u16(ext + 0x48)


def write_part(template, virt, ch, log=print, every_geometry=False, stretch=1.0):
    """Write `ch` into every geometry of the template part. A model of more than one geometry is taken only
    with `every_geometry` (meant for blanks: the character would otherwise be drawn once per geometry). STRETCH makes
    the distances at which the game turns to a simpler level that much longer (for characters taller than people)."""
    r = Res(template, virt)
    phys_len = len(template) - virt
    v = bytearray(template[:virt])
    ds = r.drawables()
    if not ds:
        raise ValueError("the template holds no drawable")
    # every geometry of every level of detail of every drawable
    geoms = []
    for dr, _ in ds:
        for lo in (0x50, 0x58, 0x60, 0x68):
            l = r.v(dr + lo)
            ms = r.models(l) if l is not None else None
            for m in ms or []:
                ga, gn = r.v(m + 8), r.u16(m + 0x36)
                if gn != 1 and not every_geometry:
                    raise ValueError(f"a model with {gn} geometries: only models of one are written")
                for i in range(gn):
                    geoms.append((dr, m, Geometry(r, r.v(ga + 8 * i))))
    # the physical block must hold only these buffers
    known = {}
    for dr, m, gm in geoms:
        known[gm.vb + 0x18] = ("vertices", gm)
        known[gm.ml + 0x18] = ("meshlets", gm)
    for o in range(0, virt - 7, 8):
        p = struct.unpack_from("<Q", template, o)[0]
        if PBASE <= p < PBASE + phys_len and o not in known:
            raise ValueError(f"a physical pointer at v0x{o:x} that is not a geometry's buffer")
    bones = ch.bones
    index = {b: i for i, b in enumerate(bones)}
    hashes = [joaat(b) for b in bones]
    if len(set(hashes)) != len(hashes):
        raise ValueError("two bone names with one hash")
    appended = bytearray()

    def append(data):
        at = len(v) + len(appended)
        at_aligned = (at + 15) & ~15
        appended.extend(bytes(at_aligned - at))
        appended.extend(data)
        return at_aligned

    new_buffers = {}   # template physical offset -> new bytes
    all_points = []
    done_models = {}
    for dr, m, gm in geoms:
        streams, (offs, order, scales, decoded) = encode_streams(ch, r, gm, index)
        n = len(ch.positions)
        all_points.extend(decoded)
        # vertex data: the header, then the streams in the template's order, tight
        old_slots = sorted(gm.slots, key=lambda x: x[1])
        start = old_slots[0][1]
        new_start = {}
        at = start
        for s, off, size, fmt in old_slots:
            new_start[s] = at
            at += size * n
        vlen = at
        header = bytearray(r.d[gm.vd:gm.vd + start])
        old_starts = sorted((off, s) for s, off, size, fmt in gm.slots)
        for w in range(min(24, start // 4)):
            word = struct.unpack_from("<I", header, 4 * w)[0]
            if w in (0, 23) or word == 0:
                continue
            o, code = (word >> 8) + 64, word & 0xFF
            s_old, slot = max(x for x in old_starts if x[0] <= o)
            k, rem = divmod(o - s_old, gm.nverts)
            if rem or k > 16:
                raise ValueError(f"vertex header word {w} (0x{word:08x}) does not follow the known rule")
            new = new_start[slot] + k * n - 64
            if not 0 <= new < 1 << 24:
                raise ValueError("vertex data too large for its header")
            struct.pack_into("<I", header, 4 * w, new << 8 | code)
        struct.pack_into("<3f", header, 0x60, *offs)
        struct.pack_into("<I", header, 0x6C, order)
        struct.pack_into("<3f", header, 0x70, *scales)
        vdata = bytes(header) + b"".join(streams[s] for s, *_ in old_slots)
        assert len(vdata) == vlen
        new_buffers[gm.vd - virt] = vdata
        # declaration: each stream's new start
        for s, *_ in old_slots:
            struct.pack_into("<I", v, gm.decl + 4 * s, new_start[s])
        # and its vertex count, above ten bits that hold (bytes a vertex) << 2 | 1: the game takes the count from
        # here, and draws vertices past it as garbage (seen in game; right in all 1,698 player geometries)
        word = r.u32(gm.decl + COUNT_AT)
        if word >> 10 != gm.nverts:
            raise ValueError(f"the declaration counts {word >> 10} vertices, the geometry has {gm.nverts}")
        struct.pack_into("<I", v, gm.decl + COUNT_AT, n << 10 | word & 0x3FF)
        # vertex buffer: its length in units of 4; the geometry repeats those eight bytes at +0x58
        if vlen % 4:
            raise ValueError("vertex data not a whole number of units")
        struct.pack_into("<I", v, gm.vb + 8, vlen // 4)
        if bytes(r.d[gm.g + 0x58:gm.g + 0x60]) == bytes(r.d[gm.vb + 8:gm.vb + 0x10]):
            v[gm.g + 0x58:gm.g + 0x60] = v[gm.vb + 8:gm.vb + 0x10]
        # meshlets
        mdata, mused, nm, nt, nr = build_meshlets(ch.triangles, decoded)
        new_buffers[gm.md - virt] = mdata
        struct.pack_into("<I", v, gm.ml + 8, len(mdata) // 4)
        struct.pack_into("<HHI", v, gm.mo + 8, nm, nt & 0xFFFF, nr << 8)
        if nt > 0xFFFF:
            raise ValueError(f"{nt:,} triangles: a geometry takes at most 65,535")
        # the model's bounds, (x, y, z, x) twice (the vertex buffer's +0x28 is a handle object, not bounds)
        lo, hi = aabb(decoded)
        mb = r.v(m + 0x18)
        if mb is not None:
            struct.pack_into("<4f4f", v, mb, *lo, lo[0], *hi, hi[0])
        # the bone list: joaat hashes in rising order; the count in the model and its geometry
        if m not in done_models:
            old_n = r.u16(m + 0x14)
            lst = r.v(m + 0x28)
            data = struct.pack(f"<{len(hashes)}I", *sorted(hashes))
            if lst is not None and len(hashes) <= old_n:
                v[lst:lst + len(data)] = data
            else:
                at = append(data)
                struct.pack_into("<Q", v, m + 0x28, VBASE + at)
            struct.pack_into("<H", v, m + 0x14, len(hashes))
            if r.d[m + 0x30] != old_n & 0xFF:
                raise ValueError("the model's second bone count is not its bone count")
            v[m + 0x30] = len(hashes) & 0xFF  # the count again (so in all 9,479 models looked at)
            done_models[m] = True
        struct.pack_into("<I", v, gm.g + 0x2C, len(hashes))
        log(f"  geometry at v0x{gm.g:x}: {n:,} vertices, {nt:,} triangles, {nm} meshlets, {len(hashes)} bones; "
            f"vertex data {vlen:,} bytes, meshlets {mused:,}")
    # the drawables' bounds, 1 m higher than the vertices (as in every part of the player archive): a sphere
    # around the box, then the box
    lo, hi = aabb(all_points)
    lo[2] += 1.0
    hi[2] += 1.0
    centre = [(lo[k] + hi[k]) / 2 for k in range(3)]
    radius = math.dist(lo, hi) / 2
    for dr, _ in ds:
        boxes, count = tilted_boxes(r, dr)
        if count != sum(1 for d, *_ in geoms if d == dr):
            raise ValueError("the drawable has another number of boxes than geometries")
        for k in range(count):  # the axes are the plain ones: any three at right angles will do
            struct.pack_into("<20f", v, boxes + 0x50 * k, *aabb(all_points)[0], 0.0, *aabb(all_points)[1], 0.0,
                             1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0)
        for k in range(4):
            far = struct.unpack_from("<f", template, dr + 0x70 + 4 * k)[0]
            if far < 9000:  # 9998: never
                struct.pack_into("<f", v, dr + 0x70 + 4 * k, min(far * stretch, 9000.0))
        struct.pack_into("<4f", v, dr + 0x20, *centre, radius)
        struct.pack_into("<3f", v, dr + 0x30, *lo)
        struct.pack_into("<3f", v, dr + 0x40, *hi)
    # the virtual block grows by what was appended (never past one memory block)
    v += appended
    v += bytes(-len(v) % 16)
    if blocks(len(v), 0)[0] != blocks(virt, 0)[0]:
        raise ValueError("the virtual block would take another memory block")
    # the physical block: the new buffers in the template's order, each at 16 bytes
    phys = bytearray()
    for old in sorted(new_buffers):
        phys += bytes(-len(phys) % 16)
        new_at = len(phys)
        phys += new_buffers[old]
        for o, (kind, gm) in known.items():
            if struct.unpack_from("<Q", template, o)[0] - PBASE == old:
                struct.pack_into("<Q", v, o, PBASE + new_at)
    phys += bytes(-len(phys) % 16)
    size = physical_size(len(phys), phys_len)
    phys += bytes(size - len(phys))
    if blocks(len(v), len(phys)) != blocks(virt, phys_len):
        raise ValueError(f"memory blocks {blocks(len(v), len(phys))} instead of {blocks(virt, phys_len)}")
    check_part(bytes(v), bytes(phys), template, virt, ch)
    return bytes(v), bytes(phys)


def check_part(virtual, physical, template, virt, ch):
    """Read the written part back as the game's layout says, and refuse it unless it holds what was written:
    the template's drawables and models, every geometry with the character's vertex and triangle counts,
    every buffer inside one memory block."""
    r = Res(virtual + physical, len(virtual))
    t = Res(template, virt)
    if len(r.drawables()) != len(t.drawables()):
        raise ValueError(f"written part: {len(r.drawables())} drawables, the template has {len(t.drawables())}")
    big = len(physical) & 0xFFFF0000
    n = 0
    want = aabb(ch.positions)
    for (dr, ms), (tdr, tms) in zip(r.drawables(), t.drawables()):
        boxes, count = tilted_boxes(r, dr)
        for k in range(count):
            f = struct.unpack_from("<20f", virtual, boxes + 0x50 * k)
            for axis in range(3):
                at = [sum(f[8 + 4 * axis + j] * p[j] for j in range(3)) for p in ch.positions]
                if abs(min(at) - f[axis]) > 0.01 or abs(max(at) - f[4 + axis]) > 0.01:
                    raise ValueError(f"written part: box {k} doesn't hold the character ({want})")
        if len(ms) != len(tms):
            raise ValueError("written part: another number of models")
        for lo in (0x50, 0x58, 0x60, 0x68):
            l = r.v(dr + lo)
            for m in (r.models(l) if l is not None else None) or []:
              for i in range(r.u16(m + 0x36)):
                gm = Geometry(r, r.v(r.v(m + 8) + 8 * i))
                n += 1
                if virtual[m + 0x30] != r.u16(m + 0x14) & 0xFF:
                    raise ValueError("written part: the model's two bone counts differ")
                if gm.nverts != len(ch.positions) or gm.ntris != len(ch.triangles):
                    raise ValueError(f"written part: a geometry reads {gm.nverts} vertices, {gm.ntris} triangles")
                if r.u32(gm.decl + COUNT_AT) >> 10 != gm.nverts:
                    raise ValueError("written part: the declaration's vertex count is not the geometry's")
                for at, length in ((gm.vd - len(virtual), gm.vlen), (gm.md - len(virtual), gm.mlen)):
                    if big and at < big < at + length:
                        raise ValueError("written part: a buffer lies across two memory blocks")
    return n


def sized(virtual, physical):
    """A sized resource file for vicerpf's mod pack: VRES, version 1, the two sizes, the two blocks."""
    return b"VRES" + struct.pack("<III", 1, len(virtual), len(physical)) + virtual + physical


# ---------- the head's per-vertex face data (.zfid) ----------

def write_zfid(template, nverts):
    """The template's zfid for `nverts` vertices, every vertex's offset zero: the header's offsets are set to
    0 and every packed field to 0 (the template's scales are kept)."""
    virt = 240
    v = bytearray(template[:virt])
    obj = 0x70
    count = 8 + 2 * nverts
    old_count = struct.unpack_from("<I", v, obj + 8)[0]
    words = list(struct.unpack_from("<8I", template, virt))
    if words[0] != 1 or (old_count - 8) % 2:
        raise ValueError("not a zfid of the known form")
    words[1:4] = [0, 0, 0]
    phys = struct.pack("<8I", *words) + bytes(8 * nverts)
    phys += bytes(-len(phys) % 16)
    struct.pack_into("<I", v, obj + 8, count)
    old_phys = len(template) - virt
    size = physical_size(len(phys), old_phys)
    phys += bytes(size - len(phys))
    return bytes(v), phys


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("part")
    p.add_argument("glb")
    p.add_argument("template")
    p.add_argument("virtual", type=lambda x: int(x, 0))
    p.add_argument("out")
    p.add_argument("--skeleton", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "importer", "data", "skeleton_male.json"))
    p.add_argument("--keep-shape", action="store_true")
    p.add_argument("--blank", action="store_true")
    p.add_argument("--only", help="only meshes whose node name holds this text")
    p.add_argument("--fp-filter", choices=("all", "body", "head"), default="all", help="filter vertices by _VICEPEDS_FP_HIDE")
    z = sub.add_parser("zfid")
    z.add_argument("template")
    z.add_argument("verts", type=int)
    z.add_argument("out")
    a = ap.parse_args()
    if a.cmd == "part":
        rest = game_rest(a.skeleton)
        ch = blank_character("SKEL_ROOT") if a.blank else load_character(a.glb, rest, a.keep_shape, a.only, fp_filter=a.fp_filter)
        print(f"{a.glb if not a.blank else 'blank'}: {len(ch.positions):,} vertices, {len(ch.triangles):,} triangles, {len(ch.bones)} bones")
        virt, phys = write_part(open(a.template, "rb").read(), a.virtual, ch)
    else:
        virt, phys = write_zfid(open(a.template, "rb").read(), a.verts)
    open(a.out, "wb").write(sized(virt, phys))
    print(f"wrote {a.out}: virtual {len(virt):,} bytes, physical {len(phys):,}")


if __name__ == "__main__":
    main()
