// DirectX 12 Materials & Shading Loader for VicePeds / ViceCel Core.
// Discovers, merges, validates, and hot-reloads character material profiles (materials.json,
// VicePeds.materials.json, mods/ViceCel/materials/*.json), character mask/emissive maps, and
// customizable 256x4 Toon Ramp LUT textures for direct D3D12 GPU SRV upload.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "cel_params.h"

namespace vicecel {

struct LoadedImageRGBA {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;  // tightly packed RGBA8
    std::string sourcePath;
    bool valid() const { return width > 0 && height > 0 && rgba.size() == static_cast<size_t>(width) * height * 4u; }
};

struct MaterialLoaderStats {
    int loadedProfiles = 0;
    int verifiedTextures = 0;
    uint64_t lutRevision = 0;
    uint64_t shaderRevision = 0;
    bool customLutLoaded = false;
};

class MaterialLoader {
public:
    using LogCallback = void (*)(const char*);

    MaterialLoader();

    // Configures mods root (e.g. %LOCALAPPDATA%\VODKA\mods) and shader folder (mods\ViceCel).
    void setDirectories(const std::wstring& modsDir, const std::wstring& shaderDir);
    void setLogCallback(LogCallback cb);

    // Reloads all material JSON files, verifies referenced PNG maps, and rebuilds/loads the Toon Ramp LUT.
    int reload();

    // Lightweight timestamp check for live hot-reloading of materials.json, toon_ramp.png, and cel_core.hlsl.
    // Returns true if any profile, LUT, or shader file changed on disk.
    bool checkHotReload();

    // Looks up a loaded material profile by 64-bit GTA VI model key (with Jason/Lucia story aliases).
    bool findProfile(uint64_t modelKey, MaterialProfile& outProfile) const;

    // Copies the current Toon Ramp LUT RGBA buffer (256x4 default or custom toon_ramp.png) and its revision.
    LoadedImageRGBA copyToonRamp(uint64_t* outRevision = nullptr) const;

    MaterialLoaderStats stats() const;

    // ---- Portable helpers (tested on both Linux and Windows) ----
    // Generates a calibrated 256x4 RGBA8 anime cel-shading ramp LUT:
    //   row 0 = 2-band (manga ink), row 1 = 3-band (crisp anime),
    //   row 2 = 4-band (soft anime), row 3 = 5-band (painterly toon).
    static LoadedImageRGBA generateDefaultToonRamp();

    // Merges multiple raw JSON sources in priority order (later sources override matching modelKey/key entries).
    static std::vector<MaterialProfile> mergeJsonSources(const std::vector<std::pair<std::string, std::string>>& taggedJsonSources);

private:
    mutable std::mutex mu_;
    std::wstring modsDir_;
    std::wstring shaderDir_;
    std::vector<MaterialProfile> profiles_;
    LoadedImageRGBA toonRamp_;
    uint64_t lutRevision_ = 0;
    uint64_t shaderRevision_ = 0;
    int verifiedTextures_ = 0;
    bool customLutLoaded_ = false;

    uint64_t lastMaterialsStamp_ = 0;
    uint64_t lastLutStamp_ = 0;
    uint64_t lastShaderStamp_ = 0;
    LogCallback logCb_ = nullptr;

    uint64_t computeWatchedMaterialsStamp() const;
    uint64_t computeFileStamp(const std::wstring& path) const;
};

}  // namespace vicecel
