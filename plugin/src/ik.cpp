#include "ik.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#ifndef VP_UNIT_TEST
#include <windows.h>
#include <fstream>
#include <sstream>
#include "char_config.h"
#include "main.h"
#include "natives.h"
#include "swap.h"
#include "vh_ext.h"
#endif

namespace ik {

namespace {

float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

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

bool readFloat3(const std::string& s, size_t& i, float out[3]) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    float v[3] = {0.0f, 0.0f, 0.0f};
    for (int k = 0; k < 3; ++k) {
        if (!readNumber(s, i, v[k])) return false;
        skipWs(s, i);
        if (k < 2) {
            if (i >= s.size() || s[i] != ',') return false;
            ++i;
        }
    }
    while (i < s.size() && s[i] != ']') ++i;
    if (i < s.size() && s[i] == ']') ++i;
    for (int k = 0; k < 3; ++k) out[k] = v[k];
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
        const char open = s[i], close = (open == '{') ? '}' : ']';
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

bool parseIkObjectBody(const std::string& s, size_t& i, Profile& prof) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{') return false;
    ++i;
    bool gotIkField = false;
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
        if (field == "ik") {
            if (parseIkObjectBody(s, i, prof)) gotIkField = true;
        } else if (field == "handScale" && readNumber(s, i, num)) {
            prof.handScale = clampf(num, 0.35f, 2.5f);
            gotIkField = true;
        } else if (field == "userHandScale" && readNumber(s, i, num)) {
            prof.userHandScale = clampf(num, 0.5f, 1.8f);
            gotIkField = true;
        } else if (field == "ankleHeight" && readNumber(s, i, num)) {
            prof.ankleHeight = clampf(num, 0.01f, 0.5f);
            gotIkField = true;
        } else if (field == "heelDrop" && readNumber(s, i, num)) {
            prof.heelDrop = clampf(num, -0.3f, 0.3f);
            gotIkField = true;
        } else if (field == "footSoleOffsetCm" && readNumber(s, i, num)) {
            prof.footSoleOffsetCm = clampf(num, -20.0f, 20.0f);
            gotIkField = true;
        } else if (field == "handGripOffsetMm" && readFloat3(s, i, prof.handGripOffsetMm)) {
            for (int k = 0; k < 3; ++k) prof.handGripOffsetMm[k] = clampf(prof.handGripOffsetMm[k], -60.0f, 60.0f);
            gotIkField = true;
        } else {
            skipValue(s, i);
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    return gotIkField;
}

}  // namespace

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
        Profile prof{};
        prof.key = key;
        parseHexKey(key, prof.modelKey);
        if (i < s.size() && s[i] == '{') {
            if (parseIkObjectBody(s, i, prof)) {
                out.push_back(std::move(prof));
            }
        } else {
            skipValue(s, i);
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    return out;
}

bool hasCustomOffset(const Profile& prof) {
    const float gripMag = std::fabs(prof.handGripOffsetMm[0]) + std::fabs(prof.handGripOffsetMm[1]) +
                          std::fabs(prof.handGripOffsetMm[2]);
    return gripMag > 0.25f || std::fabs(prof.footSoleOffsetCm) > 0.1f ||
           std::fabs(prof.userHandScale - 1.0f) > 0.02f;
}

#ifndef VP_UNIT_TEST
namespace {

constexpr uint64_t kJasonKey = 0xFBF1DAE41545B75Dull;
constexpr uint64_t kLuciaKey = 0x6B13B6B43F959856ull;
constexpr int kTagHandL = 18905;  // SKEL_L_Hand
constexpr int kTagHandR = 57005;  // SKEL_R_Hand
constexpr int kTagFootL = 14201;  // SKEL_L_Foot
constexpr int kTagFootR = 52301;  // SKEL_R_Foot

std::wstring g_modsDir;
int g_mode = static_cast<int>(Mode::Auto);
std::vector<Profile> g_profiles;

struct PedIkCache {
    uint64_t modelKey = 0;
    uint32_t lastTick = 0;
};
std::map<uint64_t, PedIkCache> g_seen;
uint32_t g_tickCount = 0;

std::string readWholeFile(const std::wstring& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

const Profile* findProfile(uint64_t modelKey) {
    for (const auto& p : g_profiles) {
        if (p.modelKey != 0 && p.modelKey == modelKey) return &p;
    }
    if (modelKey == kJasonKey) {
        for (const auto& p : g_profiles) if (p.key == "jason") return &p;
    }
    if (modelKey == kLuciaKey) {
        for (const auto& p : g_profiles) if (p.key == "lucia") return &p;
    }
    return nullptr;
}

void mergeProfiles(const std::vector<Profile>& incoming) {
    for (const auto& p : incoming) {
        bool replaced = false;
        for (auto& existing : g_profiles) {
            const bool same = (p.modelKey != 0 && existing.modelKey == p.modelKey) ||
                              (!p.key.empty() && existing.key == p.key);
            if (same) {
                existing = p;
                replaced = true;
                break;
            }
        }
        if (!replaced) g_profiles.push_back(p);
    }
}

void applyPedIk(Ped ped, bool instantLegSetup) {
    if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
    PED::SET_PED_CAN_ARM_IK(ped, TRUE);
    PED::SET_PED_CAN_HEAD_IK(ped, TRUE);
    PED::SET_PED_LEG_IK_MODE(ped, 2);  // full terrain/stair/heel leg IK
    if (instantLegSetup) {
        PED::FORCE_INSTANT_LEG_IK_SETUP(ped);
    }
}

void submitProfileOffsets(Ped ped, const Profile& prof, bool isPlayer, bone_budget::Allocator& budget) {
    if (!vh_ext::hasBoneTransform() || !hasCustomOffset(prof)) return;
    const bone_budget::Priority prio = isPlayer ? bone_budget::Priority::PlayerFacial : bone_budget::Priority::NpcFacial;
    const float gx = clampf(prof.handGripOffsetMm[0] * 0.001f, -0.06f, 0.06f);
    const float gy = clampf(prof.handGripOffsetMm[1] * 0.001f, -0.06f, 0.06f);
    const float gz = clampf(prof.handGripOffsetMm[2] * 0.001f, -0.06f, 0.06f);
    const float hScale = clampf(prof.userHandScale, 0.5f, 1.8f);
    if (std::fabs(gx) + std::fabs(gy) + std::fabs(gz) > 0.00025f || std::fabs(hScale - 1.0f) > 0.02f) {
        for (int idx = 0; idx < 2; ++idx) {
            bone_budget::Request req{};
            req.ped = ped;
            req.boneTag = (idx == 0) ? kTagHandL : kTagHandR;
            req.priority = prio;
            req.activityScore = 5.0f;
            req.hasXform = true;
            req.tx = (idx == 0) ? -gx : gx;
            req.ty = gy;
            req.tz = gz;
            req.sx = req.sy = req.sz = hScale;
            budget.submit(req);
        }
    }
    const float soleM = clampf(prof.footSoleOffsetCm * 0.01f, -0.20f, 0.20f);
    if (std::fabs(soleM) > 0.001f) {
        for (int tag : {kTagFootL, kTagFootR}) {
            bone_budget::Request req{};
            req.ped = ped;
            req.boneTag = tag;
            req.priority = prio;
            req.activityScore = 4.0f;
            req.hasXform = true;
            req.tz = soleM;
            req.sx = req.sy = req.sz = 1.0f;
            budget.submit(req);
        }
    }
}

}  // namespace

void init(const std::wstring& modsDir) {
    g_modsDir = modsDir;
    g_seen.clear();
    g_tickCount = 0;
    reload();
}

void reload() {
    g_profiles.clear();
    // 1. Primary source: direct .character IK headers & merged story overrides via char_config / ViceMaterials.dll.
    const std::string directIk = char_config::mergedSectionJson(VICE_CONFIG_IK);
    if (!directIk.empty()) mergeProfiles(parseProfilesJson(directIk));
    const std::string directFp = char_config::mergedSectionJson(VICE_CONFIG_FIRSTPERSON);
    if (!directFp.empty()) {
        for (const auto& p : parseProfilesJson(directFp)) {
            const bool exists = std::any_of(g_profiles.begin(), g_profiles.end(), [&](const Profile& e) {
                return (p.modelKey != 0 && e.modelKey == p.modelKey) || (!p.key.empty() && e.key == p.key);
            });
            if (!exists) g_profiles.push_back(p);
        }
    }
    // 2. Fallback disk JSONs for standalone/unit setups.
    if (!g_modsDir.empty()) {
        for (const std::wstring& rel : {
                 L"Custom Characters\\loader\\firstperson.json",
                 L"Custom Characters\\loader\\ik.json",
                 L"VicePeds.firstperson.json",
                 L"VicePeds.ik.json"}) {
            const std::string text = readWholeFile(g_modsDir + L"\\" + rel);
            if (text.empty()) continue;
            for (const auto& p : parseProfilesJson(text)) {
                const bool exists = std::any_of(g_profiles.begin(), g_profiles.end(), [&](const Profile& e) {
                    return (p.modelKey != 0 && e.modelKey == p.modelKey) || (!p.key.empty() && e.key == p.key);
                });
                if (!exists) g_profiles.push_back(p);
            }
        }
    }
    if (!g_profiles.empty()) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "VicePeds: IK loaded %zu character calibration profile(s) from .character/config",
                      g_profiles.size());
        logLine(buf);
    }
}

void setMode(int m) {
    g_mode = std::clamp(m, 0, 2);
}

int mode() { return g_mode; }

const char* modeLabel(int m) {
    static const char* kLabels[3] = {"Off", "Auto (Full IK)", "Force Continuous"};
    return kLabels[std::clamp(m, 0, 2)];
}

void onSwapOrSpawn(Ped ped) {
    if (g_mode == static_cast<int>(Mode::Off)) return;
    if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
    applyPedIk(ped, true);
    const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);
    g_seen[ped.a] = {model, g_tickCount};
}

void tick(Ped player, const std::vector<Ped>& extraPeds, bone_budget::Allocator* budget) {
    if (g_mode == static_cast<int>(Mode::Off)) return;
    ++g_tickCount;
    const bool forceEveryFrame = (g_mode == static_cast<int>(Mode::ForceFull));

    auto handle = [&](Ped ped, bool isPlayer) {
        if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
        const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);
        auto it = g_seen.find(ped.a);
        const bool isNewOrChanged = (it == g_seen.end() || it->second.modelKey != model);
        if (isNewOrChanged) {
            applyPedIk(ped, true);
            g_seen[ped.a] = {model, g_tickCount};
        } else if (forceEveryFrame || (isPlayer && (g_tickCount % 60u) == 0u)) {
            applyPedIk(ped, false);
            it->second.lastTick = g_tickCount;
        }
        if (budget) {
            if (const Profile* prof = findProfile(model)) {
                submitProfileOffsets(ped, *prof, isPlayer, *budget);
            }
        }
    };

    handle(player, true);
    for (const Ped& npc : extraPeds) {
        if (npc != player) handle(npc, false);
    }

    if ((g_tickCount & 0x7Fu) == 0u) {
        for (auto it = g_seen.begin(); it != g_seen.end();) {
            if (g_tickCount - it->second.lastTick > 600u) it = g_seen.erase(it);
            else ++it;
        }
    }
}

void clearAll() {
    g_seen.clear();
}
#endif

}  // namespace ik
