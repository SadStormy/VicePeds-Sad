"""Put a character into the game in Jason's place, Lucia's, or both (each its own), take them out again, or bring the
previous ones back. The importer's
Install window runs this; it also works by hand. Needs Pillow (so no -I).

    python install.py status
    python install.py install <character.glb, as the importer exports it> --name "Average Man"
                      add --own-skeleton to keep its proportions: Jason gets a skeleton with its bone lengths
                      and --body for hit shapes and a walking body of its size
                      add --slot lucia for Lucia's place (the file must be fitted to her skeleton: female);
                      the other place keeps its character
    python install.py normal      Jason and Lucia as the game has them; the characters are put on the shelf
    python install.py normal --slot lucia    only Lucia as the game has her; Jason keeps his character
    python install.py swap        the character on the shelf goes in, the one in the game goes on the shelf

Writes one JSON object per line: {"step": ..., "text": ...} while it works, then {"done": ..., "status": ...} or
{"error": ...}.

It keeps two characters at most: the one in the game (mods\\rpf) and the one before it (work/installer/shelf). Installing
a character again under its name replaces it and leaves the one on the shelf. It only
ever moves or deletes files that it recorded itself (work/installer/installed.json: size and time of each). Files it
doesn't know at those two places are another mod's, and it stops. The new files are built, packed and read back
before anything in the mods folder changes; the change itself is a few renames, undone if one of them fails.
"""
import argparse
import json
import msvcrt
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
WORK = os.environ.get("CHARACTERSWAP_WORK") or os.path.join(ROOT, "work", "installer")  # another place, and another VODKA, for tests
SHELF, BUILD, OLD, SOURCES = (os.path.join(WORK, n) for n in ("shelf", "build", "old", "sources"))
RECORD, SETTINGS = os.path.join(WORK, "installed.json"), os.path.join(WORK, "settings.json")
VICERPF = os.path.join(ROOT, "external", "vicerpf", "target", "release", "vicerpf.exe")
NAMES = os.path.join(ROOT, "tools", "data", "names.txt")
MOD_LOADER = os.path.join(ROOT, "build", "modloader", "Release", "vicerpf_mods.dll")  # makes the game open what is in mods\\rpf
VICECEL_MOD = os.path.join(ROOT, "build", "Release", "ViceCel.asi")  # required Cel Shading / SSS / Emissive / Alpha Core mod
VICECEL_SHADER = os.path.join(ROOT, "celshading", "shaders", "cel_core.hlsl")
VICECEL_MANIFEST = os.path.join(ROOT, "celshading", "ViceCel.manifest.ini")
VICEMATERIALS_DLL = os.path.join(ROOT, "build", "Release", "ViceMaterials.dll")
VICEMATERIALS_ASI = os.path.join(ROOT, "build", "Release", "ViceMaterials.asi")
VICEMATERIALS_MANIFEST = os.path.join(ROOT, "materials", "ViceMaterials.manifest.ini")
OWN = " (own proportions)"  # after the name of one with a skeleton of its own, so that it doesn't replace the other fit
PACKS, STORE = "packs.rpf", "data/ttdb/peds/ttdb_peds_3_3.ttpf"
FILES = (PACKS, STORE)  # what a character is made of, under the game folder and under mods\rpf
DATA = "data.rpf"  # and this one too, when it brings a body of its own size
ALL = (*FILES, DATA)
MODELS = "packs.rpf/packs/base/models/metapeds_player.rpf"
KITS = "packs.rpf/packs/base/data/character_kits_streamed.zmt"
WHO = {"jason": "Jason", "lucia": "Lucia"}
SLOT_OF = {"male": "jason", "female": "lucia"}  # the importer's game skeleton, and whose place it fits
CARRIERS = {"jason": "player_story000_01_pantswork_mr1_000_regular_mw_long_full",
            "lucia": "player_story000_00_pantsjeans_fr1_001_slim_hw_long_full"}
QUIET = getattr(subprocess, "CREATE_NO_WINDOW", 0)


class Stop(Exception):
    """A reason to stop that the user can read."""


def say(**what):
    """False when nobody is listening any more (the importer is gone)."""
    try:
        print(json.dumps(what), flush=True)
        return True
    except OSError:
        return False


def settings():
    out = {"game": r"C:\Games\GTA6\GTA6 Xbox", "vodka": os.path.join(os.environ.get("LOCALAPPDATA", ""), "VODKA")}
    try:  # where VODKA's launcher starts the game from
        with open(os.path.join(os.environ.get("APPDATA", ""), "app.skuza.vodka", "launcher-config.json"), encoding="utf-8") as f:
            paths = json.load(f)["paths"]
        out["game"] = paths.get("gameDir") or out["game"]
        exe = paths.get("larpExe")  # a VODKA unzipped somewhere else than %LOCALAPPDATA%\VODKA
        if isinstance(exe, str) and exe and os.path.isdir(os.path.join(os.path.dirname(exe), "mods")):
            out["vodka"] = os.path.dirname(exe)
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        pass
    try:
        with open(SETTINGS, encoding="utf-8") as f:
            out.update({k: v for k, v in json.load(f).items() if k in out and isinstance(v, str) and v})
    except (OSError, ValueError):
        pass
    for key in out:  # what the importer's Settings say, or a test
        out[key] = os.environ.get("CHARACTERSWAP_" + key.upper()) or out[key]
    return out


SET = settings()
GAME, RPF = SET["game"], os.path.join(SET["vodka"], "mods", "rpf")


def at(root, rel):
    return os.path.join(root, *rel.split("/"))


def mark(path):
    """What tells a file from another one: its size and time. None when it isn't there."""
    try:
        s = os.stat(path)
    except OSError:
        return None
    return [s.st_size, s.st_mtime_ns]


def load():
    try:
        with open(RECORD, encoding="utf-8") as f:
            return json.load(f)
    except FileNotFoundError:
        return {"installed": None, "shelf": None}
    except ValueError:
        raise Stop(f"The installer's record is damaged: {RECORD}")


CAMERA = os.path.join(os.path.dirname(RPF), "VicePeds.camera")
PHYSICS_PROFILES = os.path.join(os.path.dirname(RPF), "VicePeds.physics.json")
FACIAL_PROFILES = os.path.join(os.path.dirname(RPF), "VicePeds.facial.json")
MATERIAL_PROFILES = os.path.join(os.path.dirname(RPF), "VicePeds.materials.json")
FIRSTPERSON_PROFILES = os.path.join(os.path.dirname(RPF), "VicePeds.firstperson.json")
RIG_PROFILES = os.path.join(os.path.dirname(RPF), "VicePeds.rig.json")
IK_PROFILES = os.path.join(os.path.dirname(RPF), "VicePeds.ik.json")


def camera_profile(entry):
    """Jason's height in mm, archive size and Windows last-write time, then Lucia's height (0: no character in that
    place). Never use a stale profile."""
    slots = slots_of(entry)
    mm = {t: round(slots[t]["height"] * 1000) if slots.get(t, {}).get("height") else 0 for t in WHO}
    if not entry or not any(mm.values()):
        return "0 0 0\n"
    size, ns = entry["files"][PACKS]
    return f"{mm['jason']} {size} {ns // 100 + 116444736000000000} {mm['lucia']}\n"


def summarize_materials(info):
    """Build character-level Alpha, Skin SSS, Emissive, and Cel Shading summary for VicePeds.asi & ViceCel.asi."""
    if isinstance(info.get("materialSummary"), dict):
        out = dict(info["materialSummary"])
        if isinstance(info.get("materials"), dict):
            out["presets"] = info["materials"]
        return out
    mats = info.get("materials") if isinstance(info.get("materials"), dict) else {}
    alpha_mode = "OPAQUE"
    min_opacity = 1.0
    alpha_cutoff = 0.5
    sss_strength = 0.0
    sss_radius = 0.5
    sss_tint = [1.0, 0.36, 0.22]
    emissive_scale = 0.0
    emissive_color = [1.0, 1.0, 1.0]
    has_cel = False
    has_hybrid = False
    has_pbr_non_cel = False
    cel_prio = -1
    cel_bands = 3.0
    cel_smooth = 0.08
    cel_rim = 0.0
    cel_outline = 0.0
    cel_shadow = [0.80, 0.76, 0.92]
    cel_rim_color = [1.0, 0.96, 0.92]
    cel_outline_color = [0.06, 0.05, 0.08]
    pbr_specular = 0.20
    ao_strength = 1.0
    clearcoat = 0.0
    blend_count = 0
    blend_sum = 0.0
    total_mats = 0
    for v in mats.values():
        if not isinstance(v, dict):
            continue
        total_mats += 1
        am = str(v.get("alphaMode") or "OPAQUE").upper()
        if am == "BLEND":
            alpha_mode = "BLEND"
            op = float(v.get("opacity", 0.5))
            min_opacity = min(min_opacity, op)
            blend_count += 1
            blend_sum += op
        elif am == "MASK" and alpha_mode == "OPAQUE":
            alpha_mode = "MASK"
            alpha_cutoff = float(v.get("alphaCutoff", 0.5))
        s = float(v.get("subsurface") or 0.0)
        if s > sss_strength:
            sss_strength = s
            sss_radius = float(v.get("sssRadius", 0.5))
            if isinstance(v.get("sssTint"), list) and len(v["sssTint"]) >= 3:
                sss_tint = [round(float(x), 3) for x in v["sssTint"][:3]]
        e = float(v.get("emissive") or 0.0)
        if e > emissive_scale:
            emissive_scale = e
            if isinstance(v.get("emissiveColor"), list) and len(v["emissiveColor"]) >= 3:
                emissive_color = [round(float(x), 3) for x in v["emissiveColor"][:3]]
        pbr_specular = max(pbr_specular, float(v.get("specular", 0.20)))
        clearcoat = max(clearcoat, float(v.get("clearcoat", 0.0)))
        if v.get("aoStrength") is not None:
            ao_strength = min(ao_strength, max(0.0, min(1.0, float(v["aoStrength"]))))
        sm = str(v.get("shadingModel") or "").lower()
        if sm == "hybrid":
            has_hybrid = True
        if v.get("celEnabled") or sm in ("cel", "hybrid"):
            has_cel = True
            preset_id = str(v.get("preset") or "")
            prio = 3 if preset_id == "cel_skin" else 2 if preset_id == "cel_toon" else 1 if preset_id == "cel_hair" else 0
            if prio > cel_prio:
                cel_prio = prio
                cel_bands = float(v.get("celBands", cel_bands))
                cel_smooth = float(v.get("celSmoothness", cel_smooth))
                if isinstance(v.get("celShadowTint"), list) and len(v["celShadowTint"]) >= 3:
                    cel_shadow = [round(float(x), 3) for x in v["celShadowTint"][:3]]
                if isinstance(v.get("celRimColor"), list) and len(v["celRimColor"]) >= 3:
                    cel_rim_color = [round(float(x), 3) for x in v["celRimColor"][:3]]
                if isinstance(v.get("celOutlineColor"), list) and len(v["celOutlineColor"]) >= 3:
                    cel_outline_color = [round(float(x), 3) for x in v["celOutlineColor"][:3]]
            cel_rim = max(cel_rim, float(v.get("celRim", 0.45)))
            cel_outline = max(cel_outline, float(v.get("celOutline", 0.45)))
        else:
            has_pbr_non_cel = True
    shading_model = "hybrid" if (has_hybrid or (has_cel and has_pbr_non_cel and clearcoat > 0.25)) else ("cel" if has_cel else "pbr")
    whole_body_opacity = (blend_sum / blend_count) if (total_mats > 0 and blend_count == total_mats) else 1.0
    return {
        "shadingModel": shading_model,
        "pbrSpecular": round(pbr_specular, 3),
        "aoStrength": round(ao_strength, 3),
        "clearcoat": round(clearcoat, 3),
        "hasAlpha": alpha_mode != "OPAQUE",
        "alphaMode": alpha_mode,
        "minOpacity": round(min_opacity, 3),
        "wholeBodyOpacity": round(whole_body_opacity, 3),
        "alphaCutoff": round(alpha_cutoff, 3),
        "hasSss": sss_strength > 0.02,
        "sssStrength": round(sss_strength, 3),
        "sssRadius": round(sss_radius, 3),
        "sssTint": sss_tint,
        "hasEmissive": emissive_scale > 0.05,
        "emissiveScale": round(emissive_scale, 3),
        "emissiveColor": emissive_color,
        "hasCel": has_cel,
        "celBands": round(cel_bands, 2),
        "celSmoothness": round(cel_smooth, 3),
        "celRim": round(cel_rim, 3),
        "celRimColor": cel_rim_color,
        "celOutline": round(cel_outline, 3),
        "celOutlineColor": cel_outline_color,
        "celShadowTint": cel_shadow,
        "presets": mats,
    }


def write_runtime_profiles(entry):
    """Write Jason/Lucia runtime profiles (physics, facial, materials, firstperson, rig, ik) alongside VicePeds.camera."""
    slots = slots_of(entry)
    phys, face, mats, fp, rig, ik = {}, {}, {}, {}, {}, {}
    for t, meta in slots.items():
        glb = source(meta)
        info = {}
        if glb:
            try:
                info = model_info(glb)
            except Exception:
                info = {}
        if info.get("physics"):
            phys[t] = info["physics"]
        if info.get("facial"):
            face[t] = info["facial"]
        if info.get("materials"):
            rec = summarize_materials(info)
            mods_root = os.path.dirname(RPF)
            if os.path.isfile(os.path.join(mods_root, "VicePeds.materials", f"{t}_mask.png")):
                rec["maskPath"] = f"VicePeds.materials\\{t}_mask.png"
            if os.path.isfile(os.path.join(mods_root, "VicePeds.materials", f"{t}_emissive.png")):
                rec["emissivePath"] = f"VicePeds.materials\\{t}_emissive.png"
            mats[t] = rec
        if info.get("firstPerson"):
            fp_rec = dict(info["firstPerson"])
            if info.get("ik"):
                fp_rec["ik"] = info["ik"]
            fp[t] = fp_rec
        if info.get("rig") and isinstance(info["rig"], dict):
            rig[t] = info["rig"]
        elif info:
            rig[t] = {
                "target": info.get("target") or ("female" if t == "lucia" else "male"),
                "height": info.get("height") or meta.get("height"),
                "hasOwnSkeleton": bool(meta.get("own")),
            }
        if info.get("ik") and isinstance(info["ik"], dict):
            ik[t] = info["ik"]
    for path, obj in (
        (PHYSICS_PROFILES, phys),
        (FACIAL_PROFILES, face),
        (MATERIAL_PROFILES, mats),
        (FIRSTPERSON_PROFILES, fp),
        (RIG_PROFILES, rig),
        (IK_PROFILES, ik),
    ):
        try:
            tmp = path + ".new"
            with open(tmp, "w", encoding="utf-8") as f:
                json.dump(obj, f, indent=1)
            os.replace(tmp, path)
        except OSError:
            pass


def carrier_height(root, slot="jason"):
    """The actual high-detail mesh for older installs and fits reskinned to the target."""
    part = f"{MODELS}/{CARRIERS[slot]}+hi.zdd"
    data = vicerpf(["cat", part], root)
    def ptr(offset):
        return struct.unpack_from("<Q", data, offset)[0] - 0x50000000
    drawable = ptr(ptr(0x30))
    bounds = struct.unpack_from("<8f", data, drawable + 0x30)
    height = bounds[6] - bounds[2]
    if not 0.1 <= height <= 100:
        raise Stop("Invalid model height in the carrier.")
    return round(height, 3)


def save(record):
    tmp = RECORD + ".new"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(record, f, indent=1)
    # Publish before committing the record. exchange() rolls the archives back on error.
    # A missing or mismatched profile always leaves the stock camera alone.
    profile = CAMERA + ".new"
    with open(profile, "w", encoding="ascii") as f:
        f.write(camera_profile(record["installed"]))
    os.replace(profile, CAMERA)
    write_runtime_profiles(record["installed"])
    try:
        os.replace(tmp, RECORD)
    except BaseException:
        with open(profile, "w", encoding="ascii") as f:
            f.write(camera_profile(load()["installed"]))
        os.replace(profile, CAMERA)
        write_runtime_profiles(load()["installed"])
        raise


def whole(entry, root):
    """Are all of a recorded character's files at ROOT, as they were recorded?"""
    return bool(entry) and all(mark(at(root, rel)) == m for rel, m in entry["files"].items())


# Written by places.py when the game starts while another places.py still waits for it to close (a quick restart,
# GitHub issue 4): the game is held until that one has put the files in, so it can go ahead. The writer keeps it fresh
# while it waits; older than HANDOVER_S means it stopped waiting (or was stopped), and the game may have its files open.
HANDOVER = os.path.join(WORK, "game-starting")
HANDOVER_S = 20
HANDOVER_WAIT_S = 13 * 60  # CustomCharacters.dll holds the game for 15 minutes at most


def handed_over():
    try:
        return time.time() - os.path.getmtime(HANDOVER) < HANDOVER_S
    except OSError:
        return False


def running():
    if os.environ.get("CHARACTERSWAP_STARTING"):  # run by CustomCharacters.dll as the game starts, before it opens its files
        return False
    if handed_over():
        return False
    try:
        out = subprocess.run(["tasklist", "/fo", "csv", "/nh"], capture_output=True, creationflags=QUIET, timeout=60).stdout.decode(errors="replace").lower()
    except (OSError, subprocess.SubprocessError):
        out = ""
    if '"' not in out:
        raise Stop("Couldn't check whether the game is running, so nothing was changed. Try again.")
    return any(f'"{p}"' in out for p in ("vodka.exe", "game_scarlett_master.exe"))


def problems():
    """What is missing on this computer, in the user's words."""
    out = []
    if "WindowsApps" in sys.prefix + sys.executable:  # GitHub issue 3: its writes under AppData go to a private copy
        out.append({"what": "python", "text": "This is the Microsoft Store's Python, which Windows doesn't let write to VODKA's folder "
                    "(the files land in a private copy the game never sees). Install Python from python.org, with Add python.exe "
                    "to PATH ticked, run: py -3 -m pip install pillow, then try again."})
    if not os.path.isfile(os.path.join(GAME, "packs.rpf")):
        out.append({"what": "game", "text": f"The game files aren't at {GAME}."})
    if not os.path.isdir(os.path.join(SET["vodka"], "mods")):
        out.append({"what": "vodka", "text": f"VODKA isn't at {SET['vodka']}."})
    for path, name in ((VICERPF, "the archive tool"), (NAMES, "its list of names"), (os.path.join(ROOT, "tools", "data", "kits.json"), "the list of clothes")):
        if not os.path.isfile(path):
            out.append({"what": "tool", "text": f"Part of VicePeds is missing, {name}: {path}"})
    return out


def game_mark(files=FILES):
    return {rel: mark(at(GAME, rel)) for rel in files}


def mine(here, rel):
    return bool(here) and here["files"].get(rel) == mark(at(RPF, rel))


def slots_of(entry):
    """Who is in whose place in a recorded install. One from before there were places is Jason's, with no source."""
    if not entry:
        return {}
    return entry.get("slots") or {"jason": {"name": entry["name"], "height": entry.get("height")}}


def source(meta):
    """The kept copy of a place's character, or None."""
    path = os.path.join(SOURCES, meta.get("source") or "-")
    return path if meta.get("source") and os.path.isfile(path) else None


def keep_source(glb):
    """Keep a copy of a character's file, under its contents' hash, so that it can be built again next to the other."""
    import hashlib
    h = hashlib.sha1()
    with open(glb, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    name = h.hexdigest()[:20] + ".glb"
    os.makedirs(SOURCES, exist_ok=True)
    if not os.path.isfile(os.path.join(SOURCES, name)):
        shutil.copyfile(glb, os.path.join(SOURCES, name + ".new"))
        os.replace(os.path.join(SOURCES, name + ".new"), os.path.join(SOURCES, name))
    return name


def tidy_sources():
    """Delete kept copies that neither the installed characters nor the ones on the shelf use."""
    r = load()
    used = {m.get("source") for e in (r["installed"], r["shelf"]) for m in slots_of(e).values()}
    for f in os.listdir(SOURCES) if os.path.isdir(SOURCES) else ():
        if f not in used:
            try:
                os.remove(os.path.join(SOURCES, f))
            except OSError:
                pass


def status():
    r, missing = load(), problems()
    here, shelf = r["installed"], r["shelf"]
    intact = whole(here, RPF)
    strange = [rel for rel in FILES if mark(at(RPF, rel)) and not mine(here, rel)]
    slots = slots_of(here) if intact else {}
    return {
        "installed": here["name"] if intact else None,
        "slots": {t: (slots[t]["name"] if t in slots else None) for t in WHO},
        "lost": bool(here) and not intact,  # recorded, but the files were changed or taken away
        "strange": strange,
        "old_game": intact and not missing and here.get("game") != game_mark(here["files"]),
        "body": bool(intact and DATA in here["files"]),
        "body_taken": bool(mark(at(RPF, DATA))) and not mine(here, DATA),  # another mod's data.rpf: no body then
        "shelf": shelf["name"] if whole(shelf, SHELF) else None,
        "problems": missing, "game": GAME, "vodka": SET["vodka"],
    }


# ---------- moving ----------

def move(src, dst):
    """Rename, or copy and delete when the two are on different drives."""
    if os.path.exists(dst):
        raise Stop(f"There is already a file at {dst}")
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    try:
        os.rename(src, dst)
        return
    except OSError as e:
        if getattr(e, "winerror", None) != 17:  # not the same drive
            raise
    part = dst + ".part"
    shutil.copy2(src, part)
    if os.path.getsize(part) != os.path.getsize(src):
        os.remove(part)
        raise Stop(f"Copying to {dst} went wrong")
    os.rename(part, dst)
    os.remove(src)


def clear(folder):
    """Delete one of this tool's own folders."""
    if os.path.dirname(os.path.abspath(folder)) != os.path.abspath(WORK):
        raise ValueError(folder)
    if os.path.isdir(folder):
        shutil.rmtree(folder)


def exchange(new, new_root):
    """Take the installed character's files to the shelf, and put NEW's (at NEW_ROOT) in, or nothing when NEW is None.
    The character that was on the shelf is deleted at the end, unless it is the one that goes in."""
    r = load()
    if running():
        for _ in range(int(os.environ.get("CHARACTERSWAP_WAIT_TRIES") or 1200)):  # 3 s each
            if not say(step="wait", text="Everything is ready. Close the game to finish."):
                raise Stop("The importer was closed while waiting for the game to close, so nothing was changed.")
            time.sleep(3)
            if not running():
                time.sleep(3)  # it lets go of its files a moment after it is gone
                break
        else:
            raise Stop("The game was still open after an hour, so nothing was changed.")
    say(step="install", text="Putting the files in place")
    check_place(r, new["files"] if new else FILES)
    here = r["installed"] if whole(r["installed"], RPF) else None
    clear(OLD)
    moves = []
    again = bool(here and new and new_root != SHELF and here["name"] == new["name"])
    if again:
        moves += [(at(RPF, rel), at(OLD, rel)) for rel in here["files"]]
    elif here and r["shelf"] and new_root != SHELF:
        moves += [(at(SHELF, rel), at(OLD, rel)) for rel in r["shelf"]["files"] if os.path.exists(at(SHELF, rel))]
    if new_root == SHELF:  # through a folder in between, as the two change places
        new_root = OLD
        moves += [(at(SHELF, rel), at(OLD, rel)) for rel in new["files"]]
    if here and not again:
        moves += [(at(RPF, rel), at(SHELF, rel)) for rel in here["files"]]
    if new:
        moves += [(at(new_root, rel), at(RPF, rel)) for rel in new["files"]]
    done = []
    try:
        for src, dst in moves:
            move(src, dst)
            done.append((src, dst))
        if new:
            new["files"] = {rel: mark(at(RPF, rel)) for rel in new["files"]}
        shelf = r["shelf"] if again else here or (None if new and new_root == OLD else r["shelf"])
        save({"installed": new, "shelf": shelf})
    except BaseException as e:
        for src, dst in reversed(done):
            move(dst, src)
        if isinstance(e, PermissionError):
            raise Stop("Windows didn't let go of a game file, so everything was put back as it was. Is the game or its launcher still open?")
        raise
    clear(OLD)


# What VicePeds' vicerpf_mods.dll logs since 1.0.5, when it leaves the game's entry point alone so that loaders which check
# it still load (bbc-mods, issue 5). Older ones change it, and those before 1.0.1 can't open rebuilt files on drive G:.
NEWEST = "left as it is; the start-up".encode("utf-16-le")


def _deploy_if_present(src, dst):
    if not os.path.isfile(src):
        return os.path.isfile(dst)
    try:
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(src, dst + ".new")
        os.replace(dst + ".new", dst)
    except OSError:
        if os.path.exists(dst + ".new"):
            os.remove(dst + ".new")
    return os.path.isfile(dst)


def place_vicecel_core(mods=None):
    """Deploy required ViceCel.asi (Cel Shading / SSS / Emissive / Alpha Core mod), manifest, and cel_core.hlsl."""
    mods_dir = mods or os.path.dirname(RPF)
    ok = _deploy_if_present(VICECEL_MOD, os.path.join(mods_dir, "ViceCel.asi"))
    _deploy_if_present(VICECEL_SHADER, os.path.join(mods_dir, "ViceCel", "cel_core.hlsl"))
    _deploy_if_present(VICECEL_MANIFEST, os.path.join(mods_dir, "ViceCel.manifest.ini"))
    return ok


def place_vicematerials_loader(mods=None):
    """Deploy ViceMaterials.dll, ViceMaterials.asi, and manifest for direct .character material & config loading."""
    mods_dir = mods or os.path.dirname(RPF)
    ok_dll = _deploy_if_present(VICEMATERIALS_DLL, os.path.join(mods_dir, "ViceMaterials.dll"))
    ok_asi = _deploy_if_present(VICEMATERIALS_ASI, os.path.join(mods_dir, "ViceMaterials.asi"))
    _deploy_if_present(VICEMATERIALS_MANIFEST, os.path.join(mods_dir, "ViceMaterials.manifest.ini"))
    return ok_dll and ok_asi


def place_mod_loader(mods=None):
    """Without vicerpf_mods.dll in VODKA's mods folder the game never sees mods\\rpf. One that is there stays, unless it is an
    older one, which can't open rebuilt files when VODKA is on drive G: (every one before 1.0.1, another mod's too).
    Also deploys required ViceCel.asi and ViceMaterials.dll/.asi beside it."""
    if not place_vicecel_core(mods):
        print("warning: ViceCel.asi could not be deployed to mods folder; install ViceCel.asi before launching GTA VI", file=sys.stderr)
    place_vicematerials_loader(mods)
    to = os.path.join(mods or os.path.dirname(RPF), os.path.basename(MOD_LOADER))
    if not os.path.isfile(MOD_LOADER):
        return os.path.exists(to)
    try:
        with open(to, "rb") as f:
            older = NEWEST not in f.read()
    except OSError:
        older = True
    if older:
        try:
            shutil.copyfile(MOD_LOADER, to + ".new")
            os.replace(to + ".new", to)
        except OSError:  # the game is open and uses it: next time
            if os.path.exists(to + ".new"):
                os.remove(to + ".new")
    return os.path.exists(to)


def check_place(r, files=FILES):
    strange = [rel for rel in files if mark(at(RPF, rel)) and not mine(r["installed"], rel)]
    if strange == [DATA]:
        raise Stop(f"{at(RPF, DATA)} is from another mod, and collision that fits the model needs that file. Nothing was changed. "
                   "Untick \"Collision that fits the model\" to install without it.")
    if strange:
        raise Stop(f"{at(RPF, strange[0])} isn't from VicePeds, or something changed it. Another mod may be using it, and "
                   "two mods can't share that file, so nothing was changed. Move it away if you don't need it, then try again.")


# ---------- building ----------

def vicerpf(args, cwd=GAME):
    p = subprocess.run([VICERPF, "--exe", os.path.join(GAME, "game_scarlett_master.exe"), *args], cwd=cwd, capture_output=True,
                       creationflags=QUIET, env={**os.environ, "VICERPF_NAMES": NAMES})
    if p.returncode:
        raise Stop(f"The archive tool stopped ({' '.join(args[:2])}): {p.stderr.decode(errors='replace').strip()[-300:]}")
    return p.stdout


def tool(args, isolated=False):
    """Run one of the tools here and return what it printed; its last line is the reason when it fails."""
    cmd = [sys.executable, *(["-I"] if isolated else []), "-X", "utf8", *args]
    p = subprocess.run(cmd, capture_output=True, creationflags=QUIET, env={**os.environ, "VICERPF_NAMES": NAMES}, cwd=HERE)
    out, err = p.stdout.decode(errors="replace"), p.stderr.decode(errors="replace").strip()
    try:  # what the last build said, for when something looks wrong in game
        with open(os.path.join(WORK, "last_build.txt"), "a", encoding="utf-8") as f:
            f.write(f"== {os.path.basename(args[0])} {' '.join(a for a in args[1:] if not os.path.isabs(a))}\n{out}\n{err}\n")
    except OSError:
        pass
    if p.returncode:
        with open(os.path.join(WORK, "last_error.txt"), "w", encoding="utf-8") as f:
            f.write(out + "\n" + err)
        why = err.splitlines()[-1] if err else "no reason given"
        raise Stop(re.sub(r"^(ValueError|RuntimeError|SystemExit): ", "", why))
    return out


def store_index(path):
    """A texture store's images: sizes and formats, and names."""
    with open(path, "rb") as f:
        head = f.read(4 << 20)
    i = head.find(b"ETPF")
    count = struct.unpack_from("<I", head, i + 8)[0]
    return head[i + 16:i + 16 + 16 * count:1], head[i + 16 + 16 * count:i + 16 + 24 * count], count


def verify(mod, staged):
    """Read the packed files back: the parts, the clothes list and the images are the ones built, the rest is the game's."""
    import solid_body
    import skeleton
    folder = at(mod, MODELS)
    names = sorted(os.listdir(folder))
    for f in names:
        with open(os.path.join(folder, f), "rb") as part:
            if vicerpf(["cat", f"{MODELS}/{f}"], staged) != part.read()[16:]:
                raise Stop(f"{f} didn't come back from the packed file as it was built")
    for f in ("player_story000_00_head_fr1_lat_000_m.zdd", "player_story000_01_head_mr1_cau_000_m_eyes.zdd",
              "player_story000_01_pantsjeans_mr1_002_regular_mw_long_full+hi.zdd"):
        if f not in names and vicerpf(["cat", f"{MODELS}/{f}"], staged) != vicerpf(["cat", f"{MODELS}/{f}"]):
            raise Stop(f"{f} should be the game's own, and it isn't")
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        vicerpf(["convert", "-o", tmp, KITS], staged)
        back = [os.path.join(d, f) for d, _, fs in os.walk(tmp) for f in fs]
        with open(at(mod, KITS) + ".xml", encoding="utf-8") as want, open(back[0], encoding="utf-8") as got:
            if want.read() != got.read():
                raise Stop("the list of clothes didn't come back from the packed file as it was built")
    if os.path.isfile(at(mod, solid_body.BOUNDS_ENTRY) + ".xml"):
        with tempfile.TemporaryDirectory(dir=WORK) as tmp:
            vicerpf(["convert", "-o", tmp, solid_body.BOUNDS_ENTRY], staged)
            back = [os.path.join(d, f) for d, _, fs in os.walk(tmp) for f in fs]
            with open(at(mod, solid_body.BOUNDS_ENTRY) + ".xml", encoding="utf-8") as want, open(back[0], encoding="utf-8") as got:
                if want.read() != got.read():
                    raise Stop("the list of bodies didn't come back from the packed file as it was built")
        for other in ("data.rpf/data/tune/playerinfo.zmt", "data.rpf/data/motiontaskdata.zmt"):
            if vicerpf(["cat", other], staged) != vicerpf(["cat", other]):
                raise Stop(f"{other} should be the game's own, and it isn't")
    for spare, shared_name in ((k["spare"], k["shared"]) for k in skeleton.SKELETONS.values()):
        verify_skeleton(mod, staged, f"{skeleton.FRAGMENTS}/{spare}.zft", f"{skeleton.FRAGMENTS}/{shared_name}.zft")
    verify_images(mod, staged)


def verify_skeleton(mod, staged, bones, shared):
    import skeleton
    if os.path.isfile(at(mod, bones)):
        with open(at(mod, bones), "rb") as f:
            if vicerpf(["cat", bones], staged) != f.read()[16:]:
                raise Stop("the skeleton didn't come back from the packed file as it was built")
        if vicerpf(["cat", shared], staged) != vicerpf(["cat", shared]):
            raise Stop("the skeleton everyone else uses should be the game's own, and it isn't")
        with tempfile.TemporaryDirectory(dir=WORK) as tmp:
            vicerpf(["convert", "-o", tmp, skeleton.PEDS_ENTRY], staged)
            back = [os.path.join(d, f) for d, _, fs in os.walk(tmp) for f in fs]
            with open(at(mod, skeleton.PEDS_ENTRY) + ".xml", encoding="utf-8") as want, open(back[0], encoding="utf-8") as got:
                if want.read() != got.read():
                    raise Stop("the list of people didn't come back from the packed file as it was built")


def verify_images(mod, staged):
    from PIL import Image, ImageChops
    import wardrobe
    sizes, keys, count = store_index(at(staged, STORE))
    if (sizes, keys, count) != store_index(at(GAME, STORE)):
        raise Stop("the packed texture store doesn't hold the game's images")

    def picture(key, root):
        with tempfile.TemporaryDirectory(dir=WORK) as tmp:
            vicerpf(["convert", "-o", tmp, f"{STORE}/{key}"], root)
            got = [os.path.join(d, f) for d, _, fs in os.walk(tmp) for f in fs]
            with Image.open(got[0]) as im:
                return im.convert("RGB")

    def apart(a, b):
        h = ImageChops.difference(a, b).histogram()
        return sum(v % 256 * n for v, n in enumerate(h)) / (3 * a.width * a.height)
    for key in (wardrobe.COLOUR, wardrobe.NORMAL):
        with Image.open(os.path.join(at(mod, STORE), key + ".png")) as im:
            want = im.convert("RGB")
        if apart(picture(key, staged), want) > 12:  # the game's compression alone gives 1 to 3
            raise Stop("a texture didn't come back from the packed file as it was built")
    ours = {int(k, 16) for k in (wardrobe.COLOUR, wardrobe.NORMAL)}
    other = next(k for k in struct.unpack(f"<{count}Q", keys)[count // 2:] if k not in ours)
    if apart(picture(f"{other:016x}", staged), picture(f"{other:016x}", GAME)) > 0:
        raise Stop("another image of the packed texture store changed")


def model_info(glb):
    """Read the fitted target and height before atlas generation."""
    with open(glb, "rb") as f:
        head = f.read(20)
        if head[:4] != b"glTF":
            raise Stop("That isn't a .glb file.")
        doc = json.loads(f.read(struct.unpack_from("<I", head, 12)[0]))
    for node in doc.get("nodes", []) + doc.get("scenes", []):
        own = (node.get("extras") or {}).get("characterswap")
        if own:
            return own
    return {}


def install(glb, name, own=False, fitted=False, slot=None):
    """Put the character in GLB in its place (Jason's or Lucia's, from the skeleton it was fitted to); the other place
    keeps the character it has."""
    fitted = fitted and own  # a character fitted to the target has its body
    missing = problems()
    if missing:
        raise Stop(missing[0]["text"])
    info = model_info(glb)
    target = info.get("target")
    if target not in SLOT_OF:
        raise Stop("Open this file in the importer and install it from there.")
    if slot and SLOT_OF[target] != slot:
        raise Stop(f"This file was fitted to {WHO[SLOT_OF[target]]}'s skeleton, so it can't go in {WHO[slot]}'s place. "
                   f"Set Game skeleton to {'female' if slot == 'lucia' else 'male'} and install again.")
    slot = SLOT_OF[target]
    r = load()
    here = r["installed"] if whole(r["installed"], RPF) else None
    plan = {t: (source(m), m) for t, m in slots_of(here).items() if t != slot}
    plan[slot] = (glb, {"name": name + (OWN if own else ""), "own": own, "fitted": fitted, "height": info.get("height")})
    build_and_place(plan)


def remove(slot):
    """Take the character out of one place; the other keeps its own."""
    r = load()
    here = r["installed"] if whole(r["installed"], RPF) else None
    slots = slots_of(here)
    if slot not in slots:
        raise Stop(f"There is no character from VicePeds in {WHO[slot]}'s place.")
    plan = {t: (source(m), m) for t, m in slots.items() if t != slot}
    if not plan:
        exchange(None, None)
    else:
        build_and_place(plan)


def build_and_place(plan):
    """Build every place in PLAN ({slot: (its .glb, what is known of it)}) into one set of files and put them in."""
    try:
        os.remove(os.path.join(WORK, "last_build.txt"))
    except OSError:
        pass
    for t, (glb, meta) in plan.items():
        if not glb:
            raise Stop(f"{meta['name']} is in {WHO[t]}'s place from before VicePeds kept a copy of each character, so it can't "
                       f"be built again next to the new one. Install {meta['name']} once more in {WHO[t]}'s place, then this one.")
    fitted = any(meta.get("fitted") for _, meta in plan.values())
    files = ALL if fitted else FILES
    check_place(load(), files)
    if running() and not os.environ.get("CHARACTERSWAP_BUILD_WHILE_OPEN"):  # places.py builds while you play, then waits
        raise Stop("The game is open. Close it, then install.")
    need = sum(os.path.getsize(at(GAME, rel)) for rel in files) + (1 << 30)
    for folder in {WORK, RPF if os.path.isdir(RPF) else SET["vodka"]}:
        free = shutil.disk_usage(folder).free
        if free < need:
            raise Stop(f"This needs {need / 2**30:.0f} GB free on drive {os.path.abspath(folder)[:2]}, and it has {free / 2**30:.1f} GB.")
    clear(BUILD)
    mod, staged = (os.path.join(BUILD, n) for n in ("mod", "staged"))
    os.makedirs(BUILD)
    order = [t for t in WHO if t in plan]  # Jason first: Lucia's build goes on top of his
    try:
        for t in order:
            glb, meta = plan[t]
            info = model_info(glb)
            atlas = os.path.join(BUILD, "atlas_" + t)
            region = "full" if len(order) == 1 else "top" if t == "jason" else "bottom"
            say(step="textures", text=f"Combining the textures ({WHO[t]})")
            atlas_args = [os.path.join(HERE, "atlas.py"), os.path.abspath(glb), atlas, "--region", region]
            if info.get("facial", {}).get("keepMouth"):
                atlas_args += ["--skip", "eyelash"]
            tool(atlas_args)
            # Deploy story-slot material_mask.png and emissive.png alongside VicePeds.materials.json for ViceCel MaterialLoader.
            story_mats_dir = os.path.join(os.path.dirname(RPF), "VicePeds.materials")
            for src_name, suffix in (("material_mask.png", "mask.png"), ("emissive.png", "emissive.png")):
                src_p = os.path.join(atlas, src_name)
                if os.path.isfile(src_p):
                    try:
                        os.makedirs(story_mats_dir, exist_ok=True)
                        shutil.copyfile(src_p, os.path.join(story_mats_dir, f"{t}_{suffix}"))
                    except OSError:
                        pass
            say(step="model", text=f"Building the game's model files ({WHO[t]})")
            tool([os.path.join(HERE, "build.py"), "--textures", atlas, "--target", t, "--into", "jeans", "--game", GAME,
                  "--mod", mod, "--vicerpf", VICERPF, *(["--own-skeleton"] if meta.get("own") else []),
                  *(["--body"] if meta.get("fitted") else []),
                  *(["--keep-mouth"] if info.get("facial", {}).get("keepMouth") else [])], isolated=True)
        if len(order) == 2:  # both share the two images: his half and hers
            from PIL import Image
            import wardrobe
            store = at(mod, STORE)
            for picture, key, img_mode in (("colour.png", wardrobe.COLOUR, "RGBA"), ("normal.png", wardrobe.NORMAL, "RGB")):
                with Image.open(os.path.join(BUILD, "atlas_jason", picture)) as top, \
                        Image.open(os.path.join(BUILD, "atlas_lucia", picture)) as bottom:
                    both = top.convert(img_mode)
                    half = both.height // 2
                    both.paste(bottom.convert(img_mode).crop((0, half, both.width, both.height)), (0, half))
                    both.save(os.path.join(store, key + ".png"))
        said = vicerpf(["mod", "check", GAME, mod]).decode(errors="replace")
        if not re.search(r"\b0 errors, 0 warnings", said):
            raise Stop("The built files didn't pass the check: " + said.strip()[-300:])
        say(step="pack", text="Packing the game's archives")
        vicerpf(["mod", "pack", GAME, mod, "-o", staged])
        for rel in files:
            if not os.path.isfile(at(staged, rel)):
                raise Stop(f"The archive tool didn't write {rel}")
        say(step="check", text="Reading everything back to check it")
        verify(mod, staged)
        slots = {}
        for t in order:
            glb, meta = plan[t]
            height = meta.get("height") if meta.get("own") else None
            if type(height) not in (float, int) or not 0.1 <= height <= 100:
                height = carrier_height(staged, t)
            slots[t] = {"name": meta["name"], "own": bool(meta.get("own")), "fitted": bool(meta.get("fitted")),
                        "height": height, "source": keep_source(glb)}
        name = slots["jason"]["name"] if order == ["jason"] else " and ".join(f"{slots[t]['name']} as {WHO[t]}" for t in order)
        exchange({"height": slots["jason"]["height"] if "jason" in slots else None, "name": name, "slots": slots,
                  "game": game_mark(files), "time": time.strftime("%Y-%m-%d %H:%M"),
                  "files": {rel: mark(at(staged, rel)) for rel in files}}, staged)
        if not place_mod_loader():
            raise Stop("The character is in place, but the game needs vicerpf_mods.dll in VODKA's mods folder to show it. It comes with the VicePeds mod.")
    finally:
        try:
            clear(BUILD)
        except OSError:
            pass  # cleared the next time
        tidy_sources()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="do", required=True)
    sub.add_parser("status")
    sub.add_parser("where", help="say which folder the game is in")
    p = sub.add_parser("install")
    p.add_argument("glb")
    p.add_argument("--own-skeleton", action="store_true")
    p.add_argument("--body", action="store_true")
    p.add_argument("--name", required=True)
    p.add_argument("--slot", choices=sorted(WHO))
    p = sub.add_parser("normal")
    p.add_argument("--slot", choices=sorted(WHO), help="only this place; the other keeps its character")
    sub.add_parser("swap")
    p = sub.add_parser("adopt", help="record files that were installed by hand as this character")
    p.add_argument("--name", required=True)
    a = ap.parse_args()
    if a.do == "where":
        say(game=GAME)
        return
    os.makedirs(WORK, exist_ok=True)
    lock = open(os.path.join(WORK, "lock"), "a")
    try:
        if a.do != "status":
            try:
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError:
                raise Stop("Another install is still running.")
        if a.do == "install":
            install(a.glb, a.name, a.own_skeleton, a.body, a.slot)
        elif a.do == "normal" and a.slot:
            remove(a.slot)
        elif a.do == "normal":
            r = load()
            if not whole(r["installed"], RPF):
                raise Stop("There is no character from VicePeds in the game.")
            exchange(None, None)
        elif a.do == "swap":
            r = load()
            if not whole(r["shelf"], SHELF):
                raise Stop("There is no earlier character to bring back.")
            exchange(r["shelf"], SHELF)
        elif a.do == "adopt":
            r, files = load(), {rel: mark(at(RPF, rel)) for rel in FILES}
            if r["installed"] or not all(files.values()):
                raise Stop("Nothing to record.")
            save({**r, "installed": {"name": a.name, "game": game_mark(), "time": time.strftime("%Y-%m-%d %H:%M"), "files": files}})
        say(done=a.do, status=status())
    except Stop as e:
        say(error=str(e))
        return 1
    except Exception as e:  # noqa: BLE001  say it, and keep the details
        import traceback
        with open(os.path.join(WORK, "last_error.txt"), "w", encoding="utf-8") as f:
            traceback.print_exc(file=f)
        say(error=f"Something went wrong ({type(e).__name__}: {e}). Details: {os.path.join(WORK, 'last_error.txt')}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
