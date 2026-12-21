// Loading a dropped model (FBX, glTF, GLB, VRM, .blend; the other formats are in formats.js) with its textures, and describing what's in it.
import * as THREE from "three";
import { FBXLoader } from "three/addons/loaders/FBXLoader.js";
import { GLTFLoader } from "three/addons/loaders/GLTFLoader.js";
import { plainParts } from "./look.js";
import { OTHER_EXT, readOther } from "./formats.js";
import { TGALoader } from "three/addons/loaders/TGALoader.js";

export const MODEL_EXT = /\.(fbx|glb|gltf|vrm|obj|dae|stl|ply|3ds|usdz)$/i;
export const FORMATS = ".fbx, .glb, .obj, .blend or other 3D model"; // for messages
const baseName = (url) => {
  const name = String(url).split("?")[0].split(/[\\/]/).pop() || "";
  try {
    return decodeURIComponent(name).toLowerCase();
  } catch {
    return name.toLowerCase(); // a name with a % of its own
  }
};

// files: File[] dropped or opened together. The first model file is the model; the rest are its textures
// and buffers. In the desktop app the files beside the model on disk are found too.
export async function loadFiles(files, host) {
  const main = files.find((f) => MODEL_EXT.test(f.name)) || files.find((f) => /\.blend$/i.test(f.name));
  if (!main) throw new Error(`Drop an ${FORMATS}.`);
  const ext = main.name.split(".").pop().toLowerCase();

  const resources = new Map();
  const beside = []; // the same files with where they are, for formats.js
  const blobs = [];
  let path = "";
  if (host && host.pathForFile) {
    path = host.pathForFile(main);
    if (path)
      for (const r of await host.listResources(path)) {
        if (!resources.has(r.name.toLowerCase())) resources.set(r.name.toLowerCase(), r.url);
        beside.push({ name: r.name, path: r.path || r.name, url: r.url });
      }
  }
  for (const f of files) {
    if (f === main) continue;
    const url = URL.createObjectURL(f);
    blobs.push(url);
    resources.set(f.name.toLowerCase(), url);
    beside.unshift({ name: f.name, path: f.name, url });
  }

  const missing = new Set();
  const manager = new THREE.LoadingManager();
  manager.setURLModifier((url) => {
    if (/^(blob:|data:)/.test(url)) return url;
    return resources.get(baseName(url)) || url;
  });
  manager.addHandler(/\.tga$/i, new TGALoader(manager));
  let pending = false;
  manager.onStart = () => (pending = true);
  manager.onError = (url) => missing.add(baseName(url) || String(url));
  const idle = new Promise((resolve) => (manager.onLoad = resolve));

  let root;
  let animations = [];
  let notes = [];
  let finish = null;
  try {
    let buffer;
    if (ext === "blend") {
      if (!host?.openBlend || !path) throw new Error("opening .blend files needs the desktop app");
      const made = await host.openBlend(path);
      if (made.error) throw new Error(made.error);
      if (made.canceled) throw new Error("it needs Blender");
      buffer = new Uint8Array(made.bytes).buffer;
    } else buffer = await main.arrayBuffer();
    if (OTHER_EXT.test(main.name)) {
      ({ root, animations, notes, finish } = await readOther(ext, buffer, { name: main.name, files: beside, manager, missing }));
    } else if (ext === "fbx") {
      root = new FBXLoader(manager).parse(buffer, "");
      animations = root.animations || [];
    } else {
      const data = ext === "gltf" ? new TextDecoder().decode(buffer) : buffer;
      const gltf = await new GLTFLoader(manager).parseAsync(data, "");
      root = gltf.scene || gltf.scenes[0];
      animations = gltf.animations || [];
      // VRM declares the role of each joint by glTF node index, even on rigs with opaque names.
      const json = gltf.parser.json;
      const extensions = json.extensions;
      const roles = new Map();
      for (const [role, joint] of Object.entries(extensions?.VRMC_vrm?.humanoid?.humanBones || {}))
        if (Number.isInteger(joint?.node)) roles.set(joint.node, role);
      for (const joint of extensions?.VRM?.humanoid?.humanBones || [])
        if (Number.isInteger(joint?.node) && joint.bone && !roles.has(joint.node)) roles.set(joint.node, joint.bone);

      // VRM 1.0 VRMC_springBone and VRM 0.x secondaryAnimation spring bone chains.
      const springs = new Map();
      const vrm1Springs = extensions?.VRMC_springBone?.springs || [];
      for (const sp of vrm1Springs) {
        const joints = sp.joints || [];
        for (let ji = 0; ji < joints.length; ji++) {
          const j = joints[ji];
          if (!Number.isInteger(j?.node)) continue;
          // Skip terminal leaf nodes (last joint of a multi-joint chain has no child to swing).
          if (joints.length > 1 && ji === joints.length - 1) continue;
          springs.set(j.node, {
            groupName: sp.name || "",
            stiffness: Number.isFinite(j.stiffness) ? Math.max(4, Math.min(40, j.stiffness * 18)) : 12,
            damping: Number.isFinite(j.dragForce) ? Math.max(0.1, Math.min(0.95, j.dragForce)) : 0.35,
            gravity: Number.isFinite(j.gravityPower) ? Math.max(0, Math.min(2, j.gravityPower)) : 0.5,
          });
        }
      }
      for (const grp of extensions?.VRM?.secondaryAnimation?.boneGroups || []) {
        for (const nodeIdx of grp.bones || []) {
          if (!Number.isInteger(nodeIdx) || springs.has(nodeIdx)) continue;
          springs.set(nodeIdx, {
            groupName: grp.comment || "",
            stiffness: Number.isFinite(grp.stiffiness) ? Math.max(4, Math.min(40, grp.stiffiness * 18)) : 12,
            damping: Number.isFinite(grp.dragForce) ? Math.max(0.1, Math.min(0.95, grp.dragForce)) : 0.35,
            gravity: Number.isFinite(grp.gravityPower) ? Math.max(0, Math.min(2, grp.gravityPower)) : 0.5,
          });
        }
      }

      // VRM 1.0 expressions and VRM 0.x blendShapeMaster -> map expression name to morph target names.
      const vrmExpressions = {};
      const morphNameOf = (meshIdx, morphIdx) => {
        const mDef = json.meshes?.[meshIdx];
        return mDef?.extras?.targetNames?.[morphIdx] || mDef?.primitives?.[0]?.extras?.targetNames?.[morphIdx] || null;
      };
      const addExprBinding = (exprName, meshIdx, morphIdx, weight = 1) => {
        const morphName = morphNameOf(meshIdx, morphIdx);
        if (!morphName) return;
        if (!vrmExpressions[exprName]) vrmExpressions[exprName] = [];
        vrmExpressions[exprName].push({ morphName, weight });
      };
      for (const [exprName, expr] of Object.entries(extensions?.VRMC_vrm?.expressions?.preset || {})) {
        for (const bind of expr?.morphTargetBinds || []) {
          const meshIdx = json.nodes?.[bind.node]?.mesh;
          if (Number.isInteger(meshIdx) && Number.isInteger(bind.index)) {
            addExprBinding(exprName, meshIdx, bind.index, bind.weight ?? 1);
          }
        }
      }
      for (const grp of extensions?.VRM?.blendShapeMaster?.blendShapeGroups || []) {
        const exprName = grp.presetName && grp.presetName !== "unknown" ? grp.presetName : grp.name;
        if (!exprName) continue;
        for (const bind of grp.binds || []) {
          if (Number.isInteger(bind.mesh) && Number.isInteger(bind.index)) {
            addExprBinding(exprName, bind.mesh, bind.index, (bind.weight ?? 100) / 100);
          }
        }
      }
      if (Object.keys(vrmExpressions).length) root.userData._vrmExpressions = vrmExpressions;

      // VRM 1.0 VRMC_materials_mtoon and VRM 0.x VRM/MToon shader detection for automatic anime Cel Shading presets.
      const mtoonMats = new Map();
      (json.materials || []).forEach((mDef, mi) => {
        const m1 = mDef?.extensions?.VRMC_materials_mtoon;
        if (m1) mtoonMats.set(mi, Array.isArray(m1.shadeColorFactor) ? m1.shadeColorFactor.slice(0, 3) : null);
      });
      (extensions?.VRM?.materialProperties || []).forEach((mp, mi) => {
        if (typeof mp?.shader === "string" && /mtoon|toon/i.test(mp.shader) && !mtoonMats.has(mi)) {
          const sc = mp?.vectorProperties?._ShadeColor;
          mtoonMats.set(mi, Array.isArray(sc) ? sc.slice(0, 3) : null);
        }
      });

      if (roles.size || springs.size || mtoonMats.size) root.traverse((node) => {
        const assoc = gltf.parser.associations.get(node);
        const nodeIdx = assoc?.nodes;
        if (roles.has(nodeIdx)) node.vrmHumanoidRole = roles.get(nodeIdx);
        if (springs.has(nodeIdx)) node.vrmSpringBone = springs.get(nodeIdx);
        if (mtoonMats.size && node.isMesh && node.material) {
          for (const mat of [].concat(node.material)) {
            const mi = gltf.parser.associations.get(mat)?.materials;
            if (mtoonMats.has(mi)) {
              mat.userData = { ...(mat.userData || {}), vrmMToon: true };
              const shade = mtoonMats.get(mi);
              if (shade) mat.userData.vrmShadeColor = shade;
            }
          }
        }
      });
    }
  } catch (e) {
    const msg = String(e && e.message ? e.message : e);
    if (/FBX version not supported/i.test(msg)) throw new Error("This FBX is too old: export it again as FBX 2014 or newer.");
    if (/ASCII|binary/i.test(msg) && ext === "fbx") throw new Error(`This FBX couldn't be read (${msg}).`);
    if (OTHER_EXT.test(main.name) && e?.name !== "Error") throw new Error(`Couldn't read ${main.name}: it's damaged, or isn't really a .${ext} file.`);
    throw new Error(`Couldn't read ${main.name}: ${msg}`);
  }
  if (pending) await Promise.race([idle, new Promise((r) => setTimeout(r, 30000))]);
  if (finish) await finish();
  setTimeout(() => blobs.forEach((u) => URL.revokeObjectURL(u)), 60000);
  return { root, animations, path, fileName: main.name, format: ext.toUpperCase(), size: main.size, missing: [...missing], notes, vrmExpressions: root.userData?._vrmExpressions || {} };
}

// The looks of a model's meshes: how many materials, which images, and the parts without a colour of their own.
export function describeLooks(meshes) {
  const textures = new Map(), materials = new Set();
  for (const m of meshes)
    for (const mat of [].concat(m.material)) {
      if (!mat) continue;
      materials.add(mat.uuid);
      for (const key of ["map", "normalMap", "roughnessMap", "metalnessMap", "emissiveMap", "alphaMap", "specularMap", "aoMap", "bumpMap"]) {
        const t = mat[key], img = t && t.image;
        if (img && img.width) textures.set(t.uuid, { w: img.width, h: img.height, name: t.name || key });
      }
    }
  return { textures: [...textures.values()], materials: materials.size, plain: plainParts(meshes) };
}

// Everything the importer needs to know about a loaded model.
export function describeSource(loaded) {
  const root = loaded.root;
  const drop = [];
  root.traverse((o) => (o.isLight || o.isCamera) && drop.push(o));
  drop.forEach((o) => o.parent && o.parent.remove(o));
  const norm = new THREE.Group();
  norm.add(root);
  norm.updateMatrixWorld(true);

  const meshes = [];
  root.traverse((o) => o.isMesh && o.geometry && o.geometry.attributes.position && meshes.push(o));
  const boneSet = new Set();
  root.traverse((o) => o.isBone && boneSet.add(o));
  for (const m of meshes) if (m.isSkinnedMesh) m.skeleton.bones.forEach((b) => b && boneSet.add(b));
  const bones = [];
  root.traverse((o) => boneSet.has(o) && bones.push(o));
  for (const b of boneSet) if (!bones.includes(b)) bones.push(b);
  const index = new Map(bones.map((b, i) => [b, i]));
  const parent = bones.map((b) => {
    let p = b.parent;
    while (p && !index.has(p)) p = p.parent;
    return p ? index.get(p) : -1;
  });
  const depth = parent.map((_, i) => {
    let d = 0;
    for (let p = parent[i]; p >= 0; p = parent[p]) d++;
    return d;
  });
  const weight = new Float64Array(bones.length);
  let unweighted = 0;
  let maxInfluences = 0;
  let vertices = 0;
  let triangles = 0;
  let morphs = 0;
  for (const m of meshes) {
    const g = m.geometry;
    vertices += g.attributes.position.count;
    triangles += (g.index ? g.index.count : g.attributes.position.count) / 3;
    if (g.morphAttributes && Object.keys(g.morphAttributes).length) morphs++;
    if (!m.isSkinnedMesh) continue;
    const SI = g.attributes.skinIndex;
    const SW = g.attributes.skinWeight;
    for (let v = 0; v < SW.count; v++) {
      let used = 0;
      let sum = 0;
      for (let c = 0; c < 4; c++) {
        const w = SW.getComponent(v, c);
        if (!w) continue;
        used++;
        sum += w;
        const i = index.get(m.skeleton.bones[SI.getComponent(v, c)]);
        if (i !== undefined) weight[i] += w;
      }
      if (sum <= 1e-8) unweighted++;
      if (used > maxInfluences) maxInfluences = used;
    }
  }
  const children = bones.map(() => []);
  parent.forEach((p, i) => p >= 0 && children[p].push(i));

  const springBones = bones
    .map((b, i) => (b.vrmSpringBone ? { boneIndex: i, name: b.name || `bone ${i}`, ...b.vrmSpringBone } : null))
    .filter(Boolean);

  return {
    name: loaded.fileName.replace(/\.[^.]+$/, ""),
    fileName: loaded.fileName,
    path: loaded.path || "",
    format: loaded.format,
    size: loaded.size,
    missing: loaded.missing,
    animations: loaded.animations,
    notes: loaded.notes?.length ? loaded.notes : undefined,
    springBones,
    vrmExpressions: loaded.vrmExpressions || {},
    root,
    norm,
    meshes,
    bones,
    parent,
    depth,
    info: bones.map((b, i) => ({ name: b.name || `bone ${i}`, humanoid: b.vrmHumanoidRole, parent: parent[i], depth: depth[i], weight: weight[i], children: children[i] })),
    snapshot: bones.map((b) => ({ p: b.position.clone(), q: b.quaternion.clone(), s: b.scale.clone() })),
    stats: {
      skinned: meshes.filter((m) => m.isSkinnedMesh).length,
      meshes: meshes.length,
      vertices,
      triangles: Math.round(triangles),
      unweighted,
      maxInfluences,
      morphs,
      ...describeLooks(meshes),
    },
  };
}

// What's worth knowing before fitting. level: ok | info | warn | error.
export function checkSource(src, target) {
  const s = src.stats;
  const out = [];
  const mb = (src.size / 1048576).toFixed(1);
  out.push({ level: "info", text: `${src.format}, ${mb} MB, ${s.meshes} mesh${s.meshes === 1 ? "" : "es"}, ${s.materials} material${s.materials === 1 ? "" : "s"}` });
  if (!s.meshes) out.push({ level: "error", text: "There's no mesh in this file" });
  if (!src.bones.length) out.push({ level: "warn", text: "No skeleton yet: press Rig model to give it one" });
  else if (src.rigged) out.push({ level: "ok", text: `Rigged here: ${src.bones.length} bones. The hands have no finger bones` });
  else if (!s.skinned) out.push({ level: "warn", text: `${src.bones.length} bones but no skin weights: meshes will move stiffly with their bone` });
  else out.push({ level: "ok", text: `Rigged: ${src.bones.length} bones, up to ${s.maxInfluences} bone weight${s.maxInfluences === 1 ? "" : "s"} per vertex` });
  const ref = target.triangles ? ` (${target.kind === "female" ? "Lucia" : "Jason"}: ${(target.triangles / 1000).toFixed(0)}k)` : "";
  const tri = `${s.vertices.toLocaleString()} vertices, ${s.triangles.toLocaleString()} triangles${ref}`;
  out.push({ level: s.triangles > 200000 ? "warn" : "ok", text: s.triangles > 200000 ? `Heavy: ${tri}` : tri });
  if (s.unweighted) out.push({ level: "warn", text: `${s.unweighted.toLocaleString()} vertices have no bone weights` });
  if (s.textures.length) {
    const big = s.textures.reduce((a, t) => Math.max(a, t.w, t.h), 0);
    out.push({ level: big > 4096 ? "warn" : "ok", text: `${s.textures.length} texture${s.textures.length === 1 ? "" : "s"}, largest ${big} px${big > 4096 ? ": the game's are 4096 at most" : ""}` });
  } else out.push({ level: "warn", text: "No textures loaded. If you have its images, drop them here or press Fix textures" });
  if (s.plain.part > 0.02)
    out.push({ level: "warn", text: `${Math.round(s.plain.part * 100)}% of the model has a blank white image for its colour (${s.plain.names.slice(0, 4).join(", ")}${s.plain.names.length > 4 ? "…" : ""}), so it will be white in the game too. ${src.format === "BLEND" ? "Its colours are made inside Blender: press Fix textures." : "Its real colours weren't exported. If you have its images or its .blend file, press Fix textures."}` });
  if (src.missing.length)
    out.push({ level: "warn", text: `Missing texture${src.missing.length === 1 ? "" : "s"}: ${src.missing.slice(0, 6).join(", ")}${src.missing.length > 6 ? "…" : ""}. If you have them, drop them here.` });
  if (src.notes) out.push(...src.notes);
  if (src.springBones?.length) out.push({ level: "ok", text: `VRM SpringBones detected (${src.springBones.length} joints): open Physics (P) to inspect or tune` });
  if (s.morphs) out.push({ level: "ok", text: `Has blend shapes on ${s.morphs} mesh${s.morphs === 1 ? "" : "es"}: open Face (V) to map for lip-sync & expressions` });
  if (src.animations.length) out.push({ level: "info", text: `${src.animations.length} animation${src.animations.length === 1 ? "" : "s"} in the file (not used)` });
  return out;
}
