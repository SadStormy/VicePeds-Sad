"""Combine a character's textures into one colour image and one surface (normal) image, and move its texture
coordinates to match, so that a part with a single colour image can show all of them.

    python atlas.py <character.glb> <out folder>

Writes colour.png, normal.png (2048 x 2048, the game's convention) and atlas.glb (the same model with the new
coordinates, for build.py --textures). Needs Pillow, so run it without -I, and only on your own files.

The game's normal maps have green pointing down the image (DirectX); glTF's point up. Measured: for a map of real
bumps dR/dy and dG/dx agree in the first and are opposite in the second; that test decides here for each map.
"""
import argparse
import array
import io
import json
import math
import os
import struct
import sys

from PIL import Image

SIZE = 2048
PAD = 8  # pixels round each tile that repeat its edge, so smaller levels don't mix neighbours
SKIP = "eyelash,teeth,tongue"  # as build.py's
NUMBER = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}  # glTF's number types


def green_points_down(im):
    """+ for DirectX, - for OpenGL, near 0 for a flat map or one that isn't of bumps."""
    im = im.convert("RGB")
    if max(im.size) > 1024:
        im = im.reduce(math.ceil(max(im.size) / 1024))
    w, h = im.size
    r, g = im.getchannel(0).tobytes(), im.getchannel(1).tobytes()
    s = a = b = 0
    for y in range(2, h - 2, 2):
        for x in range(2, w - 2, 2):
            i = y * w + x
            u, v = r[i + w] - r[i - w], g[i + 1] - g[i - 1]
            if abs(u) < 90 and abs(v) < 90:
                s, a, b = s + u * v, a + u * u, b + v * v
    return s / math.sqrt(a * b) if a and b else 0.0


def opaque(im):
    """The image without transparency: see-through pixels (hair cards) get the average colour of the solid ones."""
    if im.mode not in ("RGBA", "LA", "P"):
        return im.convert("RGB")
    im = im.convert("RGBA")
    alpha = im.getchannel("A")
    if alpha.getextrema()[0] == 255:
        return im.convert("RGB")
    solid = alpha.point(lambda a: 255 if a > 200 else 0)
    n = solid.histogram()[255] or 1
    mean = tuple(sum(i * c for i, c in enumerate(im.getchannel(k).histogram(solid))) // n for k in range(3))
    out = Image.new("RGB", im.size, mean)
    out.paste(im.convert("RGB"), (0, 0), alpha)
    return out


REGIONS = {"full": [(0, 0, SIZE)],  # Jason and Lucia share the two images when both are in: top for him, bottom for her
           "top": [(0, 0, SIZE // 2), (SIZE // 2, 0, SIZE // 2)],
           "bottom": [(0, SIZE // 2, SIZE // 2), (SIZE // 2, SIZE // 2, SIZE // 2)]}
REGION = "full"


def place(sizes):
    """Corner of each square tile (powers of two, largest first) in the atlas, or None when they don't fit."""
    free, out = list(REGIONS[REGION]), {}
    for key, size in sorted(sizes.items(), key=lambda kv: -kv[1]):
        fit = [f for f in free if f[2] >= size]
        if not fit:
            return None
        x, y, s = min(fit, key=lambda f: (f[2], f[1], f[0]))
        free.remove((x, y, s))
        while s > size:
            s //= 2
            free += [(x + s, y, s), (x, y + s, s), (x + s, y + s, s)]
        out[key] = (x, y)
    return out


SHINE_PROFILES = ("rage9_pbr", "roughness_metal_ao", "specular_gloss_ao")


def pack_shine_tile(rough_val, metal_val, spec_val, mr_im=None, profile="rage9_pbr"):
    """Build a per-tile RGB shine/material image for GTA VI's _0x9D1000D8 slot.
    glTF metallicRoughnessTexture stores roughness in G, metallic in B (and optional AO in R).
    Profiles allow 1-flag recalibration once material_probe.py checks the game's shine store."""
    clamp = lambda v: max(0, min(255, round(v * 255)))
    if mr_im is not None:
        rgb = mr_im.convert("RGB")
        r_ch, g_ch, b_ch = rgb.split()
        rough_ch = g_ch.point(lambda v: clamp((v / 255.0) * rough_val))
        metal_ch = b_ch.point(lambda v: clamp((v / 255.0) * metal_val))
        ao_ch = r_ch
        gloss_ch = rough_ch.point(lambda v: 255 - v)
        spec_ch = metal_ch.point(lambda v: max(clamp(spec_val * 0.5), v))
    else:
        rough_px = clamp(rough_val)
        gloss_px = 255 - rough_px
        metal_px = clamp(metal_val)
        spec_px = clamp(max(spec_val, metal_val))
        if profile == "roughness_metal_ao":
            return Image.new("RGB", (64, 64), (rough_px, metal_px, 255))
        if profile == "specular_gloss_ao":
            return Image.new("RGB", (64, 64), (spec_px, gloss_px, 255))
        return Image.new("RGB", (64, 64), (gloss_px, metal_px, spec_px))

    if profile == "roughness_metal_ao":
        return Image.merge("RGB", (rough_ch, metal_ch, ao_ch))
    if profile == "specular_gloss_ao":
        return Image.merge("RGB", (spec_ch, gloss_ch, ao_ch))
    return Image.merge("RGB", (gloss_ch, metal_ch, spec_ch))


def read_cs_meta(doc):
    for node in doc.get("nodes", ()):
        cs = (node.get("extras") or {}).get("characterswap")
        if isinstance(cs, dict):
            return cs
    return {}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("glb")
    ap.add_argument("out")
    ap.add_argument("--skip", default=SKIP)
    ap.add_argument("--region", choices=sorted(REGIONS), default="full", help="the part of the two images to use")
    ap.add_argument("--shine-profile", choices=SHINE_PROFILES, default="rage9_pbr", help="channel layout for shine.png (_0x9D1000D8)")
    a = ap.parse_args()
    global REGION
    REGION = a.region
    data = open(a.glb, "rb").read()
    if data[:4] != b"glTF":
        raise SystemExit("that isn't a .glb file")
    length = struct.unpack_from("<I", data, 12)[0]
    doc = json.loads(data[20:20 + length])
    start = 20 + length + 8
    skip = tuple(s for s in a.skip.split(",") if s)
    cs_meta = read_cs_meta(doc)
    mat_presets = cs_meta.get("materials") if isinstance(cs_meta.get("materials"), dict) else {}

    binary = bytearray(data[start:])

    def elements(index):
        """An accessor's elements as bytes, its number type and how many numbers each holds."""
        acc = doc["accessors"][index]
        if "sparse" in acc or "bufferView" not in acc:
            raise SystemExit("the model's numbers are stored in a way this can't read: export it from the importer")
        view = doc["bufferViews"][acc["bufferView"]]
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[acc["type"]]
        size = width * struct.calcsize(NUMBER[acc["componentType"]])
        at, stride = view.get("byteOffset", 0) + acc.get("byteOffset", 0), view.get("byteStride") or size
        return [bytes(binary[at + stride * i:at + stride * i + size]) for i in range(acc["count"])], acc, width

    def numbers(index):
        """An accessor's numbers in one list, whole-number ones that stand for fractions as fractions."""
        got, acc, width = elements(index)
        out = array.array(NUMBER[acc["componentType"]], b"".join(got))
        if acc.get("normalized"):
            most = {5120: 127, 5121: 255, 5122: 32767, 5123: 65535}[acc["componentType"]]
            out = [x / most for x in out]
        return list(out)

    def add(raw, like, count):
        """RAW as a new accessor described as LIKE; its number."""
        binary.extend(bytes(-len(binary) % 4))
        doc["bufferViews"].append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(raw)})
        binary.extend(raw)
        acc = {k: v for k, v in like.items() if k in ("componentType", "type", "normalized", "min", "max")}
        doc["accessors"].append({**acc, "bufferView": len(doc["bufferViews"]) - 1, "count": count})
        return len(doc["accessors"]) - 1

    def image(ref):
        if ref is None:
            return None
        view = doc["bufferViews"][doc["images"][doc["textures"][ref["index"]]["source"]]["bufferView"]]
        at = view.get("byteOffset", 0)
        im = Image.open(io.BytesIO(bytes(binary[at:at + view["byteLength"]])))
        im.load()
        return im

    # every mesh that is kept, grouped by the look and material preset it has
    tiles, meshes, seen = {}, [], set()
    carriers_used = set()
    max_emissive = 0.0
    for node in doc["nodes"]:
        if "mesh" not in node or any(s in node.get("name", "").lower() for s in skip):
            continue
        for prim in doc["meshes"][node["mesh"]]["primitives"]:
            if prim.get("mode", 4) != 4 or "POSITION" not in prim["attributes"]:
                continue
            # every corner of every triangle becomes a vertex of its own, in numbers no other mesh uses (build.py joins
            # equal ones again): corners that share a vertex may land in different repeats of the texture
            if id(prim) not in seen:
                seen.add(id(prim))
                order = [int(x) for x in numbers(prim["indices"])] if "indices" in prim else None
                prim.pop("indices", None)
                prim.pop("targets", None)
                for name, index in list(prim["attributes"].items()):
                    got, acc, _ = elements(index)
                    got = [got[k] for k in order] if order else got
                    prim["attributes"][name] = add(b"".join(got), acc, len(got))
            else:
                continue  # a mesh used twice: done
            mat = doc["materials"][prim["material"]] if "material" in prim else {}
            mat_name = mat.get("name") or node.get("name") or ""
            preset = mat_presets.get(mat_name) or mat_presets.get(node.get("name", "")) or {}
            pbr = mat.get("pbrMetallicRoughness", {})
            colour, normal = pbr.get("baseColorTexture"), mat.get("normalTexture")
            mr_tex = pbr.get("metallicRoughnessTexture")
            em_tex = mat.get("emissiveTexture")
            factor = tuple(pbr.get("baseColorFactor", (1, 1, 1, 1))[:3])
            rough = float(preset.get("roughness", pbr.get("roughnessFactor", 0.85)))
            metal = float(preset.get("metalness", pbr.get("metallicFactor", 0.0)))
            spec = float(preset.get("specular", 0.25))
            emissive = float(preset.get("emissive", 0.0))
            if emissive <= 0 and (em_tex or any(v > 0.1 for v in mat.get("emissiveFactor", (0, 0, 0)))):
                emissive = 1.0
            preset_id = preset.get("preset", "cloth")
            carrier = preset.get("carrier", "opaque_pbr")
            carriers_used.add(carrier)
            max_emissive = max(max_emissive, emissive)

            key = (
                doc["textures"][colour["index"]]["source"] if colour else None,
                doc["textures"][normal["index"]]["source"] if normal else None,
                doc["textures"][mr_tex["index"]]["source"] if mr_tex else None,
                doc["textures"][em_tex["index"]]["source"] if em_tex else None,
                factor,
                round(rough, 2),
                round(metal, 2),
                round(spec, 2),
                round(emissive, 2),
                preset_id,
            )
            p = numbers(prim["attributes"]["POSITION"])
            area = 0.0
            for i in range(0, len(p) - 8, 9):
                u = [p[i + 3 + k] - p[i + k] for k in range(3)]
                v = [p[i + 6 + k] - p[i + k] for k in range(3)]
                area += math.hypot(u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]) / 2
            t = tiles.setdefault(key, {
                "name": mat_name or node.get("name", "?"),
                "colour": image(colour),
                "normal": image(normal),
                "mr": image(mr_tex),
                "emissive_im": image(em_tex),
                "emissive_factor": tuple(mat.get("emissiveFactor", (1, 1, 1))[:3]),
                "factor": factor,
                "rough": rough,
                "metal": metal,
                "spec": spec,
                "emissive": emissive,
                "preset": preset_id,
                "carrier": carrier,
                "worth": 0.0,
            })
            name = node.get("name", "").lower()
            t["worth"] += area * (8 if "head" in name or "face" in name else 0.15 if "hair" in name else 1)
            uv = prim["attributes"].get(f"TEXCOORD_{(colour or normal or {}).get('texCoord', 0)}")
            uv = numbers(uv) if uv is not None else [0.5, 0.5] * (len(p) // 3)
            move = (colour or {}).get("extensions", {}).get("KHR_texture_transform")
            if move:
                (ox, oy), (sx, sy), turn = move.get("offset", (0, 0)), move.get("scale", (1, 1)), move.get("rotation", 0)
                c, s = math.cos(turn), math.sin(turn)
                for i in range(0, len(uv), 2):
                    u, v = uv[i] * sx, uv[i + 1] * sy
                    uv[i], uv[i + 1] = c * u + s * v + ox, -s * u + c * v + oy
            meshes.append((key, uv, prim))
    if not tiles:
        raise SystemExit("the model has no meshes to draw")

    # sizes: each texture's own, then the one worth least per pixel is halved until they all fit, then each takes
    # the room that is left
    sizes, own = {}, {}
    for key, t in tiles.items():
        side = max(t["colour"].size) if t["colour"] else 64
        sizes[key] = own[key] = min(1024, 1 << max(6, round(math.log2(side))))
    while (corners := place(sizes)) is None:
        worst = min((k for k in sizes if sizes[k] > 32), key=lambda k: tiles[k]["worth"] / sizes[k] ** 2, default=None)
        if worst is None:
            raise SystemExit(f"the model has too many different materials ({len(sizes)}): merge some of them")
        sizes[worst] //= 2
    grown = True
    while grown:
        grown = False
        for key in sorted(sizes, key=lambda k: -tiles[k]["worth"] / sizes[k] ** 2):
            if sizes[key] < own[key] and (at := place({**sizes, key: 2 * sizes[key]})):
                sizes[key], corners, grown = 2 * sizes[key], at, True
                break

    colour_out = Image.new("RGB", (SIZE, SIZE), (128, 128, 128))
    normal_out = Image.new("RGB", (SIZE, SIZE), (128, 128, 255))
    shine_out = Image.new("RGB", (SIZE, SIZE), (38, 0, 51))  # matte cloth default

    def put(out, im, key):
        (x, y), size, inner = corners[key], sizes[key], sizes[key] - 2 * PAD
        im = im.resize((inner, inner), Image.Resampling.LANCZOS)
        tile = Image.new("RGB", (size, size))
        for dx, w, sx in ((0, PAD, 0), (PAD, inner, None), (PAD + inner, PAD, inner - 1)):
            for dy, h, sy in ((0, PAD, 0), (PAD, inner, None), (PAD + inner, PAD, inner - 1)):
                box = (0 if sx is None else sx, 0 if sy is None else sy, inner if sx is None else sx + 1, inner if sy is None else sy + 1)
                tile.paste(im.crop(box).resize((w, h), Image.Resampling.NEAREST), (dx, dy))
        out.paste(tile, (x, y))

    tile_report = []
    for key, t in tiles.items():
        f = t["factor"]
        im = opaque(t["colour"]) if t["colour"] else Image.new("RGB", (64, 64), (255, 255, 255))
        if f != (1, 1, 1):  # the factor is linear light, the image isn't
            im = Image.merge("RGB", [c.point(lambda v, m=m: round(v * m ** (1 / 2.2))) for c, m in zip(im.split(), f)])
        if t["emissive"] > 0:
            # Lift emissive tiles toward self-lit colour so they pop even under dark lighting.
            em = t["emissive_im"].convert("RGB").resize(im.size, Image.Resampling.LANCZOS) if t["emissive_im"] else im
            boost = min(1.0, t["emissive"] * 0.45)
            im = Image.blend(im, em, boost)
        put(colour_out, im, key)

        shine_tile = pack_shine_tile(t["rough"], t["metal"], t["spec"], t["mr"], profile=a.shine_profile)
        put(shine_out, shine_tile, key)

        kind = "flat"
        if t["normal"]:
            way = green_points_down(t["normal"])
            nm = t["normal"].convert("RGB")
            if abs(way) < 0.08:
                kind = f"flat (the model's map reads as noise, {way:+.2f})"
            else:
                r, g, b = nm.split()
                if way < 0:
                    g = g.point(lambda v: 255 - v)
                put(normal_out, Image.merge("RGB", (r, g, b)), key)
                kind = f"{'green turned round' if way < 0 else 'as it is'} ({way:+.2f})"
        tile_report.append({
            "name": t["name"],
            "preset": t["preset"],
            "carrier": t["carrier"],
            "roughness": round(t["rough"], 3),
            "metalness": round(t["metal"], 3),
            "specular": round(t["spec"], 3),
            "emissive": round(t["emissive"], 3),
            "size": sizes[key],
            "at": list(corners[key]),
        })
        print(f"  {t['name']} [{t['preset']}]: {sizes[key]} at {corners[key]}, surface {kind}")

    # texture coordinates into the tiles
    outside = 0
    for key, uv, prim in meshes:
        (x, y), inner = corners[key], sizes[key] - 2 * PAD
        for i in range(0, len(uv) - 5, 6):
            su, sv = (math.floor(min(uv[i + k], uv[i + k + 2], uv[i + k + 4]) + 1e-4) for k in (0, 1))
            for k in (0, 2, 4):
                u, v = uv[i + k] - su, uv[i + k + 1] - sv
                outside += not (-0.01 <= u <= 1.01 and -0.01 <= v <= 1.01)
                uv[i + k] = (x + PAD + min(1.0, max(0.0, u)) * inner) / SIZE
                uv[i + k + 1] = (y + PAD + min(1.0, max(0.0, v)) * inner) / SIZE
        prim["attributes"]["TEXCOORD_0"] = add(array.array("f", uv).tobytes(), {"componentType": 5126, "type": "VEC2"}, len(uv) // 2)
    if outside:
        print(f"  {outside} corners of triangles that repeat a texture were cut at its edge")
    os.makedirs(a.out, exist_ok=True)
    colour_out.save(os.path.join(a.out, "colour.png"))
    normal_out.save(os.path.join(a.out, "normal.png"))
    shine_out.save(os.path.join(a.out, "shine.png"))
    with open(os.path.join(a.out, "atlas_meta.json"), "w", encoding="utf-8") as mf:
        json.dump({
            "shine_profile": a.shine_profile,
            "region": a.region,
            "max_emissive": round(max_emissive, 3),
            "carriers": sorted(carriers_used),
            "tiles": tile_report,
        }, mf, indent=2)
    binary.extend(bytes(-len(binary) % 4))
    doc["buffers"] = [{"byteLength": len(binary)}]
    text = json.dumps(doc, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    with open(os.path.join(a.out, "atlas.glb"), "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(binary)))
        f.write(struct.pack("<I4s", len(text), b"JSON") + text + struct.pack("<I4s", len(binary), b"BIN\0") + binary)
    print(f"{len(tiles)} textures combined in {a.out} (colour + normal + shine)", file=sys.stderr)


if __name__ == "__main__":
    main()
