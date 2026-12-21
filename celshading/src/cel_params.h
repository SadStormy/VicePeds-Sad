// Portable C++17 configuration, preset library, materials.json parser, ped-region projection helper,
// and 16-byte-aligned HLSL constant buffer packer for ViceCel Core mod.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "../include/vicecel_api.h"

namespace vicecel {

struct MaterialProfile {
    std::string key;
    uint64_t modelKey = 0;
    // Alpha
    int alphaMode = 0;         // 0=OPAQUE, 1=MASK, 2=BLEND
    float minOpacity = 1.0f;
    float alphaCutoff = 0.5f;
    // Subsurface Scattering (Skin)
    bool hasSss = false;
    float sssStrength = 0.0f;
    float sssRadius = 0.5f;
    float sssTint[3] = {1.0f, 0.36f, 0.22f};
    // Emissive
    bool hasEmissive = false;
    float emissiveScale = 0.0f;
    float emissiveColor[3] = {1.0f, 1.0f, 1.0f};
    // Cel Shading (Toon / Anime)
    bool hasCel = false;
    float celBands = 3.0f;
    float celSmoothness = 0.08f;
    float celRimStrength = 0.45f;
    float outlineStrength = 0.45f;
    float celShadowTint[3] = {0.80f, 0.76f, 0.92f};
};

// Exact 16-byte aligned layout matching cel_core.hlsl cbuffer ViceCelConstants.
struct alignas(16) PedRegionGPU {
    float rect[4];           // uMin, vMin, uMax, vMax
    float celParams[4];      // celEnabled, celBands, celSmoothness, celRimStrength
    float shadowOutline[4];  // shadowTint.rgb, outlineStrength
    float sssParams[4];      // sssTint.rgb, sssStrength
    float emissiveParams[4]; // emissiveTint.rgb, emissiveBoost
    float extraParams[4];    // depthMeters, sssRadius, alphaMode, alphaEdgeSmooth
};

struct alignas(16) ConstantsGPU {
    float screenSize[4];     // w, h, 1/w, 1/h
    float globalFlags[4];    // enabled, globalWorldCel, regionCount, isLinearTarget
    float celParams[4];      // bands, smoothness, rimStrength, outlineStrength
    float celShadowTint[4];  // shadowTint.rgb, outlineThreshold
    float celRimColor[4];    // rimColor.rgb, sssStrength
    float outlineColor[4];   // outlineColor.rgb, sssRadius
    float sssTint[4];        // sssTint.rgb, emissiveBoost
    float extra[4];          // emissiveThreshold, alphaEdgeSmooth, 0, 0
    PedRegionGPU regions[VICECEL_MAX_PED_REGIONS];
};

static_assert(sizeof(PedRegionGPU) == 96, "PedRegionGPU must stay 16-byte aligned (6 float4)");
static_assert(sizeof(ConstantsGPU) % 16 == 0, "ConstantsGPU must stay 16-byte aligned for D3D12 CBV");

ViceCelConfig defaultConfig(ViceCelPreset preset = VICECEL_PRESET_CUSTOM_PEDS);
const char* presetName(int preset);
void sanitizeConfig(ViceCelConfig& cfg);

// Serializes/parses ViceCel.ini text (portable, testable on Linux & Windows).
std::string serializeIni(const ViceCelConfig& cfg);
ViceCelConfig parseIni(const std::string& text);

// Parses VicePeds.materials.json / loader/materials.json (supports Alpha, Skin SSS, Emissive, and Cel Shading).
std::vector<MaterialProfile> parseMaterialsJson(const std::string& json);

// Builds a clamped screen-space ViceCelPedRegion from projected head & feet screen coords [0..1].
bool buildPedRegion(
    const MaterialProfile& profile,
    float headU, float headV,
    float feetU, float feetV,
    float depthMeters,
    ViceCelPedRegion& outRegion);

// Packs current config + active frame regions into the HLSL constant buffer.
ConstantsGPU packConstants(
    const ViceCelConfig& cfg,
    const std::vector<ViceCelPedRegion>& regions,
    int width,
    int height,
    bool isLinearTarget);

// Evaluates whether a VicePeds dependency check passes (used by both runtime gate and unit tests).
bool verifyCoreApi(const ViceCelApi* api, std::string* reason = nullptr);

}  // namespace vicecel
