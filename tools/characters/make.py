"""Make a .character file: a new person for the game, with a model, skeleton and images of their own. Nobody in the game
is replaced. Dropped into VODKA's mods\\Custom Characters, it is loaded when the game starts (loader/). The importer's
"Save as new character" runs this; it also works by hand. Needs Pillow (so no -I).

    python make.py <character.glb, as the importer exports it> --name "Spider-Man" --out Spider-Man.character
    python make.py <character.glb> --name "Spider-Man" --to-game [--replace]     into mods\\Custom Characters
                                                        [--folder DIR]           or into this folder instead
    python make.py --installed --name "Spider-Man" --out ...     from the character that install.py put in the game
    python make.py --shelf --name "Optimus Prime" --out ...      from the one it keeps on the shelf

Writes one JSON object per line, as tools/zdd/install.py does. The game's files are only read. The model is built as for
Jason (tools/zdd/build.py), then renamed: the piece, the skeleton, the outfit and the images get names made from the
character's id, which is the name in small letters. loader/src/character.rs says how the file is laid out.
"""
import argparse
import hashlib
import json
import msvcrt
import os
import re
import shutil
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path[:0] = [HERE, os.path.join(ROOT, "tools", "zdd")]
import install  # noqa: E402
import outfit  # noqa: E402
import store  # noqa: E402
from hashes import joaat, name64  # noqa: E402
from install import GAME, Stop, at, say, tool  # noqa: E402

FORMAT = 1  # a man's; a woman's file is FORMAT_WOMAN, so loaders from before women refuse it plainly
FORMAT_WOMAN = 2
CARVE = os.path.join(ROOT, "external", "vicerpf-carve", "target", "release", "vicerpf.exe")  # the copy that can carve
LOADER = os.path.join(HERE, "loader", "target", "release", "CustomCharacters.exe")
STARTER = os.path.join(ROOT, "build", "Release", "CustomCharacters.dll")  # runs LOADER before the game starts
MODS = os.path.join(install.SET["vodka"], "mods")
FOLDER = os.path.join(MODS, "Custom Characters")
BUILD = install.BUILD
# For each skeleton the importer fits to: whose place build.py builds for, the piece it writes the model as (install.CARRIERS)
# and the skeleton it writes (skeleton.SKELETONS' spare). A woman is built as for Lucia and gets a woman's body.
KINDS = {"male": {"target": "jason", "piece": install.CARRIERS["jason"], "body": "ambient_malebodyalien"},
         "female": {"target": "lucia", "piece": install.CARRIERS["lucia"], "body": "ambient_femalebb"}}
PIECE, BODY = KINDS["male"]["piece"], KINDS["male"]["body"]  # what a character installed in Jason's place is read back as
LIKE = "cs_lance_the_dancer"  # the man whose outfit the new one's is made from
COLOUR, NORMAL = 0x120D713E5B4BC26B, 0xF912FFB0FEC5CCD3  # the two images build.py replaces (wardrobe.py)
MODELS = "packs.rpf/packs/base/models/metapeds_player.rpf"
BODIES = "packs.rpf/packs/base/models/metaped_fragments.rpf"
KITS = "packs.rpf/packs/base/data/character_kits_streamed.rpf"
UI = "data/ttdb/ui/platform.ttpf"  # the game's smallest store: the images are packed in a copy of it
ENDS = ("", "+hi", "+lo")


def make_id(name):
    """spider_man from Spider-Man. A name with no letters or digits the game's names can hold gets a number."""
    import unicodedata
    plain = unicodedata.normalize("NFKD", name).encode("ascii", "ignore").decode().lower()
    out = re.sub(r"[^a-z0-9]+", "_", plain).strip("_")
    if len(out) > 32:
        out = out[:23].rstrip("_") + f"_{joaat(out):08x}"
    return out or f"c{joaat(name):08x}"


def body_name(cid, kind="male"):
    """The skeleton file holds its own name as text, so it is as long as the game's (the loader makes the same one)."""
    keep = len(KINDS[kind]["body"]) - 9
    out = f"csw_{cid}________"[:keep] + f"_{joaat(cid):08x}"
    assert len(out) == len(KINDS[kind]["body"])
    return out


def run(args, names, cwd=GAME):
    p = subprocess.run([CARVE, "--exe", os.path.join(GAME, "game_scarlett_master.exe"), *args], cwd=cwd, capture_output=True,
                       creationflags=install.QUIET, env={**os.environ, "VICERPF_NAMES": names})
    if p.returncode:
        raise Stop(f"The archive tool stopped ({' '.join(args[:2])}): {p.stderr.decode(errors='replace').strip()[-300:]}")
    return p.stdout


def parts(data):
    """A sized resource file's two blocks."""
    magic, one, virt, phys = struct.unpack_from("<4sIII", data)
    if magic != b"VRES" or one != 1 or len(data) != 16 + virt + phys:
        raise Stop("A built model file isn't as expected.")
    return data[:16], data[16:16 + virt], data[16 + virt:]


def rename_piece(data, new, was=PIECE):
    """A piece's file holds its name once, as a number."""
    head, virt, phys = parts(data)
    old = struct.pack("<I", joaat(was))
    if virt.count(old) != 1 or virt.find(old) % 4:
        raise Stop("The built model doesn't hold its name where it's expected.")
    return head + virt.replace(old, struct.pack("<I", joaat(new))) + phys


def rename_body(data, new, was=BODY):
    """And a skeleton's twice, as text."""
    head, virt, phys = parts(data)
    if virt.count(was.encode()) != 2 or len(was) != len(new):
        raise Stop("The built skeleton doesn't hold its name where it's expected.")
    return head + virt.replace(was.encode(), new.encode()) + phys


def from_glb(glb):
    """Build the model as install.py does for Jason's place, or Lucia's for a woman.
    Returns (mod_dir, images, shine_path, fphead_dir_or_None, info, kind)."""
    info = install.model_info(glb)
    kind = info.get("target")
    if kind not in KINDS:
        raise Stop("Open this file in the importer and save it from there.")
    atlas, mod, fphead = os.path.join(BUILD, "atlas"), os.path.join(BUILD, "mod"), os.path.join(BUILD, "fphead")
    say(step="textures", text="Combining the textures")
    atlas_args = [os.path.join(ROOT, "tools", "zdd", "atlas.py"), os.path.abspath(glb), atlas]
    if info.get("facial", {}).get("keepMouth"):
        atlas_args += ["--skip", "eyelash"]
    tool(atlas_args)
    say(step="model", text="Building the game's model files")
    build_args = [os.path.join(ROOT, "tools", "zdd", "build.py"), "--textures", atlas, "--target", KINDS[kind]["target"], "--into", "jeans", "--game", GAME,
                  "--mod", mod, "--vicerpf", install.VICERPF, "--own-skeleton", "--body"]
    if info.get("facial", {}).get("keepMouth"):
        build_args.append("--keep-mouth")
    fp_meta = info.get("firstPerson") if isinstance(info.get("firstPerson"), dict) else {}
    if fp_meta.get("enabled", True):
        build_args += ["--fp-head-out", fphead]
    tool(build_args, isolated=True)
    images = [os.path.join(at(mod, install.STORE), f"{k:016x}.png") for k in (COLOUR, NORMAL)]
    shine = os.path.join(atlas, "shine.png")
    mat_assets = {
        k: p for k, p in (
            ("matmask", os.path.join(atlas, "material_mask.png")),
            ("emissive", os.path.join(atlas, "emissive.png")),
            ("atlasmeta", os.path.join(atlas, "atlas_meta.json")),
        ) if os.path.isfile(p)
    }
    was_piece = KINDS[kind]["piece"]
    has_fphead = all(os.path.isfile(os.path.join(fphead, f"{was_piece}{e}.zdd")) for e in ENDS)
    return mod, images, (shine if os.path.isfile(shine) else None), (fphead if has_fphead else None), mat_assets, info, kind


def from_archives(root, names):
    """The same files, read back from a character that is installed already."""
    from writer import sized
    mod, images = os.path.join(BUILD, "mod"), []
    say(step="model", text="Reading the character's files")
    for archive, files in ((MODELS, [f"{PIECE}{e}.zdd" for e in ENDS]), (BODIES, [f"{BODY}.zft"])):
        have = {f"{e['name']}.{e['type']}": e for e in map(json.loads, run(["--json", "ls", archive], names, root).splitlines())}
        os.makedirs(at(mod, archive))
        for f in files:
            data, virt = run(["cat", f"{archive}/{f}"], names, root), have[f]["virtual"]
            with open(os.path.join(at(mod, archive), f), "wb") as out:
                out.write(sized(data[:virt], data[virt:]))
    for key in (COLOUR, NORMAL):
        to = os.path.join(BUILD, f"{key:016x}")
        run(["convert", "-o", to, f"{install.STORE}/{key:016x}"], names, root)
        images += [os.path.join(d, f) for d, _, fs in os.walk(to) for f in fs]
    return mod, images, None


def pack(names, what, source, entries, contents):
    """An archive WHAT with copies of SOURCE's ENTRIES [(old, new)] that hold CONTENTS {new: bytes}."""
    st, mod, out = (os.path.join(BUILD, f"{what}_{k}") for k in ("game", "mod", "out"))
    os.makedirs(st)
    os.makedirs(os.path.join(mod, f"{what}.rpf"))
    run(["carve", source, *[f"{a}={b}" for a, b in entries], "-o", os.path.join(st, f"{what}.rpf")], names)
    for f, data in contents.items():
        with open(os.path.join(mod, f"{what}.rpf", f), "wb") as o:
            o.write(data)
    run(["mod", "pack", st, mod, "-o", out], names)
    path = os.path.join(out, f"{what}.rpf")
    for f, data in contents.items():
        if f.endswith((".zdd", ".zft")) and run(["cat", f"{what}.rpf/{f}"], names, out) != data[16:]:
            raise Stop(f"{f} didn't come back from the packed file as it was built")
    with open(path, "rb") as f:
        return f.read()


def image(path, key):
    """One of a store's images as the loader takes it (loader/src/store.rs)."""
    desc, chunks, data, pages = store.take(path, key)
    return b"IMG1" + struct.pack("<4I3I", *desc, pages, len(chunks), 0) + b"".join(struct.pack("<4Q", *c) for c in chunks) + data


def pack_images(names, cid, images, shine=None):
    """The pictures in the game's own compression, packed in a small copy of one of its stores."""
    st, mods, done = (os.path.join(BUILD, f"images_{k}") for k in ("game", "mod", "out"))
    os.makedirs(os.path.dirname(at(st, UI)))
    os.makedirs(at(mods, UI))
    items = [("colour", COLOUR, images[0]), ("normal", NORMAL, images[1])]
    if shine and os.path.isfile(shine):
        # Clone linear NORMAL descriptor (not sRGB COLOUR) so roughness/metallic channels stay linear without sRGB gamma distortion.
        items.append(("shine", NORMAL, shine))
    keys = {k: name64(f"csw_{cid}_{k}") for k, _, _ in items}
    store.grow(at(GAME, UI), at(st, UI), [(at(GAME, install.STORE), old, keys[k]) for k, old, _ in items])
    for k, _, path in items:
        shutil.copy(path, os.path.join(at(mods, UI), f"{keys[k]:016x}.png"))
    run(["mod", "pack", st, mods, "-o", done], names)
    return {k: image(at(done, UI), key) for k, key in keys.items()}


def supports_custom_shine(names):
    """Returns True when metaped_textures_g.zmt contains the henley cloth shine map (535e13f28ae835fe),
    meaning CustomCharacters.exe can safely register a custom csw_{cid}_shine entry in csw_images.zmt."""
    try:
        zmt = run(["cat", "packs.rpf/packs/base/models/metaped_textures_g.zmt"], names)
        return struct.pack("<Q", 0x535E13F28AE835FE) in zmt
    except Exception:
        return False


def make(source, name, out):
    from PIL import Image
    missing = install.problems()
    if missing:
        raise Stop(missing[0]["text"])
    for tool_, what in ((CARVE, "the archive tool for new characters"), (LOADER, "the loader"), (STARTER, "the loader's starter")):
        if not os.path.isfile(tool_):
            raise Stop(f"Part of VicePeds is missing, {what}: {tool_}")
    cid = make_id(name)
    kind = "male" if source in ("installed", "shelf") else install.model_info(source).get("target")
    if kind not in KINDS:
        raise Stop("Open this file in the importer and save it from there.")
    was_piece, was_body = KINDS[kind]["piece"], KINDS[kind]["body"]
    ped, piece, fphead_piece, body = f"csw_{cid}_10", f"csw_{cid}_piece", f"csw_{cid}_fphead", body_name(cid, kind)
    install.clear(BUILD)
    os.makedirs(BUILD)
    try:
        names = os.path.join(BUILD, "names.txt")
        shutil.copy(install.NAMES, names)
        with open(names, "a", encoding="utf-8") as f:
            f.write("\n".join(["", *[p + e for p in (was_piece, piece, fphead_piece) for e in ENDS], was_body, body, LIKE, ped, ""]))
        shine_path, fphead_dir, mat_assets, extra_info = None, None, {}, {}
        if source in ("installed", "shelf"):
            entry = install.load()[source]
            root = install.RPF if source == "installed" else install.SHELF
            if not install.whole(entry, root):
                raise Stop("There is no character from VicePeds there.")
            if not entry["name"].endswith(install.OWN):
                raise Stop("That character was reshaped to fit Jason. Save it from the importer instead.")
            mod, images, _ = from_archives(root, names)
            height = entry.get("height")
        else:
            mod, images, shine_path, fphead_dir, mat_assets, extra_info, kind = from_glb(source)
            height = extra_info.get("height")

        say(step="pack", text="Packing the character")

        def built(archive, f):
            with open(os.path.join(at(mod, archive), f), "rb") as o:
                return o.read()
        blobs = {"model": pack(names, "model", MODELS, [(f"{was_piece}{e}.zdd", f"{piece}{e}.zdd") for e in ENDS],
                               {f"{piece}{e}.zdd": rename_piece(built(MODELS, f"{was_piece}{e}.zdd"), piece, was_piece) for e in ENDS}),
                 "body": pack(names, "body", BODIES, [(f"{was_body}.zft", f"{body}.zft")],
                              {f"{body}.zft": rename_body(built(BODIES, f"{was_body}.zft"), body, was_body)})}
        if fphead_dir:
            blobs["fphead"] = pack(
                names, "fphead", MODELS,
                [(f"{was_piece}{e}.zdd", f"{fphead_piece}{e}.zdd") for e in ENDS],
                {f"{fphead_piece}{e}.zdd": rename_piece(open(os.path.join(fphead_dir, f"{was_piece}{e}.zdd"), "rb").read(), fphead_piece, was_piece) for e in ENDS},
            )
        like = os.path.join(BUILD, "like")
        run(["convert", "-o", like, f"{KITS}/{LIKE}.zkit"], names)
        xml = next(os.path.join(d, f) for d, _, fs in os.walk(like) for f in fs)
        mine = os.path.join(BUILD, "outfit.xml")
        use_custom_shine = bool(shine_path and supports_custom_shine(names))
        outfit_args = [xml, mine, ped, piece, f"csw_{cid}_colour", f"csw_{cid}_normal"]
        if use_custom_shine:
            outfit_args.append(f"csw_{cid}_shine")
        fp_layer = (extra_info.get("firstPerson") or {}).get("fpLayer", "eyewear")
        outfit.main(*outfit_args, fp_head=(fphead_piece if fphead_dir else None), fp_layer=fp_layer)
        with open(mine, "rb") as f:
            blobs["outfit"] = pack(names, "outfit", KITS, [(f"{LIKE}.zkit", f"{ped}.zkit")], {f"{ped}.zkit.xml": f.read()})

        if source in ("installed", "shelf"):  # compressed already: as they are
            for old, k in ((COLOUR, "colour"), (NORMAL, "normal")):
                blobs[k] = image(at(root, install.STORE), old)
        else:
            # Only pack shine into .character when outfit.xml actually references csw_{cid}_shine.
            blobs.update(pack_images(names, cid, images, shine=(shine_path if use_custom_shine else None)))
        for asset_key, asset_path in mat_assets.items():
            with open(asset_path, "rb") as f:
                blobs[asset_key] = f.read()
        if source not in ("installed", "shelf"):  # the model itself, so that places.py can put them in Jason's or Lucia's place
            with open(source, "rb") as f:
                blobs["source"] = f.read()
        with Image.open(images[0]) as im:
            mean = [round(x) for x in im.convert("RGB").resize((1, 1), Image.BOX).getpixel((0, 0))]

        about, data = {"id": cid, "name": name, "height": height, "mean": mean, "body": kind, "made": time.strftime("%Y-%m-%d"), "parts": {}}, bytearray()
        if extra_info.get("rig") and isinstance(extra_info["rig"], dict):
            rig_about = dict(extra_info["rig"])
            rig_about.setdefault("target", kind)
            rig_about.setdefault("height", height)
            rig_about["hasFpHead"] = bool(fphead_dir)
            about["rig"] = rig_about
        elif extra_info:
            rig_about = {
                "target": kind,
                "height": height,
                "hasOwnSkeleton": True,
                "hasFpHead": bool(fphead_dir),
            }
            if extra_info.get("source"):
                rig_about["source"] = extra_info["source"]
            if isinstance(extra_info.get("boneMap"), dict):
                rig_about["boneMap"] = extra_info["boneMap"]
                rig_about["mappedCount"] = len(extra_info["boneMap"])
            if isinstance(extra_info.get("placed"), list) and extra_info["placed"]:
                rig_about["placed"] = extra_info["placed"]
            about["rig"] = rig_about
        if extra_info.get("physics"):
            about["physics"] = extra_info["physics"]
        if extra_info.get("facial"):
            about["facial"] = extra_info["facial"]
        if extra_info.get("materials"):
            about["materials"] = install.summarize_materials(extra_info)
        if extra_info.get("firstPerson") or fphead_dir:
            fp_about = dict(extra_info.get("firstPerson") or {})
            fp_about["hasFpHead"] = bool(fphead_dir)
            about["firstPerson"] = fp_about
        if extra_info.get("ik"):
            about["ik"] = extra_info["ik"]
        for k, b in blobs.items():
            data += bytes(-len(data) % 16)
            about["parts"][k] = [len(data), len(b), hashlib.sha256(b).hexdigest()]
            data += b
        head = json.dumps(about, ensure_ascii=False).encode()
        head = b"GTA6CHAR" + struct.pack("<II", FORMAT_WOMAN if kind == "female" else FORMAT, len(head)) + head
        tmp = os.path.join(BUILD, "done.character")
        with open(tmp, "wb") as f:
            f.write(head + bytes(-len(head) % 16) + data)
        say(step="check", text="Reading everything back to check it")
        p = subprocess.run([LOADER, "check", "--game", GAME, tmp], capture_output=True, creationflags=install.QUIET)
        if p.returncode:
            raise Stop("The character file didn't pass the check: " + (p.stdout + p.stderr).decode(errors="replace").strip()[-300:])
        os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
        shutil.copyfile(tmp, out + ".part")
        os.replace(out + ".part", out)
        return {"file": os.path.abspath(out), "id": cid, "name": name, "body": kind, "key": f"{name64(ped):016x}", "size": os.path.getsize(out)}
    finally:
        try:
            install.clear(BUILD)
        except OSError:
            pass  # cleared the next time


def about(path):
    """A .character file's description, or {} when it isn't one."""
    try:
        with open(path, "rb") as f:
            head = f.read(16)
            if head[:8] != b"GTA6CHAR":
                return {}
            return json.loads(f.read(min(struct.unpack_from("<I", head, 12)[0], 1 << 20)))
    except (OSError, ValueError, struct.error):
        return {}


def place(name, replace):
    """Where the character goes in the game's folder: over the one with the same id, when there is one."""
    cid = make_id(name)
    old = [f for f in (os.listdir(FOLDER) if os.path.isdir(FOLDER) else []) if f.lower().endswith(".character")]
    same = next((f for f in old if about(os.path.join(FOLDER, f)).get("id") == cid), None)
    if same and not replace:
        say(error=f"{same} is in the Custom Characters folder already.", exists=same)
        return None
    plain = " ".join(re.sub(r'[<>:"/\\|?*\x00-\x1f]+', " ", name).split()).strip(" .") or cid
    if re.fullmatch(r"(?i)(con|prn|aux|nul|com\d|lpt\d)(\..*)?", plain):
        plain += " character"
    return os.path.join(FOLDER, same or plain + ".character")


def same_file(a, b):
    try:
        with open(a, "rb") as f, open(b, "rb") as g:
            return f.read() == g.read()
    except OSError:
        return False


def place_loader():
    """Put the loader in VODKA's mods folder when it isn't there or is another version. Returns whether it's in place."""
    for src, dst in ((LOADER, os.path.join(FOLDER, "loader", os.path.basename(LOADER))), (STARTER, os.path.join(MODS, os.path.basename(STARTER)))):
        if same_file(src, dst):
            continue
        try:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst + ".new")
            os.replace(dst + ".new", dst)
        except OSError:  # the game is open and uses it
            if os.path.exists(dst + ".new"):
                os.remove(dst + ".new")
            return False
    try:  # where the game is, for a VODKA whose own settings the loader can't find (a launcher kept in a folder of its own)
        note = os.path.join(FOLDER, "loader", "game.txt")
        if not os.path.isfile(note) or open(note, encoding="utf-8").read().strip() != GAME:
            with open(note, "w", encoding="utf-8") as f:
                f.write(GAME + "\n")
    except OSError:
        pass
    return install.place_mod_loader(MODS)


def use_folder(folder):
    """Characters go in FOLDER. The game sees them, with the loader in place, when it's Custom Characters in a mods folder."""
    global FOLDER, MODS
    FOLDER = os.path.abspath(folder)
    up = os.path.dirname(FOLDER)
    MODS = up if os.path.basename(FOLDER).lower() == "custom characters" and os.path.isfile(os.path.join(up, "ViceHook.dll")) else None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("glb", nargs="?")
    ap.add_argument("--installed", action="store_true")
    ap.add_argument("--shelf", action="store_true")
    ap.add_argument("--name", required=True)
    ap.add_argument("--out")
    ap.add_argument("--to-game", action="store_true")
    ap.add_argument("--replace", action="store_true")
    ap.add_argument("--folder")
    a = ap.parse_args()
    if bool(a.glb) + a.installed + a.shelf != 1:
        ap.error("give one of: a .glb, --installed, --shelf")
    if bool(a.out) == a.to_game:
        ap.error("give one of: --out, --to-game")
    if a.folder and not a.to_game:
        ap.error("--folder goes with --to-game")
    if a.folder:
        use_folder(a.folder)
    name = " ".join(a.name.split())[:60]
    os.makedirs(install.WORK, exist_ok=True)
    lock = open(os.path.join(install.WORK, "lock"), "a")
    try:
        try:
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError:
            raise Stop("Another install is still running.")
        if not name:
            raise Stop("Give the character a name.")
        if a.to_game and MODS and not os.path.isdir(MODS):
            raise Stop(f"VODKA isn't at {install.SET['vodka']}.")
        out = place(name, a.replace) if a.to_game else a.out
        if not out:
            return 1
        done = make("installed" if a.installed else "shelf" if a.shelf else a.glb, name, out)
        if a.to_game:
            done.update(in_game=bool(MODS), loader=bool(MODS) and place_loader(), running=install.running())
        say(done="character", **done)
    except Stop as e:
        say(error=str(e))
        return 1
    except Exception as e:  # noqa: BLE001  say it, and keep the details
        import traceback
        details = os.path.join(install.WORK, "last_error.txt")
        with open(details, "w", encoding="utf-8") as f:
            traceback.print_exc(file=f)
        say(error=f"Something went wrong ({type(e).__name__}: {e}). Details: {details}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
