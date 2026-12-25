// Portable C++17 unit tests for ViceMaterials.dll / ViceMaterials.asi core:
// verifies GTA6CHAR binary header parsing, deterministic modelKey hashing, SHA-256 part verification,
// multi-source merge priority (loader/*.json < .character < VicePeds.*.json < ViceCel/materials/*.json),
// all 6 character config sections (Materials, Physics Simple/Advanced, Rig, Facial, FirstPerson, IK),
// embedded matmask/emissive PNG blob loading, hot-reload detection, and renderer ownership arbitration.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "character_reader.h"
#include "materials_registry.h"

namespace {

int g_fail = 0;

void check(bool ok, const char* msg) {
    if (ok) {
        std::printf("ok   %s\n", msg);
    } else {
        std::printf("FAIL %s\n", msg);
        ++g_fail;
    }
}

std::vector<uint8_t> makeMinimalPngHeader(uint32_t w, uint32_t h) {
    std::vector<uint8_t> out = {
        0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au,
        0, 0, 0, 13, 'I', 'H', 'D', 'R',
        static_cast<uint8_t>((w >> 24) & 0xFFu), static_cast<uint8_t>((w >> 16) & 0xFFu),
        static_cast<uint8_t>((w >> 8) & 0xFFu), static_cast<uint8_t>(w & 0xFFu),
        static_cast<uint8_t>((h >> 24) & 0xFFu), static_cast<uint8_t>((h >> 16) & 0xFFu),
        static_cast<uint8_t>((h >> 8) & 0xFFu), static_cast<uint8_t>(h & 0xFFu),
        8, 6, 0, 0, 0, 0, 0, 0, 0,
    };
    return out;
}

std::vector<uint8_t> buildSyntheticCharacter(
    uint32_t format,
    const std::string& metaWithoutPartsClosingBrace,
    const std::vector<std::pair<std::string, std::vector<uint8_t>>>& blobs) {
    std::vector<uint8_t> data;
    std::string partsJson = "{";
    for (size_t i = 0; i < blobs.size(); ++i) {
        while (data.size() % 16u != 0u) data.push_back(0u);
        const size_t off = data.size();
        const auto& bytes = blobs[i].second;
        const std::string hash = vicematerials::sha256Hex(bytes.data(), bytes.size());
        if (i > 0) partsJson.push_back(',');
        partsJson += "\"" + blobs[i].first + "\":[" + std::to_string(off) + "," +
                     std::to_string(bytes.size()) + ",\"" + hash + "\"]";
        data.insert(data.end(), bytes.begin(), bytes.end());
    }
    partsJson.push_back('}');

    std::string prefix = metaWithoutPartsClosingBrace;
    while (!prefix.empty() && (prefix.back() == ' ' || prefix.back() == '\n' || prefix.back() == '\r')) prefix.pop_back();
    if (!prefix.empty() && prefix.back() == '}') prefix.pop_back();
    const std::string fullJson = prefix + ",\"parts\":" + partsJson + "}";
    const uint32_t jsonLen = static_cast<uint32_t>(fullJson.size());

    std::vector<uint8_t> out(16u + jsonLen);
    std::memcpy(out.data(), "GTA6CHAR", 8);
    std::memcpy(out.data() + 8, &format, 4);
    std::memcpy(out.data() + 12, &jsonLen, 4);
    std::memcpy(out.data() + 16, fullJson.data(), jsonLen);
    while (out.size() % 16u != 0u) out.push_back(0u);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

void writeFileBytes(const std::filesystem::path& p, const std::vector<uint8_t>& bytes) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void writeFileText(const std::filesystem::path& p, const std::string& text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
}

}  // namespace

int main() {
    namespace fs = std::filesystem;

    // 1. Verify FIPS 180-4 SHA-256 against NIST test vector ("abc").
    {
        const std::string abc = "abc";
        const std::string got = vicematerials::sha256Hex(reinterpret_cast<const uint8_t*>(abc.data()), abc.size());
        check(got == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
              "sha256Hex matches NIST 'abc' reference digest");
    }

    // 2. Verify deterministic 64-bit modelKey hashing matches GTA VI / Rust name64.
    {
        const uint64_t k1 = vicematerials::computeModelKey("csw_sakura_10");
        const uint64_t k2 = vicematerials::computeModelKey("CSW_SAKURA_10");
        check(k1 != 0 && k1 == k2, "computeModelKey is case-insensitive and deterministic");
        const std::string hex = vicematerials::formatKeyHex(k1);
        uint64_t parsed = 0;
        check(hex.size() == 16 && vicematerials::parseHexKey(hex, parsed) && parsed == k1,
              "formatKeyHex / parseHexKey roundtrip exact 64-bit key");
    }

    // 3. Create temporary VODKA mods directory and write v2 female .character + legacy v1 male .character.
    const fs::path tmpRoot = fs::temp_directory_path() / "vicematerials_unit_test";
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);
    const fs::path customDir = tmpRoot / "Custom Characters";
    const fs::path loaderDir = customDir / "loader";
    const fs::path overrideDir = tmpRoot / "ViceCel" / "materials";
    fs::create_directories(loaderDir);
    fs::create_directories(overrideDir);

    const std::vector<uint8_t> maskPng = makeMinimalPngHeader(256, 256);
    const std::vector<uint8_t> emisPng = makeMinimalPngHeader(128, 128);
    const std::string atlasMetaStr = "{\"width\":2048,\"height\":2048,\"regions\":[{\"name\":\"Skin\",\"cel\":true}]}";
    const std::vector<uint8_t> atlasMetaBytes(atlasMetaStr.begin(), atlasMetaStr.end());

    const std::string sakuraMeta =
        "{\"id\":\"sakura\",\"name\":\"Sakura Anime\",\"body\":\"female\",\"height\":1.64,\"made\":\"2026-12-23\","
        "\"rig\":{\"target\":\"female\",\"source\":\"sakura.vrm\",\"height\":1.64,\"mappedCount\":54,\"placed\":[\"head\",\"L.foot\"],\"hasOwnSkeleton\":true,\"hasFpHead\":true},"
        "\"physics\":{\"version\":2,\"mode\":\"simple\",\"simple\":{\"preset\":\"anime_flow\",\"bounciness\":1.15,\"softness\":1.25},"
        "\"bones\":[{\"bone\":\"Ponytail_Root\",\"stiffness\":10,\"damping\":0.30,\"maxAngle\":50,\"jointType\":\"ball\"},"
        "{\"bone\":\"SEC_L_Full_Breast\",\"stiffness\":20,\"damping\":0.42,\"maxAngle\":18,\"jointType\":\"elliptical\"}],"
        "\"colliders\":[{\"name\":\"Head\",\"type\":\"sphere\",\"bone\":\"SKEL_Head\",\"radius\":0.11}],"
        "\"boneConstraints\":[{\"boneA\":\"Ponytail_Root\",\"boneB\":\"SEC_L_Full_Breast\",\"restLength\":0.18,\"compliance\":\"leather\"}]},"
        "\"facial\":{\"hasFacial\":true,\"arkitCount\":52,\"jaw\":\"FB_Jaw\",\"eyeL\":\"FB_L_Eyeball\",\"eyeR\":\"FB_R_Eyeball\"},"
        "\"materials\":{\"hasAlpha\":true,\"alphaMode\":\"MASK\",\"alphaCutoff\":0.45,\"wholeBodyOpacity\":1.0,"
        "\"hasSss\":true,\"sssStrength\":0.72,\"sssRadius\":0.6,\"sssTint\":[1.0,0.38,0.24],"
        "\"hasEmissive\":true,\"emissiveScale\":1.95,\"emissiveColor\":[0.2,0.85,1.0],"
        "\"hasCel\":true,\"celBands\":3.0,\"celSmoothness\":0.06,\"celRim\":0.65,\"celOutline\":0.55,\"celShadowTint\":[0.78,0.72,0.92],"
        "\"presets\":{\"Skin\":{\"preset\":\"cel_skin\",\"roughness\":0.60,\"metallic\":0.0,\"subsurface\":0.72,\"celEnabled\":true},"
        "\"Visor\":{\"preset\":\"emissive\",\"roughness\":0.20,\"metallic\":0.80,\"emissive\":1.95}}},"
        "\"firstPerson\":{\"enabled\":true,\"hasFpHead\":true,\"fpLayer\":\"eyewear\",\"eyeHeight\":1.53,\"headTris\":3100,\"bodyTris\":14200},"
        "\"ik\":{\"handScale\":0.94,\"userHandScale\":1.05,\"handGripOffsetMm\":[3.5,-1.5,2.0],\"ankleHeight\":0.08,\"heelDrop\":0.02,\"footSoleOffsetCm\":1.2}}";

    const auto sakuraBlob = buildSyntheticCharacter(2u, sakuraMeta, {
        {"matmask", maskPng},
        {"emissive", emisPng},
        {"atlasmeta", atlasMetaBytes},
    });
    const fs::path sakuraPath = customDir / "Sakura Anime.character";
    writeFileBytes(sakuraPath, sakuraBlob);

    // Legacy v1 male .character without rig/ik/simple mode, with raw per-material preset map (un-summarized).
    const std::string heroMeta =
        "{\"id\":\"iron_hero\",\"name\":\"Iron Hero\",\"body\":\"male\",\"height\":1.91,"
        "\"physics\":[{\"bone\":\"PH_BackpackPlayer\",\"stiffness\":18,\"damping\":0.45,\"maxAngle\":25}],"
        "\"materials\":{\"Armor\":{\"preset\":\"metal\",\"roughness\":0.22,\"metallic\":0.95,\"emissive\":2.2,\"emissiveColor\":[0.1,0.7,1.0]}}}";
    const auto heroBlob = buildSyntheticCharacter(1u, heroMeta, {});
    writeFileBytes(customDir / "Iron Hero.character", heroBlob);

    // Corrupted .character (bad magic) must be safely skipped without crashing.
    writeFileText(customDir / "Broken.character", "NOT_A_CHAR_FILE_1234567890");

    // Stale loader/materials.json (lower priority than .character!)
    const uint64_t sakuraKey = vicematerials::computeModelKey("csw_sakura_10");
    const uint64_t heroKey = vicematerials::computeModelKey("csw_iron_hero_10");
    const std::string sakuraHex = vicematerials::formatKeyHex(sakuraKey);
    const std::string heroHex = vicematerials::formatKeyHex(heroKey);

    writeFileText(loaderDir / "materials.json",
                  "{\"" + sakuraHex + "\":{\"hasCel\":false,\"emissiveScale\":0.10,\"sssStrength\":0.0}}");

    // Story-slot Jason material + IK overlay
    writeFileText(tmpRoot / "VicePeds.materials.json",
                  "{\"jason\":{\"hasCel\":true,\"celBands\":4.0,\"sssStrength\":0.50,\"hasSss\":true}}");
    writeFileText(tmpRoot / "VicePeds.ik.json",
                  "{\"jason\":{\"handScale\":1.02,\"userHandScale\":1.08,\"handGripOffsetMm\":[2,0,-1],\"footSoleOffsetCm\":0.5}}");

    // User drop-in override on heroKey (highest priority: overrides .character emissiveScale 2.2 -> 3.4)
    writeFileText(overrideDir / "iron_hero_override.json",
                  "{\"" + heroHex + "\":{\"hasEmissive\":true,\"emissiveScale\":3.4,\"hasCel\":true,\"celBands\":2.5}}");

    // 4. Reload MaterialsRegistry directly against temporary mods folder.
    vicematerials::MaterialsRegistry reg;
    reg.setModsDirUtf8(tmpRoot.string());
    const int loadedMats = reg.reload();

    const ViceMaterialsDiagnostics diag = reg.diagnostics();
    check(diag.characterFilesScanned == 2, "scanned 2 valid .character files and safely ignored damaged file");
    check(loadedMats >= 3 && diag.materialProfilesLoaded >= 3, "loaded custom .character + story-slot Jason + override material profiles");
    check(diag.embeddedTexturesAvailable == 2, "detected both embedded matmask and emissive PNG blobs in .character");
    check(diag.physicsProfilesLoaded >= 2 && diag.rigProfilesLoaded >= 2 &&
          diag.facialProfilesLoaded >= 1 && diag.fpProfilesLoaded >= 1 && diag.ikProfilesLoaded >= 2,
          "all 6 config sections (Materials, Physics, Rig, Facial, FP, IK) populated directly from .character & overlays");

    // 5. Verify priority merge: .character overrides stale loader/materials.json; ViceCel/materials/*.json overrides .character.
    ViceMaterialProfileC sakuraMat{};
    sakuraMat.size = sizeof(sakuraMat);
    check(reg.findMaterialProfile(sakuraKey, sakuraMat), "found Sakura material profile by 64-bit modelKey");
    check(sakuraMat.hasCel == 1 && std::fabs(sakuraMat.sssStrength - 0.72f) < 1e-3f &&
          std::fabs(sakuraMat.emissiveScale - 1.95f) < 1e-3f && sakuraMat.alphaMode == 1 &&
          sakuraMat.hasEmbeddedMask == 1 && sakuraMat.hasEmbeddedEmissive == 1 && sakuraMat.presetCount == 2,
          ".character materials overrode stale loader/materials.json with Cel + SSS + Emissive + Mask + presets");

    ViceMaterialProfileC heroMat{};
    heroMat.size = sizeof(heroMat);
    check(reg.findMaterialProfile(heroKey, heroMat) &&
          std::fabs(heroMat.emissiveScale - 3.4f) < 1e-3f && heroMat.hasCel == 1,
          "ViceCel/materials/*.json manual override took highest priority over .character");

    constexpr uint64_t kJasonKey = 0xFBF1DAE41545B75Dull;
    ViceMaterialProfileC jasonMat{};
    jasonMat.size = sizeof(jasonMat);
    check(reg.findMaterialProfile(kJasonKey, jasonMat) && jasonMat.hasCel == 1 && std::fabs(jasonMat.sssStrength - 0.50f) < 1e-3f,
          "story-slot Jason material profile resolved via kJasonKey alias");

    // 6. Verify CharacterMeta + Rig + IK structured extraction.
    ViceCharacterMeta sakuraMetaC{};
    sakuraMetaC.size = sizeof(sakuraMetaC);
    check(reg.findCharacterByKey(sakuraKey, sakuraMetaC) && sakuraMetaC.isFemale == 1 &&
          sakuraMetaC.physicsMode == 1 && sakuraMetaC.hasRig == 1 && sakuraMetaC.hasIk == 1 &&
          sakuraMetaC.hasAtlasMetaBlob == 1,
          "ViceCharacterMeta reports female, Simple physics mode (1), Rig, IK, and AtlasMeta");

    ViceCharacterRigC sakuraRig{};
    sakuraRig.size = sizeof(sakuraRig);
    check(reg.getCharacterRigInfo(sakuraKey, sakuraRig) &&
          sakuraRig.mappedBoneCount == 54 && sakuraRig.placedCount == 2 &&
          sakuraRig.physicsBoneCount == 2 && sakuraRig.physicsColliderCount == 1 && sakuraRig.physicsLinkCount == 1 &&
          sakuraRig.arkitCount == 52 && std::fabs(sakuraRig.fpEyeHeight - 1.53f) < 1e-3f &&
          std::fabs(sakuraRig.ikHandGripOffsetMm[0] - 3.5f) < 1e-3f &&
          std::fabs(sakuraRig.ikFootSoleOffsetCm - 1.2f) < 1e-3f,
          "ViceCharacterRigC exposes complete Rig, Physics counts, ARKit 52, FP eyeHeight, and IK grip/sole calibration");

    // 7. Verify merged section JSON extraction for VicePeds subsystems.
    const std::string mergedPhys = reg.getConfigJson(0, VICE_CONFIG_PHYSICS);
    const std::string mergedFace = reg.getConfigJson(0, VICE_CONFIG_FACIAL);
    const std::string mergedIk = reg.getConfigJson(0, VICE_CONFIG_IK);
    const std::string sakuraAtlas = reg.getConfigJson(sakuraKey, VICE_CONFIG_ATLASMETA);
    check(mergedPhys.find(sakuraHex) != std::string::npos && mergedPhys.find("\"anime_flow\"") != std::string::npos,
          "merged physics JSON preserves v2 Simple mode & preset directly from .character");
    check(mergedFace.find("\"arkitCount\":52") != std::string::npos, "merged facial JSON exposes ARKit 52 config");
    check(mergedIk.find("\"jason\"") != std::string::npos && mergedIk.find(sakuraHex) != std::string::npos,
          "merged IK JSON contains both .character Sakura and story-slot Jason");
    check(sakuraAtlas.find("\"width\":2048") != std::string::npos, "atlasmeta blob read & SHA-256 verified from .character");

    // 8. Verify lazy embedded PNG blob read + SHA-256 verification + dimension inspection.
    uint32_t mw = 0, mh = 0, ew = 0, eh = 0;
    std::vector<uint8_t> rgba;
    check(reg.loadTextureRGBA(sakuraKey, VICE_TEX_MATMASK, mw, mh, &rgba) && mw == 256 && mh == 256 && rgba.size() == 256u * 256u * 4u,
          "loadTextureRGBA decoded embedded 256x256 matmask PNG directly from .character");
    check(reg.loadTextureRGBA(sakuraKey, VICE_TEX_EMISSIVE, ew, eh, nullptr) && ew == 128 && eh == 128,
          "loadTextureRGBA probed embedded 128x128 emissive PNG dimensions without allocation");

    // 9. Verify SHA-256 tamper rejection on modified blob byte.
    {
        std::vector<uint8_t> tampered = sakuraBlob;
        tampered.back() ^= 0xFFu;
        const fs::path badBlobPath = customDir / "Tampered.character";
        writeFileBytes(badBlobPath, tampered);
        vicematerials::CharacterRecord rec{};
        check(vicematerials::readCharacterFileUtf8(badBlobPath.string(), rec, nullptr),
              "header parses on tampered-blob file before lazy blob read");
        std::vector<uint8_t> blobOut;
        std::string err;
        check(!vicematerials::readCharacterPartUtf8(rec, "atlasmeta", blobOut, true, &err) &&
              err.find("SHA-256") != std::string::npos,
              "readCharacterPartUtf8 rejects tampered blob via SHA-256 mismatch");
        fs::remove(badBlobPath, ec);
    }

    // 10. Verify renderer ownership arbitration & hot-reload stamp detection.
    reg.setRendererOwner(VICEMATERIALS_OWNER_VICEPEDS_ASI);
    check(reg.rendererOwner() == VICEMATERIALS_OWNER_VICEPEDS_ASI, "renderer ownership tracks VicePeds.asi claim");
    reg.setRendererOwner(VICEMATERIALS_OWNER_NONE);
    check(reg.rendererOwner() == VICEMATERIALS_OWNER_NONE, "renderer ownership releases cleanly on unload");

    check(!reg.checkHotReload(), "checkHotReload returns false when no .character or JSON changed");
    writeFileText(overrideDir / "new_override.json", "{\"lucia\":{\"hasCel\":true,\"celBands\":3.0}}");
    check(reg.checkHotReload(), "checkHotReload detects new material override and triggers live reload");

    // 11. Verify v1.1 ViceMaterials parsing of v3 ViceCloth components + Hybrid PBR+Cel materials directly from .character.
    {
        const std::string v3Header = R"({
          "id": "kuro",
          "name": "Kuro Cyber",
          "height": 1.72,
          "body": "female",
          "rig": {"target": "female", "height": 1.72, "mappedCount": 48},
          "physics": {
            "version": 3,
            "mode": "advanced",
            "components": [
              {"id": "c1", "simType": "bone_cloth", "bones": [{"bone": "Ponytail_Root"}, {"bone": "Ponytail_Mid"}]},
              {"id": "c2", "simType": "mesh_cloth", "proxyNodes": [
                {"index": 0, "bone": "", "isFixed": true},
                {"index": 1, "bone": "BM_Stomach_low", "isFixed": false},
                {"index": 2, "bone": "BM_Stomach_L_low", "isFixed": false}
              ], "distanceEdges": [[0,1,0.12],[1,2,0.12]], "bendingTriangles": [[0,1,2,0,0.0,1]]}
            ],
            "colliders": [{"name": "Thigh", "type": "capsule", "bone": "SKEL_L_Thigh", "radius": 0.09, "radiusEnd": 0.06, "bound": "outside"}]
          },
          "materials": {
            "shadingModel": "hybrid",
            "pbrSpecular": 0.82,
            "aoStrength": 0.90,
            "clearcoat": 0.55,
            "hasCel": true,
            "celBands": 3.0,
            "celRim": 0.65,
            "celOutline": 0.45,
            "celRimColor": [0.85, 0.92, 1.0],
            "celOutlineColor": [0.08, 0.06, 0.12]
          }
        })";
        const std::vector<uint8_t> v3Blob = buildSyntheticCharacter(2, v3Header, {});
        const fs::path v3Path = customDir / "Kuro.character";
        writeFileBytes(v3Path, v3Blob);
        reg.reload();
        const uint64_t kuroKey = vicematerials::computeModelKey("csw_kuro_10");
        ViceMaterialProfileC kuroMat{};
        kuroMat.size = sizeof(kuroMat);
        ViceCharacterRigC kuroRig{};
        kuroRig.size = sizeof(kuroRig);
        check(reg.findMaterialProfile(kuroKey, kuroMat) &&
                  kuroMat.shadingModel == 2 && std::fabs(kuroMat.pbrSpecular - 0.82f) < 1e-3f &&
                  std::fabs(kuroMat.aoStrength - 0.90f) < 1e-3f && std::fabs(kuroMat.clearcoat - 0.55f) < 1e-3f &&
                  std::fabs(kuroMat.celRimColor[0] - 0.85f) < 1e-3f && std::fabs(kuroMat.celOutlineColor[2] - 0.12f) < 1e-3f,
              "ViceMaterialProfileC v1.1 exposes Hybrid shadingModel, pbrSpecular, aoStrength, clearcoat, and custom Cel colors");
        check(reg.getCharacterRigInfo(kuroKey, kuroRig) &&
                  kuroRig.physicsSchemaVersion == 3 && kuroRig.clothComponentCount == 2 &&
                  kuroRig.meshClothNodeCount == 3 && kuroRig.physicsBoneCount == 5 &&
                  kuroRig.physicsLinkCount == 3 && kuroRig.physicsColliderCount == 1,
              "ViceCharacterRigC v1.1 exposes v3 ViceCloth schemaVersion, componentCount, and meshClothNodeCount");
    }

    fs::remove_all(tmpRoot, ec);
    if (g_fail) {
        std::printf("\n%d materialstest check(s) FAILED\n", g_fail);
        return 1;
    }
    std::printf("\nAll ViceMaterials .character loader checks passed!\n");
    return 0;
}
