// ViceMaterials.dll — Resident Vice Materials & Character Config Loader Library for GTA VI (VODKA + ViceHook).
// Parses Custom Characters\*.character headers & embedded matmask/emissive/atlasmeta blobs directly,
// merges story-slot VicePeds.*.json and ViceCel\materials\*.json overrides, and exports ViceMaterials_GetApi().
// DllMain performs ZERO file I/O, COM, or loader-lock work; all loading happens on demand outside DllMain.
#include <windows.h>

#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "../include/vicematerials_api.h"
#include "materials_registry.h"

#include <cstddef>

namespace {

constexpr const char* kModVersion = "1.1.0";

wchar_t g_defaultModsDirBuf[MAX_PATH]{};

vicematerials::MaterialsRegistry& registry() {
    static vicematerials::MaterialsRegistry instance;
    static std::once_flag initDirOnce;
    std::call_once(initDirOnce, []() {
        if (g_defaultModsDirBuf[0] != L'\0') {
            instance.setModsDir(g_defaultModsDirBuf);
        }
    });
    return instance;
}

void apiSetModsDir(const wchar_t* modsDir) {
    if (modsDir && *modsDir) {
        registry().setModsDir(modsDir);
    } else if (g_defaultModsDirBuf[0] != L'\0') {
        registry().setModsDir(g_defaultModsDirBuf);
    }
}

int apiReload() {
    return registry().reload();
}

int apiCheckHotReload() {
    return registry().checkHotReload() ? 1 : 0;
}

int apiGetCharacterCount() {
    return registry().characterCount();
}

int apiGetCharacterMeta(int index, ViceCharacterMeta* outMeta) {
    if (!outMeta || outMeta->size < sizeof(ViceCharacterMeta)) return 0;
    return registry().getCharacterMeta(index, *outMeta) ? 1 : 0;
}

int apiFindCharacterByKey(uint64_t modelKey, ViceCharacterMeta* outMeta) {
    if (!outMeta || outMeta->size < sizeof(ViceCharacterMeta)) return 0;
    return registry().findCharacterByKey(modelKey, *outMeta) ? 1 : 0;
}

int apiFindMaterialProfile(uint64_t modelKey, ViceMaterialProfileC* outProfile) {
    constexpr size_t kMinV1Size = offsetof(ViceMaterialProfileC, shadingModel);
    if (!outProfile || outProfile->size < kMinV1Size) return 0;
    ViceMaterialProfileC tmp{};
    if (!registry().findMaterialProfile(modelKey, tmp)) return 0;
    const uint32_t copyBytes = static_cast<uint32_t>(
        outProfile->size < sizeof(ViceMaterialProfileC) ? outProfile->size : sizeof(ViceMaterialProfileC));
    std::memcpy(outProfile, &tmp, copyBytes);
    outProfile->size = copyBytes;
    return 1;
}

int apiGetCharacterRigInfo(uint64_t modelKey, ViceCharacterRigC* outRig) {
    constexpr size_t kMinV1Size = offsetof(ViceCharacterRigC, physicsSchemaVersion);
    if (!outRig || outRig->size < kMinV1Size) return 0;
    ViceCharacterRigC tmp{};
    if (!registry().getCharacterRigInfo(modelKey, tmp)) return 0;
    const uint32_t copyBytes = static_cast<uint32_t>(
        outRig->size < sizeof(ViceCharacterRigC) ? outRig->size : sizeof(ViceCharacterRigC));
    std::memcpy(outRig, &tmp, copyBytes);
    outRig->size = copyBytes;
    return 1;
}

uint32_t apiGetCharacterConfigJson(uint64_t modelKey, int section, char* outUtf8, uint32_t cap) {
    if (section < VICE_CONFIG_MATERIALS || section > VICE_CONFIG_FULL_HEADER) return 0;
    const std::string json = registry().getConfigJson(modelKey, static_cast<ViceConfigSection>(section));
    if (json.empty()) return 0;
    if (outUtf8 && cap > 0) {
        const uint32_t copyLen = static_cast<uint32_t>(
            json.size() < static_cast<size_t>(cap - 1u) ? json.size() : static_cast<size_t>(cap - 1u));
        if (copyLen > 0) std::memcpy(outUtf8, json.data(), copyLen);
        outUtf8[copyLen] = '\0';
    }
    return static_cast<uint32_t>(json.size());
}

int apiLoadCharacterTextureRGBA(
    uint64_t modelKey,
    int texKind,
    uint32_t* outW,
    uint32_t* outH,
    uint8_t* outRgba,
    uint32_t capBytes) {
    if (texKind != VICE_TEX_MATMASK && texKind != VICE_TEX_EMISSIVE) return 0;
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> pixels;
    const bool ok = registry().loadTextureRGBA(
        modelKey, static_cast<ViceTextureKind>(texKind), w, h, outRgba ? &pixels : nullptr);
    if (!ok) return 0;
    if (outW) *outW = w;
    if (outH) *outH = h;
    if (outRgba) {
        if (pixels.empty() || pixels.size() > static_cast<size_t>(capBytes)) return 0;
        std::memcpy(outRgba, pixels.data(), pixels.size());
    }
    return 1;
}

void apiSetRendererOwner(uint32_t owner) {
    registry().setRendererOwner(owner);
}

uint32_t apiGetRendererOwner() {
    return registry().rendererOwner();
}

void apiGetDiagnostics(ViceMaterialsDiagnostics* outDiag) {
    if (!outDiag || outDiag->size < sizeof(ViceMaterialsDiagnostics)) return;
    *outDiag = registry().diagnostics();
}

const ViceMaterialsApi g_api = {
    VICEMATERIALS_API_VERSION,
    kModVersion,
    &apiSetModsDir,
    &apiReload,
    &apiCheckHotReload,
    &apiGetCharacterCount,
    &apiGetCharacterMeta,
    &apiFindCharacterByKey,
    &apiFindMaterialProfile,
    &apiGetCharacterRigInfo,
    &apiGetCharacterConfigJson,
    &apiLoadCharacterTextureRGBA,
    &apiSetRendererOwner,
    &apiGetRendererOwner,
    &apiGetDiagnostics,
};

}  // namespace

extern "C" __declspec(dllexport) const ViceMaterialsApi* ViceMaterials_GetApi() {
    return &g_api;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        wchar_t path[MAX_PATH]{};
        const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            DWORD slash = n;
            while (slash > 0 && path[slash - 1] != L'\\' && path[slash - 1] != L'/') --slash;
            if (slash > 1) {
                std::memcpy(g_defaultModsDirBuf, path, static_cast<size_t>(slash - 1) * sizeof(wchar_t));
                g_defaultModsDirBuf[slash - 1] = L'\0';
            } else {
                g_defaultModsDirBuf[0] = L'.';
                g_defaultModsDirBuf[1] = L'\0';
            }
        }
    }
    return TRUE;
}
