// Runtime jiggle physics (dynamic bone spring-pendulum solver) for VicePeds.
// Drives custom hair, breast, cloth, and accessory bones mapped onto GTA VI skeleton slots
// using ViceHook's pedBoneRotationSet and pedBoneTransformSet pose-pass overrides.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "bone_budget.h"
#include "vh_ext.h"

namespace jiggle {

struct BoneConfig {
    std::string boneName;
    int boneTag = 0;
    float stiffness = 12.0f;
    float damping = 0.35f;
    float gravity = 0.50f;
    float inertia = 1.0f;
    float maxAngle = 35.0f;  // degrees
    float stretch = 0.0f;    // metres (0 = rotation only; >0 uses pedBoneTransformSet)
};

// Pure semi-implicit Euler damped spring state (portable C++17, tested natively on Linux).
struct SpringState {
    float rx = 0, ry = 0, rz = 0;       // current angular deflection (deg)
    float wx = 0, wy = 0, wz = 0;       // angular velocity (deg/s)
    float tx = 0, ty = 0, tz = 0;       // current local translation offset (m)
    float vx = 0, vy = 0, vz = 0;       // linear velocity (m/s)
    float prevX = 0, prevY = 0, prevZ = 0;
    float prevVx = 0, prevVy = 0, prevVz = 0;
    float prevHeading = 0;
    bool initialized = false;

    void reset();
    // Advance spring by dt seconds given parent world position (px, py, pz) and heading (deg).
    // intensity scales overall motion (0 = off, 0.5 = subtle, 1.0 = normal, 1.6 = strong).
    void step(const BoneConfig& cfg, float px, float py, float pz, float headingDeg, float dt, float intensity);
};

// Parse JSON config map: { "<key>": [ { "bone": "...", "stiffness": ..., ... } ] }
struct Profile {
    std::string key;        // lowercase hex model key, or "jason" / "lucia"
    uint64_t modelKey = 0;  // parsed hex key when key is 16 hex digits
    std::vector<BoneConfig> bones;
};
std::vector<Profile> parseProfilesJson(const std::string& jsonText);

#ifndef VP_UNIT_TEST
// Global strength: 0 = Off, 1 = Subtle, 2 = Normal, 3 = Strong
void init(const std::wstring& modsDir);
void reload();
void setMode(int mode);
int mode();
bool available();
const char* modeLabel(int mode);
void tick(Ped player, const std::vector<Ped>& extraPeds, float dt);
void clearAll();
#endif

}  // namespace jiggle
