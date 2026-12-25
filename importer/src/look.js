// How a model looks in the game: honours per-material Alpha (OPAQUE/MASK/BLEND), Skin Subsurface Scattering (SSS),
// Emissive colour & intensity, and Toon/Anime Cel Shading (matching atlas.py + ViceCel.asi).
import * as THREE from "three";
import { resolveMaterialPreset } from "./materialpresets.js";

const SKIP = /eyelash|teeth|tongue/i; // meshes the installer leaves out unless kept (atlas.py and build.py: SKIP)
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

// The material that shows M as the game + ViceCel Core will, honoring Alpha, Skin SSS, Emissive, and Cel Shading.
export function gameMaterial(m, meshName, presetOverride) {
  const way = m.normalMap ? greenPointsDown(m.normalMap) : 0;
  const bumpy = Math.abs(way) >= 0.08;
  const p = resolveMaterialPreset(m, presetOverride || m.userData?.vpMaterial, [meshName || ""]);
  const isMask = p.alphaMode === "MASK";
  const isBlend = p.alphaMode === "BLEND";
  const hasSss = (p.subsurface || 0) > 0.01;
  const hasCel = !!p.celEnabled || p.shadingModel === "cel" || p.shadingModel === "hybrid";
  const isHybrid = p.shadingModel === "hybrid";
  const clearcoat = Math.max(0, Math.min(1, Number(p.clearcoat) || 0));
  const normalStr = Number.isFinite(p.normalStrength) ? Math.max(0, Math.min(2, p.normalStrength)) : 1.0;
  const aoStr = Number.isFinite(p.aoStrength) ? Math.max(0, Math.min(1, p.aoStrength)) : 1.0;
  const emisCol = p.emissive > 0
    ? new THREE.Color(p.emissiveColor[0], p.emissiveColor[1], p.emissiveColor[2])
    : new THREE.Color(0, 0, 0);

  const s = new THREE.MeshStandardMaterial({
    name: m.name,
    color: m.color ? m.color.clone() : new THREE.Color(1, 1, 1),
    map: m.map || null,
    normalMap: bumpy ? m.normalMap : null,
    roughnessMap: m.roughnessMap || null,
    metalnessMap: m.metalnessMap || null,
    aoMap: m.aoMap || null,
    aoMapIntensity: aoStr,
    alphaMap: isMask || isBlend ? (m.alphaMap || null) : null,
    emissiveMap: p.emissive > 0 ? (m.emissiveMap || m.map || null) : null,
    emissive: emisCol,
    emissiveIntensity: p.emissive > 0 ? p.emissive : 0,
    side: isMask || isBlend ? THREE.DoubleSide : (m.side ?? THREE.FrontSide),
    roughness: p.roughness,
    metalness: p.metalness,
    transparent: isBlend,
    opacity: isBlend ? p.opacity : 1,
    alphaTest: isMask ? p.alphaCutoff : 0,
    depthWrite: !isBlend,
  });
  if (bumpy) {
    s.normalScale.set(
      (Math.sign(m.normalScale?.x) || 1) * normalStr,
      (Math.sign(m.normalScale?.y) || 1) * (way > 0 ? -1 : 1) * normalStr,
    );
  } else {
    s.normalScale.set(normalStr, normalStr);
  }
  s.visible = m.visible !== false && (!SKIP.test(meshName || "") || isMask);
  s.userData = { ...(s.userData || {}), vpMaterial: p };

  const { clear, mean } = studyImage(m.map);
  const flattenAlpha = clear && !isMask && !isBlend;
  const invertRough = !!p.invertRoughness && !!s.roughnessMap;
  const rest = new THREE.Vector3(...mean);
  const sssTint = new THREE.Vector3(...(p.sssTint || [1.0, 0.36, 0.22]));
  const celShadow = new THREE.Vector3(...(p.celShadowTint || [0.80, 0.76, 0.92]));
  const celRimCol = new THREE.Vector3(...(p.celRimColor || [1.0, 0.96, 0.92]));
  const celOutCol = new THREE.Vector3(...(p.celOutlineColor || [0.06, 0.05, 0.08]));

  s.onBeforeCompile = (shader) => {
    let header = "";
    if (flattenAlpha) {
      shader.uniforms.restColor = { value: rest };
      header += "uniform vec3 restColor;\n";
      shader.fragmentShader = shader.fragmentShader.replace("#include <map_fragment>", `
        vec4 seen = texture2D(map, vMapUv);
        diffuseColor.rgb *= pow(mix(restColor, pow(max(seen.rgb, 0.0), vec3(1.0 / 2.2)), seen.a), vec3(2.2));`);
    }
    if (invertRough) {
      shader.fragmentShader = shader.fragmentShader.replace(
        "#include <roughnessmap_fragment>",
        THREE.ShaderChunk.roughnessmap_fragment.replace("roughnessFactor *= texelRoughness.g;", "roughnessFactor *= (1.0 - texelRoughness.g);"),
      );
    }
    if (hasSss) {
      shader.uniforms.uSssStrength = { value: p.subsurface };
      shader.uniforms.uSssTint = { value: sssTint };
      header += "uniform float uSssStrength;\nuniform vec3 uSssTint;\n";
    }
    if (clearcoat > 0.01) {
      shader.uniforms.uClearcoat = { value: clearcoat };
      header += "uniform float uClearcoat;\n";
    }
    if (hasCel) {
      shader.uniforms.uCelBands = { value: p.celBands };
      shader.uniforms.uCelSmooth = { value: p.celSmoothness };
      shader.uniforms.uCelShadow = { value: celShadow };
      shader.uniforms.uCelRim = { value: p.celRim };
      shader.uniforms.uCelRimColor = { value: celRimCol };
      shader.uniforms.uCelOutline = { value: p.celOutline };
      shader.uniforms.uCelOutlineColor = { value: celOutCol };
      shader.uniforms.uHybridMix = { value: isHybrid ? 0.38 : 0.12 };
      header += "uniform float uCelBands;\nuniform float uCelSmooth;\nuniform vec3 uCelShadow;\nuniform float uCelRim;\nuniform vec3 uCelRimColor;\nuniform float uCelOutline;\nuniform vec3 uCelOutlineColor;\nuniform float uHybridMix;\n";
    }
    if (header) shader.fragmentShader = header + shader.fragmentShader;

    // The game works out a surface image's third channel from the other two; some files leave it empty.
    shader.fragmentShader = shader.fragmentShader.replace("#include <normal_fragment_maps>",
      THREE.ShaderChunk.normal_fragment_maps.replace("mapN.xy *= normalScale;",
        "mapN.z = sqrt(max(0.0, 1.0 - dot(mapN.xy, mapN.xy)));\n\tmapN.xy *= normalScale;"));

    if (hasSss || hasCel || clearcoat > 0.01) {
      let post = "#include <opaque_fragment>\n";
      if (clearcoat > 0.01) {
        post += `
        {
          float vpCoatNdotV = clamp(abs(dot(normalize(normal), normalize(vViewPosition))), 0.0, 1.0);
          float vpCoatFresnel = pow(1.0 - vpCoatNdotV, 4.0) * 0.65 + 0.06;
          gl_FragColor.rgb += vec3(1.0, 0.99, 0.97) * vpCoatFresnel * uClearcoat * 0.55;
        }`;
      }
      if (hasSss) {
        // Pre-integrated wrap-diffuse warm skin subsurface scatter across terminator & grazing rim.
        post += `
        {
          float vpNdotV = clamp(abs(dot(normalize(normal), normalize(vViewPosition))), 0.0, 1.0);
          float vpLuma = dot(gl_FragColor.rgb, vec3(0.2126, 0.7152, 0.0722));
          float vpTerm = smoothstep(0.03, 0.45, vpLuma) * (1.0 - smoothstep(0.45, 0.85, vpLuma));
          float vpBack = pow(1.0 - vpNdotV, 2.5) * 0.45;
          gl_FragColor.rgb += diffuseColor.rgb * uSssTint * (vpTerm * 0.42 + vpBack) * uSssStrength;
        }`;
      }
      if (hasCel) {
        // Stepped anime/toon cel shading + shadow chroma shift + custom Fresnel rim + custom ink outline.
        post += `
        {
          float vpY = max(dot(gl_FragColor.rgb, vec3(0.2126, 0.7152, 0.0722)), 1e-4);
          vec3 vpChroma = gl_FragColor.rgb / vpY;
          float vpYc = clamp(vpY, 0.0, 1.0);
          float vpSc = vpYc * max(uCelBands, 2.0);
          float vpIdx = floor(vpSc);
          float vpFrac = fract(vpSc);
          float vpSoft = clamp(uCelSmooth, 0.01, 0.45);
          float vpStepped = (vpIdx + smoothstep(0.5 - vpSoft, 0.5 + vpSoft, vpFrac)) / max(uCelBands, 2.0);
          float vpToonY = mix(vpStepped, vpYc, uHybridMix) + max(vpY - 1.0, 0.0);
          float vpShadW = 1.0 - smoothstep(0.18, 0.62, vpToonY);
          vec3 vpCol = mix(vpChroma, vpChroma * uCelShadow, vpShadW * 0.65) * vpToonY;
          float vpNdotV = clamp(abs(dot(normalize(normal), normalize(vViewPosition))), 0.0, 1.0);
          float vpRim = smoothstep(0.55, 0.88, 1.0 - vpNdotV) * uCelRim * 0.45;
          vpCol += uCelRimColor * vpRim;
          float vpInk = smoothstep(0.76, 0.93, 1.0 - vpNdotV) * clamp(uCelOutline, 0.0, 1.0);
          vpCol = mix(vpCol, uCelOutlineColor, vpInk * 0.82);
          gl_FragColor.rgb = max(vpCol, 0.0);
        }`;
      }
      shader.fragmentShader = shader.fragmentShader.replace("#include <opaque_fragment>", post);
    }
  };
  s.customProgramCacheKey = () => `game-look ${flattenAlpha} ${p.preset} ${p.shadingModel} sss:${hasSss} cel:${hasCel} coat:${clearcoat > 0.01} invR:${invertRough}`;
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
