// Public C-ABI for ViceCel.asi (Cel Shading, Skin SSS, Emissive, Alpha & D3D12 Materials Loader for GTA VI / ViceHook).
// Exported via: extern "C" __declspec(dllexport) const ViceCelApi* ViceCel_GetApi();
#pragma once

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

#define VICECEL_API_VERSION_1 1u
#define VICECEL_API_VERSION 2u
#define VICECEL_MAX_PED_REGIONS 16

typedef enum ViceCelPreset {
    VICECEL_PRESET_OFF = 0,
    VICECEL_PRESET_CUSTOM_PEDS = 1,  // Cel/SSS/Emissive scoped to custom characters registered by VicePeds
    VICECEL_PRESET_ANIME_SOFT = 2,   // Soft anime cel shading (4 bands, subtle outline, warm SSS)
    VICECEL_PRESET_ANIME_CRISP = 3,  // Crisp anime/toon cel shading (3 bands, bold rim + ink outline)
    VICECEL_PRESET_MANGA_INK = 4,    // High-contrast 2-3 band toon + thick ink lines
    VICECEL_PRESET_FULL_WORLD = 5,   // Full-world GTA VI anime mode + enhanced custom character materials
} ViceCelPreset;

typedef struct ViceCelConfig {
    uint32_t size;            // sizeof(ViceCelConfig)
    int32_t enabled;          // 0 = bypass shader, 1 = active
    int32_t preset;           // ViceCelPreset
    int32_t globalWorldCel;   // 0 = custom ped regions only, 1 = full screen world cel shading
    float celBands;           // 2.0 .. 6.0 stepped lighting bands
    float celSmoothness;      // 0.01 .. 0.45 transition softness between bands
    float celShadowTint[3];   // RGB shadow shift (e.g. cool anime shadow 0.78, 0.74, 0.92)
    float celRimStrength;     // 0.0 .. 1.5 Fresnel/edge anime rim light
    float celRimColor[3];     // RGB rim light color
    float outlineStrength;    // 0.0 .. 1.5 Sobel anime ink outline strength
    float outlineThreshold;   // 0.04 .. 0.45 edge sensitivity
    float outlineColor[3];    // RGB ink color (default deep charcoal 0.06, 0.05, 0.08)
    float sssStrength;        // 0.0 .. 1.5 skin subsurface scattering intensity
    float sssRadius;          // 0.5 .. 4.0 screen-space scatter pixel radius
    float sssTint[3];         // RGB hemoglobin skin scatter tint (default 1.0, 0.36, 0.22)
    float emissiveBoost;      // 0.0 .. 3.0 HDR emissive glow/bloom multiplier
    float emissiveThreshold;  // 0.35 .. 1.25 luminance threshold for emissive bloom
    float alphaEdgeSmooth;    // 0.0 .. 1.0 alpha-cutout silhouette edge anti-aliasing
} ViceCelConfig;

// Screen-space region and per-character material profile submitted each frame by VicePeds.asi.
typedef struct ViceCelPedRegion {
    uint32_t size;            // sizeof(ViceCelPedRegion)
    uint64_t modelKey;        // GTA VI 64-bit ped model key
    float uMin, vMin;         // Top-left normalized screen UV [0..1]
    float uMax, vMax;         // Bottom-right normalized screen UV [0..1]
    float depthMeters;        // Distance from active camera (used for depth-scaled outline/SSS radius)
    int32_t celEnabled;       // 1 = apply toon cel shading on this ped
    float celBands;           // 2..6
    float celSmoothness;      // 0.01..0.45
    float celRimStrength;     // 0..1.5
    float outlineStrength;    // 0..1.5
    float celShadowTint[3];   // RGB shadow shift
    float sssStrength;        // 0..1.5 skin subsurface scattering
    float sssRadius;          // 0..2 normalized radius scale
    float sssTint[3];         // RGB warm skin scatter tint
    float emissiveBoost;      // 0..3.0 emissive glow boost
    float emissiveTint[3];    // RGB emissive tint
    int32_t alphaMode;        // 0 = OPAQUE, 1 = MASK (cutout), 2 = BLEND (translucent)
    float alphaEdgeSmooth;    // 0..1
    // ---- v2.1.0 additions (appended for C-ABI backwards compatibility) ----
    float rimColor[3];        // Per-ped RGB anime rim color
    float outlineColor[3];    // Per-ped RGB anime ink outline color
    float pbrSpecular;        // 0..1 PBR specular micro-contrast boost
    float clearcoat;          // 0..1 PBR clearcoat Fresnel sheen boost
    int32_t shadingModel;     // 0 = PBR, 1 = Cel/Toon, 2 = Hybrid PBR+Cel
} ViceCelPedRegion;

typedef struct ViceCelStatus {
    uint32_t size;            // sizeof(ViceCelStatus)
    int32_t presentHooked;    // 1 if ViceHook presentRegister succeeded
    int32_t shaderReady;      // 1 if HLSL VS/PS + D3D12 PSO compiled cleanly
    uint64_t framesRendered;  // Total frames processed by the D3D12 pass
    int32_t activeRegions;    // Number of active ped regions in current frame
    char lastError[128];      // Empty when healthy, otherwise diagnostic text
} ViceCelStatus;

// Extended diagnostics for API v2 (D3D12 Materials & Shading Loader telemetry).
typedef struct ViceCelDiagnostics {
    uint32_t size;            // sizeof(ViceCelDiagnostics)
    int32_t presentHooked;
    int32_t shaderReady;
    uint32_t dxgiFormat;      // Concrete swapchain DXGI_FORMAT
    int32_t width;
    int32_t height;
    uint64_t framesRendered;
    int32_t activeRegions;
    int32_t loadedProfiles;   // Profiles loaded by MaterialLoader
    int32_t loadedTextures;   // Character mask/emissive textures verified on disk
    int32_t lutActive;        // 1 if 256x4 Toon Ramp LUT SRV is bound on D3D12 GPU
    int32_t retryCount;       // Number of D3D12 recovery attempts performed
    char lastError[128];
} ViceCelDiagnostics;

typedef struct ViceCelApi {
    uint32_t apiVersion;      // >= VICECEL_API_VERSION_1 (2 = includes v2 Materials & Shading Loader hooks)
    const char* modVersion;   // Semantic version string, e.g. "2.1.0"
    int (*isReady)(void);
    void (*setEnabled)(int enabled);
    int (*getEnabled)(void);
    void (*setPreset)(int preset);
    int (*getPreset)(void);
    void (*setConfig)(const ViceCelConfig* cfg);
    void (*getConfig)(ViceCelConfig* outCfg);
    void (*beginPedFrame)(void);
    void (*submitPedRegion)(const ViceCelPedRegion* region);
    void (*endPedFrame)(void);
    void (*getStatus)(ViceCelStatus* outStatus);
    // ---- API v2 additions (present when apiVersion >= 2) ----
    int (*reloadMaterials)(void);
    int (*getMaterialCount)(void);
    void (*getDiagnostics)(ViceCelDiagnostics* outDiag);
} ViceCelApi;

typedef const ViceCelApi* (*ViceCelGetApiFn)(void);

#ifdef __cplusplus
}
#endif
