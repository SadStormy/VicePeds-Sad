// D3D12 frame-pass renderer for ViceCel.asi, plugged into ViceHook's official presentRegister API.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "../include/vicecel_api.h"
#include "cel_params.h"

struct VhPresent;

namespace vicecel {

class D3D12Pass {
public:
    D3D12Pass();
    ~D3D12Pass();

    void setShaderDir(const std::wstring& dir);
    void setConfig(const ViceCelConfig& cfg);
    ViceCelConfig config() const;

    void beginPedFrame();
    void submitPedRegion(const ViceCelPedRegion& region);
    void endPedFrame();

    // Invoked on ViceHook's D3D12 present thread inside presentRegister.
    void onPresent(const VhPresent* info);
    void shutdown();

    bool isShaderReady() const { return shaderReady_.load(std::memory_order_acquire); }
    uint64_t framesRendered() const { return framesRendered_.load(std::memory_order_relaxed); }
    int activeRegions() const;
    std::string lastError() const;

private:
    struct Impl;
    Impl* impl_ = nullptr;

    mutable std::mutex mu_;
    std::wstring shaderDir_;
    ViceCelConfig cfg_{};
    std::vector<ViceCelPedRegion> stagingRegions_;
    std::vector<ViceCelPedRegion> activeRegions_;
    std::string lastError_;

    std::atomic<bool> shaderReady_{false};
    std::atomic<uint64_t> framesRendered_{0};

    bool ensureResources(const VhPresent* info);
    void releaseGpuResources();
    void recordError(const std::string& msg);
};

}  // namespace vicecel
