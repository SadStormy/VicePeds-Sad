// ViceMaterials.asi — ViceHook ASI Plugin for Vice Materials Loader.
// Shadow-copied & Insert-reloadable under ViceHook. Binds resident ViceMaterials.dll (via GetModuleHandleW
// or LoadLibraryExW outside loader lock inside ViceHookOnLoad), watches Custom Characters\*.character for
// live hot-reload, syncs ViceCel.asi, and drives standalone per-character material overrides (Emissive,
// Alpha, Skin SSS, Cel Shading) whenever VicePeds.asi is not claiming multi-ped renderer ownership.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "main.h"
#include "natives.h"

#include "../include/vicematerials_api.h"
#include "../../celshading/include/vicecel_api.h"
#include "../../celshading/src/cel_params.h"

namespace {

using UnloadRegFn = void (*)(HMODULE, void (*)());

constexpr uint64_t kNativeGetEntityModel = 0x6DEF2C9A2589560Cull;
constexpr uint64_t kNativeSetPedEmissiveScale = 0x904A2993EA9F3327ull;
constexpr int kTagHead = 21030;    // SKEL_Head
constexpr int kTagPelvis = 11816;  // SKEL_Pelvis
constexpr int kTagFootL = 14201;   // SKEL_L_Foot
constexpr int kTagFootR = 52301;   // SKEL_R_Foot

std::wstring g_modsDir;
HMODULE g_ownedDll = nullptr;  // non-null only if we explicitly LoadLibraryExW'd ViceMaterials.dll
const ViceMaterialsApi* g_matApi = nullptr;
const ViceCelApi* g_celApi = nullptr;
std::atomic<bool> g_initialized{false};
bool g_checkedEmissiveNative = false;
bool g_hasEmissiveNative = false;
bool g_standaloneAlphaApplied = false;
bool g_standaloneEmissiveApplied = false;
Ped g_lastStandalonePed{};

bool hasEmissiveNative() {
    if (!g_checkedEmissiveNative) {
        g_checkedEmissiveNative = true;
        g_hasEmissiveNative = nativeExists(kNativeSetPedEmissiveScale) != FALSE;
    }
    return g_hasEmissiveNative;
}

bool bindMaterialsDll(bool logResult) {
    if (g_matApi) return true;
    HMODULE mod = GetModuleHandleW(L"ViceMaterials.dll");
    if (!mod && !g_modsDir.empty()) {
        const std::wstring dllPath = g_modsDir + L"\\ViceMaterials.dll";
        mod = LoadLibraryExW(dllPath.c_str(), nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (mod) g_ownedDll = mod;
    }
    if (!mod) {
        if (logResult) {
            logLine("ViceMaterials.asi: ViceMaterials.dll not found in mods\\ (place ViceMaterials.dll beside ViceMaterials.asi)");
        }
        return false;
    }
    const auto getter = reinterpret_cast<ViceMaterialsGetApiFn>(GetProcAddress(mod, "ViceMaterials_GetApi"));
    const ViceMaterialsApi* api = getter ? getter() : nullptr;
    if (!api || api->apiVersion < VICEMATERIALS_API_VERSION || !api->reload || !api->findMaterialProfile) {
        if (logResult) {
            logLine("ViceMaterials.asi: ViceMaterials.dll has an incompatible ViceMaterials_GetApi() ABI");
        }
        return false;
    }
    g_matApi = api;
    if (!g_modsDir.empty() && g_matApi->setModsDir) {
        g_matApi->setModsDir(g_modsDir.c_str());
    }
    g_matApi->reload();
    if (logResult) {
        ViceMaterialsDiagnostics d{};
        d.size = sizeof(d);
        if (g_matApi->getDiagnostics) g_matApi->getDiagnostics(&d);
        char buf[256];
        std::snprintf(
            buf, sizeof(buf),
            "ViceMaterials.asi: bound ViceMaterials.dll v%s (%d .character, %d material profile(s), %d embedded map(s))",
            g_matApi->modVersion ? g_matApi->modVersion : "?",
            d.characterFilesScanned, d.materialProfilesLoaded, d.embeddedTexturesAvailable);
        logLine(buf);
    }
    return true;
}

bool tryBindViceCel() {
    if (g_celApi) return true;
    HMODULE celMod = GetModuleHandleW(L"ViceCel.asi");
    if (!celMod) return false;
    const auto getter = reinterpret_cast<ViceCelGetApiFn>(GetProcAddress(celMod, "ViceCel_GetApi"));
    const ViceCelApi* api = getter ? getter() : nullptr;
    if (vicecel::verifyCoreApi(api, nullptr)) {
        g_celApi = api;
        return true;
    }
    return false;
}

bool projectWorldToScreen(const Vector3& world, float& outU, float& outV) {
    float sx = 0.0f, sy = 0.0f;
    const BOOL ok = GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(
        world, reinterpret_cast<Any>(&sx), reinterpret_cast<Any>(&sy));
    if (ok == FALSE || !std::isfinite(sx) || !std::isfinite(sy)) return false;
    if (sx < -0.25f || sx > 1.25f || sy < -0.25f || sy > 1.25f) return false;
    outU = sx;
    outV = sy;
    return true;
}

bool tryBoneWorldPos(Ped ped, int boneTag, const Vector3& refPos, Vector3& outPos) {
    const Vector3 p = PED::GET_PED_BONE_COORDS(ped, boneTag, Vector3{0.0f, 0.0f, 0.0f});
    const float dx = p.x - refPos.x, dy = p.y - refPos.y, dz = p.z - refPos.z;
    if ((p.x == 0.0f && p.y == 0.0f && p.z == 0.0f) || (dx * dx + dy * dy + dz * dz) > 225.0f) return false;
    outPos = p;
    return true;
}

void resetStandaloneOverrides() {
    if (g_lastStandalonePed.valid() && ENTITY::DOES_ENTITY_EXIST(g_lastStandalonePed)) {
        if (g_standaloneAlphaApplied) ENTITY::RESET_ENTITY_ALPHA(g_lastStandalonePed);
        if (g_standaloneEmissiveApplied && hasEmissiveNative()) {
            PED::SET_PED_EMISSIVE_SCALE(g_lastStandalonePed, 1.0f);
        }
    }
    g_standaloneAlphaApplied = false;
    g_standaloneEmissiveApplied = false;
    g_lastStandalonePed = Ped{};
}

void tickStandalonePlayerMaterials() {
    if (!g_matApi || !g_matApi->findMaterialProfile) return;
    // Yield completely whenever VicePeds.asi owns multi-ped rendering so regions are never double-submitted.
    if (g_matApi->getRendererOwner) {
        const uint32_t owner = g_matApi->getRendererOwner();
        if (owner == VICEMATERIALS_OWNER_VICEPEDS_ASI) {
            if (g_standaloneAlphaApplied || g_standaloneEmissiveApplied) resetStandaloneOverrides();
            return;
        }
        if (owner == VICEMATERIALS_OWNER_NONE && g_matApi->setRendererOwner) {
            g_matApi->setRendererOwner(VICEMATERIALS_OWNER_VICEMATERIALS_ASI);
        }
    }

    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        if (g_standaloneAlphaApplied || g_standaloneEmissiveApplied) resetStandaloneOverrides();
        return;
    }
    const uint64_t modelKey = vh::invoke<uint64_t>(kNativeGetEntityModel, me);
    ViceMaterialProfileC mp{};
    mp.size = sizeof(mp);
    if (!g_matApi->findMaterialProfile(modelKey, &mp)) {
        if (g_standaloneAlphaApplied || g_standaloneEmissiveApplied) resetStandaloneOverrides();
        return;
    }
    g_lastStandalonePed = me;

    // 1. Native emissive scale from .character material config
    if (hasEmissiveNative()) {
        if (mp.hasEmissive && mp.emissiveScale > 0.05f) {
            PED::SET_PED_EMISSIVE_SCALE(me, std::min(5.0f, mp.emissiveScale));
            g_standaloneEmissiveApplied = true;
        } else if (g_standaloneEmissiveApplied) {
            PED::SET_PED_EMISSIVE_SCALE(me, 1.0f);
            g_standaloneEmissiveApplied = false;
        }
    }

    // 2. Native whole-body entity alpha only when entire character is translucent
    if (mp.wholeBodyOpacity < 0.98f) {
        const int alpha = std::clamp(static_cast<int>(std::lround(mp.wholeBodyOpacity * 255.0f)), 25, 255);
        ENTITY::SET_ENTITY_ALPHA(me, alpha, FALSE);
        g_standaloneAlphaApplied = true;
    } else if (g_standaloneAlphaApplied) {
        ENTITY::RESET_ENTITY_ALPHA(me);
        g_standaloneAlphaApplied = false;
    }

    // 3. Submit projected player region to ViceCel.asi if available and not in First Person
    if (!g_celApi || !g_celApi->beginPedFrame || !g_celApi->submitPedRegion || !g_celApi->endPedFrame) return;
    if (g_celApi->getPreset && g_celApi->getPreset() == VICECEL_PRESET_OFF) return;
    const bool inFp = CAM::IS_FIRST_PERSON_CAMERA_ACTIVE(FALSE, FALSE, FALSE) != FALSE;
    g_celApi->beginPedFrame();
    const bool needsPass = mp.hasCel || mp.hasSss || mp.hasEmissive || mp.alphaMode != 0 ||
                           mp.clearcoat > 0.04f || mp.pbrSpecular > 0.50f;
    if (!inFp && needsPass) {
        const Vector3 pos = ENTITY::GET_ENTITY_COORDS(me, TRUE);
        const Vector3 camPos = CAM::GET_FINAL_RENDERED_CAM_COORD();
        const float dx = pos.x - camPos.x, dy = pos.y - camPos.y, dz = pos.z - camPos.z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        float fov = CAM::GET_GAMEPLAY_CAM_FOV();
        if (!std::isfinite(fov) || fov < 20.0f || fov > 120.0f) fov = 50.0f;

        float charH = 1.80f;
        ViceCharacterMeta meta{};
        meta.size = sizeof(meta);
        if (g_matApi->findCharacterByKey && g_matApi->findCharacterByKey(modelKey, &meta) && meta.height > 0.25f) {
            charH = meta.height;
        }

        Vector3 headPos{pos.x, pos.y, pos.z + charH * 0.48f};
        Vector3 torsoPos{pos.x, pos.y, pos.z};
        Vector3 feetPos{pos.x, pos.y, pos.z - charH * 0.50f};
        Vector3 tmp{};
        if (tryBoneWorldPos(me, kTagHead, pos, tmp)) headPos = {tmp.x, tmp.y, tmp.z + charH * 0.08f};
        if (tryBoneWorldPos(me, kTagPelvis, pos, tmp)) torsoPos = tmp;
        Vector3 fL{}, fR{};
        const bool okL = tryBoneWorldPos(me, kTagFootL, pos, fL);
        const bool okR = tryBoneWorldPos(me, kTagFootR, pos, fR);
        if (okL && okR) feetPos = {(fL.x + fR.x) * 0.5f, (fL.y + fR.y) * 0.5f, std::min(fL.z, fR.z) - 0.06f};
        else if (okL) feetPos = {fL.x, fL.y, fL.z - 0.06f};
        else if (okR) feetPos = {fR.x, fR.y, fR.z - 0.06f};

        float hu = 0, hv = 0, tu = 0, tv = 0, fu = 0, fv = 0;
        const bool hasH = projectWorldToScreen(headPos, hu, hv);
        const bool hasT = projectWorldToScreen(torsoPos, tu, tv);
        const bool hasF = projectWorldToScreen(feetPos, fu, fv);
        if (hasH || hasT || hasF) {
            vicecel::MaterialProfile prof{};
            prof.modelKey = modelKey;
            prof.key = mp.key;
            prof.shadingModel = mp.shadingModel;
            prof.pbrSpecular = mp.pbrSpecular;
            prof.aoStrength = mp.aoStrength;
            prof.clearcoat = mp.clearcoat;
            prof.alphaMode = mp.alphaMode;
            prof.minOpacity = mp.minOpacity;
            prof.wholeBodyOpacity = mp.wholeBodyOpacity;
            prof.alphaCutoff = mp.alphaCutoff;
            prof.hasSss = mp.hasSss != 0;
            prof.sssStrength = mp.sssStrength;
            prof.sssRadius = mp.sssRadius;
            std::memcpy(prof.sssTint, mp.sssTint, sizeof(prof.sssTint));
            prof.hasEmissive = mp.hasEmissive != 0;
            prof.emissiveScale = mp.emissiveScale;
            std::memcpy(prof.emissiveColor, mp.emissiveColor, sizeof(prof.emissiveColor));
            prof.hasCel = mp.hasCel != 0;
            prof.celBands = mp.celBands;
            prof.celSmoothness = mp.celSmoothness;
            prof.celRimStrength = mp.celRimStrength;
            prof.outlineStrength = mp.outlineStrength;
            std::memcpy(prof.celShadowTint, mp.celShadowTint, sizeof(prof.celShadowTint));
            std::memcpy(prof.celRimColor, mp.celRimColor, sizeof(prof.celRimColor));
            std::memcpy(prof.celOutlineColor, mp.celOutlineColor, sizeof(prof.celOutlineColor));

            ViceCelPedRegion reg{};
            if (vicecel::buildPartialPedRegion(prof, hasH, hu, hv, hasT, tu, tv, hasF, fu, fv, dist, charH, fov, reg)) {
                g_celApi->submitPedRegion(&reg);
            }
        }
    }
    g_celApi->endPedFrame();
}

void onUnload() {
    resetStandaloneOverrides();
    if (g_matApi && g_matApi->getRendererOwner && g_matApi->setRendererOwner &&
        g_matApi->getRendererOwner() == VICEMATERIALS_OWNER_VICEMATERIALS_ASI) {
        g_matApi->setRendererOwner(VICEMATERIALS_OWNER_NONE);
    }
    g_celApi = nullptr;
}

void scriptMain() {
    if (!g_initialized.exchange(true, std::memory_order_acq_rel)) {
        bindMaterialsDll(true);
    }
    tryBindViceCel();

    ULONGLONG lastHotCheck = GetTickCount64();
    ULONGLONG lastCelBind = GetTickCount64();

    for (;;) {
        const ULONGLONG now = GetTickCount64();
        if (!g_matApi && now - lastHotCheck >= 2000ull) {
            lastHotCheck = now;
            bindMaterialsDll(false);
        } else if (g_matApi && now - lastHotCheck >= 2000ull) {
            lastHotCheck = now;
            if (g_matApi->checkHotReload && g_matApi->checkHotReload()) {
                logLine("ViceMaterials.asi: hot-reloaded updated .character / material configurations");
                if (g_celApi && g_celApi->apiVersion >= 2u && g_celApi->reloadMaterials) {
                    g_celApi->reloadMaterials();
                }
            }
        }
        if (!g_celApi && now - lastCelBind >= 1500ull) {
            lastCelBind = now;
            tryBindViceCel();
        }
        tickStandalonePlayerMaterials();
        scriptWait(0);
    }
}

}  // namespace

extern "C" __declspec(dllexport) void ViceHookOnLoad() {
    if (!g_initialized.exchange(true, std::memory_order_acq_rel)) {
        bindMaterialsDll(true);
    }
}

extern "C" __declspec(dllexport) const ViceMaterialsApi* ViceMaterials_GetApi() {
    if (!g_matApi) bindMaterialsDll(false);
    return g_matApi;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID exiting) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        wchar_t path[MAX_PATH]{};
        const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            const std::wstring full(path, n);
            const size_t slash = full.find_last_of(L"\\/");
            g_modsDir = (slash != std::wstring::npos) ? full.substr(0, slash) : L".";
        }
        scriptRegister(module, scriptMain);
        if (const HMODULE hook = GetModuleHandleW(L"ViceHook.dll")) {
            if (const auto reg = reinterpret_cast<UnloadRegFn>(GetProcAddress(hook, "unloadHandlerRegister"))) {
                reg(module, onUnload);
            }
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (!exiting) onUnload();
        scriptUnregister(module);
        g_celApi = nullptr;
        g_matApi = nullptr;
        if (!exiting && g_ownedDll) {
            FreeLibrary(g_ownedDll);
            g_ownedDll = nullptr;
        }
    }
    return TRUE;
}
