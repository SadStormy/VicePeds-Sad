// Portable C++17 unit tests for VicePeds Jiggle Physics solver, boneTagOf hashing, and 64-slot bone budget.
#include <cmath>
#include <cstdio>
#include <vector>

#include "bone_budget.h"
#include "jiggle.h"
#include "vh_ext.h"

namespace {
int bad = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++bad;
}
}  // namespace

int main() {
    // 1. Verify ViceHook's documented GTA VI bone tag hash formula.
    check(vh_ext::boneTagOf("SKEL_HEAD") == 21030, "SKEL_HEAD bone tag == 21030 (0x5226)");
    check(vh_ext::boneTagOf("skel_head") == 21030, "lowercase bone tag folds to uppercase");
    check(vh_ext::boneTagOf("SKEL_R_FOREARM") == 0xD3AB, "SKEL_R_FOREARM bone tag == 0xD3AB");
    check(vh_ext::boneTagOf("SEC_L_Full_Breast") != vh_ext::boneTagOf("SEC_R_Full_Breast"), "L/R breast bone tags distinct");

    // 2. Verify JSON profile parsing.
    const std::string sample = R"({
      "98abec4b79092d2f": [
        {"bone": "Ponytail_Root", "stiffness": 9.0, "damping": 0.26, "gravity": 0.85, "inertia": 1.2, "maxAngle": 55, "stretch": 0},
        {"bone": "SEC_L_Full_Breast", "stiffness": 18.0, "damping": 0.38, "gravity": 0.25, "inertia": 1.0, "maxAngle": 18, "stretch": 0.025}
      ],
      "jason": [
        {"bone": "PH_BackpackPlayer", "stiffness": 10.0, "damping": 0.35, "gravity": 0.8, "inertia": 1.1, "maxAngle": 42, "stretch": 0}
      ]
    })";
    const auto profiles = jiggle::parseProfilesJson(sample);
    check(profiles.size() == 2, "parsed 2 physics profiles");
    check(profiles[0].modelKey == 0x98abec4b79092d2full && profiles[0].bones.size() == 2, "hex model key & 2 bones parsed");
    check(profiles[0].bones[1].stretch > 0.02f && profiles[0].bones[1].boneTag == vh_ext::boneTagOf("SEC_L_Full_Breast"), "stretch & boneTag parsed");
    check(profiles[1].key == "jason" && profiles[1].modelKey == 0, "story slot profile parsed");

    // 3. Verify spring reacts to acceleration, clamps to maxAngle, and damps back to rest.
    jiggle::BoneConfig cfg;
    cfg.boneName = "Ponytail_Root";
    cfg.boneTag = vh_ext::boneTagOf(cfg.boneName);
    cfg.stiffness = 14.0f;
    cfg.damping = 0.35f;
    cfg.gravity = 0.0f;
    cfg.inertia = 1.0f;
    cfg.maxAngle = 30.0f;
    cfg.stretch = 0.03f;

    jiggle::SpringState st;
    st.step(cfg, 0, 0, 0, 0, 1.0f / 60.0f, 1.0f);
    // Sudden forward sprint acceleration (+Y)
    float peakRx = 0;
    for (int f = 1; f <= 20; ++f) {
        const float y = 0.015f * float(f * f);
        st.step(cfg, 0, y, 0, 0, 1.0f / 60.0f, 1.0f);
        peakRx = std::max(peakRx, std::fabs(st.rx));
    }
    check(peakRx > 1.0f && peakRx <= 30.01f, "forward acceleration drives spring within maxAngle clamp");
    // Stop moving and let it settle over 4 seconds
    const float lastY = 0.015f * 400.0f;
    for (int f = 0; f < 240; ++f) st.step(cfg, 0, lastY, 0, 0, 1.0f / 60.0f, 1.0f);
    check(std::fabs(st.rx) < 0.25f && std::fabs(st.wx) < 0.5f, "spring damps back near rest after stopping");

    // 4. Verify teleport spike (> 1.5m jump) does not explode spring.
    st.step(cfg, 500.0f, 500.0f, 50.0f, 0, 1.0f / 60.0f, 1.0f);
    check(std::fabs(st.rx) < 1.0f && std::fabs(st.wx) < 1.0f, "teleport spike safely ignored");

    // 5. Verify bone_budget::Allocator enforces maxSlots and prioritizes Player over distant NPCs.
    bone_budget::Allocator alloc;
    alloc.beginFrame();
    for (int i = 1; i <= 40; ++i) {
        alloc.submit({Ped{1, 0}, i, bone_budget::Priority::PlayerJiggle, 0.0f, true, 1, 2, 3, false, 0, 0, 0, 1, 1, 1});
        alloc.submit({Ped{2, 0}, i, bone_budget::Priority::NpcJiggle, 25.0f, true, 1, 2, 3, false, 0, 0, 0, 1, 1, 1});
    }
    int rotSets = 0, rotClrs = 0, playerSets = 0;
    const int active = alloc.commit(
        56,
        [&](Ped p, int, float, float, float) {
            ++rotSets;
            if (p.a == 1) ++playerSets;
            return true;
        },
        [&](Ped, int) { ++rotClrs; },
        [&](Ped, int, float, float, float, float, float, float) { return true; },
        [&](Ped, int) {});
    check(active == 56 && rotSets == 56, "budget caps total overrides at 56");
    check(playerSets == 40, "all 40 player bones preserved ahead of NPCs");

    // Next frame: drop all NPCs, confirm their 16 slots are cleared.
    alloc.beginFrame();
    for (int i = 1; i <= 40; ++i) {
        alloc.submit({Ped{1, 0}, i, bone_budget::Priority::PlayerJiggle, 0.0f, true, 1, 2, 3, false, 0, 0, 0, 1, 1, 1});
    }
    alloc.commit(
        56,
        [&](Ped, int, float, float, float) { return true; },
        [&](Ped, int) { ++rotClrs; },
        [&](Ped, int, float, float, float, float, float, float) { return true; },
        [&](Ped, int) {});
    check(rotClrs == 16, "evicted 16 NPC slots explicitly cleared via pedBoneRotationClear");

    printf("%s\n", bad ? "SOME FAILED" : "all good");
    return bad ? 1 : 0;
}
