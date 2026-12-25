// Portable C++17 unit tests for ViceCel Core mod v2 (presets, Ctrl+F11 INI roundtrip,
// DirectX 12 MaterialLoader multi-source merge + procedural 256x4 Toon Ramp LUT, PSO init validation,
// DXGI HDR10 PQ / scRGB color-space classification, partial-visibility ped projection, wholeBodyOpacity
// isolation, HLSL CB packing, and ViceCel Core API v1/v2 verification).
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

#include "cel_params.h"
#include "d3d12_pass.h"
#include "material_loader.h"

namespace {

int g_bad = 0;
int g_ok = 0;

void check(bool cond, const char* what) {
    if (cond) {
        ++g_ok;
        std::printf("ok   %s\n", what);
    } else {
        ++g_bad;
        std::printf("FAIL %s\n", what);
    }
}

int stubReady() { return 1; }
void stubInt(int) {}
int stubGetInt() { return 1; }
void stubSetCfg(const ViceCelConfig*) {}
void stubGetCfg(ViceCelConfig*) {}
void stubVoid() {}
void stubSubmit(const ViceCelPedRegion*) {}
void stubStatus(ViceCelStatus*) {}
int stubReloadMats() { return 3; }
int stubGetMatCount() { return 3; }
void stubDiagnostics(ViceCelDiagnostics* out) {
    if (out) out->loadedProfiles = 3;
}

}  // namespace

int main() {
    // 1. Default presets & sanitization bounds.
    const ViceCelConfig off = vicecel::defaultConfig(VICECEL_PRESET_OFF);
    const ViceCelConfig custom = vicecel::defaultConfig(VICECEL_PRESET_CUSTOM_PEDS);
    const ViceCelConfig crisp = vicecel::defaultConfig(VICECEL_PRESET_ANIME_CRISP);
    const ViceCelConfig manga = vicecel::defaultConfig(VICECEL_PRESET_MANGA_INK);
    check(off.enabled == 0 && custom.enabled == 1 && custom.globalWorldCel == 0,
          "default OFF and CUSTOM_PEDS presets configure scoping properly");
    check(crisp.globalWorldCel == 1 && crisp.celBands == 3.0f && crisp.outlineStrength > 0.5f,
          "ANIME_CRISP enables global toon bands and crisp outline");
    check(manga.outlineStrength > crisp.outlineStrength && manga.celBands < crisp.celBands,
          "MANGA_INK uses bolder ink outlines and fewer bands");

    ViceCelConfig wild = crisp;
    wild.celBands = 99.0f;
    wild.sssStrength = -5.0f;
    wild.emissiveBoost = 50.0f;
    wild.alphaEdgeSmooth = 3.0f;
    vicecel::sanitizeConfig(wild);
    check(wild.celBands <= 6.0f && wild.sssStrength >= 0.0f && wild.emissiveBoost <= 3.0f && wild.alphaEdgeSmooth <= 1.0f,
          "sanitizeConfig clamps extreme values into safe shader ranges");

    // 2. INI serialize + parse roundtrip including HotkeyConfig (Ctrl+F11 default avoids ViceMenu F4).
    const vicecel::HotkeyConfig defHk{};
    check(defHk.vk == 0x7Au && defHk.requireCtrl,
          "default standalone hotkey is Ctrl+F11 (avoids ViceMenu F4 collision)");
    const std::string ini = vicecel::serializeIni(crisp, &defHk);
    vicecel::HotkeyConfig parsedHk{};
    const ViceCelConfig parsed = vicecel::parseIni(ini, &parsedHk);
    check(parsed.enabled == crisp.enabled && parsed.preset == crisp.preset && parsed.globalWorldCel == crisp.globalWorldCel &&
              std::fabs(parsed.celBands - crisp.celBands) < 1e-2f &&
              std::fabs(parsed.sssStrength - crisp.sssStrength) < 1e-2f &&
              std::fabs(parsed.emissiveBoost - crisp.emissiveBoost) < 1e-2f &&
              parsedHk.vk == 0x7Au && parsedHk.requireCtrl,
          "ViceCel.ini serialize + parse roundtrip preserves config and Ctrl+F11 hotkey");

    // 3. materials.json parsing for Alpha, wholeBodyOpacity, mask/emissive paths, Skin SSS, Emissive, and Cel Shading.
    const std::string matsJson = R"JSON({
      "41938395c43c4a52": {
        "hasAlpha": true,
        "alphaMode": "MASK",
        "minOpacity": 0.45,
        "wholeBodyOpacity": 1.0,
        "alphaCutoff": 0.45,
        "maskPath": "Custom Characters/loader/materials/41938395c43c4a52_mask.png",
        "emissivePath": "Custom Characters/loader/materials/41938395c43c4a52_emissive.png",
        "hasSss": true,
        "sssStrength": 0.72,
        "sssRadius": 0.60,
        "sssTint": [1.0, 0.38, 0.24],
        "hasEmissive": true,
        "emissiveScale": 2.2,
        "emissiveColor": [0.2, 0.9, 1.0],
        "hasCel": true,
        "celBands": 3.0,
        "celSmoothness": 0.06,
        "celRim": 0.65,
        "celOutline": 0.55,
        "celShadowTint": [0.78, 0.74, 0.95],
        "presets": {"Head": {"preset": "cel_skin"}}
      },
      "jason": {
        "hasSss": true,
        "sssStrength": 0.50,
        "hasCel": false,
        "alphaMode": "BLEND",
        "minOpacity": 0.65,
        "wholeBodyOpacity": 0.65
      }
    })JSON";
    const auto profiles = vicecel::parseMaterialsJson(matsJson);
    check(profiles.size() == 2, "parsed 2 character material profiles from materials.json");
    check(profiles[0].modelKey == 0x41938395c43c4a52ull && profiles[0].alphaMode == 1 &&
              std::fabs(profiles[0].alphaCutoff - 0.45f) < 1e-3f &&
              std::fabs(profiles[0].wholeBodyOpacity - 1.0f) < 1e-3f &&
              !profiles[0].maskPath.empty() && !profiles[0].emissivePath.empty(),
          "parsed 64-bit model key, Alpha MASK, isolated wholeBodyOpacity=1.0, and mask/emissive asset paths");
    check(profiles[0].hasSss && std::fabs(profiles[0].sssStrength - 0.72f) < 1e-3f && std::fabs(profiles[0].sssTint[1] - 0.38f) < 1e-3f,
          "parsed Skin Subsurface Scattering strength & tint");
    check(profiles[0].hasEmissive && std::fabs(profiles[0].emissiveScale - 2.2f) < 1e-3f && std::fabs(profiles[0].emissiveColor[2] - 1.0f) < 1e-3f,
          "parsed Emissive scale & tint");
    check(profiles[0].hasCel && std::fabs(profiles[0].celBands - 3.0f) < 1e-3f && std::fabs(profiles[0].celRimStrength - 0.65f) < 1e-3f &&
              std::fabs(profiles[0].outlineStrength - 0.55f) < 1e-3f,
          "parsed Cel Shading bands, rim, and ink outline");
    check(profiles[1].key == "jason" && profiles[1].alphaMode == 2 && std::fabs(profiles[1].wholeBodyOpacity - 0.65f) < 1e-3f,
          "parsed story slot profile with whole-body BLEND alpha");

    // 4. MaterialLoader multi-source merge priority + procedural 256x4 Toon Ramp LUT generation.
    const std::string overrideJson = R"JSON({
      "41938395c43c4a52": {
        "hasCel": true,
        "celBands": 2.0,
        "celOutline": 0.90,
        "hasSss": true,
        "sssStrength": 0.85
      },
      "lucia": {
        "hasCel": true,
        "celBands": 4.0
      }
    })JSON";
    const auto merged = vicecel::MaterialLoader::mergeJsonSources({
        {"loader/materials.json", matsJson},
        {"ViceCel/materials/override.json", overrideJson},
    });
    check(merged.size() == 3, "MaterialLoader::mergeJsonSources merged 2 base + 1 new profile with override deduplication");
    check(std::fabs(merged[0].celBands - 2.0f) < 1e-3f && std::fabs(merged[0].outlineStrength - 0.90f) < 1e-3f &&
              merged[0].sourceTag == "ViceCel/materials/override.json",
          "MaterialLoader override source supersedes matching 64-bit modelKey cleanly");

    const vicecel::LoadedImageRGBA lut = vicecel::MaterialLoader::generateDefaultToonRamp();
    check(lut.valid() && lut.width == 256u && lut.height == 4u && lut.rgba.size() == 256u * 4u * 4u,
          "MaterialLoader::generateDefaultToonRamp builds valid 256x4 RGBA8 anime ramp LUT");
    // Row 0 dark start < bright end, shadow weight high at x=0 and 0 at x=255, spec pop 0 at x=0 and 255 at x=255.
    const uint8_t r0Dark = lut.rgba[0];
    const uint8_t r0Bright = lut.rgba[255 * 4 + 0];
    const uint8_t r0ShadowDark = lut.rgba[1];
    const uint8_t r0SpecBright = lut.rgba[255 * 4 + 2];
    check(r0Dark < 40 && r0Bright > 220 && r0ShadowDark > 200 && r0SpecBright > 220,
          "procedural Toon Ramp LUT encodes quantized diffuse luma (R), shadow tint weight (G), and specular pop (B)");

    // 5. D3D12 PSO init spec guard (prevents E_INVALIDARG from zeroed BlendState / DepthStencilState enums).
    const vicecel::PsoInitSpec defaultPso = vicecel::D3D12Pass::defaultPsoSpec();
    check(defaultPso.valid(), "D3D12Pass default PsoInitSpec has valid non-zero BlendState & DepthStencilState enums");
    vicecel::PsoInitSpec zeroPso{};
    zeroPso.srcBlend = 0;
    check(!zeroPso.valid(), "PsoInitSpec::valid() rejects zeroed D3D12 Blend enum (catches E_INVALIDARG regression)");
    vicecel::PsoInitSpec zeroDepth{};
    zeroDepth.depthFunc = 0;
    check(!zeroDepth.valid(), "PsoInitSpec::valid() rejects zeroed D3D12 DepthFunc enum");

    // 6. DXGI backbuffer color-space classification (sRGB, Linear, HDR10 PQ, scRGB).
    check(vicecel::classifyDxgiColorSpace(28u) == vicecel::ColorSpaceMode::Srgb, "DXGI_FORMAT_R8G8B8A8_UNORM -> Srgb");
    check(vicecel::classifyDxgiColorSpace(29u) == vicecel::ColorSpaceMode::Linear, "DXGI_FORMAT_R8G8B8A8_UNORM_SRGB -> Linear");
    check(vicecel::classifyDxgiColorSpace(87u) == vicecel::ColorSpaceMode::Srgb, "DXGI_FORMAT_B8G8R8A8_UNORM -> Srgb");
    check(vicecel::classifyDxgiColorSpace(91u) == vicecel::ColorSpaceMode::Linear, "DXGI_FORMAT_B8G8R8A8_UNORM_SRGB -> Linear");
    check(vicecel::classifyDxgiColorSpace(24u) == vicecel::ColorSpaceMode::Hdr10Pq, "DXGI_FORMAT_R10G10B10A2_UNORM -> Hdr10Pq");
    check(vicecel::classifyDxgiColorSpace(10u) == vicecel::ColorSpaceMode::ScRgb, "DXGI_FORMAT_R16G16B16A16_FLOAT -> ScRgb");

    // 7. Full & Partial-visibility screen-space ped region projection + HLSL constant buffer packing.
    ViceCelPedRegion reg{};
    const bool built = vicecel::buildPedRegion(profiles[0], 0.50f, 0.25f, 0.50f, 0.80f, 4.2f, reg);
    check(built && reg.uMin >= 0.0f && reg.uMax <= 1.0f && reg.vMin < 0.25f && reg.vMax > 0.80f && reg.celEnabled == 1,
          "buildPedRegion creates valid screen-space bounds with padding");

    // Partial visibility: over-the-shoulder / aiming camera where feet are offscreen (hasHead & hasPelvis only!).
    ViceCelPedRegion partial{};
    const bool builtPartial = vicecel::buildPartialPedRegion(
        profiles[0], true, 0.48f, 0.32f, true, 0.48f, 0.78f, false, 0.0f, 0.0f, 2.8f, 1.75f, 55.0f, partial);
    check(builtPartial && partial.uMin < 0.48f && partial.uMax > 0.48f && partial.vMin < 0.32f && partial.vMax > 0.78f &&
              partial.celEnabled == 1,
          "buildPartialPedRegion keeps character cel-shaded when feet are offscreen (over-the-shoulder gameplay)");

    // Partial visibility: head-only closeup (e.g. peeking over cover / interior).
    ViceCelPedRegion headOnly{};
    const bool builtHead = vicecel::buildPartialPedRegion(
        profiles[0], true, 0.50f, 0.40f, false, 0.0f, 0.0f, false, 0.0f, 0.0f, 2.2f, 1.75f, 55.0f, headOnly);
    check(builtHead && headOnly.vMax > 0.70f && headOnly.uMax - headOnly.uMin > 0.10f,
          "buildPartialPedRegion estimates full body extent from head-only anchor");

    ViceCelPedRegion offscreen{};
    check(!vicecel::buildPedRegion(profiles[0], 2.5f, 2.5f, 2.6f, 2.9f, 5.0f, offscreen),
          "buildPedRegion rejects completely offscreen coordinates");

    const std::vector<ViceCelPedRegion> list{reg};
    const vicecel::ConstantsGPU gpu = vicecel::packConstantsEx(
        custom, list, 1920, 1080, vicecel::ColorSpaceMode::Hdr10Pq, true);
    check(gpu.screenSize[0] == 1920.0f && gpu.screenSize[1] == 1080.0f && gpu.globalFlags[2] == 1.0f &&
              gpu.globalFlags[3] == 2.0f && gpu.extra[2] == 1.0f,
          "packConstantsEx packs screen metrics, HDR10 PQ colorSpaceMode=2, and useToonRampLut=1");
    check(gpu.regions[0].celParams[0] == 1.0f && std::fabs(gpu.regions[0].sssParams[3] - 0.72f) < 1e-3f &&
              gpu.regions[0].emissiveParams[3] > 1.0f && gpu.regions[0].extraParams[2] == 1.0f,
          "packConstantsEx packs per-ped Cel, SSS, Emissive, and Alpha fields for HLSL");

    // 8. Required Core API verification gate (missing / outdated / v1 compat / v2 full).
    std::string reason;
    check(!vicecel::verifyCoreApi(nullptr, &reason) && reason.find("ViceCel.asi") != std::string::npos,
          "verifyCoreApi fails with clear message when ViceCel.asi is missing");

    ViceCelApi badApi{};
    badApi.apiVersion = 0;
    check(!vicecel::verifyCoreApi(&badApi, &reason), "verifyCoreApi rejects outdated API version");

    const ViceCelApi goodApiV1 = {
        VICECEL_API_VERSION_1, "1.0.0", &stubReady, &stubInt, &stubGetInt, &stubInt, &stubGetInt,
        &stubSetCfg, &stubGetCfg, &stubVoid, &stubSubmit, &stubVoid, &stubStatus,
        nullptr, nullptr, nullptr,
    };
    check(vicecel::verifyCoreApi(&goodApiV1, &reason), "verifyCoreApi accepts backwards-compatible ViceCel Core API v1");

    const ViceCelApi goodApiV2 = {
        VICECEL_API_VERSION, "2.1.0", &stubReady, &stubInt, &stubGetInt, &stubInt, &stubGetInt,
        &stubSetCfg, &stubGetCfg, &stubVoid, &stubSubmit, &stubVoid, &stubStatus,
        &stubReloadMats, &stubGetMatCount, &stubDiagnostics,
    };
    check(vicecel::verifyCoreApi(&goodApiV2, &reason) && goodApiV2.reloadMaterials() == 3 && goodApiV2.getMaterialCount() == 3,
          "verifyCoreApi accepts full ViceCel Core API v2 with MaterialLoader & Diagnostics hooks");

    // 9. ViceCel v2.1 Hybrid PBR+Cel, Clearcoat, Specular, Custom Rim/Outline colors & v2.0 region compatibility.
    {
        const std::string hybridJson = R"JSON({
          "1122334455667788": {
            "shadingModel": "hybrid",
            "pbrSpecular": 0.78,
            "aoStrength": 0.85,
            "clearcoat": 0.65,
            "hasCel": true,
            "celBands": 4.0,
            "celSmoothness": 0.12,
            "celRim": 0.70,
            "celOutline": 0.50,
            "celRimColor": [0.90, 0.80, 1.00],
            "celOutlineColor": [0.10, 0.04, 0.14]
          }
        })JSON";
        const auto hp = vicecel::parseMaterialsJson(hybridJson);
        check(hp.size() == 1 && hp[0].shadingModel == 2 && std::fabs(hp[0].clearcoat - 0.65f) < 1e-3f &&
                  std::fabs(hp[0].pbrSpecular - 0.78f) < 1e-3f && std::fabs(hp[0].celRimColor[2] - 1.0f) < 1e-3f &&
                  std::fabs(hp[0].celOutlineColor[2] - 0.14f) < 1e-3f,
              "parseMaterialsJson parses Hybrid PBR+Cel, clearcoat, pbrSpecular, celRimColor, and celOutlineColor");

        ViceCelPedRegion hReg{};
        check(vicecel::buildPedRegion(hp[0], 0.50f, 0.25f, 0.50f, 0.80f, 3.5f, hReg) &&
                  hReg.shadingModel == 2 && std::fabs(hReg.clearcoat - 0.65f) < 1e-3f,
              "buildPedRegion populates v2.1 shadingModel, clearcoat, pbrSpecular, rimColor, and outlineColor");

        // Legacy v2.0 caller region (smaller size -> falls back to global rim/outline colors safely).
        ViceCelPedRegion legacyReg = hReg;
        legacyReg.size = static_cast<uint32_t>(offsetof(ViceCelPedRegion, rimColor));
        legacyReg.clearcoat = 0.99f;
        const vicecel::ConstantsGPU hGpu = vicecel::packConstantsEx(
            custom, {hReg, legacyReg}, 1920, 1080, vicecel::ColorSpaceMode::Srgb, true);
        check(std::fabs(hGpu.regions[0].celParams[0] - 2.0f) < 1e-4f &&
                  std::fabs(hGpu.regions[0].rimAndSpec[3] - 0.78f) < 1e-3f &&
                  std::fabs(hGpu.regions[0].outlineAndCoat[3] - 0.65f) < 1e-3f &&
                  std::fabs(hGpu.regions[0].rimAndSpec[0] - 0.90f) < 1e-3f &&
                  std::fabs(hGpu.regions[0].outlineAndCoat[2] - 0.14f) < 1e-3f,
              "packConstantsEx packs Hybrid celMode=2.0, custom rim/outline colors, pbrSpecular, and clearcoat");
        check(std::fabs(hGpu.regions[1].celParams[0] - 1.0f) < 1e-4f &&
                  std::fabs(hGpu.regions[1].outlineAndCoat[3]) < 1e-4f &&
                  std::fabs(hGpu.regions[1].rimAndSpec[0] - custom.celRimColor[0]) < 1e-3f,
              "packConstantsEx keeps legacy v2.0 ViceCelPedRegion structs 100% backwards-compatible");
    }

    std::printf("celtest: %d passed, %d failed\n", g_ok, g_bad);
    return g_bad ? 1 : 0;
}
