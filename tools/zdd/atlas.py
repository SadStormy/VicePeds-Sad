"""Combine a character's textures into colour (RGB or RGBA with alpha preservation), normal, PBR shine,
optional emissive, and optional material_mask atlases, and move texture coordinates to match.

    python atlas.py <character.glb> <out folder>

Writes colour.png, normal.png, shine.png (2048 x 2048), optional emissive.png & material_mask.png,
atlas_meta.json (Alpha, Skin SSS, Emissive, and Cel Shading summary), and atlas.glb (for build.py --textures).
Needs Pillow, so run it without -I, and only on your own files.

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

from PIL import Image, ImageChops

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


def preserve_alpha_bleed(im, alpha_factor=1.0, alpha_mode="MASK", cutoff=0.5):
    """Keep real RGBA alpha for MASK/BLEND materials while dilating solid RGB into transparent pixels
    so mipmaps and BC3 compression never create dark halos around hair/foliage cutouts."""
    rgba = im.convert("RGBA")
    alpha = rgba.getchannel("A")
    if alpha_factor < 0.999:
        alpha = alpha.point(lambda a: max(0, min(255, round(a * alpha_factor))))
    if alpha_mode == "MASK":
        # Keep smooth anti-aliased fringe around cutoff while clamping deep transparent pixels to 0.
        lo = max(0, round((cutoff - 0.12) * 255))
        hi = min(255, round((cutoff + 0.12) * 255))
        span = max(1, hi - lo)
        alpha = alpha.point(lambda a: 0 if a <= lo else (255 if a >= hi else round((a - lo) * 255 / span)))
    solid = alpha.point(lambda a: 255 if a > 128 else 0)
    n = solid.histogram()[255] or 1
    mean = tuple(sum(i * c for i, c in enumerate(rgba.getchannel(k).histogram(solid))) // n for k in range(3))
    rgb = Image.new("RGB", rgba.size, mean)
    rgb.paste(rgba.convert("RGB"), (0, 0), alpha)
    r, g, b = rgb.split()
    return Image.merge("RGBA", (r, g, b, alpha))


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


def pack_shine_tile(rough_val, metal_val, spec_val, mr_im=None, profile="rage9_pbr", ao_im=None, ao_strength=1.0, clearcoat=0.0):
    """Build a per-tile RGB shine/material image for GTA VI's _0x9D1000D8 slot.
    glTF metallicRoughnessTexture stores roughness in G, metallic in B (and optional AO in R).
    Optional standalone ao_im, ao_strength, and clearcoat modulate gloss/specular/AO channels.
    Profiles allow 1-flag recalibration once material_probe.py checks the game's shine store."""
    clamp = lambda v: max(0, min(255, round(v * 255)))
    cc = max(0.0, min(1.0, float(clearcoat or 0.0)))
    ao_str = max(0.0, min(1.0, float(ao_strength if ao_strength is not None else 1.0)))
    eff_rough = max(0.02, min(1.0, float(rough_val) * (1.0 - cc * 0.28)))
    eff_spec = max(0.0, min(1.0, max(float(spec_val), cc * 0.65)))
    if mr_im is not None:
        rgb = mr_im.convert("RGB")
        r_ch, g_ch, b_ch = rgb.split()
        rough_ch = g_ch.point(lambda v: clamp((v / 255.0) * eff_rough))
        metal_ch = b_ch.point(lambda v: clamp((v / 255.0) * metal_val))
        raw_ao = ao_im.convert("L").resize(rgb.size, Image.Resampling.LANCZOS) if ao_im is not None else r_ch
        ao_ch = raw_ao.point(lambda v: clamp((1.0 - ao_str) + (v / 255.0) * ao_str))
        gloss_ch = rough_ch.point(lambda v: 255 - v)
        spec_ch = metal_ch.point(lambda v: max(clamp(eff_spec * 0.5), v))
    elif ao_im is not None:
        raw_ao = ao_im.convert("L")
        sz = raw_ao.size
        ao_ch = raw_ao.point(lambda v: clamp((1.0 - ao_str) + (v / 255.0) * ao_str))
        rough_px = clamp(eff_rough)
        gloss_px = 255 - rough_px
        metal_px = clamp(metal_val)
        spec_px = clamp(max(eff_spec, metal_val))
        rough_ch = Image.new("L", sz, rough_px)
        gloss_ch = Image.new("L", sz, gloss_px)
        metal_ch = Image.new("L", sz, metal_px)
        spec_ch = ao_ch.point(lambda v: max(0, min(255, round(spec_px * (0.65 + 0.35 * (v / 255.0))))))
    else:
        rough_px = clamp(eff_rough)
        gloss_px = 255 - rough_px
        metal_px = clamp(metal_val)
        spec_px = clamp(max(eff_spec, metal_val))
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
    has_alpha = False
    alpha_mode_overall = "OPAQUE"
    min_opacity = 1.0
    alpha_cutoff_overall = 0.5
    max_sss = 0.0
    sss_radius_overall = 0.5
    sss_tint_overall = [1.0, 0.36, 0.22]
    max_emissive = 0.0
    emissive_color_overall = [1.0, 1.0, 1.0]
    has_cel = False
    has_hybrid = False
    has_pbr_non_cel = False
    cel_bands_overall = 3.0
    cel_smooth_overall = 0.08
    cel_rim_overall = 0.0
    cel_outline_overall = 0.0
    cel_shadow_overall = [0.80, 0.76, 0.92]
    cel_rim_color_overall = [1.0, 0.96, 0.92]
    cel_outline_color_overall = [0.06, 0.05, 0.08]
    pbr_specular_overall = 0.20
    ao_strength_overall = 1.0
    clearcoat_overall = 0.0

    for node in doc["nodes"]:
        if "mesh" not in node or any(s in node.get("name", "").lower() for s in skip):
            continue
        for prim in doc["meshes"][node["mesh"]]["primitives"]:
            if prim.get("mode", 4) != 4 or "POSITION" not in prim["attributes"]:
                continue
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
            preset = (
                mat_presets.get(mat_name)
                or mat_presets.get(node.get("name", ""))
                or (mat.get("extras") or {}).get("vpMaterial")
                or {}
            )
            pbr = mat.get("pbrMetallicRoughness", {})
            colour, normal = pbr.get("baseColorTexture"), mat.get("normalTexture")
            mr_tex = pbr.get("metallicRoughnessTexture")
            ao_tex = mat.get("occlusionTexture")
            em_tex = mat.get("emissiveTexture")
            bc = pbr.get("baseColorFactor", (1, 1, 1, 1))
            factor = tuple(bc[:3])
            opacity = float(preset.get("opacity", bc[3] if len(bc) > 3 else 1.0))
            alpha_mode = str(preset.get("alphaMode") or mat.get("alphaMode") or "OPAQUE").upper()
            if alpha_mode not in ("OPAQUE", "MASK", "BLEND"):
                alpha_mode = "OPAQUE"
            alpha_cutoff = float(preset.get("alphaCutoff", mat.get("alphaCutoff", 0.5)))

            rough = float(preset.get("roughness", pbr.get("roughnessFactor", 0.85)))
            metal = float(preset.get("metalness", pbr.get("metallicFactor", 0.0)))
            spec = float(preset.get("specular", 0.25))
            normal_strength = max(0.0, min(2.5, float(preset.get("normalStrength", (normal or {}).get("scale", 1.0)))))
            ao_strength = max(0.0, min(1.0, float(preset.get("aoStrength", (ao_tex or {}).get("strength", 1.0)))))
            clearcoat = max(0.0, min(1.0, float(preset.get("clearcoat", 0.0))))
            emissive = float(preset.get("emissive", 0.0))
            em_col = list(preset.get("emissiveColor") or mat.get("emissiveFactor") or [1.0, 1.0, 1.0])[:3]
            if emissive <= 0 and (em_tex or any(v > 0.1 for v in mat.get("emissiveFactor", (0, 0, 0)))):
                emissive = 1.0
            sss = float(preset.get("subsurface", 0.0))
            sss_radius = float(preset.get("sssRadius", 0.5))
            sss_tint = list(preset.get("sssTint") or [1.0, 0.36, 0.22])[:3]
            shading_model = str(preset.get("shadingModel") or ("cel" if preset.get("celEnabled") else "pbr")).lower()
            if shading_model not in ("pbr", "cel", "hybrid"):
                shading_model = "cel" if preset.get("celEnabled") else "pbr"
            cel_on = bool(preset.get("celEnabled", False)) or shading_model in ("cel", "hybrid")
            cel_bands = float(preset.get("celBands", 3.0))
            cel_smooth = float(preset.get("celSmoothness", 0.08))
            cel_rim = float(preset.get("celRim", 0.45))
            cel_outline = float(preset.get("celOutline", 0.45))
            cel_shadow = list(preset.get("celShadowTint") or [0.80, 0.76, 0.92])[:3]
            cel_rim_col = list(preset.get("celRimColor") or [1.0, 0.96, 0.92])[:3]
            cel_outline_col = list(preset.get("celOutlineColor") or [0.06, 0.05, 0.08])[:3]

            preset_id = preset.get("preset", "cloth")
            carrier = preset.get("carrier", "opaque_pbr")
            carriers_used.add(carrier)

            pbr_specular_overall = max(pbr_specular_overall, spec)
            clearcoat_overall = max(clearcoat_overall, clearcoat)
            if preset.get("aoStrength") is not None or ao_tex is not None:
                ao_strength_overall = min(ao_strength_overall, ao_strength)
            if alpha_mode == "BLEND":
                has_alpha = True
                alpha_mode_overall = "BLEND"
                min_opacity = min(min_opacity, opacity)
            elif alpha_mode == "MASK":
                has_alpha = True
                if alpha_mode_overall == "OPAQUE":
                    alpha_mode_overall = "MASK"
                    alpha_cutoff_overall = alpha_cutoff
            if sss > max_sss:
                max_sss = sss
                sss_radius_overall = sss_radius
                sss_tint_overall = [round(float(x), 3) for x in sss_tint]
            if emissive > max_emissive:
                max_emissive = emissive
                emissive_color_overall = [round(float(x), 3) for x in em_col]
            if shading_model == "hybrid":
                has_hybrid = True
            if cel_on:
                has_cel = True
                cel_bands_overall = cel_bands
                cel_smooth_overall = cel_smooth
                cel_rim_overall = max(cel_rim_overall, cel_rim)
                cel_outline_overall = max(cel_outline_overall, cel_outline)
                cel_shadow_overall = [round(float(x), 3) for x in cel_shadow]
                cel_rim_color_overall = [round(float(x), 3) for x in cel_rim_col]
                cel_outline_color_overall = [round(float(x), 3) for x in cel_outline_col]
            else:
                has_pbr_non_cel = True

            key = (
                doc["textures"][colour["index"]]["source"] if colour else None,
                doc["textures"][normal["index"]]["source"] if normal else None,
                doc["textures"][mr_tex["index"]]["source"] if mr_tex else None,
                doc["textures"][ao_tex["index"]]["source"] if ao_tex else None,
                doc["textures"][em_tex["index"]]["source"] if em_tex else None,
                factor,
                round(rough, 2),
                round(metal, 2),
                round(spec, 2),
                round(normal_strength, 2),
                round(ao_strength, 2),
                round(clearcoat, 2),
                round(emissive, 2),
                round(sss, 2),
                shading_model,
                cel_on,
                alpha_mode,
                round(opacity, 2),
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
                "ao": image(ao_tex),
                "emissive_im": image(em_tex),
                "emissive_color": em_col,
                "factor": factor,
                "rough": rough,
                "metal": metal,
                "spec": spec,
                "normal_strength": normal_strength,
                "ao_strength": ao_strength,
                "clearcoat": clearcoat,
                "emissive": emissive,
                "subsurface": sss,
                "sss_radius": sss_radius,
                "sss_tint": sss_tint,
                "shading_model": shading_model,
                "cel_enabled": cel_on,
                "cel_bands": cel_bands,
                "cel_smooth": cel_smooth,
                "cel_rim": cel_rim,
                "cel_outline": cel_outline,
                "cel_shadow": cel_shadow,
                "cel_rim_color": cel_rim_col,
                "cel_outline_color": cel_outline_col,
                "alpha_mode": alpha_mode,
                "alpha_cutoff": alpha_cutoff,
                "opacity": opacity,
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
        dims = [max(im.size) for im in (t["colour"], t["normal"], t["mr"], t["ao"], t["emissive_im"]) if im is not None]
        side = max(dims) if dims else 64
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

    colour_out = Image.new("RGBA", (SIZE, SIZE), (128, 128, 128, 255)) if has_alpha else Image.new("RGB", (SIZE, SIZE), (128, 128, 128))
    normal_out = Image.new("RGB", (SIZE, SIZE), (128, 128, 255))
    shine_out = Image.new("RGB", (SIZE, SIZE), (38, 0, 51))  # matte cloth default
    has_emissive_atlas = max_emissive > 0.01
    has_material_mask = has_alpha or max_sss > 0.01 or max_emissive > 0.01 or has_cel
    emissive_out = Image.new("RGB", (SIZE, SIZE), (0, 0, 0)) if has_emissive_atlas else None
    mask_out = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 255)) if has_material_mask else None

    def put(out, im, key):
        (x, y), size, inner = corners[key], sizes[key], sizes[key] - 2 * PAD
        if im.mode != out.mode:
            im = im.convert(out.mode)
        if out.mode == "RGBA":
            rgb_r = im.convert("RGB").resize((inner, inner), Image.Resampling.LANCZOS)
            a_r = im.getchannel("A").resize((inner, inner), Image.Resampling.LANCZOS)
            im = Image.merge("RGBA", (*rgb_r.split(), a_r))
        else:
            im = im.resize((inner, inner), Image.Resampling.LANCZOS)
        tile = Image.new(out.mode, (size, size))
        for dx, w, sx in ((0, PAD, 0), (PAD, inner, None), (PAD + inner, PAD, inner - 1)):
            for dy, h, sy in ((0, PAD, 0), (PAD, inner, None), (PAD + inner, PAD, inner - 1)):
                box = (0 if sx is None else sx, 0 if sy is None else sy, inner if sx is None else sx + 1, inner if sy is None else sy + 1)
                tile.paste(im.crop(box).resize((w, h), Image.Resampling.NEAREST), (dx, dy))
        out.paste(tile, (x, y))

    tile_report = []
    for key, t in tiles.items():
        f = t["factor"]
        if t["alpha_mode"] in ("MASK", "BLEND"):
            base_im = t["colour"] if t["colour"] else Image.new("RGBA", (64, 64), (255, 255, 255, round(t["opacity"] * 255)))
            im = preserve_alpha_bleed(base_im, alpha_factor=t["opacity"], alpha_mode=t["alpha_mode"], cutoff=t["alpha_cutoff"])
            if f != (1, 1, 1):
                r, g, b, al = im.split()
                r = r.point(lambda v, m=f[0]: round(v * m ** (1 / 2.2)))
                g = g.point(lambda v, m=f[1]: round(v * m ** (1 / 2.2)))
                b = b.point(lambda v, m=f[2]: round(v * m ** (1 / 2.2)))
                im = Image.merge("RGBA", (r, g, b, al))
        else:
            im = opaque(t["colour"]) if t["colour"] else Image.new("RGB", (64, 64), (255, 255, 255))
            if f != (1, 1, 1):
                im = Image.merge("RGB", [c.point(lambda v, m=m: round(v * m ** (1 / 2.2))) for c, m in zip(im.split(), f)])

        if t["ao"] is not None and t["ao_strength"] > 0.01:
            ao_str = t["ao_strength"] * 0.45
            ao_l = t["ao"].convert("L").resize(im.size, Image.Resampling.LANCZOS).point(
                lambda v, s=ao_str: max(0, min(255, round(255 * (1.0 - s) + v * s)))
            )
            ao_rgb = Image.merge("RGB", (ao_l, ao_l, ao_l))
            mod_rgb = ImageChops.multiply(im.convert("RGB"), ao_rgb)
            im = Image.merge("RGBA", (*mod_rgb.split(), im.getchannel("A"))) if im.mode == "RGBA" else mod_rgb

        if t["emissive"] > 0:
            em_src = t["emissive_im"].convert("RGB").resize(im.size, Image.Resampling.LANCZOS) if t["emissive_im"] else im.convert("RGB")
            ec = t["emissive_color"]
            if ec != [1.0, 1.0, 1.0]:
                em_src = Image.merge("RGB", [c.point(lambda v, m=m: max(0, min(255, round(v * m)))) for c, m in zip(em_src.split(), ec)])
            boost = min(1.0, t["emissive"] * 0.45)
            blended_rgb = Image.blend(im.convert("RGB"), em_src, boost)
            if im.mode == "RGBA":
                im = Image.merge("RGBA", (*blended_rgb.split(), im.getchannel("A")))
            else:
                im = blended_rgb
            if emissive_out is not None:
                scale = min(1.0, t["emissive"] / 2.0)
                em_tile = Image.merge("RGB", [c.point(lambda v, s=scale: max(0, min(255, round(v * s)))) for c in em_src.split()])
                put(emissive_out, em_tile, key)
        put(colour_out, im, key)

        shine_tile = pack_shine_tile(
            t["rough"], t["metal"], t["spec"], t["mr"],
            profile=a.shine_profile,
            ao_im=t["ao"],
            ao_strength=t["ao_strength"],
            clearcoat=t["clearcoat"],
        )
        put(shine_out, shine_tile, key)

        if mask_out is not None:
            # RGBA material_mask: R=SSS strength, G=Emissive strength, B=Cel shading active/band cue, A=Alpha mode cue.
            r_px = max(0, min(255, round(t["subsurface"] * 255)))
            g_px = max(0, min(255, round(min(1.0, t["emissive"] / 2.5) * 255)))
            b_px = max(0, min(255, round((t["cel_bands"] / 6.0) * 255))) if t["cel_enabled"] else 0
            a_px = 255 if t["alpha_mode"] == "OPAQUE" else (128 if t["alpha_mode"] == "MASK" else max(1, min(254, round(t["opacity"] * 255))))
            put(mask_out, Image.new("RGBA", (64, 64), (r_px, g_px, b_px, a_px)), key)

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
                ns = t["normal_strength"]
                if abs(ns - 1.0) > 0.01:
                    r = r.point(lambda v, s=ns: max(0, min(255, round(128 + (v - 128) * s))))
                    g = g.point(lambda v, s=ns: max(0, min(255, round(128 + (v - 128) * s))))
                put(normal_out, Image.merge("RGB", (r, g, b)), key)
                kind = f"{'green turned round' if way < 0 else 'as it is'} ({way:+.2f}, str={ns:.2f})"
        tile_report.append({
            "name": t["name"],
            "preset": t["preset"],
            "carrier": t["carrier"],
            "shadingModel": t["shading_model"],
            "alphaMode": t["alpha_mode"],
            "opacity": round(t["opacity"], 3),
            "roughness": round(t["rough"], 3),
            "metalness": round(t["metal"], 3),
            "specular": round(t["spec"], 3),
            "normalStrength": round(t["normal_strength"], 3),
            "aoStrength": round(t["ao_strength"], 3),
            "clearcoat": round(t["clearcoat"], 3),
            "subsurface": round(t["subsurface"], 3),
            "emissive": round(t["emissive"], 3),
            "celEnabled": t["cel_enabled"],
            "celBands": round(t["cel_bands"], 2),
            "celRimColor": [round(float(x), 3) for x in t["cel_rim_color"]],
            "celOutlineColor": [round(float(x), 3) for x in t["cel_outline_color"]],
            "size": sizes[key],
            "at": list(corners[key]),
        })
        print(f"  {t['name']} [{t['preset']}/{t['shading_model']}]: {sizes[key]} at {corners[key]}, surface {kind}")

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
    if emissive_out is not None:
        emissive_out.save(os.path.join(a.out, "emissive.png"))
    if mask_out is not None:
        mask_out.save(os.path.join(a.out, "material_mask.png"))

    shading_model_overall = "hybrid" if (has_hybrid or (has_cel and has_pbr_non_cel and clearcoat_overall > 0.25)) else ("cel" if has_cel else "pbr")
    summary = {
        "shadingModel": shading_model_overall,
        "pbrSpecular": round(pbr_specular_overall, 3),
        "aoStrength": round(ao_strength_overall, 3),
        "clearcoat": round(clearcoat_overall, 3),
        "hasAlpha": has_alpha,
        "alphaMode": alpha_mode_overall,
        "minOpacity": round(min_opacity, 3),
        "alphaCutoff": round(alpha_cutoff_overall, 3),
        "hasSss": max_sss > 0.02,
        "sssStrength": round(max_sss, 3),
        "sssRadius": round(sss_radius_overall, 3),
        "sssTint": sss_tint_overall,
        "hasEmissive": max_emissive > 0.05,
        "emissiveScale": round(max_emissive, 3),
        "emissiveColor": emissive_color_overall,
        "hasCel": has_cel,
        "celBands": round(cel_bands_overall, 2),
        "celSmoothness": round(cel_smooth_overall, 3),
        "celRim": round(cel_rim_overall, 3),
        "celOutline": round(cel_outline_overall, 3),
        "celShadowTint": cel_shadow_overall,
        "celRimColor": cel_rim_color_overall,
        "celOutlineColor": cel_outline_color_overall,
        "hasEmissiveMap": has_emissive_atlas,
        "hasMaterialMask": has_material_mask,
    }
    with open(os.path.join(a.out, "atlas_meta.json"), "w", encoding="utf-8") as mf:
        json.dump({
            "shine_profile": a.shine_profile,
            "region": a.region,
            "max_emissive": round(max_emissive, 3),
            "carriers": sorted(carriers_used),
            "summary": summary,
            "tiles": tile_report,
        }, mf, indent=2)
    binary.extend(bytes(-len(binary) % 4))
    doc["buffers"] = [{"byteLength": len(binary)}]
    text = json.dumps(doc, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    with open(os.path.join(a.out, "atlas.glb"), "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(binary)))
        f.write(struct.pack("<I4s", len(text), b"JSON") + text + struct.pack("<I4s", len(binary), b"BIN\0") + binary)
    extras = []
    if has_alpha:
        extras.append("RGBA alpha")
    if has_emissive_atlas:
        extras.append("emissive")
    if has_material_mask:
        extras.append("material_mask")
    print(f"{len(tiles)} textures combined in {a.out} (colour + normal + shine{''.join(' + ' + e for e in extras)})", file=sys.stderr)


if __name__ == "__main__":
    main()
