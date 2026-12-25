// Public C-ABI v1 for ViceMaterials.dll & ViceMaterials.asi (Vice Materials & Character Config Loader for GTA VI / ViceHook).
// Reads configured Materials, embedded mask/emissive/atlasmeta textures, Physics, Rig, Facial BlendShapes,
// First-Person, and Hand/Foot IK directly from .character files exported by VicePeds Importer.
// Exported via: extern "C" __declspec(dllexport) const ViceMaterialsApi* ViceMaterials_GetApi(void);
#pragma once

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

#define VICEMATERIALS_API_VERSION 1u

typedef enum ViceConfigSection {
    VICE_CONFIG_MATERIALS = 0,
    VICE_CONFIG_PHYSICS = 1,
    VICE_CONFIG_RIG = 2,
    VICE_CONFIG_FACIAL = 3,
    VICE_CONFIG_FIRSTPERSON = 4,
    VICE_CONFIG_IK = 5,
    VICE_CONFIG_ATLASMETA = 6,
    VICE_CONFIG_FULL_HEADER = 7,
} ViceConfigSection;

typedef enum ViceTextureKind {
    VICE_TEX_MATMASK = 0,
    VICE_TEX_EMISSIVE = 1,
} ViceTextureKind;

typedef enum ViceMaterialsOwner {
    VICEMATERIALS_OWNER_NONE = 0,
    VICEMATERIALS_OWNER_VICEMATERIALS_ASI = 1,
    VICEMATERIALS_OWNER_VICEPEDS_ASI = 2,
} ViceMaterialsOwner;

typedef struct ViceCharacterMeta {
    uint32_t size;            // sizeof(ViceCharacterMeta)
    uint64_t modelKey;        // 64-bit GTA VI model key (MurmurHash3 x64_128 low 64 bits of "csw_<id>_10")
    char id[64];              // Character id from .character header
    char name[96];            // Display name
    char fileName[128];       // Source .character filename (or "jason"/"lucia" for story slots)
    char pedName[64];         // GTA VI ped name ("csw_<id>_10")
    float height;             // Height in metres
    int32_t isFemale;         // 1 if female skeleton (Lucia), 0 if male (Jason)
    int32_t hasMaterials;
    int32_t hasPhysics;
    int32_t hasRig;
    int32_t hasFacial;
    int32_t hasFirstPerson;
    int32_t hasIk;
    int32_t hasMatMaskBlob;   // 1 if embedded "matmask" PNG blob exists in .character
    int32_t hasEmissiveBlob;  // 1 if embedded "emissive" PNG blob exists in .character
    int32_t hasAtlasMetaBlob; // 1 if embedded "atlasmeta" JSON blob exists in .character
    int32_t physicsMode;      // 0 = none/legacy, 1 = simple, 2 = advanced
} ViceCharacterMeta;

typedef struct ViceMaterialProfileC {
    uint32_t size;            // sizeof(ViceMaterialProfileC)
    uint64_t modelKey;
    char key[64];             // 16-hex model key or "jason" / "lucia"
    int32_t alphaMode;        // 0 = OPAQUE, 1 = MASK, 2 = BLEND
    float minOpacity;
    float wholeBodyOpacity;
    float alphaCutoff;
    int32_t hasSss;
    float sssStrength;
    float sssRadius;
    float sssTint[3];
    int32_t hasEmissive;
    float emissiveScale;
    float emissiveColor[3];
    int32_t hasCel;
    float celBands;
    float celSmoothness;
    float celRimStrength;
    float outlineStrength;
    float celShadowTint[3];
    float meanRoughness;
    float meanMetallic;
    int32_t presetCount;
    int32_t hasEmbeddedMask;
    int32_t hasEmbeddedEmissive;
    char maskPath[260];
    char emissivePath[260];
    char rampPath[260];
    char sourceTag[64];
    // ---- v1.1.0 additions (appended for C-ABI backwards compatibility) ----
    int32_t shadingModel;     // 0 = PBR, 1 = Cel/Toon, 2 = Hybrid PBR+Cel
    float pbrSpecular;        // 0..1 peak PBR specular
    float aoStrength;         // 0..1 ambient occlusion strength
    float clearcoat;          // 0..1 clearcoat sheen intensity
    float celRimColor[3];     // RGB anime rim color
    float celOutlineColor[3]; // RGB anime ink outline color
} ViceMaterialProfileC;

typedef struct ViceCharacterRigC {
    uint32_t size;            // sizeof(ViceCharacterRigC)
    uint64_t modelKey;
    char target[16];          // "male" or "female"
    float height;             // metres
    int32_t mappedBoneCount;
    int32_t placedCount;
    int32_t hasOwnSkeleton;
    int32_t hasFpHead;
    int32_t physicsBoneCount;
    int32_t physicsColliderCount;
    int32_t physicsLinkCount;
    int32_t physicsMode;      // 0 = none/legacy, 1 = simple, 2 = advanced
    int32_t arkitCount;
    float fpEyeHeight;
    float ikHandScale;
    float ikUserHandScale;
    float ikHandGripOffsetMm[3];
    float ikAnkleHeight;
    float ikHeelDrop;
    float ikFootSoleOffsetCm;
    // ---- v1.1.0 additions (appended for C-ABI backwards compatibility) ----
    int32_t physicsSchemaVersion; // 1 = v1 array, 2 = v2 object, 3 = v3 ViceCloth
    int32_t clothComponentCount;  // Number of ViceCloth / Spring Bone groups
    int32_t meshClothNodeCount;   // Number of Mesh Cloth proxy-bone nodes
} ViceCharacterRigC;

typedef struct ViceMaterialsDiagnostics {
    uint32_t size;            // sizeof(ViceMaterialsDiagnostics)
    int32_t characterFilesScanned;
    int32_t materialProfilesLoaded;
    int32_t physicsProfilesLoaded;
    int32_t rigProfilesLoaded;
    int32_t facialProfilesLoaded;
    int32_t fpProfilesLoaded;
    int32_t ikProfilesLoaded;
    int32_t embeddedTexturesAvailable;
    int32_t embeddedTexturesDecoded;
    uint64_t reloadRevision;
    uint32_t rendererOwner;
    char lastError[128];
} ViceMaterialsDiagnostics;

typedef struct ViceMaterialsApi {
    uint32_t apiVersion;      // VICEMATERIALS_API_VERSION (1)
    const char* modVersion;   // e.g. "1.1.0"
    void (*setModsDir)(const wchar_t* modsDir);
    int (*reload)(void);
    int (*checkHotReload)(void);
    int (*getCharacterCount)(void);
    int (*getCharacterMeta)(int index, ViceCharacterMeta* outMeta);
    int (*findCharacterByKey)(uint64_t modelKey, ViceCharacterMeta* outMeta);
    int (*findMaterialProfile)(uint64_t modelKey, ViceMaterialProfileC* outProfile);
    int (*getCharacterRigInfo)(uint64_t modelKey, ViceCharacterRigC* outRig);
    // Copies UTF-8 JSON for a single character's section (or merged object map across all characters if modelKey == 0).
    // Returns required byte count (excluding NUL), or 0 if absent. Pass outUtf8 == nullptr to query length.
    uint32_t (*getCharacterConfigJson)(uint64_t modelKey, int section, char* outUtf8, uint32_t cap);
    // Decodes a character's embedded matmask/emissive PNG (from .character or disk fallback) into RGBA8.
    // Returns 1 on success (if outRgba == nullptr, writes outW/outH and returns 1 when decodable).
    int (*loadCharacterTextureRGBA)(
        uint64_t modelKey,
        int texKind,
        uint32_t* outW,
        uint32_t* outH,
        uint8_t* outRgba,
        uint32_t capBytes);
    void (*setRendererOwner)(uint32_t owner);
    uint32_t (*getRendererOwner)(void);
    void (*getDiagnostics)(ViceMaterialsDiagnostics* outDiag);
} ViceMaterialsApi;

typedef const ViceMaterialsApi* (*ViceMaterialsGetApiFn)(void);

#ifdef __cplusplus
}
#endif
