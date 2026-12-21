// "Fix textures": puts images baked from the model's .blend file (electron/main.cjs, tools/blender/fix_textures.py) on
// the loaded model, in place of the colours its file lost.
import * as THREE from "three";
import { studyImage } from "./look.js";

// A clear layer over something, such as the glass of a pair of goggles. The game draws everything solid, so a layer
// like this would hide what is under it.
export const isGlass = (m) => !!m && !m.map && !m.alphaMap && ((m.transmission ?? 0) > 0.5 || (m.transparent && (m.opacity ?? 1) < 0.6));
export const glassMeshes = (src) => src.meshes.filter((mesh) => [].concat(mesh.material).every(isGlass));

// How much of the model (0 to 1) is still white or grey for want of a picture. Parts with a colour of their own don't count.
export function stillBlank(src) {
  let blank = 0, all = 0;
  for (const mesh of src.meshes) {
    const list = [].concat(mesh.material), n = mesh.geometry.attributes.position.count;
    all += n;
    const bare = list.filter((m) => {
      if (!m?.color || hasPicture(m) || isGlass(m) || !mesh.geometry.attributes.uv) return false;
      const { r, g, b } = m.color;
      return Math.min(r, g, b) > 0.3 && Math.max(r, g, b) - Math.min(r, g, b) < 0.05;
    });
    blank += (n * bare.length) / list.length;
  }
  return all ? blank / all : 0;
}

// Do the model's texture coordinates count from the bottom, as in most formats, or from the top, as in glTF?
export const fromBottom = (src) => !/^(GLB|GLTF|VRM|BLEND)$/.test(src.format);

export const hasPicture = (m) => !!m.map?.image && !!(m.map.image.width || m.map.image.naturalWidth) && !studyImage(m.map).blank;

// What Blender needs to know: the names of the model's materials, which of them have no picture, and of its meshes.
export function fixJob(src) {
  const names = new Set(), lost = new Set();
  for (const mesh of src.meshes) for (const m of [].concat(mesh.material)) if (m?.name && !isGlass(m)) names.add(m.name) && !hasPicture(m) && lost.add(m.name);
  return { materials: [...names], lost: [...lost], meshes: src.meshes.map((m) => m.name).filter(Boolean) };
}

async function picture(bytes, colour, upsideDown) {
  const url = URL.createObjectURL(new Blob([bytes], { type: "image/png" }));
  try {
    // An <img>, as WebGL can't turn the other kind of picture (ImageBitmap) over for FBX models.
    const image = new Image();
    image.src = url;
    await image.decode();
    const t = new THREE.Texture(image);
    t.wrapS = t.wrapT = THREE.RepeatWrapping;
    t.colorSpace = colour ? THREE.SRGBColorSpace : THREE.NoColorSpace;
    t.flipY = upsideDown;
    t.needsUpdate = true;
    return t;
  } finally {
    URL.revokeObjectURL(url);
  }
}

// RESULT: { baked: { material name: { colour, normal } }, images: { file: bytes } }. Returns how many materials changed.
export async function applyFix(src, result) {
  const fbx = fromBottom(src);
  const pictures = new Map();
  for (const { colour, normal } of Object.values(result.baked)) {
    if (colour) pictures.set(colour, await picture(result.images[colour], true, fbx));
    if (normal) pictures.set(normal, await picture(result.images[normal], false, fbx));
  }
  const made = new Map(), changed = new Set(), gone = new Set();
  const swap = (m) => {
    const files = m && result.baked[m.name];
    if (!files || isGlass(m)) return m;
    if (!made.has(m)) {
      const s = new THREE.MeshStandardMaterial({ name: m.name, side: m.side, roughness: 0.7, metalness: 0, map: pictures.get(files.colour) });
      // No detail in the .blend file either: keep what the model has.
      s.normalMap = files.normal ? pictures.get(files.normal) : m.normalMap || null;
      if (m.normalScale) s.normalScale.copy(m.normalScale);
      // three.js turns green round for glTF meshes without tangents; a strength meant for the old image doesn't count.
      if (files.normal) s.normalScale.set(1, !fbx && m.normalMap && m.normalScale ? Math.sign(m.normalScale.y) || 1 : fbx ? 1 : -1);
      made.set(m, s);
      changed.add(m.name);
      gone.add(m);
    }
    return made.get(m);
  };
  for (const mesh of src.meshes) mesh.material = Array.isArray(mesh.material) ? mesh.material.map(swap) : swap(mesh.material);
  const used = new Set();
  for (const mesh of src.meshes) for (const m of [].concat(mesh.material)) for (const v of Object.values(m || {})) if (v?.isTexture) used.add(v);
  for (const m of gone) {
    for (const v of Object.values(m)) if (v?.isTexture && !used.has(v)) v.dispose();
    m.dispose();
  }
  return changed.size;
}

// Takes the clear layers off the model (unless explicitly kept via the "glass" material preset). Returns their names.
export function dropGlass(src, materialOverrides) {
  const glass = glassMeshes(src).filter((mesh) => {
    if (!materialOverrides?.size) return true;
    return ![].concat(mesh.material).some((m) => {
      const ov = m && (materialOverrides.get(m.name) || materialOverrides.get(mesh.name));
      return ov?.preset === "glass";
    });
  });
  if (!glass.length || glass.length === src.meshes.length) return [];
  for (const mesh of glass) {
    mesh.visible = false;
    if (!mesh.children.length) mesh.removeFromParent();
  }
  src.meshes = src.meshes.filter((m) => !glass.includes(m));
  return glass.map((m) => m.name || "a clear part");
}
