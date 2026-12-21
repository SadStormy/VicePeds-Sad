// Checks Material Presets: PBR texture role detection, auto-classification across all 9 presets,
// override resolution, gameMaterial PBR rendering, and fit() metadata embedding (npm test bundles it first).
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
  pbrRole,
  guessMaterialPreset,
  resolveMaterialPreset,
  serializeMaterials,
} from "../src/materialpresets.js";
import { gameMaterial } from "../src/look.js";

globalThis.self = globalThis;
let bad = 0;
const check = (ok, what) => (ok ? console.log("ok  ", what) : (bad++, console.log("FAIL", what)));

// 1. All 9 presets defined cleanly.
check(PRESET_LIST.length === 9, `9 material presets registered (got ${PRESET_LIST.length})`);
for (const id of ["cloth", "skin", "leather", "glossy", "metal", "eye", "emissive", "hair_cutout", "glass"]) {
  check(MATERIAL_PRESETS[id]?.id === id, `preset "${id}" present`);
}

// 2. PBR map role classifier (complements materials.js pictureRole without breaking it).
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
  ["Body_BaseColor.png", ""],
  ["Body_Normal.png", ""],
];
for (const [fn, expected] of roleCases) {
  check(pbrRole(fn) === expected, `pbrRole("${fn}") === "${expected}"`);
}

// 3. guessMaterialPreset across all 9 presets (both PBR attributes and naming cues + tricky exclusions).
const mat = (name, props = {}) => Object.assign(new THREE.MeshStandardMaterial({ name }), props);
check(guessMaterialPreset(mat("NeonStrip", { emissive: new THREE.Color(0x00ffff), emissiveIntensity: 1.5 })) === "emissive", "emissive color -> emissive");
check(guessMaterialPreset(mat("Cyber_LED_Trim")) === "emissive", "LED name -> emissive");
check(guessMaterialPreset(mat("Visor", { transparent: true, opacity: 0.3 })) === "glass", "transparent untextured -> glass");
check(guessMaterialPreset(mat("Sunglasses_Lens")) === "glass", "Lens name -> glass");
check(guessMaterialPreset(mat("Eye_Iris_L")) === "eye", "Eye_Iris -> eye");
check(guessMaterialPreset(mat("Eyelash_Upper")) === "hair_cutout", "Eyelash -> hair_cutout (not eye)");
check(guessMaterialPreset(mat("HairCards", { alphaTest: 0.5 })) === "hair_cutout", "alphaTest -> hair_cutout");
check(guessMaterialPreset(mat("ChromePlate", { metalness: 0.9 })) === "metal", "high metalness -> metal");
check(guessMaterialPreset(mat("Body_Armor")) === "metal", "Body_Armor -> metal (not skin)");
check(guessMaterialPreset(mat("Face_Skin")) === "skin", "Face_Skin -> skin");
check(guessMaterialPreset(mat("Leather_Boots")) === "leather", "Leather_Boots -> leather");
check(guessMaterialPreset(mat("VinylShell", { roughness: 0.15, metalness: 0.0 })) === "glossy", "low roughness dielectric -> glossy");
check(guessMaterialPreset(mat("Cotton_Shirt", { roughness: 0.85, metalness: 0.0 })) === "cloth", "Cotton_Shirt -> cloth");

// 4. resolveMaterialPreset honors overrides & clamps values.
const metalMat = mat("ArmorPlate", { roughness: 0.3, metalness: 0.9 });
const autoRes = resolveMaterialPreset(metalMat);
check(autoRes.preset === "metal" && autoRes.metalness === 0.9 && autoRes.roughness === 0.3, "resolveMaterialPreset preserves numeric PBR values when auto-matched");
const overrideRes = resolveMaterialPreset(metalMat, { preset: "emissive", emissive: 2.4, roughness: 1.5, metalness: -0.2 });
check(
  overrideRes.preset === "emissive" && overrideRes.emissive === 2.4 && overrideRes.roughness === 1 && overrideRes.metalness === 0 && overrideRes.carrier === "emissive",
  "resolveMaterialPreset applies preset switch and clamps out-of-range overrides",
);

// 5. gameMaterial renders each preset's PBR properties faithfully.
const gmMetal = gameMaterial(mat("Armor"), "ArmorMesh", { preset: "metal" });
check(gmMetal.metalness >= 0.9 && gmMetal.roughness <= 0.3 && !gmMetal.transparent, "gameMaterial(metal) renders metallic PBR");
const gmGlow = gameMaterial(mat("Neon"), "NeonMesh", { preset: "emissive", emissive: 2.0 });
check(gmGlow.emissiveIntensity === 2.0 && gmGlow.emissive.r + gmGlow.emissive.g + gmGlow.emissive.b > 0.5, "gameMaterial(emissive) enables emissive glow");
const gmHair = gameMaterial(mat("Lash"), "eyelash_mesh", { preset: "hair_cutout" });
check(gmHair.alphaTest === 0.5 && gmHair.side === THREE.DoubleSide && gmHair.visible === true, "gameMaterial(hair_cutout) enables alpha cutout and stays visible on eyelash mesh");
const gmGlass = gameMaterial(mat("Visor"), "VisorMesh", { preset: "glass" });
check(gmGlass.transparent === true && gmGlass.opacity <= 0.45 && gmGlass.side === THREE.DoubleSide, "gameMaterial(glass) renders translucent double-sided glass");

// 6. End-to-end fit() preserves overrides on fitted SkinnedMesh materials and root.userData.characterswap.materials.
const bytes = readFileSync(new URL("../test-assets/blocky_mixamo.glb", import.meta.url));
const gltf = await new GLTFLoader().parseAsync(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length), "");
const src = describeSource({ root: gltf.scene, animations: [], fileName: "blocky_mat.glb", name: "blocky_mat" });
const map = autoMap(src.info, TARGETS.male);
const firstMat = [].concat(src.meshes[0].material)[0];
const matKey = firstMat.name || src.meshes[0].name || "material_0";
const overrides = new Map([[matKey, { preset: "metal", roughness: 0.18, metalness: 0.92, specular: 0.95, emissive: 0.4 }]]);

const ser = serializeMaterials(src, overrides);
check(ser[matKey]?.preset === "metal" && ser[matKey].metalness === 0.92 && ser[matKey].roughness === 0.18, "serializeMaterials captures per-material overrides");

const fitted = fit(src, map, TARGETS.male, { materials: overrides });
const outMat = [].concat(fitted.meshes[0].material)[0];
const embedded = fitted.root.userData.characterswap.materials;
check(
  Math.abs(outMat.metalness - 0.92) < 1e-4 && Math.abs(outMat.roughness - 0.18) < 1e-4 && outMat.userData?.vpMaterial?.preset === "metal",
  "fit() applies material preset overrides onto exported StandardMaterial + vpMaterial userData",
);
check(embedded?.[matKey]?.preset === "metal" && embedded[matKey].emissive === 0.4, "fit() embeds materials map in root.userData.characterswap.materials");

console.log(bad ? `${bad} failed` : "all good");
process.exit(bad ? 1 : 0);
