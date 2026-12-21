// Dynamic bone (jiggle) physics: auto-detection (VRM SpringBone + name heuristics), GTA VI
// physics bone pool allocation, presets, and a live 3D damped spring-pendulum preview matching
// the runtime solver in plugin/src/jiggle.cpp.
import * as THREE from "three";
import { rest } from "./skeleton.js";

export const MAX_PHYSICS_BONES = 20;

export const PHYSICS_PRESETS = {
  soft_tissue: { id: "soft_tissue", label: "Soft tissue (breast / glute)", stiffness: 18, damping: 0.38, gravity: 0.25, inertia: 1.0, maxAngle: 18, stretch: 0.025 },
  hair_soft: { id: "hair_soft", label: "Loose hair / bangs", stiffness: 12, damping: 0.30, gravity: 0.65, inertia: 1.1, maxAngle: 38, stretch: 0 },
  ponytail: { id: "ponytail", label: "Ponytail / braid", stiffness: 9, damping: 0.26, gravity: 0.85, inertia: 1.2, maxAngle: 55, stretch: 0 },
  cloth: { id: "cloth", label: "Cloth (skirt / coat / cape)", stiffness: 10, damping: 0.35, gravity: 0.80, inertia: 1.1, maxAngle: 42, stretch: 0 },
  accessory: { id: "accessory", label: "Accessory (ears / tail / charm)", stiffness: 16, damping: 0.32, gravity: 0.40, inertia: 1.0, maxAngle: 35, stretch: 0 },
};

// Real GTA VI skeleton bones available as dynamic physics targets, grouped by anatomical parent.
// Filtered against target.bones at runtime so male-only / female-only bones are handled cleanly.
export const PHYSICS_SLOTS = [
  // Chest / Breast (under SKEL_Spine4 -> BM_Spine4 -> MH_RibMid)
  { game: "SEC_L_Full_Breast", label: "Left breast (main)", region: "chest", side: "L" },
  { game: "SEC_L_Mid_Breast", label: "Left breast (mid)", region: "chest", side: "L" },
  { game: "BM_L_Breast", label: "Left breast (base)", region: "chest", side: "L" },
  { game: "SEC_R_Full_Breast", label: "Right breast (main)", region: "chest", side: "R" },
  { game: "SEC_R_Mid_Breast", label: "Right breast (mid)", region: "chest", side: "R" },
  { game: "BM_R_Breast", label: "Right breast (base)", region: "chest", side: "R" },
  { game: "BM_L_Pectoralis", label: "Left chest", region: "chest", side: "L" },
  { game: "BM_R_Pectoralis", label: "Right chest", region: "chest", side: "R" },
  // Hair / Head / Ears / Accessories (under SKEL_Head -> BM_Head)
  { game: "Ponytail_Root", label: "Ponytail root", region: "head", side: "C" },
  { game: "EarRig_L_Lobe", label: "Left ear / hair L1", region: "head", side: "L" },
  { game: "EarRig_R_Lobe", label: "Right ear / hair R1", region: "head", side: "R" },
  { game: "EarRig_L_Top", label: "Left ear top / hair L2", region: "head", side: "L" },
  { game: "EarRig_R_Top", label: "Right ear top / hair R2", region: "head", side: "R" },
  { game: "EarRig_L_Side", label: "Left ear side / hair L3", region: "head", side: "L" },
  { game: "EarRig_R_Side", label: "Right ear side / hair R3", region: "head", side: "R" },
  { game: "FB_Earring_L_Root", label: "Left earring / hair L4", region: "head", side: "L" },
  { game: "FB_Earring_R_Root", label: "Right earring / hair R4", region: "head", side: "R" },
  { game: "PH_Hat", label: "Head top / ahoge", region: "head", side: "C" },
  { game: "PH_Headphone", label: "Head accessory", region: "head", side: "C" },
  { game: "HatBand0", label: "Hair / strap chain 0", region: "head", side: "C" },
  { game: "HatBand1", label: "Hair / strap chain 1", region: "head", side: "C" },
  { game: "HatBand2", label: "Hair / strap chain 2", region: "head", side: "C" },
  { game: "HatBand3", label: "Hair / strap chain 3", region: "head", side: "C" },
  { game: "HatBand4", label: "Hair / strap chain 4", region: "head", side: "C" },
  // Pelvis / Butt / Belly / Skirt / Coat / Tail
  { game: "BM_L_Butt", label: "Left glute / skirt L", region: "pelvis", side: "L" },
  { game: "BM_R_Butt", label: "Right glute / skirt R", region: "pelvis", side: "R" },
  { game: "BM_Stomach_low", label: "Lower belly / skirt front", region: "pelvis", side: "C" },
  { game: "BM_Stomach_L_low", label: "Left waist / skirt FL", region: "pelvis", side: "L" },
  { game: "BM_Stomach_R_low", label: "Right waist / skirt FR", region: "pelvis", side: "R" },
  { game: "Tuck_L_Tgt", label: "Left coat / skirt tail", region: "pelvis", side: "L" },
  { game: "Tuck_R_Tgt", label: "Right coat / skirt tail", region: "pelvis", side: "R" },
  { game: "HH_L_WaistRear", label: "Rear waist L / tail 1", region: "pelvis", side: "L" },
  { game: "HH_R_WaistRear", label: "Rear waist R / tail 2", region: "pelvis", side: "R" },
  { game: "HH_R_WaistFront", label: "Front waist / belt", region: "pelvis", side: "C" },
  { game: "HH_R_WaistSide", label: "Side waist / holster", region: "pelvis", side: "R" },
  { game: "PH_L_StrapHip", label: "Left hip strap / coat", region: "pelvis", side: "L" },
  { game: "PH_R_StrapHip", label: "Right hip strap / coat", region: "pelvis", side: "R" },
  // Torso / Cape / Shoulders / Scarf
  { game: "PH_BackpackPlayer", label: "Back / cape root", region: "torso", side: "C" },
  { game: "PH_DufflePlayer_SM", label: "Back / cape mid", region: "torso", side: "C" },
  { game: "PH_L_StrapShoulder", label: "Left shoulder strap / scarf", region: "torso", side: "L" },
  { game: "PH_R_StrapShoulder", label: "Right shoulder strap / scarf", region: "torso", side: "R" },
  { game: "MH_Choker_Spr_01", label: "Neck / collar spring", region: "torso", side: "C" },
];

export function availablePhysicsSlots(target) {
  const idx = rest(target).index;
  return PHYSICS_SLOTS.filter((s) => idx.has(s.game));
}

function guessSide(name) {
  const s = String(name).toLowerCase();
  if (/(^|[_\s.\-])(l|left)([_\s.\-0-9]|$)|[a-z0-9]l\d*$|左/.test(s)) return "L";
  if (/(^|[_\s.\-])(r|right)([_\s.\-0-9]|$)|[a-z0-9]r\d*$|右/.test(s)) return "R";
  return "C";
}

// Classifies a bone name into { region, preset, side } or null if not a dynamic bone.
export function classifyPhysicsBone(name) {
  const s = String(name).normalize("NFKC").toLowerCase();
  if (/(^|[_\s.\-])(ik|pole|ctrl|control|target|socket|attach|weapon|nub|end$|tip$)/.test(s)) return null;
  const side = guessSide(name);
  if (/(breast|boob|bust|oppai|mune|chest_?jiggle|pec_?jiggle|乳|胸)/.test(s)) {
    return { region: "chest", preset: "soft_tissue", side };
  }
  if (/(ponytail|twintail|pigtail|braid|ポニーテール|ツインテール)/.test(s)) {
    return { region: "head", preset: "ponytail", side };
  }
  if (/(hair|bangs|fringe|ahoge|lock|strand|sideburn|kami|髪|前髪|後髪)/.test(s)) {
    return { region: "head", preset: "hair_soft", side };
  }
  if (/(skirt|dress|coat|cape|cloak|mantle|ribbon|scarf|tie|sash|apron|hem|flap|cloth|tunic|robe|スカート|マント|リボン)/.test(s)) {
    return { region: /(cape|cloak|scarf|tie|mantle)/.test(s) ? "torso" : "pelvis", preset: "cloth", side };
  }
  if (/(butt|glute|cheek_?butt|belly|tummy|stomach_?jiggle|hip_?jiggle|尻)/.test(s)) {
    return { region: "pelvis", preset: "soft_tissue", side };
  }
  if (/(tail|wing|ear_?jiggle|cat_?ear|fox_?ear|bunny_?ear|earring|charm|pendant|necklace|tassel|antenna|尻尾|耳|翼)/.test(s)) {
    const region = /(ear|antenna|earring)/.test(s) ? "head" : /(tail|尻尾)/.test(s) ? "pelvis" : "torso";
    return { region, preset: "accessory", side };
  }
  if (/(jiggle|spring|dyn(amic)?|phys(ics)?|pendulum|bounce|wiggle|flop)/.test(s)) {
    return { region: "torso", preset: "accessory", side };
  }
  return null;
}

function ancestorRegion(src, boneIdx, map) {
  const slotOf = new Map([...map].map(([slot, i]) => [i, slot]));
  for (let i = boneIdx; i >= 0; i = src.parent[i]) {
    const sl = slotOf.get(i);
    if (!sl) continue;
    if (sl === "head" || sl === "neck") return "head";
    if (sl === "hips" || sl.endsWith(".thigh")) return "pelvis";
    if (sl.endsWith(".clavicle") || sl.endsWith(".upperArm")) return "torso";
  }
  return null;
}

// Auto-detects dynamic bones from VRM SpringBone metadata + name heuristics, and assigns
// unique GTA VI physics bone pool slots from TARGET.
export function autoPhysics(src, boneMap, target) {
  const slots = availablePhysicsSlots(target);
  const usedGame = new Set();
  const mappedIndices = new Set(boneMap.values());
  const usedSource = new Set();
  const out = [];

  const pickGameBone = (region, side) => {
    const byRegion = slots.filter((s) => !usedGame.has(s.game) && s.region === region);
    let hit = byRegion.find((s) => s.side === side) || byRegion.find((s) => s.side === "C") || byRegion[0];
    if (!hit) hit = slots.find((s) => !usedGame.has(s.game) && (s.side === side || s.side === "C")) || slots.find((s) => !usedGame.has(s.game));
    if (hit) usedGame.add(hit.game);
    return hit ? hit.game : null;
  };

  const addEntry = (sourceIndex, region, presetId, overrides = {}) => {
    if (out.length >= MAX_PHYSICS_BONES || usedSource.has(sourceIndex) || mappedIndices.has(sourceIndex)) return;
    const info = src.info[sourceIndex];
    if (!info) return;
    // Skip unweighted helper tips unless explicitly marked by VRM spring data.
    if (!overrides.fromVrm && info.weight <= 1e-6 && info.children.length === 0) return;
    const gameBone = pickGameBone(region, overrides.side || guessSide(info.name));
    if (!gameBone) return;
    const p = PHYSICS_PRESETS[presetId] || PHYSICS_PRESETS.accessory;
    usedSource.add(sourceIndex);
    out.push({
      sourceIndex,
      sourceName: info.name,
      gameBone,
      region,
      preset: p.id,
      stiffness: overrides.stiffness ?? p.stiffness,
      damping: overrides.damping ?? p.damping,
      gravity: overrides.gravity ?? p.gravity,
      inertia: overrides.inertia ?? p.inertia,
      maxAngle: overrides.maxAngle ?? p.maxAngle,
      stretch: overrides.stretch ?? p.stretch,
    });
  };

  // 1. Prefer explicit VRM 1.0 (VRMC_springBone) / VRM 0.x (secondaryAnimation) spring chains.
  for (const sb of src.springBones || []) {
    const idx = Number.isInteger(sb.boneIndex) ? sb.boneIndex : src.bones.indexOf(sb.bone);
    if (idx < 0 || !src.info[idx]) continue;
    const guessed = classifyPhysicsBone(src.info[idx].name);
    const region = guessed?.region || ancestorRegion(src, idx, boneMap) || "head";
    const preset = guessed?.preset || (region === "head" ? "hair_soft" : region === "chest" ? "soft_tissue" : "cloth");
    const rawStiff = Number.isFinite(sb.stiffness) ? (sb.stiffness < 4 ? sb.stiffness * 12 : sb.stiffness) : 12;
    const stiffness = THREE.MathUtils.clamp(rawStiff, 4, 40);
    const damping = THREE.MathUtils.clamp(sb.damping ?? sb.dragForce ?? 0.35, 0.1, 0.9);
    const gravity = THREE.MathUtils.clamp(sb.gravity ?? sb.gravityPower ?? 0.5, 0, 1.5);
    addEntry(idx, region, preset, { fromVrm: true, stiffness: +stiffness.toFixed(1), damping: +damping.toFixed(2), gravity: +gravity.toFixed(2) });
  }

  // 2. Name heuristics on remaining unmapped bones (parents first by depth).
  const byDepth = src.info.map((_, i) => i).sort((a, b) => src.info[a].depth - src.info[b].depth);
  for (const i of byDepth) {
    if (out.length >= MAX_PHYSICS_BONES) break;
    if (mappedIndices.has(i) || usedSource.has(i)) continue;
    const hit = classifyPhysicsBone(src.info[i].name);
    if (!hit) continue;
    // If parent is already a mapped physics bone of the same region and we already have >= 12 bones,
    // prefer breadth across chains over deep leaf tips.
    const parentUsed = src.parent[i] >= 0 && usedSource.has(src.parent[i]);
    if (parentUsed && out.length >= 12) continue;
    const region = hit.region === "torso" ? ancestorRegion(src, i, boneMap) || hit.region : hit.region;
    addEntry(i, region, hit.preset, { side: hit.side });
  }

  return out;
}

// Sanitizes a physics entry for GLB export & C++ runtime consumption.
export function serializePhysics(entries) {
  return (entries || [])
    .filter((e) => e && e.gameBone)
    .slice(0, MAX_PHYSICS_BONES)
    .map((e) => ({
      bone: e.gameBone,
      source: e.sourceName || "",
      preset: e.preset || "accessory",
      stiffness: Number(e.stiffness) || 12,
      damping: Number(e.damping) || 0.35,
      gravity: Number(e.gravity) || 0.5,
      inertia: Number(e.inertia) || 1.0,
      maxAngle: Number(e.maxAngle) || 35,
      stretch: Number(e.stretch) || 0,
    }));
}

// Live viewport spring-pendulum simulator matching plugin/src/jiggle.cpp.
export class PhysicsPreview {
  constructor(fitted, entries) {
    this.fitted = fitted;
    this.items = [];
    this.impulse = new THREE.Vector3();
    for (const e of entries || []) {
      const bone = fitted?.bones?.get(e.gameBone || e.bone);
      if (!bone || !bone.parent) continue;
      this.items.push({
        cfg: e,
        bone,
        restQ: (fitted.restLocal.get(bone.name) || bone.quaternion).clone(),
        restP: (fitted.restPos.get(bone.name) || bone.position).clone(),
        prevWorld: bone.parent.getWorldPosition(new THREE.Vector3()),
        prevVel: new THREE.Vector3(),
        angle: new THREE.Vector3(),
        angVel: new THREE.Vector3(),
        offset: new THREE.Vector3(),
        linVel: new THREE.Vector3(),
        init: false,
      });
    }
    this._q = new THREE.Quaternion();
    this._e = new THREE.Euler(0, 0, 0, "XYZ");
    this._p = new THREE.Vector3();
    this._v = new THREE.Vector3();
    this._a = new THREE.Vector3();
    this._invQ = new THREE.Quaternion();
  }

  shake(strength = 18) {
    this.impulse.set((Math.random() - 0.5) * strength, strength * 0.75, (Math.random() - 0.5) * strength);
  }

  reset() {
    for (const it of this.items) {
      it.angle.set(0, 0, 0);
      it.angVel.set(0, 0, 0);
      it.offset.set(0, 0, 0);
      it.linVel.set(0, 0, 0);
      it.init = false;
      it.bone.quaternion.copy(it.restQ);
      it.bone.position.copy(it.restP);
    }
    this.fitted?.root?.updateMatrixWorld(true);
  }

  update(dt, animated = false) {
    if (!this.items.length || !(dt > 0)) return;
    const stepDt = Math.min(dt, 0.05);
    const substeps = Math.max(1, Math.ceil(stepDt / (1 / 120)));
    const h = stepDt / substeps;
    const deg2rad = Math.PI / 180;

    for (const it of this.items) {
      it.bone.parent.updateWorldMatrix(true, false);
      it.bone.parent.getWorldPosition(this._p);
      if (!it.init) {
        it.prevWorld.copy(this._p);
        it.prevVel.set(0, 0, 0);
        it.init = true;
      }
      this._v.subVectors(this._p, it.prevWorld).divideScalar(Math.max(stepDt, 1e-4));
      if (this._p.distanceTo(it.prevWorld) > 1.5) {
        it.prevVel.set(0, 0, 0);
        this._v.set(0, 0, 0);
        it.angVel.set(0, 0, 0);
      }
      this._a.subVectors(this._v, it.prevVel).divideScalar(Math.max(stepDt, 1e-4));
      this._a.add(this.impulse);
      it.prevWorld.copy(this._p);
      it.prevVel.copy(this._v);

      // Transform inertial acceleration into parent local frame.
      it.bone.parent.getWorldQuaternion(this._invQ).invert();
      this._a.applyQuaternion(this._invQ);

      const k = Math.max(1, Number(it.cfg.stiffness) || 12);
      const damp = THREE.MathUtils.clamp(Number(it.cfg.damping) || 0.35, 0.05, 0.98);
      const c = 2 * damp * Math.sqrt(k);
      const inertia = Number(it.cfg.inertia) || 1.0;
      const grav = Number(it.cfg.gravity) || 0;
      const maxDeg = THREE.MathUtils.clamp(Number(it.cfg.maxAngle) || 35, 1, 85);
      const stretch = THREE.MathUtils.clamp(Number(it.cfg.stretch) || 0, 0, 0.15);

      // Map linear acceleration -> angular torque (deg/s^2) matching jiggle.cpp.
      const driveX = THREE.MathUtils.clamp((-this._a.z - this._a.y * 0.5) * inertia * 4.5 - grav * 6.0, -400, 400);
      const driveY = THREE.MathUtils.clamp(this._a.x * inertia * 2.5, -400, 400);
      const driveZ = THREE.MathUtils.clamp(this._a.x * inertia * 4.5, -400, 400);

      for (let s = 0; s < substeps; s++) {
        const ax = driveX - k * it.angle.x - c * it.angVel.x;
        const ay = driveY - k * it.angle.y - c * it.angVel.y;
        const az = driveZ - k * it.angle.z - c * it.angVel.z;
        it.angVel.x += ax * h;
        it.angVel.y += ay * h;
        it.angVel.z += az * h;
        it.angle.x = THREE.MathUtils.clamp(it.angle.x + it.angVel.x * h, -maxDeg, maxDeg);
        it.angle.y = THREE.MathUtils.clamp(it.angle.y + it.angVel.y * h, -maxDeg * 0.6, maxDeg * 0.6);
        it.angle.z = THREE.MathUtils.clamp(it.angle.z + it.angVel.z * h, -maxDeg, maxDeg);
        if (stretch > 0) {
          const lx = THREE.MathUtils.clamp(-this._a.x * 0.002 * inertia, -0.5, 0.5) - k * it.offset.x - c * it.linVel.x;
          const ly = THREE.MathUtils.clamp(-this._a.y * 0.003 * inertia, -0.5, 0.5) - k * it.offset.y - c * it.linVel.y;
          const lz = THREE.MathUtils.clamp(-this._a.z * 0.002 * inertia, -0.5, 0.5) - k * it.offset.z - c * it.linVel.z;
          it.linVel.x += lx * h;
          it.linVel.y += ly * h;
          it.linVel.z += lz * h;
          it.offset.x = THREE.MathUtils.clamp(it.offset.x + it.linVel.x * h, -stretch, stretch);
          it.offset.y = THREE.MathUtils.clamp(it.offset.y + it.linVel.y * h, -stretch, stretch);
          it.offset.z = THREE.MathUtils.clamp(it.offset.z + it.linVel.z * h, -stretch, stretch);
        }
      }

      // Apply additively on top of current animated pose, or reset to rest pose first when idle.
      if (!animated) {
        it.bone.quaternion.copy(it.restQ);
        it.bone.position.copy(it.restP);
      }
      this._e.set(it.angle.x * deg2rad, it.angle.y * deg2rad, it.angle.z * deg2rad, "XYZ");
      this._q.setFromEuler(this._e);
      it.bone.quaternion.multiply(this._q);
      if (stretch > 0) it.bone.position.add(it.offset);
    }
    this.impulse.multiplyScalar(Math.exp(-stepDt * 18));
    if (this.impulse.lengthSq() < 1e-4) this.impulse.set(0, 0, 0);
  }
}
