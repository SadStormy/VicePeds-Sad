// Runtime jiggle physics (dynamic bone spring-pendulum & KawaiiPhysics joints/constraints solver)
// for VicePeds. Supports unlimited mapped dynamic bones per character, EMA acceleration smoothing,
// analytical exponential damping, parent-chain propagation, KawaiiPhysics Joint Angle Limits
// (Ball/Cone, Newton-Eberly Elliptical, Hinge, Planar X/Y/Z), Body Collision Limits (Sphere
// Inner/Outer, Capsule, Box, Planar + Ground), XPBD Bone-to-Bone Constraints (Concrete..Fat),
// wind/airflow drag, sleep culling (0 slots at rest), and dynamic activity-ranked slot multiplexing
// into ViceHook's pose-pass override table.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "bone_budget.h"
#include "vh_ext.h"

namespace jiggle {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

// Region bitmask matching importer/src/physics.js REGION_MASK.
inline constexpr uint32_t kRegionChest = 1u << 0;
inline constexpr uint32_t kRegionHead = 1u << 1;
inline constexpr uint32_t kRegionPelvis = 1u << 2;
inline constexpr uint32_t kRegionTorso = 1u << 3;
inline constexpr uint32_t kRegionArm = 1u << 4;
inline constexpr uint32_t kRegionLeg = 1u << 5;
inline constexpr uint32_t kRegionAll = 0x3Fu;

enum class JointType : uint8_t {
    Ball = 0,
    Elliptical = 1,
    Hinge = 2,
    PlanarX = 3,
    PlanarY = 4,
    PlanarZ = 5,
};

// Exact KawaiiPhysics XPBD compliance presets (AnimNode_KawaiiPhysics.cpp, Macklin et al. 2016).
enum class ComplianceType : uint8_t {
    Concrete = 0,
    Wood = 1,
    Leather = 2,
    Tendon = 3,
    Rubber = 4,
    Muscle = 5,
    Fat = 6,
};

inline constexpr float kXpbdCompliance[7] = {
    4e-11f,    // Concrete
    1.6e-10f,  // Wood
    1e-9f,     // Leather
    2e-9f,     // Tendon
    1e-7f,     // Rubber
    2e-5f,     // Muscle
    1e-4f,     // Fat
};

enum class ColliderType : uint8_t {
    Sphere = 0,
    Capsule = 1,
    Box = 2,
    Planar = 3,
};

struct ColliderConfig {
    std::string name;
    std::string boneName;
    int drivingBoneTag = 0;
    ColliderType type = ColliderType::Sphere;
    Vec3 offset{0.0f, 0.0f, 0.0f};
    Vec3 axis{0.0f, 1.0f, 0.0f};
    Vec3 extent{0.10f, 0.10f, 0.10f};
    float radius = 0.08f;
    float length = 0.0f;
    bool limitOuter = false;
    uint32_t categoryMask = kRegionAll;
};

struct BoneConstraintConfig {
    std::string boneNameA;
    std::string boneNameB;
    int boneIdxA = -1;
    int boneIdxB = -1;
    float restLength = 0.12f;
    ComplianceType compliance = ComplianceType::Leather;
};

struct BoneConfig {
    std::string boneName;
    std::string chainParentName;
    std::string region = "torso";
    int boneTag = 0;
    int chainParentIdx = -1;     // resolved index within Profile::bones (-1 = chain root)
    int chainDepth = 0;
    JointType jointType = JointType::Ball;
    float stiffness = 12.0f;
    float damping = 0.35f;
    float gravity = 0.50f;
    float inertia = 1.0f;
    float wind = 0.25f;          // ambient breeze + sprint airflow responsiveness
    float maxAngle = 35.0f;      // symmetric fallback limit (deg)
    float pitchMin = -35.0f;     // asymmetric inward stop (prevents ribcage/thigh clipping)
    float pitchMax = 35.0f;      // asymmetric outward stop
    float yawMin = -22.75f;      // per-axis yaw min (deg)
    float yawMax = 22.75f;       // per-axis yaw max (deg)
    float yawScale = 0.65f;      // fraction of maxAngle for Y-axis yaw
    float rollScale = 1.0f;      // fraction of maxAngle for Z-axis roll
    float stretch = 0.0f;        // metres (0 = rotation only; >0 uses pedBoneTransformSet)
    float radius = 0.025f;       // bone collision sphere radius (m)
    float boneLength = 0.12f;    // simulated bone tip length (m)
    float worldDampingLoc = 0.80f;
    float worldDampingRot = 0.80f;
    uint32_t regionMask = kRegionTorso;
    uint32_t collideMask = kRegionAll;
    Vec3 restPos{0.0f, 0.0f, 0.0f};
    Vec3 restDir{0.0f, -1.0f, 0.0f};
};

// Live runtime fine-tuning multipliers (controlled from F3 Settings & persisted in VicePeds.ini).
struct Tuning {
    float stiffnessScale = 1.0f;  // 0.5 .. 1.8
    float dampingScale = 1.0f;    // 0.5 .. 1.8
    float windScale = 0.5f;       // 0.0 = Off, 0.5 = Low, 1.0 = Med, 1.6 = High
    float npcLodDist = 28.0f;     // metres beyond which NPC jiggle is skipped
    int boneSlotCap = bone_budget::kMaxManaged;
    int jointsMode = 2;           // 0 = Off, 1 = Angle + Floor, 2 = Full Colliders + XPBD
};

// Analytically damped spring-pendulum state with EMA acceleration filtering, 3D constrained tip cache & sleep culling.
struct SpringState {
    float rx = 0, ry = 0, rz = 0;       // current angular deflection (deg)
    float wx = 0, wy = 0, wz = 0;       // angular velocity (deg/s)
    float tx = 0, ty = 0, tz = 0;       // current local translation offset (m)
    float vx = 0, vy = 0, vz = 0;       // linear velocity (m/s)
    Vec3 tipPos{0.0f, 0.0f, 0.0f};      // last constrained 3D tip position (ped-local Y-up)
    bool hasTipPos = false;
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

// Parse JSON config map:
// Supports BOTH legacy v1 `{ "<key>": [ { "bone": ... } ] }` arrays AND v2
// `{ "<key>": { "version": 2, "bones": [...], "colliders": [...], "boneConstraints": [...] } }` objects.
struct Profile {
    std::string key;        // lowercase hex model key, or "jason" / "lucia"
    uint64_t modelKey = 0;  // parsed hex key when key is 16 hex digits
    std::string configMode; // "simple", "advanced", or "" (legacy v1)
    std::vector<BoneConfig> bones;  // sorted by chainDepth so parents step before children
    std::vector<ColliderConfig> colliders;
    std::vector<BoneConstraintConfig> boneConstraints;
};
std::vector<Profile> parseProfilesJson(const std::string& jsonText);

// ---- KawaiiPhysics Geometry, Joint Angle & XPBD Constraint Solvers (portable C++17) ----
uint32_t regionMaskFromName(const std::string& region);
JointType jointTypeFromName(const std::string& name);
ComplianceType complianceFromName(const std::string& name);
ColliderType colliderTypeFromName(const std::string& name);

bool projectSphereLimit(Vec3& pos, float boneRadius, const Vec3& center, float colRadius, bool limitOuter = false);
bool projectCapsuleLimit(Vec3& pos, float boneRadius, const Vec3& segA, const Vec3& segB, float colRadius);
bool projectBoxLimit(Vec3& pos, float boneRadius, const Vec3& boxCenter, const Vec3& halfExtents);
bool projectPlanarLimit(Vec3& pos, float boneRadius, const Vec3& planePoint, const Vec3& planeNormal);
bool clampEllipticalAngle(float& pitchDeg, float& yawDeg, float pitchMin, float pitchMax, float yawMin, float yawMax);
Vec3 applyJointAngleLimit(const Vec3& dir, const Vec3& restDir, const Vec3& basisPitch, const Vec3& basisYaw,
                          const BoneConfig& cfg);
void enforceBoneLength(Vec3& tipPos, const Vec3& rootPos, float boneLen);
bool solveXpbdBoneConstraint(Vec3& posA, Vec3& posB, float restLen, float compliance, float dt, float& lambda);

// Full multi-bone KawaiiPhysics constraint pass (Body Colliders + Joint Angle Limits + Bone Length + XPBD Links).
// Optional liveBoneOrigins/liveColliderOrigins override rest positions in ped-local Y-up space.
void solveProfileConstraints(const Profile& prof, std::vector<SpringState>& states, float dt, const Tuning& tuning,
                             const std::vector<Vec3>* liveBoneOrigins = nullptr,
                             const std::vector<Vec3>* liveColliderOrigins = nullptr);

struct Stats {
    int totalSimulated = 0;
    int activeSubmitted = 0;
    int sleepingCulled = 0;
    int collidersActive = 0;
    int xpbdLinksActive = 0;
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
void setJointsMode(int mode);      // 0=Off, 1=Angle + Floor, 2=Full Colliders + XPBD
int jointsMode();
const char* jointsModeLabel(int mode);
void setSlotCap(int cap);
int slotCap();

Stats stats();
void tick(Ped player, const std::vector<Ped>& extraPeds, float dt);
void clearAll();
#endif

}  // namespace jiggle
