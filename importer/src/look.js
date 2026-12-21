// How a model looks in the game. The installer (tools/zdd/atlas.py) keeps a part's colour image, colour and surface
// (normal) image, and the game draws the result solid on one cloth material. Metal, glass, glow, gloss and see-through
// settings of the file don't get there, so showing them makes a model look faded or hollow when it won't be.
import * as THREE from "three";
import { resolveMaterialPreset } from "./materialpresets.js";

const SKIP = /eyelash|teeth|tongue/i; // meshes the installer leaves out (atlas.py and build.py: SKIP)
const images = new WeakMap(); // image -> what studyImage found
const bumps = new WeakMap(); // image -> what greenPointsDown found

// An image's pixels, at most MOST wide and high: { data (RGBA bytes), width, height }, or null when it can't be read.
function pixels(image, most) {
  try {
    if (image.data) return image.data.BYTES_PER_ELEMENT === 1 && image.data.length === image.width * image.height * 4 ? image : null;
    const c = document.createElement("canvas");
    const k = Math.min(1, most / Math.max(image.width, image.height));
    c.width = Math.max(1, Math.round(image.width * k));
    c.height = Math.max(1, Math.round(image.height * k));
    const g = c.getContext("2d", { willReadFrequently: true });
    g.drawImage(image, 0, 0, c.width, c.height);
    return g.getImageData(0, 0, c.width, c.height);
  } catch {
    return null;
  }
}

// The same test as atlas.py's green_points_down: + for DirectX surface maps, - for OpenGL, near 0 for a flat one or
// an image that isn't of bumps (which the installer leaves out).
export function greenPointsDown(texture) {
  const image = texture?.image;
  if (!image) return 0;
  if (bumps.has(image)) return bumps.get(image);
  const p = pixels(image, 1024);
  let s = 0, a = 0, b = 0;
  if (p) {
    const { data, width: w, height: h } = p;
    for (let y = 2; y < h - 2; y += 2)
      for (let x = 2; x < w - 2; x += 2) {
        const i = (y * w + x) * 4;
        const u = data[i + w * 4] - data[i - w * 4], v = data[i + 5] - data[i - 3];
        if (Math.abs(u) < 90 && Math.abs(v) < 90) (s += u * v), (a += u * u), (b += v * v);
      }
  }
  const way = !p ? -1 : a && b ? s / Math.sqrt(a * b) : 0; // unreadable: as glTF says it should be
  bumps.set(image, way);
  return way;
}

// { clear: has see-through pixels, mean: average colour of the solid ones, blank: one colour all over } of a texture.
export function studyImage(texture) {
  const image = texture?.image;
  if (!image) return { clear: false, mean: [1, 1, 1], blank: false };
  if (images.has(image)) return images.get(image);
  const out = { clear: false, mean: [0.5, 0.5, 0.5], blank: false };
  images.set(image, out);
  const data = pixels(image, 512)?.data;
  if (!data) return out; // taken as solid
  const sum = [0, 0, 0], low = [255, 255, 255], high = [0, 0, 0];
  let n = 0;
  for (let i = 0; i < data.length; i += 4) {
    if (data[i + 3] < 250) out.clear = true;
    if (data[i + 3] <= 200) continue;
    n++;
    for (let k = 0; k < 3; k++) {
      const v = data[i + k];
      sum[k] += v;
      if (v < low[k]) low[k] = v;
      if (v > high[k]) high[k] = v;
    }
  }
  if (n) out.mean = sum.map((s) => s / n / 255);
  out.blank = !out.clear && n > 0 && high.every((h, k) => h - low[k] <= 4);
  return out;
}

// The material that shows M as the game will, honoring its Material Preset (or auto-classified preset).
export function gameMaterial(m, meshName, presetOverride) {
  const way = m.normalMap ? greenPointsDown(m.normalMap) : 0;
  const bumpy = Math.abs(way) >= 0.08;
  const p = resolveMaterialPreset(m, presetOverride || m.userData?.vpMaterial, [meshName || ""]);
  const isMask = p.alphaMode === "MASK";
  const isBlend = p.alphaMode === "BLEND";
  const s = new THREE.MeshStandardMaterial({
    name: m.name,
    color: m.color ? m.color.clone() : new THREE.Color(1, 1, 1),
    map: m.map || null,
    normalMap: bumpy ? m.normalMap : null,
    roughnessMap: m.roughnessMap || null,
    metalnessMap: m.metalnessMap || null,
    emissiveMap: p.emissive > 0 ? (m.emissiveMap || m.map || null) : null,
    emissive: p.emissive > 0 ? (m.emissive && (m.emissive.r + m.emissive.g + m.emissive.b) > 0.01 ? m.emissive.clone() : new THREE.Color(1, 1, 1)) : new THREE.Color(0, 0, 0),
    emissiveIntensity: p.emissive > 0 ? p.emissive : 0,
    side: isMask || isBlend ? THREE.DoubleSide : (m.side ?? THREE.FrontSide),
    roughness: p.roughness,
    metalness: p.metalness,
    transparent: isBlend,
    opacity: isBlend ? Math.min(0.45, m.opacity ?? 0.35) : 1,
    alphaTest: isMask ? p.alphaCutoff : 0,
  });
  if (bumpy) s.normalScale.set(Math.sign(m.normalScale?.x) || 1, (Math.sign(m.normalScale?.y) || 1) * (way > 0 ? -1 : 1));
  s.visible = m.visible !== false && (!SKIP.test(meshName || "") || isMask);
  const { clear, mean } = studyImage(m.map);
  const flattenAlpha = clear && !isMask && !isBlend;
  const rest = new THREE.Vector3(...mean);
  s.onBeforeCompile = (shader) => {
    if (flattenAlpha) {
      // See-through pixels on opaque carriers get the average colour of solid ones, as atlas.py's opaque() does.
      shader.uniforms.restColor = { value: rest };
      shader.fragmentShader = "uniform vec3 restColor;\n" + shader.fragmentShader.replace("#include <map_fragment>", `
        vec4 seen = texture2D(map, vMapUv);
        diffuseColor.rgb *= pow(mix(restColor, pow(max(seen.rgb, 0.0), vec3(1.0 / 2.2)), seen.a), vec3(2.2));`);
    }
    // The game works out a surface image's third channel from the other two; some files leave it empty.
    shader.fragmentShader = shader.fragmentShader.replace("#include <normal_fragment_maps>",
      THREE.ShaderChunk.normal_fragment_maps.replace("mapN.xy *= normalScale;",
        "mapN.z = sqrt(max(0.0, 1.0 - dot(mapN.xy, mapN.xy)));\n\tmapN.xy *= normalScale;"));
  };
  s.customProgramCacheKey = () => `game-look ${flattenAlpha} ${p.preset}`;
  return s;
}

// Parts of a model that come out plain white: their colour image is blank, so the file doesn't hold their colours.
export function plainParts(meshes) {
  const plain = new Map();
  let all = 0;
  for (const mesh of meshes) {
    if (SKIP.test(mesh.name)) continue;
    const g = mesh.geometry, mats = [].concat(mesh.material);
    const total = g.index ? g.index.count : g.attributes.position.count;
    const groups = Array.isArray(mesh.material) && g.groups.length ? g.groups : [{ start: 0, count: total, materialIndex: 0 }];
    for (const { count, materialIndex } of groups) {
      const m = mats[materialIndex];
      const size = Math.min(count, total);
      if (!m || !(size > 0)) continue;
      all += size;
      if (m.map && studyImage(m.map).blank && studyImage(m.map).mean.every((v) => v > 0.95) && Math.min(m.color.r, m.color.g, m.color.b) > 0.8) plain.set(m.name || mesh.name, (plain.get(m.name || mesh.name) || 0) + size);
    }
  }
  const part = [...plain.values()].reduce((a, b) => a + b, 0) / (all || 1);
  return { names: [...plain.keys()], part };
}
