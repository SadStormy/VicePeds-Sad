#include "character_reader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace vicematerials {

namespace {

constexpr uint32_t kMaxHeaderJsonBytes = 16u * 1024u * 1024u;  // 16 MiB safety cap
constexpr uint64_t kMaxPartBlobBytes = 32ull * 1024ull * 1024ull;  // 32 MiB cap for texture/meta blobs

float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

// ---- MurmurHash3 x64_128 (seed 0), matching plugin/src/modelkey.h & Rust vicerpf_core::hash::name64 ----
inline uint64_t rotl64(uint64_t x, int r) {
    return (x << r) | (x >> (64 - r));
}

inline uint64_t fmix64(uint64_t k) {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdull;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ull;
    k ^= k >> 33;
    return k;
}

// ---- Compact FIPS 180-4 SHA-256 ----
inline uint32_t rotr32(uint32_t x, int n) {
    return (x >> n) | (x << (32 - n));
}

constexpr uint32_t kSha256K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

struct Sha256Ctx {
    uint32_t h[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
    };
    uint8_t buf[64]{};
    size_t bufLen = 0;
    uint64_t totalBits = 0;

    void transform(const uint8_t block[64]) {
        uint32_t w[64]{};
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4 + 0]) << 24) |
                   (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = hh + S1 + ch + kSha256K[i] + w[i];
            const uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    void update(const uint8_t* data, size_t len) {
        totalBits += static_cast<uint64_t>(len) * 8ull;
        size_t pos = 0;
        if (bufLen > 0) {
            const size_t take = std::min(64u - bufLen, len);
            std::memcpy(buf + bufLen, data, take);
            bufLen += take;
            pos += take;
            if (bufLen == 64) {
                transform(buf);
                bufLen = 0;
            }
        }
        while (pos + 64 <= len) {
            transform(data + pos);
            pos += 64;
        }
        if (pos < len) {
            bufLen = len - pos;
            std::memcpy(buf, data + pos, bufLen);
        }
    }

    std::string finishHex() {
        buf[bufLen++] = 0x80u;
        if (bufLen > 56) {
            while (bufLen < 64) buf[bufLen++] = 0u;
            transform(buf);
            bufLen = 0;
        }
        while (bufLen < 56) buf[bufLen++] = 0u;
        for (int i = 7; i >= 0; --i) {
            buf[bufLen++] = static_cast<uint8_t>((totalBits >> (i * 8)) & 0xFFu);
        }
        transform(buf);
        static const char kHex[] = "0123456789abcdef";
        std::string out(64, '0');
        for (int i = 0; i < 8; ++i) {
            for (int j = 0; j < 8; ++j) {
                out[static_cast<size_t>(i * 8 + j)] = kHex[(h[i] >> ((7 - j) * 4)) & 0xFu];
            }
        }
        return out;
    }
};

// ---- Portable JSON tokenizer ----
void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

bool readString(const std::string& s, size_t& i, std::string& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size() && s[i] != '"') {
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
            const char e = s[i++];
            if (e == 'n') out.push_back('\n');
            else if (e == 'r') out.push_back('\r');
            else if (e == 't') out.push_back('\t');
            else if (e == 'u' && i + 4 <= s.size()) {
                const unsigned v = static_cast<unsigned>(std::strtoul(s.substr(i, 4).c_str(), nullptr, 16));
                i += 4;
                if (v < 0x80u) out.push_back(static_cast<char>(v));
                else if (v < 0x800u) {
                    out.push_back(static_cast<char>(0xC0u | (v >> 6)));
                    out.push_back(static_cast<char>(0x80u | (v & 0x3Fu)));
                } else {
                    out.push_back(static_cast<char>(0xE0u | (v >> 12)));
                    out.push_back(static_cast<char>(0x80u | ((v >> 6) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (v & 0x3Fu)));
                }
            } else {
                out.push_back(e);
            }
        } else {
            out.push_back(s[i++]);
        }
    }
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    return true;
}

bool skipStringRaw(const std::string& s, size_t& i) {
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    while (i < s.size()) {
        if (s[i] == '\\') {
            i += (i + 1 < s.size()) ? 2 : 1;
        } else if (s[i] == '"') {
            ++i;
            return true;
        } else {
            ++i;
        }
    }
    return false;
}

bool readDouble(const std::string& s, size_t& i, double& out) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    char* end = nullptr;
    const double v = std::strtod(s.c_str() + i, &end);
    if (!end || end == s.c_str() + i) return false;
    i = static_cast<size_t>(end - s.c_str());
    out = v;
    return true;
}

bool readFloat(const std::string& s, size_t& i, float& out) {
    double d = 0.0;
    if (!readDouble(s, i, d)) return false;
    out = static_cast<float>(d);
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
    float vals[3] = {out[0], out[1], out[2]};
    for (int k = 0; k < 3; ++k) {
        if (!readFloat(s, i, vals[k])) return false;
        skipWs(s, i);
        if (k < 2) {
            if (i >= s.size() || s[i] != ',') return false;
            ++i;
        }
    }
    while (i < s.size() && s[i] != ']') ++i;
    if (i < s.size() && s[i] == ']') ++i;
    out[0] = vals[0];
    out[1] = vals[1];
    out[2] = vals[2];
    return true;
}

bool captureValueRaw(const std::string& s, size_t& i, std::string& outRaw) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    const size_t start = i;
    if (s[i] == '"') {
        if (!skipStringRaw(s, i)) return false;
        outRaw = s.substr(start, i - start);
        return true;
    }
    if (s[i] == '{' || s[i] == '[') {
        int depth = 0;
        while (i < s.size()) {
            if (s[i] == '"') {
                if (!skipStringRaw(s, i)) return false;
                continue;
            }
            if (s[i] == '{' || s[i] == '[') {
                ++depth;
            } else if (s[i] == '}' || s[i] == ']') {
                --depth;
                if (depth == 0) {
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

void skipValue(const std::string& s, size_t& i) {
    std::string dummy;
    captureValueRaw(s, i, dummy);
}

int countJsonItems(const std::string& raw) {
    size_t i = 0;
    skipWs(raw, i);
    if (i >= raw.size() || (raw[i] != '[' && raw[i] != '{')) return 0;
    const char open = raw[i], close = (open == '[') ? ']' : '}';
    ++i;
    int count = 0;
    while (i < raw.size()) {
        skipWs(raw, i);
        if (i < raw.size() && raw[i] == close) break;
        if (open == '{') {
            std::string k;
            if (!readString(raw, i, k)) break;
            skipWs(raw, i);
            if (i >= raw.size() || raw[i] != ':') break;
            ++i;
        }
        std::string val;
        if (!captureValueRaw(raw, i, val)) break;
        ++count;
        skipWs(raw, i);
        if (i < raw.size() && raw[i] == ',') ++i;
    }
    return count;
}

int parseAlphaMode(const std::string& str) {
    std::string up = str;
    for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (up == "MASK") return 1;
    if (up == "BLEND") return 2;
    return 0;
}

int parseShadingModel(const std::string& str) {
    std::string lo = str;
    for (char& c : lo) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lo == "cel" || lo == "toon" || lo == "anime") return 1;
    if (lo == "hybrid" || lo == "pbr_cel") return 2;
    return 0;
}

bool equalsIgnoreCase(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

void parsePartsTable(const std::string& partsJson, uint64_t blobBase, uint64_t fileSize, std::map<std::string, PartRef>& out) {
    out.clear();
    size_t i = 0;
    skipWs(partsJson, i);
    if (i >= partsJson.size() || partsJson[i] != '{') return;
    ++i;
    while (i < partsJson.size()) {
        skipWs(partsJson, i);
        if (i < partsJson.size() && partsJson[i] == '}') break;
        std::string name;
        if (!readString(partsJson, i, name)) break;
        skipWs(partsJson, i);
        if (i >= partsJson.size() || partsJson[i] != ':') break;
        ++i;
        skipWs(partsJson, i);
        if (i < partsJson.size() && partsJson[i] == '[') {
            ++i;
            double offD = 0.0, lenD = 0.0;
            std::string hash;
            bool ok = readDouble(partsJson, i, offD);
            skipWs(partsJson, i);
            if (ok && i < partsJson.size() && partsJson[i] == ',') {
                ++i;
                ok = readDouble(partsJson, i, lenD);
            } else {
                ok = false;
            }
            skipWs(partsJson, i);
            if (ok && i < partsJson.size() && partsJson[i] == ',') {
                ++i;
                readString(partsJson, i, hash);
            }
            while (i < partsJson.size() && partsJson[i] != ']') ++i;
            if (i < partsJson.size() && partsJson[i] == ']') ++i;
            if (ok && offD >= 0.0 && lenD > 0.0) {
                const uint64_t off = static_cast<uint64_t>(offD);
                const uint64_t len = static_cast<uint64_t>(lenD);
                if (blobBase <= fileSize && off <= fileSize - blobBase && len <= fileSize - blobBase - off) {
                    PartRef ref{};
                    ref.offset = off;
                    ref.length = len;
                    ref.sha256 = std::move(hash);
                    out[name] = std::move(ref);
                }
            }
        } else {
            skipValue(partsJson, i);
        }
        skipWs(partsJson, i);
        if (i < partsJson.size() && partsJson[i] == ',') ++i;
    }
}

void summarizePresetsMap(const std::string& presetsObj, ParsedMaterialSummary& mp, bool hasExplicitWhole) {
    size_t i = 0;
    skipWs(presetsObj, i);
    if (i >= presetsObj.size() || presetsObj[i] != '{') return;
    ++i;
    int totalMats = 0;
    int blendCount = 0;
    float blendSum = 0.0f;
    float roughSum = 0.0f;
    int roughCount = 0;
    float metalSum = 0.0f;
    int metalCount = 0;
    int celPrio = mp.hasCel ? 0 : -1;
    bool hasHybrid = (mp.shadingModel == 2);
    bool hasPbrNonCel = false;

    while (i < presetsObj.size()) {
        skipWs(presetsObj, i);
        if (i < presetsObj.size() && presetsObj[i] == '}') break;
        std::string matName;
        if (!readString(presetsObj, i, matName)) break;
        skipWs(presetsObj, i);
        if (i >= presetsObj.size() || presetsObj[i] != ':') break;
        ++i;
        std::string itemRaw;
        if (!captureValueRaw(presetsObj, i, itemRaw)) break;
        if (!itemRaw.empty() && itemRaw[0] == '{') {
            ++totalMats;
            std::string val;
            if (extractJsonFieldRaw(itemRaw, "roughness", val)) {
                size_t p = 0;
                float fv = 0.85f;
                if (readFloat(val, p, fv)) {
                    roughSum += clampf(fv, 0.0f, 1.0f);
                    ++roughCount;
                }
            }
            if (extractJsonFieldRaw(itemRaw, "metalness", val) || extractJsonFieldRaw(itemRaw, "metallic", val)) {
                size_t p = 0;
                float fv = 0.0f;
                if (readFloat(val, p, fv)) {
                    metalSum += clampf(fv, 0.0f, 1.0f);
                    ++metalCount;
                }
            }
            if (extractJsonFieldRaw(itemRaw, "specular", val)) {
                size_t p = 0;
                float fv = 0.2f;
                if (readFloat(val, p, fv)) mp.pbrSpecular = std::max(mp.pbrSpecular, clampf(fv, 0.0f, 1.0f));
            }
            if (extractJsonFieldRaw(itemRaw, "clearcoat", val)) {
                size_t p = 0;
                float fv = 0.0f;
                if (readFloat(val, p, fv)) mp.clearcoat = std::max(mp.clearcoat, clampf(fv, 0.0f, 1.0f));
            }
            if (extractJsonFieldRaw(itemRaw, "aoStrength", val)) {
                size_t p = 0;
                float fv = 1.0f;
                if (readFloat(val, p, fv)) mp.aoStrength = std::min(mp.aoStrength, clampf(fv, 0.0f, 1.0f));
            }
            if (extractJsonFieldRaw(itemRaw, "alphaMode", val)) {
                size_t p = 0;
                std::string am;
                if (readString(val, p, am)) {
                    const int mode = parseAlphaMode(am);
                    if (mode == 2) {
                        mp.alphaMode = 2;
                        float op = 0.5f;
                        std::string opRaw;
                        if (extractJsonFieldRaw(itemRaw, "opacity", opRaw)) {
                            size_t q = 0;
                            readFloat(opRaw, q, op);
                        }
                        op = clampf(op, 0.05f, 1.0f);
                        mp.minOpacity = std::min(mp.minOpacity, op);
                        ++blendCount;
                        blendSum += op;
                    } else if (mode == 1 && mp.alphaMode == 0) {
                        mp.alphaMode = 1;
                        std::string cutRaw;
                        if (extractJsonFieldRaw(itemRaw, "alphaCutoff", cutRaw)) {
                            size_t q = 0;
                            float cut = 0.5f;
                            if (readFloat(cutRaw, q, cut)) mp.alphaCutoff = clampf(cut, 0.05f, 0.95f);
                        }
                    }
                }
            }
            if (extractJsonFieldRaw(itemRaw, "subsurface", val)) {
                size_t p = 0;
                float s = 0.0f;
                if (readFloat(val, p, s) && s > mp.sssStrength) {
                    mp.sssStrength = clampf(s, 0.0f, 1.5f);
                    if (mp.sssStrength > 0.02f) mp.hasSss = true;
                    std::string tmp;
                    if (extractJsonFieldRaw(itemRaw, "sssRadius", tmp)) {
                        size_t q = 0;
                        float r = 0.5f;
                        if (readFloat(tmp, q, r)) mp.sssRadius = clampf(r, 0.1f, 2.0f);
                    }
                    if (extractJsonFieldRaw(itemRaw, "sssTint", tmp)) {
                        size_t q = 0;
                        readFloat3(tmp, q, mp.sssTint);
                    }
                }
            }
            if (extractJsonFieldRaw(itemRaw, "emissive", val)) {
                size_t p = 0;
                float e = 0.0f;
                if (readFloat(val, p, e) && e > mp.emissiveScale) {
                    mp.emissiveScale = clampf(e, 0.0f, 5.0f);
                    if (mp.emissiveScale > 0.05f) mp.hasEmissive = true;
                    std::string tmp;
                    if (extractJsonFieldRaw(itemRaw, "emissiveColor", tmp)) {
                        size_t q = 0;
                        readFloat3(tmp, q, mp.emissiveColor);
                    }
                }
            }
            int matShading = 0;
            if (extractJsonFieldRaw(itemRaw, "shadingModel", val)) {
                size_t p = 0;
                std::string sm;
                if (readString(val, p, sm)) matShading = parseShadingModel(sm);
            }
            if (matShading == 2) hasHybrid = true;
            bool cel = (matShading == 1 || matShading == 2);
            if (!cel && extractJsonFieldRaw(itemRaw, "celEnabled", val)) {
                size_t p = 0;
                readBool(val, p, cel);
            }
            if (cel) {
                mp.hasCel = true;
                std::string pid;
                std::string tmp;
                if (extractJsonFieldRaw(itemRaw, "preset", tmp)) {
                    size_t q = 0;
                    readString(tmp, q, pid);
                }
                const int prio = (pid == "cel_skin") ? 3 : (pid == "cel_toon") ? 2 : (pid == "cel_hair") ? 1 : 0;
                if (prio > celPrio) {
                    celPrio = prio;
                    if (extractJsonFieldRaw(itemRaw, "celBands", tmp)) {
                        size_t q = 0;
                        float fv = mp.celBands;
                        if (readFloat(tmp, q, fv)) mp.celBands = clampf(fv, 2.0f, 6.0f);
                    }
                    if (extractJsonFieldRaw(itemRaw, "celSmoothness", tmp)) {
                        size_t q = 0;
                        float fv = mp.celSmoothness;
                        if (readFloat(tmp, q, fv)) mp.celSmoothness = clampf(fv, 0.01f, 0.45f);
                    }
                    if (extractJsonFieldRaw(itemRaw, "celShadowTint", tmp)) {
                        size_t q = 0;
                        readFloat3(tmp, q, mp.celShadowTint);
                    }
                    if (extractJsonFieldRaw(itemRaw, "celRimColor", tmp)) {
                        size_t q = 0;
                        readFloat3(tmp, q, mp.celRimColor);
                    }
                    if (extractJsonFieldRaw(itemRaw, "celOutlineColor", tmp)) {
                        size_t q = 0;
                        readFloat3(tmp, q, mp.celOutlineColor);
                    }
                }
                if (extractJsonFieldRaw(itemRaw, "celRim", tmp)) {
                    size_t q = 0;
                    float fv = 0.45f;
                    if (readFloat(tmp, q, fv)) mp.celRimStrength = std::max(mp.celRimStrength, clampf(fv, 0.0f, 1.5f));
                }
                if (extractJsonFieldRaw(itemRaw, "celOutline", tmp)) {
                    size_t q = 0;
                    float fv = 0.45f;
                    if (readFloat(tmp, q, fv)) mp.outlineStrength = std::max(mp.outlineStrength, clampf(fv, 0.0f, 1.5f));
                }
            } else {
                hasPbrNonCel = true;
            }
        }
        skipWs(presetsObj, i);
        if (i < presetsObj.size() && presetsObj[i] == ',') ++i;
    }

    mp.presetCount = totalMats;
    if (roughCount > 0) mp.meanRoughness = roughSum / static_cast<float>(roughCount);
    if (metalCount > 0) mp.meanMetallic = metalSum / static_cast<float>(metalCount);
    if (hasHybrid || (mp.hasCel && hasPbrNonCel && mp.clearcoat > 0.25f)) {
        mp.shadingModel = 2;
    } else if (mp.hasCel && mp.shadingModel == 0) {
        mp.shadingModel = 1;
    }
    if (!hasExplicitWhole && totalMats > 0 && blendCount == totalMats) {
        mp.wholeBodyOpacity = clampf(blendSum / static_cast<float>(blendCount), 0.05f, 1.0f);
    }
}

void inspectPhysicsMeta(const std::string& physJson, ParsedRigInfo& rig) {
    size_t i = 0;
    skipWs(physJson, i);
    if (i >= physJson.size()) return;
    if (physJson[i] == '[') {
        rig.physicsBoneCount = countJsonItems(physJson);
        rig.physicsMode = 0;
        rig.physicsSchemaVersion = 1;
        return;
    }
    if (physJson[i] != '{') return;
    rig.physicsSchemaVersion = 2;
    std::string raw;
    if (extractJsonFieldRaw(physJson, "version", raw)) {
        size_t p = 0;
        float fv = 2.0f;
        if (readFloat(raw, p, fv) && fv >= 1.0f) rig.physicsSchemaVersion = static_cast<int>(fv);
    }
    if (extractJsonFieldRaw(physJson, "mode", raw)) {
        size_t p = 0;
        std::string modeStr;
        if (readString(raw, p, modeStr)) {
            if (equalsIgnoreCase(modeStr, "simple")) rig.physicsMode = 1;
            else if (equalsIgnoreCase(modeStr, "advanced")) rig.physicsMode = 2;
        }
    }
    if (extractJsonFieldRaw(physJson, "bones", raw)) rig.physicsBoneCount = countJsonItems(raw);
    if (extractJsonFieldRaw(physJson, "colliders", raw)) rig.physicsColliderCount = countJsonItems(raw);
    if (extractJsonFieldRaw(physJson, "boneConstraints", raw)) rig.physicsLinkCount = countJsonItems(raw);

    // v3 ViceCloth multi-group format: components[]
    if (extractJsonFieldRaw(physJson, "components", raw) && !raw.empty() && raw[0] == '[') {
        if (rig.physicsSchemaVersion < 3) rig.physicsSchemaVersion = 3;
        size_t ci = 1;
        int compCount = 0;
        int boneTotal = 0;
        int meshNodeTotal = 0;
        int linkTotal = rig.physicsLinkCount;
        while (ci < raw.size()) {
            skipWs(raw, ci);
            if (ci < raw.size() && raw[ci] == ']') break;
            std::string compRaw;
            if (!captureValueRaw(raw, ci, compRaw)) break;
            if (!compRaw.empty() && compRaw[0] == '{') {
                ++compCount;
                std::string f;
                if (extractJsonFieldRaw(compRaw, "bones", f)) boneTotal += countJsonItems(f);
                if (extractJsonFieldRaw(compRaw, "proxyNodes", f)) {
                    const int pn = countJsonItems(f);
                    meshNodeTotal += pn;
                    boneTotal += pn;
                }
                if (extractJsonFieldRaw(compRaw, "distanceEdges", f)) linkTotal += countJsonItems(f);
                if (extractJsonFieldRaw(compRaw, "bendingTriangles", f)) linkTotal += countJsonItems(f);
                if (extractJsonFieldRaw(compRaw, "boneConstraints", f)) linkTotal += countJsonItems(f);
            }
            skipWs(raw, ci);
            if (ci < raw.size() && raw[ci] == ',') ++ci;
        }
        rig.clothComponentCount = compCount;
        rig.meshClothNodeCount = meshNodeTotal;
        if (boneTotal > rig.physicsBoneCount) rig.physicsBoneCount = boneTotal;
        rig.physicsLinkCount = linkTotal;
    }
}

void inspectFacialMeta(const std::string& facialJson, ParsedRigInfo& rig) {
    std::string raw;
    if (extractJsonFieldRaw(facialJson, "arkitCount", raw)) {
        size_t p = 0;
        float fv = 0.0f;
        if (readFloat(raw, p, fv)) rig.arkitCount = std::max(0, static_cast<int>(fv));
    } else if (extractJsonFieldRaw(facialJson, "arkit", raw)) {
        rig.arkitCount = countJsonItems(raw);
    }
}

void inspectFpMeta(const std::string& fpJson, ParsedRigInfo& rig) {
    std::string raw;
    if (extractJsonFieldRaw(fpJson, "eyeHeight", raw)) {
        size_t p = 0;
        float fv = 1.68f;
        if (readFloat(raw, p, fv)) rig.fpEyeHeight = clampf(fv, 0.3f, 20.0f);
    }
    if (extractJsonFieldRaw(fpJson, "hasFpHead", raw)) {
        size_t p = 0;
        bool bv = false;
        if (readBool(raw, p, bv)) rig.hasFpHead = bv;
    }
}

}  // namespace

std::string sha256Hex(const uint8_t* data, size_t len) {
    Sha256Ctx ctx;
    if (data && len > 0) ctx.update(data, len);
    return ctx.finishHex();
}

uint64_t computeModelKey(const std::string& name) {
    constexpr uint64_t c1 = 0x87c37b91114253d5ull, c2 = 0x4cf5ad432745937full;
    unsigned char buf[256];
    const size_t len = std::min(name.size(), sizeof(buf));
    for (size_t i = 0; i < len; ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        buf[i] = (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c - 'A' + 'a') : c;
    }
    uint64_t h1 = 0, h2 = 0;
    const size_t blocks = len / 16;
    for (size_t i = 0; i < blocks; ++i) {
        uint64_t k1 = 0, k2 = 0;
        std::memcpy(&k1, buf + i * 16, 8);
        std::memcpy(&k2, buf + i * 16 + 8, 8);
        k1 *= c1; k1 = rotl64(k1, 31); k1 *= c2; h1 ^= k1;
        h1 = rotl64(h1, 27); h1 += h2; h1 = h1 * 5 + 0x52dce729u;
        k2 *= c2; k2 = rotl64(k2, 33); k2 *= c1; h2 ^= k2;
        h2 = rotl64(h2, 31); h2 += h1; h2 = h2 * 5 + 0x38495ab5u;
    }
    const unsigned char* tail = buf + blocks * 16;
    const size_t rest = len & 15u;
    uint64_t k1 = 0, k2 = 0;
    for (size_t i = rest; i > 8; --i) k2 ^= static_cast<uint64_t>(tail[i - 1]) << ((i - 9) * 8);
    if (rest > 8) { k2 *= c2; k2 = rotl64(k2, 33); k2 *= c1; h2 ^= k2; }
    for (size_t i = (rest < 8 ? rest : 8); i > 0; --i) k1 ^= static_cast<uint64_t>(tail[i - 1]) << ((i - 1) * 8);
    if (rest > 0) { k1 *= c1; k1 = rotl64(k1, 31); k1 *= c2; h1 ^= k1; }
    h1 ^= len; h2 ^= len;
    h1 += h2; h2 += h1;
    h1 = fmix64(h1); h2 = fmix64(h2);
    h1 += h2;
    return h1;
}

std::string formatKeyHex(uint64_t key) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(key));
    return std::string(buf);
}

bool parseHexKey(const std::string& hex, uint64_t& out) {
    if (hex.size() != 16) return false;
    uint64_t v = 0;
    for (char c : hex) {
        int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') d = 10 + (c - 'A');
        else return false;
        v = (v << 4) | static_cast<uint64_t>(d);
    }
    out = v;
    return true;
}

bool extractJsonFieldRaw(const std::string& objJson, const std::string& fieldName, std::string& outRaw) {
    size_t i = 0;
    skipWs(objJson, i);
    if (i >= objJson.size() || objJson[i] != '{') return false;
    ++i;
    while (i < objJson.size()) {
        skipWs(objJson, i);
        if (i < objJson.size() && objJson[i] == '}') break;
        std::string key;
        if (!readString(objJson, i, key)) break;
        skipWs(objJson, i);
        if (i >= objJson.size() || objJson[i] != ':') break;
        ++i;
        std::string val;
        if (!captureValueRaw(objJson, i, val)) break;
        if (key == fieldName) {
            outRaw = std::move(val);
            return true;
        }
        skipWs(objJson, i);
        if (i < objJson.size() && objJson[i] == ',') ++i;
    }
    return false;
}

bool parseSingleMaterialSummary(
    const std::string& matJson,
    const std::string& keyStr,
    uint64_t modelKey,
    ParsedMaterialSummary& out) {
    size_t i = 0;
    skipWs(matJson, i);
    if (i >= matJson.size() || matJson[i] != '{') return false;

    ParsedMaterialSummary mp{};
    mp.key = keyStr;
    mp.modelKey = modelKey;
    bool hasExplicitSummary = false;
    bool hasExplicitWhole = false;
    std::string presetsRaw;

    ++i;
    while (i < matJson.size()) {
        skipWs(matJson, i);
        if (i < matJson.size() && matJson[i] == '}') break;
        std::string field;
        if (!readString(matJson, i, field)) break;
        skipWs(matJson, i);
        if (i >= matJson.size() || matJson[i] != ':') break;
        ++i;
        float fv = 0.0f;
        bool bv = false;
        std::string sv;
        if (field == "hasEmissive" && readBool(matJson, i, bv)) {
            mp.hasEmissive = bv;
            hasExplicitSummary = true;
        } else if (field == "emissiveScale" && readFloat(matJson, i, fv)) {
            mp.emissiveScale = clampf(fv, 0.0f, 5.0f);
            if (mp.emissiveScale > 0.05f) mp.hasEmissive = true;
            hasExplicitSummary = true;
        } else if (field == "emissiveColor" && readFloat3(matJson, i, mp.emissiveColor)) {
            hasExplicitSummary = true;
        } else if (field == "hasSss" && readBool(matJson, i, bv)) {
            mp.hasSss = bv;
            hasExplicitSummary = true;
        } else if (field == "sssStrength" && readFloat(matJson, i, fv)) {
            mp.sssStrength = clampf(fv, 0.0f, 1.5f);
            if (mp.sssStrength > 0.02f) mp.hasSss = true;
            hasExplicitSummary = true;
        } else if (field == "sssRadius" && readFloat(matJson, i, fv)) {
            mp.sssRadius = clampf(fv, 0.1f, 2.0f);
            hasExplicitSummary = true;
        } else if (field == "sssTint" && readFloat3(matJson, i, mp.sssTint)) {
            hasExplicitSummary = true;
        } else if (field == "hasCel" && readBool(matJson, i, bv)) {
            mp.hasCel = bv;
            hasExplicitSummary = true;
        } else if (field == "celBands" && readFloat(matJson, i, fv)) {
            mp.celBands = clampf(fv, 2.0f, 6.0f);
            hasExplicitSummary = true;
        } else if (field == "celSmoothness" && readFloat(matJson, i, fv)) {
            mp.celSmoothness = clampf(fv, 0.01f, 0.45f);
            hasExplicitSummary = true;
        } else if (field == "celRim" && readFloat(matJson, i, fv)) {
            mp.celRimStrength = clampf(fv, 0.0f, 1.5f);
            hasExplicitSummary = true;
        } else if (field == "celOutline" && readFloat(matJson, i, fv)) {
            mp.outlineStrength = clampf(fv, 0.0f, 1.5f);
            hasExplicitSummary = true;
        } else if (field == "celShadowTint" && readFloat3(matJson, i, mp.celShadowTint)) {
            hasExplicitSummary = true;
        } else if (field == "celRimColor" && readFloat3(matJson, i, mp.celRimColor)) {
            hasExplicitSummary = true;
        } else if (field == "celOutlineColor" && readFloat3(matJson, i, mp.celOutlineColor)) {
            hasExplicitSummary = true;
        } else if (field == "shadingModel" && readString(matJson, i, sv)) {
            mp.shadingModel = parseShadingModel(sv);
            if (mp.shadingModel == 1 || mp.shadingModel == 2) mp.hasCel = true;
            hasExplicitSummary = true;
        } else if (field == "pbrSpecular" && readFloat(matJson, i, fv)) {
            mp.pbrSpecular = clampf(fv, 0.0f, 1.0f);
            hasExplicitSummary = true;
        } else if (field == "aoStrength" && readFloat(matJson, i, fv)) {
            mp.aoStrength = clampf(fv, 0.0f, 1.0f);
            hasExplicitSummary = true;
        } else if (field == "clearcoat" && readFloat(matJson, i, fv)) {
            mp.clearcoat = clampf(fv, 0.0f, 1.0f);
            hasExplicitSummary = true;
        } else if (field == "alphaMode" && readString(matJson, i, sv)) {
            mp.alphaMode = parseAlphaMode(sv);
            hasExplicitSummary = true;
        } else if (field == "minOpacity" && readFloat(matJson, i, fv)) {
            mp.minOpacity = clampf(fv, 0.05f, 1.0f);
            hasExplicitSummary = true;
        } else if (field == "wholeBodyOpacity" && readFloat(matJson, i, fv)) {
            mp.wholeBodyOpacity = clampf(fv, 0.05f, 1.0f);
            hasExplicitWhole = true;
            hasExplicitSummary = true;
        } else if (field == "alphaCutoff" && readFloat(matJson, i, fv)) {
            mp.alphaCutoff = clampf(fv, 0.05f, 0.95f);
            hasExplicitSummary = true;
        } else if (field == "maskPath" && readString(matJson, i, sv)) {
            mp.maskPath = std::move(sv);
        } else if (field == "emissivePath" && readString(matJson, i, sv)) {
            mp.emissivePath = std::move(sv);
        } else if (field == "rampPath" && readString(matJson, i, sv)) {
            mp.rampPath = std::move(sv);
        } else if (field == "presets") {
            captureValueRaw(matJson, i, presetsRaw);
        } else {
            skipValue(matJson, i);
        }
        skipWs(matJson, i);
        if (i < matJson.size() && matJson[i] == ',') ++i;
    }

    if (!presetsRaw.empty()) {
        summarizePresetsMap(presetsRaw, mp, hasExplicitWhole);
    } else if (!hasExplicitSummary) {
        summarizePresetsMap(matJson, mp, false);
    }
    if (mp.hasCel && mp.shadingModel == 0) {
        mp.shadingModel = 1;
    }

    out = std::move(mp);
    return true;
}

std::vector<ParsedMaterialSummary> parseMaterialMapJson(const std::string& jsonText, const std::string& sourceTag) {
    std::vector<ParsedMaterialSummary> out;
    size_t i = 0;
    skipWs(jsonText, i);
    if (i >= jsonText.size() || jsonText[i] != '{') return out;
    ++i;
    while (i < jsonText.size()) {
        skipWs(jsonText, i);
        if (i < jsonText.size() && jsonText[i] == '}') break;
        std::string key;
        if (!readString(jsonText, i, key)) break;
        skipWs(jsonText, i);
        if (i >= jsonText.size() || jsonText[i] != ':') break;
        ++i;
        std::string valRaw;
        if (!captureValueRaw(jsonText, i, valRaw)) break;
        uint64_t mk = 0;
        parseHexKey(key, mk);
        ParsedMaterialSummary mp{};
        if (parseSingleMaterialSummary(valRaw, key, mk, mp)) {
            mp.sourceTag = sourceTag;
            out.push_back(std::move(mp));
        }
        skipWs(jsonText, i);
        if (i < jsonText.size() && jsonText[i] == ',') ++i;
    }
    return out;
}

void parseRigJson(const std::string& rigJson, ParsedRigInfo& out) {
    std::string raw;
    if (extractJsonFieldRaw(rigJson, "target", raw)) {
        size_t p = 0;
        readString(raw, p, out.target);
    }
    if (extractJsonFieldRaw(rigJson, "source", raw)) {
        size_t p = 0;
        readString(raw, p, out.sourceFile);
    }
    if (extractJsonFieldRaw(rigJson, "height", raw)) {
        size_t p = 0;
        float h = out.height;
        if (readFloat(raw, p, h) && h >= 0.1f && h <= 50.0f) out.height = h;
    }
    if (extractJsonFieldRaw(rigJson, "mappedCount", raw)) {
        size_t p = 0;
        float fv = 0.0f;
        if (readFloat(raw, p, fv)) out.mappedBoneCount = std::max(0, static_cast<int>(fv));
    } else if (extractJsonFieldRaw(rigJson, "boneMap", raw)) {
        out.mappedBoneCount = countJsonItems(raw);
    }
    if (extractJsonFieldRaw(rigJson, "placed", raw)) {
        out.placedCount = countJsonItems(raw);
    }
    if (extractJsonFieldRaw(rigJson, "hasOwnSkeleton", raw)) {
        size_t p = 0;
        readBool(raw, p, out.hasOwnSkeleton);
    }
    if (extractJsonFieldRaw(rigJson, "hasFpHead", raw)) {
        size_t p = 0;
        readBool(raw, p, out.hasFpHead);
    }
}

void parseIkJson(const std::string& ikJson, ParsedIkInfo& out) {
    out = ParsedIkInfo{};
    size_t i = 0;
    skipWs(ikJson, i);
    if (i >= ikJson.size() || ikJson[i] != '{') return;
    out.present = true;
    std::string raw;
    if (extractJsonFieldRaw(ikJson, "handScale", raw)) {
        size_t p = 0;
        float fv = 1.0f;
        if (readFloat(raw, p, fv)) out.handScale = clampf(fv, 0.35f, 2.5f);
    }
    if (extractJsonFieldRaw(ikJson, "userHandScale", raw)) {
        size_t p = 0;
        float fv = 1.0f;
        if (readFloat(raw, p, fv)) out.userHandScale = clampf(fv, 0.5f, 1.8f);
    }
    if (extractJsonFieldRaw(ikJson, "ankleHeight", raw)) {
        size_t p = 0;
        float fv = 0.09f;
        if (readFloat(raw, p, fv)) out.ankleHeight = clampf(fv, 0.01f, 0.5f);
    }
    if (extractJsonFieldRaw(ikJson, "heelDrop", raw)) {
        size_t p = 0;
        float fv = 0.0f;
        if (readFloat(raw, p, fv)) out.heelDrop = clampf(fv, -0.3f, 0.3f);
    }
    if (extractJsonFieldRaw(ikJson, "footSoleOffsetCm", raw)) {
        size_t p = 0;
        float fv = 0.0f;
        if (readFloat(raw, p, fv)) out.footSoleOffsetCm = clampf(fv, -20.0f, 20.0f);
    }
    if (extractJsonFieldRaw(ikJson, "handGripOffsetMm", raw)) {
        size_t p = 0;
        if (readFloat3(raw, p, out.handGripOffsetMm)) {
            for (int k = 0; k < 3; ++k) out.handGripOffsetMm[k] = clampf(out.handGripOffsetMm[k], -60.0f, 60.0f);
        }
    }
}

bool parseCharacterBuffer(
    const uint8_t* headerBytes,
    size_t headerSize,
    uint64_t totalFileSize,
    const std::string& fileName,
    CharacterRecord& out,
    std::string* errOut) {
    out = CharacterRecord{};
    out.fileName = fileName;
    out.fileSize = totalFileSize;
    if (!headerBytes || headerSize < 16) {
        if (errOut) *errOut = "file shorter than 16-byte GTA6CHAR header";
        return false;
    }
    if (std::memcmp(headerBytes, "GTA6CHAR", 8) != 0) {
        if (errOut) *errOut = "invalid magic (expected GTA6CHAR)";
        return false;
    }
    uint32_t fmt = 0, jsonLen = 0;
    std::memcpy(&fmt, headerBytes + 8, 4);
    std::memcpy(&jsonLen, headerBytes + 12, 4);
    if (fmt != 1u && fmt != 2u) {
        if (errOut) *errOut = "unsupported .character format version";
        return false;
    }
    if (jsonLen == 0u || jsonLen > kMaxHeaderJsonBytes) {
        if (errOut) *errOut = "invalid .character JSON header length";
        return false;
    }
    if (16u + static_cast<size_t>(jsonLen) > headerSize || 16ull + jsonLen > totalFileSize) {
        if (errOut) *errOut = "truncated .character JSON header";
        return false;
    }

    out.format = fmt;
    out.isFemale = (fmt == 2u);
    out.blobBase = (16ull + static_cast<uint64_t>(jsonLen) + 15ull) & ~15ull;
    out.fullHeaderJson.assign(reinterpret_cast<const char*>(headerBytes + 16), jsonLen);

    std::string raw;
    if (!extractJsonFieldRaw(out.fullHeaderJson, "id", raw)) {
        if (errOut) *errOut = "missing required 'id' field in .character header";
        return false;
    }
    {
        size_t p = 0;
        if (!readString(raw, p, out.id) || out.id.empty()) {
            if (errOut) *errOut = "empty 'id' field in .character header";
            return false;
        }
    }
    if (extractJsonFieldRaw(out.fullHeaderJson, "name", raw)) {
        size_t p = 0;
        readString(raw, p, out.name);
    }
    if (out.name.empty()) out.name = out.id;
    if (extractJsonFieldRaw(out.fullHeaderJson, "body", raw)) {
        size_t p = 0;
        std::string bodyStr;
        if (readString(raw, p, bodyStr) && equalsIgnoreCase(bodyStr, "female")) out.isFemale = true;
    }
    if (extractJsonFieldRaw(out.fullHeaderJson, "height", raw)) {
        size_t p = 0;
        float h = 1.80f;
        if (readFloat(raw, p, h) && h >= 0.1f && h <= 50.0f) out.height = h;
    }
    if (extractJsonFieldRaw(out.fullHeaderJson, "made", raw)) {
        size_t p = 0;
        readString(raw, p, out.made);
    }

    out.pedName = "csw_" + out.id + "_10";
    out.modelKey = computeModelKey(out.pedName);
    out.keyHex = formatKeyHex(out.modelKey);

    if (extractJsonFieldRaw(out.fullHeaderJson, "parts", raw)) {
        parsePartsTable(raw, out.blobBase, totalFileSize, out.parts);
    }

    // Populate baseline rig info from top-level fields even for legacy pre-v4 .character files.
    out.rig.target = out.isFemale ? "female" : "male";
    out.rig.height = out.height;
    out.rig.hasFpHead = out.parts.count("fphead") > 0;

    if (extractJsonFieldRaw(out.fullHeaderJson, "rig", raw) && !raw.empty() && raw[0] == '{') {
        out.rigJson = raw;
        out.hasRig = true;
        parseRigJson(out.rigJson, out.rig);
    }
    if (extractJsonFieldRaw(out.fullHeaderJson, "physics", raw) && !raw.empty() && (raw[0] == '[' || raw[0] == '{')) {
        out.physicsJson = raw;
        out.hasPhysics = true;
        inspectPhysicsMeta(out.physicsJson, out.rig);
    }
    if (extractJsonFieldRaw(out.fullHeaderJson, "facial", raw) && !raw.empty() && raw[0] == '{') {
        out.facialJson = raw;
        out.hasFacial = true;
        inspectFacialMeta(out.facialJson, out.rig);
    }
    if (extractJsonFieldRaw(out.fullHeaderJson, "firstPerson", raw) && !raw.empty() && raw[0] == '{') {
        out.firstPersonJson = raw;
        out.hasFirstPerson = true;
        inspectFpMeta(out.firstPersonJson, out.rig);
    }
    if (extractJsonFieldRaw(out.fullHeaderJson, "ik", raw) && !raw.empty() && raw[0] == '{') {
        out.ikJson = raw;
        parseIkJson(out.ikJson, out.ik);
    }
    if (extractJsonFieldRaw(out.fullHeaderJson, "materials", raw) && !raw.empty() && raw[0] == '{') {
        out.materialsJson = raw;
        if (parseSingleMaterialSummary(out.materialsJson, out.keyHex, out.modelKey, out.materials)) {
            out.materials.hasEmbeddedMask = out.parts.count("matmask") > 0;
            out.materials.hasEmbeddedEmissive = out.parts.count("emissive") > 0;
            out.materials.sourceTag = ".character:" + fileName;
            out.hasMaterials = true;
        }
    }

    // If legacy .character had no explicit "rig" object, synthesize a compact JSON object for consumers.
    if (!out.hasRig) {
        char buf[256];
        std::snprintf(
            buf, sizeof(buf),
            "{\"target\":\"%s\",\"height\":%.3f,\"hasOwnSkeleton\":true,\"hasFpHead\":%s}",
            out.rig.target.c_str(), out.rig.height, out.rig.hasFpHead ? "true" : "false");
        out.rigJson = buf;
    }

    return true;
}

bool readCharacterFileUtf8(const std::string& pathUtf8, CharacterRecord& out, std::string* errOut) {
    std::ifstream f(pathUtf8, std::ios::binary | std::ios::ate);
    if (!f) {
        if (errOut) *errOut = "cannot open .character file";
        return false;
    }
    const std::streamoff endPos = f.tellg();
    if (endPos < 16) {
        if (errOut) *errOut = "file smaller than 16 bytes";
        return false;
    }
    const uint64_t fileSize = static_cast<uint64_t>(endPos);
    f.seekg(0, std::ios::beg);
    uint8_t prefix[16]{};
    if (!f.read(reinterpret_cast<char*>(prefix), 16)) {
        if (errOut) *errOut = "failed reading 16-byte header";
        return false;
    }
    if (std::memcmp(prefix, "GTA6CHAR", 8) != 0) {
        if (errOut) *errOut = "invalid magic";
        return false;
    }
    uint32_t jsonLen = 0;
    std::memcpy(&jsonLen, prefix + 12, 4);
    if (jsonLen == 0u || jsonLen > kMaxHeaderJsonBytes || 16ull + jsonLen > fileSize) {
        if (errOut) *errOut = "invalid JSON length";
        return false;
    }
    std::vector<uint8_t> headBuf(16u + jsonLen);
    std::memcpy(headBuf.data(), prefix, 16);
    if (!f.read(reinterpret_cast<char*>(headBuf.data() + 16), static_cast<std::streamsize>(jsonLen))) {
        if (errOut) *errOut = "failed reading JSON header";
        return false;
    }
    const size_t slash = pathUtf8.find_last_of("/\\");
    const std::string fname = (slash == std::string::npos) ? pathUtf8 : pathUtf8.substr(slash + 1);
    if (!parseCharacterBuffer(headBuf.data(), headBuf.size(), fileSize, fname, out, errOut)) {
        return false;
    }
    out.filePathUtf8 = pathUtf8;
    // Eagerly read tiny atlasmeta JSON if embedded (< 1 MiB) so callers have UV region metadata ready.
    const auto itMeta = out.parts.find("atlasmeta");
    if (itMeta != out.parts.end() && itMeta->second.length > 0 && itMeta->second.length <= (1u << 20)) {
        std::vector<uint8_t> blob;
        if (readCharacterPartUtf8(out, "atlasmeta", blob, true, nullptr)) {
            out.atlasMetaJson.assign(reinterpret_cast<const char*>(blob.data()), blob.size());
        }
    }
    return true;
}

bool readCharacterPartUtf8(
    const CharacterRecord& rec,
    const std::string& partName,
    std::vector<uint8_t>& outBytes,
    bool verifyChecksum,
    std::string* errOut) {
    outBytes.clear();
    const auto it = rec.parts.find(partName);
    if (it == rec.parts.end()) {
        if (errOut) *errOut = "part not present in .character";
        return false;
    }
    const PartRef& ref = it->second;
    if (ref.length == 0 || ref.length > kMaxPartBlobBytes) {
        if (errOut) *errOut = "part size out of safe bounds";
        return false;
    }
    if (rec.blobBase > rec.fileSize || ref.offset > rec.fileSize - rec.blobBase ||
        ref.length > rec.fileSize - rec.blobBase - ref.offset) {
        if (errOut) *errOut = "part extends past EOF";
        return false;
    }
    std::ifstream f(rec.filePathUtf8, std::ios::binary);
    if (!f) {
        if (errOut) *errOut = "cannot reopen .character for blob read";
        return false;
    }
    f.seekg(static_cast<std::streamoff>(rec.blobBase + ref.offset), std::ios::beg);
    outBytes.resize(static_cast<size_t>(ref.length));
    if (!f.read(reinterpret_cast<char*>(outBytes.data()), static_cast<std::streamsize>(ref.length))) {
        outBytes.clear();
        if (errOut) *errOut = "truncated read of .character part blob";
        return false;
    }
    if (verifyChecksum && ref.sha256.size() == 64) {
        const std::string actual = sha256Hex(outBytes.data(), outBytes.size());
        if (!equalsIgnoreCase(actual, ref.sha256)) {
            outBytes.clear();
            if (errOut) *errOut = "SHA-256 mismatch on .character part blob";
            return false;
        }
    }
    return true;
}

#ifdef _WIN32
bool readCharacterFileW(const std::wstring& pathW, const std::string& fileNameUtf8, CharacterRecord& out, std::string* errOut) {
    HANDLE f = CreateFileW(pathW.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        if (errOut) *errOut = "CreateFileW failed for .character";
        return false;
    }
    LARGE_INTEGER li{};
    if (!GetFileSizeEx(f, &li) || li.QuadPart < 16) {
        CloseHandle(f);
        if (errOut) *errOut = "file smaller than 16 bytes";
        return false;
    }
    const uint64_t fileSize = static_cast<uint64_t>(li.QuadPart);
    uint8_t prefix[16]{};
    DWORD got = 0;
    if (!ReadFile(f, prefix, 16, &got, nullptr) || got != 16) {
        CloseHandle(f);
        if (errOut) *errOut = "ReadFile failed on 16-byte header";
        return false;
    }
    if (std::memcmp(prefix, "GTA6CHAR", 8) != 0) {
        CloseHandle(f);
        if (errOut) *errOut = "invalid magic";
        return false;
    }
    uint32_t jsonLen = 0;
    std::memcpy(&jsonLen, prefix + 12, 4);
    if (jsonLen == 0u || jsonLen > kMaxHeaderJsonBytes || 16ull + jsonLen > fileSize) {
        CloseHandle(f);
        if (errOut) *errOut = "invalid JSON header length";
        return false;
    }
    std::vector<uint8_t> headBuf(16u + jsonLen);
    std::memcpy(headBuf.data(), prefix, 16);
    DWORD totalRead = 0;
    while (totalRead < jsonLen) {
        DWORD chunk = 0;
        if (!ReadFile(f, headBuf.data() + 16 + totalRead, jsonLen - totalRead, &chunk, nullptr) || chunk == 0) {
            CloseHandle(f);
            if (errOut) *errOut = "truncated JSON header read";
            return false;
        }
        totalRead += chunk;
    }
    CloseHandle(f);

    if (!parseCharacterBuffer(headBuf.data(), headBuf.size(), fileSize, fileNameUtf8, out, errOut)) {
        return false;
    }
    out.filePathW = pathW;
    const auto itMeta = out.parts.find("atlasmeta");
    if (itMeta != out.parts.end() && itMeta->second.length > 0 && itMeta->second.length <= (1u << 20)) {
        std::vector<uint8_t> blob;
        if (readCharacterPartW(out, "atlasmeta", blob, true, nullptr)) {
            out.atlasMetaJson.assign(reinterpret_cast<const char*>(blob.data()), blob.size());
        }
    }
    return true;
}

bool readCharacterPartW(
    const CharacterRecord& rec,
    const std::string& partName,
    std::vector<uint8_t>& outBytes,
    bool verifyChecksum,
    std::string* errOut) {
    outBytes.clear();
    if (rec.filePathW.empty()) {
        return readCharacterPartUtf8(rec, partName, outBytes, verifyChecksum, errOut);
    }
    const auto it = rec.parts.find(partName);
    if (it == rec.parts.end()) {
        if (errOut) *errOut = "part not present in .character";
        return false;
    }
    const PartRef& ref = it->second;
    if (ref.length == 0 || ref.length > kMaxPartBlobBytes) {
        if (errOut) *errOut = "part size out of safe bounds";
        return false;
    }
    if (rec.blobBase > rec.fileSize || ref.offset > rec.fileSize - rec.blobBase ||
        ref.length > rec.fileSize - rec.blobBase - ref.offset) {
        if (errOut) *errOut = "part extends past EOF";
        return false;
    }
    HANDLE f = CreateFileW(rec.filePathW.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        if (errOut) *errOut = "CreateFileW failed on blob read";
        return false;
    }
    LARGE_INTEGER seekPos{};
    seekPos.QuadPart = static_cast<LONGLONG>(rec.blobBase + ref.offset);
    if (!SetFilePointerEx(f, seekPos, nullptr, FILE_BEGIN)) {
        CloseHandle(f);
        if (errOut) *errOut = "SetFilePointerEx failed";
        return false;
    }
    outBytes.resize(static_cast<size_t>(ref.length));
    size_t gotTotal = 0;
    while (gotTotal < outBytes.size()) {
        const DWORD want = static_cast<DWORD>(std::min<size_t>(outBytes.size() - gotTotal, 1u << 20));
        DWORD chunk = 0;
        if (!ReadFile(f, outBytes.data() + gotTotal, want, &chunk, nullptr) || chunk == 0) {
            CloseHandle(f);
            outBytes.clear();
            if (errOut) *errOut = "truncated ReadFile on blob";
            return false;
        }
        gotTotal += chunk;
    }
    CloseHandle(f);
    if (verifyChecksum && ref.sha256.size() == 64) {
        const std::string actual = sha256Hex(outBytes.data(), outBytes.size());
        if (!equalsIgnoreCase(actual, ref.sha256)) {
            outBytes.clear();
            if (errOut) *errOut = "SHA-256 mismatch on .character part blob";
            return false;
        }
    }
    return true;
}
#endif

void fillCharacterMetaC(const CharacterRecord& rec, ViceCharacterMeta& out) {
    std::memset(&out, 0, sizeof(out));
    out.size = sizeof(ViceCharacterMeta);
    out.modelKey = rec.modelKey;
    std::snprintf(out.id, sizeof(out.id), "%s", rec.id.c_str());
    std::snprintf(out.name, sizeof(out.name), "%s", rec.name.c_str());
    std::snprintf(out.fileName, sizeof(out.fileName), "%s", rec.fileName.c_str());
    std::snprintf(out.pedName, sizeof(out.pedName), "%s", rec.pedName.c_str());
    out.height = rec.height;
    out.isFemale = rec.isFemale ? 1 : 0;
    out.hasMaterials = rec.hasMaterials ? 1 : 0;
    out.hasPhysics = rec.hasPhysics ? 1 : 0;
    out.hasRig = (rec.hasRig || !rec.rigJson.empty()) ? 1 : 0;
    out.hasFacial = rec.hasFacial ? 1 : 0;
    out.hasFirstPerson = rec.hasFirstPerson ? 1 : 0;
    out.hasIk = rec.ik.present ? 1 : 0;
    out.hasMatMaskBlob = rec.parts.count("matmask") > 0 ? 1 : 0;
    out.hasEmissiveBlob = rec.parts.count("emissive") > 0 ? 1 : 0;
    out.hasAtlasMetaBlob = rec.parts.count("atlasmeta") > 0 ? 1 : 0;
    out.physicsMode = rec.rig.physicsMode;
}

void fillMaterialProfileC(const ParsedMaterialSummary& src, ViceMaterialProfileC& out) {
    std::memset(&out, 0, sizeof(out));
    out.size = sizeof(ViceMaterialProfileC);
    out.modelKey = src.modelKey;
    std::snprintf(out.key, sizeof(out.key), "%s", src.key.c_str());
    out.alphaMode = src.alphaMode;
    out.minOpacity = src.minOpacity;
    out.wholeBodyOpacity = src.wholeBodyOpacity;
    out.alphaCutoff = src.alphaCutoff;
    out.hasSss = src.hasSss ? 1 : 0;
    out.sssStrength = src.sssStrength;
    out.sssRadius = src.sssRadius;
    std::memcpy(out.sssTint, src.sssTint, sizeof(out.sssTint));
    out.hasEmissive = src.hasEmissive ? 1 : 0;
    out.emissiveScale = src.emissiveScale;
    std::memcpy(out.emissiveColor, src.emissiveColor, sizeof(out.emissiveColor));
    out.hasCel = src.hasCel ? 1 : 0;
    out.celBands = src.celBands;
    out.celSmoothness = src.celSmoothness;
    out.celRimStrength = src.celRimStrength;
    out.outlineStrength = src.outlineStrength;
    std::memcpy(out.celShadowTint, src.celShadowTint, sizeof(out.celShadowTint));
    out.meanRoughness = src.meanRoughness;
    out.meanMetallic = src.meanMetallic;
    out.presetCount = src.presetCount;
    out.hasEmbeddedMask = src.hasEmbeddedMask ? 1 : 0;
    out.hasEmbeddedEmissive = src.hasEmbeddedEmissive ? 1 : 0;
    std::snprintf(out.maskPath, sizeof(out.maskPath), "%s", src.maskPath.c_str());
    std::snprintf(out.emissivePath, sizeof(out.emissivePath), "%s", src.emissivePath.c_str());
    std::snprintf(out.rampPath, sizeof(out.rampPath), "%s", src.rampPath.c_str());
    std::snprintf(out.sourceTag, sizeof(out.sourceTag), "%s", src.sourceTag.c_str());
    out.shadingModel = src.shadingModel;
    out.pbrSpecular = src.pbrSpecular;
    out.aoStrength = src.aoStrength;
    out.clearcoat = src.clearcoat;
    std::memcpy(out.celRimColor, src.celRimColor, sizeof(out.celRimColor));
    std::memcpy(out.celOutlineColor, src.celOutlineColor, sizeof(out.celOutlineColor));
}

void fillRigInfoC(const CharacterRecord& rec, ViceCharacterRigC& out) {
    std::memset(&out, 0, sizeof(out));
    out.size = sizeof(ViceCharacterRigC);
    out.modelKey = rec.modelKey;
    std::snprintf(out.target, sizeof(out.target), "%s", rec.rig.target.c_str());
    out.height = rec.rig.height > 0.05f ? rec.rig.height : rec.height;
    out.mappedBoneCount = rec.rig.mappedBoneCount;
    out.placedCount = rec.rig.placedCount;
    out.hasOwnSkeleton = rec.rig.hasOwnSkeleton ? 1 : 0;
    out.hasFpHead = rec.rig.hasFpHead ? 1 : 0;
    out.physicsBoneCount = rec.rig.physicsBoneCount;
    out.physicsColliderCount = rec.rig.physicsColliderCount;
    out.physicsLinkCount = rec.rig.physicsLinkCount;
    out.physicsMode = rec.rig.physicsMode;
    out.arkitCount = rec.rig.arkitCount;
    out.fpEyeHeight = rec.rig.fpEyeHeight;
    out.ikHandScale = rec.ik.handScale;
    out.ikUserHandScale = rec.ik.userHandScale;
    std::memcpy(out.ikHandGripOffsetMm, rec.ik.handGripOffsetMm, sizeof(out.ikHandGripOffsetMm));
    out.ikAnkleHeight = rec.ik.ankleHeight;
    out.ikHeelDrop = rec.ik.heelDrop;
    out.ikFootSoleOffsetCm = rec.ik.footSoleOffsetCm;
    out.physicsSchemaVersion = rec.rig.physicsSchemaVersion;
    out.clothComponentCount = rec.rig.clothComponentCount;
    out.meshClothNodeCount = rec.rig.meshClothNodeCount;
}

}  // namespace vicematerials
