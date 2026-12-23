// Runtime Hand & Foot IK manager for custom peds in GTA VI (VicePeds).
// Loads per-character IK calibration directly from .character headers (via ViceMaterials.dll / char_config)
// plus VicePeds.ik.json / VicePeds.firstperson.json fallback, engages native Arm/Head/Leg IK, and submits
// optional clamped hand-grip and foot-sole compensation offsets via ViceHook's bone pose pass.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#ifndef VP_UNIT_TEST
#include "bone_budget.h"
#include "main.h"
#endif

namespace ik {

enum class Mode : int {
    Off = 0,
    Auto = 1,       // Enable Arm/Head/Leg IK on custom peds & refresh on swap/weapon change
    ForceFull = 2,  // Re-assert full Leg IK (mode 2) + Arm IK continuously on custom peds
};

struct Profile {
    std::string key;                 // 16-hex model key or "jason" / "lucia"
    uint64_t modelKey = 0;
    float handScale = 1.0f;          // Importer auto-measured palm ratio
    float userHandScale = 1.0f;      // User multiplier [0.5 .. 1.8]
    float handGripOffsetMm[3] = {0.0f, 0.0f, 0.0f};  // X/Y/Z grip offset in mm [-60 .. 60]
    float ankleHeight = 0.09f;       // Metres
    float heelDrop = 0.0f;           // Metres
    float footSoleOffsetCm = 0.0f;   // User vertical sole offset in cm [-20 .. 20]
};

// Portable JSON parser: accepts both direct IK map (`{ "<key>": { "handScale": ..., "handGripOffsetMm": [...] } }`)
// and legacy firstperson.json map (`{ "<key>": { ..., "ik": { ... } } }`).
std::vector<Profile> parseProfilesJson(const std::string& jsonText);

// Converts user grip/sole calibration into clamped metres for optional bone-transform compensation.
bool hasCustomOffset(const Profile& prof);

#ifndef VP_UNIT_TEST
void init(const std::wstring& modsDir = {});
void reload();
void setMode(int m);
int mode();
const char* modeLabel(int m);
void onSwapOrSpawn(Ped ped);
void tick(Ped player, const std::vector<Ped>& extraPeds, bone_budget::Allocator* budget = nullptr);
void clearAll();
#endif

}  // namespace ik
