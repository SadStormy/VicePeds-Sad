// D3D12 frame-pass renderer for ViceCel.asi, plugged into ViceHook's official presentRegister API.
// Includes GPU-fenced resize/reload teardown, valid non-zero D3D12 PSO initialization, HDR10/scRGB
// format support, Toon Ramp LUT GPU SRV upload, and bounded error recovery.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "../include/vicecel_api.h"
#include "cel_params.h"
#include "material_loader.h"

struct VhPresent;

namespace vicecel {

// Portable PSO state sanity record (also verified in unit tests to guard against D3D12 E_INVALIDARG).
struct PsoInitSpec {
    uint32_t srcBlend = 2u;         // D3D12_BLEND_ONE
    uint32_t destBlend = 1u;        // D3D12_BLEND_ZERO
    uint32_t blendOp = 1u;          // D3D12_BLEND_OP_ADD
    uint32_t srcBlendAlpha = 2u;    // D3D12_BLEND_ONE
    uint32_t destBlendAlpha = 1u;   // D3D12_BLEND_ZERO
    uint32_t blendOpAlpha = 1u;     // D3D12_BLEND_OP_ADD
    uint32_t logicOp = 4u;          // D3D12_LOGIC_OP_NOOP
    uint32_t depthFunc = 8u;        // D3D12_COMPARISON_FUNC_ALWAYS
    uint32_t stencilOp = 1u;        // D3D12_STENCIL_OP_KEEP
    uint32_t stencilFunc = 8u;      // D3D12_COMPARISON_FUNC_ALWAYS
    bool valid() const {
        return srcBlend >= 1u && destBlend >= 1u && blendOp >= 1u &&
               srcBlendAlpha >= 1u && destBlendAlpha >= 1u && blendOpAlpha >= 1u &&
               depthFunc >= 1u && stencilOp >= 1u && stencilFunc >= 1u;
    }
};

class D3D12Pass {
public:
    D3D12Pass();
    ~D3D12Pass();

    void setShaderDir(const std::wstring& dir);
    void setMaterialLoader(MaterialLoader* loader);
    void setConfig(const ViceCelConfig& cfg);
    ViceCelConfig config() const;

    // Signals the D3D12 thread to safely reload shader & Toon Ramp LUT on the next frame (fenced).
    void requestReload();

    void beginPedFrame();
    void submitPedRegion(const ViceCelPedRegion& region);
    void endPedFrame();

    // Invoked on ViceHook's D3D12 present thread inside presentRegister.
    void onPresent(const VhPresent* info);
    void shutdown();

    bool isShaderReady() const { return shaderReady_.load(std::memory_order_acquire); }
    bool isLutReady() const { return lutReady_.load(std::memory_order_acquire); }
    uint64_t framesRendered() const { return framesRendered_.load(std::memory_order_relaxed); }
    int activeRegions() const;
    std::string lastError() const;
    void fillDiagnostics(ViceCelDiagnostics& outDiag) const;

    static PsoInitSpec defaultPsoSpec() { return PsoInitSpec{}; }

private:
    struct Impl;
    Impl* impl_ = nullptr;

    mutable std::mutex mu_;
    std::wstring shaderDir_;
    MaterialLoader* loader_ = nullptr;
    ViceCelConfig cfg_{};
    std::vector<ViceCelPedRegion> stagingRegions_;
    std::vector<ViceCelPedRegion> activeRegions_;
    std::string lastError_;

    std::atomic<bool> shaderReady_{false};
    std::atomic<bool> lutReady_{false};
    std::atomic<bool> reloadRequested_{false};
    std::atomic<uint64_t> framesRendered_{0};

    bool ensureResources(const VhPresent* info);
    void uploadToonRampIfNeeded(const VhPresent* info);
    void waitGpuIdle();
    void releaseGpuResources();
    void recordError(const std::string& msg);
};

}  // namespace vicecel
