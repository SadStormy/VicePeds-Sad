// Portable C++17 unit tests for VicePeds Jiggle Physics solver, KawaiiPhysics Joints/Colliders/XPBD,
// boneTagOf hashing, and 64-slot bone budget.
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
float dist3(const jiggle::Vec3& a, const jiggle::Vec3& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
}  // namespace

int main() {
    // 1. Verify ViceHook's documented GTA VI bone tag hash formula.
    check(vh_ext::boneTagOf("SKEL_HEAD") == 21030, "SKEL_HEAD bone tag == 21030 (0x5226)");
    check(vh_ext::boneTagOf("skel_head") == 21030, "lowercase bone tag folds to uppercase");
    check(vh_ext::boneTagOf("SKEL_R_FOREARM") == 0xD3AB, "SKEL_R_FOREARM bone tag == 0xD3AB");
    check(vh_ext::boneTagOf("SEC_L_Full_Breast") != vh_ext::boneTagOf("SEC_R_Full_Breast"), "L/R breast bone tags distinct");

    // 2. Verify JSON profile parsing (v1 legacy array + v2 KawaiiPhysics object).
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
    check(profiles.size() == 2, "parsed 2 legacy v1 physics profiles");
    check(profiles[0].modelKey == 0x98abec4b79092d2full && profiles[0].bones.size() == 2, "hex model key & 2 bones parsed");
    check(profiles[0].bones[1].stretch > 0.02f && profiles[0].bones[1].boneTag == vh_ext::boneTagOf("SEC_L_Full_Breast"), "stretch & boneTag parsed");
    check(profiles[1].key == "jason" && profiles[1].modelKey == 0, "story slot profile parsed");

    const std::string sampleV2 = R"({
      "abcdef0123456789": {
        "version": 2,
        "bones": [
          {"bone": "BM_L_Butt", "region": "pelvis", "jointType": "elliptical", "stiffness": 10, "damping": 0.35, "maxAngle": 55, "pitchMin": -10, "pitchMax": 55, "yawMin": -30, "yawMax": 30, "radius": 0.02, "boneLength": 0.20, "restPos": [0.12, -0.82, 0.0], "restDir": [0, -1, 0]},
          {"bone": "BM_R_Butt", "region": "pelvis", "jointType": "elliptical", "stiffness": 10, "damping": 0.35, "maxAngle": 55, "pitchMin": -10, "pitchMax": 55, "yawMin": -30, "yawMax": 30, "radius": 0.02, "boneLength": 0.20, "restPos": [-0.12, -0.82, 0.0], "restDir": [0, -1, 0]}
        ],
        "colliders": [
          {"name": "Ground Floor", "type": "planar", "bone": "SKEL_ROOT", "offset": [0, -0.98, 0], "axis": [0, 1, 0], "radius": 0.01, "categoryMask": 63},
          {"name": "Pelvis", "type": "sphere", "bone": "SKEL_Pelvis", "offset": [0, -0.82, 0], "radius": 0.09, "limitOuter": false, "categoryMask": 63}
        ],
        "boneConstraints": [
          {"boneA": "BM_L_Butt", "boneB": "BM_R_Butt", "restLength": 0.24, "compliance": "concrete"}
        ]
      }
    })";
    const auto profilesV2 = jiggle::parseProfilesJson(sampleV2);
    check(profilesV2.size() == 1 && profilesV2[0].modelKey == 0xabcdef0123456789ull &&
              profilesV2[0].bones.size() == 2 && profilesV2[0].colliders.size() == 2 &&
              profilesV2[0].boneConstraints.size() == 1,
          "parsed v2 KawaiiPhysics profile with bones, colliders, and XPBD boneConstraints");
    check(profilesV2[0].bones[0].jointType == jiggle::JointType::Elliptical &&
              profilesV2[0].colliders[0].type == jiggle::ColliderType::Planar &&
              profilesV2[0].boneConstraints[0].boneIdxA == 0 && profilesV2[0].boneConstraints[0].boneIdxB == 1 &&
              profilesV2[0].boneConstraints[0].compliance == jiggle::ComplianceType::Concrete,
          "v2 parser resolved JointType::Elliptical, ColliderType::Planar, and XPBD bone indices");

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
    float peakRx = 0;
    for (int f = 1; f <= 20; ++f) {
        const float y = 0.015f * float(f * f);
        st.step(cfg, 0, y, 0, 0, 1.0f / 60.0f, 1.0f);
        peakRx = std::max(peakRx, std::fabs(st.rx));
    }
    check(peakRx > 1.0f && peakRx <= 30.01f, "forward acceleration drives spring within maxAngle clamp");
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
        breastCfg.pitchMin = -5.0f;
        breastCfg.pitchMax = 22.0f;
        jiggle::SpringState bs;
        bs.step(breastCfg, 0, 0, 0, 0, 1.0f / 60.0f, 1.0f);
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

    // 6. KawaiiPhysics Joint Angle Limits (Ball/Cone, Newton-Eberly Elliptical, Hinge, Planar X/Y/Z).
    {
        // Elliptical Newton-Eberly projection onto asymmetric boundary (pitchMin=-6, pitchMax=20, yawMin=-12, yawMax=12).
        float p = 35.0f, y = 25.0f;
        const bool clamped = jiggle::clampEllipticalAngle(p, y, -6.0f, 20.0f, -12.0f, 12.0f);
        const float ellipNorm = (p * p) / (20.0f * 20.0f) + (y * y) / (12.0f * 12.0f);
        check(clamped && std::fabs(ellipNorm - 1.0f) < 1e-3f && p > 0.0f && y > 0.0f,
              "Newton-Eberly clampEllipticalAngle projects accurately onto positive ellipse boundary");

        float pNeg = -20.0f, yNeg = -15.0f;
        const bool clampedNeg = jiggle::clampEllipticalAngle(pNeg, yNeg, -6.0f, 20.0f, -12.0f, 12.0f);
        const float ellipNegNorm = (pNeg * pNeg) / (6.0f * 6.0f) + (yNeg * yNeg) / (12.0f * 12.0f);
        check(clampedNeg && std::fabs(ellipNegNorm - 1.0f) < 1e-3f && pNeg >= -6.01f,
              "Newton-Eberly clampEllipticalAngle respects tighter negative quadrant pitchMin=-6");

        // Hinge single-axis lock produces zero out-of-plane yaw/roll drift under diagonal excitation.
        jiggle::BoneConfig hingeCfg;
        hingeCfg.boneName = "Skirt_Flap";
        hingeCfg.jointType = jiggle::JointType::Hinge;
        hingeCfg.maxAngle = 40.0f;
        hingeCfg.pitchMin = -10.0f;
        hingeCfg.pitchMax = 40.0f;
        jiggle::SpringState hingeSt;
        hingeSt.step(hingeCfg, 0, 0, 0, 0, 1.0f / 60.0f, 1.0f);
        for (int f = 1; f <= 20; ++f) {
            hingeSt.step(hingeCfg, 0.02f * float(f * f), 0.02f * float(f * f), 0, float(f) * 3.0f, 1.0f / 60.0f, 1.0f);
        }
        check(std::fabs(hingeSt.ry) < 1e-5f && std::fabs(hingeSt.rz) < 1e-5f &&
                  hingeSt.rx >= -10.05f && hingeSt.rx <= 40.05f,
              "JointType::Hinge locks out-of-plane yaw/roll to zero while allowing clamped pitch");

        // PlanarZ lock keeps rz == 0 under lateral acceleration.
        jiggle::BoneConfig planarCfg = hingeCfg;
        planarCfg.jointType = jiggle::JointType::PlanarZ;
        jiggle::SpringState planarSt;
        planarSt.step(planarCfg, 0, 0, 0, 0, 1.0f / 60.0f, 1.0f);
        for (int f = 1; f <= 15; ++f) {
            planarSt.step(planarCfg, 0.03f * float(f * f), 0.01f * float(f * f), 0, 0, 1.0f / 60.0f, 1.0f);
        }
        check(std::fabs(planarSt.rz) < 1e-5f, "JointType::PlanarZ locks Z rotation strictly to zero");
    }

    // 7. KawaiiPhysics Collision Limits (Sphere Inner/Outer, Capsule, Box exterior & interior, Planar floor) + Bone Length.
    {
        // Sphere Inner (push-out)
        jiggle::Vec3 pIn{0.03f, 0.0f, 0.0f};
        const bool hitInner = jiggle::projectSphereLimit(pIn, 0.02f, {0, 0, 0}, 0.10f, false);
        check(hitInner && std::fabs(dist3(pIn, {0, 0, 0}) - 0.12f) < 1e-4f,
              "projectSphereLimit (Inner) pushes bone outside colRadius + boneRadius");

        // Sphere Outer (containment)
        jiggle::Vec3 pOut{0.30f, 0.0f, 0.0f};
        const bool hitOuter = jiggle::projectSphereLimit(pOut, 0.02f, {0, 0, 0}, 0.15f, true);
        check(hitOuter && std::fabs(dist3(pOut, {0, 0, 0}) - 0.13f) < 1e-4f,
              "projectSphereLimit (Outer) pulls bone inside colRadius - boneRadius");

        // Capsule limit
        jiggle::Vec3 pCap{0.04f, 0.10f, 0.0f};
        const bool hitCap = jiggle::projectCapsuleLimit(pCap, 0.02f, {0, 0, 0}, {0, 0.25f, 0}, 0.08f);
        check(hitCap && std::fabs(pCap.x - 0.10f) < 1e-4f && std::fabs(pCap.y - 0.10f) < 1e-4f,
              "projectCapsuleLimit pushes bone cleanly off thigh/torso capsule segment");

        // Box limit (interior minimum-penetration-axis push-out + exterior graze)
        jiggle::Vec3 pBoxIn{0.08f, 0.01f, 0.01f};
        const bool hitBoxIn = jiggle::projectBoxLimit(pBoxIn, 0.02f, {0, 0, 0}, {0.10f, 0.10f, 0.10f});
        check(hitBoxIn && std::fabs(pBoxIn.x - 0.12f) < 1e-4f,
              "projectBoxLimit pushes interior bone out along minimum-penetration face (+X)");

        jiggle::Vec3 pBoxExt{0.11f, 0.0f, 0.0f};
        const bool hitBoxExt = jiggle::projectBoxLimit(pBoxExt, 0.025f, {0, 0, 0}, {0.10f, 0.10f, 0.10f});
        check(hitBoxExt && std::fabs(pBoxExt.x - 0.125f) < 1e-4f,
              "projectBoxLimit resolves exterior sphere-AABB grazing contact");

        // Planar floor limit
        jiggle::Vec3 pFloor{0.0f, -1.08f, 0.0f};
        const bool hitFloor = jiggle::projectPlanarLimit(pFloor, 0.03f, {0, -1.0f, 0}, {0, 1, 0});
        check(hitFloor && std::fabs(pFloor.y - (-0.97f)) < 1e-4f,
              "projectPlanarLimit prevents hair/skirt tips from sinking below floor plane");

        // Exact bone-length preservation under extreme displacement
        jiggle::Vec3 wildTip{5.0f, -9.0f, 3.0f};
        const jiggle::Vec3 root{0.1f, 0.5f, -0.2f};
        jiggle::enforceBoneLength(wildTip, root, 0.18f);
        check(std::fabs(dist3(wildTip, root) - 0.18f) < 1e-4f,
              "enforceBoneLength preserves exact bone length (0.18 m) under extreme impulse");
    }

    // 8. KawaiiPhysics XPBD Bone-to-Bone Constraint (Concrete rigid vs Fat soft compliance) + full solveProfileConstraints().
    {
        jiggle::Vec3 aRig{0.0f, 0.0f, 0.0f}, bRig{0.40f, 0.0f, 0.0f};
        float lamRig = 0.0f;
        jiggle::solveXpbdBoneConstraint(aRig, bRig, 0.20f, jiggle::kXpbdCompliance[static_cast<int>(jiggle::ComplianceType::Concrete)], 1.0f / 120.0f, lamRig);
        const float distConcrete = dist3(aRig, bRig);

        jiggle::Vec3 aFat{0.0f, 0.0f, 0.0f}, bFat{0.40f, 0.0f, 0.0f};
        float lamFat = 0.0f;
        jiggle::solveXpbdBoneConstraint(aFat, bFat, 0.20f, jiggle::kXpbdCompliance[static_cast<int>(jiggle::ComplianceType::Fat)], 1.0f / 120.0f, lamFat);
        const float distFat = dist3(aFat, bFat);

        check(std::fabs(distConcrete - 0.20f) < 1e-3f && distFat > distConcrete + 0.05f && distFat < 0.40f,
              "XPBD solveXpbdBoneConstraint enforces rigid rest length for Concrete and elastic stretch for Fat");

        // Full profile solve on sampleV2: skirt tips start below Ground Floor (-1.01 < -0.98) and tilted slightly;
        // solveProfileConstraints lifts both above floor while preserving exact 0.20 m bone length!
        std::vector<jiggle::SpringState> states(2);
        states[0].rx = 18.0f;
        states[0].ry = 8.0f;
        states[1].rx = 18.0f;
        states[1].ry = -8.0f;
        jiggle::Tuning fullTune;
        fullTune.jointsMode = 2;
        jiggle::solveProfileConstraints(profilesV2[0], states, 1.0f / 120.0f, fullTune);
        const float len0 = dist3(states[0].tipPos, profilesV2[0].bones[0].restPos);
        const float len1 = dist3(states[1].tipPos, profilesV2[0].bones[1].restPos);
        check(states[0].hasTipPos && states[1].hasTipPos &&
                  states[0].tipPos.y >= -0.981f && states[1].tipPos.y >= -0.981f &&
                  std::fabs(len0 - 0.20f) < 1e-3f && std::fabs(len1 - 0.20f) < 1e-3f,
              "solveProfileConstraints enforces Ground Floor collider and exact bone lengths end-to-end");
    }

    // 9. Verify unlimited JSON parsing (>25 bones with chainParent links) + activity-ranked LOD multiplexing.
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

    // 10. Verify bone_budget::Allocator enforces maxSlots, prioritizes Player over distant NPCs,
    // and ranks high-amplitude active bones ahead of low-amplitude bones within the same priority tier.
    bone_budget::Allocator alloc;
    alloc.beginFrame();
    for (int i = 1; i <= 70; ++i) {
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

    // 11. Verify v2 physics JSON parsing for Simple & Advanced configuration modes ("mode" + "simple" object).
    {
        const std::string modeJson = R"({
            "abcdef0123456789": {
                "version": 2,
                "mode": "simple",
                "simple": {
                    "preset": "anime_flow",
                    "bounciness": 1.15,
                    "softness": 1.25,
                    "gravity": 0.95,
                    "wind": 1.30,
                    "regions": {"head": true, "chest": true, "cloth": true, "accessory": false},
                    "autoColliders": true,
                    "clothCohesion": true,
                    "antiClipSafety": true
                },
                "bones": [
                    {"bone": "Ponytail_Root", "region": "head", "jointType": "ball", "stiffness": 9.5, "damping": 0.28, "maxAngle": 55}
                ],
                "colliders": [
                    {"name": "Head", "type": "sphere", "bone": "SKEL_Head", "offset": [0, 0.05, 0], "radius": 0.11}
                ],
                "boneConstraints": []
            },
            "lucia": {
                "version": 2,
                "mode": "advanced",
                "bones": [
                    {"bone": "SEC_L_Full_Breast", "region": "chest", "jointType": "elliptical", "stiffness": 20.0, "damping": 0.42, "pitchMin": -6, "pitchMax": 20}
                ]
            },
            "jason": [
                {"bone": "Ponytail_Root", "stiffness": 12.0, "damping": 0.35}
            ]
        })";
        const auto modeProfiles = jiggle::parseProfilesJson(modeJson);
        check(modeProfiles.size() == 3, "parsed 3 profiles covering simple v2, advanced v2, and legacy v1 array");
        bool sawSimple = false, sawAdvanced = false, sawLegacy = false;
        for (const auto& p : modeProfiles) {
            if (p.key == "abcdef0123456789") {
                sawSimple = (p.configMode == "simple" && p.bones.size() == 1 && p.colliders.size() == 1 &&
                             p.bones[0].boneName == "Ponytail_Root");
            } else if (p.key == "lucia") {
                sawAdvanced = (p.configMode == "advanced" && p.bones.size() == 1 &&
                               p.bones[0].jointType == jiggle::JointType::Elliptical);
            } else if (p.key == "jason") {
                sawLegacy = (p.configMode.empty() && p.bones.size() == 1);
            }
        }
        check(sawSimple && sawAdvanced && sawLegacy,
              "v2 mode ('simple'/'advanced') and nested 'simple' object parsed cleanly alongside legacy v1 arrays");
    }

    printf("%s\n", bad ? "SOME FAILED" : "all good");
    return bad ? 1 : 0;
}
