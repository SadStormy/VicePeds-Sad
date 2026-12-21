// Facial blendshape & facial-bone mapping, morph-to-GTA-VI-facial-bone synthesis,
// and live 3D facial/lip-sync viewport preview.
import * as THREE from "three";
import { rest } from "./skeleton.js";

// Canonical GTA VI facial bones verified present in both skeleton_male.json and skeleton_female.json.
export const FACIAL_BONE_TARGETS = {
  jaw: "FB_Jaw",
  eyeL: "FB_L_Eyeball",
  eyeR: "FB_R_Eyeball",
  lidL: "FB_Retargeting_L_EyeLid",
  lidR: "FB_Retargeting_R_EyeLid",
  browL: "FB_Retargeting_L_EyebrowInner",
  browR: "FB_Retargeting_R_EyebrowInner",
  browOutL: "FB_Retargeting_L_EyebrowOuter",
  browOutR: "FB_Retargeting_R_EyebrowOuter",
  lipUpper: "FB_Retargeting_C_LipUpper",
  lipLower: "FB_Retargeting_C_LipLower",
  lipCornerL: "FB_Retargeting_L_LipLower",
  lipCornerR: "FB_Retargeting_R_LipLower",
  cheekL: "FB_Retargeting_L_Cheek",
  cheekR: "FB_Retargeting_R_Cheek",
  chin: "BM_Chin",
  tongue: "FB_Tongue_Root",
};

export const FACIAL_CHANNELS = [
  // Lip-sync & mouth visemes
  { id: "jawOpen", label: "Jaw open", group: "lip", boneRole: "jaw" },
  { id: "visemeAA", label: "Viseme AA (ah)", group: "lip", boneRole: "jaw" },
  { id: "visemeEE", label: "Viseme EE (eh)", group: "lip", boneRole: "lipCornerL" },
  { id: "visemeIH", label: "Viseme IH (ih)", group: "lip", boneRole: "lipUpper" },
  { id: "visemeOH", label: "Viseme OH (oh)", group: "lip", boneRole: "jaw" },
  { id: "visemeOU", label: "Viseme OU (oo)", group: "lip", boneRole: "lipLower" },
  { id: "mouthSmile", label: "Smile", group: "expr", boneRole: "lipCornerL" },
  { id: "mouthFrown", label: "Frown", group: "expr", boneRole: "lipCornerL" },
  // Eyes & gaze
  { id: "blinkL", label: "Blink left", group: "eye", boneRole: "lidL" },
  { id: "blinkR", label: "Blink right", group: "eye", boneRole: "lidR" },
  { id: "eyeLookUp", label: "Eye look up", group: "eye", boneRole: "eyeL" },
  { id: "eyeLookDown", label: "Eye look down", group: "eye", boneRole: "eyeL" },
  { id: "eyeLookLeft", label: "Eye look left", group: "eye", boneRole: "eyeL" },
  { id: "eyeLookRight", label: "Eye look right", group: "eye", boneRole: "eyeL" },
  // Brows & expressions
  { id: "browUp", label: "Brows up", group: "expr", boneRole: "browL" },
  { id: "browDown", label: "Brows down / furrow", group: "expr", boneRole: "browL" },
  { id: "cheekSquint", label: "Cheek squint", group: "expr", boneRole: "cheekL" },
  { id: "happy", label: "Happy / Joy", group: "expr", boneRole: "lipCornerL" },
  { id: "angry", label: "Angry", group: "expr", boneRole: "browL" },
  { id: "sad", label: "Sad / Sorrow", group: "expr", boneRole: "browL" },
  { id: "surprised", label: "Surprised", group: "expr", boneRole: "jaw" },
];

// Pattern matchers covering ARKit 52, VRM 0.x/1.0, VRChat vrc.v_*, CC4/DAZ/Mixamo, and MMD Japanese morph names.
const MORPH_PATTERNS = [
  ["jawOpen", [/^jaw[_\s-]?open$/i, /^mouth[_\s-]?open$/i, /^open[_\s-]?mouth$/i]],
  ["visemeAA", [/^(vrc\.v_)?aa$/i, /^a$/i, /^viseme[_\s-]?aa$/i, /^mth[_\s-]?a$/i, /^mouth[_\s-]?a$/i, /^fcl_mth_a$/i, /^あ$/]],
  ["visemeEE", [/^(vrc\.v_)?ee?$/i, /^viseme[_\s-]?e$/i, /^mth[_\s-]?e$/i, /^mouth[_\s-]?e$/i, /^え$/]],
  ["visemeIH", [/^(vrc\.v_)?ih?$/i, /^viseme[_\s-]?i$/i, /^mth[_\s-]?i$/i, /^mouth[_\s-]?i$/i, /^い$/]],
  ["visemeOH", [/^(vrc\.v_)?oh?$/i, /^viseme[_\s-]?o$/i, /^mth[_\s-]?o$/i, /^mouth[_\s-]?o$/i, /^お$/]],
  ["visemeOU", [/^(vrc\.v_)?ou$/i, /^u$/i, /^viseme[_\s-]?u$/i, /^mth[_\s-]?u$/i, /^mouth[_\s-]?u$/i, /^mouth[_\s-]?(pucker|funnel)$/i, /^う$/]],
  ["mouthSmile", [/mouth[_\s-]?smile/i, /^smile/i, /^fcl_mth_fun/i, /^にこり$/, /^笑い$/]],
  ["mouthFrown", [/mouth[_\s-]?frown/i, /^frown/i, /^mouth[_\s-]?sad/i]],
  ["blinkL", [/eye[_\s-]?blink[_\s-]?(l|left)/i, /blink[_\s-]?(l|left)/i, /vrc\.blink[_\s-]?left/i, /^fcl_eye_close_l/i, /^ウィンク$/]],
  ["blinkR", [/eye[_\s-]?blink[_\s-]?(r|right)/i, /blink[_\s-]?(r|right)/i, /vrc\.blink[_\s-]?right/i, /^fcl_eye_close_r/i, /^ウィンク右$/]],
  ["blinkBoth", [/^blink$/i, /^eye[_\s-]?blink$/i, /^eyes?[_\s-]?closed?$/i, /^fcl_eye_close$/i, /^まばたき$/]],
  ["eyeLookUp", [/eye[_\s-]?look[_\s-]?up/i, /^look[_\s-]?up$/i]],
  ["eyeLookDown", [/eye[_\s-]?look[_\s-]?down/i, /^look[_\s-]?down$/i]],
  ["eyeLookLeft", [/eye[_\s-]?look[_\s-]?(out[_\s-]?left|in[_\s-]?right|left)/i, /^look[_\s-]?left$/i]],
  ["eyeLookRight", [/eye[_\s-]?look[_\s-]?(out[_\s-]?right|in[_\s-]?left|right)/i, /^look[_\s-]?right$/i]],
  ["browUp", [/brow[_\s-]?(inner|outer)?[_\s-]?up/i, /^brow[_\s-]?raise/i, /^fcl_brw_surprised/i]],
  ["browDown", [/brow[_\s-]?down/i, /^brow[_\s-]?furrow/i, /^fcl_brw_angry/i]],
  ["cheekSquint", [/cheek[_\s-]?(squint|puff)/i]],
  ["happy", [/^(happy|joy|fun|fcl_all_joy|fcl_all_fun)$/i]],
  ["angry", [/^(angry|anger|mad|fcl_all_angry|怒り)$/i]],
  ["sad", [/^(sad|sorrow|fcl_all_sorrow|困る)$/i]],
  ["surprised", [/^(surprised|surprise|shock|fcl_all_surprised|びっくり)$/i]],
];

const FACIAL_BONE_PATTERNS = [
  ["jaw", /(^|[_\s.\-])(jaw|chin|lower[_\s-]?jaw|fb_jaw|mandible)([_\s.\-0-9]|$)/i],
  ["eyeL", /(^|[_\s.\-])(l|left)[_\s.\-]*(eye|eyeball)|eye[_\s.\-]*(l|left)($|[_\s.\-0-9])|左目/i],
  ["eyeR", /(^|[_\s.\-])(r|right)[_\s.\-]*(eye|eyeball)|eye[_\s.\-]*(r|right)($|[_\s.\-0-9])|右目/i],
  ["lidL", /(^|[_\s.\-])(l|left)[_\s.\-]*(eyelid|lid)|lid[_\s.\-]*(upper)?[_\s.\-]*(l|left)/i],
  ["lidR", /(^|[_\s.\-])(r|right)[_\s.\-]*(eyelid|lid)|lid[_\s.\-]*(upper)?[_\s.\-]*(r|right)/i],
  ["browL", /(^|[_\s.\-])(l|left)[_\s.\-]*(eyebrow|brow)|brow[_\s.\-]*(l|left)/i],
  ["browR", /(^|[_\s.\-])(r|right)[_\s.\-]*(eyebrow|brow)|brow[_\s.\-]*(r|right)/i],
  ["tongue", /(^|[_\s.\-])tongue([_\s.\-0-9]|$)/i],
];

// Detects blendshapes (morph targets), VRM expressions, and source facial bones on SRC.
export function autoFaceMap(src) {
  const allMorphNames = [];
  const seenMorph = new Set();
  for (const mesh of src?.meshes || []) {
    const dict = mesh.morphTargetDictionary;
    if (!dict) continue;
    for (const name of Object.keys(dict)) {
      if (!seenMorph.has(name)) {
        seenMorph.add(name);
        allMorphNames.push(name);
      }
    }
  }

  const morphs = new Map();
  const addMorph = (ch, name) => {
    if (!morphs.has(ch)) morphs.set(ch, []);
    if (!morphs.get(ch).includes(name)) morphs.get(ch).push(name);
  };

  // 1. Prefer explicit VRM 1.0 / 0.x expression bindings when available on src.vrmExpressions.
  const vrmAlias = {
    aa: "visemeAA", a: "visemeAA",
    ih: "visemeIH", i: "visemeIH",
    ou: "visemeOU", u: "visemeOU",
    ee: "visemeEE", e: "visemeEE",
    oh: "visemeOH", o: "visemeOH",
    blinkleft: "blinkL", blink_l: "blinkL",
    blinkright: "blinkR", blink_r: "blinkR",
    blink: "blinkBoth",
    lookup: "eyeLookUp", lookdown: "eyeLookDown", lookleft: "eyeLookLeft", lookright: "eyeLookRight",
    happy: "happy", joy: "happy", fun: "happy",
    angry: "angry", sad: "sad", sorrow: "sad", surprised: "surprised",
  };
  for (const [exprName, bindings] of Object.entries(src?.vrmExpressions || {})) {
    const mapped = vrmAlias[exprName.toLowerCase()];
    if (!mapped) continue;
    for (const b of bindings || []) {
      const mName = b.morphName;
      if (!mName || !seenMorph.has(mName)) continue;
      if (mapped === "blinkBoth") {
        addMorph("blinkL", mName);
        addMorph("blinkR", mName);
      } else {
        addMorph(mapped, mName);
      }
    }
  }

  // 2. Pattern-match morph target names directly.
  for (const name of allMorphNames) {
    for (const [ch, patterns] of MORPH_PATTERNS) {
      if (patterns.some((re) => re.test(name))) {
        if (ch === "blinkBoth") {
          addMorph("blinkL", name);
          addMorph("blinkR", name);
        } else {
          addMorph(ch, name);
        }
        break;
      }
    }
  }
  // If jawOpen wasn't found directly, fall back to visemeAA.
  if (!morphs.has("jawOpen") && morphs.has("visemeAA")) {
    morphs.set("jawOpen", [...morphs.get("visemeAA")]);
  }

  // 3. Detect source facial bones (skipping bones that are merely eye-end / IK helpers).
  const bones = new Map();
  for (let i = 0; i < (src?.bones?.length || 0); i++) {
    const name = src.bones[i].name || "";
    if (/(end$|nub$|ik|target|ctrl|driver|lash)/i.test(name)) continue;
    for (const [role, re] of FACIAL_BONE_PATTERNS) {
      if (!bones.has(role) && re.test(name)) {
        bones.set(role, i);
        break;
      }
    }
  }

  const hasAny = morphs.size > 0 || bones.size > 0;
  return {
    morphs,
    bones,
    allMorphNames,
    bakeToBones: hasAny,
    keepMouth: morphs.has("jawOpen") || morphs.has("visemeAA") || bones.has("jaw"),
    calibrated: {
      jawMaxDeg: 22.0,
      eyeMaxH: 22.0,
      eyeMaxV: 15.0,
      lipAmp: 1.0,
      blinkAmp: 1.0,
    },
  };
}

// Injects a weighted bone influence onto vertex VI of a SkinnedMesh geometry, keeping top 4 weights normalized.
function blendVertexWeight(skinIdx, skinW, vi, boneIndex, weight) {
  if (!(weight > 0.01)) return;
  const w = Math.min(0.95, Math.max(0, weight));
  const ids = [skinIdx.getX(vi), skinIdx.getY(vi), skinIdx.getZ(vi), skinIdx.getW(vi)];
  const ws = [skinW.getX(vi), skinW.getY(vi), skinW.getZ(vi), skinW.getW(vi)];
  const existing = ids.indexOf(boneIndex);
  if (existing >= 0) {
    ws[existing] = Math.max(ws[existing], w);
  } else {
    // Scale down existing weights to make room and drop the smallest slot.
    let minSlot = 0;
    for (let k = 1; k < 4; k++) if (ws[k] < ws[minSlot]) minSlot = k;
    const scale = 1 - w;
    for (let k = 0; k < 4; k++) ws[k] *= scale;
    ids[minSlot] = boneIndex;
    ws[minSlot] = w;
  }
  const sum = ws[0] + ws[1] + ws[2] + ws[3] || 1;
  skinIdx.setXYZW(vi, ids[0], ids[1], ids[2], ids[3]);
  skinW.setXYZW(vi, ws[0] / sum, ws[1] / sum, ws[2] / sum, ws[3] / sum);
}

// Synthesizes GTA VI facial bone weights on fitted SkinnedMeshes from source blendshape deltas,
// so RAGE 9's bone-only .zdd format can animate jaw, lip corners, eyelids, and eyebrows at runtime!
export function synthesizeFacialRig(fittedRoot, faceMap, target) {
  const usedBones = new Set();
  if (!faceMap || !faceMap.bakeToBones) return usedBones;

  const { index: targetIdx, pos: targetPos } = rest(target);
  const resolveBone = (role) => {
    const name = FACIAL_BONE_TARGETS[role];
    return name && targetIdx.has(name) ? { name, idx: targetIdx.get(name) } : null;
  };

  // Mark any facial bones that came directly from mapped source facial bones.
  for (const role of faceMap.bones?.keys?.() || []) {
    const b = resolveBone(role);
    if (b) usedBones.add(b.name);
  }

  const headBone = targetIdx.get("SKEL_Head");
  const jawBone = resolveBone("jaw");
  const lidLBone = resolveBone("lidL");
  const lidRBone = resolveBone("lidR");
  const browLBone = resolveBone("browL");
  const browRBone = resolveBone("browR");
  const lipCornerLBone = resolveBone("lipCornerL");
  const lipCornerRBone = resolveBone("lipCornerR");
  const headPos = headBone !== undefined ? targetPos[headBone] : new THREE.Vector3(0, 1.6, 0);

  let maxJawDisp = 0;

  fittedRoot.traverse((obj) => {
    if (!obj.isSkinnedMesh || !obj.geometry) return;
    const geo = obj.geometry;
    const dict = obj.morphTargetDictionary;
    const morphPos = geo.morphAttributes?.position;
    const skinIdx = geo.attributes.skinIndex;
    const skinW = geo.attributes.skinWeight;
    const basePos = geo.attributes.position;
    if (!dict || !morphPos?.length || !skinIdx || !skinW || !basePos) return;

    const getAttr = (channelId) => {
      const names = faceMap.morphs?.get?.(channelId) || [];
      for (const n of names) {
        if (dict[n] !== undefined && morphPos[dict[n]]) return morphPos[dict[n]];
      }
      return null;
    };

    const applyMorphToBone = (attr, boneInfo, scaleFactor = 1.0, sideFilter = 0) => {
      if (!attr || !boneInfo) return 0;
      let peak = 0;
      const n = basePos.count;
      for (let i = 0; i < n; i++) {
        const dx = attr.getX(i), dy = attr.getY(i), dz = attr.getZ(i);
        const mag = Math.hypot(dx, dy, dz);
        if (mag > peak) peak = mag;
      }
      if (peak < 0.0005) return 0;
      let touched = 0;
      for (let i = 0; i < n; i++) {
        const dx = attr.getX(i), dy = attr.getY(i), dz = attr.getZ(i);
        const mag = Math.hypot(dx, dy, dz);
        if (mag < peak * 0.12) continue;
        if (sideFilter !== 0) {
          const x = basePos.getX(i) - headPos.x;
          // In GTA VI model space, +X is the character's left side and -X is the right side.
          if (sideFilter > 0 && x < -0.002) continue;
          if (sideFilter < 0 && x > 0.002) continue;
        }
        const weight = Math.min(0.92, (mag / peak) * scaleFactor);
        blendVertexWeight(skinIdx, skinW, i, boneInfo.idx, weight);
        touched++;
      }
      if (touched > 0) usedBones.add(boneInfo.name);
      return peak;
    };

    const jawAttr = getAttr("jawOpen") || getAttr("visemeAA") || getAttr("visemeOH");
    if (jawAttr && jawBone) {
      const p = applyMorphToBone(jawAttr, jawBone, 0.90, 0);
      if (p > maxJawDisp) maxJawDisp = p;
    }

    const blinkLAttr = getAttr("blinkL");
    const blinkRAttr = getAttr("blinkR");
    if (blinkLAttr && blinkRAttr && blinkLAttr === blinkRAttr) {
      // Combined blink morph: split left/right by X coordinate relative to head center.
      applyMorphToBone(blinkLAttr, lidLBone, 0.85, +1);
      applyMorphToBone(blinkRAttr, lidRBone, 0.85, -1);
    } else {
      applyMorphToBone(blinkLAttr, lidLBone, 0.85, 0);
      applyMorphToBone(blinkRAttr, lidRBone, 0.85, 0);
    }

    const browAttr = getAttr("browUp") || getAttr("browDown");
    if (browAttr) {
      applyMorphToBone(browAttr, browLBone, 0.75, +1);
      applyMorphToBone(browAttr, browRBone, 0.75, -1);
    }

    const smileAttr = getAttr("mouthSmile") || getAttr("happy") || getAttr("visemeEE");
    if (smileAttr) {
      applyMorphToBone(smileAttr, lipCornerLBone, 0.65, +1);
      applyMorphToBone(smileAttr, lipCornerRBone, 0.65, -1);
    }

    skinIdx.needsUpdate = true;
    skinW.needsUpdate = true;
  });

  // Calibrate jaw opening angle from observed morph arc length (assuming ~8.5 cm jaw lever arm).
  if (maxJawDisp > 0.002) {
    const deg = (maxJawDisp / 0.085) * (180 / Math.PI);
    faceMap.calibrated.jawMaxDeg = Math.round(Math.max(12, Math.min(34, deg)) * 10) / 10;
  }

  return usedBones;
}

// Serializes the facial rig metadata embedded into root.userData.characterswap.facial and facial.json.
export function serializeFacial(faceMap, usedBones = new Set()) {
  if (!faceMap) return null;
  const bones = [...usedBones];
  const hasAny = bones.length > 0 || (faceMap.morphs?.size || 0) > 0 || (faceMap.bones?.size || 0) > 0;
  if (!hasAny) return null;
  const has = (role) => {
    const g = FACIAL_BONE_TARGETS[role];
    return g && (usedBones.has(g) || faceMap.bones?.has?.(role)) ? g : "";
  };
  return {
    hasFacial: true,
    keepMouth: !!faceMap.keepMouth,
    jaw: has("jaw") || (faceMap.bakeToBones && faceMap.morphs?.has?.("jawOpen") ? FACIAL_BONE_TARGETS.jaw : ""),
    eyeL: has("eyeL"),
    eyeR: has("eyeR"),
    lidL: has("lidL"),
    lidR: has("lidR"),
    browL: has("browL"),
    browR: has("browR"),
    lipCornerL: has("lipCornerL"),
    lipCornerR: has("lipCornerR"),
    jawMaxDeg: faceMap.calibrated?.jawMaxDeg ?? 22.0,
    eyeMaxH: faceMap.calibrated?.eyeMaxH ?? 22.0,
    eyeMaxV: faceMap.calibrated?.eyeMaxV ?? 15.0,
    lipAmp: faceMap.calibrated?.lipAmp ?? 1.0,
    blinkAmp: faceMap.calibrated?.blinkAmp ?? 1.0,
    bones,
    channels: Object.fromEntries([...(faceMap.morphs || new Map()).entries()].map(([k, v]) => [k, [...v]])),
  };
}

// Live viewport facial & lip-sync preview (drives real morphTargetInfluences + facial bones).
export class FacialPreview {
  constructor() {
    this.root = null;
    this.faceMap = null;
    this.speaking = false;
    this.time = 0;
    this.manual = { jawOpen: 0, blink: 0, smile: 0, brow: 0, gazeX: 0, gazeY: 0 };
    this.restQuat = new Map();
    this.bonesByRole = new Map();
  }

  attach(root, faceMap) {
    this.reset();
    this.root = root || null;
    this.faceMap = faceMap || null;
    this.restQuat.clear();
    this.bonesByRole.clear();
    if (!root) return;
    const byName = new Map();
    root.traverse((o) => {
      if (o.isBone) byName.set(o.name, o);
    });
    for (const [role, gameName] of Object.entries(FACIAL_BONE_TARGETS)) {
      const b = byName.get(gameName);
      if (b) {
        this.bonesByRole.set(role, b);
        this.restQuat.set(role, b.quaternion.clone());
      }
    }
  }

  setManual(key, value) {
    if (key in this.manual) this.manual[key] = Number(value) || 0;
  }

  setSpeaking(on) {
    this.speaking = !!on;
    if (!on) this.apply(0);
  }

  reset() {
    if (this.root) {
      this.root.traverse((o) => {
        if (o.isMesh && o.morphTargetInfluences) o.morphTargetInfluences.fill(0);
      });
    }
    for (const [role, q] of this.restQuat) {
      const b = this.bonesByRole.get(role);
      if (b) b.quaternion.copy(q);
    }
    this.speaking = false;
    this.manual = { jawOpen: 0, blink: 0, smile: 0, brow: 0, gazeX: 0, gazeY: 0 };
  }

  step(dt) {
    if (!this.root || !this.faceMap) return;
    const active = this.speaking || Object.values(this.manual).some((v) => Math.abs(v) > 1e-3);
    if (!active) return;
    this.time += Math.min(dt, 0.05);
    this.apply(this.time);
  }

  apply(t) {
    if (!this.root || !this.faceMap) return;
    let jaw = this.manual.jawOpen;
    let blink = this.manual.blink;
    let smile = this.manual.smile;
    let brow = this.manual.brow;
    let gazeX = this.manual.gazeX;
    let gazeY = this.manual.gazeY;
    let visAA = jaw, visEE = 0, visOH = 0, visOU = 0;

    if (this.speaking) {
      // Natural multi-syllable speech cadence (~4.5 Hz syllables + phrasing pauses).
      const phrase = 0.5 + 0.5 * Math.sin(t * 1.4);
      const syl = Math.max(0, Math.sin(t * 14.0) * 0.6 + Math.sin(t * 9.3 + 1.1) * 0.4);
      const env = phrase > 0.18 ? syl : 0;
      jaw = Math.max(jaw, env * 0.85);
      visAA = env * (0.5 + 0.5 * Math.sin(t * 3.1));
      visEE = env * Math.max(0, Math.sin(t * 4.7 + 1.4)) * 0.7;
      visOH = env * Math.max(0, Math.sin(t * 3.9 + 2.5)) * 0.8;
      visOU = env * Math.max(0, Math.sin(t * 5.2 + 0.4)) * 0.6;
      // Natural blink every ~3.4 s (140 ms asymmetric blink).
      const phase = t % 3.4;
      if (phase < 0.14) blink = Math.max(blink, Math.sin((phase / 0.14) * Math.PI));
      // Subtle expressive brow lift while speaking.
      brow = Math.max(brow, env * 0.25);
    }

    const weights = {
      jawOpen: jaw,
      visemeAA: visAA,
      visemeEE: visEE,
      visemeIH: visEE * 0.6,
      visemeOH: visOH,
      visemeOU: visOU,
      blinkL: blink,
      blinkR: blink,
      mouthSmile: Math.max(0, smile),
      mouthFrown: Math.max(0, -smile),
      browUp: Math.max(0, brow),
      browDown: Math.max(0, -brow),
      eyeLookLeft: Math.max(0, -gazeX),
      eyeLookRight: Math.max(0, gazeX),
      eyeLookUp: Math.max(0, gazeY),
      eyeLookDown: Math.max(0, -gazeY),
    };

    // 1. Drive actual morph targets if present on the viewport meshes.
    this.root.traverse((o) => {
      if (!o.isMesh || !o.morphTargetDictionary || !o.morphTargetInfluences) return;
      o.morphTargetInfluences.fill(0);
      for (const [ch, val] of Object.entries(weights)) {
        if (!(val > 1e-4)) continue;
        for (const name of this.faceMap.morphs?.get?.(ch) || []) {
          const idx = o.morphTargetDictionary[name];
          if (idx !== undefined) o.morphTargetInfluences[idx] = Math.min(1, Math.max(o.morphTargetInfluences[idx], val));
        }
      }
    });

    // 2. Drive synthesized/mapped GTA VI facial bones with additive local Euler offsets.
    const deg = Math.PI / 180;
    const setBoneRot = (role, rxDeg, ryDeg, rzDeg) => {
      const b = this.bonesByRole.get(role), base = this.restQuat.get(role);
      if (!b || !base) return;
      const dq = new THREE.Quaternion().setFromEuler(new THREE.Euler(rxDeg * deg, ryDeg * deg, rzDeg * deg, "XYZ"));
      b.quaternion.copy(base).multiply(dq);
    };
    const jawDeg = (this.faceMap.calibrated?.jawMaxDeg ?? 22) * jaw;
    setBoneRot("jaw", jawDeg, 0, 0);
    setBoneRot("eyeL", -gazeY * 15, gazeX * 22, 0);
    setBoneRot("eyeR", -gazeY * 15, gazeX * 22, 0);
    setBoneRot("lidL", blink * 28, 0, 0);
    setBoneRot("lidR", blink * 28, 0, 0);
    setBoneRot("browL", -brow * 12, 0, brow * 6);
    setBoneRot("browR", -brow * 12, 0, -brow * 6);
    setBoneRot("lipCornerL", -smile * 10, 0, smile * 12);
    setBoneRot("lipCornerR", -smile * 10, 0, -smile * 12);
  }
}
