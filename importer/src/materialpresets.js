// Material presets for custom player models: maps each model material onto GTA VI PBR + ViceCel Core
// properties (Alpha cutout/translucent, Skin Subsurface Scattering, Emissive, and Toon/Anime Cel Shading)
// instead of flattening every surface onto one matte cloth material.

const BASE_DEFAULTS = {
  roughness: 0.85,
  metalness: 0.0,
  specular: 0.20,
  emissive: 0.0,
  emissiveColor: [1.0, 1.0, 1.0],
  alphaMode: "OPAQUE",
  alphaCutoff: 0.5,
  opacity: 1.0,
  subsurface: 0.0,
  sssTint: [1.0, 0.36, 0.22],
  sssRadius: 0.5,
  celEnabled: false,
  celBands: 3,
  celSmoothness: 0.08,
  celShadowTint: [0.80, 0.76, 0.92],
  celRim: 0.45,
  celOutline: 0.45,
  carrier: "opaque_pbr",
};

const def = (p) => ({ ...BASE_DEFAULTS, ...p });

export const MATERIAL_PRESETS = {
  cloth: def({
    id: "cloth",
    label: "Cloth / Matte fabric",
    roughness: 0.85,
    metalness: 0.0,
    specular: 0.20,
  }),
  skin: def({
    id: "skin",
    label: "Organic skin (SSS)",
    roughness: 0.52,
    metalness: 0.0,
    specular: 0.42,
    subsurface: 0.65,
    sssTint: [1.0, 0.36, 0.22],
    sssRadius: 0.55,
    carrier: "skin_sss",
  }),
  leather: def({
    id: "leather",
    label: "Leather / Rubber",
    roughness: 0.42,
    metalness: 0.0,
    specular: 0.60,
  }),
  glossy: def({
    id: "glossy",
    label: "Glossy plastic / Vinyl",
    roughness: 0.22,
    metalness: 0.05,
    specular: 0.80,
  }),
  metal: def({
    id: "metal",
    label: "Metal / Armor / Chrome",
    roughness: 0.25,
    metalness: 0.95,
    specular: 0.95,
  }),
  eye: def({
    id: "eye",
    label: "Wet eye / Cornea",
    roughness: 0.08,
    metalness: 0.0,
    specular: 1.0,
  }),
  emissive: def({
    id: "emissive",
    label: "Emissive / Neon / Glow",
    roughness: 0.40,
    metalness: 0.0,
    specular: 0.30,
    emissive: 1.8,
    emissiveColor: [1.0, 1.0, 1.0],
    carrier: "emissive",
  }),
  hair_cutout: def({
    id: "hair_cutout",
    label: "Hair / Fur / Alpha Cutout",
    roughness: 0.60,
    metalness: 0.0,
    specular: 0.35,
    alphaMode: "MASK",
    alphaCutoff: 0.5,
    carrier: "cutout",
  }),
  alpha_cutout: def({
    id: "alpha_cutout",
    label: "Alpha Cutout / Lace / Foliage",
    roughness: 0.72,
    metalness: 0.0,
    specular: 0.25,
    alphaMode: "MASK",
    alphaCutoff: 0.5,
    carrier: "cutout",
  }),
  glass: def({
    id: "glass",
    label: "Glass / Translucent Alpha",
    roughness: 0.06,
    metalness: 0.10,
    specular: 1.0,
    alphaMode: "BLEND",
    opacity: 0.35,
    carrier: "glass",
  }),
  cel_toon: def({
    id: "cel_toon",
    label: "Cel / Toon (Anime)",
    roughness: 0.75,
    metalness: 0.0,
    specular: 0.30,
    celEnabled: true,
    celBands: 3,
    celSmoothness: 0.08,
    celShadowTint: [0.78, 0.75, 0.94],
    celRim: 0.55,
    celOutline: 0.50,
    carrier: "cel_toon",
  }),
  cel_skin: def({
    id: "cel_skin",
    label: "Anime Skin (Cel + SSS)",
    roughness: 0.55,
    metalness: 0.0,
    specular: 0.35,
    subsurface: 0.60,
    sssTint: [1.0, 0.40, 0.30],
    sssRadius: 0.55,
    celEnabled: true,
    celBands: 3,
    celSmoothness: 0.10,
    celShadowTint: [0.95, 0.74, 0.76],
    celRim: 0.45,
    celOutline: 0.42,
    carrier: "cel_skin",
  }),
  cel_hair: def({
    id: "cel_hair",
    label: "Anime Hair (Cel + Alpha)",
    roughness: 0.48,
    metalness: 0.0,
    specular: 0.50,
    alphaMode: "MASK",
    alphaCutoff: 0.45,
    celEnabled: true,
    celBands: 3,
    celSmoothness: 0.08,
    celShadowTint: [0.76, 0.72, 0.90],
    celRim: 0.65,
    celOutline: 0.45,
    carrier: "cel_cutout",
  }),
};

export const PRESET_LIST = Object.values(MATERIAL_PRESETS);

// Detailed PBR/NPR map role classifier (supplements materials.js pictureRole without breaking existing tests).
const PBR_ROLES = [
  ["orm", /^(orm|arm|rma|mra|metallicroughness|metalrough|roughmetal|comp)$/],
  ["roughness", /^(rough(ness)?|gloss(iness)?|smooth(ness)?)$/],
  ["metallic", /^(metal(lic|ness)?|spec(ular)?)$/],
  ["emissive", /^(emis(sion|sive|sv)|glow|selfillum|illum)$/],
  ["alpha", /^(opacity|alpha|transp(arency)?|mask|cutout)$/],
];

export function pbrRole(filename) {
  const stem = String(filename).split(/[\\/]/).pop().replace(/\.[^.]+$/, "");
  const words = stem.replace(/([a-z])([A-Z])/g, "$1 $2").toLowerCase().split(/[^\p{L}\p{N}]+/u).filter(Boolean);
  if (words.some((w) => /^metal(lic|ness)?$/.test(w)) && words.some((w) => /^rough(ness)?$/.test(w))) return "orm";
  for (const [role, re] of PBR_ROLES) {
    if (words.some((w) => re.test(w))) return role;
  }
  return "";
}

function clamp01(v, fb) {
  return Number.isFinite(v) ? Math.max(0, Math.min(1, v)) : fb;
}

function clampRgb(arr, fb) {
  if (!Array.isArray(arr) || arr.length < 3) return [...fb];
  return [clamp01(Number(arr[0]), fb[0]), clamp01(Number(arr[1]), fb[1]), clamp01(Number(arr[2]), fb[2])];
}

export function hexToRgb01(hex) {
  const m = String(hex || "").trim().match(/^#?([0-9a-f]{6})$/i);
  if (!m) return null;
  const n = parseInt(m[1], 16);
  return [((n >> 16) & 255) / 255, ((n >> 8) & 255) / 255, (n & 255) / 255];
}

export function rgb01ToHex(rgb) {
  const [r, g, b] = clampRgb(rgb, [1, 1, 1]).map((v) => Math.round(v * 255).toString(16).padStart(2, "0"));
  return `#${r}${g}${b}`;
}

// Auto-classifies a Three.js material into a MATERIAL_PRESETS id using VRM MToon metadata, PBR attributes, and name cues.
export function guessMaterialPreset(material, meshNames = []) {
  if (!material) return "cloth";
  const label = [material.name || "", ...meshNames].join(" ").toLowerCase();
  const isToon = !!material.userData?.vrmMToon || /(mtoon|toon|cel[_\s-]?shad|anime)/.test(label);

  // Explicit emissive takes priority
  const hasEmissive = !!material.emissiveMap || (material.emissive && (material.emissive.r + material.emissive.g + material.emissive.b) > 0.25 && (material.emissiveIntensity ?? 1) > 0.05);
  if (hasEmissive || /(glow|neon|emiss|led|laser|holo|visor_?light|light_?strip)/.test(label)) return "emissive";

  // Translucent glass / clear visors
  if ((material.transmission ?? 0) > 0.35 || (material.transparent && !material.map && (material.opacity ?? 1) < 0.65) || /(glass|lens|goggle|crystal|visor_?clear|windshield|sunglass)/.test(label)) {
    return "glass";
  }

  // Wet eye / iris / cornea (excluding eyelashes/eyebrows)
  if (/(eye|iris|cornea|sclera|pupil)/.test(label) && !/eyelash|eyebrow|eyelid/.test(label)) return "eye";

  // Hair / fur / eyelash cutout (with anime cel variant when MToon/toon)
  if (/(hair|fur|feather|eyelash|lash|brow|beard|mustache|fringe)/.test(label)) {
    return isToon ? "cel_hair" : "hair_cutout";
  }

  // Explicit non-hair alpha cutout (lace, net, foliage, decals, alphaMap)
  if (material.alphaTest > 0.05 || material.alphaMap || /(lace|fishnet|mesh_?net|foliage|leaf|leaves|petal|cutout|decal)/.test(label)) {
    return "alpha_cutout";
  }

  // Metallic armor / weapons / chrome
  if ((material.metalness ?? 0) >= 0.55 || /(metal|steel|iron|chrome|gold|silver|brass|copper|armor|armour|plate|buckle|blade|sword|gun|weapon|chain|robot|mech|cyber)/.test(label)) {
    return "metal";
  }

  // Organic skin (with SSS; anime skin when MToon/toon)
  if (/(skin|face|head|body|flesh|arm|hand|leg|neck|torso|lips|ear|mouth)/.test(label) && !/(suit|armor|shirt|jacket|pant|glove|boot|shoe|cloth|fabric)/.test(label)) {
    return isToon ? "cel_skin" : "skin";
  }

  // Remaining MToon / anime / toon surfaces
  if (isToon) return "cel_toon";

  if (/(leather|boot|shoe|belt|strap|holster|glove|rubber|latex|tire|sole)/.test(label)) {
    return "leather";
  }

  if ((material.roughness ?? 0.8) <= 0.3 && (material.metalness ?? 0) < 0.55) {
    return "glossy";
  }

  if (/(plastic|vinyl|gloss|shiny|lacquer|ceramic|enamel|helmet|shell|visor)/.test(label)) {
    return "glossy";
  }

  return "cloth";
}

// Resolves final numeric PBR + Alpha + SSS + Emissive + Cel Shading values for a material.
export function resolveMaterialPreset(material, override, meshNames = []) {
  const id = (override?.preset && MATERIAL_PRESETS[override.preset]) ? override.preset : guessMaterialPreset(material, meshNames);
  const base = MATERIAL_PRESETS[id] || MATERIAL_PRESETS.cloth;
  const matEmisRgb = material?.emissive && (material.emissive.r + material.emissive.g + material.emissive.b) > 0.05
    ? [material.emissive.r, material.emissive.g, material.emissive.b]
    : base.emissiveColor;
  const vrmShade = Array.isArray(material?.userData?.vrmShadeColor) ? material.userData.vrmShadeColor : base.celShadowTint;
  const alphaMode = ["OPAQUE", "MASK", "BLEND"].includes(override?.alphaMode) ? override.alphaMode : base.alphaMode;
  const celEnabled = typeof override?.celEnabled === "boolean" ? override.celEnabled : base.celEnabled;

  return {
    preset: base.id,
    roughness: clamp01(override?.roughness ?? (override?.preset ? base.roughness : (typeof material?.roughness === "number" ? material.roughness : base.roughness)), base.roughness),
    metalness: clamp01(override?.metalness ?? (override?.preset ? base.metalness : (typeof material?.metalness === "number" ? material.metalness : base.metalness)), base.metalness),
    specular: clamp01(override?.specular, base.specular),
    emissive: Number.isFinite(override?.emissive) ? Math.max(0, Math.min(5, override.emissive)) : base.emissive,
    emissiveColor: clampRgb(override?.emissiveColor, matEmisRgb),
    alphaMode,
    alphaCutoff: clamp01(override?.alphaCutoff, base.alphaCutoff),
    opacity: clamp01(override?.opacity ?? (override?.preset ? base.opacity : (typeof material?.opacity === "number" && alphaMode === "BLEND" ? material.opacity : base.opacity)), base.opacity),
    subsurface: clamp01(override?.subsurface, base.subsurface),
    sssTint: clampRgb(override?.sssTint, base.sssTint),
    sssRadius: clamp01(override?.sssRadius, base.sssRadius),
    celEnabled,
    celBands: Number.isFinite(override?.celBands) ? Math.max(2, Math.min(6, override.celBands)) : base.celBands,
    celSmoothness: Number.isFinite(override?.celSmoothness) ? Math.max(0.01, Math.min(0.45, override.celSmoothness)) : base.celSmoothness,
    celShadowTint: clampRgb(override?.celShadowTint, vrmShade),
    celRim: Number.isFinite(override?.celRim) ? Math.max(0, Math.min(1.5, override.celRim)) : base.celRim,
    celOutline: Number.isFinite(override?.celOutline) ? Math.max(0, Math.min(1.5, override.celOutline)) : base.celOutline,
    carrier: base.carrier,
  };
}

// Aggregates per-material resolved presets into a character-level summary for atlas.py, VicePeds.asi, and ViceCel.asi.
export function summarizeCharacterMaterials(materialsObj) {
  const entries = Object.values(materialsObj || {}).filter((v) => v && typeof v === "object");
  let alphaMode = "OPAQUE";
  let minOpacity = 1.0;
  let alphaCutoff = 0.5;
  let sssStrength = 0.0;
  let sssRadius = 0.5;
  let sssTint = [1.0, 0.36, 0.22];
  let emissiveScale = 0.0;
  let emissiveColor = [1.0, 1.0, 1.0];
  let hasCel = false;
  let celBands = 3;
  let celSmoothness = 0.08;
  let celRim = 0.0;
  let celOutline = 0.0;
  let celShadowTint = [0.80, 0.76, 0.92];

  for (const m of entries) {
    if (m.alphaMode === "BLEND") {
      alphaMode = "BLEND";
      minOpacity = Math.min(minOpacity, clamp01(m.opacity, 0.5));
    } else if (m.alphaMode === "MASK" && alphaMode === "OPAQUE") {
      alphaMode = "MASK";
      alphaCutoff = clamp01(m.alphaCutoff, 0.5);
    }
    if ((m.subsurface || 0) > sssStrength) {
      sssStrength = m.subsurface;
      sssRadius = m.sssRadius ?? 0.5;
      sssTint = clampRgb(m.sssTint, sssTint);
    }
    if ((m.emissive || 0) > emissiveScale) {
      emissiveScale = m.emissive;
      emissiveColor = clampRgb(m.emissiveColor, emissiveColor);
    }
    if (m.celEnabled) {
      hasCel = true;
      celBands = m.celBands ?? celBands;
      celSmoothness = m.celSmoothness ?? celSmoothness;
      celRim = Math.max(celRim, m.celRim ?? 0.45);
      celOutline = Math.max(celOutline, m.celOutline ?? 0.45);
      celShadowTint = clampRgb(m.celShadowTint, celShadowTint);
    }
  }

  return {
    hasAlpha: alphaMode !== "OPAQUE",
    alphaMode,
    minOpacity: +minOpacity.toFixed(3),
    alphaCutoff: +alphaCutoff.toFixed(3),
    hasSss: sssStrength > 0.02,
    sssStrength: +sssStrength.toFixed(3),
    sssRadius: +sssRadius.toFixed(3),
    sssTint: sssTint.map((v) => +v.toFixed(3)),
    hasEmissive: emissiveScale > 0.05,
    emissiveScale: +emissiveScale.toFixed(3),
    emissiveColor: emissiveColor.map((v) => +v.toFixed(3)),
    hasCel,
    celBands: +celBands.toFixed(2),
    celSmoothness: +celSmoothness.toFixed(3),
    celRim: +celRim.toFixed(3),
    celOutline: +celOutline.toFixed(3),
    celShadowTint: celShadowTint.map((v) => +v.toFixed(3)),
  };
}

// Builds the map embedded into root.userData.characterswap.materials for atlas.py, build.py, and ViceCel.asi.
export function serializeMaterials(src, overrides = new Map()) {
  const out = {};
  const byMat = new Map();
  for (const mesh of src?.meshes || []) {
    for (const m of [].concat(mesh.material || [])) {
      if (!m) continue;
      if (!byMat.has(m)) byMat.set(m, []);
      byMat.get(m).push(mesh.name || "");
    }
  }
  let idx = 0;
  for (const [m, meshNames] of byMat) {
    const key = m.name || meshNames[0] || `material_${idx}`;
    const ov = overrides.get(key) || overrides.get(m.name);
    out[key] = resolveMaterialPreset(m, ov, meshNames);
    idx++;
  }
  return out;
}
