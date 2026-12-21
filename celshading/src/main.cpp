// ViceCel.asi — Standalone Core Cel Shading (Toon / Anime), Skin Subsurface Scattering (SSS),
// Emissive Bloom, and Alpha-Edge Core Mod for GTA VI (Xbox Series S|X 1.0.2.1 via VODKA + ViceHook D3D12).
// Required by VicePeds.asi before game launch; exports ViceCel_GetApi() C-ABI.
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

namespace {

constexpr const char* kModVersion = "1.0.0";

using PresentRegFn = int (*)(VhPresentFn, void*);
using PresentUnregFn = BOOL (*)(int);
using UnloadRegFn = void (*)(HMODULE, void (*)());

std::wstring g_iniPath;
std::wstring g_shaderDir;
vicecel::D3D12Pass* g_pass = nullptr;
std::atomic<int> g_presentId{0};
std::atomic<bool> g_cycleRequested{false};

void saveIni(const ViceCelConfig& cfg) {
    if (g_iniPath.empty()) return;
    std::ofstream f(g_iniPath, std::ios::binary);
    if (!f) return;
    const std::string text = vicecel::serializeIni(cfg);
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
    g_pass->setConfig(vicecel::parseIni(ss.str()));
}

void onPresentCallback(const VhPresent* info, void*) {
    if (g_pass) g_pass->onPresent(info);
}

void registerPresentHook() {
    if (g_presentId.load(std::memory_order_acquire) > 0) return;
    const HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    if (!vh) return;
    const auto reg = reinterpret_cast<PresentRegFn>(GetProcAddress(vh, "presentRegister"));
    if (!reg) {
        logLine("ViceCel: ViceHook.dll lacks presentRegister (update ViceHook >= 0.14.0 for D3D12 cel shading)");
        return;
    }
    const int id = reg(&onPresentCallback, nullptr);
    g_presentId.store(id, std::memory_order_release);
    if (id > 0) logLine("ViceCel: registered D3D12 frame pass with ViceHook (Core API v1 ready)");
    else logLine("ViceCel: presentRegister returned 0 (swapchain hook unavailable)");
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

// Optional standalone hotkey: F4 cycles Cel Shading presets (Off -> Custom Peds -> Anime Soft -> Anime Crisp -> Manga Ink -> Full World).
void onKey(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL, BOOL isUp) {
    if (key == VK_F4 && !isUp) g_cycleRequested.store(true, std::memory_order_release);
}

void scriptMain() {
    registerPresentHook();
    for (;;) {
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

// ---- Public C-ABI implementation exported to VicePeds.asi ----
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
    if (g_pass && region && region->size >= sizeof(ViceCelPedRegion)) g_pass->submitPedRegion(*region);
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
            const std::wstring modsDir = slash != std::wstring::npos ? full.substr(0, slash) : L".";
            g_iniPath = modsDir + L"\\ViceCel.ini";
            g_shaderDir = modsDir + L"\\ViceCel";
        }
        g_pass = new vicecel::D3D12Pass();
        g_pass->setShaderDir(g_shaderDir);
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
    }
    return TRUE;
}
