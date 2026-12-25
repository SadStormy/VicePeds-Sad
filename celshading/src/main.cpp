// ViceCel.asi — Standalone Core Cel Shading (Toon / Anime), Skin Subsurface Scattering (SSS),
// Emissive Bloom, Alpha-Edge, and DirectX 12 Materials & Shading Loader for GTA VI (ViceHook D3D12).
// Required by VicePeds.asi before game launch; exports ViceCel_GetApi() C-ABI v2.
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "main.h"

#include "../include/vicecel_api.h"
#include "cel_params.h"
#include "d3d12_pass.h"
#include "material_loader.h"

#include <cstddef>

namespace {

constexpr const char* kModVersion = "2.1.0";

using PresentRegFn = int (*)(VhPresentFn, void*);
using PresentUnregFn = BOOL (*)(int);
using UnloadRegFn = void (*)(HMODULE, void (*)());

std::wstring g_modsDir;
std::wstring g_iniPath;
std::wstring g_shaderDir;
vicecel::HotkeyConfig g_hotkey{};
vicecel::MaterialLoader* g_loader = nullptr;
vicecel::D3D12Pass* g_pass = nullptr;
std::atomic<int> g_presentId{0};
std::atomic<bool> g_cycleRequested{false};

void saveIni(const ViceCelConfig& cfg) {
    if (g_iniPath.empty()) return;
    std::ofstream f(g_iniPath, std::ios::binary);
    if (!f) return;
    const std::string text = vicecel::serializeIni(cfg, &g_hotkey);
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
}

void loadIni() {
    if (!g_pass || g_iniPath.empty()) return;
    std::ifstream f(g_iniPath, std::ios::binary);
    if (!f) {
        const ViceCelConfig def = vicecel::defaultConfig(VICECEL_PRESET_CUSTOM_PEDS);
        g_pass->setConfig(def);
        saveIni(def);
        return;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    g_pass->setConfig(vicecel::parseIni(ss.str(), &g_hotkey));
}

void onPresentCallback(const VhPresent* info, void*) {
    if (g_pass) g_pass->onPresent(info);
}

void registerPresentHook(bool quietOnFail) {
    if (g_presentId.load(std::memory_order_acquire) > 0) return;
    const HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    if (!vh) return;
    const auto reg = reinterpret_cast<PresentRegFn>(GetProcAddress(vh, "presentRegister"));
    if (!reg) {
        if (!quietOnFail) {
            logLine("ViceCel: ViceHook.dll lacks presentRegister (update ViceHook >= 0.14.0 for D3D12 cel shading)");
        }
        return;
    }
    const int id = reg(&onPresentCallback, nullptr);
    g_presentId.store(id, std::memory_order_release);
    if (id > 0) {
        logLine("ViceCel: registered D3D12 Materials & Shading pass with ViceHook (Core API v2 ready)");
    } else if (!quietOnFail) {
        logLine("ViceCel: presentRegister not ready yet; will retry automatically");
    }
}

void unregisterPresentHook() {
    const int id = g_presentId.exchange(0, std::memory_order_acq_rel);
    if (id > 0) {
        if (const HMODULE vh = GetModuleHandleW(L"ViceHook.dll")) {
            if (const auto unreg = reinterpret_cast<PresentUnregFn>(GetProcAddress(vh, "presentUnregister"))) {
                unreg(id);
            }
        }
    }
    if (g_pass) g_pass->shutdown();
}

void onUnload() {
    unregisterPresentHook();
}

// Standalone hotkey (defaults to Ctrl+F11, configurable via ViceCel.ini hotkey_vk / hotkey_ctrl)
// so it never collides with ViceMenu's F4 key.
void onKey(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL, BOOL isUp) {
    if (isUp || g_hotkey.vk == 0 || key != g_hotkey.vk) return;
    if (g_hotkey.requireCtrl && (GetAsyncKeyState(VK_CONTROL) & 0x8000) == 0) return;
    g_cycleRequested.store(true, std::memory_order_release);
}

void scriptMain() {
    if (g_loader) g_loader->reload();
    registerPresentHook(false);
    ULONGLONG lastHookTry = GetTickCount64();
    ULONGLONG lastHotCheck = GetTickCount64();

    for (;;) {
        const ULONGLONG now = GetTickCount64();
        // Keep retrying presentRegister every 1.5 s until ViceHook hooks the D3D12 swapchain.
        if (g_presentId.load(std::memory_order_acquire) <= 0 && now - lastHookTry >= 1500ull) {
            lastHookTry = now;
            registerPresentHook(true);
        }
        // Hot-reload materials.json, toon_ramp.png, and cel_core.hlsl automatically when modified on disk.
        if (g_loader && now - lastHotCheck >= 2000ull) {
            lastHotCheck = now;
            if (g_loader->checkHotReload() && g_pass) {
                g_pass->requestReload();
            }
        }
        if (g_cycleRequested.exchange(false, std::memory_order_acq_rel) && g_pass) {
            const ViceCelConfig cur = g_pass->config();
            const int next = (cur.preset + 1) % 6;
            const ViceCelConfig updated = vicecel::defaultConfig(static_cast<ViceCelPreset>(next));
            g_pass->setConfig(updated);
            saveIni(updated);
            char msg[128];
            std::snprintf(msg, sizeof(msg), "ViceCel: %s", vicecel::presetName(next));
            showNotification(msg);
        }
        scriptWait(0);
    }
}

// ---- Public C-ABI v2 implementation exported to VicePeds.asi ----
int apiIsReady() {
    if (!g_pass) return 0;
    return g_presentId.load(std::memory_order_acquire) > 0 ? 1 : 0;
}

void apiSetEnabled(int enabled) {
    if (!g_pass) return;
    ViceCelConfig c = g_pass->config();
    c.enabled = enabled ? 1 : 0;
    g_pass->setConfig(c);
    saveIni(c);
}

int apiGetEnabled() {
    return g_pass ? g_pass->config().enabled : 0;
}

void apiSetPreset(int preset) {
    if (!g_pass) return;
    const ViceCelConfig c = vicecel::defaultConfig(static_cast<ViceCelPreset>(preset));
    g_pass->setConfig(c);
    saveIni(c);
}

int apiGetPreset() {
    return g_pass ? g_pass->config().preset : VICECEL_PRESET_OFF;
}

void apiSetConfig(const ViceCelConfig* cfg) {
    if (!g_pass || !cfg || cfg->size < sizeof(ViceCelConfig)) return;
    g_pass->setConfig(*cfg);
    saveIni(*cfg);
}

void apiGetConfig(ViceCelConfig* outCfg) {
    if (!g_pass || !outCfg || outCfg->size < sizeof(ViceCelConfig)) return;
    *outCfg = g_pass->config();
}

void apiBeginPedFrame() {
    if (g_pass) g_pass->beginPedFrame();
}

void apiSubmitPedRegion(const ViceCelPedRegion* region) {
    constexpr size_t kMinV20Size = offsetof(ViceCelPedRegion, rimColor);
    if (!g_pass || !region || region->size < kMinV20Size) return;
    ViceCelPedRegion copy{};
    const size_t copyBytes = region->size < sizeof(ViceCelPedRegion) ? static_cast<size_t>(region->size) : sizeof(ViceCelPedRegion);
    std::memcpy(&copy, region, copyBytes);
    copy.size = static_cast<uint32_t>(copyBytes);
    g_pass->submitPedRegion(copy);
}

void apiEndPedFrame() {
    if (g_pass) g_pass->endPedFrame();
}

void apiGetStatus(ViceCelStatus* outStatus) {
    if (!outStatus || outStatus->size < sizeof(ViceCelStatus)) return;
    std::memset(outStatus, 0, sizeof(ViceCelStatus));
    outStatus->size = sizeof(ViceCelStatus);
    outStatus->presentHooked = g_presentId.load(std::memory_order_acquire) > 0 ? 1 : 0;
    if (g_pass) {
        outStatus->shaderReady = g_pass->isShaderReady() ? 1 : 0;
        outStatus->framesRendered = g_pass->framesRendered();
        outStatus->activeRegions = g_pass->activeRegions();
        const std::string err = g_pass->lastError();
        std::snprintf(outStatus->lastError, sizeof(outStatus->lastError), "%s", err.c_str());
    }
}

int apiReloadMaterials() {
    int count = 0;
    if (g_loader) count = g_loader->reload();
    if (g_pass) g_pass->requestReload();
    return count;
}

int apiGetMaterialCount() {
    return g_loader ? g_loader->stats().loadedProfiles : 0;
}

void apiGetDiagnostics(ViceCelDiagnostics* outDiag) {
    if (!outDiag || outDiag->size < sizeof(ViceCelDiagnostics)) return;
    std::memset(outDiag, 0, sizeof(ViceCelDiagnostics));
    outDiag->size = sizeof(ViceCelDiagnostics);
    outDiag->presentHooked = g_presentId.load(std::memory_order_acquire) > 0 ? 1 : 0;
    if (g_pass) {
        g_pass->fillDiagnostics(*outDiag);
    }
}

const ViceCelApi g_api = {
    VICECEL_API_VERSION,
    kModVersion,
    &apiIsReady,
    &apiSetEnabled,
    &apiGetEnabled,
    &apiSetPreset,
    &apiGetPreset,
    &apiSetConfig,
    &apiGetConfig,
    &apiBeginPedFrame,
    &apiSubmitPedRegion,
    &apiEndPedFrame,
    &apiGetStatus,
    &apiReloadMaterials,
    &apiGetMaterialCount,
    &apiGetDiagnostics,
};

}  // namespace

extern "C" __declspec(dllexport) const ViceCelApi* ViceCel_GetApi() {
    return &g_api;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID exiting) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        wchar_t path[MAX_PATH]{};
        const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            const std::wstring full(path, n);
            const size_t slash = full.find_last_of(L"\\/");
            g_modsDir = slash != std::wstring::npos ? full.substr(0, slash) : L".";
            g_iniPath = g_modsDir + L"\\ViceCel.ini";
            g_shaderDir = g_modsDir + L"\\ViceCel";
        }
        g_loader = new vicecel::MaterialLoader();
        g_loader->setDirectories(g_modsDir, g_shaderDir);
        g_loader->setLogCallback([](const char* msg) { ::logLine(msg); });
        g_pass = new vicecel::D3D12Pass();
        g_pass->setShaderDir(g_shaderDir);
        g_pass->setMaterialLoader(g_loader);
        loadIni();
        scriptRegister(module, scriptMain);
        keyboardHandlerRegister(onKey);
        if (const HMODULE hook = GetModuleHandleW(L"ViceHook.dll")) {
            if (const auto reg = reinterpret_cast<UnloadRegFn>(GetProcAddress(hook, "unloadHandlerRegister"))) {
                reg(module, onUnload);
            }
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (!exiting) onUnload();
        keyboardHandlerUnregister(onKey);
        scriptUnregister(module);
        delete g_pass;
        g_pass = nullptr;
        delete g_loader;
        g_loader = nullptr;
    }
    return TRUE;
}
