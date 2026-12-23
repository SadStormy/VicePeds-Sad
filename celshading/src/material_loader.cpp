#include "material_loader.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#ifndef VP_UNIT_TEST
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include "../../materials/include/vicematerials_api.h"
#include "../../materials/src/character_reader.h"
#endif

namespace vicecel {

namespace {

constexpr uint64_t kJasonKey = 0xFBF1DAE41545B75Dull;
constexpr uint64_t kLuciaKey = 0x6B13B6B43F959856ull;

float clamp01(float v) { return std::max(0.0f, std::min(1.0f, v)); }

float smoothstepf(float edge0, float edge1, float x) {
    const float t = clamp01((x - edge0) / std::max(1e-5f, edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

#ifndef VP_UNIT_TEST
std::string readWholeFileW(const std::wstring& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::wstring widenUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

bool fileExistsW(const std::wstring& path) {
    if (path.empty()) return false;
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

uint64_t fileWriteTimeW(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    const uint64_t t = (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
                       static_cast<uint64_t>(data.ftLastWriteTime.dwLowDateTime);
    const uint64_t sz = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) |
                        static_cast<uint64_t>(data.nFileSizeLow);
    return t ^ (sz * 0x9E3779B97F4A7C15ull);
}

// Decodes a PNG/JPG/BMP image into tightly packed RGBA8 using Windows Imaging Component (WIC).
bool decodeImageWic(const std::wstring& path, LoadedImageRGBA& out) {
    out = {};
    if (!fileExistsW(path)) return false;

    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool didInitCom = SUCCEEDED(coHr);

    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;

    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr) && factory) {
        hr = factory->CreateDecoderFromFilename(
            path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder);
    }
    if (SUCCEEDED(hr) && decoder) {
        hr = decoder->GetFrame(0, &frame);
    }
    if (SUCCEEDED(hr) && frame) {
        hr = factory->CreateFormatConverter(&conv);
    }
    if (SUCCEEDED(hr) && conv) {
        hr = conv->Initialize(
            frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
    }
    if (SUCCEEDED(hr) && conv) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(conv->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 4096 && h <= 4096) {
            out.width = w;
            out.height = h;
            out.rgba.resize(static_cast<size_t>(w) * h * 4u);
            const UINT stride = w * 4u;
            if (SUCCEEDED(conv->CopyPixels(nullptr, stride, static_cast<UINT>(out.rgba.size()), out.rgba.data()))) {
                ok = true;
            }
        }
    }

    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    if (didInitCom) CoUninitialize();

    if (!ok) out = {};
    return ok;
}
#endif

}  // namespace

MaterialLoader::MaterialLoader() {
    toonRamp_ = generateDefaultToonRamp();
    lutRevision_ = 1;
}

LoadedImageRGBA MaterialLoader::generateDefaultToonRamp() {
    LoadedImageRGBA img;
    img.width = 256;
    img.height = 4;
    img.rgba.resize(static_cast<size_t>(img.width) * img.height * 4u);
    img.sourcePath = "<procedural_anime_ramp>";

    // Row 0: 2 bands (Manga Ink), Row 1: 3 bands (Anime Crisp),
    // Row 2: 4 bands (Anime Soft), Row 3: 5 bands (Painterly Toon).
    constexpr float kBands[4] = {2.0f, 3.0f, 4.0f, 5.0f};
    constexpr float kSoft[4] = {0.035f, 0.065f, 0.11f, 0.15f};
    constexpr float kShadowLift[4] = {0.10f, 0.14f, 0.16f, 0.18f};

    for (uint32_t row = 0; row < 4; ++row) {
        const float bands = kBands[row];
        const float soft = kSoft[row];
        const float lift = kShadowLift[row];
        for (uint32_t x = 0; x < 256; ++x) {
            const float u = static_cast<float>(x) / 255.0f;
            const float scaled = u * bands;
            const float idx = std::floor(scaled);
            const float frac = scaled - idx;
            const float stepped = (idx + smoothstepf(0.5f - soft, 0.5f + soft, frac)) / bands;
            const float toonY = clamp01(stepped * (1.0f - lift) + u * lift);
            const float shadowW = 1.0f - smoothstepf(0.18f, 0.62f, toonY);
            const float specPop = smoothstepf(0.79f, 0.87f, u);

            const size_t o = (static_cast<size_t>(row) * 256u + x) * 4u;
            img.rgba[o + 0] = static_cast<uint8_t>(std::lround(toonY * 255.0f));    // R = quantized diffuse luma
            img.rgba[o + 1] = static_cast<uint8_t>(std::lround(shadowW * 255.0f));  // G = anime shadow tint weight
            img.rgba[o + 2] = static_cast<uint8_t>(std::lround(specPop * 255.0f));  // B = stepped specular pop mask
            img.rgba[o + 3] = 255u;
        }
    }
    return img;
}

std::vector<MaterialProfile> MaterialLoader::mergeJsonSources(
    const std::vector<std::pair<std::string, std::string>>& taggedJsonSources) {
    std::vector<MaterialProfile> merged;
    for (const auto& entry : taggedJsonSources) {
        const std::string& tag = entry.first;
        const std::string& text = entry.second;
        if (text.empty()) continue;
        auto parsed = parseMaterialsJson(text);
        for (auto& prof : parsed) {
            prof.sourceTag = tag;
            bool replaced = false;
            for (auto& existing : merged) {
                const bool sameKey = (prof.modelKey != 0 && existing.modelKey == prof.modelKey) ||
                                     (!prof.key.empty() && existing.key == prof.key);
                if (sameKey) {
                    existing = prof;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) merged.push_back(std::move(prof));
        }
    }
    return merged;
}

void MaterialLoader::setDirectories(const std::wstring& modsDir, const std::wstring& shaderDir) {
    std::lock_guard<std::mutex> lock(mu_);
    modsDir_ = modsDir;
    shaderDir_ = shaderDir;
}

void MaterialLoader::setLogCallback(LogCallback cb) {
    std::lock_guard<std::mutex> lock(mu_);
    logCb_ = cb;
}

uint64_t MaterialLoader::computeFileStamp(const std::wstring& path) const {
#ifndef VP_UNIT_TEST
    return fileWriteTimeW(path);
#else
    (void)path;
    return 0;
#endif
}

uint64_t MaterialLoader::computeWatchedMaterialsStamp() const {
#ifndef VP_UNIT_TEST
    if (modsDir_.empty()) return 0;
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(fileWriteTimeW(modsDir_ + L"\\Custom Characters\\loader\\materials.json"));
    mix(fileWriteTimeW(modsDir_ + L"\\VicePeds.materials.json"));
    {
        const std::wstring customDir = modsDir_ + L"\\Custom Characters";
        WIN32_FIND_DATAW fd{};
        const HANDLE find = FindFirstFileW((customDir + L"\\*.character").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                    mix(fileWriteTimeW(customDir + L"\\" + fd.cFileName));
                }
            } while (FindNextFileW(find, &fd));
            FindClose(find);
        }
    }
    if (!shaderDir_.empty()) {
        WIN32_FIND_DATAW fd{};
        const HANDLE find = FindFirstFileW((shaderDir_ + L"\\materials\\*.json").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                    mix(fileWriteTimeW(shaderDir_ + L"\\materials\\" + fd.cFileName));
                }
            } while (FindNextFileW(find, &fd));
            FindClose(find);
        }
    }
    return h;
#else
    return 0;
#endif
}

int MaterialLoader::reload() {
#ifndef VP_UNIT_TEST
    std::wstring modsDir, shaderDir;
    {
        std::lock_guard<std::mutex> lock(mu_);
        modsDir = modsDir_;
        shaderDir = shaderDir_;
    }

    std::vector<std::pair<std::string, std::string>> sources;
    int embeddedTex = 0;

    // 1. Lowest priority: extracted loader/materials.json fallback
    if (!modsDir.empty()) {
        const std::string loaderJson = readWholeFileW(modsDir + L"\\Custom Characters\\loader\\materials.json");
        if (!loaderJson.empty()) sources.emplace_back("loader/materials.json", loaderJson);
    }

    // 2. Primary authoritative source for Custom Characters: direct .character headers via ViceMaterials.dll
    //    (or built-in GTA6CHAR reader fallback when ViceMaterials.dll is not loaded).
    bool usedMaterialsDll = false;
    if (HMODULE vmMod = GetModuleHandleW(L"ViceMaterials.dll")) {
        if (const auto getter = reinterpret_cast<ViceMaterialsGetApiFn>(GetProcAddress(vmMod, "ViceMaterials_GetApi"))) {
            if (const ViceMaterialsApi* api = getter(); api && api->apiVersion >= VICEMATERIALS_API_VERSION && api->getCharacterConfigJson) {
                if (!modsDir.empty() && api->setModsDir) api->setModsDir(modsDir.c_str());
                if (api->reload) api->reload();
                const uint32_t need = api->getCharacterConfigJson(0, VICE_CONFIG_MATERIALS, nullptr, 0);
                if (need > 0) {
                    std::string merged(static_cast<size_t>(need) + 1u, '\0');
                    api->getCharacterConfigJson(0, VICE_CONFIG_MATERIALS, merged.data(), need + 1u);
                    merged.resize(need);
                    sources.emplace_back("ViceMaterials.dll(.character)", std::move(merged));
                }
                if (api->getDiagnostics) {
                    ViceMaterialsDiagnostics d{};
                    d.size = sizeof(d);
                    api->getDiagnostics(&d);
                    embeddedTex += d.embeddedTexturesAvailable;
                }
                usedMaterialsDll = true;
            }
        }
    }
    if (!usedMaterialsDll && !modsDir.empty()) {
        const std::wstring customDir = modsDir + L"\\Custom Characters";
        WIN32_FIND_DATAW fd{};
        const HANDLE find = FindFirstFileW((customDir + L"\\*.character").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {
            std::string directMap = "{";
            bool first = true;
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                char fnUtf8[MAX_PATH * 3 + 1]{};
                WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, fnUtf8, static_cast<int>(sizeof(fnUtf8)), nullptr, nullptr);
                vicematerials::CharacterRecord rec{};
                if (vicematerials::readCharacterFileW(customDir + L"\\" + fd.cFileName, fnUtf8, rec, nullptr)) {
                    if (rec.parts.count("matmask") > 0) ++embeddedTex;
                    if (rec.parts.count("emissive") > 0) ++embeddedTex;
                    if (rec.hasMaterials && !rec.materialsJson.empty()) {
                        if (!first) directMap.push_back(',');
                        first = false;
                        directMap += "\"" + rec.keyHex + "\":" + rec.materialsJson;
                    }
                }
            } while (FindNextFileW(find, &fd));
            FindClose(find);
            directMap.push_back('}');
            if (!first) sources.emplace_back("direct:.character", std::move(directMap));
        }
    }

    // 3. Story-slot replacements (Jason / Lucia)
    if (!modsDir.empty()) {
        const std::string storyJson = readWholeFileW(modsDir + L"\\VicePeds.materials.json");
        if (!storyJson.empty()) sources.emplace_back("VicePeds.materials.json", storyJson);
    }

    // 4. Highest priority: user drop-in overrides under mods\ViceCel\materials\*.json
    if (!shaderDir.empty()) {
        WIN32_FIND_DATAW fd{};
        const HANDLE find = FindFirstFileW((shaderDir + L"\\materials\\*.json").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                    const std::wstring full = shaderDir + L"\\materials\\" + fd.cFileName;
                    const std::string txt = readWholeFileW(full);
                    if (!txt.empty()) sources.emplace_back("ViceCel/materials", txt);
                }
            } while (FindNextFileW(find, &fd));
            FindClose(find);
        }
    }

    std::vector<MaterialProfile> merged = mergeJsonSources(sources);

    // Count & validate any referenced per-character mask/emissive PNG assets on disk (plus embedded .character maps).
    int verifiedTex = embeddedTex;
    for (const auto& p : merged) {
        for (const std::string& rel : {p.maskPath, p.emissivePath}) {
            if (rel.empty()) continue;
            const std::wstring wrel = widenUtf8(rel);
            const std::wstring full = (!modsDir.empty() && wrel.size() > 1 && wrel[1] != L':')
                ? (modsDir + L"\\" + wrel)
                : wrel;
            if (fileExistsW(full)) ++verifiedTex;
        }
    }

    // Load optional user-authored 256x4 Toon Ramp LUT (mods\ViceCel\toon_ramp.png) via WIC, else procedural default.
    LoadedImageRGBA ramp;
    bool customLut = false;
    if (!shaderDir.empty()) {
        const std::wstring rampPath = shaderDir + L"\\toon_ramp.png";
        if (decodeImageWic(rampPath, ramp)) {
            ramp.sourcePath = "ViceCel/toon_ramp.png";
            customLut = true;
        }
    }
    if (!ramp.valid()) {
        ramp = generateDefaultToonRamp();
    }

    const uint64_t matStamp = computeWatchedMaterialsStamp();
    const uint64_t lutStamp = shaderDir.empty() ? 0 : computeFileStamp(shaderDir + L"\\toon_ramp.png");
    const uint64_t shdStamp = shaderDir.empty() ? 0 : computeFileStamp(shaderDir + L"\\cel_core.hlsl");

    LogCallback cb = nullptr;
    int count = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        profiles_ = std::move(merged);
        toonRamp_ = std::move(ramp);
        verifiedTextures_ = verifiedTex;
        customLutLoaded_ = customLut;
        ++lutRevision_;
        if (shdStamp != lastShaderStamp_) ++shaderRevision_;
        lastMaterialsStamp_ = matStamp;
        lastLutStamp_ = lutStamp;
        lastShaderStamp_ = shdStamp;
        count = static_cast<int>(profiles_.size());
        cb = logCb_;
    }

    if (cb) {
        char buf[192];
        std::snprintf(
            buf, sizeof(buf),
            "ViceCel: MaterialLoader ready (%d profile(s), %d character map(s), toon LUT=%s)",
            count, verifiedTex, customLut ? "custom toon_ramp.png" : "procedural 256x4");
        cb(buf);
    }
    return count;
#else
    return static_cast<int>(profiles_.size());
#endif
}

bool MaterialLoader::checkHotReload() {
#ifndef VP_UNIT_TEST
    std::wstring shaderDir;
    uint64_t prevMat = 0, prevLut = 0, prevShd = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        shaderDir = shaderDir_;
        prevMat = lastMaterialsStamp_;
        prevLut = lastLutStamp_;
        prevShd = lastShaderStamp_;
    }
    const uint64_t nowMat = computeWatchedMaterialsStamp();
    const uint64_t nowLut = shaderDir.empty() ? 0 : computeFileStamp(shaderDir + L"\\toon_ramp.png");
    const uint64_t nowShd = shaderDir.empty() ? 0 : computeFileStamp(shaderDir + L"\\cel_core.hlsl");
    if (nowMat != prevMat || nowLut != prevLut || nowShd != prevShd) {
        reload();
        return true;
    }
#endif
    return false;
}

bool MaterialLoader::findProfile(uint64_t modelKey, MaterialProfile& outProfile) const {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto& p : profiles_) {
        if (p.modelKey && p.modelKey == modelKey) {
            outProfile = p;
            return true;
        }
    }
    if (modelKey == kJasonKey) {
        for (const auto& p : profiles_) {
            if (p.key == "jason") {
                outProfile = p;
                return true;
            }
        }
    }
    if (modelKey == kLuciaKey) {
        for (const auto& p : profiles_) {
            if (p.key == "lucia") {
                outProfile = p;
                return true;
            }
        }
    }
    return false;
}

LoadedImageRGBA MaterialLoader::copyToonRamp(uint64_t* outRevision) const {
    std::lock_guard<std::mutex> lock(mu_);
    if (outRevision) *outRevision = lutRevision_;
    return toonRamp_;
}

MaterialLoaderStats MaterialLoader::stats() const {
    std::lock_guard<std::mutex> lock(mu_);
    MaterialLoaderStats s{};
    s.loadedProfiles = static_cast<int>(profiles_.size());
    s.verifiedTextures = verifiedTextures_;
    s.lutRevision = lutRevision_;
    s.shaderRevision = shaderRevision_;
    s.customLutLoaded = customLutLoaded_;
    return s;
}

}  // namespace vicecel
