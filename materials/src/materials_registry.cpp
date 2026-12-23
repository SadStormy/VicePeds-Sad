#include "materials_registry.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#ifndef _WIN32
#include <filesystem>
#else
#include <windows.h>
#ifndef VP_UNIT_TEST
#include <objbase.h>
#include <wincodec.h>
#endif
#endif

namespace vicematerials {

namespace {

constexpr uint64_t kJasonKey = 0xFBF1DAE41545B75Dull;
constexpr uint64_t kLuciaKey = 0x6B13B6B43F959856ull;
constexpr size_t kMaxDecodedTexCache = 16;

void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

bool readJsonString(const std::string& s, size_t& i, std::string& out) {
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

bool skipJsonStringRaw(const std::string& s, size_t& i) {
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    while (i < s.size()) {
        if (s[i] == '\\') i += (i + 1 < s.size()) ? 2 : 1;
        else if (s[i] == '"') { ++i; return true; }
        else ++i;
    }
    return false;
}

bool captureJsonValueRaw(const std::string& s, size_t& i, std::string& outRaw) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    const size_t start = i;
    if (s[i] == '"') {
        if (!skipJsonStringRaw(s, i)) return false;
        outRaw = s.substr(start, i - start);
        return true;
    }
    if (s[i] == '{' || s[i] == '[') {
        int depth = 0;
        while (i < s.size()) {
            if (s[i] == '"') {
                if (!skipJsonStringRaw(s, i)) return false;
                continue;
            }
            if (s[i] == '{' || s[i] == '[') ++depth;
            else if (s[i] == '}' || s[i] == ']') {
                if (--depth == 0) {
                    ++i;
                    outRaw = s.substr(start, i - start);
                    return true;
                }
                if (depth < 0) return false;
            }
            ++i;
        }
        return false;
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' &&
           s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') {
        ++i;
    }
    if (i == start) return false;
    outRaw = s.substr(start, i - start);
    return true;
}

std::string jsonEscapeKey(const std::string& key) {
    std::string out = "\"";
    for (char c : key) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

#ifdef _WIN32
std::string narrowUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring widenUtf8(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string readWholeFileW(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    std::string out;
    char buf[8192];
    DWORD got = 0;
    while (out.size() < (16u << 20) && ReadFile(f, buf, static_cast<DWORD>(sizeof(buf)), &got, nullptr) && got > 0) {
        out.append(buf, got);
    }
    CloseHandle(f);
    return out;
}

uint64_t fileStampW(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return 0;
    const uint64_t t = (static_cast<uint64_t>(d.ftLastWriteTime.dwHighDateTime) << 32) |
                       static_cast<uint64_t>(d.ftLastWriteTime.dwLowDateTime);
    const uint64_t sz = (static_cast<uint64_t>(d.nFileSizeHigh) << 32) |
                        static_cast<uint64_t>(d.nFileSizeLow);
    return t ^ (sz * 0x9E3779B97F4A7C15ull);
}

#ifndef VP_UNIT_TEST
bool decodePngMemoryWic(const uint8_t* bytes, size_t len, uint32_t& outW, uint32_t& outH, std::vector<uint8_t>* outRgba) {
    if (!bytes || len < 8 || len > (32u << 20)) return false;
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool didInit = SUCCEEDED(coHr);

    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;

    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr) && factory) hr = factory->CreateStream(&stream);
    if (SUCCEEDED(hr) && stream) {
        hr = stream->InitializeFromMemory(const_cast<BYTE*>(bytes), static_cast<DWORD>(len));
    }
    if (SUCCEEDED(hr) && stream) {
        hr = factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder);
    }
    if (SUCCEEDED(hr) && decoder) hr = decoder->GetFrame(0, &frame);
    if (SUCCEEDED(hr) && frame) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(frame->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 4096 && h <= 4096) {
            outW = w;
            outH = h;
            if (!outRgba) {
                ok = true;
            } else {
                hr = factory->CreateFormatConverter(&conv);
                if (SUCCEEDED(hr) && conv) {
                    hr = conv->Initialize(
                        frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
                }
                if (SUCCEEDED(hr) && conv) {
                    outRgba->resize(static_cast<size_t>(w) * h * 4u);
                    if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4u, static_cast<UINT>(outRgba->size()), outRgba->data()))) {
                        ok = true;
                    } else {
                        outRgba->clear();
                    }
                }
            }
        }
    }

    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (didInit) CoUninitialize();
    return ok;
}
#endif
#else
std::string readWholeFileUtf8(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool endsWithIcase(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) return false;
    const size_t off = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[off + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

uint64_t fileStampUtf8(const std::string& path) {
    std::error_code ec;
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec) return 0;
    const auto wt = std::filesystem::last_write_time(path, ec);
    if (ec) return sz;
    const uint64_t ticks = static_cast<uint64_t>(wt.time_since_epoch().count());
    return ticks ^ (static_cast<uint64_t>(sz) * 0x9E3779B97F4A7C15ull);
}
#endif

#if !defined(_WIN32) || defined(VP_UNIT_TEST)
// Portable PNG header IHDR dimension inspector (used when WIC is unavailable, e.g., unit tests).
bool inspectPngDimensions(const uint8_t* bytes, size_t len, uint32_t& outW, uint32_t& outH) {
    static const uint8_t kSig[8] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    if (!bytes || len < 24 || std::memcmp(bytes, kSig, 8) != 0) return false;
    if (std::memcmp(bytes + 12, "IHDR", 4) != 0) return false;
    const uint32_t w = (static_cast<uint32_t>(bytes[16]) << 24) | (static_cast<uint32_t>(bytes[17]) << 16) |
                       (static_cast<uint32_t>(bytes[18]) << 8) | static_cast<uint32_t>(bytes[19]);
    const uint32_t h = (static_cast<uint32_t>(bytes[20]) << 24) | (static_cast<uint32_t>(bytes[21]) << 16) |
                       (static_cast<uint32_t>(bytes[22]) << 8) | static_cast<uint32_t>(bytes[23]);
    if (w == 0 || h == 0 || w > 8192 || h > 8192) return false;
    outW = w;
    outH = h;
    return true;
}
#endif

}  // namespace

void MaterialsRegistry::setModsDir(const std::wstring& modsDir) {
    std::lock_guard<std::mutex> lock(mu_);
    modsDirW_ = modsDir;
#ifdef _WIN32
    modsDirUtf8_ = narrowUtf8(modsDir);
#endif
}

void MaterialsRegistry::setModsDirUtf8(const std::string& modsDirUtf8) {
    std::lock_guard<std::mutex> lock(mu_);
    modsDirUtf8_ = modsDirUtf8;
#ifdef _WIN32
    modsDirW_ = widenUtf8(modsDirUtf8);
#endif
}

void MaterialsRegistry::setLogCallback(LogCallback cb) {
    std::lock_guard<std::mutex> lock(mu_);
    logCb_ = cb;
}

void MaterialsRegistry::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    characters_.clear();
    materials_.clear();
    for (auto& m : sectionJson_) m.clear();
    storyIk_.clear();
    storyRig_.clear();
    texCache_.clear();
    scannedCharFiles_ = 0;
    embeddedTexCount_ = 0;
    lastError_.clear();
}

void MaterialsRegistry::upsertMaterialLocked(const ParsedMaterialSummary& mp, bool overwriteExisting) {
    for (auto& existing : materials_) {
        const bool same = (mp.modelKey != 0 && existing.modelKey == mp.modelKey) ||
                          (!mp.key.empty() && existing.key == mp.key);
        if (same) {
            if (overwriteExisting) {
                const bool hadMask = existing.hasEmbeddedMask;
                const bool hadEmis = existing.hasEmbeddedEmissive;
                const std::string oldMaskPath = existing.maskPath;
                const std::string oldEmisPath = existing.emissivePath;
                existing = mp;
                if (!existing.hasEmbeddedMask) existing.hasEmbeddedMask = hadMask;
                if (!existing.hasEmbeddedEmissive) existing.hasEmbeddedEmissive = hadEmis;
                if (existing.maskPath.empty()) existing.maskPath = oldMaskPath;
                if (existing.emissivePath.empty()) existing.emissivePath = oldEmisPath;
            }
            return;
        }
    }
    materials_.push_back(mp);
}

void MaterialsRegistry::upsertSectionLocked(
    ViceConfigSection section,
    const std::string& key,
    const std::string& rawJson,
    bool overwriteExisting) {
    const int idx = static_cast<int>(section);
    if (idx < 0 || idx >= 8 || key.empty() || rawJson.empty()) return;
    auto& bucket = sectionJson_[idx];
    if (overwriteExisting || bucket.find(key) == bucket.end()) {
        bucket[key] = rawJson;
    }
}

void MaterialsRegistry::ingestSectionMapLocked(ViceConfigSection section, const std::string& mapJson, bool overwriteExisting) {
    size_t i = 0;
    skipWs(mapJson, i);
    if (i >= mapJson.size() || mapJson[i] != '{') return;
    ++i;
    while (i < mapJson.size()) {
        skipWs(mapJson, i);
        if (i < mapJson.size() && mapJson[i] == '}') break;
        std::string key;
        if (!readJsonString(mapJson, i, key)) break;
        skipWs(mapJson, i);
        if (i >= mapJson.size() || mapJson[i] != ':') break;
        ++i;
        std::string valRaw;
        if (!captureJsonValueRaw(mapJson, i, valRaw)) break;
        if (!key.empty() && !valRaw.empty()) {
            upsertSectionLocked(section, key, valRaw, overwriteExisting);
            if (section == VICE_CONFIG_FIRSTPERSON && (key == "jason" || key == "lucia")) {
                std::string nestedIk;
                if (extractJsonFieldRaw(valRaw, "ik", nestedIk)) {
                    upsertSectionLocked(VICE_CONFIG_IK, key, nestedIk, false);
                    ParsedIkInfo ik{};
                    parseIkJson(nestedIk, ik);
                    if (ik.present && storyIk_.find(key) == storyIk_.end()) storyIk_[key] = ik;
                }
            }
            if (section == VICE_CONFIG_IK && (key == "jason" || key == "lucia")) {
                ParsedIkInfo ik{};
                parseIkJson(valRaw, ik);
                if (ik.present && (overwriteExisting || storyIk_.find(key) == storyIk_.end())) storyIk_[key] = ik;
            }
            if (section == VICE_CONFIG_RIG && (key == "jason" || key == "lucia")) {
                ParsedRigInfo rig{};
                parseRigJson(valRaw, rig);
                if (overwriteExisting || storyRig_.find(key) == storyRig_.end()) storyRig_[key] = rig;
            }
        }
        skipWs(mapJson, i);
        if (i < mapJson.size() && mapJson[i] == ',') ++i;
    }
}

bool MaterialsRegistry::ingestCharacterRecord(CharacterRecord rec) {
    std::lock_guard<std::mutex> lock(mu_);
    if (rec.modelKey == 0) return false;
    ++scannedCharFiles_;
    if (rec.parts.count("matmask") > 0) ++embeddedTexCount_;
    if (rec.parts.count("emissive") > 0) ++embeddedTexCount_;

    const std::string k = rec.keyHex;
    if (rec.hasMaterials) {
        upsertMaterialLocked(rec.materials, true);
        upsertSectionLocked(VICE_CONFIG_MATERIALS, k, rec.materialsJson, true);
    }
    if (rec.hasPhysics) upsertSectionLocked(VICE_CONFIG_PHYSICS, k, rec.physicsJson, true);
    if (!rec.rigJson.empty()) upsertSectionLocked(VICE_CONFIG_RIG, k, rec.rigJson, true);
    if (rec.hasFacial) upsertSectionLocked(VICE_CONFIG_FACIAL, k, rec.facialJson, true);
    if (rec.hasFirstPerson) upsertSectionLocked(VICE_CONFIG_FIRSTPERSON, k, rec.firstPersonJson, true);
    if (rec.ik.present) upsertSectionLocked(VICE_CONFIG_IK, k, rec.ikJson, true);
    if (!rec.atlasMetaJson.empty()) upsertSectionLocked(VICE_CONFIG_ATLASMETA, k, rec.atlasMetaJson, true);
    if (!rec.fullHeaderJson.empty()) upsertSectionLocked(VICE_CONFIG_FULL_HEADER, k, rec.fullHeaderJson, true);

    bool replaced = false;
    for (auto& existing : characters_) {
        if (existing.modelKey == rec.modelKey) {
            existing = std::move(rec);
            replaced = true;
            break;
        }
    }
    if (!replaced) characters_.push_back(std::move(rec));
    return true;
}

void MaterialsRegistry::mergeMaterialOverlayJson(const std::string& jsonText, const std::string& sourceTag) {
    std::lock_guard<std::mutex> lock(mu_);
    auto list = parseMaterialMapJson(jsonText, sourceTag);
    for (const auto& mp : list) upsertMaterialLocked(mp, true);
    ingestSectionMapLocked(VICE_CONFIG_MATERIALS, jsonText, true);
}

void MaterialsRegistry::mergeSectionOverlayJson(ViceConfigSection section, const std::string& jsonText, bool overwriteExisting) {
    std::lock_guard<std::mutex> lock(mu_);
    ingestSectionMapLocked(section, jsonText, overwriteExisting);
}

uint64_t MaterialsRegistry::computeWatchStampLocked() const {
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
#ifdef _WIN32
    if (modsDirW_.empty()) return 0;
    const std::wstring customDir = modsDirW_ + L"\\Custom Characters";
    const std::wstring loaderDir = customDir + L"\\loader";
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW((customDir + L"\\*.character").c_str(), &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                mix(fileStampW(customDir + L"\\" + fd.cFileName));
            }
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    for (const wchar_t* rel : {
             L"\\materials.json", L"\\physics.json", L"\\facial.json", L"\\firstperson.json", L"\\rig.json", L"\\ik.json"}) {
        mix(fileStampW(loaderDir + rel));
    }
    for (const wchar_t* rel : {
             L"\\VicePeds.materials.json", L"\\VicePeds.physics.json", L"\\VicePeds.facial.json",
             L"\\VicePeds.firstperson.json", L"\\VicePeds.rig.json", L"\\VicePeds.ik.json"}) {
        mix(fileStampW(modsDirW_ + rel));
    }
    const std::wstring overDir = modsDirW_ + L"\\ViceCel\\materials";
    find = FindFirstFileW((overDir + L"\\*.json").c_str(), &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                mix(fileStampW(overDir + L"\\" + fd.cFileName));
            }
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
#else
    if (modsDirUtf8_.empty()) return 0;
    std::error_code ec;
    const std::string customDir = modsDirUtf8_ + "/Custom Characters";
    if (std::filesystem::is_directory(customDir, ec)) {
        std::vector<std::string> names;
        for (const auto& entry : std::filesystem::directory_iterator(customDir, ec)) {
            if (entry.is_regular_file(ec) && endsWithIcase(entry.path().filename().string(), ".character")) {
                names.push_back(entry.path().string());
            }
        }
        std::sort(names.begin(), names.end());
        for (const auto& p : names) mix(fileStampUtf8(p));
    }
    const std::string loaderDir = customDir + "/loader";
    for (const char* rel : {"/materials.json", "/physics.json", "/facial.json", "/firstperson.json", "/rig.json", "/ik.json"}) {
        mix(fileStampUtf8(loaderDir + rel));
    }
    for (const char* rel : {"/VicePeds.materials.json", "/VicePeds.physics.json", "/VicePeds.facial.json",
                            "/VicePeds.firstperson.json", "/VicePeds.rig.json", "/VicePeds.ik.json"}) {
        mix(fileStampUtf8(modsDirUtf8_ + rel));
    }
    const std::string overDir = modsDirUtf8_ + "/ViceCel/materials";
    if (std::filesystem::is_directory(overDir, ec)) {
        std::vector<std::string> names;
        for (const auto& entry : std::filesystem::directory_iterator(overDir, ec)) {
            if (entry.is_regular_file(ec) && endsWithIcase(entry.path().filename().string(), ".json")) {
                names.push_back(entry.path().string());
            }
        }
        std::sort(names.begin(), names.end());
        for (const auto& p : names) mix(fileStampUtf8(p));
    }
#endif
    return h;
}

int MaterialsRegistry::reload() {
    std::wstring modsW;
    std::string modsU8;
    LogCallback cb = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        modsW = modsDirW_;
        modsU8 = modsDirUtf8_;
        cb = logCb_;
    }

    // Build cleanly into a temporary registry state so readers never see partial reloads.
    MaterialsRegistry staging;
    staging.modsDirW_ = modsW;
    staging.modsDirUtf8_ = modsU8;

    int badCount = 0;
    std::string firstErr;

    auto ingestLoaderFallback = [&](const std::string& matTxt, const std::string& physTxt,
                                    const std::string& faceTxt, const std::string& fpTxt,
                                    const std::string& rigTxt, const std::string& ikTxt) {
        if (!matTxt.empty()) {
            for (const auto& mp : parseMaterialMapJson(matTxt, "loader/materials.json")) {
                staging.upsertMaterialLocked(mp, true);
            }
            staging.ingestSectionMapLocked(VICE_CONFIG_MATERIALS, matTxt, true);
        }
        if (!physTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_PHYSICS, physTxt, true);
        if (!faceTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_FACIAL, faceTxt, true);
        if (!fpTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_FIRSTPERSON, fpTxt, true);
        if (!rigTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_RIG, rigTxt, true);
        if (!ikTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_IK, ikTxt, true);
    };

    auto ingestStoryOverlays = [&](const std::string& matTxt, const std::string& physTxt,
                                   const std::string& faceTxt, const std::string& fpTxt,
                                   const std::string& rigTxt, const std::string& ikTxt) {
        if (!matTxt.empty()) {
            for (const auto& mp : parseMaterialMapJson(matTxt, "VicePeds.materials.json")) {
                staging.upsertMaterialLocked(mp, true);
            }
            staging.ingestSectionMapLocked(VICE_CONFIG_MATERIALS, matTxt, true);
        }
        if (!physTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_PHYSICS, physTxt, true);
        if (!faceTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_FACIAL, faceTxt, true);
        if (!fpTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_FIRSTPERSON, fpTxt, true);
        if (!rigTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_RIG, rigTxt, true);
        if (!ikTxt.empty()) staging.ingestSectionMapLocked(VICE_CONFIG_IK, ikTxt, true);
    };

#ifdef _WIN32
    if (!modsW.empty()) {
        const std::wstring customDir = modsW + L"\\Custom Characters";
        const std::wstring loaderDir = customDir + L"\\loader";

        // 1. Lowest priority: extracted loader/*.json fallback
        ingestLoaderFallback(
            readWholeFileW(loaderDir + L"\\materials.json"),
            readWholeFileW(loaderDir + L"\\physics.json"),
            readWholeFileW(loaderDir + L"\\facial.json"),
            readWholeFileW(loaderDir + L"\\firstperson.json"),
            readWholeFileW(loaderDir + L"\\rig.json"),
            readWholeFileW(loaderDir + L"\\ik.json"));

        // 2. Primary authoritative source: direct .character files in mods\Custom Characters\*.character
        std::vector<std::wstring> charFiles;
        WIN32_FIND_DATAW fd{};
        HANDLE find = FindFirstFileW((customDir + L"\\*.character").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                    charFiles.push_back(fd.cFileName);
                }
            } while (FindNextFileW(find, &fd));
            FindClose(find);
        }
        std::sort(charFiles.begin(), charFiles.end());
        for (const auto& fn : charFiles) {
            CharacterRecord rec{};
            std::string err;
            const std::wstring full = customDir + L"\\" + fn;
            if (readCharacterFileW(full, narrowUtf8(fn), rec, &err)) {
                staging.ingestCharacterRecord(std::move(rec));
            } else {
                ++badCount;
                if (firstErr.empty()) firstErr = narrowUtf8(fn) + ": " + err;
            }
        }

        // 3. Story-slot replacements: mods\VicePeds.*.json (Jason / Lucia)
        ingestStoryOverlays(
            readWholeFileW(modsW + L"\\VicePeds.materials.json"),
            readWholeFileW(modsW + L"\\VicePeds.physics.json"),
            readWholeFileW(modsW + L"\\VicePeds.facial.json"),
            readWholeFileW(modsW + L"\\VicePeds.firstperson.json"),
            readWholeFileW(modsW + L"\\VicePeds.rig.json"),
            readWholeFileW(modsW + L"\\VicePeds.ik.json"));

        // 4. Highest priority: user drop-in material overrides mods\ViceCel\materials\*.json
        const std::wstring overDir = modsW + L"\\ViceCel\\materials";
        std::vector<std::wstring> overFiles;
        find = FindFirstFileW((overDir + L"\\*.json").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) overFiles.push_back(fd.cFileName);
            } while (FindNextFileW(find, &fd));
            FindClose(find);
        }
        std::sort(overFiles.begin(), overFiles.end());
        for (const auto& fn : overFiles) {
            const std::string txt = readWholeFileW(overDir + L"\\" + fn);
            if (!txt.empty()) {
                const std::string tag = "ViceCel/materials/" + narrowUtf8(fn);
                for (const auto& mp : parseMaterialMapJson(txt, tag)) staging.upsertMaterialLocked(mp, true);
                staging.ingestSectionMapLocked(VICE_CONFIG_MATERIALS, txt, true);
            }
        }
    }
#else
    if (!modsU8.empty()) {
        const std::string customDir = modsU8 + "/Custom Characters";
        const std::string loaderDir = customDir + "/loader";

        // 1. Lowest priority: extracted loader/*.json fallback
        ingestLoaderFallback(
            readWholeFileUtf8(loaderDir + "/materials.json"),
            readWholeFileUtf8(loaderDir + "/physics.json"),
            readWholeFileUtf8(loaderDir + "/facial.json"),
            readWholeFileUtf8(loaderDir + "/firstperson.json"),
            readWholeFileUtf8(loaderDir + "/rig.json"),
            readWholeFileUtf8(loaderDir + "/ik.json"));

        // 2. Primary authoritative source: direct .character files
        std::error_code ec;
        if (std::filesystem::is_directory(customDir, ec)) {
            std::vector<std::string> charFiles;
            for (const auto& entry : std::filesystem::directory_iterator(customDir, ec)) {
                if (entry.is_regular_file(ec) && endsWithIcase(entry.path().filename().string(), ".character")) {
                    charFiles.push_back(entry.path().string());
                }
            }
            std::sort(charFiles.begin(), charFiles.end());
            for (const auto& p : charFiles) {
                CharacterRecord rec{};
                std::string err;
                if (readCharacterFileUtf8(p, rec, &err)) {
                    staging.ingestCharacterRecord(std::move(rec));
                } else {
                    ++badCount;
                    if (firstErr.empty()) firstErr = p + ": " + err;
                }
            }
        }

        // 3. Story-slot replacements: VicePeds.*.json
        ingestStoryOverlays(
            readWholeFileUtf8(modsU8 + "/VicePeds.materials.json"),
            readWholeFileUtf8(modsU8 + "/VicePeds.physics.json"),
            readWholeFileUtf8(modsU8 + "/VicePeds.facial.json"),
            readWholeFileUtf8(modsU8 + "/VicePeds.firstperson.json"),
            readWholeFileUtf8(modsU8 + "/VicePeds.rig.json"),
            readWholeFileUtf8(modsU8 + "/VicePeds.ik.json"));

        // 4. Highest priority: user drop-in overrides ViceCel/materials/*.json
        const std::string overDir = modsU8 + "/ViceCel/materials";
        if (std::filesystem::is_directory(overDir, ec)) {
            std::vector<std::string> overFiles;
            for (const auto& entry : std::filesystem::directory_iterator(overDir, ec)) {
                if (entry.is_regular_file(ec) && endsWithIcase(entry.path().filename().string(), ".json")) {
                    overFiles.push_back(entry.path().string());
                }
            }
            std::sort(overFiles.begin(), overFiles.end());
            for (const auto& p : overFiles) {
                const std::string txt = readWholeFileUtf8(p);
                if (!txt.empty()) {
                    const std::string tag = "ViceCel/materials/" + std::filesystem::path(p).filename().string();
                    for (const auto& mp : parseMaterialMapJson(txt, tag)) staging.upsertMaterialLocked(mp, true);
                    staging.ingestSectionMapLocked(VICE_CONFIG_MATERIALS, txt, true);
                }
            }
        }
    }
#endif

    const uint64_t stamp = staging.computeWatchStampLocked();
    int matCount = 0;
    int charCount = 0;
    int embTex = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        characters_ = std::move(staging.characters_);
        materials_ = std::move(staging.materials_);
        for (int s = 0; s < 8; ++s) sectionJson_[s] = std::move(staging.sectionJson_[s]);
        storyIk_ = std::move(staging.storyIk_);
        storyRig_ = std::move(staging.storyRig_);
        texCache_.clear();
        scannedCharFiles_ = staging.scannedCharFiles_;
        embeddedTexCount_ = staging.embeddedTexCount_;
        lastWatchStamp_ = stamp;
        ++reloadRevision_;
        lastError_ = badCount > 0 ? firstErr : std::string();
        matCount = static_cast<int>(materials_.size());
        charCount = static_cast<int>(characters_.size());
        embTex = embeddedTexCount_;
    }

    if (cb) {
        char buf[256];
        std::snprintf(
            buf, sizeof(buf),
            "ViceMaterials: loaded %d .character file(s) (%d material profile(s), %d embedded map(s)%s)",
            charCount, matCount, embTex, badCount > 0 ? ", skipped damaged" : "");
        cb(buf);
    }
    return matCount;
}

bool MaterialsRegistry::checkHotReload() {
    uint64_t prev = 0;
    uint64_t now = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        prev = lastWatchStamp_;
        now = computeWatchStampLocked();
    }
    if (now != prev) {
        reload();
        return true;
    }
    return false;
}

int MaterialsRegistry::characterCount() const {
    std::lock_guard<std::mutex> lock(mu_);
    return static_cast<int>(characters_.size());
}

bool MaterialsRegistry::getCharacterMeta(int index, ViceCharacterMeta& out) const {
    std::lock_guard<std::mutex> lock(mu_);
    if (index < 0 || index >= static_cast<int>(characters_.size())) return false;
    fillCharacterMetaC(characters_[static_cast<size_t>(index)], out);
    return true;
}

const CharacterRecord* MaterialsRegistry::findCharLocked(uint64_t modelKey) const {
    if (modelKey == 0) return nullptr;
    for (const auto& c : characters_) {
        if (c.modelKey == modelKey) return &c;
    }
    return nullptr;
}

const ParsedMaterialSummary* MaterialsRegistry::findMaterialLocked(uint64_t modelKey) const {
    for (const auto& m : materials_) {
        if (m.modelKey != 0 && m.modelKey == modelKey) return &m;
    }
    if (modelKey == kJasonKey) {
        for (const auto& m : materials_) if (m.key == "jason") return &m;
    }
    if (modelKey == kLuciaKey) {
        for (const auto& m : materials_) if (m.key == "lucia") return &m;
    }
    return nullptr;
}

bool MaterialsRegistry::findCharacterByKey(uint64_t modelKey, ViceCharacterMeta& out) const {
    std::lock_guard<std::mutex> lock(mu_);
    const CharacterRecord* rec = findCharLocked(modelKey);
    if (!rec) return false;
    fillCharacterMetaC(*rec, out);
    return true;
}

bool MaterialsRegistry::findMaterialProfile(uint64_t modelKey, ViceMaterialProfileC& out) const {
    std::lock_guard<std::mutex> lock(mu_);
    const ParsedMaterialSummary* mp = findMaterialLocked(modelKey);
    if (!mp) return false;
    fillMaterialProfileC(*mp, out);
    return true;
}

bool MaterialsRegistry::getCharacterRigInfo(uint64_t modelKey, ViceCharacterRigC& out) const {
    std::lock_guard<std::mutex> lock(mu_);
    const CharacterRecord* rec = findCharLocked(modelKey);
    if (rec) {
        fillRigInfoC(*rec, out);
        return true;
    }
    const std::string slot = (modelKey == kJasonKey) ? "jason" : (modelKey == kLuciaKey) ? "lucia" : std::string();
    if (slot.empty()) return false;
    const auto itR = storyRig_.find(slot);
    const auto itI = storyIk_.find(slot);
    if (itR == storyRig_.end() && itI == storyIk_.end()) return false;

    CharacterRecord synth{};
    synth.modelKey = modelKey;
    synth.isFemale = (slot == "lucia");
    synth.rig.target = synth.isFemale ? "female" : "male";
    if (itR != storyRig_.end()) synth.rig = itR->second;
    if (itI != storyIk_.end()) synth.ik = itI->second;
    fillRigInfoC(synth, out);
    return true;
}

std::string MaterialsRegistry::buildMergedMapLocked(ViceConfigSection section) const {
    const int idx = static_cast<int>(section);
    if (idx < 0 || idx >= 8) return {};
    const auto& bucket = sectionJson_[idx];
    if (bucket.empty()) return {};
    std::string out = "{";
    bool first = true;
    for (const auto& kv : bucket) {
        if (!first) out.push_back(',');
        first = false;
        out += jsonEscapeKey(kv.first);
        out.push_back(':');
        out += kv.second;
    }
    out.push_back('}');
    return out;
}

std::string MaterialsRegistry::getConfigJson(uint64_t modelKey, ViceConfigSection section) const {
    std::lock_guard<std::mutex> lock(mu_);
    const int idx = static_cast<int>(section);
    if (idx < 0 || idx >= 8) return {};
    if (modelKey == 0) {
        return buildMergedMapLocked(section);
    }
    const auto& bucket = sectionJson_[idx];
    const std::string hex = formatKeyHex(modelKey);
    auto it = bucket.find(hex);
    if (it != bucket.end()) return it->second;
    if (modelKey == kJasonKey) {
        it = bucket.find("jason");
        if (it != bucket.end()) return it->second;
    }
    if (modelKey == kLuciaKey) {
        it = bucket.find("lucia");
        if (it != bucket.end()) return it->second;
    }
    return {};
}

bool MaterialsRegistry::loadTextureRGBA(
    uint64_t modelKey,
    ViceTextureKind kind,
    uint32_t& outW,
    uint32_t& outH,
    std::vector<uint8_t>* outRgba) const {
    outW = 0;
    outH = 0;
    if (outRgba) outRgba->clear();

    CharacterRecord charCopy{};
    bool hasChar = false;
    std::string diskPath;
    std::wstring modsW;
    std::string modsU8;

    {
        std::lock_guard<std::mutex> lock(mu_);
        // 1. Check LRU decoded texture cache first.
        for (auto& entry : texCache_) {
            if (entry.modelKey == modelKey && entry.texKind == static_cast<int>(kind)) {
                entry.lastUseTick = ++texUseCounter_;
                outW = entry.width;
                outH = entry.height;
                if (outRgba) *outRgba = entry.rgba;
                return true;
            }
        }
        if (const CharacterRecord* rec = findCharLocked(modelKey)) {
            charCopy = *rec;
            hasChar = true;
        }
        if (const ParsedMaterialSummary* mp = findMaterialLocked(modelKey)) {
            diskPath = (kind == VICE_TEX_EMISSIVE) ? mp->emissivePath : mp->maskPath;
        }
        modsW = modsDirW_;
        modsU8 = modsDirUtf8_;
    }

    const std::string partName = (kind == VICE_TEX_EMISSIVE) ? "emissive" : "matmask";
    std::vector<uint8_t> encodedBytes;
    bool gotBytes = false;

    // 2. Primary source: direct lazy read from embedded .character blob with SHA-256 verification.
    if (hasChar && charCopy.parts.count(partName) > 0) {
#ifdef _WIN32
        gotBytes = readCharacterPartW(charCopy, partName, encodedBytes, true, nullptr);
#else
        gotBytes = readCharacterPartUtf8(charCopy, partName, encodedBytes, true, nullptr);
#endif
    }

    // 3. Fallback: disk maskPath / emissivePath (for story-slot Jason/Lucia or legacy extracted maps).
    if (!gotBytes && !diskPath.empty()) {
#ifdef _WIN32
        const std::wstring wrel = widenUtf8(diskPath);
        const std::wstring full = (!modsW.empty() && wrel.size() > 1 && wrel[1] != L':') ? (modsW + L"\\" + wrel) : wrel;
        const std::string raw = readWholeFileW(full);
        if (!raw.empty()) {
            encodedBytes.assign(raw.begin(), raw.end());
            gotBytes = true;
        }
#else
        const std::string full = (!modsU8.empty() && diskPath[0] != '/') ? (modsU8 + "/" + diskPath) : diskPath;
        const std::string raw = readWholeFileUtf8(full);
        if (!raw.empty()) {
            encodedBytes.assign(raw.begin(), raw.end());
            gotBytes = true;
        }
#endif
    }

    if (!gotBytes || encodedBytes.empty()) return false;

    uint32_t w = 0, h = 0;
    std::vector<uint8_t> decoded;
    bool ok = false;

#if defined(_WIN32) && !defined(VP_UNIT_TEST)
    ok = decodePngMemoryWic(encodedBytes.data(), encodedBytes.size(), w, h, outRgba ? &decoded : nullptr);
#else
    // Portable unit-test path: validate PNG signature & IHDR dimensions cleanly without OS WIC dependency.
    ok = inspectPngDimensions(encodedBytes.data(), encodedBytes.size(), w, h);
    if (ok && outRgba) {
        decoded.assign(static_cast<size_t>(w) * h * 4u, 255u);
    }
#endif
    if (!ok) return false;

    outW = w;
    outH = h;
    if (outRgba) {
        *outRgba = decoded;
        std::lock_guard<std::mutex> lock(mu_);
        if (texCache_.size() >= kMaxDecodedTexCache) {
            auto oldest = std::min_element(
                texCache_.begin(), texCache_.end(),
                [](const DecodedTextureRGBA& a, const DecodedTextureRGBA& b) { return a.lastUseTick < b.lastUseTick; });
            if (oldest != texCache_.end()) texCache_.erase(oldest);
        }
        DecodedTextureRGBA item{};
        item.modelKey = modelKey;
        item.texKind = static_cast<int>(kind);
        item.width = w;
        item.height = h;
        item.rgba = std::move(decoded);
        item.lastUseTick = ++texUseCounter_;
        texCache_.push_back(std::move(item));
        ++decodedTexCount_;
    }
    return true;
}

void MaterialsRegistry::setRendererOwner(uint32_t owner) {
    rendererOwner_.store(owner, std::memory_order_release);
}

uint32_t MaterialsRegistry::rendererOwner() const {
    return rendererOwner_.load(std::memory_order_acquire);
}

ViceMaterialsDiagnostics MaterialsRegistry::diagnostics() const {
    std::lock_guard<std::mutex> lock(mu_);
    ViceMaterialsDiagnostics d{};
    d.size = sizeof(ViceMaterialsDiagnostics);
    d.characterFilesScanned = scannedCharFiles_;
    d.materialProfilesLoaded = static_cast<int32_t>(materials_.size());
    d.physicsProfilesLoaded = static_cast<int32_t>(sectionJson_[VICE_CONFIG_PHYSICS].size());
    d.rigProfilesLoaded = static_cast<int32_t>(sectionJson_[VICE_CONFIG_RIG].size());
    d.facialProfilesLoaded = static_cast<int32_t>(sectionJson_[VICE_CONFIG_FACIAL].size());
    d.fpProfilesLoaded = static_cast<int32_t>(sectionJson_[VICE_CONFIG_FIRSTPERSON].size());
    d.ikProfilesLoaded = static_cast<int32_t>(sectionJson_[VICE_CONFIG_IK].size());
    d.embeddedTexturesAvailable = embeddedTexCount_;
    d.embeddedTexturesDecoded = decodedTexCount_;
    d.reloadRevision = reloadRevision_;
    d.rendererOwner = rendererOwner_.load(std::memory_order_acquire);
    std::snprintf(d.lastError, sizeof(d.lastError), "%s", lastError_.c_str());
    return d;
}

}  // namespace vicematerials
