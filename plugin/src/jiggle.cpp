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
constexpr float kMaxStepDt = 1.0f / 120.0f;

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
    initialized = false;
}

void SpringState::step(const BoneConfig& cfg, float px, float py, float pz, float headingDeg, float dt, float intensity) {
    if (!(dt > 0.0f) || !(intensity > 0.0f)) return;
    const float clampedDt = clampf(dt, 1e-4f, 0.05f);

    if (!initialized) {
        prevX = px, prevY = py, prevZ = pz;
        prevVx = prevVy = prevVz = 0;
        prevHeading = headingDeg;
        initialized = true;
        return;
    }

    const float dx = px - prevX, dy = py - prevY, dz = pz - prevZ;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    float curVx = 0, curVy = 0, curVz = 0;
    float axW = 0, ayW = 0, azW = 0;
    float yawRate = 0;
    if (dist > kTeleportThreshold) {
        // Teleport / cut: zero impulses to prevent violent overshoot.
        wx = wy = wz = 0;
        vx = vy = vz = 0;
        prevVx = prevVy = prevVz = 0;
    } else {
        curVx = dx / clampedDt;
        curVy = dy / clampedDt;
        curVz = dz / clampedDt;
        axW = (curVx - prevVx) / clampedDt;
        ayW = (curVy - prevVy) / clampedDt;
        azW = (curVz - prevVz) / clampedDt;
        yawRate = wrapDeg(headingDeg - prevHeading) / clampedDt;
    }
    prevX = px, prevY = py, prevZ = pz;
    prevVx = curVx, prevVy = curVy, prevVz = curVz;
    prevHeading = headingDeg;

    // Transform world acceleration (GTA VI Z-up: +Y forward, +X right) into ped local frame.
    const float rad = headingDeg * (kPi / 180.0f);
    const float ch = std::cos(rad), sh = std::sin(rad);
    const float aRight = axW * ch + ayW * sh;
    const float aFwd = -axW * sh + ayW * ch;
    const float aUp = azW;

    const float k = std::max(1.0f, cfg.stiffness);
    const float damp = clampf(cfg.damping, 0.05f, 0.98f);
    const float c = 2.0f * damp * std::sqrt(k);
    const float scale = cfg.inertia * intensity;
    const float maxDeg = clampf(cfg.maxAngle * std::min(1.35f, intensity), 1.0f, 85.0f);
    const float stretch = clampf(cfg.stretch * intensity, 0.0f, 0.15f);

    // Inertial angular drive (deg/s^2) + subtle gravity sag + turn lag.
    const float driveX = clampf((-aFwd - aUp * 0.55f) * scale * 4.5f - cfg.gravity * 5.0f * intensity, -420.0f, 420.0f);
    const float driveY = clampf((aRight * 2.2f - yawRate * 0.18f) * scale, -420.0f, 420.0f);
    const float driveZ = clampf((-aRight * 4.2f - yawRate * 0.22f) * scale, -420.0f, 420.0f);

    const int substeps = std::max(1, static_cast<int>(std::ceil(clampedDt / kMaxStepDt)));
    const float h = clampedDt / static_cast<float>(substeps);

    for (int s = 0; s < substeps; ++s) {
        const float alphaX = driveX - k * rx - c * wx;
        const float alphaY = driveY - k * ry - c * wy;
        const float alphaZ = driveZ - k * rz - c * wz;
        wx += alphaX * h;
        wy += alphaY * h;
        wz += alphaZ * h;
        rx = clampf(rx + wx * h, -maxDeg, maxDeg);
        ry = clampf(ry + wy * h, -maxDeg * 0.6f, maxDeg * 0.6f);
        rz = clampf(rz + wz * h, -maxDeg, maxDeg);

        if (stretch > 0.0f) {
            const float lx = clampf(-aRight * 0.002f * scale, -0.5f, 0.5f) - k * tx - c * vx;
            const float ly = clampf(-aFwd * 0.002f * scale, -0.5f, 0.5f) - k * ty - c * vy;
            const float lz = clampf(-aUp * 0.003f * scale, -0.5f, 0.5f) - k * tz - c * vz;
            vx += lx * h;
            vy += ly * h;
            vz += lz * h;
            tx = clampf(tx + vx * h, -stretch, stretch);
            ty = clampf(ty + vy * h, -stretch, stretch);
            tz = clampf(tz + vz * h, -stretch, stretch);
        }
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
                        if (field == "bone") {
                            readString(s, i, cfg.boneName);
                        } else if (field == "stiffness") {
                            readNumber(s, i, cfg.stiffness);
                        } else if (field == "damping") {
                            readNumber(s, i, cfg.damping);
                        } else if (field == "gravity") {
                            readNumber(s, i, cfg.gravity);
                        } else if (field == "inertia") {
                            readNumber(s, i, cfg.inertia);
                        } else if (field == "maxAngle") {
                            readNumber(s, i, cfg.maxAngle);
                        } else if (field == "stretch") {
                            readNumber(s, i, cfg.stretch);
                        } else {
                            skipValue(s, i);
                        }
                        skipWs(s, i);
                        if (i < s.size() && s[i] == ',') ++i;
                    }
                    if (!cfg.boneName.empty()) {
                        cfg.boneTag = vh_ext::boneTagOf(cfg.boneName);
                        prof.bones.push_back(cfg);
                    }
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            if (!prof.bones.empty()) out.push_back(std::move(prof));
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

std::wstring g_modsDir;
int g_mode = 2;  // Normal by default
std::vector<Profile> g_profiles;

struct PedKey {
    uint64_t pedA = 0;
    int boneTag = 0;
    bool operator<(const PedKey& o) const { return pedA != o.pedA ? pedA < o.pedA : boneTag < o.boneTag; }
};
std::map<PedKey, SpringState> g_states;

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
    g_states.clear();
    if (g_modsDir.empty()) return;
    for (const std::wstring& rel : {L"Custom Characters\\loader\\physics.json", L"VicePeds.physics.json"}) {
        const std::string text = readWholeFile(g_modsDir + L"\\" + rel);
        if (text.empty()) continue;
        auto loaded = parseProfilesJson(text);
        g_profiles.insert(g_profiles.end(), std::make_move_iterator(loaded.begin()), std::make_move_iterator(loaded.end()));
    }
    if (!g_profiles.empty()) {
        char buf[128];
        snprintf(buf, sizeof(buf), "VicePeds: jiggle loaded %zu physics profile(s) (ViceHook pose=%s)",
                 g_profiles.size(), vh_ext::hasBoneRotation() ? "ready" : "unavailable");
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

void clearAll() {
    g_states.clear();
}

void tick(Ped player, const std::vector<Ped>& extraPeds, float dt) {
    if (g_mode <= 0 || g_profiles.empty() || !vh_ext::hasBoneRotation()) return;
    const float intensity = kModeScale[g_mode];

    const Vector3 playerPos = player.valid() && ENTITY::DOES_ENTITY_EXIST(player)
        ? ENTITY::GET_ENTITY_COORDS(player, TRUE)
        : Vector3{};

    auto processPed = [&](Ped ped, bool isPlayer) {
        if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
        const uint64_t modelKey = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);  // GET_ENTITY_MODEL (64-bit)
        const Profile* prof = findProfile(modelKey);
        if (!prof) return;
        const Vector3 pos = isPlayer ? playerPos : ENTITY::GET_ENTITY_COORDS(ped, TRUE);
        const float dx = pos.x - playerPos.x, dy = pos.y - playerPos.y, dz = pos.z - playerPos.z;
        const float distSq = isPlayer ? 0.0f : (dx * dx + dy * dy + dz * dz);
        if (!isPlayer && distSq > 40.0f * 40.0f) return;  // skip distant NPCs
        const float headingDeg = ENTITY::GET_ENTITY_HEADING(ped) * (180.0f / kPi);

        for (const BoneConfig& cfg : prof->bones) {
            SpringState& st = g_states[{ped.a, cfg.boneTag}];
            st.step(cfg, pos.x, pos.y, pos.z, headingDeg, dt, intensity);
            bone_budget::Request req;
            req.ped = ped;
            req.boneTag = cfg.boneTag;
            req.priority = isPlayer ? bone_budget::Priority::PlayerJiggle : bone_budget::Priority::NpcJiggle;
            req.distanceSq = distSq;
            req.hasRot = true;
            req.rx = st.rx, req.ry = st.ry, req.rz = st.rz;
            if (cfg.stretch > 0.0f && vh_ext::hasBoneTransform()) {
                req.hasXform = true;
                req.tx = st.tx, req.ty = st.ty, req.tz = st.tz;
                req.sx = req.sy = req.sz = 1.0f;
            }
            bone_budget::shared().submit(req);
        }
    };

    processPed(player, true);
    for (const Ped& npc : extraPeds) {
        if (npc != player) processPed(npc, false);
    }
}
#endif

}  // namespace jiggle
