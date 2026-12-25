// Portable C++17 configuration, preset library, materials.json parser, ped-region projection helper,
// HDR10/scRGB color-space classifier, and 16-byte-aligned HLSL constant buffer packer for ViceCel Core mod.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "../include/vicecel_api.h"

namespace vicecel {

// Matches cel_core.hlsl gGlobalFlags.w transfer-function selector.
enum class ColorSpaceMode : int {
    Srgb = 0,     // Standard 8-bit UNORM sRGB-encoded backbuffer (R8G8B8A8_UNORM / B8G8R8A8_UNORM)
    Linear = 1,   // Hardware-sRGB RTV (R8G8B8A8_UNORM_SRGB / B8G8R8A8_UNORM_SRGB)
    Hdr10Pq = 2,  // HDR10 ST.2084 PQ (DXGI_FORMAT_R10G10B10A2_UNORM)
    ScRgb = 3,    // Linear extended-range float (DXGI_FORMAT_R16G16B16A16_FLOAT)
};

// Standalone ViceCel hotkey settings (defaults to Ctrl+F11 so it never collides with ViceMenu's F4).
struct HotkeyConfig {
    uint32_t vk = 0x7Au;      // VK_F11
    bool requireCtrl = true;
};

struct MaterialProfile {
    std::string key;
    uint64_t modelKey = 0;
    // Alpha
    int alphaMode = 0;             // 0=OPAQUE, 1=MASK, 2=BLEND
    float minOpacity = 1.0f;       // Lowest sub-material opacity (e.g. cornea/glass)
    float wholeBodyOpacity = 1.0f; // Whole-character opacity (only < 0.98 if entire body is translucent)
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
    // PBR + Hybrid Shading
    int shadingModel = 0;  // 0=pbr, 1=cel, 2=hybrid
    float pbrSpecular = 0.20f;
    float aoStrength = 1.0f;
    float clearcoat = 0.0f;
    // Cel Shading (Toon / Anime)
    bool hasCel = false;
    float celBands = 3.0f;
    float celSmoothness = 0.08f;
    float celRimStrength = 0.45f;
    float outlineStrength = 0.45f;
    float celShadowTint[3] = {0.80f, 0.76f, 0.92f};
    float celRimColor[3] = {1.0f, 0.96f, 0.92f};
    float celOutlineColor[3] = {0.06f, 0.05f, 0.08f};
    // Optional disk texture assets loaded by MaterialLoader
    std::string maskPath;
    std::string emissivePath;
    std::string rampPath;
    std::string sourceTag;
};

// Exact 16-byte aligned layout matching cel_core.hlsl cbuffer ViceCelConstants.
struct alignas(16) PedRegionGPU {
    float rect[4];           // uMin, vMin, uMax, vMax
    float celParams[4];      // celMode (0=PBR,1=Cel,2=Hybrid), celBands, celSmoothness, celRimStrength
    float shadowOutline[4];  // shadowTint.rgb, outlineStrength
    float sssParams[4];      // sssTint.rgb, sssStrength
    float emissiveParams[4]; // emissiveTint.rgb, emissiveBoost
    float extraParams[4];    // depthMeters, sssRadius, alphaMode, alphaEdgeSmooth
    float rimAndSpec[4];     // rimColor.rgb, pbrSpecular
    float outlineAndCoat[4]; // outlineColor.rgb, clearcoat
};

struct alignas(16) ConstantsGPU {
    float screenSize[4];     // w, h, 1/w, 1/h
    float globalFlags[4];    // enabled, globalWorldCel, regionCount, colorSpaceMode (0=sRGB,1=Linear,2=PQ,3=scRGB)
    float celParams[4];      // bands, smoothness, rimStrength, outlineStrength
    float celShadowTint[4];  // shadowTint.rgb, outlineThreshold
    float celRimColor[4];    // rimColor.rgb, sssStrength
    float outlineColor[4];   // outlineColor.rgb, sssRadius
    float sssTint[4];        // sssTint.rgb, emissiveBoost
    float extra[4];          // emissiveThreshold, alphaEdgeSmooth, useToonRampLut, timeSec
    PedRegionGPU regions[VICECEL_MAX_PED_REGIONS];
};

static_assert(sizeof(PedRegionGPU) == 128, "PedRegionGPU must stay 16-byte aligned (8 float4)");
static_assert(sizeof(ConstantsGPU) % 16 == 0, "ConstantsGPU must stay 16-byte aligned for D3D12 CBV");

ViceCelConfig defaultConfig(ViceCelPreset preset = VICECEL_PRESET_CUSTOM_PEDS);
const char* presetName(int preset);
void sanitizeConfig(ViceCelConfig& cfg);

// Maps DXGI_FORMAT numeric values to ColorSpaceMode (portable across Linux/Windows tests).
ColorSpaceMode classifyDxgiColorSpace(uint32_t dxgiFormat);

// Serializes/parses ViceCel.ini text (portable, testable on Linux & Windows).
std::string serializeIni(const ViceCelConfig& cfg, const HotkeyConfig* hotkey = nullptr);
ViceCelConfig parseIni(const std::string& text, HotkeyConfig* outHotkey = nullptr);

// Parses VicePeds.materials.json / loader/materials.json / ViceCel/materials/*.json.
std::vector<MaterialProfile> parseMaterialsJson(const std::string& json);

// Builds a clamped screen-space ViceCelPedRegion from projected head & feet screen coords [0..1].
bool buildPedRegion(
    const MaterialProfile& profile,
    float headU, float headV,
    float feetU, float feetV,
    float depthMeters,
    ViceCelPedRegion& outRegion);

// Partial-visibility projection helper: builds a valid screen-space region even when feet or head
// fall offscreen (normal GTA VI over-the-shoulder / aiming / indoor camera) using character height & FOV.
bool buildPartialPedRegion(
    const MaterialProfile& profile,
    bool hasHead, float headU, float headV,
    bool hasTorso, float torsoU, float torsoV,
    bool hasFeet, float feetU, float feetV,
    float depthMeters,
    float charHeightMeters,
    float fovDeg,
    ViceCelPedRegion& outRegion);

// Packs current config + active frame regions into the HLSL constant buffer (v1 & v2 overloads).
ConstantsGPU packConstants(
    const ViceCelConfig& cfg,
    const std::vector<ViceCelPedRegion>& regions,
    int width,
    int height,
    bool isLinearTarget);

ConstantsGPU packConstantsEx(
    const ViceCelConfig& cfg,
    const std::vector<ViceCelPedRegion>& regions,
    int width,
    int height,
    ColorSpaceMode colorSpace,
    bool useToonRampLut,
    float timeSec = 0.0f);

// Evaluates whether a VicePeds dependency check passes (accepts API v1 and v2).
bool verifyCoreApi(const ViceCelApi* api, std::string* reason = nullptr);

}  // namespace vicecel
