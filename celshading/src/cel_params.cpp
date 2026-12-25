#include "cel_params.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace vicecel {

namespace {

constexpr float kPi = 3.14159265358979323846f;

float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }

void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

bool readString(const std::string& s, size_t& i, std::string& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size() && s[i] != '"') {
        if (s[i] == '\\' && i + 1 < s.size()) ++i;
        out.push_back(s[i++]);
    }
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    return true;
}

bool readNumber(const std::string& s, size_t& i, float& out) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    char* end = nullptr;
    const float v = std::strtof(s.c_str() + i, &end);
    if (!end || end == s.c_str() + i) return false;
    i = static_cast<size_t>(end - s.c_str());
    out = v;
    return true;
}

bool readBool(const std::string& s, size_t& i, bool& out) {
    skipWs(s, i);
    if (s.compare(i, 4, "true") == 0) {
        i += 4;
        out = true;
        return true;
    }
    if (s.compare(i, 5, "false") == 0) {
        i += 5;
        out = false;
        return true;
    }
    return false;
}

bool readFloat3(const std::string& s, size_t& i, float out[3]) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    for (int k = 0; k < 3; ++k) {
        float v = 0.0f;
        if (!readNumber(s, i, v)) return false;
        out[k] = clampf(v, 0.0f, 4.0f);
        skipWs(s, i);
        if (k < 2 && i < s.size() && s[i] == ',') ++i;
    }
    while (i < s.size() && s[i] != ']') ++i;
    if (i < s.size() && s[i] == ']') ++i;
    return true;
}

void skipValue(const std::string& s, size_t& i) {
    skipWs(s, i);
    if (i >= s.size()) return;
    if (s[i] == '"') {
        std::string tmp;
        readString(s, i, tmp);
        return;
    }
    if (s[i] == '{' || s[i] == '[') {
        const char open = s[i], close = open == '{' ? '}' : ']';
        int depth = 0;
        while (i < s.size()) {
            if (s[i] == '"') {
                std::string tmp;
                readString(s, i, tmp);
                continue;
            }
            if (s[i] == open) ++depth;
            else if (s[i] == close && --depth <= 0) {
                ++i;
                return;
            }
            ++i;
        }
        return;
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']') ++i;
}

bool parseHexKey(const std::string& k, uint64_t& out) {
    if (k.size() != 16) return false;
    uint64_t v = 0;
    for (char c : k) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<uint64_t>(c - 'A' + 10);
        else return false;
    }
    out = v;
    return true;
}

int parseAlphaMode(const std::string& m) {
    if (m == "MASK" || m == "mask" || m == "cutout") return 1;
    if (m == "BLEND" || m == "blend" || m == "translucent") return 2;
    return 0;
}

}  // namespace

ColorSpaceMode classifyDxgiColorSpace(uint32_t dxgiFormat) {
    // Numeric DXGI_FORMAT constants (portable without <dxgiformat.h>):
    //   10 = R16G16B16A16_FLOAT, 24 = R10G10B10A2_UNORM,
    //   29 = R8G8B8A8_UNORM_SRGB, 91 = B8G8R8A8_UNORM_SRGB.
    switch (dxgiFormat) {
    case 10u:
        return ColorSpaceMode::ScRgb;
    case 24u:
        return ColorSpaceMode::Hdr10Pq;
    case 29u:
    case 91u:
        return ColorSpaceMode::Linear;
    default:
        return ColorSpaceMode::Srgb;
    }
}

ViceCelConfig defaultConfig(ViceCelPreset preset) {
    ViceCelConfig c{};
    c.size = sizeof(ViceCelConfig);
    c.enabled = (preset != VICECEL_PRESET_OFF) ? 1 : 0;
    c.preset = static_cast<int32_t>(preset);
    c.globalWorldCel = 0;
    c.celBands = 3.0f;
    c.celSmoothness = 0.08f;
    c.celShadowTint[0] = 0.80f;
    c.celShadowTint[1] = 0.76f;
    c.celShadowTint[2] = 0.92f;
    c.celRimStrength = 0.45f;
    c.celRimColor[0] = 1.00f;
    c.celRimColor[1] = 0.95f;
    c.celRimColor[2] = 0.90f;
    c.outlineStrength = 0.45f;
    c.outlineThreshold = 0.14f;
    c.outlineColor[0] = 0.06f;
    c.outlineColor[1] = 0.05f;
    c.outlineColor[2] = 0.08f;
    c.sssStrength = 0.60f;
    c.sssRadius = 2.0f;
    c.sssTint[0] = 1.00f;
    c.sssTint[1] = 0.36f;
    c.sssTint[2] = 0.22f;
    c.emissiveBoost = 0.75f;
    c.emissiveThreshold = 0.78f;
    c.alphaEdgeSmooth = 0.50f;

    switch (preset) {
    case VICECEL_PRESET_OFF:
        c.enabled = 0;
        break;
    case VICECEL_PRESET_CUSTOM_PEDS:
        c.globalWorldCel = 0;
        break;
    case VICECEL_PRESET_ANIME_SOFT:
        c.globalWorldCel = 1;
        c.celBands = 4.0f;
        c.celSmoothness = 0.14f;
        c.celShadowTint[0] = 0.86f;
        c.celShadowTint[1] = 0.80f;
        c.celShadowTint[2] = 0.94f;
        c.celRimStrength = 0.55f;
        c.outlineStrength = 0.35f;
        c.outlineThreshold = 0.16f;
        c.sssStrength = 0.70f;
        break;
    case VICECEL_PRESET_ANIME_CRISP:
        c.globalWorldCel = 1;
        c.celBands = 3.0f;
        c.celSmoothness = 0.05f;
        c.celShadowTint[0] = 0.76f;
        c.celShadowTint[1] = 0.72f;
        c.celShadowTint[2] = 0.92f;
        c.celRimStrength = 0.70f;
        c.outlineStrength = 0.70f;
        c.outlineThreshold = 0.12f;
        c.sssStrength = 0.55f;
        break;
    case VICECEL_PRESET_MANGA_INK:
        c.globalWorldCel = 1;
        c.celBands = 2.5f;
        c.celSmoothness = 0.03f;
        c.celShadowTint[0] = 0.65f;
        c.celShadowTint[1] = 0.65f;
        c.celShadowTint[2] = 0.75f;
        c.celRimStrength = 0.85f;
        c.outlineStrength = 1.05f;
        c.outlineThreshold = 0.09f;
        c.sssStrength = 0.25f;
        break;
    case VICECEL_PRESET_FULL_WORLD:
        c.globalWorldCel = 1;
        c.celBands = 4.0f;
        c.celSmoothness = 0.10f;
        c.celRimStrength = 0.60f;
        c.outlineStrength = 0.55f;
        c.outlineThreshold = 0.13f;
        c.sssStrength = 0.65f;
        c.emissiveBoost = 1.00f;
        break;
    }
    return c;
}

const char* presetName(int preset) {
    static const char* kNames[] = {
        "Off",
        "Custom Peds",
        "Anime Soft",
        "Anime Crisp",
        "Manga Ink",
        "Full World Anime",
    };
    const int idx = std::clamp(preset, 0, 5);
    return kNames[idx];
}

void sanitizeConfig(ViceCelConfig& c) {
    c.size = sizeof(ViceCelConfig);
    c.enabled = c.enabled ? 1 : 0;
    c.preset = std::clamp(c.preset, 0, 5);
    c.globalWorldCel = c.globalWorldCel ? 1 : 0;
    c.celBands = clampf(c.celBands, 2.0f, 6.0f);
    c.celSmoothness = clampf(c.celSmoothness, 0.01f, 0.45f);
    c.celRimStrength = clampf(c.celRimStrength, 0.0f, 1.5f);
    c.outlineStrength = clampf(c.outlineStrength, 0.0f, 1.5f);
    c.outlineThreshold = clampf(c.outlineThreshold, 0.04f, 0.45f);
    c.sssStrength = clampf(c.sssStrength, 0.0f, 1.5f);
    c.sssRadius = clampf(c.sssRadius, 0.5f, 4.0f);
    c.emissiveBoost = clampf(c.emissiveBoost, 0.0f, 3.0f);
    c.emissiveThreshold = clampf(c.emissiveThreshold, 0.35f, 1.25f);
    c.alphaEdgeSmooth = clampf(c.alphaEdgeSmooth, 0.0f, 1.0f);
    for (int k = 0; k < 3; ++k) {
        c.celShadowTint[k] = clampf(c.celShadowTint[k], 0.2f, 1.2f);
        c.celRimColor[k] = clampf(c.celRimColor[k], 0.0f, 2.0f);
        c.outlineColor[k] = clampf(c.outlineColor[k], 0.0f, 1.0f);
        c.sssTint[k] = clampf(c.sssTint[k], 0.0f, 1.5f);
    }
}

std::string serializeIni(const ViceCelConfig& cfg, const HotkeyConfig* hotkey) {
    const HotkeyConfig hk = hotkey ? *hotkey : HotkeyConfig{};
    char buf[1280];
    std::snprintf(
        buf, sizeof(buf),
        "[ViceCel]\n"
        "enabled=%d\n"
        "preset=%d\n"
        "global_world_cel=%d\n"
        "cel_bands=%.3f\n"
        "cel_smoothness=%.3f\n"
        "cel_rim=%.3f\n"
        "outline_strength=%.3f\n"
        "outline_threshold=%.3f\n"
        "sss_strength=%.3f\n"
        "sss_radius=%.3f\n"
        "emissive_boost=%.3f\n"
        "emissive_threshold=%.3f\n"
        "alpha_edge_smooth=%.3f\n"
        "hotkey_vk=%u\n"
        "hotkey_ctrl=%d\n",
        cfg.enabled, cfg.preset, cfg.globalWorldCel,
        cfg.celBands, cfg.celSmoothness, cfg.celRimStrength,
        cfg.outlineStrength, cfg.outlineThreshold,
        cfg.sssStrength, cfg.sssRadius,
        cfg.emissiveBoost, cfg.emissiveThreshold, cfg.alphaEdgeSmooth,
        static_cast<unsigned>(hk.vk), hk.requireCtrl ? 1 : 0);
    return std::string(buf);
}

ViceCelConfig parseIni(const std::string& text, HotkeyConfig* outHotkey) {
    ViceCelConfig cfg = defaultConfig(VICECEL_PRESET_CUSTOM_PEDS);
    HotkeyConfig hk{};
    std::istringstream ss(text);
    std::string line;
    bool presetApplied = false;
    while (std::getline(ss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t pos = 0;
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
        if (pos >= line.size() || line[pos] == '#' || line[pos] == ';' || line[pos] == '[') continue;
        const size_t eq = line.find('=', pos);
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(pos, eq - pos);
        const std::string val = line.substr(eq + 1);
        const float f = std::strtof(val.c_str(), nullptr);
        const int n = std::atoi(val.c_str());
        if (key == "preset" && !presetApplied) {
            cfg = defaultConfig(static_cast<ViceCelPreset>(std::clamp(n, 0, 5)));
            presetApplied = true;
        } else if (key == "enabled") cfg.enabled = n ? 1 : 0;
        else if (key == "global_world_cel") cfg.globalWorldCel = n ? 1 : 0;
        else if (key == "cel_bands") cfg.celBands = f;
        else if (key == "cel_smoothness") cfg.celSmoothness = f;
        else if (key == "cel_rim") cfg.celRimStrength = f;
        else if (key == "outline_strength") cfg.outlineStrength = f;
        else if (key == "outline_threshold") cfg.outlineThreshold = f;
        else if (key == "sss_strength") cfg.sssStrength = f;
        else if (key == "sss_radius") cfg.sssRadius = f;
        else if (key == "emissive_boost") cfg.emissiveBoost = f;
        else if (key == "emissive_threshold") cfg.emissiveThreshold = f;
        else if (key == "alpha_edge_smooth") cfg.alphaEdgeSmooth = f;
        else if (key == "hotkey_vk" && n >= 0 && n <= 255) hk.vk = static_cast<uint32_t>(n);
        else if (key == "hotkey_ctrl") hk.requireCtrl = (n != 0);
    }
    sanitizeConfig(cfg);
    if (outHotkey) *outHotkey = hk;
    return cfg;
}

std::vector<MaterialProfile> parseMaterialsJson(const std::string& s) {
    std::vector<MaterialProfile> out;
    size_t i = 0;
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{') return out;
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == '}') break;
        std::string key;
        if (!readString(s, i, key)) break;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') break;
        ++i;
        skipWs(s, i);
        if (i >= s.size() || s[i] != '{') {
            skipValue(s, i);
        } else {
            ++i;
            MaterialProfile mp;
            mp.key = key;
            parseHexKey(key, mp.modelKey);
            while (i < s.size()) {
                skipWs(s, i);
                if (i < s.size() && s[i] == '}') {
                    ++i;
                    break;
                }
                std::string field;
                if (!readString(s, i, field)) break;
                skipWs(s, i);
                if (i >= s.size() || s[i] != ':') break;
                ++i;
                float fv = 0.0f;
                bool bv = false;
                std::string sv;
                if (field == "hasEmissive" && readBool(s, i, bv)) mp.hasEmissive = bv;
                else if (field == "emissiveScale" && readNumber(s, i, fv)) {
                    mp.emissiveScale = clampf(fv, 0.0f, 5.0f);
                    if (mp.emissiveScale > 0.05f) mp.hasEmissive = true;
                } else if (field == "emissiveColor" && readFloat3(s, i, mp.emissiveColor)) {
                } else if (field == "hasSss" && readBool(s, i, bv)) mp.hasSss = bv;
                else if (field == "sssStrength" && readNumber(s, i, fv)) {
                    mp.sssStrength = clampf(fv, 0.0f, 1.5f);
                    if (mp.sssStrength > 0.02f) mp.hasSss = true;
                } else if (field == "sssRadius" && readNumber(s, i, fv)) mp.sssRadius = clampf(fv, 0.1f, 2.0f);
                else if (field == "sssTint" && readFloat3(s, i, mp.sssTint)) {
                } else if (field == "shadingModel" && readString(s, i, sv)) {
                    if (sv == "cel" || sv == "CEL" || sv == "toon") { mp.shadingModel = 1; mp.hasCel = true; }
                    else if (sv == "hybrid" || sv == "HYBRID" || sv == "pbr_cel") { mp.shadingModel = 2; mp.hasCel = true; }
                    else { mp.shadingModel = 0; }
                } else if (field == "pbrSpecular" && readNumber(s, i, fv)) mp.pbrSpecular = clampf(fv, 0.0f, 1.0f);
                else if (field == "aoStrength" && readNumber(s, i, fv)) mp.aoStrength = clampf(fv, 0.0f, 1.0f);
                else if (field == "clearcoat" && readNumber(s, i, fv)) mp.clearcoat = clampf(fv, 0.0f, 1.0f);
                else if (field == "hasCel" && readBool(s, i, bv)) mp.hasCel = bv;
                else if (field == "celBands" && readNumber(s, i, fv)) mp.celBands = clampf(fv, 2.0f, 6.0f);
                else if (field == "celSmoothness" && readNumber(s, i, fv)) mp.celSmoothness = clampf(fv, 0.01f, 0.45f);
                else if (field == "celRim" && readNumber(s, i, fv)) mp.celRimStrength = clampf(fv, 0.0f, 1.5f);
                else if (field == "celOutline" && readNumber(s, i, fv)) mp.outlineStrength = clampf(fv, 0.0f, 1.5f);
                else if (field == "celShadowTint" && readFloat3(s, i, mp.celShadowTint)) {
                } else if (field == "celRimColor" && readFloat3(s, i, mp.celRimColor)) {
                } else if (field == "celOutlineColor" && readFloat3(s, i, mp.celOutlineColor)) {
                } else if (field == "alphaMode" && readString(s, i, sv)) mp.alphaMode = parseAlphaMode(sv);
                else if (field == "minOpacity" && readNumber(s, i, fv)) mp.minOpacity = clampf(fv, 0.05f, 1.0f);
                else if (field == "wholeBodyOpacity" && readNumber(s, i, fv)) mp.wholeBodyOpacity = clampf(fv, 0.05f, 1.0f);
                else if (field == "alphaCutoff" && readNumber(s, i, fv)) mp.alphaCutoff = clampf(fv, 0.05f, 0.95f);
                else if (field == "maskPath" && readString(s, i, sv)) mp.maskPath = std::move(sv);
                else if (field == "emissivePath" && readString(s, i, sv)) mp.emissivePath = std::move(sv);
                else if (field == "rampPath" && readString(s, i, sv)) mp.rampPath = std::move(sv);
                else skipValue(s, i);

                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            if (mp.hasCel && mp.shadingModel == 0) mp.shadingModel = 1;
            out.push_back(std::move(mp));
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    return out;
}

bool buildPedRegion(
    const MaterialProfile& profile,
    float headU, float headV,
    float feetU, float feetV,
    float depthMeters,
    ViceCelPedRegion& out) {
    if (!std::isfinite(headU) || !std::isfinite(headV) || !std::isfinite(feetU) || !std::isfinite(feetV)) return false;
    const float vTop = std::min(headV, feetV);
    const float vBot = std::max(headV, feetV);
    const float h = std::max(0.04f, vBot - vTop);
    const float padV = h * 0.14f;
    const float halfW = clampf(h * 0.36f, 0.03f, 0.42f);
    const float midU = 0.5f * (headU + feetU);

    const float u0 = clampf(midU - halfW, 0.0f, 1.0f);
    const float u1 = clampf(midU + halfW, 0.0f, 1.0f);
    const float v0 = clampf(vTop - padV, 0.0f, 1.0f);
    const float v1 = clampf(vBot + padV * 0.5f, 0.0f, 1.0f);
    if (u1 - u0 < 0.01f || v1 - v0 < 0.01f) return false;

    out = {};
    out.size = sizeof(ViceCelPedRegion);
    out.modelKey = profile.modelKey;
    out.uMin = u0;
    out.vMin = v0;
    out.uMax = u1;
    out.vMax = v1;
    out.depthMeters = clampf(depthMeters, 0.25f, 80.0f);
    out.celEnabled = (profile.hasCel || profile.shadingModel == 1 || profile.shadingModel == 2) ? 1 : 0;
    out.celBands = profile.celBands;
    out.celSmoothness = profile.celSmoothness;
    out.celRimStrength = profile.celRimStrength;
    out.outlineStrength = profile.outlineStrength;
    std::memcpy(out.celShadowTint, profile.celShadowTint, sizeof(out.celShadowTint));
    out.sssStrength = profile.hasSss ? profile.sssStrength : 0.0f;
    out.sssRadius = profile.sssRadius;
    std::memcpy(out.sssTint, profile.sssTint, sizeof(out.sssTint));
    out.emissiveBoost = profile.hasEmissive ? clampf(profile.emissiveScale * 0.65f, 0.0f, 3.0f) : 0.0f;
    std::memcpy(out.emissiveTint, profile.emissiveColor, sizeof(out.emissiveTint));
    out.alphaMode = profile.alphaMode;
    out.alphaEdgeSmooth = profile.alphaMode == 1 ? 0.65f : 0.25f;
    std::memcpy(out.rimColor, profile.celRimColor, sizeof(out.rimColor));
    std::memcpy(out.outlineColor, profile.celOutlineColor, sizeof(out.outlineColor));
    out.pbrSpecular = clampf(profile.pbrSpecular, 0.0f, 1.0f);
    out.clearcoat = clampf(profile.clearcoat, 0.0f, 1.0f);
    out.shadingModel = std::clamp(profile.shadingModel, 0, 2);
    if (out.celEnabled && out.shadingModel == 0) out.shadingModel = 1;
    return true;
}

bool buildPartialPedRegion(
    const MaterialProfile& profile,
    bool hasHead, float headU, float headV,
    bool hasTorso, float torsoU, float torsoV,
    bool hasFeet, float feetU, float feetV,
    float depthMeters,
    float charHeightMeters,
    float fovDeg,
    ViceCelPedRegion& outRegion) {
    if (!hasHead && !hasTorso && !hasFeet) return false;
    const float dist = std::max(0.45f, depthMeters);
    const float heightM = clampf(charHeightMeters > 0.25f ? charHeightMeters : 1.82f, 0.35f, 12.0f);
    const float fovRad = clampf(fovDeg, 25.0f, 110.0f) * (kPi / 180.0f);
    const float projSpanV = clampf(heightM / std::max(0.15f, 2.0f * dist * std::tan(fovRad * 0.5f)), 0.05f, 1.45f);

    float estHeadU = headU, estHeadV = headV;
    float estFeetU = feetU, estFeetV = feetV;

    if (hasHead && hasFeet) {
        // Full ped is visible: use exact bone projections.
    } else if (hasHead && hasTorso) {
        // Over-the-shoulder / aiming / vehicle: feet are below screen edge.
        const float upperSpan = std::max(projSpanV * 0.38f, std::fabs(torsoV - headV));
        estFeetU = torsoU;
        estFeetV = headV + std::max(projSpanV, upperSpan * 2.15f);
    } else if (hasHead) {
        estFeetU = headU;
        estFeetV = headV + projSpanV;
    } else if (hasTorso && hasFeet) {
        const float lowerSpan = std::max(projSpanV * 0.45f, std::fabs(feetV - torsoV));
        estHeadU = torsoU;
        estHeadV = feetV - std::max(projSpanV, lowerSpan * 2.0f);
    } else if (hasTorso) {
        estHeadU = torsoU;
        estHeadV = torsoV - projSpanV * 0.48f;
        estFeetU = torsoU;
        estFeetV = torsoV + projSpanV * 0.52f;
    } else {
        // Only feet visible.
        estHeadU = feetU;
        estHeadV = feetV - projSpanV;
    }

    return buildPedRegion(profile, estHeadU, estHeadV, estFeetU, estFeetV, dist, outRegion);
}

ConstantsGPU packConstants(
    const ViceCelConfig& rawCfg,
    const std::vector<ViceCelPedRegion>& regions,
    int width,
    int height,
    bool isLinearTarget) {
    return packConstantsEx(
        rawCfg, regions, width, height,
        isLinearTarget ? ColorSpaceMode::Linear : ColorSpaceMode::Srgb,
        false, 0.0f);
}

ConstantsGPU packConstantsEx(
    const ViceCelConfig& rawCfg,
    const std::vector<ViceCelPedRegion>& regions,
    int width,
    int height,
    ColorSpaceMode colorSpace,
    bool useToonRampLut,
    float timeSec) {
    ViceCelConfig c = rawCfg;
    sanitizeConfig(c);

    ConstantsGPU gpu{};
    const float w = static_cast<float>(std::max(1, width));
    const float h = static_cast<float>(std::max(1, height));
    gpu.screenSize[0] = w;
    gpu.screenSize[1] = h;
    gpu.screenSize[2] = 1.0f / w;
    gpu.screenSize[3] = 1.0f / h;

    const int n = static_cast<int>(std::min<size_t>(regions.size(), VICECEL_MAX_PED_REGIONS));
    gpu.globalFlags[0] = c.enabled ? 1.0f : 0.0f;
    gpu.globalFlags[1] = c.globalWorldCel ? 1.0f : 0.0f;
    gpu.globalFlags[2] = static_cast<float>(n);
    gpu.globalFlags[3] = static_cast<float>(static_cast<int>(colorSpace));

    gpu.celParams[0] = c.celBands;
    gpu.celParams[1] = c.celSmoothness;
    gpu.celParams[2] = c.celRimStrength;
    gpu.celParams[3] = c.outlineStrength;

    gpu.celShadowTint[0] = c.celShadowTint[0];
    gpu.celShadowTint[1] = c.celShadowTint[1];
    gpu.celShadowTint[2] = c.celShadowTint[2];
    gpu.celShadowTint[3] = c.outlineThreshold;

    gpu.celRimColor[0] = c.celRimColor[0];
    gpu.celRimColor[1] = c.celRimColor[1];
    gpu.celRimColor[2] = c.celRimColor[2];
    gpu.celRimColor[3] = c.sssStrength;

    gpu.outlineColor[0] = c.outlineColor[0];
    gpu.outlineColor[1] = c.outlineColor[1];
    gpu.outlineColor[2] = c.outlineColor[2];
    gpu.outlineColor[3] = c.sssRadius;

    gpu.sssTint[0] = c.sssTint[0];
    gpu.sssTint[1] = c.sssTint[1];
    gpu.sssTint[2] = c.sssTint[2];
    gpu.sssTint[3] = c.emissiveBoost;

    gpu.extra[0] = c.emissiveThreshold;
    gpu.extra[1] = c.alphaEdgeSmooth;
    gpu.extra[2] = useToonRampLut ? 1.0f : 0.0f;
    gpu.extra[3] = timeSec;

    for (int i = 0; i < n; ++i) {
        const ViceCelPedRegion& r = regions[static_cast<size_t>(i)];
        PedRegionGPU& dst = gpu.regions[i];
        const bool hasExt = (r.size == 0u || r.size >= sizeof(ViceCelPedRegion));

        dst.rect[0] = clampf(r.uMin, 0.0f, 1.0f);
        dst.rect[1] = clampf(r.vMin, 0.0f, 1.0f);
        dst.rect[2] = clampf(r.uMax, 0.0f, 1.0f);
        dst.rect[3] = clampf(r.vMax, 0.0f, 1.0f);

        const int sm = hasExt ? std::clamp(r.shadingModel, 0, 2) : (r.celEnabled ? 1 : 0);
        dst.celParams[0] = (r.celEnabled || sm == 1 || sm == 2) ? (sm == 2 ? 2.0f : 1.0f) : 0.0f;
        dst.celParams[1] = clampf(r.celBands, 2.0f, 6.0f);
        dst.celParams[2] = clampf(r.celSmoothness, 0.01f, 0.45f);
        dst.celParams[3] = clampf(r.celRimStrength, 0.0f, 1.5f);

        dst.shadowOutline[0] = clampf(r.celShadowTint[0], 0.2f, 1.2f);
        dst.shadowOutline[1] = clampf(r.celShadowTint[1], 0.2f, 1.2f);
        dst.shadowOutline[2] = clampf(r.celShadowTint[2], 0.2f, 1.2f);
        dst.shadowOutline[3] = clampf(r.outlineStrength, 0.0f, 1.5f);

        dst.sssParams[0] = clampf(r.sssTint[0], 0.0f, 1.5f);
        dst.sssParams[1] = clampf(r.sssTint[1], 0.0f, 1.5f);
        dst.sssParams[2] = clampf(r.sssTint[2], 0.0f, 1.5f);
        dst.sssParams[3] = clampf(r.sssStrength, 0.0f, 1.5f);

        dst.emissiveParams[0] = clampf(r.emissiveTint[0], 0.0f, 2.0f);
        dst.emissiveParams[1] = clampf(r.emissiveTint[1], 0.0f, 2.0f);
        dst.emissiveParams[2] = clampf(r.emissiveTint[2], 0.0f, 2.0f);
        dst.emissiveParams[3] = clampf(r.emissiveBoost, 0.0f, 3.0f);

        dst.extraParams[0] = clampf(r.depthMeters, 0.25f, 80.0f);
        dst.extraParams[1] = clampf(r.sssRadius, 0.1f, 2.0f);
        dst.extraParams[2] = static_cast<float>(std::clamp(r.alphaMode, 0, 2));
        dst.extraParams[3] = clampf(r.alphaEdgeSmooth, 0.0f, 1.0f);

        if (hasExt) {
            const float rimSum = r.rimColor[0] + r.rimColor[1] + r.rimColor[2];
            dst.rimAndSpec[0] = rimSum > 1e-4f ? clampf(r.rimColor[0], 0.0f, 2.0f) : c.celRimColor[0];
            dst.rimAndSpec[1] = rimSum > 1e-4f ? clampf(r.rimColor[1], 0.0f, 2.0f) : c.celRimColor[1];
            dst.rimAndSpec[2] = rimSum > 1e-4f ? clampf(r.rimColor[2], 0.0f, 2.0f) : c.celRimColor[2];
            dst.rimAndSpec[3] = clampf(r.pbrSpecular, 0.0f, 1.0f);

            dst.outlineAndCoat[0] = clampf(r.outlineColor[0], 0.0f, 1.0f);
            dst.outlineAndCoat[1] = clampf(r.outlineColor[1], 0.0f, 1.0f);
            dst.outlineAndCoat[2] = clampf(r.outlineColor[2], 0.0f, 1.0f);
            dst.outlineAndCoat[3] = clampf(r.clearcoat, 0.0f, 1.0f);
        } else {
            dst.rimAndSpec[0] = c.celRimColor[0];
            dst.rimAndSpec[1] = c.celRimColor[1];
            dst.rimAndSpec[2] = c.celRimColor[2];
            dst.rimAndSpec[3] = 0.0f;

            dst.outlineAndCoat[0] = c.outlineColor[0];
            dst.outlineAndCoat[1] = c.outlineColor[1];
            dst.outlineAndCoat[2] = c.outlineColor[2];
            dst.outlineAndCoat[3] = 0.0f;
        }
    }
    return gpu;
}

bool verifyCoreApi(const ViceCelApi* api, std::string* reason) {
    if (!api) {
        if (reason) *reason = "ViceCel.asi (Cel Shading Core mod) is missing. Install ViceCel.asi in mods\\ before launching GTA VI.";
        return false;
    }
    if (api->apiVersion < VICECEL_API_VERSION_1) {
        if (reason) *reason = "ViceCel.asi is outdated (API version mismatch). Update ViceCel.asi before launching GTA VI.";
        return false;
    }
    if (!api->isReady || !api->setConfig || !api->getConfig || !api->beginPedFrame || !api->submitPedRegion || !api->endPedFrame || !api->getStatus) {
        if (reason) *reason = "ViceCel.asi exports an incomplete Core API table.";
        return false;
    }
    return true;
}

}  // namespace vicecel
