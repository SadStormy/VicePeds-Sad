// VicePeds Importer: drop a rigged character, map its bones, fit it to GTA VI's skeleton, test, export.
import * as THREE from "three";
import { Viewer } from "./viewer.js";
import { loadFiles, describeSource, describeLooks, checkSource, FORMATS, MODEL_EXT } from "./source.js";
import { fixJob, applyFix, dropGlass, glassMeshes, stillBlank } from "./textures.js";
import { SLOTS, SLOT, autoMap } from "./bonemap.js";
import { canAdd, isMissing, otherSide } from "./placing.js";
import { fit, FitError, bakeMesh } from "./fit.js";
import { TARGETS } from "./skeleton.js";
import { TestMotion } from "./motion.js";
import { animationPanel } from "./gameanims.js";
import { rigPanel } from "./rigpanel.js";
import { texturePanel } from "./texturepanel.js";
import { isPicture } from "./materials.js";
import { MATERIAL_PRESETS, resolveMaterialPreset } from "./materialpresets.js";
import {
  autoPhysics,
  autoDetectViceClothGroups,
  allocateGamePhysicsSlots,
  makeViceClothGroup,
  makeBodyCollider,
  autoBodyColliders,
  autoBoneConstraints,
  PhysicsPreview,
} from "./physics.js";
import { physicsPanel } from "./physicspanel.js";
import { autoFaceMap, FacialPreview } from "./facemap.js";
import { facePanel } from "./facepanel.js";
import { defaultFirstPersonConfig } from "./firstperson.js";
import { fpPanel } from "./fppanel.js";
import { EXPORTERS } from "./exporters/index.js";
import { settingsWindow, keepButton, remembered } from "./settings.js";

const host = window.csHost || null;
const $ = (id) => document.getElementById(id);

const defaultIkConfig = () => ({ handGripOffsetMm: [0, 0, 0], handScale: 1.0, footSoleOffsetCm: 0.0 });
const preferredPhysicsMode = () => {
  try {
    return localStorage.getItem("cs-phys-mode") === "advanced" ? "advanced" : "simple";
  } catch {
    return "simple";
  }
};

const state = {
  src: null,
  map: new Map(),
  placed: new Map(), // joints put in place by hand: slot -> share of the height (placing.js), or null for a guess
  physicsMode: preferredPhysicsMode(), // "simple" | "advanced"
  physicsComponents: [], // v3 ViceCloth / VicePhysics groups (Bone Cloth, Mesh Cloth, Spring Bone)
  physicsPaintMaps: new Map(), // meshName -> Uint8Array (0=Ignore, 1=Move, 2=Fixed)
  physics: [], // auto-allocated flattened bone entries from active groups
  physicsColliders: [], // VicePhysics tapered body colliders (sphere/capsule/box/planar)
  physicsConstraints: [], // XPBD cloth & bone-to-bone distance links
  physicsPreview: null,
  materials: new Map(), // material key -> PBR / Cel override
  faceMap: null, // blendshape & facial bone map
  facialPreview: new FacialPreview(),
  firstPerson: defaultFirstPersonConfig(null),
  ik: defaultIkConfig(),
  past: [], // the mapping and placed joints before each change, for Undo
  placing: false,
  target: TARGETS.male,
  fitted: null,
  motion: null,
  mixer: null,
  action: null, // the game animation playing
  clips: [],
  selected: null,
};
window.__cs = state; // for debugging from the dev tools
state.lib = { THREE, fit, autoMap, autoPhysics, autoDetectViceClothGroups, allocateGamePhysicsSlots, autoBodyColliders, autoBoneConstraints, autoFaceMap, defaultFirstPersonConfig, TARGETS, bakeMesh, loadFiles, describeSource, EXPORTERS, open: (...a) => openFiles(...a) };

const viewer = new Viewer($("canvas"));
viewer.setFloor(state.target.feetY);
state.viewer = viewer;
viewer.setGameSkeleton(state.target);

// ---------- status ----------
function status(text, isError, isOk) {
  $("status").textContent = text;
  $("status").classList.toggle("err", !!isError);
  $("status").classList.toggle("ok", !!isOk && !isError);
}

// ---------- steps: Load, Map bones, Check fit, Install ----------
const missingRequired = () => SLOTS.filter((s) => isMissing(s, state.map, state.placed));
function updateSteps() {
  const done = {
    load: !!state.src,
    map: !!state.src && state.src.bones.length > 0 && missingRequired().length === 0,
    fit: !!state.fitted,
    game: !!state.installed,
  };
  let nowSet = false;
  for (const el of $("steps").querySelectorAll("span")) {
    const d = done[el.dataset.step];
    el.classList.toggle("done", d);
    el.classList.toggle("now", !d && !nowSet);
    if (!d) nowSet = true;
  }
}

// The mapping panel's summary: how many of the needed bones are mapped, and which are missing.
function renderSummary() {
  const el = $("mapSummary");
  if (!state.src || !state.src.bones.length) return el.classList.add("hidden");
  const required = SLOTS.filter((s) => s.required);
  const missing = missingRequired();
  const all = SLOTS.filter((s) => state.map.has(s.id) || state.placed.has(s.id)).length;
  const pct = Math.round((100 * (required.length - missing.length)) / required.length);
  el.classList.remove("hidden");
  el.classList.toggle("bad", missing.length > 0);
  el.innerHTML = `<b>${required.length - missing.length} / ${required.length}</b> needed bones mapped · ${all} / ${SLOTS.length} in all
    <div class="bar"><i style="width:${pct}%"></i></div>` +
    (missing.length ? `<div class="miss">Missing: ${missing.map((s) => (/^(Left|Right) /.test(s.group) ? s.group.split(" ")[0] + " " : "") + s.label.toLowerCase()).join(", ")}</div>` : `<div style="color:var(--aqua)">Every needed bone is mapped</div>`);
}
function list(el, items) {
  el.replaceChildren(
    ...items.map((it) => {
      const li = document.createElement("li");
      li.className = it.level;
      li.textContent = it.text;
      return li;
    }),
  );
}

// ---------- header controls ----------
for (const t of Object.values(TARGETS)) $("target").add(new Option(t.label, t.kind));
$("target").onchange = () => {
  state.target = TARGETS[$("target").value];
  viewer.setFloor(state.target.feetY);
  viewer.setGameSkeleton(state.target);
  if (state.src) {
    list($("checks"), checkSource(state.src, state.target));
    if (state.src.bones.length && state.physicsComponents.length && state.physicsColliders.length) {
      state.physicsColliders = autoBodyColliders(state.target);
    }
    physicsUI.refresh();
  }
  refit();
};
$("heightMode").onchange = () => {
  const custom = $("heightMode").value === "custom";
  $("heightValue").classList.toggle("hidden", !custom);
  $("heightUnit").classList.toggle("hidden", !custom);
  refit();
};
$("heightValue").oninput = () => refit();

// ---------- view toolbar ----------
// In a narrow window it takes two rows, and the panels under it move down.
const toolbar = document.querySelector(".toolbar");
new ResizeObserver(() => $("view").style.setProperty("--under", `${toolbar.offsetHeight + 20}px`)).observe(toolbar);
for (const b of $("viewMode").querySelectorAll("button"))
  b.onclick = () => {
    $("viewMode").querySelectorAll("button").forEach((x) => x.classList.toggle("on", x === b));
    viewer.setMode(b.dataset.mode);
    updateLabels();
  };
function updateLabels() {
  const both = viewer.mode === "both" && state.src && state.fitted;
  $("labels").classList.toggle("hidden", !both);
}
$("showBones").onclick = () => {
  viewer.showBones = !viewer.showBones;
  $("showBones").classList.toggle("on", viewer.showBones);
  viewer.layout();
};
$("showGame").onclick = () => {
  viewer.showGame = !viewer.showGame;
  $("showGame").classList.toggle("on", viewer.showGame);
  viewer.layout();
};
$("motion").onclick = () => setMotion(!state.motion);
function setMotion(on) {
  if (on) setPlacing(false);
  stopClip();
  if (state.motion) state.motion.rest();
  state.motion = on && state.fitted ? new TestMotion(state.fitted) : null;
  $("motion").classList.toggle("on", !!state.motion);
  $("motion").textContent = state.motion ? "■ Stop motion" : "▶ Test motion";
}
viewer.onTick((dt) => {
  if (state.motion) state.motion.update(dt);
  if (state.mixer) state.mixer.update(dt);
  if (state.physicsPreview && !physicsUI.painting) state.physicsPreview.update(dt, !!(state.motion || state.mixer));
  state.facialPreview.step(dt);
  anims.tick();
});

// ---------- game animations: from the game's files (gameanims.js), or a file that has them ----------
const anims = animationPanel({
  host, status,
  fitted: () => state.fitted,
  target: () => state.target,
  action: () => state.action,
  play: playClip,
  stop: stopClip,
});
$("loadAnim").onclick = () => showAnims(!anims.shown);
let modeBefore = "both";
function showAnims(on) {
  if (on === anims.shown) return;
  if (on) setPlacing(false), textures.close(), physicsUI.close(), faceUI.close(), fpUI.close();
  if (on && textures.shown) return;
  // The panel stands where the original model does: only the fitted one is shown while it's open.
  if (on) modeBefore = viewer.mode;
  if (on ? modeBefore !== "fitted" : viewer.mode === "fitted") $("viewMode").querySelector(`[data-mode="${on ? "fitted" : modeBefore}"]`).click();
  anims.show(on);
  $("loadAnim").classList.toggle("on", on);
}
$("animClose").onclick = () => showAnims(false);
if (!host) $("loadAnim").title = "Reading the game's files needs the desktop app";
$("animFile").onclick = () => $("animInput").click();
$("animInput").onchange = async () => {
  const file = $("animInput").files[0];
  $("animInput").value = "";
  if (!file || !state.fitted) return;
  try {
    status(`Reading ${file.name}…`);
    const loaded = await loadFiles([file], host);
    const names = new Set(state.fitted.bones.keys());
    const clips = [];
    for (const clip of loaded.animations) {
      const tracks = clip.tracks.filter((t) => {
        const node = t.name.slice(0, t.name.lastIndexOf("."));
        const prop = t.name.slice(t.name.lastIndexOf(".") + 1);
        if (!names.has(node)) return false;
        // Turns only: game animations carry the game character's bone lengths, which would undo the fit.
        return prop === "quaternion" || (prop === "position" && node === "SKEL_ROOT");
      });
      if (tracks.length) clips.push(new THREE.AnimationClip(clip.name, clip.duration, tracks));
    }
    if (!clips.length) {
      status(
        loaded.animations.length
          ? `${file.name} has animations, but not on GTA VI bone names. Export animations from the game with SixNG.`
          : `${file.name} has no animations.`,
        true,
      );
      return;
    }
    state.clips = clips;
    $("clips").replaceChildren(...clips.map((c, i) => new Option(`${c.name || "animation"} (${c.duration.toFixed(1)} s)`, i)));
    $("clips").classList.remove("hidden");
    anims.forget();
    playClip(clips[0]);
    status(`${clips.length} animation${clips.length === 1 ? "" : "s"} loaded from ${file.name}.`);
  } catch (e) {
    status(e.message, true);
  }
};
$("clips").onchange = () => {
  anims.forget();
  playClip(state.clips[Number($("clips").value)]);
};
function playClip(clip) {
  setMotion(false);
  stopClip();
  if (!state.fitted || !clip) return;
  state.mixer = new THREE.AnimationMixer(state.fitted.root);
  state.action = state.mixer.clipAction(clip).setEffectiveTimeScale(Number($("animSpeed").value)).play();
}
function stopClip() {
  if (!state.mixer) return;
  state.mixer.stopAllAction();
  state.mixer = state.action = null;
  restPose();
  anims.stopped();
}
function restPose() {
  if (!state.fitted) return;
  for (const [n, q] of state.fitted.restLocal) state.fitted.bones.get(n).quaternion.copy(q);
  for (const [n, p] of state.fitted.restPos) state.fitted.bones.get(n).position.copy(p);
  state.fitted.root.updateMatrixWorld(true);
}

// ---------- loading ----------
$("drop").onclick = () => $("fileInput").click();
$("fileInput").onchange = () => {
  const files = [...$("fileInput").files];
  $("fileInput").value = "";
  if (files.length) openFiles(files);
};
let dragDepth = 0;
window.addEventListener("dragenter", (e) => {
  e.preventDefault();
  dragDepth++;
  document.body.classList.add("dragging");
});
window.addEventListener("dragleave", () => {
  if (--dragDepth <= 0) {
    dragDepth = 0;
    document.body.classList.remove("dragging");
  }
});
window.addEventListener("dragover", (e) => e.preventDefault());
window.addEventListener("drop", async (e) => {
  e.preventDefault();
  if (gameState.busy) return document.body.classList.remove("dragging");
  dragDepth = 0;
  document.body.classList.remove("dragging");
  const part = textures.partAt(e.target);
  const files = await droppedFiles(e.dataTransfer);
  if (files.length) openFiles(files, host, part);
});

// Files from a drop, including the contents of dropped folders.
async function droppedFiles(dt) {
  const entries = [...dt.items].map((i) => i.webkitGetAsEntry && i.webkitGetAsEntry()).filter(Boolean);
  if (!entries.length) return [...dt.files];
  const out = [];
  const walk = async (entry, depth) => {
    if (entry.isFile) out.push(await new Promise((res, rej) => entry.file(res, rej)));
    else if (entry.isDirectory && depth < 4) {
      const reader = entry.createReader();
      let batch;
      do {
        batch = await new Promise((res, rej) => reader.readEntries(res, rej));
        for (const e of batch) await walk(e, depth + 1);
      } while (batch.length);
    }
  };
  for (const e of entries) await walk(e, 0);
  // A dropped file keeps its path for finding textures next to it; a file from a folder doesn't need to.
  const direct = [...dt.files];
  return out.map((f) => direct.find((d) => d.name === f.name && d.size === f.size) || f);
}

// PART: the part in the textures panel they were dropped on.
async function openFiles(files, via = host, part) {
  const model = files.find((f) => MODEL_EXT.test(f.name));
  const blendFile = files.find((f) => /\.blend$/i.test(f.name));
  const blend = (blendFile && host?.pathForFile?.(blendFile)) || "";
  // The .blend file of the model that's open brings its colours back; any other is a model to open.
  if (!model && blendFile && state.src && state.src.format !== "BLEND") {
    const [a, b] = [state.src.name, blendFile.name.replace(/\.blend$/i, "")].map((n) => n.toLowerCase().replace(/[^\p{L}\p{N}]/gu, ""));
    if (a && b && (a.includes(b) || b.includes(a)) && (await fixTextures(blend)) !== "nothing") return;
  }
  // Pictures alone are for the model that's open.
  if (!model && !blendFile && files.some((f) => isPicture(f.name))) {
    if (state.src) return textures.add(files, part);
    return status("Open the model first, then drop its pictures.", true);
  }
  if (!model && !blendFile) {
    const mtl = files.some((f) => /\.mtl$/i.test(f.name));
    status(mtl ? "That's only the materials. Drop the .obj file: it finds its .mtl in the same folder by itself." : `Drop an ${FORMATS} (with its textures, if they're in another folder).`, true);
    return;
  }
  status(model ? `Loading ${model.name}…` : `Opening ${blendFile.name} with Blender…`);
  try {
    const loaded = await loadFiles(files, via);
    const src = describeSource(loaded);
    if (!src.meshes.length) throw new Error(`There's no 3D model in ${loaded.fileName}. It may be damaged or empty.`);
    src.blend = blend;
    setSource(src);
  } catch (e) {
    console.error(e);
    status(e.message || String(e), true);
  }
}

// ---------- colours lost on the way out of Blender ----------
let fixing = false;
function showFix() {
  const src = state.src;
  const lost = !!src && !src.fixed && (src.stats.plain.part > 0.02 || !src.stats.textures.length || src.partly || glassMeshes(src).length > 0);
  $("rigModel").disabled = !src || !src.meshes.length;
  $("rigModel").textContent = src && src.bones.length ? "Make a new rig" : "Rig model";
  $("rigModel").classList.toggle("wanted", !!src && !src.bones.length && src.meshes.length > 0);
  $("fixTextures").disabled = !src || !src.meshes.length || fixing;
  $("fixTextures").classList.toggle("wanted", lost && !fixing);
  $("fixTextures").textContent = fixing ? "Fixing textures…" : src?.fixed ? "Textures & Materials ✓" : "Textures & Materials";
  $("physBtn").disabled = !src || !src.meshes.length;
  const grpCount = state.physicsComponents.filter((c) => c.enabled !== false).length;
  $("physBtn").textContent = grpCount ? `Physics & Cloth (${grpCount})` : "Physics & Cloth";
  const faceCount = (state.faceMap?.arkit?.size || state.faceMap?.morphs?.size || 0) + (state.faceMap?.bones?.size || 0);
  $("faceBtn").disabled = !src || !src.meshes.length;
  $("faceBtn").textContent = faceCount ? `Face & Blendshapes (${faceCount})` : "Face & Blendshapes";
  if ($("fpBtn")) {
    $("fpBtn").disabled = !src || !src.meshes.length;
    $("fpBtn").textContent = state.fitted?.firstPerson?.enabled ? "First Person & IK ✓" : "First Person & IK";
  }
}

// Resolves to "nothing" when the .blend file had nothing to bring back.
async function fixTextures(blend) {
  const src = state.src;
  if (!src || fixing) return;
  const rigging = rigger.shown;
  if (rigging) rigger.close(); // the dots are kept
  if (rigger.shown) return;
  if (!host?.fixTextures) return status("Fix textures works in the desktop app: it needs Blender.", true);
  fixing = true;
  showFix();
  status("Looking for the model's .blend file…");
  let said = null;
  try {
    const result = await host.fixTextures({ model: src.path, blend: blend || src.blend || "", ...fixJob(src) });
    if (state.src !== src) return; // another model was opened meanwhile
    if (result.canceled) return status("No .blend file chosen. Nothing was changed.");
    if (result.error) return (said = result.error);
    const skipped = Object.entries(result.skipped || {});
    const changed = await applyFix(src, result);
    const glass = dropGlass(src, state.materials);
    textures.refresh();
    src.fixed = changed + glass.length > 0;
    Object.assign(src.stats, describeLooks(src.meshes), { meshes: src.meshes.length });
    src.notes = [
      ...(changed ? [{ level: "ok", text: `Colours of ${changed} material${changed === 1 ? "" : "s"} brought back from ${result.blend}` }] : []),
      ...(glass.length ? [{ level: "info", text: `Left out ${glass.length} clear layer${glass.length === 1 ? "" : "s"} the game would draw solid: ${glass.slice(0, 3).join(", ")}` }] : []),
      ...skipped.slice(0, 4).map(([name, why]) => ({ level: "warn", text: `${name} stays as it was: ${why}` })),
    ];
    list($("checks"), checkSource(src, state.target));
    doFit();
    status(
      changed ? `Textures fixed: ${changed} material${changed === 1 ? "" : "s"} from ${result.blend}. Export or install to keep them.`
        : glass.length ? "The colours were fine already. The clear layers are gone."
        : skipped.length ? `Nothing could be fixed: ${skipped[0][0]}, ${skipped[0][1]}` : "Nothing to fix: the .blend file has the same colours as this model.",
      !changed && !glass.length && skipped.length > 0,
    );
    if (!changed && !glass.length) return "nothing";
  } catch (e) {
    console.error(e);
    said = e.message || String(e);
  } finally {
    fixing = false;
    showFix();
    if (rigging && state.src === src && !textures.shown) {
      const text = $("status").textContent;
      Promise.resolve(rigger.open()).then(() => !said && status(text));
    }
    if (said) status(`Textures weren't fixed. ${said}`, true);
  }
}
$("fixTextures").onclick = () => (textures.shown ? textures.close() : textures.open());
$("physBtn").onclick = () => (physicsUI.shown ? physicsUI.close() : physicsUI.open());
$("faceBtn").onclick = () => (faceUI.shown ? faceUI.close() : faceUI.open());
$("fpBtn").onclick = () => (fpUI.shown ? fpUI.close() : fpUI.open());
$("texBlend").onclick = () => fixTextures();
$("texBlend").classList.toggle("hidden", !host?.fixTextures);
$("rigModel").onclick = () => {
  if (rigger.shown) return rigger.close();
  if (textures.shown) textures.close(); // which opens the rig for a model without bones
  physicsUI.close();
  faceUI.close();
  fpUI.close();
  rigger.open();
};
host?.onFixStep?.((text) => status(`${text}…`));

function disposeObject(root, withTextures) {
  root.traverse((o) => {
    if (o.geometry) o.geometry.dispose();
    for (const m of o.material ? (Array.isArray(o.material) ? o.material : [o.material]) : []) {
      if (withTextures) for (const v of Object.values(m)) if (v && v.isTexture) v.dispose();
      m.dispose();
    }
  });
}

// The screen that gives a model bones (rigpanel.js).
const rigger = rigPanel({
  viewer,
  status,
  source: () => state.src,
  before() {
    setPlacing(false);
    showAnims(false);
    physicsUI.close();
    faceUI.close();
    fpUI.close();
    setMotion(false);
    stopClip();
    viewer.mark(null, null);
  },
  done(src) {
    // The joints the model now has bones for are where the dots were; ones added by hand (fingers) stay.
    setSource(src, true);
    for (const id of [...state.placed.keys()]) if (state.map.has(id)) state.placed.delete(id);
    saveMap();
    renderSlots();
  },
  cancelled() {
    state.fresh = false;
    doFit();
    viewer.frame();
    if (!state.src.bones.length) status("No bones yet. Press Rig model to go on.");
  },
});
state.rigger = rigger;

// The screen that puts pictures & PBR material presets on the model's parts (texturepanel.js).
const textures = texturePanel({
  viewer,
  host,
  status,
  source: () => state.src,
  busy: () => fixing,
  materials: () => state.materials,
  setMaterial(key, ov) {
    state.materials.set(key, ov);
    saveExtras();
  },
  resetMaterials(mode) {
    state.materials.clear();
    if ((mode === "cloth" || mode === "anime") && state.src) {
      const seen = new Set();
      let matIdx = 0;
      for (const mesh of state.src.meshes) {
        for (const m of [].concat(mesh.material || [])) {
          if (!m || seen.has(m)) continue;
          seen.add(m);
          const key = m.name || mesh.name || `material_${matIdx}`;
          matIdx++;
          if (mode === "cloth") {
            const cloth = MATERIAL_PRESETS.cloth;
            state.materials.set(key, { ...cloth, preset: cloth.id });
          } else {
            const guessed = resolveMaterialPreset(m, null, [mesh.name || ""]);
            const base =
              guessed.preset === "skin" || guessed.preset === "cel_skin"
                ? MATERIAL_PRESETS.cel_skin
                : guessed.preset === "hair_cutout" || guessed.preset === "cel_hair" || guessed.preset === "alpha_cutout"
                  ? MATERIAL_PRESETS.cel_hair
                  : guessed.preset === "emissive" || guessed.preset === "glass" || guessed.preset === "eye"
                    ? { ...MATERIAL_PRESETS[guessed.preset], celEnabled: true, celBands: 3, celRim: 0.55, celOutline: 0.45 }
                    : MATERIAL_PRESETS.cel_toon;
            state.materials.set(key, { ...base, preset: base.id });
          }
        }
      }
    }
    saveExtras();
  },
  before() {
    if (fixing) return false;
    if (rigger.shown) rigger.close(); // the dots are kept; it opens again afterwards
    if (rigger.shown) return false;
    setPlacing(false);
    showAnims(false);
    physicsUI.close();
    faceUI.close();
    fpUI.close();
    modeBefore = viewer.mode;
    if (state.fitted && viewer.mode !== "fitted") $("viewMode").querySelector('[data-mode="fitted"]').click();
  },
  changed(fixed) {
    const src = state.src;
    Object.assign(src.stats, describeLooks(src.meshes));
    // Not called fixed before nearly all of it has its picture.
    src.fixed = !!fixed && src.stats.plain.part <= 0.02 && stillBlank(src) <= 0.02;
    src.partly = !!fixed && !src.fixed;
    if (src.notes) src.notes = src.notes.filter((n) => !/material file|matched by their names/.test(n.text));
    list($("checks"), checkSource(src, state.target));
    if (src.bones.length) doFit();
    showFix();
  },
  closed() {
    if (modeBefore !== viewer.mode) $("viewMode").querySelector(`[data-mode="${modeBefore}"]`).click();
    viewer.frame();
    if (!state.src.bones.length) return rigger.open();
    status("Export or install to keep textures & material presets: the model's own file stays as it was.");
  },
});
state.textures = textures;

// VicePhysics & Cloth panel (Bone Cloth, Mesh Cloth + 3D Cloth Vertex Paint, Spring Bone & Tapered Colliders).
const physicsUI = physicsPanel({
  viewer,
  status,
  source: () => state.src,
  target: () => state.target,
  fitted: () => state.fitted,
  map: () => state.map,
  mode: () => state.physicsMode,
  setMode(m) {
    state.physicsMode = m === "advanced" ? "advanced" : "simple";
    try { localStorage.setItem("cs-phys-mode", state.physicsMode); } catch {}
    saveExtras();
  },
  components: () => state.physicsComponents,
  setComponents(next) {
    state.physicsComponents = Array.isArray(next) ? next : [];
    saveExtras();
    showFix();
    refit(true);
  },
  paintMaps: () => state.physicsPaintMaps,
  setPaintMap(meshName, attrs) {
    if (!meshName || !(attrs instanceof Uint8Array)) return;
    state.physicsPaintMaps.set(meshName, new Uint8Array(attrs));
    saveExtras();
    refit(false);
  },
  entries: () => state.physics,
  colliders: () => state.physicsColliders,
  setColliders(next) {
    state.physicsColliders = Array.isArray(next) ? next : [];
    saveExtras();
    refit(true);
  },
  constraints: () => state.physicsConstraints,
  applyAll({ mode, components, colliders, constraints }) {
    if (mode === "simple" || mode === "advanced") {
      state.physicsMode = mode;
      try { localStorage.setItem("cs-phys-mode", state.physicsMode); } catch {}
    }
    if (Array.isArray(components)) state.physicsComponents = components;
    if (Array.isArray(colliders)) state.physicsColliders = colliders;
    if (Array.isArray(constraints)) state.physicsConstraints = constraints;
    saveExtras();
    showFix();
    refit(true);
  },
  shake() {
    if (state.physicsPreview) state.physicsPreview.shake(22);
    else status("Enable at least one ViceCloth or Spring Bone group first.", true);
  },
  setWind(on) {
    state.physicsPreview?.setWind?.(on);
  },
  resetPose() {
    state.physicsPreview?.reset?.();
  },
  before() {
    if (fixing) return false;
    if (rigger.shown) rigger.close();
    if (rigger.shown) return false;
    setPlacing(false);
    showAnims(false);
    textures.close();
    faceUI.close();
    fpUI.close();
    modeBefore = viewer.mode;
    if (state.fitted && viewer.mode !== "fitted") $("viewMode").querySelector('[data-mode="fitted"]').click();
  },
  closed() {
    if (modeBefore !== viewer.mode) $("viewMode").querySelector(`[data-mode="${modeBefore}"]`).click();
    viewer.frame();
  },
});
state.physicsUI = physicsUI;

// Face & Blendshapes panel (facepanel.js).
const faceUI = facePanel({
  viewer,
  status,
  source: () => state.src,
  faceMap: () => state.faceMap,
  setFaceMap(fm) {
    state.faceMap = fm;
    saveExtras();
    showFix();
    refit(true);
  },
  preview: state.facialPreview,
  before() {
    if (fixing) return false;
    if (rigger.shown) rigger.close();
    if (rigger.shown) return false;
    setPlacing(false);
    showAnims(false);
    textures.close();
    physicsUI.close();
    fpUI.close();
    modeBefore = viewer.mode;
    if (state.fitted && viewer.mode !== "fitted") $("viewMode").querySelector('[data-mode="fitted"]').click();
  },
  changed() {
    saveExtras();
    showFix();
    refit(true);
  },
  closed() {
    if (modeBefore !== viewer.mode) $("viewMode").querySelector(`[data-mode="${modeBefore}"]`).click();
    viewer.frame();
  },
});
state.faceUI = faceUI;

// First Person & Hand/Foot IK panel (fppanel.js).
const fpUI = fpPanel({
  viewer,
  status,
  source: () => state.src,
  fitted: () => state.fitted,
  fpConfig: () => state.firstPerson,
  setFpConfig(cfg) {
    state.firstPerson = cfg;
    saveExtras();
  },
  ikConfig: () => state.ik,
  setIkConfig(ik) {
    state.ik = ik;
    saveExtras();
  },
  setFpPreview(on) {
    viewer.setFirstPersonPreview(on, state.fitted);
  },
  before() {
    if (fixing) return false;
    if (rigger.shown) rigger.close();
    if (rigger.shown) return false;
    setPlacing(false);
    showAnims(false);
    textures.close();
    physicsUI.close();
    faceUI.close();
    modeBefore = viewer.mode;
    if (state.fitted && viewer.mode !== "fitted") $("viewMode").querySelector('[data-mode="fitted"]').click();
  },
  changed() {
    saveExtras();
    showFix();
    refit(true);
  },
  closed() {
    viewer.setFirstPersonPreview(false);
    if (modeBefore !== viewer.mode) $("viewMode").querySelector(`[data-mode="${modeBefore}"]`).click();
    viewer.frame();
  },
});
state.fpUI = fpUI;

// SAMELOOK: it's the same model with other bones, and goes on using its materials and textures.
function setSource(src, sameLook) {
  rigger.forget();
  textures.forget(sameLook);
  physicsUI.forget();
  faceUI.close();
  fpUI.forget();
  viewer.setFirstPersonPreview(false);
  state.facialPreview.reset();
  state.physicsPreview = null;
  setMotion(false);
  stopClip();
  anims.forget();
  showAnims(false);
  state.clips = [];
  state.past = [];
  state.selected = null;
  $("clips").classList.add("hidden");
  if (state.fitted) {
    disposeObject(state.fitted.root, false);
    state.fitted = null;
    viewer.setFitted(null);
  }
  if (state.src && sameLook) state.src.norm.traverse((o) => o.geometry?.dispose());
  else if (state.src) disposeObject(state.src.norm, true);
  state.src = src;
  viewer.setOriginal(src.norm);
  $("empty").classList.add("hidden");
  $("fileName").textContent = src.fileName;
  list($("checks"), checkSource(src, state.target));
  $("autoMap").disabled = $("clearMap").disabled = !src.bones.length;
  state.installed = false;

  state.map = autoMap(src.info, state.target);
  const saved = loadSavedMap(src);
  if (saved) state.map = saved;
  state.placed = loadPlaced(src);
  if (!sameLook) state.materials = loadSavedMaterials(src);
  const savedPhys = loadSavedPhysics(src);
  if (savedPhys) {
    state.physicsMode = savedPhys.mode || preferredPhysicsMode();
    state.physicsComponents = savedPhys.components;
    state.physicsPaintMaps = savedPhys.paintMaps;
    state.physicsColliders = savedPhys.colliders;
    state.physicsConstraints = savedPhys.boneConstraints;
    state.physics = [];
  } else {
    state.physicsMode = preferredPhysicsMode();
    const detected = src.bones.length ? autoDetectViceClothGroups(src, state.map, state.target) : [];
    state.physicsComponents = detected;
    state.physicsPaintMaps = new Map();
    state.physicsColliders = detected.length ? autoBodyColliders(state.target) : [];
    state.physicsConstraints = [];
    state.physics = [];
  }
  state.faceMap = loadSavedFace(src) ?? autoFaceMap(src);
  state.firstPerson = loadSavedFirstPerson(src) ?? defaultFirstPersonConfig(src);
  state.ik = loadSavedIk(src) ?? defaultIkConfig();
  showFix();
  state.fresh = true;
  renderSlots();
  refit(true);
}

// Compact RLE codec for Uint8Array Cloth Vertex Paint maps (0/1/2) in localStorage.
function encodePaintMap(u8) {
  if (!(u8 instanceof Uint8Array) || !u8.length) return [];
  const runs = [];
  let cur = u8[0], count = 1;
  for (let i = 1; i < u8.length; i++) {
    if (u8[i] === cur) count++;
    else { runs.push(cur, count); cur = u8[i]; count = 1; }
  }
  runs.push(cur, count);
  return runs;
}
function decodePaintMap(runs) {
  if (!Array.isArray(runs) || runs.length < 2) return null;
  let total = 0;
  for (let i = 1; i < runs.length; i += 2) total += Math.max(0, Number(runs[i]) || 0);
  if (total <= 0 || total > 2_000_000) return null;
  const out = new Uint8Array(total);
  let off = 0;
  for (let i = 0; i + 1 < runs.length; i += 2) {
    const val = Number(runs[i]) & 3;
    const cnt = Math.max(0, Number(runs[i + 1]) || 0);
    out.fill(val, off, Math.min(total, off + cnt));
    off += cnt;
  }
  return out;
}

// ---------- bone mapping ----------
const mapKey = (src) => {
  let h = 0;
  for (const c of src.info.map((b) => b.name).join("|")) h = (Math.imul(h, 31) + c.charCodeAt(0)) | 0;
  // Models rigged here all have the same bone names.
  return `cs-map:${src.bones.length}:${h}${src.rigged ? `:${src.fileName}` : ""}`;
};
const extraSuffix = (src) => mapKey(src).slice("cs-map:".length);
function saveExtras() {
  if (!state.src) return;
  const suf = extraSuffix(state.src);
  try {
    const paintEntries = [];
    for (const [mName, u8] of state.physicsPaintMaps.entries()) {
      paintEntries.push([mName, encodePaintMap(u8)]);
    }
    localStorage.setItem(`cs-phys:${suf}`, JSON.stringify({
      version: 3,
      mode: state.physicsMode,
      components: state.physicsComponents,
      paintMaps: paintEntries,
      colliders: state.physicsColliders,
      boneConstraints: state.physicsConstraints,
    }));
    localStorage.setItem(`cs-mat:${suf}`, JSON.stringify([...state.materials.entries()]));
    if (state.faceMap) {
      localStorage.setItem(`cs-face:${suf}`, JSON.stringify({
        morphs: [...state.faceMap.morphs.entries()],
        arkit: state.faceMap.arkit ? [...state.faceMap.arkit.entries()] : [],
        bakeToBones: state.faceMap.bakeToBones,
        keepMouth: state.faceMap.keepMouth,
        calibrated: state.faceMap.calibrated,
      }));
    }
    if (state.firstPerson) {
      localStorage.setItem(`cs-fp:${suf}`, JSON.stringify({
        ...state.firstPerson,
        hiddenBoneGroups: [...(state.firstPerson.hiddenBoneGroups || [])],
        hiddenParts: [...(state.firstPerson.hiddenParts || [])],
        visibleParts: [...(state.firstPerson.visibleParts || [])],
      }));
    }
    if (state.ik) localStorage.setItem(`cs-ik:${suf}`, JSON.stringify(state.ik));
  } catch {}
}
function loadSavedPhysics(src) {
  try {
    const raw = localStorage.getItem(`cs-phys:${extraSuffix(src)}`);
    if (!raw) return null;
    const parsed = JSON.parse(raw);
    const mode = parsed?.mode === "simple" || parsed?.mode === "advanced" ? parsed.mode : preferredPhysicsMode();
    const paintMaps = new Map();
    if (Array.isArray(parsed?.paintMaps)) {
      for (const [mName, runs] of parsed.paintMaps) {
        const u8 = decodePaintMap(runs);
        if (mName && u8) paintMaps.set(mName, u8);
      }
    }
    const colliders = Array.isArray(parsed?.colliders)
      ? parsed.colliders.map((c) => makeBodyCollider(c))
      : [];
    const boneConstraints = Array.isArray(parsed?.boneConstraints) ? parsed.boneConstraints : [];

    if (Array.isArray(parsed?.components)) {
      const components = parsed.components.filter(Boolean).map((c) => makeViceClothGroup(c));
      return { mode, components, paintMaps, colliders, boneConstraints };
    }
    // Upgrade legacy v1/v2 saved physics to v3 groups automatically.
    const rawBones = Array.isArray(parsed) ? parsed : (Array.isArray(parsed?.bones) ? parsed.bones : null);
    if (!rawBones) return null;
    const validNames = new Set((src?.info || []).map((b) => b.name));
    const roots = rawBones.filter((e) => e && !e.chainParent && e.sourceName && validNames.has(e.sourceName));
    const clothRoots = [...new Set(roots.filter((e) => e.preset !== "soft_tissue" && e.preset !== "accessory").map((e) => e.sourceName))];
    const springRoots = [...new Set(roots.filter((e) => e.preset === "soft_tissue" || e.preset === "accessory").map((e) => e.sourceName))];
    const components = [];
    if (clothRoots.length) components.push(makeViceClothGroup({ id: "vc_saved_cloth", name: "Cloth Chains", simType: "bone_cloth", rootBones: clothRoots }));
    if (springRoots.length) components.push(makeViceClothGroup({ id: "vc_saved_spring", name: "Spring Bones", simType: "spring_bone", rootBones: springRoots }));
    return { mode, components, paintMaps, colliders, boneConstraints };
  } catch {
    return null;
  }
}
function loadSavedMaterials(src) {
  try {
    const raw = localStorage.getItem(`cs-mat:${extraSuffix(src)}`);
    return raw ? new Map(JSON.parse(raw)) : new Map();
  } catch {
    return new Map();
  }
}
function loadSavedFace(src) {
  try {
    const raw = localStorage.getItem(`cs-face:${extraSuffix(src)}`);
    if (!raw) return null;
    const base = autoFaceMap(src);
    const saved = JSON.parse(raw);
    const valid = new Set(base.allMorphNames);
    if (Array.isArray(saved.morphs)) {
      base.morphs = new Map(saved.morphs.map(([k, vs]) => [k, (vs || []).filter((n) => valid.has(n))]).filter(([, vs]) => vs.length));
    }
    if (Array.isArray(saved.arkit) && base.arkit) {
      base.arkit = new Map(saved.arkit.map(([k, vs]) => [k, (vs || []).filter((n) => valid.has(n))]).filter(([, vs]) => vs.length));
    }
    if (typeof saved.bakeToBones === "boolean") base.bakeToBones = saved.bakeToBones;
    if (typeof saved.keepMouth === "boolean") base.keepMouth = saved.keepMouth;
    if (saved.calibrated && typeof saved.calibrated === "object") Object.assign(base.calibrated, saved.calibrated);
    return base;
  } catch {
    return null;
  }
}
function loadSavedFirstPerson(src) {
  try {
    const raw = localStorage.getItem(`cs-fp:${extraSuffix(src)}`);
    if (!raw) return null;
    const base = defaultFirstPersonConfig(src);
    const saved = JSON.parse(raw);
    return {
      ...base,
      ...saved,
      hiddenBoneGroups: new Set(Array.isArray(saved.hiddenBoneGroups) ? saved.hiddenBoneGroups : [...base.hiddenBoneGroups]),
      hiddenParts: new Set(Array.isArray(saved.hiddenParts) ? saved.hiddenParts : [...base.hiddenParts]),
      visibleParts: new Set(Array.isArray(saved.visibleParts) ? saved.visibleParts : [...base.visibleParts]),
    };
  } catch {
    return null;
  }
}
function loadSavedIk(src) {
  try {
    const raw = localStorage.getItem(`cs-ik:${extraSuffix(src)}`);
    if (!raw) return null;
    const saved = JSON.parse(raw);
    const base = defaultIkConfig();
    if (Array.isArray(saved.handGripOffsetMm) && saved.handGripOffsetMm.length === 3) base.handGripOffsetMm = saved.handGripOffsetMm.map((v) => Number(v) || 0);
    if (Number.isFinite(saved.handScale)) base.handScale = saved.handScale;
    if (Number.isFinite(saved.footSoleOffsetCm)) base.footSoleOffsetCm = saved.footSoleOffsetCm;
    return base;
  } catch {
    return null;
  }
}
function saveMap() {
  if (!state.src) return;
  const names = Object.fromEntries([...state.map].map(([slot, i]) => [slot, state.src.info[i].name]));
  try {
    localStorage.setItem(mapKey(state.src), JSON.stringify(names));
    localStorage.setItem(mapKey(state.src) + ":placed", JSON.stringify([...state.placed]));
  } catch {}
}
function loadPlaced(src) {
  try {
    const ok = ([id, p]) => SLOT.has(id) && (p === null || (Array.isArray(p) && p.length === 3 && p.every(Number.isFinite)));
    return new Map(JSON.parse(localStorage.getItem(mapKey(src) + ":placed") || "[]").filter(ok));
  } catch {
    return new Map();
  }
}
// Every change to the mapping or to a placed joint goes through here, so Undo can take it back.
function change(edit, focusOn) {
  state.past.push([new Map(state.map), new Map(state.placed)]);
  if (state.past.length > 100) state.past.shift();
  edit();
  afterChange(focusOn);
}
function afterChange(focusOn) {
  saveMap();
  state.focusNext = focusOn || null;
  renderSlots();
  refit(true);
}
function undo() {
  const before = state.past.pop();
  if (!before || !state.src) return;
  [state.map, state.placed] = before;
  afterChange();
}
function loadSavedMap(src) {
  try {
    const raw = localStorage.getItem(mapKey(src));
    if (!raw) return null;
    const byName = new Map(src.info.map((b, i) => [b.name, i]));
    const map = new Map();
    for (const [slot, name] of Object.entries(JSON.parse(raw))) if (SLOT.has(slot) && byName.has(name)) map.set(slot, byName.get(name));
    return map;
  } catch {
    return null;
  }
}
$("autoMap").onclick = () => {
  if (!state.src) return;
  change(() => (state.map = autoMap(state.src.info, state.target)));
};
$("clearMap").onclick = () => {
  change(() => {
    state.map = new Map();
    state.placed = new Map();
  });
};

function boneOptions(select) {
  if (select.dataset.full) return;
  select.dataset.full = "1";
  const current = select.value;
  const opts = [new Option("— not mapped —", "")];
  state.src.info.forEach((b, i) => opts.push(new Option("  ".repeat(Math.min(b.depth, 14)) + b.name, String(i))));
  select.replaceChildren(...opts);
  select.value = current;
}

const closedGroups = new Set(["Left fingers", "Right fingers"]);
function renderSlots() {
  const src = state.src;
  const groups = new Map();
  for (const s of SLOTS) {
    if (!groups.has(s.group)) groups.set(s.group, []);
    groups.get(s.group).push(s);
  }
  const out = [];
  for (const [name, slots] of groups) {
    const g = document.createElement("div");
    g.className = "group" + (closedGroups.has(name) ? " closed" : "");
    const h = document.createElement("h3");
    const mapped = slots.filter((s) => state.map.has(s.id) || state.placed.has(s.id)).length;
    h.innerHTML = `<span class="name">${name}</span><span class="${mapped === slots.length ? "full" : ""}">${mapped} / ${slots.length}</span>`;
    h.onclick = () => {
      g.classList.toggle("closed");
      g.classList.contains("closed") ? closedGroups.add(name) : closedGroups.delete(name);
    };
    const rows = document.createElement("div");
    rows.className = "rows";
    for (const s of slots) {
      const row = document.createElement("div");
      row.className = "slot" + (s.required ? " required" : "") + (src && src.bones.length && isMissing(s, state.map, state.placed) ? " missing" : "") + (state.selected === s.id ? " sel" : "");
      const label = document.createElement("label");
      label.textContent = s.label;
      label.title = `Becomes ${s.game}`;
      const sel = document.createElement("select");
      const i = state.map.get(s.id);
      const none = state.placed.has(s.id) ? "— added by hand —" : "— not mapped —";
      sel.append(new Option(i === undefined ? none : src.info[i].name, i === undefined ? "" : String(i)));
      sel.disabled = !src;
      const fill = () => src && boneOptions(sel);
      sel.addEventListener("mousedown", fill);
      sel.addEventListener("focus", fill);
      sel.addEventListener("keydown", fill);
      sel.onchange = () => {
        state.selected = s.id;
        change(() => {
          if (sel.value === "") state.map.delete(s.id);
          else state.map.set(s.id, Number(sel.value));
          state.placed.delete(s.id); // the joint goes where the new bone is
        }, s.id);
      };
      const put = document.createElement("button");
      const placed = state.placed.has(s.id);
      put.textContent = i === undefined && !placed ? "+" : "⌖";
      put.className = placed ? "on" : "";
      put.disabled = !src || (i === undefined && !canAdd(s));
      put.title = i === undefined && !placed ? (canAdd(s) ? "Add this joint by hand: the model has no bone for it" : "This joint needs one of the model's bones") : "Move this joint by hand";
      put.onclick = (e) => {
        e.stopPropagation();
        placeJoint(s.id);
      };
      row.onclick = () => select(s.id, true);
      row.append(label, sel, put);
      rows.append(row);
    }
    g.append(h, rows);
    out.push(g);
  }
  $("slots").replaceChildren(...out);
  renderSummary();
  updateSteps();
}
// How much of the model to show around a joint, as a share of its height.
const nearOf = (slot) => (slot.finger ? 0.14 : /\.(hand|foot|toe)$/.test(slot.id) ? 0.32 : slot.group === "Body" && slot.id !== "hips" ? 0.42 : 0.62);
function focusJoint(slotId) {
  if (!state.follow || !slotId) return;
  const i = state.map.get(slotId);
  const at = viewer.jointPlace(i !== undefined ? state.src.bones[i] : null, SLOT.get(slotId).game);
  // A joint the model lacks isn't worth flying to: the game skeleton's stand-in for it means nothing yet.
  if (at && (i !== undefined || state.placed.has(slotId))) viewer.focus(at, nearOf(SLOT.get(slotId)));
}
function select(slotId, focus) {
  state.selected = slotId;
  for (const row of $("slots").querySelectorAll(".slot")) row.classList.remove("sel");
  const i = state.map.get(slotId);
  viewer.mark(i !== undefined && state.src ? state.src.bones[i] : null, SLOT.get(slotId).game);
  renderSelected();
  showPlacing();
  if (focus) focusJoint(slotId);
}
function renderSelected() {
  const rows = [...$("slots").querySelectorAll(".slot")];
  const idx = SLOTS.findIndex((s) => s.id === state.selected);
  if (idx >= 0 && rows[idx]) rows[idx].classList.add("sel");
}

// ---------- placing joints by hand ----------
state.follow = remembered("cs-follow", true);
$("follow").classList.toggle("on", state.follow);
$("follow").onclick = () => {
  state.follow = !state.follow;
  $("follow").classList.toggle("on", state.follow);
  localStorage.setItem("cs-follow", state.follow ? "1" : "0");
  if (state.follow && state.selected) focusJoint(state.selected);
  else if (!state.follow) viewer.frame();
};
$("placeMirror").checked = remembered("cs-mirror", true);
$("placeMirror").onchange = () => localStorage.setItem("cs-mirror", $("placeMirror").checked ? "1" : "0");

function setPlacing(on) {
  state.placing = !!on && !!state.src;
  if (state.placing) {
    showAnims(false);
    if (textures.shown) textures.close();
    if (physicsUI.shown) physicsUI.close();
    if (faceUI.shown) faceUI.close();
    if (fpUI.shown) fpUI.close();
    setMotion(false);
    stopClip();
    if (viewer.mode === "original") $("viewMode").querySelector('[data-mode="fitted"]').click();
  }
  showPlacing();
}
$("place").onclick = () => setPlacing(!state.placing);

// Starts moving a joint, adding it first when the model has no bone for it.
function placeJoint(id) {
  state.selected = id;
  setPlacing(true);
  if (!state.map.has(id) && !state.placed.has(id)) change(() => state.placed.set(id, null), id);
  else select(id, true);
}

const fullName = (s) => (/^(Left|Right) /.test(s.group) ? `${s.group.split(" ")[0]} ${s.label.toLowerCase()}` : s.label);
function showPlacing() {
  $("place").disabled = !state.fitted && !state.placing;
  $("place").classList.toggle("on", state.placing);
  $("placePanel").classList.toggle("hidden", !state.placing);
  if (!state.placing) return viewer.setPlacing(null);
  const joints = !state.fitted ? [] : SLOTS.filter((s) => state.fitted.joints.has(s.id)).map((s) => ({
    id: s.id, name: s.game, label: fullName(s),
    color: state.placed.has(s.id) ? 0xffbf8f : s.id[1] !== "." ? 0xd9c8f0 : s.id[0] === "L" ? 0x7fd8d0 : 0xff7aa2,
  }));
  viewer.setPlacing({ joints, onPick: (id) => select(id, false), onMoving: showPlace, onMoved: (p) => movePlaced(state.selected, p) }, state.selected);
  const at = state.fitted && state.fitted.joints.get(state.selected);
  $("placeFields").classList.toggle("hidden", !at);
  $("placeName").textContent = at ? fullName(SLOT.get(state.selected)) : "Place joints by hand";
  $("placeText").textContent = !state.fitted ? "Map or add the missing joints first (+ on the right)." : at ? "Drag the arrows, or type where it goes." : "Click a joint's dot, or pick one on the right.";
  $("placeUndo").disabled = !state.past.length;
  $("placeReset").disabled = !state.placed.has(state.selected);
  $("placeReset").textContent = at && !state.map.has(state.selected) ? "Remove joint" : "Reset joint";
  $("placeResetAll").disabled = !state.placed.size;
  if (at) showPlace(at);
}
function showPlace(p) {
  const step = state.fitted.height < 0.5 ? 2 : 1;
  const floor = state.target.feetY, z = state.fitted.joints.get("hips").z;
  $("placeX").value = (p.x * 100).toFixed(step);
  $("placeY").value = ((p.y - floor) * 100).toFixed(step);
  $("placeZ").value = ((p.z - z) * 100).toFixed(step);
}
function movePlaced(id, p) {
  const f = state.fitted;
  const old = f && f.joints.get(id);
  if (!old || !(old.distanceTo(p) > f.height * 1e-5)) return;
  const other = otherSide(id);
  change(() => {
    state.placed.set(id, f.share(p));
    const twin = $("placeMirror").checked && other && f.joints.get(other);
    if (twin) state.placed.set(other, f.share(new THREE.Vector3(twin.x - (p.x - old.x), twin.y + p.y - old.y, twin.z + p.z - old.z)));
  });
}
for (const id of ["placeX", "placeY", "placeZ"])
  $(id).onchange = () => {
    const [x, y, z] = ["placeX", "placeY", "placeZ"].map((k) => Number($(k).value) / 100);
    if (![x, y, z].every(Number.isFinite) || !state.fitted) return;
    movePlaced(state.selected, new THREE.Vector3(x, y + state.target.feetY, z + state.fitted.joints.get("hips").z));
  };
$("placeUndo").onclick = undo;
$("placeReset").onclick = () => change(() => state.placed.delete(state.selected));
$("placeResetAll").onclick = () => change(() => state.placed.clear());

// ---------- fitting ----------
let refitTimer = 0;
function refit(now) {
  clearTimeout(refitTimer);
  refitTimer = setTimeout(doFit, now ? 0 : 200);
}
function doFit() {
  const src = state.src;
  if (!src || rigger.shown) return;
  const wasMoving = !!state.motion;
  const wasPlaying = anims.playing;
  const focusOn = state.focusNext;
  state.focusNext = null;
  setMotion(false);
  stopClip();
  state.physicsPreview?.dispose?.();
  state.physicsPreview = null;
  state.facialPreview.attach(null, null);
  if (state.fitted) {
    disposeObject(state.fitted.root, false);
    state.fitted = null;
    viewer.setFitted(null);
  }
  viewer.setRuler(0);
  $("export").disabled = $("motion").disabled = $("loadAnim").disabled = true;
  $("spineNote").classList.add("hidden");
  if (!src.bones.length || !src.meshes.length) {
    list($("report"), [{ level: "info", text: src.meshes.length ? "Needs bones first" : "Nothing to fit" }]);
    viewer.setFloor(state.target.feetY);
    showOriginalSize(src);
    updateLabels();
    updateSteps();
    showPlacing();
    if (state.fresh && src.meshes.length) rigger.open();
    state.fresh = false;
    return;
  }
  try {
    const t0 = performance.now();
    const fitted = fit(src, state.map, state.target, {
      heightMode: $("heightMode").value,
      height: Number($("heightValue").value),
      placed: state.placed,
      physicsComponents: state.physicsComponents,
      physicsPaintMaps: state.physicsPaintMaps,
      physicsMode: state.physicsMode,
      physicsColliders: state.physicsColliders,
      physicsConstraints: state.physicsConstraints,
      materials: state.materials,
      facial: state.faceMap,
      firstPerson: state.firstPerson,
      ik: state.ik,
    });
    state.fitted = fitted;
    const alloc = fitted.physicsAlloc;
    state.physics = alloc?.entries || [];
    const boundComps = alloc?.components || [];
    const meshProxies = alloc?.meshClothProxies || [];
    state.physicsPreview = (state.physics.length || meshProxies.length)
      ? new PhysicsPreview(fitted, state.physics, {
          colliders: state.physicsColliders,
          boneConstraints: state.physicsConstraints,
          components: boundComps,
          meshClothProxies: meshProxies,
        })
      : null;
    state.facialPreview.attach(fitted.root, state.faceMap);
    viewer.setFitted(fitted);
    const tall = tallWarning();
    list($("report"), tall ? [{ level: "warn", text: tall }, ...fitted.report] : fitted.report);
    $("export").disabled = $("motion").disabled = $("loadAnim").disabled = false;
    status(`Fitted to the ${state.target.kind} skeleton in ${Math.round(performance.now() - t0)} ms. Press Test motion to see it move.`);
    if (wasMoving) setMotion(true);
    if (wasPlaying) anims.again();
  } catch (e) {
    if (!(e instanceof FitError)) console.error(e);
    list($("report"), [{ level: "error", text: e.message }]);
    status(e instanceof FitError ? e.message : `Fitting failed: ${e.message}`, true);
  }
  viewer.setFloor(state.target.feetY);
  const before = viewer.size.height;
  if (state.fitted) viewer.setSize(state.fitted.height, state.fitted.half);
  else showOriginalSize(src);
  if (state.fitted) viewer.setRuler(state.fitted.height);
  // Look at the whole model when it's new or another size; otherwise leave the camera where the user put it.
  if (state.fresh || Math.abs(viewer.size.height / before - 1) > 0.02) viewer.frame();
  state.fresh = false;
  showFix();
  physicsUI.refresh();
  fpUI.refresh();
  updateLabels();
  updateSteps();
  if (state.selected) select(state.selected);
  else showPlacing();
  focusJoint(focusOn);
}
// Giants have looked choppy in the game (a 9.15 m one did): said under Checks and again before installing. "" when he's fine.
const TALL = 5; // metres
function tallWarning() {
  const h = state.fitted ? state.fitted.height : 0;
  if (h <= TALL) return "";
  return `This model is ${(Math.ceil(h * 100 - 1e-6) / 100).toFixed(2)} m tall. Models over ${TALL} m can look choppy when they move in the game. To avoid that, set Height at the top to Custom and pick ${TALL} m or less.`;
}
// A model that isn't fitted is shown as it loaded, in whatever units and place it has.
function showOriginalSize(src) {
  const box = new THREE.Box3();
  const v = new THREE.Vector3();
  for (const mesh of src.meshes) {
    const { pos } = bakeMesh(mesh, false);
    for (let i = 0; i < pos.length; i += 3) box.expandByPoint(v.fromArray(pos, i));
  }
  if (box.isEmpty()) return;
  viewer.setFloor(box.min.y);
  viewer.setSize(box.max.y - box.min.y, Math.max(Math.abs(box.min.x), Math.abs(box.max.x)));
}

// ---------- export ----------
// The fitted character as a file's bytes, in rest pose whatever the view is playing.
async function exportBytes(exporter) {
  const wasFp = !!viewer.fpPreview;
  if (wasFp) viewer.setFirstPersonPreview(false);
  setMotion(false);
  stopClip();
  state.physicsPreview?.reset();
  state.facialPreview.reset();
  restPose();
  try {
    return await exporter.export(state.fitted);
  } finally {
    if (wasFp && state.fitted) viewer.setFirstPersonPreview(true, state.fitted);
  }
}
$("export").onclick = async () => {
  if (!state.fitted) return;
  const exporter = EXPORTERS[0];
  const wasMoving = !!state.motion;
  $("export").disabled = true;
  try {
    status("Exporting…");
    const bytes = await exportBytes(exporter);
    // average_man.glb: the menu names it "Average Man". The skeleton (male / female) is stored in the file.
    const stem = state.src.name.replace(/[^A-Za-z0-9]+/g, "_").replace(/^_+|_+$/g, "").toLowerCase() || "character";
    const name = `${stem}.${exporter.extension}`;
    if (host) {
      const path = await host.saveFile(name, bytes, exporter.filterName, exporter.extension);
      status(path ? `Saved ${path} (${(bytes.length / 1048576).toFixed(1)} MB).` : "Export cancelled.", false, !!path);
    } else {
      const a = document.createElement("a");
      a.href = URL.createObjectURL(new Blob([bytes], { type: "model/gltf-binary" }));
      a.download = name;
      a.click();
      setTimeout(() => URL.revokeObjectURL(a.href), 10000);
      status(`Downloaded ${name} (${(bytes.length / 1048576).toFixed(1)} MB).`);
    }
  } catch (e) {
    console.error(e);
    status(`Export failed: ${e.message}`, true);
  }
  $("export").disabled = false;
  if (wasMoving) setMotion(true);
};

// ---------- install into the game ----------
// The shell runs tools/zdd/install.py, which builds, checks and swaps the game's files; this is its window.
const GAME_STEPS = [["export", "Fit the character"], ["textures", "Combine the textures"], ["model", "Build the game's model files"],
  ["pack", "Pack the game's archives"], ["check", "Read everything back to check it"], ["install", "Put the files in place"]];
// tools/characters/make.py makes a .character file of it instead: a new person, whom the game loads when it starts.
const NEW_STEPS = [...GAME_STEPS.slice(0, 3), ["pack", "Pack the character"], ["check", "Read everything back to check it"]];
const gameBox = $("gameBox");
const gameState = { busy: false, last: null, steps: GAME_STEPS, replace: "" };
const niceName = (stem) => stem.replace(/[^\p{L}\p{N}]+/gu, " ").trim().replace(/(^| )\p{Ll}/gu, (c) => c.toUpperCase()).slice(0, 60) || "Character";

function gameText(text, kind) {
  $("gameText").textContent = text || "";
  $("gameText").className = kind || "";
}
function gameStep(step) {
  const at = gameState.steps.findIndex(([id]) => id === step);
  if (at < 0) return;
  $("gameSteps").replaceChildren(
    ...gameState.steps.map(([, label], i) => {
      const li = document.createElement("li");
      li.className = i < at ? "ok" : i === at ? "now" : "todo";
      li.textContent = label;
      return li;
    }),
  );
}
// Why the fitted character can't be installed now, or "".
function cannotInstall(s) {
  if (!state.src) return "Drop a character first.";
  if (!state.fitted) return "The character isn't fitted yet. Check the bone mapping on the right.";
  if (!s) return "";
  if (s.problems.length) return s.problems.map((p) => p.text).join(" ");
  if (s.strange.length) return `${s.strange.join(" and ")} in VODKA's mods\\rpf folder isn't from VicePeds. Another mod may be using it, and two mods can't share it.`;
  return "";
}
// The same for saving it as a new character: that changes none of the files the game has.
function cannotSave(s) {
  if (state.fitted && !SLOT_OF[state.target.kind]) return "New characters need the male or the female game skeleton. Choose one under Game skeleton to save.";
  return cannotInstall(s && { ...s, strange: [] });
}
// Whose place the fitted character goes in follows the game skeleton it is fitted to: male Jason, female Lucia.
const SLOT_OF = { male: "jason", female: "lucia" };
const WHO = { jason: "Jason", lucia: "Lucia" };
const gameSlot = () => SLOT_OF[state.target.kind] || "jason";
function renderGame() {
  gameState.sure = false;
  const slot = gameSlot(), who = WHO[slot];
  $("gameNormal").textContent = `Back to normal ${who}`;
  const s = gameState.last;
  const now = $("gameNow");
  now.replaceChildren();
  if (s) {
    const slots = s.slots || { jason: s.installed, lucia: null };
    if (s.strange.length && !s.installed) now.append("In the game now: ", Object.assign(document.createElement("b"), { textContent: "another mod's files" }));
    else
      for (const [t, name] of Object.entries(WHO).map(([t, w]) => [w, slots[t]])) {
        if (now.childNodes.length) now.append(" · ");
        now.append(`${t}: `, Object.assign(document.createElement("b"), { textContent: name || "normal" }));
      }
    if (s.old_game) now.append(". The game was updated since, so install again before you play.");
  }
  for (const b of $("gameSlot").children) {
    b.classList.toggle("on", b.dataset.slot === slot);
    b.disabled = gameState.busy;
  }
  const why = cannotInstall(s);
  $("gameGo").disabled = gameState.busy || !s || !!why;
  $("gameNew").disabled = gameState.busy || !s || !!cannotSave(s);
  $("gameNew").textContent = gameState.replace && gameState.replace === gameName() ? "Yes, replace it" : "Save as new character";
  $("gameNewRow").classList.toggle("hidden", !state.fitted || gameState.busy);
  $("gameName").disabled = gameState.busy;
  $("gameOwn").disabled = gameState.busy;
  $("gameBody").disabled = gameState.busy || !$("gameOwn").checked;
  $("gameTall").textContent = tallWarning();
  $("gameTall").classList.toggle("hidden", !tallWarning() || gameState.busy);
  $("gameNameRow").classList.toggle("hidden", !state.fitted);
  $("gameOwnRow").classList.toggle("hidden", !state.fitted);
  $("gameBodyRow").classList.toggle("hidden", !state.fitted);
  $("gameClose").disabled = gameState.busy;
  $("gameNormal").disabled = $("gameSwap").disabled = gameState.busy;
  $("gameNormal").classList.toggle("hidden", !(s && (s.slots ? s.slots[slot] : slot === "jason" && s.installed)));
  $("gameSwap").classList.toggle("hidden", !(s && s.shelf));
  if (s && s.shelf) $("gameSwap").textContent = `Bring back ${s.shelf}`;
  // install.py adds this to the name, and replaces a character only with one of the same name.
  const again = s && (s.slots ? s.slots[slot] : s.installed) === gameName() + ($("gameOwn").checked ? " (own proportions)" : "");
  $("gameNote").textContent = !s || why || gameState.busy ? "" :
    `Close the game before you install.${again ? " Installing replaces the one in the game now." : s.installed ? ` Installing keeps ${s.installed}, so you can bring that one back` + (s.shelf ? `, and deletes the older ${s.shelf} to make room.` : ".") : ""}`;
  const plain = state.fitted && !state.fitted.meshes.some((m) => [].concat(m.material).some((x) => x.map));
  if (plain && $("gameNote").textContent) $("gameNote").textContent += " This model has no textures loaded, so he'll be one plain color. Drop the textures together with the model to add them.";
  if (why && !gameState.busy && !$("gameText").textContent) gameText(why);
}
const gameName = () => $("gameName").value.trim() || "Character";
async function openGame() {
  if (gameBox.classList.contains("open")) return;
  gameBox.classList.add("open");
  $("gameSteps").classList.add("hidden");
  gameState.replace = "";
  if (state.src) $("gameName").value = niceName(state.src.name);
  gameState.last = null;
  gameText(host ? "Looking at what's in the game…" : "Installing works in the desktop app (npm start), not in a browser.");
  renderGame();
  if (!host) return;
  const r = await host.game("status");
  gameText(r.error, "err");
  gameState.last = r.status || null;
  renderGame();
}
async function runGame(action, start) {
  if (gameState.busy) return;
  const replace = !!gameState.replace && gameState.replace === gameName();
  gameState.busy = true;
  gameState.replace = "";
  gameState.steps = action === "character" ? NEW_STEPS : GAME_STEPS;
  gameText(start);
  renderGame();
  let r;
  try {
    let bytes = null;
    if (action === "install" || action === "character") {
      $("gameSteps").classList.remove("hidden");
      gameStep("export");
      bytes = await exportBytes(EXPORTERS[0]);
    }
    r = await host.game(action, gameName(), bytes, { own: $("gameOwn").checked, body: $("gameBody").checked, replace, slot: gameSlot() });
  } catch (e) {
    console.error(e);
    r = { error: e.message };
  }
  gameState.busy = false;
  if (action === "character") return savedCharacter(r);
  if (!r.error) gameState.last = r.status;
  else gameState.last = (await host.game("status")).status || gameState.last;
  const name = gameState.last && gameState.last.installed;
  if (r.error) {
    gameText(r.error, "err");
    status(r.error, true);
    const now = $("gameSteps").querySelector(".now");
    if (now) now.className = "error";
  } else {
    if (action === "install") {
      state.installed = true;
      $("gameSteps").replaceChildren(...GAME_STEPS.map(([, label]) => Object.assign(document.createElement("li"), { className: "ok", textContent: label })));
    } else $("gameSteps").classList.add("hidden");
    const who = WHO[gameSlot()], mine = gameState.last && gameState.last.slots ? gameState.last.slots[gameSlot()] : name;
    const text = action === "install" ? `${mine || name} is in the game. Start it and play as ${who}.`
      : action === "normal" ? `${who} is back to normal.` : name ? `${name} is in the game.` : "Jason and Lucia are back to normal.";
    gameText(text, "good");
    status(text, false, true);
  }
  updateSteps();
  renderGame();
}
function savedCharacter(r) {
  if (r.exists) {
    // One of that name is there: replace it on a second click, unless the name is changed first.
    gameState.replace = gameName();
    $("gameSteps").classList.add("hidden");
    gameText(`${r.exists} is in the folder already. Click again to replace it, or change the name.`);
  } else if (r.error) {
    gameText(r.error, "err");
    status(r.error, true);
    const now = $("gameSteps").querySelector(".now");
    if (now) now.className = "error";
  } else {
    $("gameSteps").replaceChildren(...NEW_STEPS.map(([, label]) => Object.assign(document.createElement("li"), { className: "ok", textContent: label })));
    const text = !r.in_game
      ? `Saved ${r.file}. The game loads characters from Custom Characters in VODKA's mods folder, so move it there to use it.`
      : r.loader
      ? `${r.name} is saved. ${r.running ? "Restart" : "Start"} the game, press F3 and open Custom Characters.`
      : `${r.name} is saved, but the part that loads new characters couldn't be put in place while the game is open. Close the game and save once more.`;
    const good = r.loader || !r.in_game;
    gameText(text, good ? "good" : "err");
    status(text, !good, good);
  }
  renderGame();
}
$("game").onclick = openGame;
$("gameNew").onclick = () => runGame("character", "This takes a minute or two. You can leave it running.");
$("gameOwn").onchange = renderGame;
$("gameName").oninput = () => {
  if (gameState.replace) gameText("");
  gameState.replace = "";
  renderGame();
};
$("gameClose").onclick = () => gameState.busy || gameBox.classList.remove("open");
$("gameGo").onclick = () => runGame("install", "This takes a minute or two. You can leave it running.");
$("gameNormal").onclick = () => {
  const s = gameState.last;
  // Only one character is kept: say so before another one is lost, and go ahead on a second click.
  if (s.shelf && !gameState.sure) {
    gameState.sure = true;
    $("gameNormal").textContent = `Yes, normal ${WHO[gameSlot()]}`;
    return gameText(`This keeps ${s.installed} and deletes ${s.shelf}. Click again to go ahead.`);
  }
  runGame("normal", `Putting ${WHO[gameSlot()]} back…`);
};
// Choosing a place fits the character to that place's skeleton.
for (const b of $("gameSlot").children)
  b.onclick = () => {
    if (gameState.busy || gameSlot() === b.dataset.slot) return;
    $("target").value = b.dataset.slot === "lucia" ? "female" : "male";
    $("target").onchange();
    gameText("");
    renderGame();
  };
$("gameSwap").onclick = () => runGame("swap", "Changing the two over…");
if (host)
  host.onGameStep(({ step, text }) => {
    gameStep(step);
    gameText(step === "wait" ? text : "This takes a minute or two. You can leave it running.");
  });

renderSlots();
updateLabels();

// Development: ?load=test-assets/model.glb opens a model served next to the page.
const param = new URLSearchParams(location.search).get("load");
if (param && !/^[a-z]+:/i.test(param)) {
  fetch(param)
    .then((r) => (r.ok ? r.blob() : Promise.reject(new Error(`${param}: ${r.status}`))))
    .then((b) => openFiles([new File([b], param.split("/").pop())]))
    .catch((e) => status(e.message, true));
}

// ---------- lights and keyboard shortcuts ----------
$("neon").onclick = () => {
  const on = !$("neon").classList.contains("on");
  $("neon").classList.toggle("on", on);
  viewer.setNeon(on);
};
$("gameLook").onclick = () => {
  const on = !$("gameLook").classList.contains("on");
  $("gameLook").classList.toggle("on", on);
  viewer.setGameLook(on);
  localStorage.setItem("cs-look", on ? "game" : "file");
};
if (localStorage.getItem("cs-look") === "file") $("gameLook").click();
keepButton("showBones", "cs-bones", true);
keepButton("showGame", "cs-skeleton", false);
keepButton("neon", "cs-neon", true);
const settings = settingsWindow({ host, viewer, targets: TARGETS, status });
state.settings = settings;
const helpBox = $("helpBox");
$("help").onclick = () => helpBox.classList.toggle("open");
helpBox.onclick = (e) => e.target === helpBox && helpBox.classList.remove("open");
const clickIf = (id) => !$(id).disabled && $(id).click();
window.addEventListener("keydown", (e) => {
  const typing = /^(INPUT|SELECT|TEXTAREA)$/.test(e.target.tagName);
  if (e.ctrlKey && !e.altKey && e.key.toLowerCase() === "z" && !typing && !gameBox.classList.contains("open") && !settings.shown) {
    e.preventDefault();
    return rigger.shown ? rigger.undo() : textures.shown ? textures.undo() : undo();
  }
  if (e.ctrlKey || e.altKey || e.metaKey) return;
  if (gameBox.classList.contains("open")) return e.key === "Escape" ? $("gameClose").click() : undefined;
  if (settings.shown) return e.key === "Escape" || (e.key === "," && !typing) ? settings.close() : undefined;
  if (typing) return;
  const k = e.key.length === 1 ? e.key.toLowerCase() : e.key;
  if (k === "r" || (k === "Enter" && rigger.shown)) return rigger.shown ? rigger.go() : clickIf("rigModel");
  if (rigger.shown && !"?hofltx".includes(k) && !helpBox.classList.contains("open")) return k === "Escape" ? rigger.close() : undefined;
  const views = { 1: "original", 2: "both", 3: "fitted" };
  if (k === "Escape") return helpBox.classList.contains("open") ? helpBox.classList.remove("open") : anims.shown ? showAnims(false) : textures.shown ? textures.close() : physicsUI.shown ? physicsUI.close() : faceUI.shown ? faceUI.close() : fpUI.shown ? fpUI.close() : setPlacing(false);
  if (k === "?" || k === "h" || (k === "/" && e.shiftKey)) return helpBox.classList.toggle("open");
  if (k === "," && !helpBox.classList.contains("open")) return settings.open();
  if (k === "o") return $("fileInput").click();
  if (views[k]) return $("viewMode").querySelector(`[data-mode="${views[k]}"]`).click();
  if (k === " ") {
    e.preventDefault();
    return clickIf("motion");
  }
  if (k === "a") return clickIf("loadAnim");
  if (k === "b") return clickIf("showBones");
  if (k === "j") return clickIf("place");
  if (k === "c") return clickIf("follow");
  if (k === "g") return clickIf("showGame");
  if (k === "l") return clickIf("neon");
  if (k === "x") return clickIf("fixTextures");
  if (k === "p") return clickIf("physBtn");
  if (k === "v") return clickIf("faceBtn");
  if (k === "k") return clickIf("fpBtn");
  if (k === "t") return clickIf("gameLook");
  if (k === "f") return viewer.frame();
  if (k === "e") return clickIf("export");
  if (k === "i") return clickIf("game");
});
updateSteps();
