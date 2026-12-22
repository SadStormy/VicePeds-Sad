// Portable C++17 unit test for facial animation, blinking, clamped eye gaze, lip-sync envelope,
// JSON profile parsing, and shared 56-slot bone_budget arbitration with jiggle physics.
// Build & run on Linux:
//   g++ -std=c++17 -O2 -Wall -Wextra -Werror -DVP_UNIT_TEST -Iplugin/src tests/facialtest.cpp plugin/src/facial.cpp -o facialtest && ./facialtest
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "bone_budget.h"
#include "facial.h"

namespace {
int g_passed = 0;
#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            std::exit(1);                                                                \
        }                                                                                \
        ++g_passed;                                                                      \
    } while (0)
}  // namespace

int main() {
    // 1. JSON profile parser for custom ped hex key (all 19 GTA VI facial bones + arkitCount=52) + story slot key.
    const std::string json = R"({
        "0123456789abcdef": {
            "hasFacial": true,
            "arkitCount": 52,
            "jaw": "FB_Jaw",
            "chin": "BM_Chin",
            "eyeL": "FB_L_Eyeball",
            "eyeR": "FB_R_Eyeball",
            "lidL": "FB_Retargeting_L_EyeLid",
            "lidR": "FB_Retargeting_R_EyeLid",
            "browL": "FB_Retargeting_L_EyebrowInner",
            "browR": "FB_Retargeting_R_EyebrowInner",
            "browOutL": "FB_Retargeting_L_EyebrowOuter",
            "browOutR": "FB_Retargeting_R_EyebrowOuter",
            "lipUpper": "FB_Retargeting_C_LipUpper",
            "lipUpperL": "FB_Retargeting_L_LipUpper",
            "lipUpperR": "FB_Retargeting_R_LipUpper",
            "lipLower": "FB_Retargeting_C_LipLower",
            "lipCornerL": "FB_Retargeting_L_LipLower",
            "lipCornerR": "FB_Retargeting_R_LipLower",
            "cheekL": "FB_Retargeting_L_Cheek",
            "cheekR": "FB_Retargeting_R_Cheek",
            "nose": "FB_Retargeting_NoseTip",
            "tongue": "FB_Tongue_Root",
            "jawMaxDeg": 24.0,
            "eyeMaxH": 22.0,
            "eyeMaxV": 15.0,
            "lipAmp": 1.1,
            "blinkAmp": 1.0
        },
        "lucia": {
            "hasFacial": true,
            "jaw": "FB_Jaw",
            "jawMaxDeg": 20.0
        }
    })";
    auto profiles = facial::parseProfilesJson(json);
    CHECK(profiles.size() == 2);
    CHECK(profiles[0].modelKey == 0x0123456789abcdefULL);
    CHECK(profiles[0].arkitCount == 52);
    CHECK(profiles[0].jawTag == vh_ext::boneTagOf("FB_Jaw"));
    CHECK(profiles[0].chinTag == vh_ext::boneTagOf("BM_Chin"));
    CHECK(profiles[0].eyeLTag == vh_ext::boneTagOf("FB_L_Eyeball"));
    CHECK(profiles[0].lidLTag == vh_ext::boneTagOf("FB_Retargeting_L_EyeLid"));
    CHECK(profiles[0].browOutLTag == vh_ext::boneTagOf("FB_Retargeting_L_EyebrowOuter"));
    CHECK(profiles[0].lipUpperTag == vh_ext::boneTagOf("FB_Retargeting_C_LipUpper"));
    CHECK(profiles[0].cheekLTag == vh_ext::boneTagOf("FB_Retargeting_L_Cheek"));
    CHECK(profiles[0].noseTag == vh_ext::boneTagOf("FB_Retargeting_NoseTip"));
    CHECK(profiles[0].tongueTag == vh_ext::boneTagOf("FB_Tongue_Root"));
    CHECK(std::fabs(profiles[0].jawMaxDeg - 24.0f) < 1e-3f);
    CHECK(profiles[1].key == "lucia" && profiles[1].modelKey == 0);

    // 2. Blink triggers cleanly within 6.5s and returns to 0 after ~140ms, populating ARKit eyeBlinkLeft/Right.
    facial::PedFaceState st;
    st.reset(12345u);
    facial::PedFaceInput in{};
    float maxBlink = 0.0f;
    float maxArkitBlink = 0.0f;
    for (int i = 0; i < 650; ++i) {
        auto out = st.step(profiles[0], in, 1.0f / 60.0f);
        if (out.lidLCloseDeg > maxBlink) maxBlink = out.lidLCloseDeg;
        if (out.arkit.w[facial::AK_EyeBlinkLeft] > maxArkitBlink) maxArkitBlink = out.arkit.w[facial::AK_EyeBlinkLeft];
    }
    CHECK(maxBlink > 20.0f);
    CHECK(maxBlink <= 29.0f);
    CHECK(maxArkitBlink > 0.7f && maxArkitBlink <= 1.01f);

    // 3. Eye gaze clamps strictly within [-eyeMaxH, +eyeMaxH] and [-eyeMaxV, +eyeMaxV] and drives ARKit eyeLook*.
    in.gazeYawDeg = 85.0f;
    in.gazePitchDeg = -60.0f;
    facial::PedFaceOutput gazeOut{};
    for (int i = 0; i < 60; ++i) gazeOut = st.step(profiles[0], in, 1.0f / 60.0f);
    CHECK(gazeOut.eyeYawDeg > 15.0f && gazeOut.eyeYawDeg <= profiles[0].eyeMaxH + 1e-3f);
    CHECK(gazeOut.eyePitchDeg < -10.0f && gazeOut.eyePitchDeg >= -profiles[0].eyeMaxV - 1e-3f);
    CHECK(gazeOut.arkit.w[facial::AK_EyeLookDownLeft] > 0.5f &&
          gazeOut.arkit.w[facial::AK_EyeLookInLeft] > 0.5f &&
          gazeOut.arkit.w[facial::AK_EyeLookOutRight] > 0.5f);

    // 4. Multi-phoneme ARKit lip-sync opens jaw + drives mouthFunnel/Pucker/Stretch and decays cleanly.
    in.gazeYawDeg = 0.0f;
    in.gazePitchDeg = 0.0f;
    in.speaking = true;
    float peakJaw = 0.0f;
    float peakFunnel = 0.0f;
    for (int i = 0; i < 90; ++i) {
        auto out = st.step(profiles[0], in, 1.0f / 60.0f);
        if (out.jawPitchDeg > peakJaw) peakJaw = out.jawPitchDeg;
        if (out.arkit.w[facial::AK_MouthFunnel] > peakFunnel) peakFunnel = out.arkit.w[facial::AK_MouthFunnel];
    }
    CHECK(peakJaw > 8.0f && peakJaw <= profiles[0].jawMaxDeg + 1e-3f);
    CHECK(peakFunnel > 0.05f);
    in.speaking = false;
    facial::PedFaceOutput afterSpeech{};
    for (int i = 0; i < 60; ++i) afterSpeech = st.step(profiles[0], in, 1.0f / 60.0f);
    CHECK(afterSpeech.jawPitchDeg < 0.25f);

    // 5. ARKit FACS Mood overrides: Happy (AU12+AU6 smile+cheek), Angry (AU4+AU9 brow+nose), Dead (eyes shut).
    in.forcedMood = facial::Mood::Happy;
    facial::PedFaceOutput happyOut{};
    for (int i = 0; i < 60; ++i) happyOut = st.step(profiles[0], in, 1.0f / 60.0f);
    CHECK(happyOut.lipSmileDeg > 8.0f && happyOut.arkit.w[facial::AK_CheekSquintLeft] > 0.3f && happyOut.cheekLiftDeg < -1.0f);

    in.forcedMood = facial::Mood::Angry;
    facial::PedFaceOutput angryOut{};
    for (int i = 0; i < 60; ++i) angryOut = st.step(profiles[0], in, 1.0f / 60.0f);
    CHECK(angryOut.browPitchDeg > 5.0f && angryOut.arkit.w[facial::AK_NoseSneerLeft] > 0.25f && angryOut.noseSneerDeg < -1.0f);

    in.dead = true;
    auto deadOut = st.step(profiles[0], in, 1.0f / 60.0f);
    CHECK(deadOut.lidLCloseDeg > 25.0f);
    CHECK(facial::AK_Count == 52);

    // 6. Shared bone_budget arbitration: PlayerJiggle > PlayerFacial > NpcFacial > NpcJiggle under 56-slot cap.
    bone_budget::Allocator alloc;
    alloc.beginFrame();
    Ped player{1, 0};
    Ped npc{2, 0};
    for (int i = 1; i <= 20; ++i) {
        bone_budget::Request r{};
        r.ped = player;
        r.boneTag = 1000 + i;
        r.priority = bone_budget::Priority::PlayerJiggle;
        r.hasRot = true;
        r.rx = 5.0f;
        alloc.submit(r);
    }
    for (int i = 1; i <= 10; ++i) {
        bone_budget::Request r{};
        r.ped = player;
        r.boneTag = 2000 + i;
        r.priority = bone_budget::Priority::PlayerFacial;
        r.hasRot = true;
        r.rx = 10.0f;
        alloc.submit(r);
    }
    for (int i = 1; i <= 30; ++i) {
        bone_budget::Request r{};
        r.ped = npc;
        r.boneTag = 3000 + i;
        r.priority = bone_budget::Priority::NpcFacial;
        r.distanceSq = static_cast<float>(i);
        r.hasRot = true;
        r.rx = 8.0f;
        alloc.submit(r);
    }
    for (int i = 1; i <= 20; ++i) {
        bone_budget::Request r{};
        r.ped = npc;
        r.boneTag = 4000 + i;
        r.priority = bone_budget::Priority::NpcJiggle;
        r.distanceSq = static_cast<float>(i);
        r.hasRot = true;
        r.rx = 4.0f;
        alloc.submit(r);
    }
    int playerJiggleApplied = 0, playerFacialApplied = 0, npcFacialApplied = 0, npcJiggleApplied = 0;
    const int committed = alloc.commit(
        bone_budget::kMaxManaged,
        [&](Ped, int tag, float, float, float) {
            if (tag >= 1000 && tag < 2000) ++playerJiggleApplied;
            else if (tag >= 2000 && tag < 3000) ++playerFacialApplied;
            else if (tag >= 3000 && tag < 4000) ++npcFacialApplied;
            else if (tag >= 4000) ++npcJiggleApplied;
            return true;
        },
        [](Ped, int) {},
        [](Ped, int, float, float, float, float, float, float) { return true; },
        [](Ped, int) {});
    CHECK(committed == bone_budget::kMaxManaged);
    CHECK(playerJiggleApplied == 20);
    CHECK(playerFacialApplied == 10);
    CHECK(npcFacialApplied == 26);
    CHECK(npcJiggleApplied == 0);

    std::printf("facialtest: %d assertions passed\n", g_passed);
    return 0;
}
