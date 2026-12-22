// Runtime jiggle physics (dynamic bone spring-pendulum solver) for VicePeds.
// Supports unlimited mapped dynamic bones per character using flat O(1) per-ped state buffers,
// EMA acceleration smoothing, analytical exponential damping, parent-chain propagation,
// asymmetric anti-clipping angle stops, wind/airflow drag, sleep culling (0 slots at rest),
// and dynamic activity-ranked slot multiplexing into ViceHook's pose-pass override table.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "bone_budget.h"
#include "vh_ext.h"

namespace jiggle {

struct BoneConfig {
    std::string boneName;
    std::string chainParentName;
    int boneTag = 0;
    int chainParentIdx = -1;     // resolved index within Profile::bones (-1 = chain root)
    int chainDepth = 0;
    float stiffness = 12.0f;
    float damping = 0.35f;
    float gravity = 0.50f;
    float inertia = 1.0f;
    float wind = 0.25f;          // ambient breeze + sprint airflow responsiveness
    float maxAngle = 35.0f;      // symmetric fallback limit (deg)
    float pitchMin = -35.0f;     // asymmetric inward stop (prevents ribcage/thigh clipping)
    float pitchMax = 35.0f;      // asymmetric outward stop
    float yawScale = 0.65f;      // fraction of maxAngle for Y-axis yaw
    float rollScale = 1.0f;      // fraction of maxAngle for Z-axis roll
    float stretch = 0.0f;        // metres (0 = rotation only; >0 uses pedBoneTransformSet)
};

// Live runtime fine-tuning multipliers (controlled from F3 Settings & persisted in VicePeds.ini).
struct Tuning {
    float stiffnessScale = 1.0f;  // 0.5 .. 1.8
    float dampingScale = 1.0f;    // 0.5 .. 1.8
    float windScale = 0.5f;       // 0.0 = Off, 0.5 = Low, 1.0 = Med, 1.6 = High
    float npcLodDist = 28.0f;     // metres beyond which NPC jiggle is skipped
    int boneSlotCap = bone_budget::kMaxManaged;
};

// Analytically damped spring-pendulum state with EMA acceleration filtering & sleep culling.
struct SpringState {
    float rx = 0, ry = 0, rz = 0;       // current angular deflection (deg)
    float wx = 0, wy = 0, wz = 0;       // angular velocity (deg/s)
    float tx = 0, ty = 0, tz = 0;       // current local translation offset (m)
    float vx = 0, vy = 0, vz = 0;       // linear velocity (m/s)
    float prevX = 0, prevY = 0, prevZ = 0;
    float prevVx = 0, prevVy = 0, prevVz = 0;
    float emaAx = 0, emaAy = 0, emaAz = 0;
    float prevHeading = 0;
    float sleepTimer = 0.0f;
    bool sleeping = false;
    bool initialized = false;

    void reset();
    // Advance spring by dt seconds given parent world position (px, py, pz) and heading (deg).
    // intensity scales overall motion (0 = off, 0.55 = subtle, 1.0 = normal, 1.6 = strong).
    void step(const BoneConfig& cfg, float px, float py, float pz, float headingDeg, float dt, float intensity,
              float timeSec = 0.0f, const Tuning& tuning = Tuning{}, float parentWx = 0.0f, float parentWz = 0.0f);

    float activityScore() const;
};

// Parse JSON config map: { "<key>": [ { "bone": "...", "stiffness": ..., ... } ] }
struct Profile {
    std::string key;        // lowercase hex model key, or "jason" / "lucia"
    uint64_t modelKey = 0;  // parsed hex key when key is 16 hex digits
    std::vector<BoneConfig> bones;  // sorted by chainDepth so parents step before children
};
std::vector<Profile> parseProfilesJson(const std::string& jsonText);

struct Stats {
    int totalSimulated = 0;
    int activeSubmitted = 0;
    int sleepingCulled = 0;
};

#ifndef VP_UNIT_TEST
// Global strength: 0 = Off, 1 = Subtle, 2 = Normal, 3 = Strong
void init(const std::wstring& modsDir);
void reload();
void setMode(int mode);
int mode();
bool available();
const char* modeLabel(int mode);

// Fine-tuning controls exposed in F3 Settings
Tuning& tuning();
void setStiffnessLevel(int lvl);   // 0=Soft(0.70), 1=Normal(1.00), 2=Firm(1.35), 3=Tight(1.70)
int stiffnessLevel();
const char* stiffnessLabel(int lvl);
void setDampingLevel(int lvl);     // 0=Bouncy(0.65), 1=Normal(1.00), 2=Controlled(1.35), 3=Heavy(1.75)
int dampingLevel();
const char* dampingLabel(int lvl);
void setWindLevel(int lvl);        // 0=Off, 1=Breeze, 2=Windy, 3=Storm
int windLevel();
const char* windLabel(int lvl);
void setSlotCap(int cap);
int slotCap();

Stats stats();
void tick(Ped player, const std::vector<Ped>& extraPeds, float dt);
void clearAll();
#endif

}  // namespace jiggle
