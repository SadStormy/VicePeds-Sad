#include "jiggle.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef VP_UNIT_TEST
#include <windows.h>
#include <fstream>
#include <map>
#include <sstream>
#include "main.h"
#include "natives.h"
#include "swap.h"
#include "places.h"
#endif

namespace jiggle {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kTeleportThreshold = 1.5f;  // metres in one frame -> reset impulse
constexpr float kMaxStepDt = 1.0f / 90.0f;  // analytical damping stays stable at 90 Hz (fewer substeps = faster)
constexpr float kSleepAngleDeg = 0.08f;
constexpr float kSleepVelDeg = 0.50f;
constexpr float kSleepStretchM = 0.0005f;
constexpr float kSleepDelaySec = 0.25f;

float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }

float wrapDeg(float d) {
    while (d > 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

// Tiny zero-dependency JSON reader for physics.json profiles.
void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

bool readString(const std::string& s, size_t& i, std::string& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size() && s[i] != '"') {
        if (s[i] == '\\' && i + 1 < s.size()) ++i;
        out.push_back(s[i++]);
    }
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    return true;
}

bool readNumber(const std::string& s, size_t& i, float& out) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    char* end = nullptr;
    const float v = std::strtof(s.c_str() + i, &end);
    if (!end || end == s.c_str() + i) return false;
    i = static_cast<size_t>(end - s.c_str());
    out = v;
    return true;
}

void skipValue(const std::string& s, size_t& i) {
    skipWs(s, i);
    if (i >= s.size()) return;
    if (s[i] == '"') {
        std::string tmp;
        readString(s, i, tmp);
        return;
    }
    if (s[i] == '{' || s[i] == '[') {
        const char open = s[i], close = open == '{' ? '}' : ']';
        int depth = 0;
        while (i < s.size()) {
            if (s[i] == '"') {
                std::string tmp;
                readString(s, i, tmp);
                continue;
            }
            if (s[i] == open) ++depth;
            else if (s[i] == close && --depth <= 0) {
                ++i;
                return;
            }
            ++i;
        }
        return;
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']') ++i;
}

bool parseHexKey(const std::string& k, uint64_t& out) {
    if (k.size() != 16) return false;
    uint64_t v = 0;
    for (char c : k) {
        int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = 10 + c - 'a';
        else if (c >= 'A' && c <= 'F') d = 10 + c - 'A';
        else return false;
        v = (v << 4) | static_cast<uint64_t>(d);
    }
    out = v;
    return true;
}
}  // namespace

void SpringState::reset() {
    rx = ry = rz = 0;
    wx = wy = wz = 0;
    tx = ty = tz = 0;
    vx = vy = vz = 0;
    prevVx = prevVy = prevVz = 0;
    emaAx = emaAy = emaAz = 0;
    sleepTimer = 0.0f;
    sleeping = false;
    initialized = false;
}

float SpringState::activityScore() const {
    if (sleeping) return 0.0f;
    return (std::fabs(rx) + std::fabs(ry) + std::fabs(rz)) * 1.5f +
           (std::fabs(wx) + std::fabs(wy) + std::fabs(wz)) * 0.08f +
           (std::fabs(tx) + std::fabs(ty) + std::fabs(tz)) * 150.0f;
}

void SpringState::step(const BoneConfig& cfg, float px, float py, float pz, float headingDeg, float dt, float intensity,
                       float timeSec, const Tuning& tuning, float parentWx, float parentWz) {
    if (!(dt > 0.0f) || !(intensity > 0.0f)) return;
    const float clampedDt = clampf(dt, 1e-4f, 0.05f);

    if (!initialized) {
        prevX = px, prevY = py, prevZ = pz;
        prevVx = prevVy = prevVz = 0;
        emaAx = emaAy = emaAz = 0;
        prevHeading = headingDeg;
        sleepTimer = 0.0f;
        sleeping = false;
        initialized = true;
        return;
    }

    const float dx = px - prevX, dy = py - prevY, dz = pz - prevZ;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    float curVx = 0, curVy = 0, curVz = 0;
    float rawAx = 0, rawAy = 0, rawAz = 0;
    float yawRate = 0;
    if (dist > kTeleportThreshold) {
        // Teleport / cut: zero impulses to prevent violent overshoot.
        wx = wy = wz = 0;
        vx = vy = vz = 0;
        prevVx = prevVy = prevVz = 0;
        emaAx = emaAy = emaAz = 0;
    } else {
        curVx = dx / clampedDt;
        curVy = dy / clampedDt;
        curVz = dz / clampedDt;
        rawAx = (curVx - prevVx) / clampedDt;
        rawAy = (curVy - prevVy) / clampedDt;
        rawAz = (curVz - prevVz) / clampedDt;
        yawRate = wrapDeg(headingDeg - prevHeading) / clampedDt;
    }
    prevX = px, prevY = py, prevZ = pz;
    prevVx = curVx, prevVy = curVy, prevVz = curVz;
    prevHeading = headingDeg;

    // EMA low-pass filter on acceleration removes frame-time jitter spikes while preserving crisp impacts.
    const float emaAlpha = 1.0f - std::exp(-clampedDt * 24.0f);
    emaAx += (rawAx - emaAx) * emaAlpha;
    emaAy += (rawAy - emaAy) * emaAlpha;
    emaAz += (rawAz - emaAz) * emaAlpha;

    const float speedSq = curVx * curVx + curVy * curVy + curVz * curVz;
    const float accelMag = std::fabs(emaAx) + std::fabs(emaAy) + std::fabs(emaAz);
    const float windAmp = cfg.wind * tuning.windScale;
    const float parentMotion = std::fabs(parentWx) + std::fabs(parentWz);

    // Fast wake/sleep gate: avoid stepping completely settled bones on stationary peds.
    const bool hasExcitation = accelMag > 0.35f || std::fabs(yawRate) > 8.0f || speedSq > 0.25f ||
                               parentMotion > 1.5f || windAmp > 0.05f;
    if (sleeping && !hasExcitation) {
        return;
    }
    if (hasExcitation) {
        sleeping = false;
        sleepTimer = 0.0f;
    }

    // Transform world acceleration + airflow into ped local frame (GTA VI Z-up: +Y forward, +X right).
    const float rad = headingDeg * (kPi / 180.0f);
    const float ch = std::cos(rad), sh = std::sin(rad);
    const float aRight = emaAx * ch + emaAy * sh;
    const float aFwd = -emaAx * sh + emaAy * ch;
    const float aUp = emaAz;
    const float vFwd = -curVx * sh + curVy * ch;

    const float k = std::max(1.0f, cfg.stiffness * clampf(tuning.stiffnessScale, 0.35f, 2.5f));
    const float damp = clampf(cfg.damping * clampf(tuning.dampingScale, 0.35f, 2.5f), 0.05f, 0.98f);
    const float c = 2.0f * damp * std::sqrt(k);
    const float scale = cfg.inertia * intensity;
    const float maxDeg = clampf(cfg.maxAngle * std::min(1.35f, intensity), 1.0f, 85.0f);
    const float pMin = clampf(cfg.pitchMin * std::min(1.0f, intensity), -maxDeg, 0.0f);
    const float pMax = clampf(cfg.pitchMax * std::min(1.0f, intensity), 0.0f, maxDeg);
    const float yawMax = maxDeg * clampf(cfg.yawScale, 0.1f, 1.0f);
    const float rollMax = maxDeg * clampf(cfg.rollScale, 0.1f, 1.0f);
    const float stretch = clampf(cfg.stretch * intensity, 0.0f, 0.15f);

    // Subtle ambient wind oscillation + running airflow drag (pulls hair/capes back while sprinting).
    const float phase = static_cast<float>(cfg.boneTag & 0xFF) * 0.17f + static_cast<float>(cfg.chainDepth) * 0.65f;
    const float windX = windAmp > 0.01f
        ? ((std::sin(timeSec * 2.9f + phase) * 0.55f + 0.45f) * 26.0f + clampf(vFwd, -12.0f, 12.0f) * 3.8f) * windAmp
        : 0.0f;
    const float windZ = windAmp > 0.01f
        ? std::cos(timeSec * 2.1f + phase * 1.3f) * 20.0f * windAmp
        : 0.0f;

    // Inertial angular drive (deg/s^2) + subtle gravity sag + turn lag + parent chain propagation.
    const float driveX = clampf((-aFwd - aUp * 0.55f) * scale * 4.5f - cfg.gravity * 5.0f * intensity + windX - parentWx * 0.28f, -420.0f, 420.0f);
    const float driveY = clampf((aRight * 2.2f - yawRate * 0.18f) * scale, -420.0f, 420.0f);
    const float driveZ = clampf((-aRight * 4.2f - yawRate * 0.22f) * scale + windZ - parentWz * 0.28f, -420.0f, 420.0f);

    const int substeps = std::max(1, std::min(4, static_cast<int>(std::ceil(clampedDt / kMaxStepDt))));
    const float h = clampedDt / static_cast<float>(substeps);
    const float expDamp = std::exp(-c * h);

    for (int s = 0; s < substeps; ++s) {
        wx = (wx + (driveX - k * rx) * h) * expDamp;
        wy = (wy + (driveY - k * ry) * h) * expDamp;
        wz = (wz + (driveZ - k * rz) * h) * expDamp;
        rx = clampf(rx + wx * h, pMin, pMax);
        ry = clampf(ry + wy * h, -yawMax, yawMax);
        rz = clampf(rz + wz * h, -rollMax, rollMax);

        // Zero outward velocity if hard-stopped against asymmetric clip wall to avoid wall chatter.
        if ((rx <= pMin && wx < 0.0f) || (rx >= pMax && wx > 0.0f)) wx *= -0.15f;

        if (stretch > 0.0f) {
            const float lx = clampf(-aRight * 0.002f * scale, -0.5f, 0.5f) - k * tx;
            const float ly = clampf(-aFwd * 0.002f * scale, -0.5f, 0.5f) - k * ty;
            const float lz = clampf(-aUp * 0.003f * scale, -0.5f, 0.5f) - k * tz;
            vx = (vx + lx * h) * expDamp;
            vy = (vy + ly * h) * expDamp;
            vz = (vz + lz * h) * expDamp;
            tx = clampf(tx + vx * h, -stretch, stretch);
            ty = clampf(ty + vy * h, -stretch, stretch);
            tz = clampf(tz + vz * h, -stretch, stretch);
        }
    }

    // Check sleep condition when settled (with gravity-free equilibrium or minimal velocity + displacement).
    const float angMag = std::fabs(rx) + std::fabs(ry) + std::fabs(rz);
    const float velMag = std::fabs(wx) + std::fabs(wy) + std::fabs(wz);
    const float linMag = std::fabs(tx) + std::fabs(ty) + std::fabs(tz);
    if (!hasExcitation && angMag < kSleepAngleDeg && velMag < kSleepVelDeg && linMag < kSleepStretchM) {
        sleepTimer += clampedDt;
        if (sleepTimer >= kSleepDelaySec) {
            sleeping = true;
            rx = ry = rz = 0.0f;
            wx = wy = wz = 0.0f;
            tx = ty = tz = 0.0f;
            vx = vy = vz = 0.0f;
        }
    } else {
        sleepTimer = 0.0f;
    }
}

std::vector<Profile> parseProfilesJson(const std::string& s) {
    std::vector<Profile> out;
    size_t i = 0;
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{') return out;
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == '}') break;
        std::string key;
        if (!readString(s, i, key)) break;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') break;
        ++i;
        skipWs(s, i);
        if (i >= s.size() || s[i] != '[') {
            skipValue(s, i);
        } else {
            ++i;
            Profile prof;
            prof.key = key;
            parseHexKey(key, prof.modelKey);
            while (i < s.size()) {
                skipWs(s, i);
                if (i < s.size() && s[i] == ']') {
                    ++i;
                    break;
                }
                if (s[i] != '{') {
                    skipValue(s, i);
                } else {
                    ++i;
                    BoneConfig cfg;
                    bool hasPitchMin = false, hasPitchMax = false;
                    while (i < s.size()) {
                        skipWs(s, i);
                        if (i < s.size() && s[i] == '}') {
                            ++i;
                            break;
                        }
                        std::string field;
                        if (!readString(s, i, field)) break;
                        skipWs(s, i);
                        if (i >= s.size() || s[i] != ':') break;
                        ++i;
                        float num = 0.0f;
                        if (field == "bone") {
                            readString(s, i, cfg.boneName);
                        } else if (field == "chainParent") {
                            readString(s, i, cfg.chainParentName);
                        } else if (field == "chainDepth" && readNumber(s, i, num)) {
                            cfg.chainDepth = std::max(0, static_cast<int>(num));
                        } else if (field == "stiffness") {
                            readNumber(s, i, cfg.stiffness);
                        } else if (field == "damping") {
                            readNumber(s, i, cfg.damping);
                        } else if (field == "gravity") {
                            readNumber(s, i, cfg.gravity);
                        } else if (field == "inertia") {
                            readNumber(s, i, cfg.inertia);
                        } else if (field == "wind") {
                            readNumber(s, i, cfg.wind);
                        } else if (field == "maxAngle") {
                            readNumber(s, i, cfg.maxAngle);
                        } else if (field == "pitchMin" && readNumber(s, i, num)) {
                            cfg.pitchMin = num;
                            hasPitchMin = true;
                        } else if (field == "pitchMax" && readNumber(s, i, num)) {
                            cfg.pitchMax = num;
                            hasPitchMax = true;
                        } else if (field == "yawScale") {
                            readNumber(s, i, cfg.yawScale);
                        } else if (field == "rollScale") {
                            readNumber(s, i, cfg.rollScale);
                        } else if (field == "stretch") {
                            readNumber(s, i, cfg.stretch);
                        } else {
                            skipValue(s, i);
                        }
                        skipWs(s, i);
                        if (i < s.size() && s[i] == ',') ++i;
                    }
                    if (!hasPitchMin) cfg.pitchMin = -cfg.maxAngle;
                    if (!hasPitchMax) cfg.pitchMax = cfg.maxAngle;
                    if (!cfg.boneName.empty()) {
                        cfg.boneTag = vh_ext::boneTagOf(cfg.boneName);
                        prof.bones.push_back(cfg);
                    }
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            if (!prof.bones.empty()) {
                // Sort parents before children so chain velocity propagates in a single O(N) pass.
                std::stable_sort(prof.bones.begin(), prof.bones.end(),
                                 [](const BoneConfig& a, const BoneConfig& b) { return a.chainDepth < b.chainDepth; });
                for (size_t idx = 0; idx < prof.bones.size(); ++idx) {
                    if (prof.bones[idx].chainParentName.empty()) continue;
                    for (size_t p = 0; p < idx; ++p) {
                        if (prof.bones[p].boneName == prof.bones[idx].chainParentName) {
                            prof.bones[idx].chainParentIdx = static_cast<int>(p);
                            break;
                        }
                    }
                }
                out.push_back(std::move(prof));
            }
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    return out;
}

#ifndef VP_UNIT_TEST
namespace {
constexpr uint64_t kJasonKey = 0xFBF1DAE41545B75Dull;
constexpr uint64_t kLuciaKey = 0x6B13B6B43F959856ull;
constexpr float kModeScale[4] = {0.0f, 0.55f, 1.0f, 1.6f};
constexpr float kStiffScale[4] = {0.70f, 1.00f, 1.35f, 1.70f};
constexpr float kDampScale[4] = {0.65f, 1.00f, 1.35f, 1.75f};
constexpr float kWindScale[4] = {0.0f, 0.55f, 1.00f, 1.65f};

std::wstring g_modsDir;
int g_mode = 2;
int g_stiffLvl = 1;
int g_dampLvl = 1;
int g_windLvl = 1;
Tuning g_tuning{};
Stats g_stats{};
float g_simTime = 0.0f;
std::vector<Profile> g_profiles;

// Flat contiguous state cache per ped (eliminates per-bone std::map lookups each frame).
struct PedRuntime {
    uint64_t modelKey = 0;
    std::vector<SpringState> states;
    uint32_t lastFrame = 0;
};
std::map<uint64_t, PedRuntime> g_peds;
uint32_t g_frameTick = 0;

std::string readWholeFile(const std::wstring& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

const Profile* findProfile(uint64_t modelKey) {
    for (const Profile& p : g_profiles) {
        if (p.modelKey && p.modelKey == modelKey) return &p;
    }
    if (modelKey == kJasonKey) {
        for (const Profile& p : g_profiles) if (p.key == "jason") return &p;
    }
    if (modelKey == kLuciaKey) {
        for (const Profile& p : g_profiles) if (p.key == "lucia") return &p;
    }
    return nullptr;
}
}  // namespace

void init(const std::wstring& modsDir) {
    g_modsDir = modsDir;
    vh_ext::init();
    reload();
}

void reload() {
    g_profiles.clear();
    g_peds.clear();
    if (g_modsDir.empty()) return;
    for (const std::wstring& rel : {L"Custom Characters\\loader\\physics.json", L"VicePeds.physics.json"}) {
        const std::string text = readWholeFile(g_modsDir + L"\\" + rel);
        if (text.empty()) continue;
        auto loaded = parseProfilesJson(text);
        g_profiles.insert(g_profiles.end(), std::make_move_iterator(loaded.begin()), std::make_move_iterator(loaded.end()));
    }
    if (!g_profiles.empty()) {
        size_t totalBones = 0;
        for (const auto& p : g_profiles) totalBones += p.bones.size();
        char buf[192];
        snprintf(buf, sizeof(buf), "VicePeds: jiggle loaded %zu profile(s) (%zu total dynamic bones, slot cap %d, ViceHook pose=%s)",
                 g_profiles.size(), totalBones, g_tuning.boneSlotCap, vh_ext::hasBoneRotation() ? "ready" : "unavailable");
        logLine(buf);
    }
}

void setMode(int m) {
    g_mode = std::clamp(m, 0, 3);
    if (g_mode == 0) clearAll();
}
int mode() { return g_mode; }
bool available() { return vh_ext::hasBoneRotation(); }
const char* modeLabel(int m) {
    static const char* kLabels[4] = {"Off", "Subtle", "Normal", "Strong"};
    return kLabels[std::clamp(m, 0, 3)];
}

Tuning& tuning() { return g_tuning; }

void setStiffnessLevel(int lvl) {
    g_stiffLvl = std::clamp(lvl, 0, 3);
    g_tuning.stiffnessScale = kStiffScale[g_stiffLvl];
}
int stiffnessLevel() { return g_stiffLvl; }
const char* stiffnessLabel(int lvl) {
    static const char* kLabels[4] = {"Soft", "Normal", "Firm", "Tight"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

void setDampingLevel(int lvl) {
    g_dampLvl = std::clamp(lvl, 0, 3);
    g_tuning.dampingScale = kDampScale[g_dampLvl];
}
int dampingLevel() { return g_dampLvl; }
const char* dampingLabel(int lvl) {
    static const char* kLabels[4] = {"Bouncy", "Normal", "Controlled", "Heavy"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

void setWindLevel(int lvl) {
    g_windLvl = std::clamp(lvl, 0, 3);
    g_tuning.windScale = kWindScale[g_windLvl];
}
int windLevel() { return g_windLvl; }
const char* windLabel(int lvl) {
    static const char* kLabels[4] = {"Off", "Breeze", "Windy", "Storm"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

void setSlotCap(int cap) { g_tuning.boneSlotCap = std::clamp(cap, 8, bone_budget::kHardCap); }
int slotCap() { return g_tuning.boneSlotCap; }
Stats stats() { return g_stats; }

void clearAll() {
    g_peds.clear();
    g_stats = {};
}

void tick(Ped player, const std::vector<Ped>& extraPeds, float dt) {
    g_stats = {};
    if (g_mode <= 0 || g_profiles.empty() || !vh_ext::hasBoneRotation()) return;
    const float intensity = kModeScale[g_mode];
    g_simTime += clampf(dt, 0.0f, 0.05f);
    ++g_frameTick;

    const Vector3 playerPos = player.valid() && ENTITY::DOES_ENTITY_EXIST(player)
        ? ENTITY::GET_ENTITY_COORDS(player, TRUE)
        : Vector3{};
    const float maxNpcDistSq = g_tuning.npcLodDist * g_tuning.npcLodDist;

    auto processPed = [&](Ped ped, bool isPlayer) {
        if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
        const uint64_t modelKey = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);  // GET_ENTITY_MODEL (64-bit)
        const Profile* prof = findProfile(modelKey);
        if (!prof) return;
        const Vector3 pos = isPlayer ? playerPos : ENTITY::GET_ENTITY_COORDS(ped, TRUE);
        const float dx = pos.x - playerPos.x, dy = pos.y - playerPos.y, dz = pos.z - playerPos.z;
        const float distSq = isPlayer ? 0.0f : (dx * dx + dy * dy + dz * dz);
        if (!isPlayer && distSq > maxNpcDistSq) return;
        const bool rootOnlyLod = !isPlayer && distSq > 14.0f * 14.0f;
        const float headingDeg = ENTITY::GET_ENTITY_HEADING(ped) * (180.0f / kPi);

        PedRuntime& rt = g_peds[ped.a];
        if (rt.modelKey != modelKey || rt.states.size() != prof->bones.size()) {
            rt.modelKey = modelKey;
            rt.states.assign(prof->bones.size(), SpringState{});
        }
        rt.lastFrame = g_frameTick;

        const size_t count = prof->bones.size();
        for (size_t i = 0; i < count; ++i) {
            const BoneConfig& cfg = prof->bones[i];
            if (rootOnlyLod && cfg.chainDepth > 0) continue;
            SpringState& st = rt.states[i];
            float pWx = 0.0f, pWz = 0.0f;
            if (cfg.chainParentIdx >= 0 && static_cast<size_t>(cfg.chainParentIdx) < i) {
                const SpringState& pst = rt.states[static_cast<size_t>(cfg.chainParentIdx)];
                pWx = pst.wx;
                pWz = pst.wz;
            }
            st.step(cfg, pos.x, pos.y, pos.z, headingDeg, dt, intensity, g_simTime, g_tuning, pWx, pWz);
            ++g_stats.totalSimulated;
            if (st.sleeping) {
                ++g_stats.sleepingCulled;
                continue;
            }

            bone_budget::Request req;
            req.ped = ped;
            req.boneTag = cfg.boneTag;
            req.priority = isPlayer ? bone_budget::Priority::PlayerJiggle : bone_budget::Priority::NpcJiggle;
            req.distanceSq = distSq;
            req.activityScore = st.activityScore();
            req.hasRot = true;
            req.rx = st.rx, req.ry = st.ry, req.rz = st.rz;
            if (cfg.stretch > 0.0f && vh_ext::hasBoneTransform()) {
                req.hasXform = true;
                req.tx = st.tx, req.ty = st.ty, req.tz = st.tz;
                req.sx = req.sy = req.sz = 1.0f;
            }
            bone_budget::shared().submit(req);
            ++g_stats.activeSubmitted;
        }
    };

    processPed(player, true);
    for (const Ped& npc : extraPeds) {
        if (npc != player) processPed(npc, false);
    }

    // Periodically evict stale ped runtimes (> 300 frames unseen).
    if ((g_frameTick & 0x3Fu) == 0u) {
        for (auto it = g_peds.begin(); it != g_peds.end();) {
            if (g_frameTick - it->second.lastFrame > 300u) it = g_peds.erase(it);
            else ++it;
        }
    }
}
#endif

}  // namespace jiggle
