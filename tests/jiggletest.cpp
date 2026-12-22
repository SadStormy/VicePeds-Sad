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

    // 5. Verify asymmetric anti-clipping limits (pitchMin..pitchMax), wind/airflow, parent chain, and sleep culling.
    {
        jiggle::BoneConfig breastCfg;
        breastCfg.boneName = "SEC_L_Full_Breast";
        breastCfg.boneTag = vh_ext::boneTagOf(breastCfg.boneName);
        breastCfg.stiffness = 18.0f;
        breastCfg.damping = 0.40f;
        breastCfg.gravity = 0.2f;
        breastCfg.inertia = 1.2f;
        breastCfg.maxAngle = 22.0f;
        breastCfg.pitchMin = -5.0f;  // tight inward stop prevents ribcage clipping
        breastCfg.pitchMax = 22.0f;
        jiggle::SpringState bs;
        bs.step(breastCfg, 0, 0, 0, 0, 1.0f / 60.0f, 1.0f);
        // Forward sprint impulse (+Y) drives pitch negative against inward pitchMin (-5 deg) stop;
        // backward impulse (-Y) drives pitch positive against pitchMax (+22 deg) stop.
        bool withinClip = true;
        float minRxSeen = 0.0f;
        for (int f = 1; f <= 30; ++f) {
            const float y = 0.025f * float(f * f);
            bs.step(breastCfg, 0, y, 0, 0, 1.0f / 60.0f, 1.5f);
            minRxSeen = std::min(minRxSeen, bs.rx);
            if (bs.rx < breastCfg.pitchMin - 0.05f || bs.rx > breastCfg.pitchMax + 0.05f) withinClip = false;
        }
        check(withinClip && minRxSeen <= -4.5f, "asymmetric pitchMin (-5 deg) strictly prevents inward ribcage clipping across 30 frames");
        bs.reset();
        bs.step(breastCfg, 0, 0, 0, 0, 1.0f / 60.0f, 1.0f);
        bool withinMax = true;
        float maxRxSeen = 0.0f;
        for (int f = 1; f <= 30; ++f) {
            const float y = -0.025f * float(f * f);
            bs.step(breastCfg, 0, y, 0, 0, 1.0f / 60.0f, 1.5f);
            maxRxSeen = std::max(maxRxSeen, bs.rx);
            if (bs.rx < breastCfg.pitchMin - 0.05f || bs.rx > breastCfg.pitchMax + 0.05f) withinMax = false;
        }
        check(withinMax && maxRxSeen > 10.0f, "asymmetric pitchMax (+22 deg) allows outward bounce while staying strictly bounded");

        // Wind/airflow deflects hair even when stationary, and windScale=0 lets it settle to sleep (0 runtime slots!).
        jiggle::BoneConfig hairCfg;
        hairCfg.boneName = "Ponytail_Root";
        hairCfg.boneTag = vh_ext::boneTagOf(hairCfg.boneName);
        hairCfg.stiffness = 10.0f;
        hairCfg.damping = 0.35f;
        hairCfg.gravity = 0.0f;
        hairCfg.wind = 0.8f;
        hairCfg.maxAngle = 50.0f;
        hairCfg.pitchMin = -35.0f;
        hairCfg.pitchMax = 50.0f;
        jiggle::SpringState hs;
        jiggle::Tuning windy;
        windy.windScale = 1.6f;
        for (int f = 0; f < 60; ++f) hs.step(hairCfg, 0, 0, 0, 0, 1.0f / 60.0f, 1.0f, float(f) / 60.0f, windy);
        check(hs.activityScore() > 0.2f && !hs.sleeping, "wind/airflow excites hair spring continuously");

        jiggle::Tuning calm;
        calm.windScale = 0.0f;
        for (int f = 0; f < 360; ++f) hs.step(hairCfg, 0, 0, 0, 0, 1.0f / 60.0f, 1.0f, float(f) / 60.0f, calm);
        check(hs.sleeping, "stationary settled spring enters sleep state (consumes 0 ViceHook slots)");
    }

    // 6. Verify unlimited JSON parsing (>25 bones with chainParent links) + activity-ranked LOD multiplexing.
    {
        std::string bigJson = R"({"0123456789abcdef": [)";
        for (int i = 0; i < 32; ++i) {
            if (i > 0) bigJson += ",";
            bigJson += R"({"bone": "Strand_)" + std::to_string(i) + R"(", "stiffness": 12.0, "damping": 0.35, "wind": 0.4, "pitchMin": -12, "pitchMax": 40)";
            if (i > 0 && (i % 4) != 0) {
                bigJson += R"(, "chainParent": "Strand_)" + std::to_string(i - 1) + R"(", "chainDepth": )" + std::to_string(i % 4);
            }
            bigJson += "}";
        }
        bigJson += "]}";
        const auto big = jiggle::parseProfilesJson(bigJson);
        check(big.size() == 1 && big[0].bones.size() == 32, "parsed 32 dynamic bones per ped with zero 20-bone limit");
        bool hasLinkedChain = false;
        for (const auto& b : big[0].bones) {
            if (b.chainParentIdx >= 0 && b.chainDepth > 0) hasLinkedChain = true;
        }
        check(hasLinkedChain, "chainParent names resolved into flat chainParentIdx indices");
    }

    // 7. Verify bone_budget::Allocator enforces maxSlots, prioritizes Player over distant NPCs,
    // and ranks high-amplitude active bones ahead of low-amplitude bones within the same priority tier.
    bone_budget::Allocator alloc;
    alloc.beginFrame();
    for (int i = 1; i <= 70; ++i) {
        // Higher tag i has higher activityScore (simulating 70 active player bones multiplexed into 56 slots)
        alloc.submit({Ped{1, 0}, i, bone_budget::Priority::PlayerJiggle, 0.0f, float(i), true, 1, 2, 3, false, 0, 0, 0, 1, 1, 1});
    }
    int highScoreHits = 0;
    const int muxActive = alloc.commit(
        56,
        [&](Ped, int tag, float, float, float) {
            if (tag > 14) ++highScoreHits;
            return true;
        },
        [&](Ped, int) {},
        [&](Ped, int, float, float, float, float, float, float) { return true; },
        [&](Ped, int) {});
    check(muxActive == 56 && highScoreHits == 56, "activity-ranked LOD multiplexing picks the 56 highest-amplitude player bones out of 70");

    // Now test Player vs NPC priority & clean eviction.
    alloc.beginFrame();
    for (int i = 1; i <= 40; ++i) {
        alloc.submit({Ped{1, 0}, i, bone_budget::Priority::PlayerJiggle, 0.0f, 10.0f, true, 1, 2, 3, false, 0, 0, 0, 1, 1, 1});
        alloc.submit({Ped{2, 0}, i, bone_budget::Priority::NpcJiggle, 25.0f, 10.0f, true, 1, 2, 3, false, 0, 0, 0, 1, 1, 1});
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
    rotClrs = 0;
    alloc.beginFrame();
    for (int i = 1; i <= 40; ++i) {
        alloc.submit({Ped{1, 0}, i, bone_budget::Priority::PlayerJiggle, 0.0f, 10.0f, true, 1, 2, 3, false, 0, 0, 0, 1, 1, 1});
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
