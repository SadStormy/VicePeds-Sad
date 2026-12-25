// The Textures & Materials panel: per-part PBR/NPR presets + dedicated per-channel image mapping
// (.png, .jpg, .webp, .tga, .tif) for Base Color, Normal, Roughness, Metallic, ORM, Alpha (PNG alpha-channel
// validated), and Emissive, plus live Alpha, Skin SSS, Emissive & Anime Cel Shading controls.
import * as THREE from "three";
import { isNormalMap, isPicture, loadPicture, matchPictures, nearPictures, pictureRole } from "./materials.js";
import {
  MATERIAL_PRESETS,
  PRESET_LIST,
  exportMaterialsJson,
  hexToRgb01,
  importMaterialsJson,
  inspectImageAlpha,
  pbrRole,
  resolveMaterialPreset,
  rgb01ToHex,
  supportsAlphaFormat,
} from "./materialpresets.js";
import { fromBottom, hasPicture, isGlass } from "./textures.js";

const $ = (id) => document.getElementById(id);
const WIDTH = 344; // of the panel and its margin, as in index.html
const MOST = 90; // pictures in the tray
const some = (n, what) => `${n} ${what}${n === 1 ? "" : "s"}`;

const MAP_CHANNELS = [
  { id: "colour", label: "Base Color", prop: "map", isColour: true, accept: ".png,.jpg,.jpeg,.webp,.tga,.tif,.tiff,.bmp" },
  { id: "normal", label: "Normal", prop: "normalMap", isColour: false, accept: ".png,.jpg,.jpeg,.webp,.tga,.tif,.tiff,.bmp" },
  { id: "roughness", label: "Roughness", prop: "roughnessMap", isColour: false, accept: ".png,.jpg,.jpeg,.webp,.tga,.tif,.tiff,.bmp" },
  { id: "metallic", label: "Metallic", prop: "metalnessMap", isColour: false, accept: ".png,.jpg,.jpeg,.webp,.tga,.tif,.tiff,.bmp" },
  { id: "ao", label: "Ambient Occlusion", prop: "aoMap", isColour: false, accept: ".png,.jpg,.jpeg,.webp,.tga,.tif,.tiff,.bmp" },
  { id: "alpha", label: "Alpha (PNG)", prop: "alphaMap", isColour: false, accept: ".png,.webp,.tga,.tif,.tiff,.gif,.jpg,.jpeg" },
  { id: "emissive", label: "Emissive", prop: "emissiveMap", isColour: true, accept: ".png,.jpg,.jpeg,.webp,.tga,.tif,.tiff,.bmp" },
  { id: "toon", label: "Toon Ramp LUT", prop: "toonRampMap", isColour: true, accept: ".png,.jpg,.jpeg,.webp,.tga,.tif,.tiff,.bmp" },
  { id: "orm", label: "ORM Packed", prop: "orm", isColour: false, accept: ".png,.jpg,.jpeg,.webp,.tga,.tif,.tiff,.bmp" },
];

// ctx: { viewer, host, source(), status(text, isError), busy(), before(), changed(fixed), closed(), materials?(), setMaterial?(key, ov), resetMaterials?(mode) }
export function texturePanel(ctx) {
  const { viewer } = ctx;
  const panel = { shown: false };
  let parts = [], chosen = null, activeChannel = "colour", past = [], given = [], around = [], busy = false, scrolled = null;

  // ---------- the model's parts: one per material ----------
  function findParts() {
    const src = ctx.source(), found = new Map();
    for (const mesh of src?.meshes || [])
      for (const m of [].concat(mesh.material)) {
        if (!m) continue;
        if (!found.has(m)) found.set(m, { material: m, meshes: [], uv: false });
        const p = found.get(m);
        p.meshes.push(mesh);
        p.uv ||= !!mesh.geometry.attributes.uv;
      }
    const overrides = ctx.materials?.() || new Map();
    parts = [...found.values()].map((p, id) => {
      const key = p.material.name || p.meshes[0]?.name || `material_${id}`;
      const meshNames = p.meshes.map((m) => m.name || "");
      const ov = overrides.get(key) || overrides.get(p.material.name);
      const resolved = resolveMaterialPreset(p.material, ov, meshNames);
      return {
        ...p, id, key, meshNames, resolved,
        label: p.material.name || p.meshes[0].name || `Part ${id + 1}`,
        bare: p.uv && !hasPicture(p.material) && !isGlass(p.material),
      };
    });
    if (chosen !== null && !parts[chosen]) chosen = null;
  }
  const namesOf = (p) => [p.material.name, hasPicture(p.material) ? "" : p.material.map?.name, ...new Set(p.meshes.map((m) => m.name)), parts.length === 1 ? ctx.source().name : ""];

  // ---------- putting pictures on ----------
  function remember() {
    past.push({ fixed: ctx.source().fixed || ctx.source().partly, wore: ctx.source().meshes.map((m) => [m, m.material]) });
    if (past.length > 60) past.shift();
  }
  // PICTURES: { colour, normal, roughness, metallic, ao, orm, emissive, alpha, toon } textures; null takes one off, undefined leaves it.
  function wear(part, pictures) {
    const was = part.material, bottom = fromBottom(ctx.source());
    const now = new THREE.MeshStandardMaterial({
      name: was.name,
      side: was.side,
      roughness: typeof was.roughness === "number" ? was.roughness : 0.8,
      metalness: typeof was.metalness === "number" ? was.metalness : 0,
      map: was.map || null,
      normalMap: was.normalMap || null,
      roughnessMap: was.roughnessMap || null,
      metalnessMap: was.metalnessMap || null,
      aoMap: was.aoMap || null,
      aoMapIntensity: was.aoMapIntensity ?? 1,
      emissiveMap: was.emissiveMap || null,
      alphaMap: was.alphaMap || null,
      emissiveIntensity: was.emissiveIntensity ?? 1,
      alphaTest: was.alphaTest ?? 0,
      transparent: !!was.transparent,
      opacity: was.opacity ?? 1,
    });
    if (was.color) now.color.copy(was.color);
    if (was.emissive) now.emissive.copy(was.emissive);
    if (was.normalScale) now.normalScale.copy(was.normalScale);
    if (was.userData) now.userData = { ...was.userData };
    const assign = (key, t) => {
      if (t === undefined) return;
      now[key] = t;
      if (!t) return;
      const old = was[key] || was.map;
      t.flipY = bottom;
      if (old && hasPicture(was)) (t.channel = old.channel), t.repeat.copy(old.repeat), t.offset.copy(old.offset), (t.rotation = old.rotation), t.center.copy(old.center);
      t.needsUpdate = true;
    };
    assign("map", pictures.colour);
    assign("normalMap", pictures.normal);
    if (pictures.orm !== undefined) {
      assign("roughnessMap", pictures.orm);
      assign("metalnessMap", pictures.orm);
      assign("aoMap", pictures.orm);
      if (pictures.orm) now.roughness = 1, now.metalness = 1;
    } else {
      assign("roughnessMap", pictures.roughness);
      assign("metalnessMap", pictures.metallic);
      assign("aoMap", pictures.ao);
      if (pictures.roughness && now.roughness < 0.05) now.roughness = 1;
      if (pictures.metallic && now.metalness < 0.05) now.metalness = 1;
    }
    assign("emissiveMap", pictures.emissive);
    if (pictures.emissive) {
      now.emissive.setRGB(1, 1, 1);
      now.emissiveIntensity = Math.max(now.emissiveIntensity || 0, 1.2);
    }
    assign("alphaMap", pictures.alpha);
    if (pictures.alpha) now.alphaTest = Math.max(now.alphaTest || 0, 0.5);
    if (pictures.toon !== undefined) {
      now.userData = { ...(now.userData || {}), toonRampMap: pictures.toon || null };
    }
    if (pictures.colour) now.color.setRGB(1, 1, 1);
    if (pictures.normal) now.normalScale.set(1, !bottom && was.normalMap && was.normalScale ? Math.sign(was.normalScale.y) || 1 : bottom ? 1 : -1);
    for (const mesh of part.meshes) mesh.material = Array.isArray(mesh.material) ? mesh.material.map((m) => (m === was ? now : m)) : now;
    part.material = now;
  }

  // Assign a single file directly into a specific channel (Base Color, Normal, Roughness, Metallic, Alpha, Emissive, ORM).
  async function assignChannelFile(part, channelId, file) {
    if (!part.uv) return ctx.status(`${part.label} has no texture coordinates (UVs).`, true);
    const ch = MAP_CHANNELS.find((c) => c.id === channelId);
    if (!ch) return;
    if (channelId === "alpha") {
      const lumaAllowed = !!part.resolved?.alphaFromLuma;
      if (!supportsAlphaFormat(file.name) && !lumaAllowed) {
        return ctx.status(
          `${file.name} does not support an Alpha channel (JPEG/BMP are RGB-only). Use a .png with transparency, or enable "Luma mask" for black/white cutouts.`,
          true,
        );
      }
    }
    ctx.status(`Loading ${ch.label} map (${file.name})…`);
    const t = await loadPicture(file, ch.isColour);
    if (!t) return ctx.status(`Couldn't read ${file.name}.`, true);
    if (!ch.isColour) t.colorSpace = THREE.NoColorSpace;

    remember();
    wear(part, { [channelId]: t });

    // Sync material preset overrides cleanly when user assigns Roughness, Metallic, Emissive, or Alpha maps.
    const patch = {};
    if (channelId === "colour") {
      const info = inspectImageAlpha(t, file.name);
      if (info.hasAlpha && part.resolved?.alphaMode === "OPAQUE") {
        patch.alphaMode = "MASK";
      }
    } else if (channelId === "alpha") {
      const info = inspectImageAlpha(t, file.name);
      if (part.resolved?.alphaMode === "OPAQUE") patch.alphaMode = "MASK";
      if (!info.hasAlpha && !part.resolved?.alphaFromLuma) {
        ctx.status(`Loaded ${file.name} on Alpha — note: its alpha channel is fully opaque (255). Enable "Luma mask" if it is a black/white mask.`, false, true);
      }
    } else if (channelId === "roughness" && (part.resolved?.roughness ?? 0.85) < 0.05) {
      patch.roughness = 1.0;
    } else if (channelId === "metallic" && (part.resolved?.metalness ?? 0) < 0.05) {
      patch.metalness = 1.0;
    } else if (channelId === "orm") {
      patch.roughness = 1.0;
      patch.metalness = 1.0;
    } else if (channelId === "emissive" && (part.resolved?.emissive ?? 0) < 0.05) {
      patch.emissive = 1.5;
    }

    if (Object.keys(patch).length) {
      const next = { ...(part.resolved || resolveMaterialPreset(part.material, null, part.meshNames)), ...patch };
      part.resolved = next;
      ctx.setMaterial?.(part.key, next);
      applyPresetToMaterial(part, next);
    }
    ctx.changed(true);
    findParts();
    show();
    if (channelId !== "alpha" || inspectImageAlpha(t, file.name).hasAlpha || part.resolved?.alphaFromLuma) {
      const alphaNote = channelId === "colour" && inspectImageAlpha(t, file.name).hasAlpha ? " (PNG RGBA alpha detected)" : "";
      ctx.status(`Assigned ${file.name} to ${part.label} → ${ch.label}${alphaNote}.`, false, true);
    }
  }

  function clearChannelMap(part, channelId) {
    remember();
    wear(part, { [channelId]: null });
    ctx.changed(true);
    findParts();
    show();
    ctx.status(`Cleared ${channelId} map on ${part.label}.`);
  }

  // FILES for one part: auto-detect roles by filename or content.
  async function read(files) {
    const out = {}, failed = [];
    for (const f of files) {
      const { role } = pictureRole(f.name);
      const pbr = role === "other" ? pbrRole(f.name) : "";
      if (role === "other" && !pbr && files.length > 1) continue;
      if (pbr === "alpha" && !supportsAlphaFormat(f.name)) {
        // Still allow if user explicitly dropped it alone, otherwise skip RGB-only JPG as alpha
        if (files.length > 1) continue;
      }
      const isColour = role !== "normal" && (!pbr || pbr === "emissive");
      const t = await loadPicture(f, isColour);
      if (!t) failed.push(f.name);
      else if (pbr) {
        if (pbr !== "emissive") t.colorSpace = THREE.NoColorSpace;
        out[pbr] = t;
      } else if (role === "normal" || (role !== "colour" && isNormalMap(t))) (t.colorSpace = THREE.NoColorSpace), (out.normal = t);
      else out.colour = t;
    }
    return { out, failed };
  }
  async function put(pairs) {
    const src = ctx.source(), ready = [], failed = [];
    for (const [part, files] of pairs) {
      const r = await read(files);
      failed.push(...r.failed);
      if (r.out.colour || r.out.normal || r.out.roughness || r.out.metallic || r.out.orm || r.out.emissive || r.out.alpha) ready.push([part, r.out]);
    }
    if (ctx.source() !== src) return { done: 0, failed };
    if (ready.length) {
      remember();
      for (const [part, pictures] of ready) {
        wear(part, pictures);
        const autoPatch = {};
        if (pictures.colour && inspectImageAlpha(pictures.colour).hasAlpha && part.resolved?.alphaMode === "OPAQUE") autoPatch.alphaMode = "MASK";
        if (pictures.alpha && part.resolved?.alphaMode === "OPAQUE") autoPatch.alphaMode = "MASK";
        if (pictures.emissive && (part.resolved?.emissive ?? 0) < 0.05) autoPatch.emissive = 1.5;
        if (Object.keys(autoPatch).length) {
          const next = { ...(part.resolved || resolveMaterialPreset(part.material, null, part.meshNames)), ...autoPatch };
          part.resolved = next;
          ctx.setMaterial?.(part.key, next);
          applyPresetToMaterial(part, next);
        }
      }
      ctx.changed(true);
      findParts();
    }
    return { done: ready.length, failed };
  }
  async function work(what) {
    if (busy || !ctx.source()) return;
    if (ctx.busy()) return ctx.status("One moment: the .blend file is still being read.", true);
    busy = true;
    show();
    try {
      await what();
    } catch (e) {
      console.error(e);
      ctx.status(`That didn't work: ${e.message}`, true);
    } finally {
      busy = false;
      show();
    }
  }

  // ---------- what the user does ----------
  panel.add = async (files, part) => {
    const pictures = files.filter((f) => isPicture(f.name));
    if (!pictures.length) return ctx.status(files.length ? `${files[0].name} isn't a picture this can read. Use .png, .jpg, .tga, .bmp, .tif or .webp.` : "", true);
    const fresh = pictures.map((f) => ({ name: f.name, path: f.name, url: URL.createObjectURL(f) }));
    await panel.open(true);
    if (!panel.shown) return fresh.forEach((f) => URL.revokeObjectURL(f.url));
    for (const f of fresh) {
      const old = given.findIndex((g) => g.name === f.name);
      if (old >= 0) given.splice(old, 1);
      given.push(f);
    }
    await work(async () => {
      if (part !== undefined && parts[part]) return give(parts[part], fresh);
      ctx.status(`Reading ${some(fresh.length, "picture")}…`);
      const match = matchPictures(fresh, parts.filter((p) => p.uv).map((p) => ({ id: p.id, names: namesOf(p), bare: p.bare })));
      const { done, failed } = await put([...match.parts].map(([id, m]) => [
        parts[id],
        [m.colour, m.normal, m.roughness, m.metallic, m.orm, m.alpha, m.emissive].filter(Boolean),
      ]));
      const open = parts.filter((p) => p.bare).length, left = match.left.filter((f) => !failed.includes(f.name));
      if (failed.length) ctx.status(`Couldn't read ${failed.slice(0, 3).join(", ")}${failed.length > 3 ? "…" : ""}.`, true);
      else if (!done) ctx.status(`No part is called like ${fresh.length === 1 ? "that picture" : "those pictures"}. Click a part and channel slot, then pick an image.`);
      else ctx.status(`Mapped images onto ${some(done, "part")} by name.${left.length ? ` ${some(left.length, "picture")} unmatched.` : open ? ` ${some(open, "part")} still bare.` : ""}`, false, true);
      if (chosen === null && (left.length || !done)) chosen = (parts.find((p) => p.bare) || parts.find((p) => p.uv))?.id ?? null;
    });
  };
  async function give(part, files) {
    if (!part.uv) return ctx.status(`${part.label} has no texture coordinates, so a picture can't be put on it.`, true);
    // When clicking a single image while a specific channel slot is selected, assign directly to that channel!
    if (files.length === 1 && activeChannel && activeChannel !== "auto") {
      const pr = pictureRole(files[0].name);
      const pbr = pr.role === "other" ? pbrRole(files[0].name) : "";
      // If activeChannel is explicitly non-colour (Roughness/Metallic/Alpha/Emissive/Normal/ORM), always target activeChannel!
      if (activeChannel !== "colour" || (!pbr && pr.role !== "normal")) {
        return assignChannelFile(part, activeChannel, files[0]);
      }
    }
    if (files.length === 1 && pictureRole(files[0].name).role !== "normal") {
      const about = pictureRole(files[0].name).about;
      const mates = about ? [...given, ...around].filter((f) => f !== files[0] && pictureRole(f.name).about === about && (pictureRole(f.name).role === "normal" || pbrRole(f.name))) : [];
      if (mates.length) files = [...files, ...mates];
    }
    ctx.status(`Reading ${files[0].name}…`);
    const { done, failed } = await put([[part, files]]);
    if (done) ctx.status(`${files[0].name} is on ${part.label} now.`, false, true);
    else ctx.status(`Couldn't read ${failed[0] || files[0].name}.`, true);
  }
  function flip(part) {
    const turned = (t) => {
      if (!t) return undefined;
      const c = t.clone();
      c.flipY = !t.flipY;
      c.needsUpdate = true;
      return c;
    };
    remember();
    const was = part.material;
    const now = was.clone();
    for (const prop of ["map", "normalMap", "roughnessMap", "metalnessMap", "emissiveMap", "alphaMap"]) {
      if (was[prop]) now[prop] = turned(was[prop]);
    }
    for (const mesh of part.meshes) mesh.material = Array.isArray(mesh.material) ? mesh.material.map((m) => (m === was ? now : m)) : now;
    ctx.changed(true);
    findParts();
    show();
    ctx.status(`Flipped ${part.label}'s image maps vertically.`);
  }
  panel.undo = () => {
    if (busy || ctx.busy() || !past.length) return;
    const last = past.pop();
    for (const [mesh, material] of last.wore) mesh.material = material;
    ctx.changed(last.fixed);
    findParts();
    show();
    ctx.status("Undone.");
  };

  panel.open = async (quiet) => {
    if (panel.shown || !ctx.source()?.meshes.length) return;
    if (ctx.before() === false) return;
    const src = ctx.source();
    panel.shown = true;
    chosen = null;
    activeChannel = "colour";
    findParts();
    $("texPanel").classList.remove("hidden");
    $("fixTextures").classList.add("on");
    document.body.classList.add("texturing");
    viewer.setSide(WIDTH);
    viewer.frame();
    show();
    around = [];
    if (ctx.host?.listResources && src.path) {
      const files = await ctx.host.listResources(src.path).catch(() => []);
      if (ctx.source() !== src) return;
      around = nearPictures(files.map((f) => ({ ...f, path: f.path || f.name })), src.name);
    }
    show();
    if (quiet || busy) return;
    const bare = parts.filter((p) => p.bare);
    const match = matchPictures(around, bare.map((p) => ({ id: p.id, names: namesOf(p), bare: true })), true);
    if (match.parts.size) {
      await work(async () => {
        const { done } = await put([...match.parts].map(([id, m]) => [
          parts[id],
          [m.colour, m.normal, m.roughness, m.metallic, m.orm, m.alpha, m.emissive].filter(Boolean),
        ]));
        if (done) ctx.status(`Found colour & PBR maps for ${some(done, "part")} in the model's folder. Undo takes them off.`, false, true);
      });
    } else if (!parts.some((p) => p.uv)) ctx.status("This model has no texture coordinates (UV unwrapping required).", true);
    else ctx.status(bare.length ? `${some(bare.length, "part")} ${bare.length === 1 ? "has" : "have"} no picture. Pick a part and click a map slot (.png / .jpg).` : "Click a part to assign Base Color, Normal, Roughness, Metallic, Alpha (PNG) or Emissive maps.");
  };
  panel.close = () => {
    if (!panel.shown || busy) return;
    hide();
    ctx.closed();
  };
  function hide() {
    panel.shown = false;
    $("texPanel").classList.add("hidden");
    $("fixTextures").classList.remove("on");
    document.body.classList.remove("texturing");
    viewer.setFlash(null);
    viewer.setSide(0);
  }
  panel.forget = (same) => {
    if (panel.shown) hide();
    past = [];
    chosen = null;
    if (same) return;
    for (const f of given) URL.revokeObjectURL(f.url);
    given = [];
    around = [];
  };
  panel.refresh = () => {
    past = [];
    if (panel.shown) findParts(), show();
  };

  // ---------- drawing it ----------
  const small = new WeakMap();
  function thumbnail(texture) {
    const image = texture?.image;
    if (!image?.width) return null;
    if (!small.has(image)) {
      const c = document.createElement("canvas"), g = c.getContext("2d"), k = Math.min(1, 72 / Math.max(image.width, image.height));
      c.width = Math.max(1, Math.round(image.width * k));
      c.height = Math.max(1, Math.round(image.height * k));
      try {
        if (image.data) {
          const full = document.createElement("canvas");
          full.width = image.width;
          full.height = image.height;
          full.getContext("2d").putImageData(new ImageData(new Uint8ClampedArray(image.data), image.width, image.height), 0, 0);
          g.drawImage(full, 0, 0, c.width, c.height);
        } else g.drawImage(image, 0, 0, c.width, c.height);
        small.set(image, c.toDataURL());
      } catch {
        return null;
      }
    }
    return small.get(image);
  }
  const make = (tag, className, text) => {
    const el = document.createElement(tag);
    if (className) el.className = className;
    if (text) el.textContent = text;
    return el;
  };
  function swatch(p) {
    const el = make("span", "swatch"), picture = hasPicture(p.material) && thumbnail(p.material.map);
    if (picture) el.style.backgroundImage = `url(${picture})`;
    else if (p.material.color) el.style.backgroundColor = `#${p.material.color.getHexString()}`;
    return el;
  }
  function textureForChannel(mat, ch) {
    if (!mat) return null;
    if (ch.id === "orm") return mat.roughnessMap && mat.roughnessMap === mat.metalnessMap ? mat.roughnessMap : null;
    if (ch.id === "toon") return mat.userData?.toonRampMap || null;
    return mat[ch.prop] || null;
  }
  function applyPresetToMaterial(p, next) {
    const m = p.material;
    if (!m) return;
    if ("roughness" in m) m.roughness = next.roughness;
    if ("metalness" in m) m.metalness = next.metalness;
    if (m.normalMap && m.normalScale && Number.isFinite(next.normalStrength)) {
      m.normalScale.set((Math.sign(m.normalScale.x) || 1) * next.normalStrength, (Math.sign(m.normalScale.y) || 1) * next.normalStrength);
    }
    if ("aoMapIntensity" in m && Number.isFinite(next.aoStrength)) m.aoMapIntensity = next.aoStrength;
    if (m.emissive) {
      if (next.emissive > 0.01) {
        const ec = Array.isArray(next.emissiveColor) ? next.emissiveColor : [1, 1, 1];
        m.emissive.setRGB(ec[0], ec[1], ec[2]);
        m.emissiveIntensity = next.emissive;
      } else {
        m.emissiveIntensity = 0;
      }
    }
    if (next.alphaMode === "MASK") {
      m.alphaTest = next.alphaCutoff ?? 0.5;
      m.transparent = false;
      m.opacity = 1;
    } else if (next.alphaMode === "BLEND") {
      m.alphaTest = 0;
      m.transparent = true;
      m.opacity = Number.isFinite(next.opacity) ? next.opacity : 0.45;
    } else {
      m.alphaTest = 0;
      m.transparent = false;
      m.opacity = 1;
    }
    m.userData = { ...(m.userData || {}), vpMaterial: next };
    m.needsUpdate = true;
    viewer.invalidateLooks?.();
  }

  function updateMaterialOverride(part, patch) {
    const cur = part.resolved || resolveMaterialPreset(part.material, null, part.meshNames);
    const next = { ...cur, ...patch };
    part.resolved = next;
    ctx.setMaterial?.(part.key, next);
    applyPresetToMaterial(part, next);
    ctx.changed(true);
    show();
  }

  function renderMapSlots(p) {
    const box = $("texMapSlots");
    if (!box) return;
    box.replaceChildren(...MAP_CHANNELS.map((ch) => {
      const tex = textureForChannel(p.material, ch);
      const row = make("div", `mapslot${activeChannel === ch.id ? " active" : ""}`);
      row.dataset.channel = ch.id;
      row.onclick = () => {
        activeChannel = ch.id;
        show();
      };
      const sw = make("span", "mswatch");
      const thumb = tex && thumbnail(tex);
      if (thumb) sw.style.backgroundImage = `url(${thumb})`;
      else sw.textContent = ch.id === "alpha" ? "α" : "—";
      const info = make("span", "minfo");
      const alphaInfo = tex && (ch.id === "colour" || ch.id === "alpha") ? inspectImageAlpha(tex) : null;
      const fmtBadge = tex
        ? (alphaInfo?.hasAlpha ? "PNG·RGBA" : supportsAlphaFormat(tex.name) ? (tex.name?.split(".").pop()?.toUpperCase() || "IMG") : "RGB")
        : (ch.id === "alpha" ? "PNG w/ Alpha" : "None");
      info.append(make("b", "", ch.label), make("small", "", tex ? `${tex.name || "Embedded"} (${fmtBadge})` : fmtBadge));
      const pickBtn = make("button", "", "Load");
      pickBtn.type = "button";
      pickBtn.disabled = busy || !p.uv;
      pickBtn.title = `Choose a .png / .jpg image for ${ch.label}`;
      pickBtn.onclick = (e) => {
        e.stopPropagation();
        activeChannel = ch.id;
        const inp = $("texSlotInput");
        if (!inp) return;
        inp.accept = ch.accept;
        inp.dataset.channel = ch.id;
        inp.click();
      };
      row.append(sw, info, pickBtn);
      if (tex) {
        const clrBtn = make("button", "", "×");
        clrBtn.type = "button";
        clrBtn.disabled = busy;
        clrBtn.title = `Remove ${ch.label} image`;
        clrBtn.onclick = (e) => {
          e.stopPropagation();
          clearChannelMap(p, ch.id);
        };
        row.append(clrBtn);
      }
      // Allow dragging a file directly onto a specific map slot!
      row.addEventListener("dragover", (e) => {
        e.preventDefault();
        row.classList.add("over");
      });
      row.addEventListener("dragleave", () => row.classList.remove("over"));
      row.addEventListener("drop", (e) => {
        e.preventDefault();
        e.stopPropagation();
        row.classList.remove("over");
        const f = [...(e.dataTransfer?.files || [])].find((x) => isPicture(x.name));
        if (!f) return;
        const item = { name: f.name, path: f.name, url: URL.createObjectURL(f) };
        given.push(item);
        work(() => assignChannelFile(p, ch.id, item));
      });
      return row;
    }));
  }

  function show() {
    if (!panel.shown) return;
    viewer.setFlash(null);
    const bare = parts.filter((p) => p.bare).length;
    const able = parts.filter((p) => p.uv).length;
    $("texCount").textContent = busy ? "Working…" : able ? `${able - bare} of ${able} done` : "";
    $("texUndo").disabled = busy || !past.length;
    for (const id of ["texChoose", "texBlend", "texDone", "texClose", "texAutoMat", "texAnimeMat", "texClassicMat"]) {
      const el = $(id);
      if (el) el.disabled = busy;
    }
    const at = $("texParts").scrollTop;
    $("texParts").replaceChildren(...parts.map((p) => {
      const row = make("button", `part${p.id === chosen ? " sel" : ""}${p.bare ? " bare" : ""}`);
      row.dataset.part = p.id;
      const text = make("span", "text");
      const presetLabel = MATERIAL_PRESETS[p.resolved?.preset]?.label?.split(" / ")[0] || "Cloth";
      const tags = [];
      if (p.resolved?.celEnabled) tags.push("Cel");
      if ((p.resolved?.subsurface || 0) > 0.05) tags.push("SSS");
      if ((p.resolved?.emissive || 0) > 0.05 || p.material.emissiveMap) tags.push("Glow");
      if (p.resolved?.alphaMode && p.resolved.alphaMode !== "OPAQUE") tags.push(p.resolved.alphaMode === "MASK" ? "Alpha" : "Blend");
      if (p.material.roughnessMap || p.material.metalnessMap) tags.push("Maps");
      const picDesc = !p.uv ? "No UV" : p.bare ? "No picture" : hasPicture(p.material) ? p.material.map.name || "Has picture" : "Clear";
      const badge = tags.length ? ` [${tags.join("+")}]` : "";
      text.append(make("b", "", p.label), make("small", "", `${presetLabel}${badge} · ${picDesc}`));
      row.title = `${p.label} (${presetLabel}${badge})`;
      row.append(swatch(p), text);
      row.onclick = () => {
        chosen = chosen === p.id ? null : p.id;
        show();
      };
      row.onpointerenter = () => viewer.setFlash(p.material.name);
      row.onpointerleave = () => viewer.setFlash(null);
      return row;
    }));
    $("texParts").scrollTop = at;
    $("texPick").classList.toggle("hidden", chosen === null);
    if (chosen !== scrolled) $("texParts").querySelector(".sel")?.scrollIntoView({ block: "nearest" });
    scrolled = chosen;

    const p = chosen === null ? null : parts[chosen];
    if (!p) return;
    $("texPickName").textContent = p.label;
    $("texFlip").disabled = busy || (!hasPicture(p.material) && !p.material.normalMap && !p.material.roughnessMap);
    renderMapSlots(p);

    const presetSel = $("texPreset");
    if (presetSel) {
      if (!presetSel.options.length) {
        for (const pr of PRESET_LIST) {
          const opt = document.createElement("option");
          opt.value = pr.id;
          opt.textContent = pr.label;
          presetSel.append(opt);
        }
      }
      presetSel.value = p.resolved?.preset || "cloth";
      presetSel.disabled = busy;
    }
    const shadeSel = $("texShadingModel");
    if (shadeSel) shadeSel.value = p.resolved?.shadingModel || (p.resolved?.celEnabled ? "cel" : "pbr"), shadeSel.disabled = busy;
    const alphaSel = $("texAlphaMode");
    if (alphaSel) alphaSel.value = p.resolved?.alphaMode || "OPAQUE", alphaSel.disabled = busy;
    const celChk = $("texCel");
    if (celChk) celChk.checked = !!p.resolved?.celEnabled, celChk.disabled = busy;
    const invRough = $("texInvRough");
    if (invRough) invRough.checked = !!p.resolved?.invertRoughness, invRough.disabled = busy;
    const alphaLuma = $("texAlphaLuma");
    if (alphaLuma) alphaLuma.checked = !!p.resolved?.alphaFromLuma, alphaLuma.disabled = busy;
    const invAlpha = $("texInvAlpha");
    if (invAlpha) invAlpha.checked = !!p.resolved?.invertAlpha, invAlpha.disabled = busy;

    const setSlider = (id, valId, v, fmt = (x) => Number(x).toFixed(2)) => {
      const s = $(id), lbl = $(valId);
      if (s) s.value = String(v), s.disabled = busy;
      if (lbl) lbl.textContent = fmt(v);
    };
    setSlider("texRough", "texRoughVal", p.resolved?.roughness ?? 0.85);
    setSlider("texMetal", "texMetalVal", p.resolved?.metalness ?? 0.0);
    setSlider("texSpec", "texSpecVal", p.resolved?.specular ?? 0.20);
    setSlider("texNormStr", "texNormStrVal", p.resolved?.normalStrength ?? 1.0);
    setSlider("texAoStr", "texAoStrVal", p.resolved?.aoStrength ?? 1.0);
    setSlider("texClearcoat", "texClearcoatVal", p.resolved?.clearcoat ?? 0.0);
    setSlider("texOpacity", "texOpacityVal", p.resolved?.opacity ?? 1.0);
    setSlider("texSss", "texSssVal", p.resolved?.subsurface ?? 0.0);
    setSlider("texEmis", "texEmisVal", p.resolved?.emissive ?? 0.0);
    setSlider("texCelBands", "texCelBandsVal", p.resolved?.celBands ?? 3, (x) => Number(x).toFixed(1));
    setSlider("texCelSmooth", "texCelSmoothVal", p.resolved?.celSmoothness ?? 0.08);
    setSlider("texCelRim", "texCelRimVal", p.resolved?.celRim ?? 0.45);
    setSlider("texCelOutline", "texCelOutlineVal", p.resolved?.celOutline ?? 0.45);
    const setColor = (id, rgb) => {
      const el = $(id);
      if (el) el.value = rgb01ToHex(rgb), el.disabled = busy;
    };
    setColor("texEmisCol", p.resolved?.emissiveColor);
    setColor("texSssCol", p.resolved?.sssTint);
    setColor("texCelShadowCol", p.resolved?.celShadowTint);
    setColor("texCelRimCol", p.resolved?.celRimColor);
    setColor("texCelOutlineCol", p.resolved?.celOutlineColor);

    const order = { colour: 0, "": 0, normal: 1, other: 2 }, seen = new Set();
    const tray = [...given].reverse().concat(around).filter((f) => !seen.has(f.name) && seen.add(f.name))
      .map((f) => ({ f, rank: order[pictureRole(f.name).role] })).sort((a, b) => a.rank - b.rank).slice(0, MOST);
    $("texTray").replaceChildren(...tray.map(({ f }) => {
      const b = make("button", "pic");
      b.title = `${f.name} (click to assign to ${MAP_CHANNELS.find((c) => c.id === activeChannel)?.label || "part"})`;
      b.disabled = busy || !p.uv;
      if (/\.(tga|tiff?)$/i.test(f.name)) b.append(make("span", "swatch", f.name.split(".").pop().toUpperCase()));
      else {
        const img = make("img", "swatch");
        img.loading = "lazy";
        img.alt = "";
        img.src = f.url;
        b.append(img);
      }
      b.append(make("small", "", f.name));
      b.onclick = () => work(() => give(p, [f]));
      return b;
    }));
    $("texNone").classList.toggle("hidden", tray.length > 0);
  }

  $("texChoose").onclick = () => $("texInput").click();
  $("texInput").onchange = () => {
    const files = [...$("texInput").files];
    $("texInput").value = "";
    if (files.length) panel.add(files, chosen !== null && files.length === 1 ? chosen : undefined);
  };
  $("texSlotInput")?.addEventListener("change", () => {
    const inp = $("texSlotInput");
    const file = inp.files?.[0];
    const ch = inp.dataset.channel || activeChannel;
    inp.value = "";
    if (!file || chosen === null || !parts[chosen]) return;
    const item = { name: file.name, path: file.name, url: URL.createObjectURL(file) };
    given.push(item);
    work(() => assignChannelFile(parts[chosen], ch, item));
  });
  $("texFlip").onclick = () => chosen !== null && !busy && flip(parts[chosen]);
  $("texUndo").onclick = () => panel.undo();
  $("texClose").onclick = $("texDone").onclick = () => panel.close();
  $("texPreset")?.addEventListener("change", (e) => {
    if (chosen === null || busy) return;
    const base = MATERIAL_PRESETS[e.target.value] || MATERIAL_PRESETS.cloth;
    updateMaterialOverride(parts[chosen], { ...base, preset: base.id });
  });
  $("texShadingModel")?.addEventListener("change", (e) => {
    if (chosen === null || busy) return;
    const shadingModel = e.target.value;
    updateMaterialOverride(parts[chosen], { shadingModel, celEnabled: shadingModel !== "pbr" });
  });
  $("texAlphaMode")?.addEventListener("change", (e) => {
    if (chosen === null || busy) return;
    const alphaMode = e.target.value;
    const patch = { alphaMode };
    if (alphaMode === "BLEND" && (parts[chosen].resolved?.opacity ?? 1) >= 0.99) patch.opacity = 0.55;
    updateMaterialOverride(parts[chosen], patch);
  });
  $("texCel")?.addEventListener("change", (e) => {
    if (chosen === null || busy) return;
    const on = !!e.target.checked;
    const curModel = parts[chosen].resolved?.shadingModel || "pbr";
    updateMaterialOverride(parts[chosen], { celEnabled: on, shadingModel: on ? (curModel === "hybrid" ? "hybrid" : "cel") : "pbr" });
  });
  $("texInvRough")?.addEventListener("change", (e) => {
    if (chosen === null || busy) return;
    updateMaterialOverride(parts[chosen], { invertRoughness: !!e.target.checked });
  });
  $("texAlphaLuma")?.addEventListener("change", (e) => {
    if (chosen === null || busy) return;
    updateMaterialOverride(parts[chosen], { alphaFromLuma: !!e.target.checked });
  });
  $("texInvAlpha")?.addEventListener("change", (e) => {
    if (chosen === null || busy) return;
    updateMaterialOverride(parts[chosen], { invertAlpha: !!e.target.checked });
  });
  for (const [id, key] of [
    ["texRough", "roughness"],
    ["texMetal", "metalness"],
    ["texSpec", "specular"],
    ["texNormStr", "normalStrength"],
    ["texAoStr", "aoStrength"],
    ["texClearcoat", "clearcoat"],
    ["texOpacity", "opacity"],
    ["texSss", "subsurface"],
    ["texEmis", "emissive"],
    ["texCelBands", "celBands"],
    ["texCelSmooth", "celSmoothness"],
    ["texCelRim", "celRim"],
    ["texCelOutline", "celOutline"],
  ]) {
    $(id)?.addEventListener("input", (e) => {
      if (chosen === null || busy) return;
      updateMaterialOverride(parts[chosen], { [key]: parseFloat(e.target.value) });
    });
  }
  for (const [id, key] of [
    ["texEmisCol", "emissiveColor"],
    ["texSssCol", "sssTint"],
    ["texCelShadowCol", "celShadowTint"],
    ["texCelRimCol", "celRimColor"],
    ["texCelOutlineCol", "celOutlineColor"],
  ]) {
    $(id)?.addEventListener("input", (e) => {
      if (chosen === null || busy) return;
      const rgb = hexToRgb01(e.target.value);
      if (rgb) updateMaterialOverride(parts[chosen], { [key]: rgb });
    });
  }
  $("texExportJson")?.addEventListener("click", () => {
    if (busy || !ctx.source()) return;
    const json = exportMaterialsJson(ctx.source(), ctx.materials?.() || new Map());
    const blob = new Blob([json], { type: "application/json" });
    const a = document.createElement("a");
    const stem = (ctx.source()?.name || "character").replace(/[^A-Za-z0-9_-]+/g, "_").toLowerCase();
    a.href = URL.createObjectURL(blob);
    a.download = `${stem}_materials.json`;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 5000);
    ctx.status(`Saved ${stem}_materials.json (${parts.length} materials).`, false, true);
  });
  $("texImportJson")?.addEventListener("click", () => $("texJsonInput")?.click());
  $("texJsonInput")?.addEventListener("change", async () => {
    const inp = $("texJsonInput");
    const file = inp?.files?.[0];
    if (inp) inp.value = "";
    if (!file || busy) return;
    try {
      const map = importMaterialsJson(await file.text());
      for (const [k, v] of map.entries()) ctx.setMaterial?.(k, v);
      findParts();
      for (const p of parts) applyPresetToMaterial(p, p.resolved);
      ctx.changed(true);
      show();
      ctx.status(`Loaded ${file.name} (${map.size} PBR & Cel material profiles).`, false, true);
    } catch (e) {
      ctx.status(`Could not load material JSON: ${e.message}`, true);
    }
  });
  $("texAutoMat")?.addEventListener("click", () => {
    if (busy || !ctx.source()) return;
    ctx.resetMaterials?.("auto");
    findParts();
    for (const p of parts) applyPresetToMaterial(p, p.resolved);
    ctx.changed(true);
    show();
    ctx.status("Auto-detected PBR, Skin SSS, Alpha & Cel presets for all parts.", false, true);
  });
  $("texAnimeMat")?.addEventListener("click", () => {
    if (busy || !ctx.source()) return;
    ctx.resetMaterials?.("anime");
    findParts();
    for (const p of parts) applyPresetToMaterial(p, p.resolved);
    ctx.changed(true);
    show();
    ctx.status("Applied Anime Cel Shading + Skin SSS + Hair Alpha presets to all parts.", false, true);
  });
  $("texClassicMat")?.addEventListener("click", () => {
    if (busy || !ctx.source()) return;
    ctx.resetMaterials?.("cloth");
    findParts();
    for (const p of parts) applyPresetToMaterial(p, p.resolved);
    ctx.changed(true);
    show();
    ctx.status("Reset all parts to classic matte cloth.", false, true);
  });

  // Files held over a part are for that part.
  let over = null;
  const hold = (row) => {
    if (row === over) return;
    over?.classList.remove("over");
    over = row;
    over?.classList.add("over");
  };
  window.addEventListener("dragover", (e) => panel.shown && hold(e.target.closest?.("#texParts .part") || null));
  for (const ev of ["drop", "dragleave"]) window.addEventListener(ev, (e) => (ev === "drop" || !e.relatedTarget) && hold(null));
  panel.partAt = (target) => {
    const row = panel.shown && target?.closest?.("#texParts .part");
    return row ? Number(row.dataset.part) : undefined;
  };

  let down = null;
  const view = viewer.container;
  view.addEventListener("pointerdown", (e) => (down = panel.shown && e.button === 0 ? [e.clientX, e.clientY] : null));
  view.addEventListener("pointerup", (e) => {
    if (!down || Math.hypot(e.clientX - down[0], e.clientY - down[1]) > 4 || !panel.shown) return;
    const box = view.getBoundingClientRect(), ray = new THREE.Raycaster();
    ray.setFromCamera(new THREE.Vector2(((e.clientX - box.left) / box.width) * 2 - 1, 1 - ((e.clientY - box.top) / box.height) * 2), viewer.camera);
    const holder = viewer.fittedHolder.visible && viewer.fittedHolder.children.length ? viewer.fittedHolder : viewer.originalHolder;
    const hit = ray.intersectObject(holder, true).find((h) => h.object.isMesh && h.object.visible);
    if (!hit) return;
    const m = Array.isArray(hit.object.material) ? hit.object.material[hit.face?.materialIndex ?? 0] : hit.object.material;
    const p = parts.find((x) => x.material === m) || parts.find((x) => x.material.name === m?.name);
    if (!p) return;
    chosen = p.id;
    show();
  });
  return panel;
}
