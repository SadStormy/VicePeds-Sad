// Material presets for custom player models: maps each model material onto GTA VI PBR material
// properties (packed into the _0x9D1000D8 shine/material atlas and optional Tier 2 shader carriers)
// instead of flattening every surface onto one matte cloth material.

export const MATERIAL_PRESETS = {
  cloth: {
    id: "cloth",
    label: "Cloth / Matte fabric",
    roughness: 0.85,
    metalness: 0.0,
    specular: 0.20,
    emissive: 0.0,
    alphaMode: "OPAQUE",
    alphaCutoff: 0.5,
    carrier: "opaque_pbr",
  },
  skin: {
    id: "skin",
    label: "Organic skin",
    roughness: 0.55,
    metalness: 0.0,
    specular: 0.45,
    emissive: 0.0,
    alphaMode: "OPAQUE",
    alphaCutoff: 0.5,
    carrier: "opaque_pbr",
  },
  leather: {
    id: "leather",
    label: "Leather / Rubber",
    roughness: 0.42,
    metalness: 0.0,
    specular: 0.60,
    emissive: 0.0,
    alphaMode: "OPAQUE",
    alphaCutoff: 0.5,
    carrier: "opaque_pbr",
  },
  glossy: {
    id: "glossy",
    label: "Glossy plastic / Vinyl",
    roughness: 0.22,
    metalness: 0.05,
    specular: 0.80,
    emissive: 0.0,
    alphaMode: "OPAQUE",
    alphaCutoff: 0.5,
    carrier: "opaque_pbr",
  },
  metal: {
    id: "metal",
    label: "Metal / Armor / Chrome",
    roughness: 0.25,
    metalness: 0.95,
    specular: 0.95,
    emissive: 0.0,
    alphaMode: "OPAQUE",
    alphaCutoff: 0.5,
    carrier: "opaque_pbr",
  },
  eye: {
    id: "eye",
    label: "Wet eye / Cornea",
    roughness: 0.08,
    metalness: 0.0,
    specular: 1.0,
    emissive: 0.0,
    alphaMode: "OPAQUE",
    alphaCutoff: 0.5,
    carrier: "opaque_pbr",
  },
  emissive: {
    id: "emissive",
    label: "Emissive / Neon / Glow",
    roughness: 0.40,
    metalness: 0.0,
    specular: 0.30,
    emissive: 1.5,
    alphaMode: "OPAQUE",
    alphaCutoff: 0.5,
    carrier: "emissive",
  },
  hair_cutout: {
    id: "hair_cutout",
    label: "Hair / Fur / Cutout",
    roughness: 0.60,
    metalness: 0.0,
    specular: 0.35,
    emissive: 0.0,
    alphaMode: "MASK",
    alphaCutoff: 0.5,
    carrier: "cutout",
  },
  glass: {
    id: "glass",
    label: "Glass / Clear visor",
    roughness: 0.06,
    metalness: 0.10,
    specular: 1.0,
    emissive: 0.0,
    alphaMode: "BLEND",
    alphaCutoff: 0.5,
    carrier: "glass",
  },
};

export const PRESET_LIST = Object.values(MATERIAL_PRESETS);

// Detailed PBR map role classifier (supplements materials.js pictureRole without breaking existing tests).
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

// Auto-classifies a Three.js material into a MATERIAL_PRESETS id using both PBR attributes and name cues.
export function guessMaterialPreset(material, meshNames = []) {
  if (!material) return "cloth";
  const label = [material.name || "", ...meshNames].join(" ").toLowerCase();

  // Check explicit PBR signals first
  const hasEmissive = !!material.emissiveMap || (material.emissive && (material.emissive.r + material.emissive.g + material.emissive.b) > 0.25 && (material.emissiveIntensity ?? 1) > 0.05);
  if (hasEmissive || /(glow|neon|emiss|led|laser|holo|visor_?light|light_?strip)/.test(label)) return "emissive";

  if ((material.transmission ?? 0) > 0.35 || (material.transparent && !material.map && (material.opacity ?? 1) < 0.65) || /(glass|lens|goggle|crystal|visor_?clear|windshield|sunglass)/.test(label)) {
    return "glass";
  }

  if (/(eye|iris|cornea|sclera|pupil)/.test(label) && !/eyelash|eyebrow|eyelid/.test(label)) return "eye";

  if (material.alphaTest > 0.05 || /(hair|fur|feather|eyelash|lash|brow|beard|mustache|fringe|lace|foliage)/.test(label)) {
    return "hair_cutout";
  }

  if ((material.metalness ?? 0) >= 0.55 || /(metal|steel|iron|chrome|gold|silver|brass|copper|armor|armour|plate|buckle|blade|sword|gun|weapon|chain|robot|mech|cyber)/.test(label)) {
    return "metal";
  }

  if (/(skin|face|head|body|flesh|arm|hand|leg|neck|torso|lips|ear|mouth)/.test(label) && !/(suit|armor|shirt|jacket|pant|glove|boot|shoe|cloth|fabric)/.test(label)) {
    return "skin";
  }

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

// Resolves final numeric PBR values for a material given optional user overrides.
export function resolveMaterialPreset(material, override, meshNames = []) {
  const id = (override?.preset && MATERIAL_PRESETS[override.preset]) ? override.preset : guessMaterialPreset(material, meshNames);
  const base = MATERIAL_PRESETS[id] || MATERIAL_PRESETS.cloth;
  const clamp01 = (v, fb) => (Number.isFinite(v) ? Math.max(0, Math.min(1, v)) : fb);
  return {
    preset: base.id,
    roughness: clamp01(override?.roughness ?? (override?.preset ? base.roughness : (typeof material?.roughness === "number" ? material.roughness : base.roughness)), base.roughness),
    metalness: clamp01(override?.metalness ?? (override?.preset ? base.metalness : (typeof material?.metalness === "number" ? material.metalness : base.metalness)), base.metalness),
    specular: clamp01(override?.specular, base.specular),
    emissive: Number.isFinite(override?.emissive) ? Math.max(0, Math.min(5, override.emissive)) : base.emissive,
    alphaMode: override?.alphaMode || base.alphaMode,
    alphaCutoff: clamp01(override?.alphaCutoff, base.alphaCutoff),
    carrier: base.carrier,
  };
}

// Builds the map embedded into root.userData.characterswap.materials for atlas.py & build.py.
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
