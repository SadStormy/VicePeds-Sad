"""Read-only diagnostic probe for GTA VI skeleton (.zft) facial & physics bones and drawable part skeletons.

Run once against your local GTA VI Xbox 1.0.2.1 folder on Windows:

    python tools/zdd/bone_probe.py --game "C:\\Games\\GTA6\\GTA6 Xbox"

Reports:
  1. Exact bone counts and presence of every VicePeds Physics & Facial target bone in both
     ambient_malebodyalien.zft (male) and ambient_femalebb.zft (female).
  2. Drawable +0x18 part-skeleton presence on head/eye/pants .zdd files in metapeds_player.rpf.
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
from zdd import Res, bones_of  # noqa: E402

DEFAULT_VICERPF = os.path.join(ROOT, "external", "vicerpf", "target", "release", "vicerpf.exe")
FRAGMENTS = "packs.rpf/packs/base/models/metaped_fragments.rpf"
MODELS = "packs.rpf/packs/base/models/metapeds_player.rpf"

CHECK_PHYSICS = [
    "SEC_L_Full_Breast", "SEC_L_Mid_Breast", "BM_L_Breast",
    "SEC_R_Full_Breast", "SEC_R_Mid_Breast", "BM_R_Breast",
    "BM_L_Pectoralis", "BM_R_Pectoralis",
    "Ponytail_Root",
    "EarRig_L_Lobe", "EarRig_R_Lobe", "EarRig_L_Top", "EarRig_R_Top",
    "EarRig_L_Side", "EarRig_R_Side",
    "FB_Earring_L_Root", "FB_Earring_R_Root",
    "PH_Hat", "PH_Headphone", "HatBand0", "HatBand1", "HatBand2",
    "BM_L_Butt", "BM_R_Butt", "BM_Stomach_low",
    "Tuck_L_Tgt", "Tuck_R_Tgt",
    "HH_L_WaistRear", "HH_R_WaistRear", "HH_R_WaistFront",
    "PH_L_StrapHip", "PH_R_StrapHip",
    "PH_BackpackPlayer", "PH_DufflePlayer_SM",
    "PH_L_StrapShoulder", "PH_R_StrapShoulder",
    "MH_Choker_Spr_01",
]

CHECK_FACIAL = [
    "FACIAL_C_FacialRoot",
    "FB_Root", "FB_Jaw",
    "FB_L_Eyeball", "FB_R_Eyeball", "FB_C_Eyeball",
    "FB_RetargetingRoot", "FB_Retargeting_Jaw",
    "FB_Retargeting_L_EyeLid", "FB_Retargeting_R_EyeLid",
    "FB_Retargeting_L_EyebrowInner", "FB_Retargeting_L_EyebrowOuter",
    "FB_Retargeting_R_EyebrowInner", "FB_Retargeting_R_EyebrowOuter",
    "FB_Retargeting_C_LipUpper", "FB_Retargeting_L_LipUpper", "FB_Retargeting_R_LipUpper",
    "FB_Retargeting_C_LipLower", "FB_Retargeting_L_LipLower", "FB_Retargeting_R_LipLower",
    "FB_Retargeting_L_Cheek", "FB_Retargeting_R_Cheek",
    "BM_Chin", "BM_L_Cheek", "BM_R_Cheek",
    "MH_L_JawFlexIn", "MH_R_JawFlexIn",
    "FB_Tongue_Root",
]


def run_vrpf(exe, game, *args):
    p = subprocess.run([exe, *args], cwd=game, capture_output=True)
    if p.returncode != 0:
        raise RuntimeError(f"vicerpf {' '.join(args)} failed: {p.stderr.decode(errors='replace').strip()}")
    return p.stdout


def probe_fragment(exe, game, frag_name):
    print(f"\n=== Fragment: {frag_name}.zft ===")
    raw = run_vrpf(exe, game, "cat", f"{FRAGMENTS}/{frag_name}.zft")
    r = Res(raw, len(raw))
    bones = bones_of(r)
    names = {b["name"] for b in bones}
    print(f"  Total bones in .zft: {len(bones)}")
    for label, group in (("Physics slots", CHECK_PHYSICS), ("Facial slots", CHECK_FACIAL)):
        present = [n for n in group if n in names]
        missing = [n for n in group if n not in names]
        print(f"  {label}: {len(present)}/{len(group)} present")
        if present:
            print("    present:", ", ".join(present))
        if missing:
            print("    missing:", ", ".join(missing))
    # Also dump all FB_ / Ponytail / EarRig / MH_Chest / MH_Buttock matching bones found in the .zft
    extra = sorted(n for n in names if n.startswith(("FB_", "Ponytail", "EarRig", "SEC_", "HatBand")) or "Chest" in n or "Buttock" in n or "Pec" in n)
    print(f"  Matching extra bones ({len(extra)}):", ", ".join(extra[:40]) + (" ..." if len(extra) > 40 else ""))


def probe_drawables(exe, game):
    print("\n=== Drawable +0x18 Part-Skeleton Check ===")
    samples = [
        "player_story000_01_pantswork_mr1_000_regular_mw_long_full.zdd",
        "player_story000_00_pantsjeans_fr1_001_slim_hw_long_full.zdd",
        "player_story000_01_head_mr1_cau_000_m.zdd",
        "player_story000_00_head_fr1_lat_000_m.zdd",
        "player_story000_01_head_mr1_cau_000_m_eyes.zdd",
    ]
    for name in samples:
        try:
            raw = run_vrpf(exe, game, "cat", f"{MODELS}/{name}")
            r = Res(raw, len(raw))
            drawable = r.ptr(r.ptr(0x30))
            skel_ptr = r.u64(drawable + 0x18)
            print(f"  {name}: drawable+0x18 skeleton ptr = 0x{skel_ptr:016x} ({'PRESENT' if skel_ptr else 'NULL'})")
        except Exception as e:
            print(f"  {name}: {e}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", required=True, help="Path to GTA6 Xbox 1.0.2.1 folder")
    ap.add_argument("--vicerpf", default=DEFAULT_VICERPF)
    a = ap.parse_args()
    for frag in ("ambient_malebodyalien", "ambient_femalebb"):
        probe_fragment(a.vicerpf, a.game, frag)
    probe_drawables(a.vicerpf, a.game)


if __name__ == "__main__":
    main()
