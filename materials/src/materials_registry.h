// Thread-safe character materials & configuration registry backing ViceMaterials.dll and fallback readers.
// Merges loader/*.json < Custom Characters/*.character < VicePeds.*.json < ViceCel/materials/*.json,
// watches live file timestamps for hot-reload, and decodes embedded matmask/emissive PNGs in memory via WIC.
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "../include/vicematerials_api.h"
#include "character_reader.h"

namespace vicematerials {

struct DecodedTextureRGBA {
    uint64_t modelKey = 0;
    int texKind = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;
    uint64_t lastUseTick = 0;
    bool valid() const {
        return width > 0 && height > 0 && rgba.size() == static_cast<size_t>(width) * height * 4u;
    }
};

class MaterialsRegistry {
public:
    using LogCallback = void (*)(const char*);

    MaterialsRegistry() = default;

    void setModsDir(const std::wstring& modsDir);
    void setModsDirUtf8(const std::string& modsDirUtf8);  // portable entry point for Linux/unit tests
    void setLogCallback(LogCallback cb);

    // Scans .character files and JSON overlays, rebuilding the unified character & material tables.
    int reload();

    // Checks whether any .character or JSON config file changed on disk; triggers reload() if so.
    bool checkHotReload();

    int characterCount() const;
    bool getCharacterMeta(int index, ViceCharacterMeta& out) const;
    bool findCharacterByKey(uint64_t modelKey, ViceCharacterMeta& out) const;
    bool findMaterialProfile(uint64_t modelKey, ViceMaterialProfileC& out) const;
    bool getCharacterRigInfo(uint64_t modelKey, ViceCharacterRigC& out) const;

    // Returns UTF-8 JSON for a single modelKey's section, or a merged keyed map across ALL characters when modelKey == 0.
    std::string getConfigJson(uint64_t modelKey, ViceConfigSection section) const;

    // Decodes a character's embedded matmask or emissive PNG (from .character or disk fallback) into RGBA8.
    bool loadTextureRGBA(
        uint64_t modelKey,
        ViceTextureKind kind,
        uint32_t& outW,
        uint32_t& outH,
        std::vector<uint8_t>* outRgba) const;

    void setRendererOwner(uint32_t owner);
    uint32_t rendererOwner() const;

    ViceMaterialsDiagnostics diagnostics() const;

    // ---- Portable in-memory ingestion helpers for unit tests ----
    void clear();
    bool ingestCharacterRecord(CharacterRecord rec);
    void mergeMaterialOverlayJson(const std::string& jsonText, const std::string& sourceTag);
    void mergeSectionOverlayJson(ViceConfigSection section, const std::string& jsonText, bool overwriteExisting);

private:
    mutable std::mutex mu_;
    std::wstring modsDirW_;
    std::string modsDirUtf8_;
    LogCallback logCb_ = nullptr;

    std::vector<CharacterRecord> characters_;
    std::vector<ParsedMaterialSummary> materials_;
    // Merged per-key raw JSON maps for each section (key is 16-hex modelKey, "jason", or "lucia").
    std::map<std::string, std::string> sectionJson_[8];
    // Story-slot parsed IK records ("jason" / "lucia") when present outside .character files.
    std::map<std::string, ParsedIkInfo> storyIk_;
    std::map<std::string, ParsedRigInfo> storyRig_;

    mutable std::vector<DecodedTextureRGBA> texCache_;
    mutable uint64_t texUseCounter_ = 0;
    mutable int decodedTexCount_ = 0;

    uint64_t reloadRevision_ = 0;
    uint64_t lastWatchStamp_ = 0;
    int scannedCharFiles_ = 0;
    int embeddedTexCount_ = 0;
    std::string lastError_;
    std::atomic<uint32_t> rendererOwner_{VICEMATERIALS_OWNER_NONE};

    void upsertMaterialLocked(const ParsedMaterialSummary& mp, bool overwriteExisting);
    void upsertSectionLocked(ViceConfigSection section, const std::string& key, const std::string& rawJson, bool overwriteExisting);
    void ingestSectionMapLocked(ViceConfigSection section, const std::string& mapJson, bool overwriteExisting);
    const CharacterRecord* findCharLocked(uint64_t modelKey) const;
    const ParsedMaterialSummary* findMaterialLocked(uint64_t modelKey) const;
    uint64_t computeWatchStampLocked() const;
    std::string buildMergedMapLocked(ViceConfigSection section) const;
};

}  // namespace vicematerials
