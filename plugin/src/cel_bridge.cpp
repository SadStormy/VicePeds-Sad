#include "cel_bridge.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#include "char_config.h"
#include "follow.h"
#include "main.h"
#include "natives.h"

#include "../../celshading/include/vicecel_api.h"
#include "../../celshading/src/cel_params.h"
#include "../../celshading/src/material_loader.h"

namespace cel_bridge {

namespace {

constexpr uint64_t kJasonKey = 0xFBF1DAE41545B75Dull;
constexpr uint64_t kLuciaKey = 0x6B13B6B43F959856ull;
constexpr uint64_t kNativeGetEntityModel = 0x6DEF2C9A2589560Cull;
constexpr uint64_t kNativeSetPedEmissiveScale = 0x904A2993EA9F3327ull;

// GTA VI bone tags used for partial-visibility projection (fall back to entity coords if bone query returns 0).
constexpr int kTagHead = 21030;    // SKEL_Head
constexpr int kTagPelvis = 11816;  // SKEL_Pelvis
constexpr int kTagFootL = 14201;   // SKEL_L_Foot
constexpr int kTagFootR = 52301;   // SKEL_R_Foot

// Relative multipliers applied onto each ViceCelPreset's tuned baseline (so ANIME_SOFT / ANIME_CRISP / MANGA_INK keep their look).
constexpr float kSssMult[4] = {0.0f, 0.55f, 1.00f, 1.60f};
constexpr float kOutlineMult[4] = {0.0f, 0.50f, 1.00f, 1.65f};
constexpr float kEmissiveMult[4] = {0.0f, 0.60f, 1.00f, 1.65f};

std::wstring g_modsDir;
const ViceCelApi* g_api = nullptr;
std::string g_missingReason;
std::vector<vicecel::MaterialProfile> g_profiles;
std::map<uint64_t, bool> g_alphaModified;
std::map<uint64_t, bool> g_emissiveModified;
bool g_checkedEmissiveNative = false;
bool g_hasEmissiveNative = false;
ULONGLONG g_lastBindTryMs = 0;

int g_preset = VICECEL_PRESET_CUSTOM_PEDS;
int g_sssLevel = 2;
int g_outlineLevel = 2;
int g_emissiveLevel = 2;
bool g_userCustomized = false;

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
    cfg.sssStrength *= kSssMult[std::clamp(g_sssLevel, 0, 3)];
    cfg.outlineStrength *= kOutlineMult[std::clamp(g_outlineLevel, 0, 3)];
    cfg.emissiveBoost *= kEmissiveMult[std::clamp(g_emissiveLevel, 0, 3)];
    vicecel::sanitizeConfig(cfg);
    g_api->setConfig(&cfg);
}

bool tryBindViceCel(bool logResult) {
    if (g_api) return true;
    // Never call LoadLibraryW on ViceCel.asi — ViceHook manages shadow-copying and unload handlers for all .asi mods.
    HMODULE celMod = GetModuleHandleW(L"ViceCel.asi");
    const ViceCelApi* api = nullptr;
    if (celMod) {
        const auto getter = reinterpret_cast<ViceCelGetApiFn>(GetProcAddress(celMod, "ViceCel_GetApi"));
        if (getter) api = getter();
    }

    std::string reason;
    if (vicecel::verifyCoreApi(api, &reason)) {
        g_api = api;
        g_missingReason.clear();
        // Respect existing ViceCel.ini preset on connect unless user explicitly changed a setting in VicePeds.
        if (g_userCustomized) {
            pushConfigToCore();
        } else if (g_api->getPreset) {
            g_preset = std::clamp(g_api->getPreset(), 0, 5);
        }
        if (logResult) {
            char buf[192];
            std::snprintf(buf, sizeof(buf), "VicePeds: connected to ViceCel Core mod v%s (API v%u)",
                          g_api->modVersion ? g_api->modVersion : "?", g_api->apiVersion);
            logLine(buf);
        }
        return true;
    }
    g_missingReason = reason;
    if (logResult) {
        logLine(("VicePeds: ViceCel Core status — " + g_missingReason).c_str());
    }
    return false;
}

bool projectWorldToScreen(const Vector3& world, float& outU, float& outV) {
    float sx = 0.0f, sy = 0.0f;
    const BOOL ok = GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(
        world, reinterpret_cast<Any>(&sx), reinterpret_cast<Any>(&sy));
    if (ok == FALSE) return false;
    if (!std::isfinite(sx) || !std::isfinite(sy)) return false;
    if (sx < -0.25f || sx > 1.25f || sy < -0.25f || sy > 1.25f) return false;
    outU = sx;
    outV = sy;
    return true;
}

bool tryBoneWorldPos(Ped ped, int boneTag, const Vector3& refPos, Vector3& outPos) {
    const Vector3 p = PED::GET_PED_BONE_COORDS(ped, boneTag, Vector3{0.0f, 0.0f, 0.0f});
    const float dx = p.x - refPos.x, dy = p.y - refPos.y, dz = p.z - refPos.z;
    const float distSq = dx * dx + dy * dy + dz * dz;
    // Reject uninitialized (0,0,0) or absurd (> 15 m from entity origin) bone coords gracefully.
    if ((p.x == 0.0f && p.y == 0.0f && p.z == 0.0f) || distSq > 225.0f) return false;
    outPos = p;
    return true;
}

bool hasEmissiveNative() {
    if (!g_checkedEmissiveNative) {
        g_checkedEmissiveNative = true;
        g_hasEmissiveNative = nativeExists(kNativeSetPedEmissiveScale) != FALSE;
    }
    return g_hasEmissiveNative;
}

}  // namespace

bool init(const std::wstring& modsDir) {
    g_modsDir = modsDir;
    g_api = nullptr;
    g_missingReason.clear();
    g_lastBindTryMs = GetTickCount64();

    const bool ok = tryBindViceCel(true);
    reloadProfiles();
    return ok;
}

int reloadProfiles() {
    g_profiles.clear();
    if (!g_modsDir.empty()) {
        std::vector<std::pair<std::string, std::string>> sources;
        const std::string loaderJson = readWholeFile(g_modsDir + L"\\Custom Characters\\loader\\materials.json");
        if (!loaderJson.empty()) sources.emplace_back("loader/materials.json", loaderJson);

        // Authoritative direct .character + ViceMaterials.dll merged materials (overrides stale loader/materials.json).
        const std::string directCharJson = char_config::mergedSectionJson(VICE_CONFIG_MATERIALS);
        if (!directCharJson.empty()) sources.emplace_back(".character/ViceMaterials", directCharJson);

        const std::string storyJson = readWholeFile(g_modsDir + L"\\VicePeds.materials.json");
        if (!storyJson.empty()) sources.emplace_back("VicePeds.materials.json", storyJson);

        // Also ingest optional per-character drop-in overrides under mods\ViceCel\materials\*.json.
        WIN32_FIND_DATAW fd{};
        const HANDLE find = FindFirstFileW((g_modsDir + L"\\ViceCel\\materials\\*.json").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                    const std::string txt = readWholeFile(g_modsDir + L"\\ViceCel\\materials\\" + fd.cFileName);
                    if (!txt.empty()) sources.emplace_back("ViceCel/materials", txt);
                }
            } while (FindNextFileW(find, &fd));
            FindClose(find);
        }
        g_profiles = vicecel::MaterialLoader::mergeJsonSources(sources);
    }

    if (g_api && g_api->apiVersion >= 2u && g_api->reloadMaterials) {
        g_api->reloadMaterials();
    }

    char buf[224];
    std::snprintf(buf, sizeof(buf), "VicePeds: loaded %zu character material profile(s) (%s)",
                  g_profiles.size(), char_config::statusSummary().c_str());
    logLine(buf);
    return static_cast<int>(g_profiles.size());
}

void onUnload() {
    if (g_api && g_api->beginPedFrame && g_api->endPedFrame) {
        g_api->beginPedFrame();
        g_api->endPedFrame();
    }
    g_api = nullptr;
    g_profiles.clear();
    g_alphaModified.clear();
    g_emissiveModified.clear();
}

bool connected() { return g_api != nullptr; }
const std::string& missingReason() { return g_missingReason; }
const char* modVersion() { return (g_api && g_api->modVersion) ? g_api->modVersion : "missing"; }

std::string statusSummary() {
    if (!g_api) return "ViceCel.asi missing in mods\\";
    char buf[224];
    if (g_api->apiVersion >= 2u && g_api->getDiagnostics) {
        ViceCelDiagnostics d{};
        d.size = sizeof(ViceCelDiagnostics);
        g_api->getDiagnostics(&d);
        if (d.lastError[0] != '\0') {
            std::snprintf(buf, sizeof(buf), "Error: %s", d.lastError);
            return buf;
        }
        if (!d.presentHooked) return "Waiting for ViceHook D3D12 Present hook...";
        std::snprintf(
            buf, sizeof(buf),
            "%s · %zu profile(s) · LUT %s · %llu frames",
            d.shaderReady ? "D3D12 Ready" : "D3D12 Standby",
            g_profiles.size(),
            d.lutActive ? "On" : "Standby",
            static_cast<unsigned long long>(d.framesRendered));
        return buf;
    }
    ViceCelStatus st{};
    st.size = sizeof(ViceCelStatus);
    g_api->getStatus(&st);
    if (st.lastError[0] != '\0') return std::string("Error: ") + st.lastError;
    std::snprintf(buf, sizeof(buf), "%s · %zu profile(s) · %llu frames",
                  st.shaderReady ? "D3D12 Ready" : "D3D12 Standby",
                  g_profiles.size(),
                  static_cast<unsigned long long>(st.framesRendered));
    return buf;
}

void tick(Ped player, const std::vector<Ped>& extraPeds, bool firstPerson, Ped previewPed) {
    // Lazy reconnect in case ViceHook loaded VicePeds.asi before ViceCel.asi (e.g. non-alphabetical filesystem).
    if (!g_api) {
        const ULONGLONG now = GetTickCount64();
        if (now - g_lastBindTryMs >= 1000ull) {
            g_lastBindTryMs = now;
            tryBindViceCel(true);
        }
    } else if (g_api->getPreset) {
        // Stay synced if user cycled presets via ViceCel's standalone Ctrl+F11 hotkey.
        const int corePreset = std::clamp(g_api->getPreset(), 0, 5);
        if (corePreset != g_preset) g_preset = corePreset;
    }

    const Vector3 camPos = CAM::GET_FINAL_RENDERED_CAM_COORD();
    float camFov = CAM::GET_GAMEPLAY_CAM_FOV();
    if (!std::isfinite(camFov) || camFov < 20.0f || camFov > 120.0f) camFov = 50.0f;

    const bool sendRegions = g_api && g_api->beginPedFrame && g_api->submitPedRegion && g_api->endPedFrame && g_preset != VICECEL_PRESET_OFF;
    const bool forceAnimePreset = g_preset >= VICECEL_PRESET_ANIME_SOFT;

    if (sendRegions) g_api->beginPedFrame();

    auto resetNativeOverrides = [&](Ped ped) {
        auto itA = g_alphaModified.find(ped.a);
        if (itA != g_alphaModified.end() && itA->second) {
            ENTITY::RESET_ENTITY_ALPHA(ped);
            itA->second = false;
        }
        auto itE = g_emissiveModified.find(ped.a);
        if (itE != g_emissiveModified.end() && itE->second && hasEmissiveNative()) {
            PED::SET_PED_EMISSIVE_SCALE(ped, 1.0f);
            itE->second = false;
        }
    };

    auto handlePed = [&](Ped ped, bool isPlayer, bool isPreview) {
        if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
        const uint64_t model = vh::invoke<uint64_t>(kNativeGetEntityModel, ped);
        const vicecel::MaterialProfile* prof = findProfile(model);
        if (!prof) {
            resetNativeOverrides(ped);
            return;
        }

        // 1. Guarded native emissive scale (resets cleanly to 1.0f when disabled).
        const float emiMul = kEmissiveMult[std::clamp(g_emissiveLevel, 0, 3)];
        if (hasEmissiveNative()) {
            if (prof->hasEmissive && prof->emissiveScale > 0.05f && emiMul > 0.01f) {
                PED::SET_PED_EMISSIVE_SCALE(ped, std::min(5.0f, prof->emissiveScale * emiMul));
                g_emissiveModified[ped.a] = true;
            } else {
                auto itE = g_emissiveModified.find(ped.a);
                if (itE != g_emissiveModified.end() && itE->second) {
                    PED::SET_PED_EMISSIVE_SCALE(ped, 1.0f);
                    itE->second = false;
                }
            }
        }

        // 2. Native whole-body entity alpha ONLY when the character's entire body is translucent (never for visor/eyelash BLEND).
        if (prof->wholeBodyOpacity < 0.98f) {
            const int alpha = std::clamp(static_cast<int>(std::lround(prof->wholeBodyOpacity * 255.0f)), 25, 255);
            ENTITY::SET_ENTITY_ALPHA(ped, alpha, FALSE);
            g_alphaModified[ped.a] = true;
        } else {
            auto itA = g_alphaModified.find(ped.a);
            if (itA != g_alphaModified.end() && itA->second) {
                ENTITY::RESET_ENTITY_ALPHA(ped);
                itA->second = false;
            }
        }

        // 3. Submit projected screen-space region to ViceCel Core D3D12 shader.
        // In First-Person mode, skip the player's own ellipse so looking down at torso/hands has zero seam.
        if (!sendRegions || (isPlayer && firstPerson)) return;
        const bool hasAnyEffect = prof->hasCel || prof->hasSss || prof->hasEmissive || prof->alphaMode != 0 ||
                                  prof->clearcoat > 0.04f || prof->pbrSpecular > 0.50f || forceAnimePreset;
        if (!hasAnyEffect) return;

        const Vector3 pos = ENTITY::GET_ENTITY_COORDS(ped, TRUE);
        const float dx = pos.x - camPos.x, dy = pos.y - camPos.y, dz = pos.z - camPos.z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!isPlayer && !isPreview && dist > 38.0f) return;

        const float knownH = follow::heightOf(model);
        const float charHeight = knownH > 0.25f ? knownH : 1.82f;

        // Anchor head, torso, and feet using live GTA VI bones when valid; fall back cleanly to height-scaled entity coords.
        Vector3 headPos{pos.x, pos.y, pos.z + charHeight * 0.48f};
        Vector3 torsoPos{pos.x, pos.y, pos.z};
        Vector3 feetPos{pos.x, pos.y, pos.z - charHeight * 0.50f};
        Vector3 boneTmp{};
        if (tryBoneWorldPos(ped, kTagHead, pos, boneTmp)) headPos = {boneTmp.x, boneTmp.y, boneTmp.z + charHeight * 0.08f};
        if (tryBoneWorldPos(ped, kTagPelvis, pos, boneTmp)) torsoPos = boneTmp;
        Vector3 footL{}, footR{};
        const bool okFL = tryBoneWorldPos(ped, kTagFootL, pos, footL);
        const bool okFR = tryBoneWorldPos(ped, kTagFootR, pos, footR);
        if (okFL && okFR) {
            feetPos = {(footL.x + footR.x) * 0.5f, (footL.y + footR.y) * 0.5f, std::min(footL.z, footR.z) - 0.06f};
        } else if (okFL) {
            feetPos = {footL.x, footL.y, footL.z - 0.06f};
        } else if (okFR) {
            feetPos = {footR.x, footR.y, footR.z - 0.06f};
        }

        float hu = 0.0f, hv = 0.0f, tu = 0.0f, tv = 0.0f, fu = 0.0f, fv = 0.0f;
        const bool hasH = projectWorldToScreen(headPos, hu, hv);
        const bool hasT = projectWorldToScreen(torsoPos, tu, tv);
        const bool hasF = projectWorldToScreen(feetPos, fu, fv);
        if (!hasH && !hasT && !hasF) return;

        vicecel::MaterialProfile scaled = *prof;
        if (forceAnimePreset && !scaled.hasCel) {
            const ViceCelConfig presetCfg = vicecel::defaultConfig(static_cast<ViceCelPreset>(g_preset));
            scaled.hasCel = true;
            scaled.shadingModel = 1;
            scaled.celBands = presetCfg.celBands;
            scaled.celSmoothness = presetCfg.celSmoothness;
            scaled.celRimStrength = presetCfg.celRimStrength;
            scaled.outlineStrength = presetCfg.outlineStrength;
            std::memcpy(scaled.celShadowTint, presetCfg.celShadowTint, sizeof(scaled.celShadowTint));
            std::memcpy(scaled.celRimColor, presetCfg.celRimColor, sizeof(scaled.celRimColor));
            std::memcpy(scaled.celOutlineColor, presetCfg.outlineColor, sizeof(scaled.celOutlineColor));
        }
        scaled.sssStrength *= kSssMult[std::clamp(g_sssLevel, 0, 3)];
        scaled.outlineStrength *= kOutlineMult[std::clamp(g_outlineLevel, 0, 3)];
        scaled.emissiveScale *= emiMul;

        ViceCelPedRegion reg{};
        if (vicecel::buildPartialPedRegion(scaled, hasH, hu, hv, hasT, tu, tv, hasF, fu, fv, dist, charHeight, camFov, reg)) {
            g_api->submitPedRegion(&reg);
        }
    };

    handlePed(player, true, false);
    if (previewPed.valid() && previewPed != player) {
        handlePed(previewPed, false, true);
    }
    for (const Ped& npc : extraPeds) {
        if (npc != player && npc != previewPed) handlePed(npc, false, false);
    }

    if (sendRegions) g_api->endPedFrame();
}

int preset() { return g_preset; }
void setPreset(int p) {
    g_preset = std::clamp(p, 0, 5);
    g_userCustomized = true;
    pushConfigToCore();
}
const char* presetLabel(int p) { return vicecel::presetName(p); }

int sssLevel() { return g_sssLevel; }
void setSssLevel(int lvl) {
    g_sssLevel = std::clamp(lvl, 0, 3);
    g_userCustomized = true;
    pushConfigToCore();
}
const char* sssLabel(int lvl) {
    static const char* kLabels[4] = {"Off", "Subtle", "Natural", "Strong"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

int outlineLevel() { return g_outlineLevel; }
void setOutlineLevel(int lvl) {
    g_outlineLevel = std::clamp(lvl, 0, 3);
    g_userCustomized = true;
    pushConfigToCore();
}
const char* outlineLabel(int lvl) {
    static const char* kLabels[4] = {"Off", "Thin", "Medium", "Bold"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

int emissiveLevel() { return g_emissiveLevel; }
void setEmissiveLevel(int lvl) {
    g_emissiveLevel = std::clamp(lvl, 0, 3);
    g_userCustomized = true;
    pushConfigToCore();
}
const char* emissiveLabel(int lvl) {
    static const char* kLabels[4] = {"Off", "Subtle", "Normal", "Bright"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

}  // namespace cel_bridge
