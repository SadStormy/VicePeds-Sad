// Portable C++17 unit tests for ViceCel Core mod (presets, INI, materials.json parsing for
// Alpha/Skin SSS/Emissive/Cel Shading, ped region projection, HLSL CB packing, and VicePeds Core API verification).
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "cel_params.h"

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

}  // namespace

int main() {
    // 1. Default presets & sanitization bounds.
    const ViceCelConfig off = vicecel::defaultConfig(VICECEL_PRESET_OFF);
    const ViceCelConfig custom = vicecel::defaultConfig(VICECEL_PRESET_CUSTOM_PEDS);
    const ViceCelConfig crisp = vicecel::defaultConfig(VICECEL_PRESET_ANIME_CRISP);
    const ViceCelConfig manga = vicecel::defaultConfig(VICECEL_PRESET_MANGA_INK);
    check(off.enabled == 0 && custom.enabled == 1 && custom.globalWorldCel == 0, "default OFF and CUSTOM_PEDS presets configure scoping properly");
    check(crisp.globalWorldCel == 1 && crisp.celBands == 3.0f && crisp.outlineStrength > 0.5f, "ANIME_CRISP enables global toon bands and crisp outline");
    check(manga.outlineStrength > crisp.outlineStrength && manga.celBands < crisp.celBands, "MANGA_INK uses bolder ink outlines and fewer bands");

    ViceCelConfig wild = crisp;
    wild.celBands = 99.0f;
    wild.sssStrength = -5.0f;
    wild.emissiveBoost = 50.0f;
    wild.alphaEdgeSmooth = 3.0f;
    vicecel::sanitizeConfig(wild);
    check(wild.celBands <= 6.0f && wild.sssStrength >= 0.0f && wild.emissiveBoost <= 3.0f && wild.alphaEdgeSmooth <= 1.0f,
          "sanitizeConfig clamps extreme values into safe shader ranges");

    // 2. INI serialize + parse roundtrip.
    const std::string ini = vicecel::serializeIni(crisp);
    const ViceCelConfig parsed = vicecel::parseIni(ini);
    check(parsed.enabled == crisp.enabled && parsed.preset == crisp.preset && parsed.globalWorldCel == crisp.globalWorldCel &&
              std::fabs(parsed.celBands - crisp.celBands) < 1e-2f &&
              std::fabs(parsed.sssStrength - crisp.sssStrength) < 1e-2f &&
              std::fabs(parsed.emissiveBoost - crisp.emissiveBoost) < 1e-2f,
          "ViceCel.ini serialize + parse roundtrip preserves config");

    // 3. materials.json parsing for Alpha, Skin SSS, Emissive, and Cel Shading.
    const std::string matsJson = R"JSON({
      "41938395c43c4a52": {
        "hasAlpha": true,
        "alphaMode": "MASK",
        "minOpacity": 0.85,
        "alphaCutoff": 0.45,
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
        "minOpacity": 0.65
      }
    })JSON";
    const auto profiles = vicecel::parseMaterialsJson(matsJson);
    check(profiles.size() == 2, "parsed 2 character material profiles from materials.json");
    check(profiles[0].modelKey == 0x41938395c43c4a52ull && profiles[0].alphaMode == 1 && std::fabs(profiles[0].alphaCutoff - 0.45f) < 1e-3f,
          "parsed 64-bit model key and Alpha MASK profile");
    check(profiles[0].hasSss && std::fabs(profiles[0].sssStrength - 0.72f) < 1e-3f && std::fabs(profiles[0].sssTint[1] - 0.38f) < 1e-3f,
          "parsed Skin Subsurface Scattering strength & tint");
    check(profiles[0].hasEmissive && std::fabs(profiles[0].emissiveScale - 2.2f) < 1e-3f && std::fabs(profiles[0].emissiveColor[2] - 1.0f) < 1e-3f,
          "parsed Emissive scale & tint");
    check(profiles[0].hasCel && std::fabs(profiles[0].celBands - 3.0f) < 1e-3f && std::fabs(profiles[0].celRimStrength - 0.65f) < 1e-3f &&
              std::fabs(profiles[0].outlineStrength - 0.55f) < 1e-3f,
          "parsed Cel Shading bands, rim, and ink outline");
    check(profiles[1].key == "jason" && profiles[1].alphaMode == 2 && std::fabs(profiles[1].minOpacity - 0.65f) < 1e-3f,
          "parsed story slot profile with BLEND alpha");

    // 4. Screen-space ped region projection + HLSL constant buffer packing.
    ViceCelPedRegion reg{};
    const bool built = vicecel::buildPedRegion(profiles[0], 0.50f, 0.25f, 0.50f, 0.80f, 4.2f, reg);
    check(built && reg.uMin >= 0.0f && reg.uMax <= 1.0f && reg.vMin < 0.25f && reg.vMax > 0.80f && reg.celEnabled == 1,
          "buildPedRegion creates valid screen-space bounds with padding");

    ViceCelPedRegion offscreen{};
    check(!vicecel::buildPedRegion(profiles[0], 2.5f, 2.5f, 2.6f, 2.9f, 5.0f, offscreen),
          "buildPedRegion rejects completely offscreen coordinates");

    const std::vector<ViceCelPedRegion> list{reg};
    const vicecel::ConstantsGPU gpu = vicecel::packConstants(custom, list, 1920, 1080, true);
    check(gpu.screenSize[0] == 1920.0f && gpu.screenSize[1] == 1080.0f && gpu.globalFlags[2] == 1.0f && gpu.globalFlags[3] == 1.0f,
          "packConstants fills screen metrics, region count, and linear-target flag");
    check(gpu.regions[0].celParams[0] == 1.0f && std::fabs(gpu.regions[0].sssParams[3] - 0.72f) < 1e-3f &&
              gpu.regions[0].emissiveParams[3] > 1.0f && gpu.regions[0].extraParams[2] == 1.0f,
          "packConstants packs per-ped Cel, SSS, Emissive, and Alpha fields for HLSL");

    // 5. Required Core API verification gate (missing/outdated/valid).
    std::string reason;
    check(!vicecel::verifyCoreApi(nullptr, &reason) && reason.find("ViceCel.asi") != std::string::npos,
          "verifyCoreApi fails with clear message when ViceCel.asi is missing");

    ViceCelApi badApi{};
    badApi.apiVersion = 0;
    check(!vicecel::verifyCoreApi(&badApi, &reason), "verifyCoreApi rejects outdated API version");

    const ViceCelApi goodApi = {
        VICECEL_API_VERSION, "1.0.0", &stubReady, &stubInt, &stubGetInt, &stubInt, &stubGetInt,
        &stubSetCfg, &stubGetCfg, &stubVoid, &stubSubmit, &stubVoid, &stubStatus,
    };
    check(vicecel::verifyCoreApi(&goodApi, &reason), "verifyCoreApi accepts valid ViceCel Core API v1");

    std::printf("celtest: %d passed, %d failed\n", g_ok, g_bad);
    return g_bad ? 1 : 0;
}
