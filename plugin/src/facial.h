// Runtime ARKit 52 FACS facial animation, eye gaze/blink, multi-phoneme lip-sync, and expression driver.
// Evaluates all 52 canonical Apple ARKit FACS weights every frame and projects them onto all 19 verified
// GTA VI facial bones (FB_Jaw, BM_Chin, FB_L/R_Eyeball, FB_Retargeting_*_EyeLid, EyebrowInner/Outer,
// LipUpper/Lower, Cheek, NoseTip, FB_Tongue_Root) via ViceHook pedBoneRotationSet & bone_budget::Allocator.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "bone_budget.h"

namespace facial {

enum class Mood : int {
    Auto = 0,
    Neutral = 1,
    Happy = 2,
    Angry = 3,
    Sad = 4,
    Surprised = 5,
    Focused = 6,
    Pain = 7,
};

// Canonical Apple ARKit 52 FACS blendshape indices.
enum ArkitId : int {
    AK_BrowDownLeft = 0,
    AK_BrowDownRight,
    AK_BrowInnerUp,
    AK_BrowOuterUpLeft,
    AK_BrowOuterUpRight,
    AK_EyeBlinkLeft,
    AK_EyeBlinkRight,
    AK_EyeLookDownLeft,
    AK_EyeLookDownRight,
    AK_EyeLookInLeft,
    AK_EyeLookInRight,
    AK_EyeLookOutLeft,
    AK_EyeLookOutRight,
    AK_EyeLookUpLeft,
    AK_EyeLookUpRight,
    AK_EyeSquintLeft,
    AK_EyeSquintRight,
    AK_EyeWideLeft,
    AK_EyeWideRight,
    AK_JawForward,
    AK_JawLeft,
    AK_JawOpen,
    AK_JawRight,
    AK_MouthClose,
    AK_MouthFunnel,
    AK_MouthPucker,
    AK_MouthLeft,
    AK_MouthRight,
    AK_MouthSmileLeft,
    AK_MouthSmileRight,
    AK_MouthFrownLeft,
    AK_MouthFrownRight,
    AK_MouthDimpleLeft,
    AK_MouthDimpleRight,
    AK_MouthStretchLeft,
    AK_MouthStretchRight,
    AK_MouthRollLower,
    AK_MouthRollUpper,
    AK_MouthShrugLower,
    AK_MouthShrugUpper,
    AK_MouthPressLeft,
    AK_MouthPressRight,
    AK_MouthLowerDownLeft,
    AK_MouthLowerDownRight,
    AK_MouthUpperUpLeft,
    AK_MouthUpperUpRight,
    AK_CheekPuff,
    AK_CheekSquintLeft,
    AK_CheekSquintRight,
    AK_NoseSneerLeft,
    AK_NoseSneerRight,
    AK_TongueOut,
    AK_Count = 52
};

struct Arkit52Weights {
    float w[AK_Count]{};
};

struct FaceProfile {
    std::string key;       // "jason", "lucia", or 16-hex custom ped key
    uint64_t modelKey = 0; // non-zero for custom characters
    bool hasFacial = false;
    int arkitCount = 0;    // 0..52 ARKit shapes detected during import
    // 19 verified GTA VI facial bone tags
    int jawTag = 0;
    int chinTag = 0;
    int eyeLTag = 0;
    int eyeRTag = 0;
    int lidLTag = 0;
    int lidRTag = 0;
    int browLTag = 0;
    int browRTag = 0;
    int browOutLTag = 0;
    int browOutRTag = 0;
    int lipUpperTag = 0;
    int lipUpperLTag = 0;
    int lipUpperRTag = 0;
    int lipLowerTag = 0;
    int lipLTag = 0;       // lipCornerL
    int lipRTag = 0;       // lipCornerR
    int cheekLTag = 0;
    int cheekRTag = 0;
    int noseTag = 0;
    int tongueTag = 0;
    float jawMaxDeg = 22.0f;
    float eyeMaxH = 22.0f;
    float eyeMaxV = 15.0f;
    float lipAmp = 1.0f;
    float blinkAmp = 1.0f;
};

struct PedFaceInput {
    bool speaking = false;
    bool cutscene = false;
    bool shooting = false;
    bool ragdoll = false;
    bool dead = false;
    bool firstPerson = false;
    float speed = 0.0f;
    float gazeYawDeg = 0.0f;
    float gazePitchDeg = 0.0f;
    Mood forcedMood = Mood::Auto;
};

struct PedFaceOutput {
    Arkit52Weights arkit{};
    float jawPitchDeg = 0.0f;
    float jawYawDeg = 0.0f;
    float jawRollDeg = 0.0f;
    float chinPitchDeg = 0.0f;
    float lidLCloseDeg = 0.0f;
    float lidRCloseDeg = 0.0f;
    float eyeYawDeg = 0.0f;
    float eyePitchDeg = 0.0f;
    float browPitchDeg = 0.0f;
    float browRollDeg = 0.0f;
    float browOutPitchDeg = 0.0f;
    float lipUpperPitchDeg = 0.0f;
    float lipUpperLPitchDeg = 0.0f;
    float lipUpperRPitchDeg = 0.0f;
    float lipLowerPitchDeg = 0.0f;
    float lipSmileDeg = 0.0f;
    float lipSpreadDeg = 0.0f;
    float cheekLiftDeg = 0.0f;
    float cheekPuffDeg = 0.0f;
    float noseSneerDeg = 0.0f;
    float tongueOutDeg = 0.0f;
};

struct PedFaceState {
    float time = 0.0f;
    float blinkCountdown = 3.2f;
    float blinkElapsed = -1.0f;
    float speechTime = 0.0f;
    float speechTail = 0.0f;
    float jawEnv = 0.0f;
    float curGazeYaw = 0.0f;
    float curGazePitch = 0.0f;
    float saccadeTimer = 1.4f;
    float saccadeYaw = 0.0f;
    float saccadePitch = 0.0f;
    float wHappy = 0.0f;
    float wAngry = 0.0f;
    float wSad = 0.0f;
    float wSurprised = 0.0f;
    float wPain = 0.0f;
    float wFocused = 0.0f;
    uint32_t rng = 0x51A7F3C1u;

    void reset(uint32_t seed = 0x51A7F3C1u);
    PedFaceOutput step(const FaceProfile& prof, const PedFaceInput& in, float dt);
};

// Parses loader/facial.json or VicePeds.facial.json.
std::vector<FaceProfile> parseProfilesJson(const std::string& jsonText);

const char* moodName(Mood m);

#ifndef VP_UNIT_TEST
void init(const std::wstring& modsDir);
void reload();
void setMode(int mode);  // 0 = Off, 1 = Player only, 2 = Player & NPCs
int mode();
void setMoodOverride(Mood m);
Mood moodOverride();
void tick(Ped player, const std::vector<Ped>& npcs, float dt, bone_budget::Allocator& budget, bool firstPerson = false);
void clearAll();
#endif

}  // namespace facial
