// Checks dynamic bone (jiggle) physics: slot availability, classification, VRM + heuristic auto-mapping,
// fit() anchor/weight preservation, serialization, and live PhysicsPreview simulation (npm test bundles it first).
import { readFileSync } from "node:fs";
import * as THREE from "three";
import { GLTFLoader } from "three/addons/loaders/GLTFLoader.js";
import { describeSource } from "../src/source.js";
import { autoMap } from "../src/bonemap.js";
import { fit } from "../src/fit.js";
import { TARGETS, rest } from "../src/skeleton.js";
import {
  MAX_PHYSICS_BONES,
  PHYSICS_SLOTS,
  availablePhysicsSlots,
  classifyPhysicsBone,
  autoPhysics,
  serializePhysics,
  PhysicsPreview,
} from "../src/physics.js";

globalThis.self = globalThis;
let bad = 0;
const check = (ok, what) => (ok ? console.log("ok  ", what) : (bad++, console.log("FAIL", what)));

// 1. Slot pools match real GTA VI male & female skeletons with zero bogus bone names.
const maleSlots = availablePhysicsSlots(TARGETS.male);
const femaleSlots = availablePhysicsSlots(TARGETS.female);
const maleIdx = rest(TARGETS.male).index;
const femaleIdx = rest(TARGETS.female).index;
check(maleSlots.length >= 36 && maleSlots.every((s) => maleIdx.has(s.game)), `male physics pool has ${maleSlots.length} valid GTA VI bones`);
check(femaleSlots.length >= 36 && femaleSlots.every((s) => femaleIdx.has(s.game)), `female physics pool has ${femaleSlots.length} valid GTA VI bones`);
check(maleSlots.some((s) => s.game === "HatBand0") && !femaleSlots.some((s) => s.game === "HatBand0"), "male-only HatBand slots filtered out on female skeleton");
check(femaleSlots.some((s) => s.game === "MH_Choker_Spr_01") && !maleSlots.some((s) => s.game === "MH_Choker_Spr_01"), "female-only choker spring slot filtered out on male skeleton");
check(PHYSICS_SLOTS.every((s) => maleIdx.has(s.game) || femaleIdx.has(s.game)), "every entry in PHYSICS_SLOTS exists in male or female GTA VI skeleton");

// 2. Bone name classifier across English, Japanese, and helper exclusions.
const classifyCases = [
  ["Breast_L", "chest", "soft_tissue", "L"],
  ["J_Sec_R_Bust1", "chest", "soft_tissue", "R"],
  ["左胸_01", "chest", "soft_tissue", "L"],
  ["Ponytail_01", "head", "ponytail", "C"],
  ["Hair_Front_L", "head", "hair_soft", "L"],
  ["前髪_R", "head", "hair_soft", "R"],
  ["Skirt_Back_L", "pelvis", "cloth", "L"],
  ["Cape_Mid", "torso", "cloth", "C"],
  ["Butt_R", "pelvis", "soft_tissue", "R"],
  ["Cat_Ear_L", "head", "accessory", "L"],
  ["Tail_01", "pelvis", "accessory", "C"],
  ["Dyn_Charm_R", "torso", "accessory", "R"],
];
for (const [name, region, preset, side] of classifyCases) {
  const c = classifyPhysicsBone(name);
  check(c && c.region === region && c.preset === preset && c.side === side, `classify "${name}" -> ${region}/${preset}/${side}`);
}
for (const skip of ["Hair_End", "Breast_IK", "Skirt_Ctrl_L", "Weapon_Socket", "SKEL_Head", "mixamorigSpine"]) {
  check(classifyPhysicsBone(skip) === null, `ignore non-physics/helper bone "${skip}"`);
}

// 3. Load blocky_mixamo.glb, attach synthetic dynamic bones + weighted vertices + VRM springBones, and test autoPhysics + fit().
const bytes = readFileSync(new URL("../test-assets/blocky_mixamo.glb", import.meta.url));
const gltf = await new GLTFLoader().parseAsync(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length), "");
const scene = gltf.scene;
scene.updateMatrixWorld(true);

let mesh = null;
scene.traverse((o) => {
  if (o.isSkinnedMesh && !mesh) mesh = o;
});
const skel = mesh.skeleton;
const findBone = (re) => skel.bones.find((b) => re.test(b.name));
const chestBone = findBone(/Spine2|Spine1/i);
const headBone = findBone(/Head/i);
const hipsBone = findBone(/Hips/i);

const addDynBone = (parent, name, offset) => {
  const b = new THREE.Bone();
  b.name = name;
  b.position.copy(offset);
  parent.add(b);
  b.updateMatrixWorld(true);
  skel.bones.push(b);
  skel.boneInverses.push(b.matrixWorld.clone().invert());
  return skel.bones.length - 1;
};

const iBreastL = addDynBone(chestBone, "Breast_L", new THREE.Vector3(0.08, 0.05, 0.12));
const iBreastR = addDynBone(chestBone, "Breast_R", new THREE.Vector3(-0.08, 0.05, 0.12));
const iPony = addDynBone(headBone, "Ponytail_01", new THREE.Vector3(0, 0.06, -0.14));
const iHairL = addDynBone(headBone, "Hair_Side_L", new THREE.Vector3(0.09, 0.04, 0.02));
const iSkirtL = addDynBone(hipsBone, "Skirt_L", new THREE.Vector3(0.11, -0.10, 0.0));
const iVrmStrand = addDynBone(headBone, "Custom_Ribbon_01", new THREE.Vector3(-0.08, 0.02, -0.05));
skel.bones[iVrmStrand].vrmSpringBone = { groupName: "Ribbon", stiffness: 18, damping: 0.42, gravity: 0.7 };
addDynBone(headBone, "Hair_End", new THREE.Vector3(0, -0.1, 0)); // helper tip to ignore

// Give real skin weights on several vertices to each synthetic physics bone so autoPhysics & fit() exercise weight transfer.
const g = mesh.geometry;
const si = g.attributes.skinIndex;
const sw = g.attributes.skinWeight;
const weightedBones = [iBreastL, iBreastR, iPony, iHairL, iSkirtL, iVrmStrand];
weightedBones.forEach((bi, k) => {
  const v = Math.min(si.count - 1, k * 4);
  si.setXYZW(v, bi, 0, 0, 0);
  sw.setXYZW(v, 1, 0, 0, 0);
});
si.needsUpdate = true;
sw.needsUpdate = true;

const src = describeSource({
  root: scene,
  animations: [],
  fileName: "blocky_jiggle.vrm",
  name: "blocky_jiggle",
});
const map = autoMap(src.info, TARGETS.female);
const phys = autoPhysics(src, map, TARGETS.female);

check(phys.length === 6, `autoPhysics detected all 6 dynamic bones (got ${phys.length})`);
check(new Set(phys.map((p) => p.gameBone)).size === phys.length, "every dynamic bone assigned a unique GTA VI slot");
check(phys[0].sourceName === "Custom_Ribbon_01" && Math.abs(phys[0].stiffness - 18) < 0.2 && Math.abs(phys[0].damping - 0.42) < 1e-3, "VRM springBone prioritized and converted to solver units");
check(phys.some((p) => p.sourceName === "Breast_L" && p.gameBone === "SEC_L_Full_Breast"), "Breast_L routed to SEC_L_Full_Breast");
check(phys.some((p) => p.sourceName === "Breast_R" && p.gameBone === "SEC_R_Full_Breast"), "Breast_R routed to SEC_R_Full_Breast");
check(phys.some((p) => p.sourceName === "Ponytail_01" && p.gameBone === "Ponytail_Root"), "Ponytail_01 routed to Ponytail_Root");
check(!phys.some((p) => p.sourceName === "Hair_End"), "Hair_End helper bone excluded");

// Check MAX_PHYSICS_BONES cap with 25 candidate springBones.
const manySrc = {
  ...src,
  info: [...src.info],
  bones: [...src.bones],
  parent: [...src.parent],
  springBones: [],
};
for (let k = 0; k < 25; k++) {
  const idx = manySrc.bones.length;
  const b = new THREE.Bone();
  b.name = `Hair_Strand_${k}`;
  manySrc.bones.push(b);
  manySrc.parent.push(map.get("head"));
  manySrc.info.push({ name: b.name, depth: 8, weight: 10, children: [] });
  manySrc.springBones.push({ boneIndex: idx, stiffness: 1.0, damping: 0.3, gravity: 0.5 });
}
const capped = autoPhysics(manySrc, map, TARGETS.female);
check(capped.length === MAX_PHYSICS_BONES, `autoPhysics caps entries at MAX_PHYSICS_BONES (${MAX_PHYSICS_BONES})`);

// 4. fit() anchors physics bones, transfers vertex weights onto them, and embeds characterswap.physics.
const fitted = fit(src, map, TARGETS.female, { physics: phys });
const breastLSlot = fitted.skeleton.bones.findIndex((b) => b.name === "SEC_L_Full_Breast");
check(fitted.anchors.includes("SEC_L_Full_Breast") && fitted.anchors.includes("Ponytail_Root"), "fit() anchors mapped physics bones onto GTA VI skeleton");

const fittedMesh = fitted.meshes[0];
const fsi = fittedMesh.geometry.attributes.skinIndex;
const fsw = fittedMesh.geometry.attributes.skinWeight;
let foundBreastWeight = false;
let maxWeightErr = 0;
for (let v = 0; v < fsi.count; v++) {
  const sum = fsw.getX(v) + fsw.getY(v) + fsw.getZ(v) + fsw.getW(v);
  maxWeightErr = Math.max(maxWeightErr, Math.abs(sum - 1));
  for (let c = 0; c < 4; c++) {
    if (fsi.getComponent(v, c) === breastLSlot && fsw.getComponent(v, c) > 0.5) foundBreastWeight = true;
  }
}
check(foundBreastWeight, "skin weights from Breast_L transferred to SEC_L_Full_Breast");
check(maxWeightErr < 1e-3, `fitted skin weights remain normalized (max err ${maxWeightErr.toExponential(2)})`);

const ser = serializePhysics(phys);
const embedded = fitted.root.userData.characterswap.physics;
check(Array.isArray(embedded) && embedded.length === ser.length && embedded[0].bone === ser[0].bone, "root.userData.characterswap.physics serialized cleanly");

// 5. PhysicsPreview spring simulation responds to shake(), stays bounded, and reset() restores rest pose.
const preview = new PhysicsPreview(fitted, phys);
const ponyBone = fitted.bones.get("Ponytail_Root");
const restQ = fitted.restLocal.get("Ponytail_Root").clone();
preview.shake(30);
for (let step = 0; step < 15; step++) preview.update(1 / 60, false);
const movedAngle = THREE.MathUtils.radToDeg(ponyBone.quaternion.angleTo(restQ));
check(Number.isFinite(movedAngle) && movedAngle > 0.5 && movedAngle <= 60, `PhysicsPreview shake displaced Ponytail_Root by ${movedAngle.toFixed(2)} deg`);
preview.reset();
const resetAngle = ponyBone.quaternion.angleTo(restQ);
check(resetAngle < 1e-5, "PhysicsPreview.reset() restores exact rest quaternion");

console.log(bad ? `${bad} failed` : "all good");
process.exit(bad ? 1 : 0);
