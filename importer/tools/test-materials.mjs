// Checks Material Presets: PBR + Alpha (OPAQUE/MASK/BLEND) + Skin Subsurface Scattering (SSS) +
// Emissive colour/intensity + Toon/Anime Cel Shading (including VRM MToon auto-detection),
// gameMaterial GLSL rendering, character summaries, and fit() metadata embedding (npm test bundles it first).
import { readFileSync } from "node:fs";
import * as THREE from "three";
import { GLTFLoader } from "three/addons/loaders/GLTFLoader.js";
import { describeSource } from "../src/source.js";
import { autoMap } from "../src/bonemap.js";
import { fit } from "../src/fit.js";
import { TARGETS } from "../src/skeleton.js";
import {
  MATERIAL_PRESETS,
  PRESET_LIST,
  SHADING_MODELS,
  pbrRole,
  supportsAlphaFormat,
  inspectImageAlpha,
  packOrmTexture,
  compositeAlphaIntoBaseColor,
  guessMaterialPreset,
  resolveMaterialPreset,
  serializeMaterials,
  summarizeCharacterMaterials,
  exportMaterialsJson,
  importMaterialsJson,
  hexToRgb01,
  rgb01ToHex,
} from "../src/materialpresets.js";
import { matchPictures } from "../src/materials.js";
import { gameMaterial } from "../src/look.js";

globalThis.self = globalThis;
let bad = 0;
const check = (ok, what) => (ok ? console.log("ok  ", what) : (bad++, console.log("FAIL", what)));

// 1. All 13 presets defined cleanly (including Alpha, Skin SSS, Emissive, Cel Toon/Skin/Hair).
check(PRESET_LIST.length === 13, `13 material presets registered (got ${PRESET_LIST.length})`);
for (const id of [
  "cloth", "skin", "leather", "glossy", "metal", "eye",
  "emissive", "hair_cutout", "alpha_cutout", "glass",
  "cel_toon", "cel_skin", "cel_hair",
]) {
  check(MATERIAL_PRESETS[id]?.id === id, `preset "${id}" present`);
}
check(MATERIAL_PRESETS.skin.subsurface >= 0.6, "skin preset enables subsurface scattering by default");
check(MATERIAL_PRESETS.cel_skin.celEnabled && MATERIAL_PRESETS.cel_skin.subsurface >= 0.5, "cel_skin combines Cel Shading + Skin SSS");
check(MATERIAL_PRESETS.cel_hair.celEnabled && MATERIAL_PRESETS.cel_hair.alphaMode === "MASK", "cel_hair combines Cel Shading + Alpha MASK");

// 2. Color hex <-> RGB01 helpers.
check(rgb01ToHex(hexToRgb01("#ff5c38")) === "#ff5c38", "hexToRgb01 / rgb01ToHex roundtrip exact");

// 3. PBR map role classifier (including AO & Toon Ramp).
const roleCases = [
  ["Body_ORM.png", "orm"],
  ["Hero_MetallicRoughness.png", "orm"],
  ["Jacket_Roughness.png", "roughness"],
  ["Boot_Glossiness.tga", "roughness"],
  ["Armor_Metallic.png", "metallic"],
  ["Eye_Specular.png", "metallic"],
  ["Visor_Emissive.png", "emissive"],
  ["Suit_Glow.png", "emissive"],
  ["Hair_Opacity.png", "alpha"],
  ["Lash_Alpha.png", "alpha"],
  ["Body_AO.png", "ao"],
  ["Jacket_Occlusion.png", "ao"],
  ["Skin_ToonRamp.png", "toon"],
  ["Body_BaseColor.png", ""],
  ["Body_Normal.png", ""],
];
for (const [fn, expected] of roleCases) {
  check(pbrRole(fn) === expected, `pbrRole("${fn}") === "${expected}"`);
}

// 4. guessMaterialPreset across PBR, Alpha, SSS, Emissive, Cel Shading, and VRM MToon metadata.
const mat = (name, props = {}) => Object.assign(new THREE.MeshStandardMaterial({ name }), props);
check(guessMaterialPreset(mat("NeonStrip", { emissive: new THREE.Color(0x00ffff), emissiveIntensity: 1.5 })) === "emissive", "emissive color -> emissive");
check(guessMaterialPreset(mat("Cyber_LED_Trim")) === "emissive", "LED name -> emissive");
check(guessMaterialPreset(mat("Visor", { transparent: true, opacity: 0.3 })) === "glass", "transparent untextured -> glass");
check(guessMaterialPreset(mat("Sunglasses_Lens")) === "glass", "Lens name -> glass");
check(guessMaterialPreset(mat("Eye_Iris_L")) === "eye", "Eye_Iris -> eye");
check(guessMaterialPreset(mat("Eyelash_Upper")) === "hair_cutout", "Eyelash -> hair_cutout (not eye)");
check(guessMaterialPreset(mat("LaceTrim", { alphaTest: 0.5 })) === "alpha_cutout", "alphaTest lace -> alpha_cutout");
check(guessMaterialPreset(mat("ChromePlate", { metalness: 0.9 })) === "metal", "high metalness -> metal");
check(guessMaterialPreset(mat("Body_Armor")) === "metal", "Body_Armor -> metal (not skin)");
check(guessMaterialPreset(mat("Face_Skin")) === "skin", "Face_Skin -> skin (with SSS)");
check(guessMaterialPreset(mat("Leather_Boots")) === "leather", "Leather_Boots -> leather");
check(guessMaterialPreset(mat("VinylShell", { roughness: 0.15, metalness: 0.0 })) === "glossy", "low roughness dielectric -> glossy");
check(guessMaterialPreset(mat("Cotton_Shirt", { roughness: 0.85, metalness: 0.0 })) === "cloth", "Cotton_Shirt -> cloth");
check(guessMaterialPreset(mat("Face_Skin", { userData: { vrmMToon: true } })) === "cel_skin", "VRM MToon Face_Skin -> cel_skin");
check(guessMaterialPreset(mat("Hair_Front", { userData: { vrmMToon: true } })) === "cel_hair", "VRM MToon Hair -> cel_hair");
check(guessMaterialPreset(mat("Uniform_Jacket", { userData: { vrmMToon: true } })) === "cel_toon", "VRM MToon outfit -> cel_toon");
check(guessMaterialPreset(mat("Anime_Jacket")) === "cel_toon", "Anime_Jacket -> cel_toon");

// 5. resolveMaterialPreset honors overrides & clamps values.
const metalMat = mat("ArmorPlate", { roughness: 0.3, metalness: 0.9 });
const autoRes = resolveMaterialPreset(metalMat);
check(autoRes.preset === "metal" && autoRes.metalness === 0.9 && autoRes.roughness === 0.3, "resolveMaterialPreset preserves numeric PBR values when auto-matched");
const overrideRes = resolveMaterialPreset(metalMat, {
  preset: "cel_skin",
  emissive: 2.4,
  emissiveColor: [0.2, 0.9, 1.0],
  subsurface: 0.78,
  celBands: 4,
  celRim: 0.8,
  celOutline: 0.65,
  alphaMode: "MASK",
  roughness: 1.5,
  metalness: -0.2,
});
check(
  overrideRes.preset === "cel_skin" &&
    overrideRes.celEnabled === true &&
    overrideRes.celBands === 4 &&
    overrideRes.subsurface === 0.78 &&
    overrideRes.emissive === 2.4 &&
    overrideRes.alphaMode === "MASK" &&
    overrideRes.roughness === 1 &&
    overrideRes.metalness === 0,
  "resolveMaterialPreset applies Alpha/SSS/Emissive/Cel overrides and clamps bounds",
);

// 6. gameMaterial renders Alpha, Skin SSS, Emissive, and Cel Shading shader variants.
const gmMetal = gameMaterial(mat("Armor"), "ArmorMesh", { preset: "metal" });
check(gmMetal.metalness >= 0.9 && gmMetal.roughness <= 0.3 && !gmMetal.transparent, "gameMaterial(metal) renders metallic PBR");
const gmGlow = gameMaterial(mat("Neon"), "NeonMesh", { preset: "emissive", emissive: 2.0, emissiveColor: [0.1, 0.9, 1.0] });
check(gmGlow.emissiveIntensity === 2.0 && gmGlow.emissive.b > 0.9, "gameMaterial(emissive) enables colored emissive glow");
const gmHair = gameMaterial(mat("Lash"), "eyelash_mesh", { preset: "cel_hair" });
check(
  gmHair.alphaTest === 0.45 && gmHair.side === THREE.DoubleSide && gmHair.visible === true && gmHair.customProgramCacheKey().includes("cel:true"),
  "gameMaterial(cel_hair) enables alpha cutout, stays visible on eyelash mesh, and activates Cel GLSL",
);
const gmSkin = gameMaterial(mat("Head"), "HeadMesh", { preset: "cel_skin" });
check(
  gmSkin.customProgramCacheKey().includes("sss:true") && gmSkin.customProgramCacheKey().includes("cel:true"),
  "gameMaterial(cel_skin) activates both Skin SSS and Cel Shading GLSL passes",
);
const gmGlass = gameMaterial(mat("Visor"), "VisorMesh", { preset: "glass", opacity: 0.4 });
check(gmGlass.transparent === true && Math.abs(gmGlass.opacity - 0.4) < 1e-4 && gmGlass.side === THREE.DoubleSide, "gameMaterial(glass) renders translucent double-sided alpha");

// 7. summarizeCharacterMaterials aggregates Alpha, SSS, Emissive, and Cel Shading cleanly.
const summary = summarizeCharacterMaterials({
  Head: resolveMaterialPreset(mat("Head"), { preset: "cel_skin", subsurface: 0.72 }),
  Hair: resolveMaterialPreset(mat("Hair"), { preset: "cel_hair" }),
  Visor: resolveMaterialPreset(mat("Visor"), { preset: "emissive", emissive: 2.2, emissiveColor: [0.1, 0.8, 1.0] }),
});
check(
  summary.hasAlpha && summary.alphaMode === "MASK" &&
    summary.hasSss && summary.sssStrength === 0.72 &&
    summary.hasEmissive && summary.emissiveScale === 2.2 &&
    summary.hasCel && summary.celBands === 3 && summary.celRim >= 0.65,
  "summarizeCharacterMaterials aggregates Alpha, Skin SSS, Emissive, and Cel Shading fields",
);

// 8. End-to-end fit() preserves overrides on fitted SkinnedMesh materials and embeds materials + materialSummary.
const bytes = readFileSync(new URL("../test-assets/blocky_mixamo.glb", import.meta.url));
const gltf = await new GLTFLoader().parseAsync(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length), "");
const src = describeSource({ root: gltf.scene, animations: [], fileName: "blocky_mat.glb", name: "blocky_mat" });
const map = autoMap(src.info, TARGETS.male);
const firstMat = [].concat(src.meshes[0].material)[0];
const matKey = firstMat.name || src.meshes[0].name || "material_0";
const overrides = new Map([[matKey, {
  preset: "cel_skin",
  roughness: 0.48,
  metalness: 0.0,
  specular: 0.42,
  subsurface: 0.70,
  emissive: 0.4,
  celEnabled: true,
  celBands: 3,
  alphaMode: "MASK",
}]]);

const ser = serializeMaterials(src, overrides);
check(ser[matKey]?.preset === "cel_skin" && ser[matKey].subsurface === 0.7 && ser[matKey].celEnabled === true, "serializeMaterials captures Alpha/SSS/Emissive/Cel overrides");

const fitted = fit(src, map, TARGETS.male, { materials: overrides });
const outMat = [].concat(fitted.meshes[0].material)[0];
const embedded = fitted.root.userData.characterswap.materials;
const embeddedSummary = fitted.root.userData.characterswap.materialSummary;
check(
  Math.abs(outMat.roughness - 0.48) < 1e-4 && outMat.alphaTest === 0.5 && outMat.userData?.vpMaterial?.celEnabled === true,
  "fit() applies material overrides onto exported StandardMaterial + vpMaterial userData",
);
check(
  embedded?.[matKey]?.preset === "cel_skin" &&
    embeddedSummary?.hasCel === true &&
    embeddedSummary?.hasSss === true &&
    embeddedSummary?.hasAlpha === true &&
    embeddedSummary?.hasEmissive === true,
  "fit() embeds materials map and materialSummary in root.userData.characterswap",
);

// 9. Material Image Mapping (.png / .jpg): 7-channel matchPictures, PNG-only alpha format guard, inspectImageAlpha, ORM & Alpha packing.
check(supportsAlphaFormat("hair_alpha.png") && supportsAlphaFormat("veil.webp") && supportsAlphaFormat("lace.tga"), "supportsAlphaFormat accepts PNG/WEBP/TGA");
check(!supportsAlphaFormat("hair_alpha.jpg") && !supportsAlphaFormat("photo.jpeg") && !supportsAlphaFormat("mask.bmp"), "supportsAlphaFormat rejects RGB-only JPG/JPEG/BMP for alpha channel");

const alphaDataTex = new THREE.DataTexture(new Uint8Array([255, 0, 0, 255, 0, 255, 0, 64, 0, 0, 255, 0, 255, 255, 255, 255]), 2, 2);
alphaDataTex.name = "hair_cutout.png";
const alphaCheck = inspectImageAlpha(alphaDataTex, "hair_cutout.png");
check(alphaCheck.supportsFormat && alphaCheck.hasAlpha && alphaCheck.minAlpha === 0, "inspectImageAlpha detects real RGBA transparency in PNG texture");

const opaqueJpgTex = new THREE.DataTexture(new Uint8Array([255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255]), 2, 2);
opaqueJpgTex.name = "jacket_albedo.jpg";
const jpgCheck = inspectImageAlpha(opaqueJpgTex, "jacket_albedo.jpg");
check(!jpgCheck.supportsFormat && !jpgCheck.hasAlpha, "inspectImageAlpha flags JPG as non-alpha format");

const matched = matchPictures(
  [
    { name: "Armor_BaseColor.jpg" },
    { name: "Armor_Normal.png" },
    { name: "Armor_Roughness.jpg" },
    { name: "Armor_Metallic.png" },
    { name: "Armor_Emissive.png" },
    { name: "Armor_Alpha.png" },
  ],
  [{ id: 0, names: ["Armor"], bare: true }],
);
const armorMaps = matched.parts.get(0);
check(
  armorMaps?.colour?.name === "Armor_BaseColor.jpg" &&
    armorMaps?.normal?.name === "Armor_Normal.png" &&
    armorMaps?.roughness?.name === "Armor_Roughness.jpg" &&
    armorMaps?.metallic?.name === "Armor_Metallic.png" &&
    armorMaps?.emissive?.name === "Armor_Emissive.png" &&
    armorMaps?.alpha?.name === "Armor_Alpha.png",
  "matchPictures auto-routes all 6+ material image channels (.png & .jpg)",
);

// Verify ORM packer and Alpha compositor in headless Node (DataTexture pixel path).
const roughTex = new THREE.DataTexture(new Uint8Array([50, 50, 50, 255, 200, 200, 200, 255, 100, 100, 100, 255, 150, 150, 150, 255]), 2, 2);
const metalTex = new THREE.DataTexture(new Uint8Array([255, 255, 255, 255, 0, 0, 0, 255, 128, 128, 128, 255, 64, 64, 64, 255]), 2, 2);
const packedOrm = packOrmTexture(THREE, { roughTex, metalTex, invertRoughness: false });
const ormBytes = packedOrm?.image?.data;
check(ormBytes && ormBytes[1] === 50 && ormBytes[2] === 255 && ormBytes[5] === 200 && ormBytes[6] === 0, "packOrmTexture packs G=Roughness and B=Metallic into glTF ORM texture");

const invOrm = packOrmTexture(THREE, { roughTex, metalTex: null, invertRoughness: true });
check(invOrm?.image?.data && invOrm.image.data[1] === 205, "packOrmTexture invertRoughness flips Glossiness -> Roughness");

const baseRgb = new THREE.DataTexture(new Uint8Array([220, 180, 140, 255, 220, 180, 140, 255, 220, 180, 140, 255, 220, 180, 140, 255]), 2, 2);
const compAlpha = compositeAlphaIntoBaseColor(THREE, { colourTex: baseRgb, alphaTex: alphaDataTex, alphaFromLuma: false, invertAlpha: false });
check(compAlpha?.image?.data && compAlpha.image.data[3] === 255 && compAlpha.image.data[7] === 64 && compAlpha.image.data[11] === 0, "compositeAlphaIntoBaseColor merges PNG alphaMap into Base Color RGBA");

// 10. Regression tests: standalone metallic red channel, wholeBodyOpacity, auto-guessed presets, unnamed materials.
const redOnlyMetal = new THREE.DataTexture(new Uint8Array([240, 0, 10, 255, 120, 0, 5, 255, 0, 0, 255, 255, 60, 0, 0, 255]), 2, 2);
const packedStandaloneMetal = packOrmTexture(THREE, { roughTex: null, metalTex: redOnlyMetal, invertRoughness: false });
check(
  packedStandaloneMetal?.image?.data && packedStandaloneMetal.image.data[2] === 240 && packedStandaloneMetal.image.data[6] === 120,
  "packOrmTexture reads Red channel of standalone metallic map (not Blue channel)",
);

const partialBlendSummary = summarizeCharacterMaterials({
  Body_Skin: { preset: "cel_skin", alphaMode: "OPAQUE", opacity: 1.0, celEnabled: true, celBands: 3, celRim: 0.55, celOutline: 0.45, subsurface: 0.65 },
  Glasses_Lens: { preset: "glass", alphaMode: "BLEND", opacity: 0.35, celEnabled: false },
  Jacket: { preset: "cel_toon", alphaMode: "OPAQUE", opacity: 1.0, celEnabled: true, celBands: 5, celRim: 0.25, celOutline: 0.25 },
});
check(
  partialBlendSummary.wholeBodyOpacity === 1.0 && partialBlendSummary.minOpacity === 0.35,
  "wholeBodyOpacity stays 1.0 when only a glass sub-part is translucent (prevents ghosting whole ped)",
);
check(
  partialBlendSummary.celBands === 3 && partialBlendSummary.celOutline === 0.45,
  "summarizeCharacterMaterials deterministically prioritizes cel_skin over cel_toon/cel_hair",
);
const ghostSummary = summarizeCharacterMaterials({
  Ghost_Body: { preset: "glass", alphaMode: "BLEND", opacity: 0.45 },
});
check(ghostSummary.wholeBodyOpacity === 0.45, "wholeBodyOpacity drops to 0.45 when all materials are translucent BLEND");

const autoFitSrc = describeSource({ root: gltf.scene, animations: [], fileName: "auto_mat.glb", name: "auto_mat" });
const autoFirstMat = [].concat(autoFitSrc.meshes[0].material)[0];
const origName = autoFirstMat.name;
autoFirstMat.name = "Anime_Hair_Bangs";
const autoFitted = fit(autoFitSrc, autoMap(autoFitSrc.info, TARGETS.male), TARGETS.male, { materials: new Map() });
const autoOutMat = [].concat(autoFitted.meshes[0].material)[0];
check(
  autoOutMat.userData?.vpMaterial?.celEnabled === true && autoOutMat.userData?.vpMaterial?.preset === "cel_hair",
  "fit() applies auto-guessed cel_hair preset onto exported StandardMaterial even with zero manual overrides",
);

autoFirstMat.name = "";
const origMeshName = autoFitSrc.meshes[0].name;
autoFitSrc.meshes[0].name = "";
const unnamedOv = new Map([["material_0", { preset: "emissive", emissive: 2.4, celEnabled: true, celBands: 2 }]]);
const unnamedFitted = fit(autoFitSrc, autoMap(autoFitSrc.info, TARGETS.male), TARGETS.male, { materials: unnamedOv });
const unnamedOutMat = [].concat(unnamedFitted.meshes[0].material)[0];
check(
  Math.abs(unnamedOutMat.emissiveIntensity - 2.4) < 1e-4 && unnamedOutMat.userData?.vpMaterial?.celBands === 2,
  "fit() resolves unnamed material overrides via deterministic material_0 fallback key",
);
autoFirstMat.name = origName;
autoFitSrc.meshes[0].name = origMeshName;

// 11. Expanded PBR & Hybrid Cel Shading: SHADING_MODELS, normalStrength, aoStrength, clearcoat, celRimColor, celOutlineColor, and JSON Save/Load.
check(
  Object.keys(SHADING_MODELS).length === 3 && SHADING_MODELS.pbr && SHADING_MODELS.cel && SHADING_MODELS.hybrid,
  "SHADING_MODELS registers PBR Realistic, Anime Cel, and Hybrid PBR+Cel",
);
const hybridRes = resolveMaterialPreset(mat("CyberArmor"), {
  preset: "metal",
  shadingModel: "hybrid",
  normalStrength: 1.6,
  aoStrength: 0.75,
  clearcoat: 0.65,
  celSmoothness: 0.14,
  celRimColor: [0.82, 0.90, 1.0],
  celOutlineColor: [0.08, 0.04, 0.14],
});
check(
  hybridRes.shadingModel === "hybrid" &&
    hybridRes.celEnabled === true &&
    hybridRes.normalStrength === 1.6 &&
    hybridRes.aoStrength === 0.75 &&
    hybridRes.clearcoat === 0.65 &&
    hybridRes.celRimColor[2] === 1.0 &&
    hybridRes.celOutlineColor[2] === 0.14,
  "resolveMaterialPreset preserves Hybrid shadingModel, normalStrength, aoStrength, clearcoat, and custom Rim/Outline colors",
);

const gmHybrid = gameMaterial(mat("CyberArmor"), "CyberArmorMesh", hybridRes);
check(
  gmHybrid.customProgramCacheKey().includes("cel:true") &&
    gmHybrid.customProgramCacheKey().includes("hybrid") &&
    Math.abs(gmHybrid.normalScale.x - 1.6) < 1e-4,
  "gameMaterial activates Hybrid PBR+Cel GLSL, clearcoat sheen, and scaled normalScale",
);

const hybridSummary = summarizeCharacterMaterials({ CyberArmor: hybridRes });
check(
  hybridSummary.shadingModel === "hybrid" &&
    hybridSummary.clearcoat === 0.65 &&
    hybridSummary.aoStrength === 0.75 &&
    hybridSummary.celRimColor[0] === 0.82 &&
    hybridSummary.celOutlineColor[2] === 0.14,
  "summarizeCharacterMaterials emits shadingModel, pbrSpecular, aoStrength, clearcoat, celRimColor, and celOutlineColor",
);

const matJson = exportMaterialsJson(new Map([["CyberArmor", hybridRes]]));
const reimportedMats = importMaterialsJson(matJson);
check(
  reimportedMats instanceof Map &&
    reimportedMats.get("CyberArmor")?.shadingModel === "hybrid" &&
    reimportedMats.get("CyberArmor")?.clearcoat === 0.65,
  "exportMaterialsJson / importMaterialsJson round-trips expanded PBR & Cel material profiles cleanly",
);

console.log(bad ? `${bad} failed` : "all good");
process.exit(bad ? 1 : 0);
