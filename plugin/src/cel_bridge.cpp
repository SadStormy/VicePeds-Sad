#include "cel_bridge.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#include "natives.h"

#include "../../celshading/include/vicecel_api.h"
#include "../../celshading/src/cel_params.h"

namespace cel_bridge {

namespace {

constexpr uint64_t kJasonKey = 0xFBF1DAE41545B75Dull;
constexpr uint64_t kLuciaKey = 0x6B13B6B43F959856ull;

constexpr float kSssScale[4] = {0.0f, 0.35f, 0.65f, 1.10f};
constexpr float kOutlineScale[4] = {0.0f, 0.25f, 0.55f, 1.00f};
constexpr float kEmissiveScale[4] = {0.0f, 0.55f, 0.90f, 1.50f};

std::wstring g_modsDir;
HMODULE g_ownedCelLib = nullptr;  // Only non-null if VicePeds had to LoadLibrary ViceCel.asi itself
const ViceCelApi* g_api = nullptr;
std::string g_missingReason;
std::vector<vicecel::MaterialProfile> g_profiles;
std::map<uint64_t, bool> g_alphaModified;

int g_preset = VICECEL_PRESET_CUSTOM_PEDS;
int g_sssLevel = 2;
int g_outlineLevel = 2;
int g_emissiveLevel = 2;

std::string readWholeFile(const std::wstring& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

const vicecel::MaterialProfile* findProfile(uint64_t modelKey) {
    for (const auto& p : g_profiles) {
        if (p.modelKey && p.modelKey == modelKey) return &p;
    }
    if (modelKey == kJasonKey) {
        for (const auto& p : g_profiles) if (p.key == "jason") return &p;
    }
    if (modelKey == kLuciaKey) {
        for (const auto& p : g_profiles) if (p.key == "lucia") return &p;
    }
    return nullptr;
}

void pushConfigToCore() {
    if (!g_api || !g_api->setConfig) return;
    ViceCelConfig cfg = vicecel::defaultConfig(static_cast<ViceCelPreset>(std::clamp(g_preset, 0, 5)));
    cfg.sssStrength = kSssScale[std::clamp(g_sssLevel, 0, 3)];
    cfg.outlineStrength = kOutlineScale[std::clamp(g_outlineLevel, 0, 3)];
    cfg.emissiveBoost = kEmissiveScale[std::clamp(g_emissiveLevel, 0, 3)];
    g_api->setConfig(&cfg);
}

bool projectWorldToScreen(const Vector3& world, float& outU, float& outV) {
    float sx = 0.0f, sy = 0.0f;
    const BOOL ok = GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(
        world, reinterpret_cast<Any>(&sx), reinterpret_cast<Any>(&sy));
    if (ok == FALSE) return false;
    outU = sx;
    outV = sy;
    return true;
}

}  // namespace

bool init(const std::wstring& modsDir) {
    g_modsDir = modsDir;
    g_api = nullptr;
    g_missingReason.clear();

    // 1. Prefer already-loaded ViceCel.asi (VODKA loads ViceCel.asi before VicePeds.asi alphabetically).
    HMODULE celMod = GetModuleHandleW(L"ViceCel.asi");
    if (!celMod && !modsDir.empty()) {
        const std::wstring path = modsDir + L"\\ViceCel.asi";
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            celMod = LoadLibraryW(path.c_str());
            g_ownedCelLib = celMod;
        }
    }

    const ViceCelApi* api = nullptr;
    if (celMod) {
        const auto getter = reinterpret_cast<ViceCelGetApiFn>(GetProcAddress(celMod, "ViceCel_GetApi"));
        if (getter) api = getter();
    }

    if (vicecel::verifyCoreApi(api, &g_missingReason)) {
        g_api = api;
        pushConfigToCore();
        char buf[160];
        std::snprintf(buf, sizeof(buf), "VicePeds: connected to required ViceCel Core mod v%s (API v%u)",
                      g_api->modVersion ? g_api->modVersion : "?", g_api->apiVersion);
        logLine(buf);
    } else {
        logLine(("VicePeds: REQUIRED dependency missing — " + g_missingReason).c_str());
    }

    reloadProfiles();
    return g_api != nullptr;
}

void reloadProfiles() {
    g_profiles.clear();
    if (g_modsDir.empty()) return;
    for (const std::wstring& rel : {L"\\Custom Characters\\loader\\materials.json", L"\\VicePeds.materials.json"}) {
        const std::string text = readWholeFile(g_modsDir + rel);
        if (text.empty()) continue;
        auto parsed = vicecel::parseMaterialsJson(text);
        g_profiles.insert(g_profiles.end(), std::make_move_iterator(parsed.begin()), std::make_move_iterator(parsed.end()));
    }
    if (!g_profiles.empty()) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "VicePeds: loaded %zu character material profile(s) (Alpha/SSS/Emissive/Cel)", g_profiles.size());
        logLine(buf);
    }
}

void onUnload() {
    if (g_api && g_api->beginPedFrame && g_api->endPedFrame) {
        g_api->beginPedFrame();
        g_api->endPedFrame();
    }
    g_api = nullptr;
    g_profiles.clear();
    g_alphaModified.clear();
    if (g_ownedCelLib) {
        FreeLibrary(g_ownedCelLib);
        g_ownedCelLib = nullptr;
    }
}

bool connected() { return g_api != nullptr; }
const std::string& missingReason() { return g_missingReason; }
const char* modVersion() { return (g_api && g_api->modVersion) ? g_api->modVersion : "missing"; }

void tick(Ped player, const std::vector<Ped>& extraPeds, bool firstPerson) {
    const Vector3 camPos = CAM::GET_FINAL_RENDERED_CAM_COORD();
    const bool sendRegions = g_api && g_api->beginPedFrame && g_api->submitPedRegion && g_api->endPedFrame && g_preset != VICECEL_PRESET_OFF;

    if (sendRegions) g_api->beginPedFrame();

    auto handlePed = [&](Ped ped, bool isPlayer) {
        if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
        const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);  // 64-bit GET_ENTITY_MODEL
        const vicecel::MaterialProfile* prof = findProfile(model);
        if (!prof) {
            auto it = g_alphaModified.find(ped.a);
            if (it != g_alphaModified.end() && it->second) {
                ENTITY::RESET_ENTITY_ALPHA(ped);
                it->second = false;
            }
            return;
        }

        // 1. Native emissive scale for glowing custom peds.
        if (prof->hasEmissive && prof->emissiveScale > 0.05f) {
            const float boost = kEmissiveScale[std::clamp(g_emissiveLevel, 0, 3)];
            if (boost > 0.01f) {
                PED::SET_PED_EMISSIVE_SCALE(ped, std::min(5.0f, prof->emissiveScale * boost));
            }
        }

        // 2. Native entity alpha for BLEND translucent characters (e.g. glass/hologram avatars).
        if (prof->alphaMode == 2 && prof->minOpacity < 0.98f) {
            const int alpha = std::clamp(static_cast<int>(std::lround(prof->minOpacity * 255.0f)), 25, 255);
            ENTITY::SET_ENTITY_ALPHA(ped, alpha, FALSE);
            g_alphaModified[ped.a] = true;
        } else {
            auto it = g_alphaModified.find(ped.a);
            if (it != g_alphaModified.end() && it->second) {
                ENTITY::RESET_ENTITY_ALPHA(ped);
                it->second = false;
            }
        }

        // 3. Submit projected screen-space region to ViceCel Core D3D12 shader.
        // In First-Person mode, skip the player's own screen-space ellipse so looking down at torso/hands has no seam.
        if (!sendRegions || (isPlayer && firstPerson)) return;
        if (!prof->hasCel && !prof->hasSss && !prof->hasEmissive && prof->alphaMode == 0) return;

        const Vector3 pos = ENTITY::GET_ENTITY_COORDS(ped, TRUE);
        const float dx = pos.x - camPos.x, dy = pos.y - camPos.y, dz = pos.z - camPos.z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!isPlayer && dist > 35.0f) return;

        const Vector3 headPos{pos.x, pos.y, pos.z + 0.92f};
        const Vector3 feetPos{pos.x, pos.y, pos.z - 0.96f};
        float hu = 0.0f, hv = 0.0f, fu = 0.0f, fv = 0.0f;
        if (!projectWorldToScreen(headPos, hu, hv) || !projectWorldToScreen(feetPos, fu, fv)) return;

        vicecel::MaterialProfile scaled = *prof;
        const float sssMul = kSssScale[std::clamp(g_sssLevel, 0, 3)] / 0.65f;
        const float outMul = kOutlineScale[std::clamp(g_outlineLevel, 0, 3)] / 0.55f;
        const float emiMul = kEmissiveScale[std::clamp(g_emissiveLevel, 0, 3)] / 0.90f;
        scaled.sssStrength *= sssMul;
        scaled.outlineStrength *= outMul;
        scaled.emissiveScale *= emiMul;

        ViceCelPedRegion reg{};
        if (vicecel::buildPedRegion(scaled, hu, hv, fu, fv, dist, reg)) {
            g_api->submitPedRegion(&reg);
        }
    };

    handlePed(player, true);
    for (const Ped& npc : extraPeds) {
        if (npc != player) handlePed(npc, false);
    }

    if (sendRegions) g_api->endPedFrame();
}

int preset() { return g_preset; }
void setPreset(int p) {
    g_preset = std::clamp(p, 0, 5);
    pushConfigToCore();
}
const char* presetLabel(int p) { return vicecel::presetName(p); }

int sssLevel() { return g_sssLevel; }
void setSssLevel(int lvl) {
    g_sssLevel = std::clamp(lvl, 0, 3);
    pushConfigToCore();
}
const char* sssLabel(int lvl) {
    static const char* kLabels[4] = {"Off", "Subtle", "Natural", "Strong"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

int outlineLevel() { return g_outlineLevel; }
void setOutlineLevel(int lvl) {
    g_outlineLevel = std::clamp(lvl, 0, 3);
    pushConfigToCore();
}
const char* outlineLabel(int lvl) {
    static const char* kLabels[4] = {"Off", "Thin", "Anime", "Bold Ink"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

int emissiveLevel() { return g_emissiveLevel; }
void setEmissiveLevel(int lvl) {
    g_emissiveLevel = std::clamp(lvl, 0, 3);
    pushConfigToCore();
}
const char* emissiveLabel(int lvl) {
    static const char* kLabels[4] = {"Off", "Soft", "Normal", "Neon"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

}  // namespace cel_bridge
