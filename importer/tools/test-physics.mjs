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
  RUNTIME_ACTIVE_SLOT_BUDGET,
  PHYSICS_SLOTS,
  JOINT_TYPES,
  COLLIDER_TYPES,
  XPBD_COMPLIANCE,
  SIMPLE_PHYSICS_PRESETS,
  SIM_TYPES,
  PAINT_ATTR,
  makeDepthCurve,
  evalDepthCurve,
  makeViceClothGroup,
  autoDetectViceClothGroups,
  applySimpleClothControls,
  autoPaintClothMesh,
  buildClothProxyMesh,
  allocateGamePhysicsSlots,
  availablePhysicsSlots,
  classifyPhysicsBone,
  autoPhysics,
  autoBodyColliders,
  autoBoneConstraints,
  linkPhysicsChains,
  mirrorPhysicsEntry,
  serializePhysics,
  defaultSimplePhysicsConfig,
  sanitizeSimplePhysicsConfig,
  classifySimpleRegion,
  applySimplePhysicsConfig,
  exportPhysicsProfileJson,
  importPhysicsProfileJson,
  projectSphereLimit,
  projectCapsuleLimit,
  projectTaperedCapsuleLimit,
  projectEdgeColliderLimit,
  projectBoxLimit,
  projectPlanarLimit,
  clampEllipticalAngle,
  applyJointAngleLimit,
  solveXpbdBoneConstraint,
  solveTetherConstraint,
  solveDistanceConstraint,
  solveTriangleBendingConstraint,
  solveMotionBoundsConstraint,
  solveSelfCollisionPass,
  solveSpringBoneStep,
  PhysicsPreview,
} from "../src/physics.js";

globalThis.self = globalThis;
let bad = 0;
const check = (ok, what) => (ok ? console.log("ok  ", what) : (bad++, console.log("FAIL", what)));

// 1. Slot pools match real GTA VI male & female skeletons with zero bogus bone names, and 140+ curated slots + overflow.
const maleSlots = availablePhysicsSlots(TARGETS.male, { includeOverflow: false });
const femaleSlots = availablePhysicsSlots(TARGETS.female, { includeOverflow: false });
const maleOverflow = availablePhysicsSlots(TARGETS.male, { includeOverflow: true });
const femaleOverflow = availablePhysicsSlots(TARGETS.female, { includeOverflow: true });
const maleIdx = rest(TARGETS.male).index;
const femaleIdx = rest(TARGETS.female).index;
check(!Number.isFinite(MAX_PHYSICS_BONES), "MAX_PHYSICS_BONES is Infinity (20/20 cap removed)");
check(RUNTIME_ACTIVE_SLOT_BUDGET === 56, "RUNTIME_ACTIVE_SLOT_BUDGET documents 56 active LOD slots");
check(maleSlots.length >= 100 && maleSlots.every((s) => maleIdx.has(s.game)), `male curated physics pool has ${maleSlots.length} valid GTA VI bones`);
check(femaleSlots.length >= 100 && femaleSlots.every((s) => femaleIdx.has(s.game)), `female curated physics pool has ${femaleSlots.length} valid GTA VI bones`);
check(maleOverflow.length > maleSlots.length && femaleOverflow.length > femaleSlots.length, `overflow pool expands available slots (${maleOverflow.length}M / ${femaleOverflow.length}F)`);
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
const iPonyTip = addDynBone(skel.bones[iPony], "Ponytail_02", new THREE.Vector3(0, -0.12, -0.04));
const iHairL = addDynBone(headBone, "Hair_Side_L", new THREE.Vector3(0.09, 0.04, 0.02));
const iSkirtL = addDynBone(hipsBone, "Skirt_L", new THREE.Vector3(0.11, -0.10, 0.0));
const iVrmStrand = addDynBone(headBone, "Custom_Ribbon_01", new THREE.Vector3(-0.08, 0.02, -0.05));
skel.bones[iVrmStrand].vrmSpringBone = { groupName: "Ribbon", stiffness: 18, damping: 0.42, gravity: 0.7 };
addDynBone(headBone, "Hair_End", new THREE.Vector3(0, -0.1, 0)); // helper tip to ignore

// Give real skin weights on several vertices to each synthetic physics bone so autoPhysics & fit() exercise weight transfer.
const g = mesh.geometry;
const si = g.attributes.skinIndex;
const sw = g.attributes.skinWeight;
const weightedBones = [iBreastL, iBreastR, iPony, iPonyTip, iHairL, iSkirtL, iVrmStrand];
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

check(phys.length === 7, `autoPhysics detected all 7 dynamic bones including ponytail chain (got ${phys.length})`);
check(new Set(phys.map((p) => p.gameBone)).size === phys.length, "every dynamic bone assigned a unique GTA VI slot");
check(phys[0].sourceName === "Custom_Ribbon_01" && Math.abs(phys[0].stiffness - 18) < 0.2 && Math.abs(phys[0].damping - 0.42) < 1e-3, "VRM springBone prioritized and converted to solver units");
check(phys.some((p) => p.sourceName === "Breast_L" && p.gameBone === "SEC_L_Full_Breast"), "Breast_L routed to SEC_L_Full_Breast");
check(phys.some((p) => p.sourceName === "Breast_R" && p.gameBone === "SEC_R_Full_Breast"), "Breast_R routed to SEC_R_Full_Breast");
check(phys.some((p) => p.sourceName === "Ponytail_01" && p.gameBone === "Ponytail_Root"), "Ponytail_01 routed to Ponytail_Root");
check(phys.some((p) => p.sourceName === "Ponytail_02" && p.chainParent === "Ponytail_Root" && p.chainDepth === 1), "linkPhysicsChains linked Ponytail_02 -> Ponytail_Root at depth 1");
check(!phys.some((p) => p.sourceName === "Hair_End"), "Hair_End helper bone excluded");

// Check L<->R mirroring utility copies stiffness/damping/pitchMin across Breast_L -> Breast_R.
const idxBL = phys.findIndex((p) => p.sourceName === "Breast_L");
const edited = phys.map((p, i) => (i === idxBL ? { ...p, stiffness: 33, damping: 0.55, pitchMin: -4 } : p));
const mirrored = mirrorPhysicsEntry(edited, idxBL);
check(
  mirrored.mirroredIndex >= 0 &&
    mirrored.entries[mirrored.mirroredIndex].sourceName === "Breast_R" &&
    mirrored.entries[mirrored.mirroredIndex].stiffness === 33 &&
    mirrored.entries[mirrored.mirroredIndex].pitchMin === -4,
  "mirrorPhysicsEntry mirrors fine-tuning from Breast_L -> Breast_R",
);

// Check UNLIMITED mapping with 42 candidate springBones (no 20/20 cap!).
const manySrc = {
  ...src,
  info: [...src.info],
  bones: [...src.bones],
  parent: [...src.parent],
  springBones: [],
};
for (let k = 0; k < 42; k++) {
  const idx = manySrc.bones.length;
  const b = new THREE.Bone();
  b.name = `Hair_Strand_${k}`;
  manySrc.bones.push(b);
  manySrc.parent.push(map.get("head"));
  manySrc.info.push({ name: b.name, depth: 8, weight: 10, children: [] });
  manySrc.springBones.push({ boneIndex: idx, stiffness: 1.0, damping: 0.3, gravity: 0.5 });
}
const unlimited = autoPhysics(manySrc, map, TARGETS.female);
check(unlimited.length >= 42 && new Set(unlimited.map((p) => p.gameBone)).size === unlimited.length, `autoPhysics maps ${unlimited.length} dynamic bones with zero 20-bone cap`);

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
check(
  Array.isArray(embedded) && embedded.length === ser.length && embedded[0].bone === ser[0].bone &&
    embedded.some((e) => e.chainParent === "Ponytail_Root") &&
    embedded.some((e) => typeof e.pitchMin === "number" && e.pitchMin < 0 && typeof e.wind === "number"),
  "root.userData.characterswap.physics serializes chainParent, wind, and asymmetric pitchMin/pitchMax",
);

// 5. PhysicsPreview spring simulation responds to shake() and wind(), stays bounded, and reset() restores rest pose.
const preview = new PhysicsPreview(fitted, phys);
const ponyBone = fitted.bones.get("Ponytail_Root");
const restQ = fitted.restLocal.get("Ponytail_Root").clone();
preview.shake(30);
for (let step = 0; step < 15; step++) preview.update(1 / 60, false);
const movedAngle = THREE.MathUtils.radToDeg(ponyBone.quaternion.angleTo(restQ));
check(Number.isFinite(movedAngle) && movedAngle > 0.5 && movedAngle <= 60, `PhysicsPreview shake displaced Ponytail_Root by ${movedAngle.toFixed(2)} deg`);
preview.reset();
preview.setWind(true);
for (let step = 0; step < 45; step++) preview.update(1 / 60, false);
const windAngle = THREE.MathUtils.radToDeg(ponyBone.quaternion.angleTo(restQ));
check(Number.isFinite(windAngle) && windAngle > 0.2, `PhysicsPreview wind deflected Ponytail_Root by ${windAngle.toFixed(2)} deg`);
preview.setWind(false);
preview.reset();
const resetAngle = ponyBone.quaternion.angleTo(restQ);
check(resetAngle < 1e-5, "PhysicsPreview.reset() restores exact rest quaternion");

// 6. VicePhysics Joints, Body Colliders, XPBD Bone Links, and v2 serialization.
const cols = autoBodyColliders(TARGETS.female, fitted);
check(
  cols.length >= 9 &&
    cols.some((c) => c.id === "head_sphere" && c.type === "sphere") &&
    cols.some((c) => c.id === "ribcage_plane" && c.type === "planar") &&
    cols.some((c) => c.id === "l_thigh_capsule" && c.type === "capsule") &&
    cols.some((c) => c.id === "ground_floor" && c.type === "planar"),
  `autoBodyColliders generated ${cols.length} anatomical GTA VI colliders including head, ribcage plane, thighs & floor`,
);

// Build synthetic 4-panel skirt ring using 4 waist bones at matching skirt-ring height on TARGETS.female.
const skirtEntries = [
  { gameBone: "BM_Stomach_low", sourceIndex: iSkirtL, preset: "cloth", region: "pelvis", chainDepth: 0 },
  { gameBone: "BM_Stomach_L_low", sourceIndex: iSkirtL, preset: "cloth", region: "pelvis", chainDepth: 0 },
  { gameBone: "BM_Stomach_R_low", sourceIndex: iSkirtL, preset: "cloth", region: "pelvis", chainDepth: 0 },
  { gameBone: "HH_L_WaistRear", sourceIndex: iSkirtL, preset: "cloth", region: "pelvis", chainDepth: 0 },
];
const ringLinks = autoBoneConstraints(skirtEntries, src, fitted);
check(ringLinks.length === 4 && ringLinks.every((l) => l.compliance === "leather"), `autoBoneConstraints generated closed 4-link leather XPBD skirt ring (got ${ringLinks.length})`);

const serV2 = serializePhysics(phys, { colliders: cols, boneConstraints: ringLinks });
check(
  !Array.isArray(serV2) && serV2.version === 2 && serV2.bones.length === phys.length &&
    serV2.colliders.length === cols.length &&
    serV2.bones.every((b) => JOINT_TYPES[b.jointType] && typeof b.yawMin === "number" && typeof b.radius === "number"),
  "serializePhysics emits v2 object with bones, colliders, boneConstraints, and jointType fields",
);

const fittedV2 = fit(src, map, TARGETS.female, {
  physics: phys,
  physicsColliders: cols,
  physicsConstraints: [{ boneA: phys[0].gameBone, boneB: phys[1].gameBone, restLength: 0.14, compliance: "leather" }],
});
const embV2 = fittedV2.root.userData.characterswap.physics;
check(
  embV2?.version === 2 && embV2.colliders.length === cols.length && embV2.boneConstraints.length === 1,
  "fit() embeds v2 physics object (bones + colliders + boneConstraints) into characterswap metadata",
);

// Direct VicePhysics math checks: Sphere Outside/Inside, Capsule, Box (interior & exterior), Planar, Newton-Eberly, Hinge, XPBD.
const spIn = new THREE.Vector3(0.02, 0, 0);
projectSphereLimit(spIn, 0.02, new THREE.Vector3(0, 0, 0), 0.10, false);
check(Math.abs(spIn.length() - 0.12) < 1e-4, "JS projectSphereLimit (Outside) pushes outside colRadius + boneRadius");

const spOut = new THREE.Vector3(0.35, 0, 0);
projectSphereLimit(spOut, 0.02, new THREE.Vector3(0, 0, 0), 0.15, true);
check(Math.abs(spOut.length() - 0.13) < 1e-4, "JS projectSphereLimit (Inside) pulls inside colRadius - boneRadius");

const capP = new THREE.Vector3(0.03, 0.10, 0);
projectCapsuleLimit(capP, 0.02, new THREE.Vector3(0, 0, 0), new THREE.Vector3(0, 0.25, 0), 0.08);
check(Math.abs(capP.x - 0.10) < 1e-4, "JS projectCapsuleLimit pushes cleanly off capsule segment");

const boxIn = new THREE.Vector3(0.08, 0.01, 0.01);
projectBoxLimit(boxIn, 0.02, new THREE.Vector3(0, 0, 0), new THREE.Quaternion(), new THREE.Vector3(0.10, 0.10, 0.10));
check(Math.abs(boxIn.x - 0.12) < 1e-4, "JS projectBoxLimit pushes interior point out minimum-penetration face");

const flP = new THREE.Vector3(0, -1.10, 0);
projectPlanarLimit(flP, 0.03, new THREE.Vector3(0, -1.0, 0), new THREE.Vector3(0, 1, 0));
check(Math.abs(flP.y - -0.97) < 1e-4, "JS projectPlanarLimit keeps tips above floor plane");

const ellip = clampEllipticalAngle(35, 25, -6, 20, -12, 12);
const eNorm = (ellip.pitch ** 2) / 400 + (ellip.yaw ** 2) / 144;
check(ellip.clamped && Math.abs(eNorm - 1.0) < 1e-3, "JS Newton-Eberly clampEllipticalAngle lands cleanly on asymmetric ellipse");

const hingeDir = applyJointAngleLimit(
  new THREE.Vector3(0.6, -0.5, 0.6).normalize(),
  new THREE.Vector3(0, -1, 0),
  new THREE.Vector3(0, 0, 1),
  new THREE.Vector3(1, 0, 0),
  { jointType: "hinge", maxAngle: 40, pitchMin: -10, pitchMax: 40 },
);
check(Math.abs(hingeDir.x) < 1e-5, "JS applyJointAngleLimit (hinge) zeroes out-of-plane component");

const xpA = new THREE.Vector3(0, 0, 0), xpB = new THREE.Vector3(0.40, 0, 0);
solveXpbdBoneConstraint(xpA, xpB, 0.20, XPBD_COMPLIANCE.concrete.value, 1 / 120, { lambda: 0 });
check(Math.abs(xpA.distanceTo(xpB) - 0.20) < 1e-3, "JS solveXpbdBoneConstraint (Concrete) enforces exact rest separation");

const previewV2 = new PhysicsPreview(fittedV2, phys, {
  colliders: cols,
  boneConstraints: [{ boneA: phys[0].gameBone, boneB: phys[1].gameBone, restLength: 0.14, compliance: "leather" }],
});
previewV2.shake(28);
for (let step = 0; step < 20; step++) previewV2.update(1 / 60, false);
check(previewV2.items.every((it) => Number.isFinite(it.tipPos.x) && Number.isFinite(it.tipPos.y)), "PhysicsPreview with colliders & XPBD stays finite and stable");
check(Object.keys(COLLIDER_TYPES).length === 4 && Object.keys(XPBD_COMPLIANCE).length === 7, "all 4 collider shapes and 7 VicePhysics XPBD compliance tiers exported");

// 7. Backwards-compatible v2 Simple & Advanced mode helpers.
check(
  Object.keys(SIMPLE_PHYSICS_PRESETS).length === 5 &&
    ["natural", "anime_flow", "soft_bouncy", "firm_tactical", "subtle"].every((k) => Boolean(SIMPLE_PHYSICS_PRESETS[k])),
  "legacy v2 import helpers retained cleanly",
);

const defSimple = defaultSimplePhysicsConfig("anime_flow");
const clampedSimple = sanitizeSimplePhysicsConfig({
  preset: "nonexistent",
  bounciness: 9.5,
  softness: 0.01,
  gravity: -2,
  wind: 8,
  regions: { head: false },
  autoColliders: false,
});
check(
  defSimple.preset === "anime_flow" &&
    clampedSimple.preset === "natural" &&
    clampedSimple.bounciness === 2.0 &&
    clampedSimple.softness === 0.3 &&
    clampedSimple.gravity === 0.0 &&
    clampedSimple.wind === 2.0 &&
    clampedSimple.regions.head === false &&
    clampedSimple.regions.chest === true &&
    clampedSimple.autoColliders === false,
  "sanitizeSimplePhysicsConfig clamps bounds and normalizes invalid values cleanly",
);

check(
  classifySimpleRegion({ region: "chest", preset: "soft_tissue" }) === "chest" &&
    classifySimpleRegion({ region: "head", preset: "ponytail" }) === "head" &&
    classifySimpleRegion({ region: "pelvis", preset: "cloth" }) === "cloth" &&
    classifySimpleRegion({ region: "head", preset: "accessory" }) === "accessory",
  "classifySimpleRegion maps all 4 regions accurately",
);

const onceNatural = applySimplePhysicsConfig(phys, defaultSimplePhysicsConfig("natural"), src, TARGETS.female, fitted);
let drifted = onceNatural.entries;
for (const softVal of [1.8, 0.4, 1.5, 0.7, 1.9, 0.5]) {
  drifted = applySimplePhysicsConfig(drifted, { ...defaultSimplePhysicsConfig("natural"), softness: softVal, bounciness: 1.6 }, src, TARGETS.female, fitted).entries;
}
const returnedNatural = applySimplePhysicsConfig(drifted, defaultSimplePhysicsConfig("natural"), src, TARGETS.female, fitted);
check(
  returnedNatural.entries.length === onceNatural.entries.length &&
    returnedNatural.entries.every((e, idx) =>
      e.stiffness === onceNatural.entries[idx].stiffness &&
      e.damping === onceNatural.entries[idx].damping &&
      e.maxAngle === onceNatural.entries[idx].maxAngle &&
      e.pitchMin === onceNatural.entries[idx].pitchMin),
  "applySimplePhysicsConfig is completely drift-free across repeated macro slider sweeps",
);

const noHead = applySimplePhysicsConfig(
  phys,
  { ...defaultSimplePhysicsConfig("soft_bouncy"), softness: 2.0, regions: { head: false, chest: true, cloth: true, accessory: true }, autoColliders: false, antiClipSafety: true },
  src,
  TARGETS.female,
  fitted,
);
const chestBones = noHead.entries.filter((e) => classifySimpleRegion(e) === "chest");
const clothBones = noHead.entries.filter((e) => classifySimpleRegion(e) === "cloth");
check(
  noHead.entries.every((e) => classifySimpleRegion(e) !== "head") &&
    noHead.colliders.length === 0 &&
    chestBones.length > 0 && chestBones.every((e) => e.pitchMin >= -6) &&
    clothBones.length > 0 && clothBones.every((e) => e.pitchMin >= -12),
  "region toggle, autoColliders=false, and antiClipSafety inward stops all enforce cleanly",
);

const simpleAnime = applySimplePhysicsConfig(phys, defaultSimplePhysicsConfig("anime_flow"), src, TARGETS.female, fitted);
const exportedJson = exportPhysicsProfileJson({
  mode: "simple",
  simple: simpleAnime.simple,
  entries: simpleAnime.entries,
  colliders: simpleAnime.colliders,
  boneConstraints: simpleAnime.boneConstraints,
});
const imported = importPhysicsProfileJson(exportedJson, src, TARGETS.female);
check(
  imported.mode === "simple" &&
    imported.entries.length === simpleAnime.entries.length &&
    imported.colliders.length === simpleAnime.colliders.length &&
    imported.components.length >= 1,
  "exportPhysicsProfileJson / importPhysicsProfileJson round-trips v2 and auto-upgrades into v3 ViceCloth groups",
);

// 8. ViceCloth & VicePhysics v3 Engine, Preset-Free UI Invariants, Tapered Colliders, Mesh Cloth Proxy Reduction & Re-skinning.
const indexHtml = readFileSync(new URL("../index.html", import.meta.url), "utf8");
check(
  !indexHtml.includes('id="physGameBone"') &&
    !indexHtml.includes('id="physPreset"') &&
    !indexHtml.includes('id="physPresetCards"'),
  "index.html has ZERO Target GTA VI Physics Bone dropdown and ZERO Physics Presets in Simple or Advanced mode",
);
check(
  indexHtml.includes('id="physModeSimple"') &&
    indexHtml.includes('id="physModeAdvanced"') &&
    indexHtml.includes('id="clothPaintHud"') &&
    indexHtml.includes('id="physCompSelect"'),
  "index.html includes Simple/Advanced mode switch, ViceCloth group selector, and floating 3D Cloth Vertex Paint HUD",
);

// DepthCurve & new ViceCloth solvers
const dc = makeDepthCurve(0.4, 1.0, 0.25, true);
check(Math.abs(evalDepthCurve(dc, 0) - 0.4) < 1e-5 && Math.abs(evalDepthCurve(dc, 1) - 0.1) < 1e-5, "evalDepthCurve interpolates Root->Tip cleanly");

const tcP = new THREE.Vector3(0.03, 0.5, 0);
projectTaperedCapsuleLimit(tcP, 0.02, new THREE.Vector3(0, 0, 0), new THREE.Vector3(0, 1, 0), 0.12, 0.04, false);
check(Math.abs(tcP.x - 0.10) < 1e-4, "JS projectTaperedCapsuleLimit (Outside) interpolates Start->End radius");

const tcPin = new THREE.Vector3(0.35, 0.5, 0);
projectTaperedCapsuleLimit(tcPin, 0.02, new THREE.Vector3(0, 0, 0), new THREE.Vector3(0, 1, 0), 0.20, 0.10, true);
check(Math.abs(tcPin.x - 0.13) < 1e-4, "JS projectTaperedCapsuleLimit (Inside) keeps particle inside tapered capsule");

const eA = new THREE.Vector3(-0.2, 0.04, 0), eB = new THREE.Vector3(0.2, 0.04, 0);
projectEdgeColliderLimit(eA, eB, 0.02, { type: "sphere", center: new THREE.Vector3(0, 0, 0), radius: 0.10, limitInside: false }, 1, 1);
check(eA.y > 0.11 && eB.y > 0.11, "JS projectEdgeColliderLimit lifts cloth edge midpoint out of sphere collider");

const tP = new THREE.Vector3(0, -0.5, 0);
solveTetherConstraint(tP, new THREE.Vector3(0, 0, 0), 0.25, 0.3, 1.02);
check(Math.abs(tP.length() - 0.255) < 1e-4, "JS solveTetherConstraint bounds over-stretched cloth particle");

const dA = new THREE.Vector3(0, 0, 0), dB = new THREE.Vector3(0.3, 0, 0);
solveDistanceConstraint(dA, dB, 0.15, 1.0, 0, 1);
check(Math.abs(dA.distanceTo(dB) - 0.15) < 1e-4 && dA.length() < 1e-6, "JS solveDistanceConstraint restores exact rest length");

const b0 = new THREE.Vector3(0, 0, 0), b1 = new THREE.Vector3(0, 1, 0), b2 = new THREE.Vector3(-1, 0.5, 0), b3 = new THREE.Vector3(0.5, 0.5, 0.866);
const bent = solveTriangleBendingConstraint(b0, b1, b2, b3, 0, 1, 0.8, [0, 0, 0, 1]);
check(bent && b3.z < 0.86 && b3.x > 0.50, "JS solveTriangleBendingConstraint restores dihedral fold angle");

const mbP = new THREE.Vector3(0, 0, -0.05);
solveMotionBoundsConstraint(mbP, new THREE.Vector3(0, 0, 0), new THREE.Vector3(0, 0, 1), { useMaxDistance: true, maxDistance: 0.2, useBackstop: true, backstopRadius: 0.15, backstopOffset: 0.01, stiffness: 1.0 });
check(mbP.z >= -0.011, "JS solveMotionBoundsConstraint Body Backstop prevents inward body tunneling");

const scPts = [
  { pos: new THREE.Vector3(0, 0, 0), invMass: 1, isFixed: false },
  { pos: new THREE.Vector3(0.01, 0, 0), invMass: 1, isFixed: false },
];
const scHits = solveSelfCollisionPass(scPts, [], 0.03, 1.0);
check(scHits === 1 && scPts[0].pos.distanceTo(scPts[1].pos) >= 0.0299, "JS solveSelfCollisionPass separates overlapping particles");

const sbState = { init: false, boneLen: 0.10 };
const sbBase = new THREE.Vector3(0, 0, 0);
const sbDir = new THREE.Vector3(0, 0, 1);
const sbParentQ = new THREE.Quaternion();
for (let f = 0; f < 10; f++) {
  solveSpringBoneStep(sbState, sbBase, sbDir, sbParentQ, {
    elasticity: 0.2, damping: 0.1, stiffness: 0.3, inert: 0.15,
    gravity: 0, externalForce: [0, -14, -18],
    limitDistance: 0.06, normalLimitRatio: 0.7, freezeAxis: "y",
  }, 1 / 60);
}
check(
  Math.abs(sbState.pos.y) < 1e-5 && (sbState.pos.z - 0.10) >= -0.06 * 0.3 - 1e-3,
  "JS solveSpringBoneStep honors freezeAxis and normalLimitRatio",
);

// Auto-detected v3 ViceCloth groups + Mesh Cloth proxy reduction + invisible slot allocation + fit() re-skinning!
const autoGroups = autoDetectViceClothGroups(src, map);
check(
  Object.keys(SIM_TYPES).length === 3 && autoGroups.length >= 2 &&
    autoGroups.some((c) => c.simType === "bone_cloth") &&
    autoGroups.some((c) => c.simType === "spring_bone"),
  `autoDetectViceClothGroups created ${autoGroups.length} ViceCloth groups (Bone Cloth + Spring Bone)`,
);

const simpleTuned = applySimpleClothControls(autoGroups, { stiffness: 0.65, damping: 0.25, gravity: 7.5, wind: 1.2, limitAngle: 48, useBackstop: true });
const tunedCloth = simpleTuned.find((c) => c.simType === "bone_cloth") || simpleTuned[0];
check(
  tunedCloth.params.force.gravity === 7.5 &&
    tunedCloth.params.wind.influence === 1.2 &&
    tunedCloth.params.motionBounds.useBackstop === true,
  "applySimpleClothControls tunes ViceCloth params cleanly without presets",
);

// Synthetic Mesh Cloth garment grid (5x5 vertices, top row Fixed, bottom rows Move)
const clothGeom = new THREE.PlaneGeometry(0.4, 0.4, 4, 4);
const clothMesh = new THREE.Mesh(clothGeom, new THREE.MeshStandardMaterial({ name: "SkirtMat" }));
clothMesh.name = "Skirt_Cloth_Mesh";
clothMesh.position.set(0, 0.7, 0.14);
clothMesh.updateMatrixWorld(true);
const autoAttrs = autoPaintClothMesh(clothMesh);
const proxy = buildClothProxyMesh(clothMesh, autoAttrs, { simpleDistance: 0.05, shapeDistance: 0.06, maxProxyNodes: 16 });
check(
  autoAttrs.some((a) => a === PAINT_ATTR.FIXED) &&
    autoAttrs.some((a) => a === PAINT_ATTR.MOVE) &&
    proxy && proxy.nodes.length >= 4 && proxy.distanceEdges.length >= 4 && proxy.tetherRoots.length >= 1,
  `autoPaintClothMesh + buildClothProxyMesh generated ${proxy?.nodes.length} proxy nodes, ${proxy?.distanceEdges.length} edges, ${proxy?.tetherRoots.length} tethers`,
);

// End-to-end fit() with v3 Bone Cloth + Spring Bone + Mesh Cloth (invisible slot allocation + v3 metadata + live Mesh Cloth preview!)
const meshClothGroup = makeViceClothGroup({
  id: "vc_mesh_test",
  name: "Body Mesh Cloth",
  simType: "mesh_cloth",
  region: "pelvis",
  sourceMeshes: [src.meshes[0].name || "mesh_0"],
});
const v3Comps = [...autoGroups, meshClothGroup];
const paintMaps = new Map();
const firstVertCount = src.meshes[0].geometry.attributes.position.count;
const samplePaint = new Uint8Array(firstVertCount);
for (let vi = 0; vi < firstVertCount; vi++) samplePaint[vi] = vi < Math.max(4, Math.floor(firstVertCount * 0.25)) ? PAINT_ATTR.FIXED : PAINT_ATTR.MOVE;
paintMaps.set(src.meshes[0].name || "mesh_0", samplePaint);

const fittedV3 = fit(src, map, TARGETS.female, {
  physicsMode: "advanced",
  physicsComponents: v3Comps,
  physicsPaintMaps: paintMaps,
  physicsColliders: cols,
});
const v3Meta = fittedV3.root.userData.characterswap.physics;
const v3JsonText = exportPhysicsProfileJson({
  mode: "advanced",
  components: fittedV3.physicsAlloc.components,
  entries: fittedV3.physicsAlloc.entries,
  colliders: cols,
  boneConstraints: [],
});
const v3Reimported = importPhysicsProfileJson(v3JsonText, src, TARGETS.female);
check(
  v3Meta?.version === 3 &&
    Array.isArray(v3Meta.components) &&
    v3Meta.components.some((c) => c.simType === "mesh_cloth" && Array.isArray(c.proxyNodes) && c.proxyNodes.length >= 2) &&
    v3Reimported.version === 3 &&
    v3Reimported.components.length === v3Meta.components.length,
  "fit() invisibly allocates GTA VI slots, binds Mesh Cloth proxy nodes, and round-trips v3 ViceCloth JSON",
);

const previewV3 = new PhysicsPreview(fittedV3, fittedV3.physicsAlloc.entries, {
  colliders: cols,
  components: fittedV3.physicsAlloc.components,
  meshClothProxies: fittedV3.physicsAlloc.meshClothProxies,
});
previewV3.shake(25);
for (let step = 0; step < 15; step++) previewV3.update(1 / 60, false);
check(
  previewV3.items.every((it) => Number.isFinite(it.tipPos.x)) &&
    previewV3.meshSims.length >= 1,
  "PhysicsPreview runs live Bone Cloth, Spring Bone, and real-time Mesh Cloth vertex deformation stably",
);

console.log(bad ? `${bad} failed` : "all good");
process.exit(bad ? 1 : 0);
