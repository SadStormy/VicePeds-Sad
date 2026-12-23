#include "char_config.h"

#include <windows.h>

#include <cstdio>
#include <cstring>

#include "main.h"

#include "../../materials/src/materials_registry.h"

namespace char_config {

namespace {

std::wstring g_modsDir;
const ViceMaterialsApi* g_api = nullptr;
HMODULE g_ownedDll = nullptr;
vicematerials::MaterialsRegistry g_fallback;

void logFromRegistry(const char* msg) {
    if (msg) ::logLine(msg);
}

bool tryBindExternal(bool allowLoadLibrary, bool logResult) {
    if (g_api) return true;
    HMODULE mod = GetModuleHandleW(L"ViceMaterials.dll");
    if (!mod) mod = GetModuleHandleW(L"ViceMaterials.asi");
    if (!mod && allowLoadLibrary && !g_modsDir.empty()) {
        const std::wstring dllPath = g_modsDir + L"\\ViceMaterials.dll";
        if (GetFileAttributesW(dllPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
            mod = LoadLibraryExW(dllPath.c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
            if (mod) g_ownedDll = mod;
        }
    }
    if (!mod) return false;

    const auto getter = reinterpret_cast<ViceMaterialsGetApiFn>(GetProcAddress(mod, "ViceMaterials_GetApi"));
    const ViceMaterialsApi* api = getter ? getter() : nullptr;
    if (!api || api->apiVersion < VICEMATERIALS_API_VERSION || !api->reload || !api->getCharacterConfigJson) {
        return false;
    }

    g_api = api;
    if (!g_modsDir.empty() && g_api->setModsDir) g_api->setModsDir(g_modsDir.c_str());
    if (g_api->setRendererOwner) g_api->setRendererOwner(VICEMATERIALS_OWNER_VICEPEDS_ASI);
    g_api->reload();

    if (logResult) {
        ViceMaterialsDiagnostics d{};
        d.size = sizeof(d);
        if (g_api->getDiagnostics) g_api->getDiagnostics(&d);
        char buf[256];
        std::snprintf(
            buf, sizeof(buf),
            "VicePeds: connected to ViceMaterials.dll v%s (%d .character, %d mat, %d phys, %d rig, %d facial, %d fp, %d ik)",
            g_api->modVersion ? g_api->modVersion : "?",
            d.characterFilesScanned, d.materialProfilesLoaded, d.physicsProfilesLoaded,
            d.rigProfilesLoaded, d.facialProfilesLoaded, d.fpProfilesLoaded, d.ikProfilesLoaded);
        ::logLine(buf);
    }
    return true;
}

}  // namespace

bool init(const std::wstring& modsDir) {
    g_modsDir = modsDir;
    g_api = nullptr;
    g_fallback.setLogCallback(&logFromRegistry);
    g_fallback.setModsDir(modsDir);

    if (tryBindExternal(true, true)) {
        return true;
    }
    // Seamless fallback: read Custom Characters\*.character & JSON overlays directly in-process.
    g_fallback.reload();
    const ViceMaterialsDiagnostics d = g_fallback.diagnostics();
    char buf[256];
    std::snprintf(
        buf, sizeof(buf),
        "VicePeds: ViceMaterials.dll not present; direct .character reader loaded %d .character (%d mat, %d phys, %d facial)",
        d.characterFilesScanned, d.materialProfilesLoaded, d.physicsProfilesLoaded, d.facialProfilesLoaded);
    ::logLine(buf);
    return false;
}

int reload() {
    if (!g_api) tryBindExternal(false, false);
    if (g_api && g_api->reload) {
        if (g_api->setRendererOwner) g_api->setRendererOwner(VICEMATERIALS_OWNER_VICEPEDS_ASI);
        return g_api->reload();
    }
    return g_fallback.reload();
}

bool checkHotReload() {
    if (g_api && g_api->checkHotReload) {
        return g_api->checkHotReload() != 0;
    }
    return g_fallback.checkHotReload();
}

void onUnload() {
    if (g_api && g_api->getRendererOwner && g_api->setRendererOwner &&
        g_api->getRendererOwner() == VICEMATERIALS_OWNER_VICEPEDS_ASI) {
        g_api->setRendererOwner(VICEMATERIALS_OWNER_NONE);
    }
    g_api = nullptr;
    if (g_ownedDll) {
        FreeLibrary(g_ownedDll);
        g_ownedDll = nullptr;
    }
    g_fallback.clear();
}

bool dllConnected() { return g_api != nullptr; }

const char* modVersion() {
    return (g_api && g_api->modVersion) ? g_api->modVersion : "built-in";
}

ViceMaterialsDiagnostics diagnostics() {
    ViceMaterialsDiagnostics d{};
    d.size = sizeof(d);
    if (g_api && g_api->getDiagnostics) {
        g_api->getDiagnostics(&d);
        return d;
    }
    return g_fallback.diagnostics();
}

std::string statusSummary() {
    const ViceMaterialsDiagnostics d = diagnostics();
    char buf[224];
    std::snprintf(
        buf, sizeof(buf),
        "%s · %d .character · %d mat · %d map(s)",
        g_api ? "ViceMaterials.dll" : "Built-in .character",
        d.characterFilesScanned,
        d.materialProfilesLoaded,
        d.embeddedTexturesAvailable);
    return std::string(buf);
}

std::string mergedSectionJson(ViceConfigSection section) {
    if (g_api && g_api->getCharacterConfigJson) {
        const uint32_t need = g_api->getCharacterConfigJson(0, static_cast<int>(section), nullptr, 0);
        if (need == 0) return {};
        std::string buf(static_cast<size_t>(need) + 1u, '\0');
        g_api->getCharacterConfigJson(0, static_cast<int>(section), buf.data(), need + 1u);
        buf.resize(need);
        return buf;
    }
    return g_fallback.getConfigJson(0, section);
}

bool findMaterialProfile(uint64_t modelKey, ViceMaterialProfileC& outProfile) {
    outProfile.size = sizeof(ViceMaterialProfileC);
    if (g_api && g_api->findMaterialProfile) {
        return g_api->findMaterialProfile(modelKey, &outProfile) != 0;
    }
    return g_fallback.findMaterialProfile(modelKey, outProfile);
}

bool getRigInfo(uint64_t modelKey, ViceCharacterRigC& outRig) {
    outRig.size = sizeof(ViceCharacterRigC);
    if (g_api && g_api->getCharacterRigInfo) {
        return g_api->getCharacterRigInfo(modelKey, &outRig) != 0;
    }
    return g_fallback.getCharacterRigInfo(modelKey, outRig);
}

std::vector<std::pair<uint64_t, float>> characterHeights() {
    std::vector<std::pair<uint64_t, float>> out;
    if (g_api && g_api->getCharacterCount && g_api->getCharacterMeta) {
        const int n = g_api->getCharacterCount();
        for (int i = 0; i < n; ++i) {
            ViceCharacterMeta m{};
            m.size = sizeof(m);
            if (g_api->getCharacterMeta(i, &m) && m.modelKey != 0 && m.height > 0.1f) {
                out.emplace_back(m.modelKey, m.height);
            }
        }
        return out;
    }
    const int n = g_fallback.characterCount();
    for (int i = 0; i < n; ++i) {
        ViceCharacterMeta m{};
        m.size = sizeof(m);
        if (g_fallback.getCharacterMeta(i, m) && m.modelKey != 0 && m.height > 0.1f) {
            out.emplace_back(m.modelKey, m.height);
        }
    }
    return out;
}

}  // namespace char_config
