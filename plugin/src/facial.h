// Runtime facial animation, eye gaze/blink, lip-sync, and expression driver for custom peds.
// Drives GTA VI facial bones (FB_Jaw, FB_L/R_Eyeball, FB_Retargeting_*_EyeLid, Eyebrow, LipLower)
// via ViceHook pedBoneRotationSet through the shared bone_budget::Allocator.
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

struct FaceProfile {
    std::string key;       // "jason", "lucia", or 16-hex custom ped key
    uint64_t modelKey = 0; // non-zero for custom characters
    bool hasFacial = false;
    int jawTag = 0;
    int eyeLTag = 0;
    int eyeRTag = 0;
    int lidLTag = 0;
    int lidRTag = 0;
    int browLTag = 0;
    int browRTag = 0;
    int lipLTag = 0;
    int lipRTag = 0;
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
    float speed = 0.0f;
    float gazeYawDeg = 0.0f;
    float gazePitchDeg = 0.0f;
    Mood forcedMood = Mood::Auto;
};

struct PedFaceOutput {
    float jawPitchDeg = 0.0f;
    float jawRollDeg = 0.0f;
    float lidLCloseDeg = 0.0f;
    float lidRCloseDeg = 0.0f;
    float eyeYawDeg = 0.0f;
    float eyePitchDeg = 0.0f;
    float browPitchDeg = 0.0f;
    float browRollDeg = 0.0f;
    float lipSmileDeg = 0.0f;
    float lipSpreadDeg = 0.0f;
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
void tick(Ped player, const std::vector<Ped>& npcs, float dt, bone_budget::Allocator& budget);
void clearAll();
#endif

}  // namespace facial
