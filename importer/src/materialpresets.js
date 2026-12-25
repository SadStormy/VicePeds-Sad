// Material presets for custom player models: maps each model material onto GTA VI PBR + ViceCel Core
// properties (Alpha cutout/translucent, Skin Subsurface Scattering, Emissive, and Toon/Anime Cel Shading)
// instead of flattening every surface onto one matte cloth material.

export const SHADING_MODELS = {
  pbr: { id: "pbr", label: "PBR Realistic" },
  cel: { id: "cel", label: "Anime Cel / Toon" },
  hybrid: { id: "hybrid", label: "Hybrid PBR + Cel" },
};

const BASE_DEFAULTS = {
  shadingModel: "pbr",
  roughness: 0.85,
  metalness: 0.0,
  specular: 0.20,
  normalStrength: 1.0,
  aoStrength: 1.0,
  clearcoat: 0.0,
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
  celRimColor: [1.0, 0.96, 0.92],
  celOutline: 0.45,
  celOutlineColor: [0.06, 0.05, 0.08],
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
    clearcoat: 0.15,
  }),
  glossy: def({
    id: "glossy",
    label: "Glossy plastic / Vinyl",
    roughness: 0.22,
    metalness: 0.05,
    specular: 0.80,
    clearcoat: 0.45,
  }),
  metal: def({
    id: "metal",
    label: "Metal / Armor / Chrome",
    roughness: 0.25,
    metalness: 0.95,
    specular: 0.95,
    clearcoat: 0.25,
  }),
  eye: def({
    id: "eye",
    label: "Wet eye / Cornea",
    roughness: 0.08,
    metalness: 0.0,
    specular: 1.0,
    clearcoat: 0.85,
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
    clearcoat: 0.90,
    alphaMode: "BLEND",
    opacity: 0.35,
    carrier: "glass",
  }),
  cel_toon: def({
    id: "cel_toon",
    label: "Cel / Toon (Anime)",
    shadingModel: "cel",
    roughness: 0.75,
    metalness: 0.0,
    specular: 0.30,
    celEnabled: true,
    celBands: 3,
    celSmoothness: 0.08,
    celShadowTint: [0.78, 0.75, 0.94],
    celRim: 0.55,
    celRimColor: [1.0, 0.96, 0.92],
    celOutline: 0.50,
    celOutlineColor: [0.06, 0.05, 0.08],
    carrier: "cel_toon",
  }),
  cel_skin: def({
    id: "cel_skin",
    label: "Anime Skin (Cel + SSS)",
    shadingModel: "cel",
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
    celRimColor: [1.0, 0.94, 0.90],
    celOutline: 0.42,
    celOutlineColor: [0.10, 0.06, 0.08],
    carrier: "cel_skin",
  }),
  cel_hair: def({
    id: "cel_hair",
    label: "Anime Hair (Cel + Alpha)",
    shadingModel: "cel",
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
    celRimColor: [1.0, 0.97, 0.94],
    celOutline: 0.45,
    celOutlineColor: [0.06, 0.05, 0.09],
    carrier: "cel_cutout",
  }),
};

export const PRESET_LIST = Object.values(MATERIAL_PRESETS);

// Detailed PBR/NPR map role classifier (supplements materials.js pictureRole without breaking existing tests).
const PBR_ROLES = [
  ["orm", /^(orm|arm|rma|mra|metallicroughness|metalrough|roughmetal|comp)$/],
  ["roughness", /^(rough(ness)?|gloss(iness)?|smooth(ness)?)$/],
  ["metallic", /^(metal(lic|ness)?|spec(ular)?)$/],
  ["ao", /^(ao|occ(lusion)?|ambientocc(lusion)?|cavity)$/],
  ["toon", /^(toon|ramp|celramp|toonramp|lut|matcap)$/],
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

export const ALPHA_IMAGE_EXT = /\.(png|webp|tga|tiff?|gif)$/i;
export const NO_ALPHA_IMAGE_EXT = /\.(jpe?g|bmp)$/i;

// True for formats that natively support an Alpha channel (e.g. .png, .webp, .tga, .tif); false for .jpg/.jpeg/.bmp.
export function supportsAlphaFormat(filename) {
  const s = String(filename || "").trim();
  if (!s) return true; // embedded/unnamed textures (e.g. from GLB/PNG buffer) may carry RGBA alpha
  if (NO_ALPHA_IMAGE_EXT.test(s)) return false;
  return ALPHA_IMAGE_EXT.test(s);
}

// Extracts raw RGBA Uint8ClampedArray from either a browser Image/Canvas or a Node/Three DataTexture.
function readTextureRgba(texture, targetW = 0, targetH = 0) {
  const image = texture?.image;
  if (!image || !image.width || !image.height) return null;
  const w = targetW || image.width;
  const h = targetH || image.height;
  if (image.data && image.data.length >= image.width * image.height * 4) {
    if (w === image.width && h === image.height) {
      return { width: w, height: h, data: new Uint8ClampedArray(image.data.buffer, image.data.byteOffset, w * h * 4) };
    }
    // Nearest/bilinear software resample for headless Node tests without DOM Canvas.
    const out = new Uint8ClampedArray(w * h * 4);
    for (let y = 0; y < h; y++) {
      const sy = Math.min(image.height - 1, Math.floor((y + 0.5) * image.height / h));
      for (let x = 0; x < w; x++) {
        const sx = Math.min(image.width - 1, Math.floor((x + 0.5) * image.width / w));
        const si = (sy * image.width + sx) * 4;
        const di = (y * w + x) * 4;
        out[di] = image.data[si];
        out[di + 1] = image.data[si + 1];
        out[di + 2] = image.data[si + 2];
        out[di + 3] = image.data[si + 3];
      }
    }
    return { width: w, height: h, data: out };
  }
  if (typeof document !== "undefined") {
    const c = document.createElement("canvas");
    c.width = w;
    c.height = h;
    const g = c.getContext("2d", { willReadFrequently: true });
    g.drawImage(image, 0, 0, w, h);
    return { width: w, height: h, data: g.getImageData(0, 0, w, h).data };
  }
  return null;
}

function makeCanvasOrDataTexture(THREE, rgba, w, h, { name = "", colorSpace = THREE.NoColorSpace, flipY = true } = {}) {
  let tex;
  if (typeof document !== "undefined") {
    const c = document.createElement("canvas");
    c.width = w;
    c.height = h;
    const g = c.getContext("2d");
    g.putImageData(new ImageData(new Uint8ClampedArray(rgba), w, h), 0, 0);
    tex = new THREE.CanvasTexture(c);
  } else {
    tex = new THREE.DataTexture(new Uint8Array(rgba), w, h, THREE.RGBAFormat);
  }
  tex.name = name;
  tex.wrapS = tex.wrapT = THREE.RepeatWrapping;
  tex.colorSpace = colorSpace;
  tex.flipY = flipY;
  tex.needsUpdate = true;
  return tex;
}

// Inspects whether a texture carries real transparency in its Alpha channel (and whether its filename format supports alpha).
export function inspectImageAlpha(texture, filename = "") {
  const name = filename || texture?.name || "";
  const supportsFormat = supportsAlphaFormat(name);
  if (!texture?.image?.width) return { supportsFormat, hasAlpha: false, minAlpha: 255 };
  if (!supportsFormat) return { supportsFormat: false, hasAlpha: false, minAlpha: 255 };
  const sampleW = Math.min(256, texture.image.width);
  const sampleH = Math.min(256, texture.image.height);
  const px = readTextureRgba(texture, sampleW, sampleH);
  if (!px) return { supportsFormat, hasAlpha: false, minAlpha: 255 };
  let minAlpha = 255;
  for (let i = 3; i < px.data.length; i += 4) {
    if (px.data[i] < minAlpha) minAlpha = px.data[i];
  }
  return { supportsFormat, hasAlpha: minAlpha < 250, minAlpha };
}

// Packs separate Roughness, Metallic, and optional AO textures into a single glTF 2.0 ORM texture
// (R = AO, G = Roughness, B = Metallic, A = 255) so GLTFExporter & atlas.py preserve both maps losslessly.
export function packOrmTexture(THREE, { roughTex = null, metalTex = null, aoTex = null, invertRoughness = false, roughFallback = 1.0, metalFallback = 0.0 } = {}) {
  const ref = roughTex || metalTex || aoTex;
  if (!ref?.image?.width) return null;
  const w = Math.min(2048, Math.max(roughTex?.image?.width || 0, metalTex?.image?.width || 0, aoTex?.image?.width || 0));
  const h = Math.min(2048, Math.max(roughTex?.image?.height || 0, metalTex?.image?.height || 0, aoTex?.image?.height || 0));
  const rPx = roughTex ? readTextureRgba(roughTex, w, h) : null;
  const mPx = metalTex ? readTextureRgba(metalTex, w, h) : null;
  const aPx = aoTex ? readTextureRgba(aoTex, w, h) : null;
  if (!rPx && !mPx && !aPx) return null;
  const out = new Uint8ClampedArray(w * h * 4);
  const defR = Math.round(clamp01(roughFallback, 1.0) * 255);
  const defM = Math.round(clamp01(metalFallback, 0.0) * 255);
  const isSharedOrm = !!(roughTex && metalTex && roughTex === metalTex);
  for (let i = 0; i < w * h * 4; i += 4) {
    const ao = aPx ? aPx.data[i] : (isSharedOrm && rPx ? rPx.data[i] : 255);
    let rough = rPx ? rPx.data[i + 1] : defR;
    if (invertRoughness) rough = 255 - rough;
    // Packed ORM stores metallic in B; standalone monochrome/red metallic maps store value in R.
    const metal = mPx ? (isSharedOrm ? mPx.data[i + 2] : mPx.data[i]) : defM;
    out[i] = ao;
    out[i + 1] = rough;
    out[i + 2] = metal;
    out[i + 3] = 255;
  }
  return makeCanvasOrDataTexture(THREE, out, w, h, {
    name: "packed_orm.png",
    colorSpace: THREE.NoColorSpace,
    flipY: ref.flipY ?? true,
  });
}

// Composites a standalone Alpha texture (from its PNG alpha channel, or grayscale luma when alphaFromLuma=true)
// into Base Color RGBA so GLTFExporter & atlas.py preserve transparency losslessly (glTF drops material.alphaMap).
export function compositeAlphaIntoBaseColor(THREE, { colourTex = null, alphaTex = null, baseColor = [1, 1, 1], alphaFromLuma = false, invertAlpha = false } = {}) {
  if (!alphaTex?.image?.width) return colourTex;
  const w = Math.min(2048, Math.max(colourTex?.image?.width || 0, alphaTex.image.width));
  const h = Math.min(2048, Math.max(colourTex?.image?.height || 0, alphaTex.image.height));
  const cPx = colourTex ? readTextureRgba(colourTex, w, h) : null;
  const aPx = readTextureRgba(alphaTex, w, h);
  if (!aPx) return colourTex;
  const alphaInfo = inspectImageAlpha(alphaTex);
  const useAlphaChannel = !alphaFromLuma && alphaInfo.hasAlpha;
  const br = Math.round(clamp01(baseColor[0], 1) * 255);
  const bg = Math.round(clamp01(baseColor[1], 1) * 255);
  const bb = Math.round(clamp01(baseColor[2], 1) * 255);
  const out = new Uint8ClampedArray(w * h * 4);
  for (let i = 0; i < w * h * 4; i += 4) {
    out[i] = cPx ? cPx.data[i] : br;
    out[i + 1] = cPx ? cPx.data[i + 1] : bg;
    out[i + 2] = cPx ? cPx.data[i + 2] : bb;
    let a = useAlphaChannel
      ? aPx.data[i + 3]
      : Math.round(0.2126 * aPx.data[i] + 0.7152 * aPx.data[i + 1] + 0.0722 * aPx.data[i + 2]);
    if (invertAlpha) a = 255 - a;
    out[i + 3] = a;
  }
  return makeCanvasOrDataTexture(THREE, out, w, h, {
    name: (colourTex?.name || "basecolor_alpha").replace(/\.[^.]+$/, "") + "_rgba.png",
    colorSpace: THREE.SRGBColorSpace,
    flipY: (colourTex ?? alphaTex).flipY ?? true,
  });
}

// Resolves final numeric PBR + Alpha + SSS + Emissive + Cel Shading + Image Map flags for a material.
export function resolveMaterialPreset(material, override, meshNames = []) {
  const id = (override?.preset && MATERIAL_PRESETS[override.preset]) ? override.preset : guessMaterialPreset(material, meshNames);
  const base = MATERIAL_PRESETS[id] || MATERIAL_PRESETS.cloth;
  const matEmisRgb = material?.emissive && (material.emissive.r + material.emissive.g + material.emissive.b) > 0.05
    ? [material.emissive.r, material.emissive.g, material.emissive.b]
    : base.emissiveColor;
  const vrmShade = Array.isArray(material?.userData?.vrmShadeColor) ? material.userData.vrmShadeColor : base.celShadowTint;
  const alphaMode = ["OPAQUE", "MASK", "BLEND"].includes(override?.alphaMode) ? override.alphaMode : base.alphaMode;

  let shadingModel = SHADING_MODELS[override?.shadingModel] ? override.shadingModel : base.shadingModel;
  let celEnabled;
  if (SHADING_MODELS[override?.shadingModel]) {
    celEnabled = shadingModel !== "pbr";
  } else if (typeof override?.celEnabled === "boolean") {
    celEnabled = override.celEnabled;
    shadingModel = celEnabled ? (base.shadingModel === "hybrid" ? "hybrid" : "cel") : "pbr";
  } else {
    celEnabled = base.celEnabled;
  }

  return {
    preset: base.id,
    shadingModel,
    roughness: clamp01(override?.roughness ?? (override?.preset ? base.roughness : (typeof material?.roughness === "number" ? material.roughness : base.roughness)), base.roughness),
    metalness: clamp01(override?.metalness ?? (override?.preset ? base.metalness : (typeof material?.metalness === "number" ? material.metalness : base.metalness)), base.metalness),
    specular: clamp01(override?.specular, base.specular),
    normalStrength: Number.isFinite(override?.normalStrength) ? Math.max(0, Math.min(2, override.normalStrength)) : base.normalStrength,
    aoStrength: clamp01(override?.aoStrength, base.aoStrength),
    clearcoat: clamp01(override?.clearcoat, base.clearcoat),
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
    celRimColor: clampRgb(override?.celRimColor, base.celRimColor),
    celOutline: Number.isFinite(override?.celOutline) ? Math.max(0, Math.min(1.5, override.celOutline)) : base.celOutline,
    celOutlineColor: clampRgb(override?.celOutlineColor, base.celOutlineColor),
    invertRoughness: !!override?.invertRoughness,
    invertAlpha: !!override?.invertAlpha,
    alphaFromLuma: !!override?.alphaFromLuma,
    carrier: base.carrier,
  };
}

// Aggregates per-material resolved presets into a character-level summary for atlas.py, ViceMaterials.dll, VicePeds.asi, and ViceCel.asi.
export function summarizeCharacterMaterials(materialsObj) {
  const entries = Object.values(materialsObj || {}).filter((v) => v && typeof v === "object");
  let alphaMode = "OPAQUE";
  let minOpacity = 1.0;
  let blendCount = 0;
  let blendOpacitySum = 0.0;
  let alphaCutoff = 0.5;
  let sssStrength = 0.0;
  let sssRadius = 0.5;
  let sssTint = [1.0, 0.36, 0.22];
  let emissiveScale = 0.0;
  let emissiveColor = [1.0, 1.0, 1.0];
  let hasCel = false;
  let hasHybrid = false;
  let hasPbrNonCel = false;
  let celPriority = -1;
  let celBands = 3;
  let celSmoothness = 0.08;
  let celRim = 0.0;
  let celOutline = 0.0;
  let celShadowTint = [0.80, 0.76, 0.92];
  let celRimColor = [1.0, 0.96, 0.92];
  let celOutlineColor = [0.06, 0.05, 0.08];
  let pbrSpecular = 0.20;
  let aoStrength = 1.0;
  let clearcoat = 0.0;
  let hasPbrEnhanced = false;

  for (const m of entries) {
    if (m.alphaMode === "BLEND") {
      alphaMode = "BLEND";
      const op = clamp01(m.opacity, 0.5);
      minOpacity = Math.min(minOpacity, op);
      blendCount++;
      blendOpacitySum += op;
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
    pbrSpecular = Math.max(pbrSpecular, clamp01(m.specular, 0.20));
    clearcoat = Math.max(clearcoat, clamp01(m.clearcoat, 0.0));
    if (Number.isFinite(m.aoStrength)) aoStrength = Math.min(aoStrength, clamp01(m.aoStrength, 1.0));
    if ((m.clearcoat || 0) > 0.05 || (m.metalness || 0) > 0.15 || Math.abs((m.specular ?? 0.2) - 0.2) > 0.15) {
      hasPbrEnhanced = true;
    }
    if (m.shadingModel === "hybrid") hasHybrid = true;
    if (m.celEnabled || m.shadingModel === "cel" || m.shadingModel === "hybrid") {
      hasCel = true;
      const prio = m.preset === "cel_skin" ? 3 : m.preset === "cel_toon" ? 2 : m.preset === "cel_hair" ? 1 : 0;
      if (prio > celPriority) {
        celPriority = prio;
        celBands = m.celBands ?? celBands;
        celSmoothness = m.celSmoothness ?? celSmoothness;
        celShadowTint = clampRgb(m.celShadowTint, celShadowTint);
        celRimColor = clampRgb(m.celRimColor, celRimColor);
        celOutlineColor = clampRgb(m.celOutlineColor, celOutlineColor);
      }
      celRim = Math.max(celRim, m.celRim ?? 0.45);
      celOutline = Math.max(celOutline, m.celOutline ?? 0.45);
    } else {
      hasPbrNonCel = true;
    }
  }

  const shadingModel = hasHybrid || (hasCel && hasPbrNonCel && clearcoat > 0.25)
    ? "hybrid"
    : hasCel
      ? "cel"
      : "pbr";

  const wholeBodyOpacity = entries.length > 0 && blendCount === entries.length
    ? (blendOpacitySum / blendCount)
    : 1.0;

  return {
    shadingModel,
    hasPbrEnhanced,
    pbrSpecular: +pbrSpecular.toFixed(3),
    aoStrength: +aoStrength.toFixed(3),
    clearcoat: +clearcoat.toFixed(3),
    hasAlpha: alphaMode !== "OPAQUE",
    alphaMode,
    minOpacity: +minOpacity.toFixed(3),
    wholeBodyOpacity: +wholeBodyOpacity.toFixed(3),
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
    celRimColor: celRimColor.map((v) => +v.toFixed(3)),
    celOutline: +celOutline.toFixed(3),
    celOutlineColor: celOutlineColor.map((v) => +v.toFixed(3)),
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

export function exportMaterialsJson(src, overrides = new Map()) {
  const materials = src instanceof Map
    ? Object.fromEntries(src)
    : src?.meshes
      ? serializeMaterials(src, overrides)
      : (src && typeof src === "object" ? src : {});
  return JSON.stringify({
    version: 2,
    materials,
    materialSummary: summarizeCharacterMaterials(materials),
  }, null, 2);
}

export function importMaterialsJson(jsonText) {
  const parsed = JSON.parse(String(jsonText || ""));
  const raw = parsed && typeof parsed.materials === "object" ? parsed.materials : parsed;
  if (!raw || typeof raw !== "object" || Array.isArray(raw)) {
    throw new Error("Material JSON must be an object mapping material names to PBR/Cel properties.");
  }
  const map = new Map();
  for (const [key, val] of Object.entries(raw)) {
    if (!key || !val || typeof val !== "object") continue;
    map.set(key, resolveMaterialPreset(null, val, [key]));
  }
  return map;
}
