// Portable C++17 GTA6CHAR (.character) binary container parser, JSON section extractor,
// material summarizer, rig/IK parser, and SHA-256 verified lazy blob reader.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "../include/vicematerials_api.h"

namespace vicematerials {

struct PartRef {
    uint64_t offset = 0;  // relative to blobBase (16-byte aligned end of header)
    uint64_t length = 0;
    std::string sha256;   // 64 lowercase hex chars (optional)
    bool valid() const { return length > 0; }
};

struct ParsedMaterialSummary {
    std::string key;
    uint64_t modelKey = 0;
    int alphaMode = 0;             // 0=OPAQUE, 1=MASK, 2=BLEND
    float minOpacity = 1.0f;
    float wholeBodyOpacity = 1.0f;
    float alphaCutoff = 0.5f;
    bool hasSss = false;
    float sssStrength = 0.0f;
    float sssRadius = 0.5f;
    float sssTint[3] = {1.0f, 0.36f, 0.22f};
    bool hasEmissive = false;
    float emissiveScale = 0.0f;
    float emissiveColor[3] = {1.0f, 1.0f, 1.0f};
    bool hasCel = false;
    float celBands = 3.0f;
    float celSmoothness = 0.08f;
    float celRimStrength = 0.45f;
    float outlineStrength = 0.45f;
    float celShadowTint[3] = {0.80f, 0.76f, 0.92f};
    float celRimColor[3] = {1.0f, 0.96f, 0.92f};
    float celOutlineColor[3] = {0.06f, 0.05f, 0.08f};
    int shadingModel = 0;  // 0=pbr, 1=cel, 2=hybrid
    float pbrSpecular = 0.20f;
    float aoStrength = 1.0f;
    float clearcoat = 0.0f;
    float meanRoughness = 0.85f;
    float meanMetallic = 0.0f;
    int presetCount = 0;
    bool hasEmbeddedMask = false;
    bool hasEmbeddedEmissive = false;
    std::string maskPath;
    std::string emissivePath;
    std::string rampPath;
    std::string sourceTag;
};

struct ParsedRigInfo {
    std::string target = "male";
    std::string sourceFile;
    float height = 1.80f;
    int mappedBoneCount = 0;
    int placedCount = 0;
    bool hasOwnSkeleton = true;
    bool hasFpHead = false;
    int physicsBoneCount = 0;
    int physicsColliderCount = 0;
    int physicsLinkCount = 0;
    int physicsMode = 0;  // 0=none/legacy, 1=simple, 2=advanced
    int physicsSchemaVersion = 0;  // 1=v1 array, 2=v2 object, 3=v3 ViceCloth
    int clothComponentCount = 0;
    int meshClothNodeCount = 0;
    int arkitCount = 0;
    float fpEyeHeight = 1.68f;
};

struct ParsedIkInfo {
    float handScale = 1.0f;
    float userHandScale = 1.0f;
    float handGripOffsetMm[3] = {0.0f, 0.0f, 0.0f};
    float ankleHeight = 0.09f;
    float heelDrop = 0.0f;
    float footSoleOffsetCm = 0.0f;
    bool present = false;
};

struct CharacterRecord {
    std::string filePathUtf8;  // UTF-8 path on disk (for lazy blob reads)
    std::wstring filePathW;    // Windows wide path (empty on non-Windows)
    std::string fileName;
    uint32_t format = 1;       // 1 = male, 2 = female
    uint64_t blobBase = 0;     // byte offset in file where binary blobs start
    uint64_t fileSize = 0;

    std::string id;
    std::string name;
    std::string pedName;       // "csw_<id>_10"
    std::string keyHex;        // 16 lowercase hex chars of modelKey
    uint64_t modelKey = 0;
    float height = 1.80f;
    bool isFemale = false;
    std::string made;

    std::string fullHeaderJson;
    std::string materialsJson;
    std::string physicsJson;
    std::string rigJson;
    std::string facialJson;
    std::string firstPersonJson;
    std::string ikJson;
    std::string atlasMetaJson;

    std::map<std::string, PartRef> parts;
    ParsedMaterialSummary materials{};
    bool hasMaterials = false;
    ParsedRigInfo rig{};
    bool hasRig = false;
    ParsedIkInfo ik{};
    bool hasPhysics = false;
    bool hasFacial = false;
    bool hasFirstPerson = false;
};

// Portable SHA-256 returning 64 lowercase hex characters.
std::string sha256Hex(const uint8_t* data, size_t len);

// Computes GTA VI 64-bit model key (MurmurHash3 x64_128 low 64 bits of lowercase name).
uint64_t computeModelKey(const std::string& pedName);
std::string formatKeyHex(uint64_t key);
bool parseHexKey(const std::string& hex, uint64_t& out);

// Extracts a top-level raw JSON value slice (object, array, string, number, bool) from a JSON object string.
bool extractJsonFieldRaw(const std::string& objJson, const std::string& fieldName, std::string& outRaw);

// Parses a single character's materials JSON (either summarized object or raw per-material preset map).
bool parseSingleMaterialSummary(
    const std::string& matJson,
    const std::string& keyStr,
    uint64_t modelKey,
    ParsedMaterialSummary& out);

// Parses a keyed map of material profiles (loader/materials.json, VicePeds.materials.json, ViceCel/materials/*.json).
std::vector<ParsedMaterialSummary> parseMaterialMapJson(const std::string& jsonText, const std::string& sourceTag);

// Parses a single character's rig JSON object (with fallback height/female from header).
void parseRigJson(const std::string& rigJson, ParsedRigInfo& out);

// Parses a single character's ik JSON object.
void parseIkJson(const std::string& ikJson, ParsedIkInfo& out);

// Parses a GTA6CHAR binary buffer in memory (header + bounds validation of parts against totalSize).
bool parseCharacterBuffer(
    const uint8_t* headerBytes,
    size_t headerSize,
    uint64_t totalFileSize,
    const std::string& fileName,
    CharacterRecord& out,
    std::string* errOut = nullptr);

// Reads only the GTA6CHAR header (and optional small atlasmeta blob) from disk via UTF-8 path (portable).
bool readCharacterFileUtf8(const std::string& pathUtf8, CharacterRecord& out, std::string* errOut = nullptr);

// Lazily reads an embedded binary part blob from a .character file, verifying bounds and optional SHA-256.
bool readCharacterPartUtf8(
    const CharacterRecord& rec,
    const std::string& partName,
    std::vector<uint8_t>& outBytes,
    bool verifyChecksum = true,
    std::string* errOut = nullptr);

#ifdef _WIN32
bool readCharacterFileW(const std::wstring& pathW, const std::string& fileNameUtf8, CharacterRecord& out, std::string* errOut = nullptr);
bool readCharacterPartW(
    const CharacterRecord& rec,
    const std::string& partName,
    std::vector<uint8_t>& outBytes,
    bool verifyChecksum = true,
    std::string* errOut = nullptr);
#endif

// Converts internal structs into C-ABI structs safely.
void fillCharacterMetaC(const CharacterRecord& rec, ViceCharacterMeta& out);
void fillMaterialProfileC(const ParsedMaterialSummary& src, ViceMaterialProfileC& out);
void fillRigInfoC(const CharacterRecord& rec, ViceCharacterRigC& out);

}  // namespace vicematerials
