// Portable C++17 unit tests for ViceCloth & VicePhysics solver (Bone Cloth, Mesh Cloth, Spring Bone,
// Tapered Colliders, Joint Limits, XPBD / Tether / Distance / Dihedral Bending / Self-Collision),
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

    // 2. Verify JSON profile parsing (v1 legacy array + v2 VicePhysics object).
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
          "parsed v2 VicePhysics profile with bones, colliders, and XPBD boneConstraints");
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

    // 6. VicePhysics Joint Angle Limits (Ball/Cone, Newton-Eberly Elliptical, Hinge, Planar X/Y/Z).
    {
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

        jiggle::BoneConfig planarCfg = hingeCfg;
        planarCfg.jointType = jiggle::JointType::PlanarZ;
        jiggle::SpringState planarSt;
        planarSt.step(planarCfg, 0, 0, 0, 0, 1.0f / 60.0f, 1.0f);
        for (int f = 1; f <= 15; ++f) {
            planarSt.step(planarCfg, 0.03f * float(f * f), 0.01f * float(f * f), 0, 0, 1.0f / 60.0f, 1.0f);
        }
        check(std::fabs(planarSt.rz) < 1e-5f, "JointType::PlanarZ locks Z rotation strictly to zero");
    }

    // 7. VicePhysics Collision Limits (Sphere Outside/Inside, Tapered Capsule, Box exterior & interior, Planar floor) + Bone Length.
    {
        jiggle::Vec3 pIn{0.03f, 0.0f, 0.0f};
        const bool hitInner = jiggle::projectSphereLimit(pIn, 0.02f, {0, 0, 0}, 0.10f, false);
        check(hitInner && std::fabs(dist3(pIn, {0, 0, 0}) - 0.12f) < 1e-4f,
              "projectSphereLimit (Outside) pushes bone outside colRadius + boneRadius");

        jiggle::Vec3 pOut{0.30f, 0.0f, 0.0f};
        const bool hitOuter = jiggle::projectSphereLimit(pOut, 0.02f, {0, 0, 0}, 0.15f, true);
        check(hitOuter && std::fabs(dist3(pOut, {0, 0, 0}) - 0.13f) < 1e-4f,
              "projectSphereLimit (Inside) pulls bone inside colRadius - boneRadius");

        jiggle::Vec3 pCap{0.04f, 0.10f, 0.0f};
        const bool hitCap = jiggle::projectCapsuleLimit(pCap, 0.02f, {0, 0, 0}, {0, 0.25f, 0}, 0.08f);
        check(hitCap && std::fabs(pCap.x - 0.10f) < 1e-4f && std::fabs(pCap.y - 0.10f) < 1e-4f,
              "projectCapsuleLimit pushes bone cleanly off thigh/torso capsule segment");

        jiggle::Vec3 pBoxIn{0.08f, 0.01f, 0.01f};
        const bool hitBoxIn = jiggle::projectBoxLimit(pBoxIn, 0.02f, {0, 0, 0}, {0.10f, 0.10f, 0.10f});
        check(hitBoxIn && std::fabs(pBoxIn.x - 0.12f) < 1e-4f,
              "projectBoxLimit pushes interior bone out along minimum-penetration face (+X)");

        jiggle::Vec3 pBoxExt{0.11f, 0.0f, 0.0f};
        const bool hitBoxExt = jiggle::projectBoxLimit(pBoxExt, 0.025f, {0, 0, 0}, {0.10f, 0.10f, 0.10f});
        check(hitBoxExt && std::fabs(pBoxExt.x - 0.125f) < 1e-4f,
              "projectBoxLimit resolves exterior sphere-AABB grazing contact");

        jiggle::Vec3 pFloor{0.0f, -1.08f, 0.0f};
        const bool hitFloor = jiggle::projectPlanarLimit(pFloor, 0.03f, {0, -1.0f, 0}, {0, 1, 0});
        check(hitFloor && std::fabs(pFloor.y - (-0.97f)) < 1e-4f,
              "projectPlanarLimit prevents hair/skirt tips from sinking below floor plane");

        jiggle::Vec3 wildTip{5.0f, -9.0f, 3.0f};
        const jiggle::Vec3 root{0.1f, 0.5f, -0.2f};
        jiggle::enforceBoneLength(wildTip, root, 0.18f);
        check(std::fabs(dist3(wildTip, root) - 0.18f) < 1e-4f,
              "enforceBoneLength preserves exact bone length (0.18 m) under extreme impulse");
    }

    // 8. VicePhysics XPBD Bone-to-Bone Constraint (Concrete rigid vs Fat soft compliance) + full solveProfileConstraints().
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

    // 11. Verify v2 physics JSON parsing for Simple & Advanced configuration modes.
    {
        const std::string modeJson = R"({
            "abcdef0123456789": {
                "version": 2,
                "mode": "simple",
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
              "v2 mode ('simple'/'advanced') parsed cleanly alongside legacy v1 arrays");
    }

    // 12. ViceCloth & VicePhysics v3 Solvers: DepthCurve, Tapered Capsule (Outside/Inside), Edge Collider,
    // Tether, Distance, Dihedral Triangle Bending, Motion Bounds/Backstop, Self-Collision, Spring Bone, and Mesh Cloth Runtime.
    {
        jiggle::DepthCurve curve{0.40f, 1.0f, 0.25f, true};
        check(std::fabs(jiggle::evalDepthCurve(curve, 0.0f) - 0.40f) < 1e-4f &&
                  std::fabs(jiggle::evalDepthCurve(curve, 0.5f) - 0.25f) < 1e-4f &&
                  std::fabs(jiggle::evalDepthCurve(curve, 1.0f) - 0.10f) < 1e-4f,
              "evalDepthCurve interpolates Root->Tip multipliers accurately");

        // Tapered Capsule Outside push-out at midpoint (rStart=0.12, rEnd=0.04 => rMid=0.08 + boneRadius 0.02 = 0.10)
        jiggle::Vec3 tcOut{0.03f, 0.50f, 0.0f};
        const bool hitTcOut = jiggle::projectTaperedCapsuleLimit(tcOut, 0.02f, {0, 0, 0}, {0, 1, 0}, 0.12f, 0.04f, false);
        check(hitTcOut && std::fabs(tcOut.x - 0.10f) < 1e-4f,
              "projectTaperedCapsuleLimit (Outside) interpolates Start->End radius at midpoint");

        // Tapered Capsule Inside containment (rStart=0.20, rEnd=0.10 => rMid=0.15 - boneRadius 0.02 = 0.13)
        jiggle::Vec3 tcIn{0.35f, 0.50f, 0.0f};
        const bool hitTcIn = jiggle::projectTaperedCapsuleLimit(tcIn, 0.02f, {0, 0, 0}, {0, 1, 0}, 0.20f, 0.10f, true);
        check(hitTcIn && std::fabs(tcIn.x - 0.13f) < 1e-4f,
              "projectTaperedCapsuleLimit (Inside) keeps particle inside tapered containment capsule");

        // Edge Collider prevents cloth edge midpoint from slicing through sphere collider
        jiggle::ColliderConfig sphereCol;
        sphereCol.type = jiggle::ColliderType::Sphere;
        sphereCol.radius = 0.10f;
        jiggle::Vec3 eA{-0.20f, 0.04f, 0.0f}, eB{0.20f, 0.04f, 0.0f};
        const bool hitEdge = jiggle::projectEdgeColliderLimit(eA, eB, 1.0f, 1.0f, 0.02f, sphereCol, {0, 0, 0});
        check(hitEdge && eA.y > 0.11f && eB.y > 0.11f,
              "projectEdgeColliderLimit lifts cloth edge midpoint cleanly out of body collider");

        // Tether constraint clamps stretched particle back within restLen * stretchLimit
        jiggle::Vec3 tPos{0.0f, -0.50f, 0.0f};
        const bool hitTeth = jiggle::solveTetherConstraint(tPos, {0, 0, 0}, 0.25f, 0.30f, 1.02f);
        check(hitTeth && std::fabs(dist3(tPos, {0, 0, 0}) - 0.255f) < 1e-4f,
              "solveTetherConstraint clamps over-stretched cloth node back to root radius");

        // Distance constraint restores rest length cleanly
        jiggle::Vec3 dA{0.0f, 0.0f, 0.0f}, dB{0.30f, 0.0f, 0.0f};
        const bool hitDist = jiggle::solveDistanceConstraint(dA, dB, 0.0f, 1.0f, 0.15f, 1.0f);
        check(hitDist && std::fabs(dist3(dA, dB) - 0.15f) < 1e-4f && std::fabs(dA.x) < 1e-6f,
              "solveDistanceConstraint restores exact rest length while keeping Fixed node anchored");

        // 4-Vertex Dihedral Triangle Bending restores folded wing toward flat restAngle=0
        jiggle::Vec3 b0{0, 0, 0}, b1{0, 1, 0}, b2{-1, 0.5f, 0}, b3{0.5f, 0.5f, 0.866f};
        const bool hitBend = jiggle::solveTriangleBendingConstraint(b0, b1, b2, b3, 0.0f, 1.0f, 0.8f, 0.0f, 0.0f, 0.0f, 1.0f);
        check(hitBend && b3.z < 0.86f && b3.x > 0.50f,
              "solveTriangleBendingConstraint unfolds bent cloth flap toward rest dihedral angle");

        // Motion Bounds (Max Distance + Body Backstop)
        jiggle::Vec3 mbPos{0.0f, 0.0f, -0.05f};  // behind baseNormal +Z
        const bool hitBs = jiggle::solveMotionBoundsConstraint(mbPos, {0, 0, 0}, {0, 0, 1}, true, 0.20f, true, 0.15f, 0.01f, 1.0f);
        check(hitBs && mbPos.z >= -0.011f,
              "solveMotionBoundsConstraint Body Backstop pushes cloth forward out of body surface");

        jiggle::Vec3 mbFar{0.0f, 0.0f, 0.80f};
        const bool hitMaxD = jiggle::solveMotionBoundsConstraint(mbFar, {0, 0, 0}, {0, 0, 1}, true, 0.20f, false, 0.15f, 0.0f, 1.0f);
        check(hitMaxD && std::fabs(mbFar.z - 0.20f) < 1e-4f,
              "solveMotionBoundsConstraint Max Distance clamps cloth drift inside sphere radius");

        // Self-Collision separates overlapping cloth particles
        std::vector<jiggle::Vec3> scPos{{0, 0, 0}, {0.01f, 0, 0}};
        std::vector<float> scInv{1.0f, 1.0f}, scRad{0.015f, 0.015f};
        const int scHits = jiggle::solveSelfCollisionPass(scPos, scInv, scRad, 1.0f);
        check(scHits == 1 && dist3(scPos[0], scPos[1]) >= 0.0299f,
              "solveSelfCollisionPass separates overlapping cloth particles beyond thickness");

        // Spring Bone solver respects FreezeAxis::Y and normalLimitRatio
        jiggle::Vec3 spPos{0, 0, 0}, spPrev{0, 0, 0};
        for (int f = 0; f < 10; ++f) {
            jiggle::solveSpringBoneStep(spPos, spPrev, {0, 0, 0}, {0, 0, 1}, {0, -9.8f, -15.0f},
                                        0.20f, 0.10f, 0.30f, 0.15f, 0.06f, 0.70f, jiggle::FreezeAxis::Y, 1.0f / 60.0f);
        }
        check(std::fabs(spPos.y) < 1e-5f && spPos.z >= -0.06f * 0.30f - 1e-3f,
              "solveSpringBoneStep enforces FreezeAxis::Y lock and inward normalLimitRatio");

        // Full v3 ViceCloth JSON parsing (Bone Cloth + Mesh Cloth proxyNodes + Spring Bone + Tapered Inside Collider)
        const std::string v3Json = R"({
          "fedcba9876543210": {
            "version": 3,
            "mode": "advanced",
            "components": [
              {
                "id": "vc_skirt",
                "name": "Skirt Mesh Cloth",
                "enabled": true,
                "simType": "mesh_cloth",
                "region": "pelvis",
                "params": {
                  "blendWeight": 1.0,
                  "force": {"gravity": 6.0, "gravityDirection": [0, -1, 0], "damping": {"value": 0.06, "start": 1.0, "end": 0.8, "useCurve": true}},
                  "wind": {"influence": 0.9, "frequency": 1.2, "turbulence": 0.5, "movingWind": 1.5},
                  "shapeRestoration": {"distanceStiffness": {"value": 0.9, "start": 1.0, "end": 0.8, "useCurve": true}, "tetherCompression": 0.25, "triangleBendingStiffness": 0.45},
                  "motionBounds": {"useMaxDistance": true, "maxDistance": {"value": 0.25, "start": 0.5, "end": 1.0, "useCurve": true}, "useBackstop": true, "backstopRadius": 0.12, "backstopOffset": 0.01, "stiffness": 1.0},
                  "colliderCollision": {"mode": "edge", "radius": 0.02, "friction": 0.05},
                  "selfCollision": {"mode": "full_mesh", "surfaceThickness": 0.012}
                },
                "proxyNodes": [
                  {"index": 0, "bone": "", "driverBone": "SKEL_Pelvis", "isFixed": true, "depth": 0.0, "pos": [0.0, 0.0, 0.12], "normal": [0, 0, 1]},
                  {"index": 1, "bone": "BM_Stomach_low", "driverBone": "SKEL_Pelvis", "isFixed": false, "depth": 0.5, "pos": [0.0, -0.15, 0.12], "normal": [0, 0, 1]},
                  {"index": 2, "bone": "BM_Stomach_L_low", "driverBone": "SKEL_Pelvis", "isFixed": false, "depth": 1.0, "pos": [0.10, -0.30, 0.12], "normal": [0, 0, 1]}
                ],
                "distanceEdges": [[0, 1, 0.15], [1, 2, 0.1803]],
                "tetherRoots": [[1, 0, 0.15], [2, 0, 0.3162]],
                "bendingTriangles": []
              },
              {
                "id": "vc_bust",
                "name": "Chest Spring",
                "enabled": true,
                "simType": "spring_bone",
                "region": "chest",
                "params": {
                  "springBone": {"useSpring": true, "elasticity": 0.24, "stiffness": 0.30, "limitDistance": 0.05, "freezeAxis": "y"}
                },
                "bones": [{"bone": "SEC_L_Full_Breast"}]
              }
            ],
            "bones": [
              {"bone": "BM_Stomach_low", "region": "pelvis", "simType": "mesh_cloth", "stiffness": 8.0, "damping": 0.25},
              {"bone": "SEC_L_Full_Breast", "region": "chest", "simType": "spring_bone", "stiffness": 20.0, "damping": 0.38}
            ],
            "colliders": [
              {"name": "L Thigh", "type": "capsule", "bone": "SKEL_L_Thigh", "offset": [0, -0.18, 0], "axis": [0, -1, 0], "radius": 0.095, "radiusEnd": 0.065, "length": 0.34, "bound": "outside"}
            ]
          }
        })";
        const auto v3Profs = jiggle::parseProfilesJson(v3Json);
        check(v3Profs.size() == 1 && v3Profs[0].schemaVersion == 3 && v3Profs[0].components.size() == 2,
              "parsed v3 ViceCloth profile with Mesh Cloth + Spring Bone components");
        check(v3Profs[0].bones.size() == 1 && v3Profs[0].bones[0].boneName == "SEC_L_Full_Breast" &&
                  v3Profs[0].bones[0].simType == jiggle::SimType::SpringBone &&
                  v3Profs[0].bones[0].freezeAxis == jiggle::FreezeAxis::Y,
              "v3 parser deduplicated Mesh Cloth proxy bones from flat bones[] and bound Spring Bone freezeAxis");
        check(v3Profs[0].colliders.size() == 1 &&
                  std::fabs(v3Profs[0].colliders[0].radius - 0.095f) < 1e-4f &&
                  std::fabs(v3Profs[0].colliders[0].radiusEnd - 0.065f) < 1e-4f,
              "v3 parser preserved tapered capsule radiusEnd (0.095 -> 0.065)");

        // Step Mesh Cloth Verlet runtime across 25 frames of walking + wind and verify finite, bounded offsets!
        jiggle::MeshClothRuntime mrt;
        const auto& mcComp = v3Profs[0].components[0];
        mrt.reset(mcComp);
        jiggle::Tuning mcTune;
        mcTune.windScale = 1.2f;
        mcTune.jointsMode = 2;
        for (int f = 0; f < 25; ++f) {
            jiggle::stepMeshClothComponent(mcComp, mrt, v3Profs[0].colliders,
                                           0.0f, float(f) * 0.04f, 0.0f, 0.0f, 1.0f / 60.0f, 1.0f, float(f) / 60.0f, mcTune);
        }
        const float fixedOff = dist3(mrt.offsets[0], {0, 0, 0});
        const float moveOff = dist3(mrt.offsets[2], {0, 0, 0});
        check(fixedOff < 1e-6f && std::isfinite(moveOff) && moveOff > 0.002f && moveOff <= 0.451f,
              "stepMeshClothComponent keeps Fixed root locked while smoothly animating painted Move proxy nodes");
    }

    printf("%s\n", bad ? "SOME FAILED" : "all good");
    return bad ? 1 : 0;
}
