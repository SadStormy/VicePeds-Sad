#include "firstperson.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#ifndef VP_UNIT_TEST
#include <windows.h>
#include <fstream>
#include <sstream>
#include "char_config.h"
#include "natives.h"
#endif

namespace firstperson {

namespace {
constexpr float kStockEyeHeight = 1.68f;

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

bool readBool(const std::string& s, size_t& i, bool& out) {
    skipWs(s, i);
    if (s.compare(i, 4, "true") == 0) {
        i += 4;
        out = true;
        return true;
    }
    if (s.compare(i, 5, "false") == 0) {
        i += 5;
        out = false;
        return true;
    }
    return false;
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
        if (i >= s.size() || s[i] != '{') {
            skipValue(s, i);
        } else {
            ++i;
            Profile prof;
            prof.key = key;
            parseHexKey(key, prof.modelKey);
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
                if (field == "enabled") {
                    readBool(s, i, prof.enabled);
                } else if (field == "hasFpHead") {
                    readBool(s, i, prof.hasFpHead);
                } else if (field == "fpLayer") {
                    readString(s, i, prof.fpLayer);
                } else if (field == "eyeHeight" && readNumber(s, i, num)) {
                    prof.eyeHeight = std::clamp(num, 0.3f, 20.0f);
                } else if (field == "eyeOffsetYCm" && readNumber(s, i, num)) {
                    prof.eyeOffsetYCm = std::clamp(num, -25.0f, 25.0f);
                } else if (field == "eyeOffsetZCm" && readNumber(s, i, num)) {
                    prof.eyeOffsetZCm = std::clamp(num, -20.0f, 20.0f);
                } else if (field == "headTris" && readNumber(s, i, num)) {
                    prof.headTris = std::max(0, static_cast<int>(num));
                } else if (field == "bodyTris" && readNumber(s, i, num)) {
                    prof.bodyTris = std::max(0, static_cast<int>(num));
                } else {
                    skipValue(s, i);
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            out.push_back(std::move(prof));
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    return out;
}

State evaluateState(const Profile* prof, bool fpActive, bool fpAim, bool fpVeh, Mode mode, float userNearClipCm) {
    State st{};
    st.inFirstPerson = fpActive || fpAim || fpVeh;
    st.aimingFp = fpAim;
    st.inVehicleFp = fpVeh;
    st.hasSplitHead = prof && prof->enabled && (prof->headTris > 0 || prof->hasFpHead);
    if (prof) {
        st.eyeDeltaMeters = (prof->eyeHeight - kStockEyeHeight) + prof->eyeOffsetYCm * 0.01f;
    }
    const float baseClip = std::clamp(userNearClipCm * 0.01f, 0.02f, 0.25f);
    if (mode == Mode::Off || !st.inFirstPerson) {
        st.nearClipMeters = 0.05f;
    } else if (mode == Mode::AdaptiveEye && !st.hasSplitHead) {
        // Legacy single-carrier custom ped without FP head split: nudge near clip slightly forward to reduce clipping.
        st.nearClipMeters = std::max(baseClip, 0.11f);
    } else {
        st.nearClipMeters = baseClip;
    }
    return st;
}

#ifndef VP_UNIT_TEST
namespace {
constexpr uint64_t kJasonKey = 0xFBF1DAE41545B75Dull;
constexpr uint64_t kLuciaKey = 0x6B13B6B43F959856ull;
constexpr float kNearClipCm[4] = {5.0f, 3.0f, 9.0f, 13.0f};

std::wstring g_modsDir;
int g_mode = static_cast<int>(Mode::NativeSplit);
int g_nearClipLvl = 0;
std::vector<Profile> g_profiles;
State g_state{};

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
    g_state = {};
    reload();
}

void reload() {
    g_profiles.clear();
    auto upsert = [](std::vector<Profile>&& incoming) {
        for (auto& prof : incoming) {
            bool replaced = false;
            for (auto& existing : g_profiles) {
                const bool same = (prof.modelKey != 0 && existing.modelKey == prof.modelKey) ||
                                  (!prof.key.empty() && existing.key == prof.key);
                if (same) {
                    existing = std::move(prof);
                    replaced = true;
                    break;
                }
            }
            if (!replaced) g_profiles.push_back(std::move(prof));
        }
    };
    if (!g_modsDir.empty()) {
        const std::string loaderText = readWholeFile(g_modsDir + L"\\Custom Characters\\loader\\firstperson.json");
        if (!loaderText.empty()) upsert(parseProfilesJson(loaderText));
    }
    const std::string directText = char_config::mergedSectionJson(VICE_CONFIG_FIRSTPERSON);
    if (!directText.empty()) upsert(parseProfilesJson(directText));
    if (!g_modsDir.empty()) {
        const std::string storyText = readWholeFile(g_modsDir + L"\\VicePeds.firstperson.json");
        if (!storyText.empty()) upsert(parseProfilesJson(storyText));
    }
    if (!g_profiles.empty()) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "VicePeds: first-person loaded %zu profile(s) from .character/config (head-hidden split + shadows/reflections)",
                      g_profiles.size());
        logLine(buf);
    }
}

void setMode(int m) { g_mode = std::clamp(m, 0, 2); }
int mode() { return g_mode; }
const char* modeLabel(int m) {
    static const char* kLabels[3] = {"Off", "Native Split (Head Hidden)", "Adaptive Eye + Near Clip"};
    return kLabels[std::clamp(m, 0, 2)];
}

void setNearClipLevel(int lvl) { g_nearClipLvl = std::clamp(lvl, 0, 3); }
int nearClipLevel() { return g_nearClipLvl; }
const char* nearClipLabel(int lvl) {
    static const char* kLabels[4] = {"Default (5 cm)", "Close (3 cm)", "Wide (9 cm)", "Extra (13 cm)"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

void tick(Ped player) {
    const bool fpActive = CAM::IS_FIRST_PERSON_CAMERA_ACTIVE(FALSE, FALSE, FALSE) != FALSE;
    const bool fpAim = CAM::IS_FIRST_PERSON_AIM_CAM_ACTIVE() != FALSE;
    const bool fpVeh = CAM::IS_CINEMATIC_FIRST_PERSON_VEHICLE_INTERIOR_CAM_RENDERING() != FALSE;
    const Profile* prof = nullptr;
    if (player.valid() && ENTITY::DOES_ENTITY_EXIST(player)) {
        const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, player);
        prof = findProfile(model);
    }
    g_state = evaluateState(prof, fpActive, fpAim, fpVeh, static_cast<Mode>(g_mode), kNearClipCm[g_nearClipLvl]);
}

bool active() { return g_state.inFirstPerson; }
State currentState() { return g_state; }
void clearAll() { g_state = {}; }
#endif

}  // namespace firstperson
