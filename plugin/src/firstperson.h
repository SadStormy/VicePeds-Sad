// First-Person (Camera Mode) runtime controller for VicePeds.
// Tracks GTA VI first-person camera state, reads per-character firstperson.json profiles
// (eye height, FP dual-carrier head split status, eye offsets), coordinates with ViceCel.asi
// and follow.cpp, and exposes F3 Settings controls.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#ifndef VP_UNIT_TEST
#include "main.h"
#endif

namespace firstperson {

enum class Mode : int {
    Off = 0,
    NativeSplit = 1,      // Native dual-carrier FP head hiding (keeps shadows & mirror reflections)
    AdaptiveEye = 2,      // Native dual-carrier + eye-height near-clip adaptation
};

struct Profile {
    std::string key;          // 16-hex model key or "jason" / "lucia"
    uint64_t modelKey = 0;
    bool enabled = false;
    bool hasFpHead = false;
    std::string fpLayer = "eyewear";
    float eyeHeight = 1.68f;  // metres above feet
    float eyeOffsetYCm = 0.0f;
    float eyeOffsetZCm = 0.0f;
    int headTris = 0;
    int bodyTris = 0;
};

struct State {
    bool inFirstPerson = false;
    bool inVehicleFp = false;
    bool aimingFp = false;
    bool hasSplitHead = false;
    float eyeDeltaMeters = 0.0f;
    float nearClipMeters = 0.05f;
};

// Portable JSON parser for loader/firstperson.json and VicePeds.firstperson.json.
std::vector<Profile> parseProfilesJson(const std::string& jsonText);

// Computes recommended near-clip and eye delta (metres) relative to GTA VI stock eye height (1.68 m).
State evaluateState(const Profile* prof, bool fpActive, bool fpAim, bool fpVeh, Mode mode, float userNearClipCm);

#ifndef VP_UNIT_TEST
void init(const std::wstring& modsDir);
void reload();
void setMode(int m);
int mode();
const char* modeLabel(int m);
void setNearClipLevel(int lvl);  // 0=Default(5cm), 1=Tight(3cm), 2=Wide(9cm), 3=Extra(13cm)
int nearClipLevel();
const char* nearClipLabel(int lvl);
void tick(Ped player);
bool active();
State currentState();
void clearAll();
#endif

}  // namespace firstperson
