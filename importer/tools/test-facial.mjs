// Checks Facial Blendshapes & Rig Synthesis: autoFaceMap across ARKit/VRM/VRChat/MMD/bones,
// morph preservation & bone-weight synthesis during fit() (including +X/-X left/right split),
// serialization, and live FacialPreview animation + reset (npm test bundles it first).
import { readFileSync } from "node:fs";
import * as THREE from "three";
import { GLTFLoader } from "three/addons/loaders/GLTFLoader.js";
import { describeSource } from "../src/source.js";
import { autoMap } from "../src/bonemap.js";
import { fit } from "../src/fit.js";
import { TARGETS, rest } from "../src/skeleton.js";
import {
  ARKIT_52,
  ARKIT_PRESETS,
  FACIAL_BONE_TARGETS,
  autoFaceMap,
  synthesizeFacialRig,
  serializeFacial,
  FacialPreview,
} from "../src/facemap.js";

globalThis.self = globalThis;
let bad = 0;
const check = (ok, what) => (ok ? console.log("ok  ", what) : (bad++, console.log("FAIL", what)));

// 1. All 52 canonical Apple ARKit blendshapes + all 19 canonical GTA VI facial target bones exist.
check(ARKIT_52.length === 52 && new Set(ARKIT_52.map((c) => c.id)).size === 52, `ARKIT_52 defines all 52 unique Apple ARKit FACS blendshapes`);
check(Object.keys(FACIAL_BONE_TARGETS).length >= 19, `FACIAL_BONE_TARGETS defines ${Object.keys(FACIAL_BONE_TARGETS).length} GTA VI facial bones`);
for (const kind of ["male", "female"]) {
  const idx = rest(TARGETS[kind]).index;
  const missing = Object.values(FACIAL_BONE_TARGETS).filter((n) => !idx.has(n));
  check(missing.length === 0, `${kind} skeleton contains all ${Object.keys(FACIAL_BONE_TARGETS).length} FACIAL_BONE_TARGETS (missing: ${missing.join(",")})`);
}

// 2. autoFaceMap detects ALL 52 ARKit blendshapes, VRM expressions, VRChat, MMD Japanese, and source facial bones.
const mockSrc = (morphNames, boneNames = [], vrmExpressions = {}) => ({
  meshes: [{ morphTargetDictionary: Object.fromEntries(morphNames.map((n, i) => [n, i])) }],
  bones: boneNames.map((name) => ({ name })),
  vrmExpressions,
});

const all52Names = ARKIT_52.map((c) => c.id);
const fullArkit = autoFaceMap(mockSrc(all52Names));
check(fullArkit.arkit.size === 52, `autoFaceMap auto-matches 52 / 52 canonical ARKit blendshapes (got ${fullArkit.arkit.size})`);
check(
  fullArkit.morphs.get("jawOpen")?.includes("jawOpen") &&
    fullArkit.morphs.get("blinkL")?.includes("eyeBlinkLeft") &&
    fullArkit.morphs.get("blinkR")?.includes("eyeBlinkRight") &&
    fullArkit.morphs.get("mouthSmile")?.includes("mouthSmileLeft") &&
    fullArkit.morphs.get("browUp")?.includes("browInnerUp") &&
    fullArkit.morphs.get("eyeLookUp")?.includes("eyeLookUpLeft"),
  "autoFaceMap populates legacy channels alongside full ARKit 52 map",
);

const vrm = autoFaceMap(
  mockSrc(["Custom_OpenMouth", "Custom_EyesShut", "Custom_Joy"], ["Jaw", "LeftEye", "RightEye", "LeftEye_End", "Jaw_IK"], {
    aa: [{ morphName: "Custom_OpenMouth" }],
    blink: [{ morphName: "Custom_EyesShut" }],
    happy: [{ morphName: "Custom_Joy" }],
  }),
);
check(
  vrm.morphs.get("visemeAA")?.includes("Custom_OpenMouth") &&
    vrm.morphs.get("jawOpen")?.includes("Custom_OpenMouth") &&
    vrm.morphs.get("blinkL")?.includes("Custom_EyesShut") &&
    vrm.morphs.get("blinkR")?.includes("Custom_EyesShut") &&
    vrm.morphs.get("happy")?.includes("Custom_Joy"),
  "autoFaceMap honors VRM expression bindings and derives jawOpen from visemeAA",
);
check(
  vrm.bones.get("jaw") === 0 && vrm.bones.get("eyeL") === 1 && vrm.bones.get("eyeR") === 2 && vrm.bones.size === 3,
  "autoFaceMap detects Jaw/LeftEye/RightEye while skipping _End/_IK helpers",
);

const vrc = autoFaceMap(mockSrc(["vrc.v_aa", "vrc.v_ee", "vrc.v_ih", "vrc.v_oh", "vrc.v_ou", "vrc.blink_left", "vrc.blink_right"]));
check(
  ["visemeAA", "visemeEE", "visemeIH", "visemeOH", "visemeOU", "blinkL", "blinkR"].every((ch) => vrc.morphs.has(ch)),
  "autoFaceMap matches VRChat visemes & blinks",
);

const mmd = autoFaceMap(mockSrc(["あ", "い", "う", "え", "お", "まばたき", "にこり", "怒り"]));
check(
  ["visemeAA", "visemeIH", "visemeOU", "visemeEE", "visemeOH", "blinkL", "blinkR", "mouthSmile", "angry"].every((ch) => mmd.morphs.has(ch)),
  "autoFaceMap matches MMD Japanese morph names",
);

// 3. End-to-end fit() with morph targets: verify morph preservation, facial bone synthesis, left/right (+X/-X) split, and serialization.
const bytes = readFileSync(new URL("../test-assets/blocky_mixamo.glb", import.meta.url));
const gltf = await new GLTFLoader().parseAsync(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length), "");
const scene = gltf.scene;
scene.updateMatrixWorld(true);

let mesh = null;
scene.traverse((o) => {
  if (o.isSkinnedMesh && !mesh) mesh = o;
});

const g = mesh.geometry;
const pos = g.attributes.position;
const n = pos.count;

// blocky_mixamo.glb is in centimetres (height ~180 cm); grab head vertices (top 25 cm).
let maxY = -Infinity, minHeadY = Infinity;
for (let i = 0; i < n; i++) maxY = Math.max(maxY, pos.getY(i));
const headVerts = [];
for (let i = 0; i < n; i++) {
  if (pos.getY(i) >= maxY - 25) {
    headVerts.push(i);
    minHeadY = Math.min(minHeadY, pos.getY(i));
  }
}
const leftHeadVerts = headVerts.filter((i) => pos.getX(i) > 0.5);
const rightHeadVerts = headVerts.filter((i) => pos.getX(i) < -0.5);
check(leftHeadVerts.length > 0 && rightHeadVerts.length > 0, `found left (${leftHeadVerts.length}) and right (${rightHeadVerts.length}) head vertices for morph test`);

const jawDelta = new Float32Array(n * 3);
const blinkDelta = new Float32Array(n * 3);
const smileDelta = new Float32Array(n * 3);
const browDelta = new Float32Array(n * 3);
const midY = (minHeadY + maxY) * 0.5;

for (const i of headVerts) {
  const y = pos.getY(i);
  if (y <= midY) {
    // Lower face: jaw + lip corners (realistic overlap between jawOpen and mouthSmile)
    jawDelta[i * 3 + 1] = -3.5; // 3.5 cm jaw drop (becomes 0.035 m after fit() cm->m scaling)
    smileDelta[i * 3 + 1] = 1.0;
  } else {
    // Upper face: eyelids + eyebrows
    blinkDelta[i * 3 + 1] = -1.2; // 1.2 cm combined L+R blink morph
    browDelta[i * 3 + 1] = 0.8;
  }
}

g.morphTargetsRelative = true;
g.morphAttributes.position = [
  new THREE.BufferAttribute(jawDelta, 3),
  new THREE.BufferAttribute(blinkDelta, 3),
  new THREE.BufferAttribute(smileDelta, 3),
  new THREE.BufferAttribute(browDelta, 3),
];
mesh.morphTargetDictionary = { jawOpen: 0, blink: 1, mouthSmile: 2, browUp: 3 };
mesh.morphTargetInfluences = [0, 0, 0, 0];

const src = describeSource({ root: scene, animations: [], fileName: "blocky_face.glb", name: "blocky_face" });
const map = autoMap(src.info, TARGETS.male);
const faceMap = autoFaceMap(src);
check(faceMap.bakeToBones && faceMap.keepMouth, "autoFaceMap enables bakeToBones and keepMouth when jawOpen is present");

const fitted = fit(src, map, TARGETS.male, { facial: faceMap });
const fMesh = fitted.meshes[0];
check(
  fMesh.morphTargetDictionary?.jawOpen === 0 && fMesh.geometry.morphAttributes.position?.length === 4,
  "fit() preserves morphTargetDictionary and baked morphAttributes.position",
);

const boneIdx = (name) => fitted.skeleton.bones.findIndex((b) => b.name === name);
const idxJaw = boneIdx("FB_Jaw");
const idxLidL = boneIdx("FB_Retargeting_L_EyeLid");
const idxLidR = boneIdx("FB_Retargeting_R_EyeLid");
const idxBrowL = boneIdx("FB_Retargeting_L_EyebrowInner");
const idxLipL = boneIdx("FB_Retargeting_L_LipLower");

const fPos = fMesh.geometry.attributes.position;
const fsi = fMesh.geometry.attributes.skinIndex;
const fsw = fMesh.geometry.attributes.skinWeight;
const hasBoneWeight = (vi, targetBone) => {
  for (let c = 0; c < 4; c++) if (fsi.getComponent(vi, c) === targetBone && fsw.getComponent(vi, c) > 0.05) return true;
  return false;
};

let jawCount = 0, lidLOnLeft = 0, lidLOnRight = 0, lidROnRight = 0, lidROnLeft = 0, browLCount = 0, lipLCount = 0;
let maxWeightErr = 0;
const headCenterX = fitted.bones.get("SKEL_Head").getWorldPosition(new THREE.Vector3()).x;

for (let i = 0; i < fPos.count; i++) {
  const sum = fsw.getX(i) + fsw.getY(i) + fsw.getZ(i) + fsw.getW(i);
  maxWeightErr = Math.max(maxWeightErr, Math.abs(sum - 1));
  const x = fPos.getX(i) - headCenterX;
  if (hasBoneWeight(i, idxJaw)) jawCount++;
  if (hasBoneWeight(i, idxLidL)) {
    if (x >= -0.002) lidLOnLeft++;
    else lidLOnRight++;
  }
  if (hasBoneWeight(i, idxLidR)) {
    if (x <= 0.002) lidROnRight++;
    else lidROnLeft++;
  }
  if (hasBoneWeight(i, idxBrowL)) browLCount++;
  if (hasBoneWeight(i, idxLipL)) lipLCount++;
}

check(jawCount > 0, `synthesizeFacialRig weighted ${jawCount} vertices to FB_Jaw`);
check(lidLOnLeft > 0 && lidLOnRight === 0, `combined blink routed left (+X) vertices strictly to FB_Retargeting_L_EyeLid (${lidLOnLeft} L, ${lidLOnRight} R)`);
check(lidROnRight > 0 && lidROnLeft === 0, `combined blink routed right (-X) vertices strictly to FB_Retargeting_R_EyeLid (${lidROnRight} R, ${lidROnLeft} L)`);
check(browLCount > 0 && lipLCount > 0, `synthesizeFacialRig also weighted brows (${browLCount}) and lip corners (${lipLCount})`);
check(maxWeightErr < 1e-3, `skin weights remain normalized after facial synthesis (max err ${maxWeightErr.toExponential(2)})`);

const embedded = fitted.root.userData.characterswap.facial;
check(
  embedded?.hasFacial === true &&
    embedded.arkitCount >= 4 &&
    embedded.keepMouth === true &&
    embedded.jaw === "FB_Jaw" &&
    embedded.lidL === "FB_Retargeting_L_EyeLid" &&
    embedded.lidR === "FB_Retargeting_R_EyeLid" &&
    embedded.jawMaxDeg >= 12 &&
    embedded.jawMaxDeg <= 34,
  `root.userData.characterswap.facial serialized with arkitCount=${embedded?.arkitCount}, jawMaxDeg=${embedded?.jawMaxDeg}`,
);
check(serializeFacial(null) === null, "serializeFacial(null) returns null");

// 4. FacialPreview drives morphTargetInfluences + ARKit FACS presets + GTA VI facial bones and resets cleanly.
const preview = new FacialPreview();
preview.attach(fitted.root, faceMap);
const jawBone = fitted.bones.get("FB_Jaw");
const restJawQ = jawBone.quaternion.clone();

preview.setManual("jawOpen", 0.8);
preview.step(1 / 60);
const manualDeg = THREE.MathUtils.radToDeg(jawBone.quaternion.angleTo(restJawQ));
check(fMesh.morphTargetInfluences[0] >= 0.79 && manualDeg > 5, `FacialPreview manual jawOpen drives morph (${fMesh.morphTargetInfluences[0].toFixed(2)}) & FB_Jaw (${manualDeg.toFixed(1)} deg)`);

preview.setManual("jawOpen", 0);
preview.setPreset("surprised");
preview.step(1 / 60);
check(Object.keys(ARKIT_PRESETS).length >= 6 && fMesh.morphTargetInfluences[0] > 0.4, "FacialPreview FACS preset ('surprised') drives ARKit jawOpen morph");
preview.setPreset("neutral");

preview.setSpeaking(true);
let maxSpeechJaw = 0;
for (let s = 0; s < 40; s++) {
  preview.step(0.05);
  maxSpeechJaw = Math.max(maxSpeechJaw, fMesh.morphTargetInfluences[0]);
}
check(maxSpeechJaw > 0.3, `FacialPreview speaking mode modulates lip-sync jaw (peak ${maxSpeechJaw.toFixed(2)})`);

preview.reset();
check(
  fMesh.morphTargetInfluences.every((w) => w === 0) && jawBone.quaternion.angleTo(restJawQ) < 1e-5,
  "FacialPreview.reset() zeros all morphTargetInfluences and restores facial bone rest poses",
);

// Verify bakeToBones=false returns empty set cleanly.
const noBake = synthesizeFacialRig(fitted.root, { ...faceMap, bakeToBones: false }, TARGETS.male);
check(noBake.size === 0, "synthesizeFacialRig skips cleanly when bakeToBones=false");

console.log(bad ? `${bad} failed` : "all good");
process.exit(bad ? 1 : 0);
