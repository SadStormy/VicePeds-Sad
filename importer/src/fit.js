// Fits a rigged model onto a GTA VI skeleton:
//  1. turns it upright, facing +Z with its left side on +X (the game's model space), and sizes it in metres;
//  2. poses its limbs and fingers into the game's rest pose (an A-pose), using its own skinning;
//  3. moves the game skeleton's joints onto the model's joints, keeping the game's bone orientations,
//     so game animations (which turn bones) drive it the way they drive the game's own characters;
//  4. moves the skin weights from the model's bones onto the game's bones.
import * as THREE from "three";
import { SLOTS, SLOT } from "./bonemap.js";
import { rest } from "./skeleton.js";
import { isMissing, placeJoints, splitsFor, split, toShare } from "./placing.js";
import { serializePhysics } from "./physics.js";
import { resolveMaterialPreset, serializeMaterials, summarizeCharacterMaterials } from "./materialpresets.js";
import { FACIAL_BONE_TARGETS, serializeFacial, synthesizeFacialRig } from "./facemap.js";

const SPINE = ["SKEL_Spine_Root", "SKEL_Spine0", "SKEL_Spine1", "SKEL_Spine2", "SKEL_Spine3", "SKEL_Spine4", "SKEL_Spine5", "SKEL_Spine6"];
const NECK = ["SKEL_Neck0", "SKEL_Neck1", "SKEL_Neck2", "SKEL_Head"];
const FINGER_KEYS = ["thumb", "index", "middle", "ring", "pinky"];
const UNITS = [
  [1, "metres"],
  [0.01, "centimetres"],
  [0.001, "millimetres"],
  [0.0254, "inches"],
  [0.1, "decimetres"],
];

export class FitError extends Error {}

// Undoes any earlier fit: the model's bones back to how they loaded, no extra transform on top.
export function resetSource(src) {
  src.bones.forEach((b, i) => {
    const s = src.snapshot[i];
    b.position.copy(s.p);
    b.quaternion.copy(s.q);
    b.scale.copy(s.s);
  });
  src.norm.position.set(0, 0, 0);
  src.norm.quaternion.identity();
  src.norm.scale.setScalar(1);
  src.norm.updateMatrixWorld(true);
}

// A mesh's vertices and normals as drawn right now, in world space (plus transformed morph target deltas when withMorphs=true).
export function bakeMesh(mesh, withNormals, withMorphs = false) {
  mesh.updateMatrixWorld(true);
  const g = mesh.geometry;
  const P = g.attributes.position;
  const N = withNormals ? g.attributes.normal : null;
  const n = P.count;
  const pos = new Float32Array(n * 3);
  const nrm = N ? new Float32Array(n * 3) : null;
  const zero = new Uint8Array(n);
  const srcMorphPos = withMorphs && g.morphAttributes?.position?.length ? g.morphAttributes.position : null;
  const srcMorphNrm = withMorphs && g.morphAttributes?.normal?.length ? g.morphAttributes.normal : null;
  const morphPos = srcMorphPos ? srcMorphPos.map(() => new Float32Array(n * 3)) : null;
  const morphNrm = srcMorphNrm ? srcMorphNrm.map(() => new Float32Array(n * 3)) : null;
  const v = new THREE.Vector3();
  const nm = new THREE.Matrix3();
  const lm = new THREE.Matrix3();
  if (!mesh.isSkinnedMesh) {
    nm.getNormalMatrix(mesh.matrixWorld);
    lm.setFromMatrix4(mesh.matrixWorld);
    for (let i = 0; i < n; i++) {
      v.fromBufferAttribute(P, i).applyMatrix4(mesh.matrixWorld).toArray(pos, i * 3);
      if (N) v.fromBufferAttribute(N, i).applyMatrix3(nm).normalize().toArray(nrm, i * 3);
      if (srcMorphPos) {
        for (let t = 0; t < srcMorphPos.length; t++) {
          v.fromBufferAttribute(srcMorphPos[t], i).applyMatrix3(lm).toArray(morphPos[t], i * 3);
        }
      }
      if (srcMorphNrm) {
        for (let t = 0; t < srcMorphNrm.length; t++) {
          v.fromBufferAttribute(srcMorphNrm[t], i).applyMatrix3(nm).toArray(morphNrm[t], i * 3);
        }
      }
    }
    return { pos, nrm, zero, morphPos, morphNrm };
  }
  const sk = mesh.skeleton;
  const B = sk.bones.map((b, i) => new THREE.Matrix4().multiplyMatrices(b ? b.matrixWorld : new THREE.Matrix4(), sk.boneInverses[i]).elements);
  const pre = mesh.bindMatrix;
  const post = new THREE.Matrix4().multiplyMatrices(mesh.matrixWorld, mesh.bindMatrixInverse);
  const SI = g.attributes.skinIndex;
  const SW = g.attributes.skinWeight;
  const e = new Float32Array(16);
  const m = new THREE.Matrix4();
  for (let i = 0; i < n; i++) {
    e.fill(0);
    let total = 0;
    for (let c = 0; c < 4; c++) {
      const w = SW.getComponent(i, c);
      if (!w) continue;
      const be = B[SI.getComponent(i, c)];
      if (!be) continue;
      for (let k = 0; k < 16; k++) e[k] += w * be[k];
      total += w;
    }
    if (total <= 1e-8) {
      zero[i] = 1;
      m.identity();
    } else {
      for (let k = 0; k < 16; k++) e[k] /= total;
      m.fromArray(e);
    }
    m.premultiply(post).multiply(pre);
    v.fromBufferAttribute(P, i).applyMatrix4(m).toArray(pos, i * 3);
    if (N || srcMorphNrm) nm.getNormalMatrix(m);
    if (N) v.fromBufferAttribute(N, i).applyMatrix3(nm).normalize().toArray(nrm, i * 3);
    if (srcMorphPos) {
      lm.setFromMatrix4(m);
      for (let t = 0; t < srcMorphPos.length; t++) {
        v.fromBufferAttribute(srcMorphPos[t], i).applyMatrix3(lm).toArray(morphPos[t], i * 3);
      }
    }
    if (srcMorphNrm) {
      for (let t = 0; t < srcMorphNrm.length; t++) {
        v.fromBufferAttribute(srcMorphNrm[t], i).applyMatrix3(nm).toArray(morphNrm[t], i * 3);
      }
    }
  }
  return { pos, nrm, zero, morphPos, morphNrm };
}

const worldPos = (o) => o.getWorldPosition(new THREE.Vector3());

function pointAlong(pts, f) {
  const lens = [];
  let total = 0;
  for (let i = 1; i < pts.length; i++) {
    const l = pts[i].distanceTo(pts[i - 1]);
    lens.push(l);
    total += l;
  }
  if (total < 1e-9) return pts[0].clone();
  let d = f * total;
  for (let i = 0; i < lens.length; i++) {
    if (d <= lens[i] || i === lens.length - 1) return pts[i].clone().lerp(pts[i + 1], lens[i] > 1e-9 ? Math.min(1, d / lens[i]) : 0);
    d -= lens[i];
  }
  return pts[pts.length - 1].clone();
}

// Blends a vertex across a chain of game bones (spine or neck) by where it sits along the chain.
function chainWeights(p, joints, bones, out, weight) {
  let best = 0;
  let bestT = 0;
  let bestD = Infinity;
  const ab = new THREE.Vector3();
  const ap = new THREE.Vector3();
  for (let k = 0; k < joints.length - 1; k++) {
    ab.subVectors(joints[k + 1], joints[k]);
    ap.subVectors(p, joints[k]);
    const len2 = ab.lengthSq();
    const t = len2 > 1e-12 ? THREE.MathUtils.clamp(ap.dot(ab) / len2, 0, 1) : 0;
    const d = ap.addScaledVector(ab, -t).lengthSq();
    if (d < bestD) {
      bestD = d;
      best = k;
      bestT = t;
    }
  }
  const u = bestT - 0.5;
  if (u >= 0) {
    out.push([bones[best], weight * (1 - u)], [bones[best + 1], weight * u]);
  } else if (best > 0) {
    out.push([bones[best], weight * (1 + u)], [bones[best - 1], weight * -u]);
  } else out.push([bones[best], weight]);
}

function toStandard(m, materialOverrides, meshName = "") {
  if (!m) return new THREE.MeshStandardMaterial({ color: 0xbbbbbb, roughness: 0.8 });
  let s;
  if (m.isMeshStandardMaterial) {
    s = m.clone();
  } else {
    const shin = typeof m.shininess === "number" ? m.shininess : 20;
    s = new THREE.MeshStandardMaterial({
      name: m.name,
      color: m.color ? m.color.clone() : new THREE.Color(1, 1, 1),
      map: m.map || null,
      normalMap: m.normalMap || null,
      roughnessMap: m.roughnessMap || null,
      metalnessMap: m.metalnessMap || null,
      aoMap: m.aoMap || null,
      alphaMap: m.alphaMap || null,
      emissive: m.emissive ? m.emissive.clone() : new THREE.Color(0, 0, 0),
      emissiveMap: m.emissiveMap || null,
      emissiveIntensity: m.emissiveIntensity ?? 1,
      transparent: !!m.transparent,
      opacity: m.opacity ?? 1,
      alphaTest: m.alphaTest || 0,
      side: m.side ?? THREE.FrontSide,
      vertexColors: !!m.vertexColors,
      roughness: THREE.MathUtils.clamp(1 - Math.sqrt(shin / 100) * 0.7, 0.25, 0.95),
      metalness: 0,
    });
    if (m.normalScale && s.normalMap) s.normalScale.copy(m.normalScale);
  }
  const key = m.name || meshName;
  const ov = materialOverrides?.get?.(key) || materialOverrides?.get?.(m.name);
  const res = resolveMaterialPreset(m, ov, [meshName]);
  if (ov) {
    s.roughness = res.roughness;
    s.metalness = res.metalness;
    if (res.emissive > 0.01) {
      const ec = res.emissiveColor || [1, 1, 1];
      s.emissive.setRGB(ec[0], ec[1], ec[2]);
      s.emissiveIntensity = res.emissive;
    }
    if (res.alphaMode === "MASK") {
      s.alphaTest = res.alphaCutoff ?? 0.5;
      s.transparent = false;
      s.opacity = 1;
    } else if (res.alphaMode === "BLEND") {
      s.transparent = true;
      s.opacity = res.opacity ?? 0.5;
    } else {
      s.alphaTest = 0;
      s.transparent = false;
      s.opacity = 1;
    }
  }
  s.userData = { ...(s.userData || {}), vpMaterial: res };
  return s;
}

function copyAttribute(attr) {
  const out = new Float32Array(attr.count * attr.itemSize);
  for (let i = 0; i < attr.count; i++) for (let c = 0; c < attr.itemSize; c++) out[i * attr.itemSize + c] = attr.getComponent(i, c);
  return new THREE.BufferAttribute(out, attr.itemSize);
}

// src: what describeSource() returned. map: Map slotId -> source bone index. target: a game skeleton.
// options.heightMode: "model" (keep the model's own height), "target" (the game character's), "custom" (options.height).
// options.placed: Map slotId -> where the user put that joint (see placing.js), or null for "wherever looks right".
// options.physics: dynamic bone mappings from physics.js; options.materials: preset overrides; options.facial: facemap.js state.
export function fit(src, map, target, options = {}) {
  const report = [];
  const placed = options.placed || new Map();
  const missing = SLOTS.filter((s) => isMissing(s, map, placed)).map((s) => `${s.group} ${s.label.toLowerCase()}`);
  if (missing.length) throw new FitError(`Map these bones first: ${missing.join(", ")}.`);

  const holder = src.norm.parent;
  if (holder) holder.remove(src.norm);
  try {
    resetSource(src);
    const bone = (slot) => src.bones[map.get(slot)];
    const J = (slot) => worldPos(bone(slot));

    // Saved manual mappings can assign both slots to the ankle. That collapses
    // the toe segment and also routes the foot's skin weights to the toe.
    for (const side of ["L", "R"]) {
      const foot = side + ".foot", toe = side + ".toe";
      if (map.has(toe) && map.has(foot) && J(foot).distanceToSquared(J(toe)) < 1e-12) {
        throw new FitError((side === "L" ? "Left" : "Right") +
          " foot and toes share a joint position. Map the toes to a separate toe bone or clear the optional Toes slot.");
      }
    }

    // 1. Upright, facing +Z, left side on +X.
    const up = J("head").sub(J("hips"));
    let left = J("L.upperArm").sub(J("R.upperArm"));
    if (left.lengthSq() < 1e-10) left = J("L.thigh").sub(J("R.thigh"));
    if (up.lengthSq() < 1e-10 || left.lengthSq() < 1e-10) throw new FitError("The hips, head, arms or legs are mapped to bones in the same place.");
    up.normalize();
    left.addScaledVector(up, -left.dot(up)).normalize();
    const fwd = new THREE.Vector3().crossVectors(left, up);
    const turn = new THREE.Matrix4().makeBasis(left, up, fwd).transpose();
    // Models are exported along the axes (Y-up or Z-up, facing an axis), and a character's own posture
    // leans a little, so snap the turn to whole right angles when it's close to one.
    const e = turn.elements;
    const snapped = new THREE.Matrix4();
    const se = snapped.elements;
    const used = new Set();
    let snappable = true;
    for (let c = 0; c < 3; c++) {
      const col = [e[c * 4], e[c * 4 + 1], e[c * 4 + 2]];
      const k = [0, 1, 2].reduce((a, b) => (Math.abs(col[b]) > Math.abs(col[a]) ? b : a), 0);
      if (Math.abs(col[k]) < 0.8 || used.has(k)) snappable = false;
      used.add(k);
      for (let r = 0; r < 3; r++) se[c * 4 + r] = r === k ? Math.sign(col[k]) : 0;
    }
    if (snappable && snapped.determinant() > 0) turn.copy(snapped);
    const qR = new THREE.Quaternion().setFromRotationMatrix(turn);
    const turned = (2 * Math.acos(Math.min(1, Math.abs(qR.w))) * 180) / Math.PI;
    if (turned > 1) report.push({ level: "info", text: `Turned ${turned.toFixed(0)}° so it stands up and faces forward` });
    if (map.has("L.foot") && map.has("L.toe")) {
      const toe = J("L.toe").sub(J("L.foot")).applyQuaternion(qR);
      if (toe.z < -0.2 * toe.length())
        report.push({ level: "warn", text: "The toes point backwards: left and right look swapped in the bone mapping" });
    }

    // 2. Size: the model's height, from its vertices.
    src.norm.quaternion.copy(qR);
    src.norm.updateMatrixWorld(true);
    let minY = Infinity;
    let maxY = -Infinity;
    let wide = 0;
    const middle = J("hips").x;
    for (const mesh of src.meshes) {
      const { pos } = bakeMesh(mesh, false);
      for (let i = 1; i < pos.length; i += 3) {
        wide = Math.max(wide, Math.abs(pos[i - 1] - middle));
        if (pos[i] < minY) minY = pos[i];
        if (pos[i] > maxY) maxY = pos[i];
      }
    }
    const rawHeight = maxY - minY;
    if (!(rawHeight > 0)) throw new FitError("The model has no vertices.");
    let unit = UNITS[0];
    if (!(rawHeight >= 0.5 && rawHeight <= 3))
      unit = UNITS.reduce((best, u) =>
        Math.abs(Math.log((rawHeight * u[0]) / 1.75)) < Math.abs(Math.log((rawHeight * best[0]) / 1.75)) ? u : best, UNITS[0]);
    let k = unit[0];
    if (options.heightMode === "target") k = target.height / rawHeight;
    else if (options.heightMode === "custom" && options.height > 0) k = options.height / rawHeight;
    const height = rawHeight * k;
    if (unit[0] !== 1) report.push({ level: "info", text: `Units look like ${unit[1]}: scaled by ${unit[0]}` });
    report.push({ level: "info", text: `Height ${height.toFixed(2)} m (the game's ${target.kind} skeleton is ${target.height.toFixed(2)} m)` });
    if (height < 1.2 || height > 2.4) report.push({ level: "warn", text: `${height.toFixed(2)} m is an unusual height for a character. If that's right, keep "Collision that fits the model" on when you install` });

    const R0 = rest(target);
    const gi = (name) => R0.index.get(name);
    const gp = (name) => R0.pos[gi(name)];
    const hipsR = J("hips").applyQuaternion(qR);
    src.norm.scale.setScalar(k);
    src.norm.position.set(-k * hipsR.x, target.feetY - k * minY, gp("SKEL_ROOT").z - k * hipsR.z);
    src.norm.updateMatrixWorld(true);

    // 3. Pose the limbs and fingers into the game's rest pose.
    const aims = [];
    for (const s of ["L", "R"]) {
      // A joint the model has no bone for is passed over: the upper arm then points at the hand.
      for (const limb of [["clavicle", "upperArm", "forearm", "hand", map.has(`${s}.middle1`) ? "middle1" : "index1"], ["thigh", "calf", "foot", "toe"]]) {
        const has = limb.map((j) => `${s}.${j}`).filter((j) => map.has(j));
        for (let n = 0; n + 1 < has.length; n++) aims.push([has[n], has[n + 1]]);
      }
      FINGER_KEYS.forEach((f, fi) => {
        const joints = fi === 0 ? [1, 2, 3] : [0, 1, 2, 3];
        for (let n = 0; n + 1 < joints.length; n++) aims.push([`${s}.${f}${joints[n]}`, `${s}.${f}${joints[n + 1]}`]);
      });
    }
    const armTurn = [];
    const isAncestor = (a, b) => {
      for (let p = b.parent; p; p = p.parent) if (p === a) return true;
      return false;
    };
    for (const [a, b] of aims) {
      if (!map.has(a) || !map.has(b)) continue;
      const A = bone(a);
      const Bb = bone(b);
      if (!isAncestor(A, Bb)) continue;
      const ds = worldPos(Bb).sub(worldPos(A));
      const dt = gp(SLOT.get(b).game).clone().sub(gp(SLOT.get(a).game));
      if (ds.lengthSq() < 1e-12 || dt.lengthSq() < 1e-12) continue;
      const q = new THREE.Quaternion().setFromUnitVectors(ds.normalize(), dt.normalize());
      const wq = A.getWorldQuaternion(new THREE.Quaternion());
      const pq = A.parent.getWorldQuaternion(new THREE.Quaternion());
      A.quaternion.copy(pq.invert().multiply(q.multiply(wq)));
      A.updateMatrixWorld(true);
      if (a.endsWith(".upperArm")) armTurn.push(THREE.MathUtils.radToDeg(ds.angleTo(dt)));
    }
    // Posing the legs lifts the feet a little: stand the soles back on the game's floor level.
    let posedMin = Infinity;
    for (const mesh of src.meshes) {
      const { pos } = bakeMesh(mesh, false);
      for (let i = 1; i < pos.length; i += 3) if (pos[i] < posedMin) posedMin = pos[i];
    }
    if (isFinite(posedMin)) {
      src.norm.position.y += target.feetY - posedMin;
      src.norm.updateMatrixWorld(true);
    }
    if (armTurn.length) {
      const deg = Math.max(...armTurn);
      if (deg > 8) report.push({ level: "info", text: `Arms posed ${deg.toFixed(0)}° into the game's A-pose` });
    }

    // 4. Where the game skeleton's joints go.
    const hips = map.get("hips");
    const head = map.get("head");
    // A model without a neck bone, whose neck is placed by hand: its spine runs up to the head.
    const neck = map.get("neck") ?? head;
    const pathUp = (from, to) => {
      // Bones from `from` (inclusive) up to `to` (exclusive), or null if `to` isn't above `from`.
      const out = [];
      for (let i = from; i >= 0; i = src.parent[i]) {
        if (i === to) return out;
        out.push(i);
      }
      return null;
    };
    // The spine runs from the neck down to where it meets the hips: the hips bone itself in most rigs, or
    // the bone both hang from in GTA-style rigs, where the pelvis and the spine are side by side.
    const aboveHips = new Set();
    for (let i = hips; i >= 0; i = src.parent[i]) aboveHips.add(i);
    let spineBase = -1;
    for (let i = src.parent[neck]; i >= 0; i = src.parent[i])
      if (aboveHips.has(i)) {
        spineBase = i;
        break;
      }
    if (spineBase < 0) throw new FitError("The neck bone and the hips bone aren't in the same skeleton.");
    const spineUp = pathUp(src.parent[neck], spineBase);
    const neckUp = neck === head ? [] : pathUp(src.parent[head], neck);
    if (!neckUp) throw new FitError("The head bone isn't below the neck bone in the model's hierarchy.");
    const spineChain = spineUp.reverse();
    const neckChain = neck === head ? [] : [neck, ...neckUp.reverse()];
    const Jb = (i) => worldPos(src.bones[i]);
    const where = new Map([...map].map(([slot, i]) => [slot, Jb(i)]));
    const legScale = (where.get("hips").y - target.feetY) / Math.max(0.1, gp("SKEL_Pelvis").y - target.feetY);
    const lastSpine = spineChain.length ? Jb(spineChain[spineChain.length - 1]) : where.get("hips");
    if (placed.has("neck") && !map.has("neck") && !placed.get("neck")) where.set("neck", lastSpine.clone().lerp(where.get("head"), spineChain.length ? 0.6 : 0.85));
    const added = placeJoints({ where, placed, map, target, R0, height, floor: target.feetY, legScale });
    const moved = [...placed].filter(([id, share]) => share && map.has(id)).length;
    if (moved) report.push({ level: "info", text: `${moved} joint${moved === 1 ? "" : "s"} placed by hand` });
    if (added.length) report.push({ level: "info", text: `${added.length} joint${added.length === 1 ? "" : "s"} added by hand, with the skin past ${added.length === 1 ? "it" : "them"}` });

    const anchors = new Map();
    const setAnchor = (name, p) => R0.index.has(name) && anchors.set(name, p.clone());
    const hipsP = where.get("hips");
    const neckP = where.get("neck");
    ["SKEL_ROOT", "SKEL_Pelvis", "SKEL_Spine_Root"].forEach((n) => setAnchor(n, hipsP));
    const along = (names, pts) => {
      const L = [0];
      for (let i = 1; i < names.length; i++) L.push(L[i - 1] + gp(names[i]).distanceTo(gp(names[i - 1])));
      names.forEach((n, i) => i > 0 && setAnchor(n, pointAlong(pts, L[i] / L[L.length - 1])));
    };
    along(SPINE, [hipsP, ...spineChain.map(Jb), neckP]);
    along(NECK, [neckP, ...neckChain.slice(1).map(Jb), where.get("head")]);
    for (const s of SLOTS) if (!["hips", "neck", "head"].includes(s.id) && where.has(s.id)) setAnchor(s.game, where.get(s.id));
    // Most rigs have no palm bones. Put the game's where they point at their finger as in the game,
    // so the game's hand poses bend the fingers from the right place.
    for (const s of ["L", "R"]) {
      const hand = `SKEL_${s}_Hand`;
      for (let f = 1; f <= 4; f++) {
        const palm = `SKEL_${s}_Finger${f}0`;
        const first = `SKEL_${s}_Finger${f}1`;
        if (anchors.has(palm) || !anchors.has(first) || !anchors.has(hand) || !R0.index.has(palm)) continue;
        const gameReach = gp(first).distanceTo(gp(hand));
        if (gameReach < 1e-4) continue;
        const k = anchors.get(first).distanceTo(anchors.get(hand)) / gameReach;
        setAnchor(palm, anchors.get(first).clone().sub(gp(first).clone().sub(gp(palm)).multiplyScalar(k)));
      }
    }

    // Physics & source facial bones keep their own joint pivots on the fitted GTA VI skeleton.
    const physList = Array.isArray(options.physics) ? options.physics : [];
    const physIndexOf = (p) => (Number.isInteger(p?.sourceIndex) ? p.sourceIndex : p?.srcBone);
    for (const p of physList) {
      const si = physIndexOf(p);
      if (Number.isInteger(si) && si >= 0 && si < src.bones.length && p.gameBone && R0.index.has(p.gameBone)) {
        setAnchor(p.gameBone, Jb(si));
      }
    }
    const faceMap = options.facial || null;
    if (faceMap?.bones) {
      for (const [role, srcIdx] of faceMap.bones) {
        const gameBone = FACIAL_BONE_TARGETS[role];
        if (gameBone && R0.index.has(gameBone) && Number.isInteger(srcIdx) && srcIdx >= 0 && srcIdx < src.bones.length) {
          setAnchor(gameBone, Jb(srcIdx));
        }
      }
    }

    // 5. Build the fitted game skeleton.
    const G = target.bones;
    const children = G.map(() => []);
    G.forEach((b, i) => b.p >= 0 && children[b.p].push(i));
    const anchorAt = G.map((b) => anchors.get(b.n) || null);
    // Bones the model has no match for are scaled by leg length (hips over soles): unlike overall height,
    // that isn't thrown off by a hat or hair.
    const legGame = gp("SKEL_Pelvis").y - target.feetY;
    const legModel = hipsP.y - target.feetY;
    const globalS = legGame > 0.1 && legModel > 0.1 ? legModel / legGame : height / target.height;
    const ratio = G.map((b, i) => {
      if (!anchorAt[i]) return null;
      const found = [];
      const walk = (c) => (anchorAt[c] ? found.push(c) : children[c].forEach(walk));
      children[i].forEach(walk);
      const rs = found
        .map((d) => [R0.pos[d].distanceTo(R0.pos[i]), anchorAt[d].distanceTo(anchorAt[i])])
        .filter(([g]) => g > 0.02)
        .map(([g, n]) => n / g);
      return rs.length ? rs.reduce((a, b) => a + b, 0) / rs.length : null;
    });
    const newPos = new Array(G.length);
    const scaleFor = new Array(G.length);
    const outBones = [];
    const byName = new Map();
    const root = new THREE.Group();
    root.name = src.name || "character";
    G.forEach((b, i) => {
      const t = new THREE.Vector3(...b.t);
      if (anchorAt[i]) {
        if (b.p < 0) t.copy(anchorAt[i]);
        else t.subVectors(anchorAt[i], newPos[b.p]).applyQuaternion(R0.quat[b.p].clone().invert());
        newPos[i] = anchorAt[i].clone();
        scaleFor[i] = ratio[i] ?? globalS;
      } else {
        t.multiplyScalar(b.p < 0 ? globalS : scaleFor[b.p]);
        newPos[i] = b.p < 0 ? t.clone() : t.clone().applyQuaternion(R0.quat[b.p]).add(newPos[b.p]);
        scaleFor[i] = b.p < 0 ? globalS : scaleFor[b.p];
      }
      const B = new THREE.Bone();
      B.name = b.n;
      B.position.copy(t);
      B.quaternion.set(...b.r);
      if (b.s) B.scale.set(...b.s);
      (b.p < 0 ? root : outBones[b.p]).add(B);
      outBones.push(B);
      byName.set(b.n, B);
    });
    root.updateMatrixWorld(true);
    const skeleton = new THREE.Skeleton(outBones);

    // 6. Skin weights: which game bone each model bone's weights go to.
    const gtaRig = src.bones.some((b) => /(^|[:|])SKEL_Spine6$/i.test(b.name)) && src.bones.some((b) => /(^|[:|])SKEL_Neck2$/i.test(b.name));
    // Loaders clean node names the way three.js does (no "." ":" "/" "[]", spaces to "_"), and add "_1", "_2"
    // to a name another node already has; the game has names like GM_U01_C_Pelvis_LB.1.
    const clean = (n) => String(n).split(/[:|]/).pop().replace(/\s/g, "_").replace(/[[\].:/]/g, "").toLowerCase();
    const gameIndex = new Map();
    G.forEach((b, i) => gameIndex.has(clean(b.n)) || gameIndex.set(clean(b.n), i));
    const sourceNames = new Set(src.bones.map((b) => clean(b.name)));
    const exactIndex = (name) => {
      const n = clean(name);
      if (gameIndex.has(n)) return gameIndex.get(n);
      const m = n.match(/^(.*)_\d+$/);
      if (m && gameIndex.has(m[1]) && !sourceNames.has(m[1])) return gameIndex.get(m[1]);
      return undefined;
    };
    const rules = new Array(src.bones.length).fill(null);
    const slotOf = new Map([...map].map(([slot, i]) => [i, slot]));
    const spineSet = new Set(spineChain);
    const neckSet = new Set(neckChain);
    src.bones.forEach((b, i) => {
      const exact = exactIndex(b.name);
      if (gtaRig && exact !== undefined) rules[i] = { g: exact };
      else if (slotOf.has(i) && slotOf.get(i) !== "neck") rules[i] = { g: gi(SLOT.get(slotOf.get(i)).game) };
      else if (neckSet.has(i)) rules[i] = { chain: "neck" };
      else if (spineSet.has(i)) rules[i] = { chain: "spine" };
      else if (exact !== undefined) rules[i] = { g: exact };
    });
    // Route mapped physics bones and source facial bones directly to their dedicated GTA VI target bones.
    let activePhysCount = 0;
    for (const p of physList) {
      const si = physIndexOf(p);
      if (Number.isInteger(si) && si >= 0 && si < src.bones.length && p.gameBone && gi(p.gameBone) !== undefined) {
        rules[si] = { g: gi(p.gameBone) };
        activePhysCount++;
      }
    }
    if (faceMap?.bones) {
      for (const [role, srcIdx] of faceMap.bones) {
        const gameBone = FACIAL_BONE_TARGETS[role];
        if (gameBone && gi(gameBone) !== undefined && Number.isInteger(srcIdx) && srcIdx >= 0 && srcIdx < src.bones.length) {
          rules[srcIdx] = { g: gi(gameBone) };
        }
      }
    }
    if (gtaRig) report.push({ level: "info", text: "Uses the game's own bone names: weights kept bone for bone" });
    else report.push({ level: "info", text: `Spine: ${spineChain.length} model bone${spineChain.length === 1 ? "" : "s"} spread over the game's 7` });
    if (activePhysCount) report.push({ level: "ok", text: `Physics bones: ${activePhysCount} dynamic bone${activePhysCount === 1 ? "" : "s"} mapped to GTA VI secondary bones` });
    const ruleFor = (i) => {
      for (let k = i; k >= 0; k = src.parent[k]) if (rules[k]) return rules[k];
      return { g: gi("SKEL_ROOT") };
    };
    const resolved = src.bones.map((_, i) => ruleFor(i));
    const chains = {
      spine: { joints: SPINE.slice(1).map((n) => newPos[gi(n)]), bones: SPINE.slice(1).map(gi) },
      neck: { joints: NECK.map((n) => newPos[gi(n)]), bones: NECK.map(gi) },
    };
    const splits = splitsFor({ added, where, target, R0, neckFrom: { from: SPINE.slice(1).map(gi), start: lastSpine } });
    const anchorList = [...anchors.keys()].map((n) => ({ g: gi(n), p: newPos[gi(n)] }));
    const nearestAnchor = (p) => anchorList.reduce((a, b) => (b.p.distanceToSquared(p) < a.p.distanceToSquared(p) ? b : a)).g;
    const boneIndex = new Map(src.bones.map((b, i) => [b, i]));
    const ancestorBone = (o) => {
      for (let p = o.parent; p; p = p.parent) if (boneIndex.has(p)) return boneIndex.get(p);
      return -1;
    };

    // 7. The fitted meshes.
    let zeroCount = 0;
    let morphs = 0;
    const meshes = [];
    const p = new THREE.Vector3();
    for (const mesh of src.meshes) {
      const geo = mesh.geometry;
      const hasMorphs = !!(geo.morphAttributes?.position?.length);
      if (hasMorphs) morphs++;
      const baked = bakeMesh(mesh, !!geo.attributes.normal, hasMorphs);
      const n = geo.attributes.position.count;
      const skinIndex = new Uint16Array(n * 4);
      const skinWeight = new Float32Array(n * 4);
      const rigid = mesh.isSkinnedMesh ? -1 : ancestorBone(mesh);
      const rigidCentre = new THREE.Vector3();
      if (!mesh.isSkinnedMesh && rigid < 0) {
        for (let i = 0; i < n; i++) rigidCentre.add(p.fromArray(baked.pos, i * 3));
        rigidCentre.divideScalar(Math.max(1, n));
      }
      const rigidNearest = !mesh.isSkinnedMesh && rigid < 0 ? nearestAnchor(rigidCentre) : -1;
      const SI = geo.attributes.skinIndex;
      const SW = geo.attributes.skinWeight;
      const acc = [];
      for (let v = 0; v < n; v++) {
        p.fromArray(baked.pos, v * 3);
        acc.length = 0;
        const add = (i, w) => {
          const r = resolved[i];
          if (r.chain) chainWeights(p, chains[r.chain].joints, chains[r.chain].bones, acc, w);
          else acc.push([r.g, w]);
        };
        if (mesh.isSkinnedMesh && !baked.zero[v]) {
          for (let c = 0; c < 4; c++) {
            const w = SW.getComponent(v, c);
            if (!w) continue;
            const i = boneIndex.get(mesh.skeleton.bones[SI.getComponent(v, c)]);
            if (i !== undefined) add(i, w);
          }
        } else if (rigid >= 0) add(rigid, 1);
        else if (rigidNearest >= 0) acc.push([rigidNearest, 1]);
        if (!acc.length) {
          zeroCount++;
          acc.push([nearestAnchor(p), 1]);
        }
        // Merge, keep the 4 largest, normalise.
        const merged = new Map();
        for (const [g, w] of acc) merged.set(g, (merged.get(g) || 0) + w);
        if (splits.length) split(merged, p, splits);
        const top = [...merged].filter(([, w]) => w > 0).sort((a, b) => b[1] - a[1]).slice(0, 4);
        const sum = top.reduce((s, [, w]) => s + w, 0) || 1;
        top.forEach(([g, w], c) => {
          skinIndex[v * 4 + c] = g;
          skinWeight[v * 4 + c] = w / sum;
        });
      }
      const out = new THREE.BufferGeometry();
      out.setAttribute("position", new THREE.BufferAttribute(baked.pos, 3));
      if (baked.nrm) out.setAttribute("normal", new THREE.BufferAttribute(baked.nrm, 3));
      for (const name of ["uv", "uv1", "uv2", "color"]) if (geo.attributes[name]) out.setAttribute(name, copyAttribute(geo.attributes[name]));
      if (geo.index) out.setIndex(new THREE.BufferAttribute(geo.index.array.slice(), 1));
      for (const g of geo.groups) out.addGroup(g.start, g.count, g.materialIndex);
      out.setAttribute("skinIndex", new THREE.Uint16BufferAttribute(skinIndex, 4));
      out.setAttribute("skinWeight", new THREE.Float32BufferAttribute(skinWeight, 4));
      if (!baked.nrm) out.computeVertexNormals();
      if (baked.morphPos?.length) {
        out.morphTargetsRelative = true;
        out.morphAttributes.position = baked.morphPos.map((arr) => new THREE.BufferAttribute(arr, 3));
        if (baked.morphNrm?.length) out.morphAttributes.normal = baked.morphNrm.map((arr) => new THREE.BufferAttribute(arr, 3));
      }
      const mats = Array.isArray(mesh.material)
        ? mesh.material.map((m) => toStandard(m, options.materials, mesh.name))
        : toStandard(mesh.material, options.materials, mesh.name);
      const sm = new THREE.SkinnedMesh(out, mats);
      sm.name = mesh.name || "mesh";
      sm.frustumCulled = false;
      if (baked.morphPos?.length && mesh.morphTargetDictionary) {
        sm.morphTargetDictionary = { ...mesh.morphTargetDictionary };
        sm.morphTargetInfluences = new Array(baked.morphPos.length).fill(0);
      }
      sm.bind(skeleton, new THREE.Matrix4());
      root.add(sm);
      meshes.push(sm);
    }

    // 8. Synthesize GTA VI facial bone weights from morph targets when enabled.
    const usedFacialBones = faceMap ? synthesizeFacialRig(root, faceMap, target) : new Set();

    if (zeroCount) report.push({ level: "warn", text: `${zeroCount} vertices had no bone weights: tied to the nearest joint` });
    if (morphs) {
      report.push({
        level: "ok",
        text: usedFacialBones.size
          ? `Blend shapes kept on ${morphs} mesh${morphs === 1 ? "" : "es"} and synthesized onto ${usedFacialBones.size} GTA VI facial bone${usedFacialBones.size === 1 ? "" : "s"}`
          : `Blend shapes preserved on ${morphs} mesh${morphs === 1 ? "" : "es"}`,
      });
    }

    const serializedPhysics = serializePhysics(physList, target);
    const serializedMaterials = serializeMaterials(src, options.materials);
    const materialSummary = Object.keys(serializedMaterials).length ? summarizeCharacterMaterials(serializedMaterials) : null;
    const serializedFacial = serializeFacial(faceMap, usedFacialBones);

    root.userData.characterswap = {
      tool: "VicePeds Importer",
      target: target.kind,
      source: src.fileName,
      height: +height.toFixed(3),
      boneMap: Object.fromEntries([...map].map(([slot, i]) => [slot, src.bones[i].name])),
      ...(placed.size ? { placed: [...placed.keys()] } : {}),
      ...(serializedPhysics.length ? { physics: serializedPhysics } : {}),
      ...(Object.keys(serializedMaterials).length ? { materials: serializedMaterials, materialSummary } : {}),
      ...(serializedFacial ? { facial: serializedFacial } : {}),
    };
    // Where each joint ended up, and how to say a place as a share of the height (for placing by hand).
    const rootZ = gp("SKEL_ROOT").z;
    const joints = new Map([...where].filter(([id]) => R0.index.has(SLOT.get(id).game)));
    const share = (p) => toShare(p, height, target.feetY, rootZ);
    const restLocal = new Map(outBones.map((b) => [b.name, b.quaternion.clone()]));
    const restPos = new Map(outBones.map((b) => [b.name, b.position.clone()]));
    return { root, bones: byName, skeleton, meshes, report, height, half: wide * k, restLocal, restPos, anchors: [...anchors.keys()], joints, share, added };
  } finally {
    // Leave the original standing upright at the fitted size, but unposed.
    const keep = { p: src.norm.position.clone(), q: src.norm.quaternion.clone(), s: src.norm.scale.clone() };
    resetSource(src);
    src.norm.position.copy(keep.p);
    src.norm.quaternion.copy(keep.q);
    src.norm.scale.copy(keep.s);
    src.norm.updateMatrixWorld(true);
    if (holder) holder.add(src.norm);
  }
}
