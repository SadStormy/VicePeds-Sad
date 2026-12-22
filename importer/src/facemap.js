// Full Apple ARKit 52 FACS Facial Blendshape + VRM/VRChat/MMD mapping,
// 19-bone GTA VI facial rig synthesis (FB_* / FB_Retargeting_*), and live 3D ARKit lip-sync preview.
import * as THREE from "three";
import { rest } from "./skeleton.js";

// 19 Canonical GTA VI facial bones verified present in both skeleton_male.json and skeleton_female.json.
export const FACIAL_BONE_TARGETS = {
  jaw: "FB_Jaw",
  chin: "BM_Chin",
  eyeL: "FB_L_Eyeball",
  eyeR: "FB_R_Eyeball",
  lidL: "FB_Retargeting_L_EyeLid",
  lidR: "FB_Retargeting_R_EyeLid",
  browL: "FB_Retargeting_L_EyebrowInner",
  browR: "FB_Retargeting_R_EyebrowInner",
  browOutL: "FB_Retargeting_L_EyebrowOuter",
  browOutR: "FB_Retargeting_R_EyebrowOuter",
  lipUpper: "FB_Retargeting_C_LipUpper",
  lipUpperL: "FB_Retargeting_L_LipUpper",
  lipUpperR: "FB_Retargeting_R_LipUpper",
  lipLower: "FB_Retargeting_C_LipLower",
  lipCornerL: "FB_Retargeting_L_LipLower",
  lipCornerR: "FB_Retargeting_R_LipLower",
  cheekL: "FB_Retargeting_L_Cheek",
  cheekR: "FB_Retargeting_R_Cheek",
  nose: "FB_Retargeting_NoseTip",
  tongue: "FB_Tongue_Root",
};

// All 52 canonical Apple ARKit facial blendshapes (with FACS Action Units & GTA VI target bones).
export const ARKIT_52 = [
  // ---- Brows (5) ----
  { id: "browDownLeft", au: "AU4", label: "Brow Down L", group: "brow", boneRole: "browL", side: +1 },
  { id: "browDownRight", au: "AU4", label: "Brow Down R", group: "brow", boneRole: "browR", side: -1 },
  { id: "browInnerUp", au: "AU1", label: "Brow Inner Up", group: "brow", boneRole: "browL", side: 0 },
  { id: "browOuterUpLeft", au: "AU2", label: "Brow Outer Up L", group: "brow", boneRole: "browOutL", side: +1 },
  { id: "browOuterUpRight", au: "AU2", label: "Brow Outer Up R", group: "brow", boneRole: "browOutR", side: -1 },
  // ---- Eyes (14) ----
  { id: "eyeBlinkLeft", au: "AU45", label: "Eye Blink L", group: "eye", boneRole: "lidL", side: +1 },
  { id: "eyeBlinkRight", au: "AU45", label: "Eye Blink R", group: "eye", boneRole: "lidR", side: -1 },
  { id: "eyeLookDownLeft", au: "M64", label: "Eye Look Down L", group: "eye", boneRole: "eyeL", side: +1 },
  { id: "eyeLookDownRight", au: "M64", label: "Eye Look Down R", group: "eye", boneRole: "eyeR", side: -1 },
  { id: "eyeLookInLeft", au: "M62", label: "Eye Look In L", group: "eye", boneRole: "eyeL", side: +1 },
  { id: "eyeLookInRight", au: "M61", label: "Eye Look In R", group: "eye", boneRole: "eyeR", side: -1 },
  { id: "eyeLookOutLeft", au: "M61", label: "Eye Look Out L", group: "eye", boneRole: "eyeL", side: +1 },
  { id: "eyeLookOutRight", au: "M62", label: "Eye Look Out R", group: "eye", boneRole: "eyeR", side: -1 },
  { id: "eyeLookUpLeft", au: "M63", label: "Eye Look Up L", group: "eye", boneRole: "eyeL", side: +1 },
  { id: "eyeLookUpRight", au: "M63", label: "Eye Look Up R", group: "eye", boneRole: "eyeR", side: -1 },
  { id: "eyeSquintLeft", au: "AU7", label: "Eye Squint L", group: "eye", boneRole: "lidL", side: +1 },
  { id: "eyeSquintRight", au: "AU7", label: "Eye Squint R", group: "eye", boneRole: "lidR", side: -1 },
  { id: "eyeWideLeft", au: "AU5", label: "Eye Wide L", group: "eye", boneRole: "lidL", side: +1 },
  { id: "eyeWideRight", au: "AU5", label: "Eye Wide R", group: "eye", boneRole: "lidR", side: -1 },
  // ---- Jaw (4) ----
  { id: "jawForward", au: "AD29", label: "Jaw Forward", group: "jaw", boneRole: "jaw", side: 0 },
  { id: "jawLeft", au: "AD30", label: "Jaw Left", group: "jaw", boneRole: "jaw", side: +1 },
  { id: "jawOpen", au: "AU26", label: "Jaw Open", group: "jaw", boneRole: "jaw", side: 0 },
  { id: "jawRight", au: "AD30", label: "Jaw Right", group: "jaw", boneRole: "jaw", side: -1 },
  // ---- Mouth (23) ----
  { id: "mouthClose", au: "AU8", label: "Mouth Close", group: "mouth", boneRole: "lipLower", side: 0 },
  { id: "mouthFunnel", au: "AU22", label: "Mouth Funnel", group: "mouth", boneRole: "lipUpper", side: 0 },
  { id: "mouthPucker", au: "AU18", label: "Mouth Pucker", group: "mouth", boneRole: "lipUpper", side: 0 },
  { id: "mouthLeft", au: "MTH", label: "Mouth Left", group: "mouth", boneRole: "lipCornerL", side: +1 },
  { id: "mouthRight", au: "MTH", label: "Mouth Right", group: "mouth", boneRole: "lipCornerR", side: -1 },
  { id: "mouthSmileLeft", au: "AU12", label: "Mouth Smile L", group: "mouth", boneRole: "lipCornerL", side: +1 },
  { id: "mouthSmileRight", au: "AU12", label: "Mouth Smile R", group: "mouth", boneRole: "lipCornerR", side: -1 },
  { id: "mouthFrownLeft", au: "AU15", label: "Mouth Frown L", group: "mouth", boneRole: "lipCornerL", side: +1 },
  { id: "mouthFrownRight", au: "AU15", label: "Mouth Frown R", group: "mouth", boneRole: "lipCornerR", side: -1 },
  { id: "mouthDimpleLeft", au: "AU14", label: "Mouth Dimple L", group: "mouth", boneRole: "lipCornerL", side: +1 },
  { id: "mouthDimpleRight", au: "AU14", label: "Mouth Dimple R", group: "mouth", boneRole: "lipCornerR", side: -1 },
  { id: "mouthStretchLeft", au: "AU20", label: "Mouth Stretch L", group: "mouth", boneRole: "lipCornerL", side: +1 },
  { id: "mouthStretchRight", au: "AU20", label: "Mouth Stretch R", group: "mouth", boneRole: "lipCornerR", side: -1 },
  { id: "mouthRollLower", au: "AU28", label: "Mouth Roll Lower", group: "mouth", boneRole: "lipLower", side: 0 },
  { id: "mouthRollUpper", au: "AU28", label: "Mouth Roll Upper", group: "mouth", boneRole: "lipUpper", side: 0 },
  { id: "mouthShrugLower", au: "AU17", label: "Mouth Shrug Lower", group: "mouth", boneRole: "chin", side: 0 },
  { id: "mouthShrugUpper", au: "AU17", label: "Mouth Shrug Upper", group: "mouth", boneRole: "lipUpper", side: 0 },
  { id: "mouthPressLeft", au: "AU24", label: "Mouth Press L", group: "mouth", boneRole: "lipLower", side: +1 },
  { id: "mouthPressRight", au: "AU24", label: "Mouth Press R", group: "mouth", boneRole: "lipLower", side: -1 },
  { id: "mouthLowerDownLeft", au: "AU16", label: "Lower Lip Down L", group: "mouth", boneRole: "lipCornerL", side: +1 },
  { id: "mouthLowerDownRight", au: "AU16", label: "Lower Lip Down R", group: "mouth", boneRole: "lipCornerR", side: -1 },
  { id: "mouthUpperUpLeft", au: "AU10", label: "Upper Lip Up L", group: "mouth", boneRole: "lipUpperL", side: +1 },
  { id: "mouthUpperUpRight", au: "AU10", label: "Upper Lip Up R", group: "mouth", boneRole: "lipUpperR", side: -1 },
  // ---- Cheeks, Nose & Tongue (6) ----
  { id: "cheekPuff", au: "AD34", label: "Cheek Puff", group: "cheek", boneRole: "cheekL", side: 0 },
  { id: "cheekSquintLeft", au: "AU6", label: "Cheek Squint L", group: "cheek", boneRole: "cheekL", side: +1 },
  { id: "cheekSquintRight", au: "AU6", label: "Cheek Squint R", group: "cheek", boneRole: "cheekR", side: -1 },
  { id: "noseSneerLeft", au: "AU9", label: "Nose Sneer L", group: "cheek", boneRole: "nose", side: +1 },
  { id: "noseSneerRight", au: "AU9", label: "Nose Sneer R", group: "cheek", boneRole: "nose", side: -1 },
  { id: "tongueOut", au: "AD19", label: "Tongue Out", group: "cheek", boneRole: "tongue", side: 0 },
];

export const ARKIT_SET = new Set(ARKIT_52.map((x) => x.id));

// Core viseme & summary channels (preserved for backward compatibility with VRM/VRChat/MMD workflows).
export const FACIAL_CHANNELS = [
  { id: "jawOpen", label: "Jaw open", group: "lip", boneRole: "jaw" },
  { id: "visemeAA", label: "Viseme AA (ah)", group: "lip", boneRole: "jaw" },
  { id: "visemeEE", label: "Viseme EE (eh)", group: "lip", boneRole: "lipCornerL" },
  { id: "visemeIH", label: "Viseme IH (ih)", group: "lip", boneRole: "lipUpper" },
  { id: "visemeOH", label: "Viseme OH (oh)", group: "lip", boneRole: "jaw" },
  { id: "visemeOU", label: "Viseme OU (oo)", group: "lip", boneRole: "lipLower" },
  { id: "mouthSmile", label: "Smile", group: "expr", boneRole: "lipCornerL" },
  { id: "mouthFrown", label: "Frown", group: "expr", boneRole: "lipCornerL" },
  { id: "blinkL", label: "Blink left", group: "eye", boneRole: "lidL" },
  { id: "blinkR", label: "Blink right", group: "eye", boneRole: "lidR" },
  { id: "eyeLookUp", label: "Eye look up", group: "eye", boneRole: "eyeL" },
  { id: "eyeLookDown", label: "Eye look down", group: "eye", boneRole: "eyeL" },
  { id: "eyeLookLeft", label: "Eye look left", group: "eye", boneRole: "eyeL" },
  { id: "eyeLookRight", label: "Eye look right", group: "eye", boneRole: "eyeL" },
  { id: "browUp", label: "Brows up", group: "expr", boneRole: "browL" },
  { id: "browDown", label: "Brows down / furrow", group: "expr", boneRole: "browL" },
  { id: "cheekSquint", label: "Cheek squint", group: "expr", boneRole: "cheekL" },
  { id: "happy", label: "Happy / Joy", group: "expr", boneRole: "lipCornerL" },
  { id: "angry", label: "Angry", group: "expr", boneRole: "browL" },
  { id: "sad", label: "Sad / Sorrow", group: "expr", boneRole: "browL" },
  { id: "surprised", label: "Surprised", group: "expr", boneRole: "jaw" },
];

// Normalize morph target name for flexible ARKit matching: "Eye_Blink_L", "eyeBlink_L", "blendShape1.eyeBlinkLeft" -> "eyeblinkleft".
function normArkitKey(name) {
  let s = String(name || "").split(/[.:/|]/).pop().trim();
  // Expand trailing _L/_R or .L/.R into Left/Right
  s = s.replace(/([_\s-])l$/i, "left").replace(/([_\s-])r$/i, "right");
  // Handle prefix L_/R_ -> ...left / ...right
  if (/^l[_\s-]/i.test(s)) s = s.slice(2) + "left";
  else if (/^r[_\s-]/i.test(s)) s = s.slice(2) + "right";
  return s.toLowerCase().replace(/[^a-z0-9]/g, "");
}

// Build lookup map of normalized ARKit keys + common CC4/MetaHuman/DAZ/Blender/VRM aliases -> canonical ARKit 52 id.
const ARKIT_ALIAS_MAP = (() => {
  const m = new Map();
  for (const spec of ARKIT_52) {
    m.set(spec.id.toLowerCase(), spec.id);
    // Also support suffixless left/right swapped orders (e.g. leftEyeBlink -> eyeBlinkLeft)
    if (spec.id.endsWith("Left")) m.set("left" + spec.id.slice(0, -4).toLowerCase(), spec.id);
    if (spec.id.endsWith("Right")) m.set("right" + spec.id.slice(0, -5).toLowerCase(), spec.id);
  }
  const extra = {
    mouthopen: "jawOpen",
    openmouth: "jawOpen",
    blinkleft: "eyeBlinkLeft",
    blinkright: "eyeBlinkRight",
    vrcblinkleft: "eyeBlinkLeft",
    vrcblinkright: "eyeBlinkRight",
    fcleyeclosel: "eyeBlinkLeft",
    fcleyecloser: "eyeBlinkRight",
    eyelookdownl: "eyeLookDownLeft",
    eyelookdownr: "eyeLookDownRight",
    eyelookinl: "eyeLookInLeft",
    eyelookinr: "eyeLookInRight",
    eyelookoutl: "eyeLookOutLeft",
    eyelookoutr: "eyeLookOutRight",
    eyelookupl: "eyeLookUpLeft",
    eyelookupr: "eyeLookUpRight",
    eyesquintl: "eyeSquintLeft",
    eyesquintr: "eyeSquintRight",
    eyewidel: "eyeWideLeft",
    eyewider: "eyeWideRight",
    browdownl: "browDownLeft",
    browdownr: "browDownRight",
    browouterupl: "browOuterUpLeft",
    browouterupr: "browOuterUpRight",
    browinnerupl: "browInnerUp",
    browinnerupr: "browInnerUp",
    mouthsmilel: "mouthSmileLeft",
    mouthsmiler: "mouthSmileRight",
    mouthfrownl: "mouthFrownLeft",
    mouthfrownr: "mouthFrownRight",
    mouthdimplel: "mouthDimpleLeft",
    mouthdimpler: "mouthDimpleRight",
    mouthstretchl: "mouthStretchLeft",
    mouthstretchr: "mouthStretchRight",
    mouthpressl: "mouthPressLeft",
    mouthpressr: "mouthPressRight",
    mouthlowerdownl: "mouthLowerDownLeft",
    mouthlowerdownr: "mouthLowerDownRight",
    mouthupperupl: "mouthUpperUpLeft",
    mouthupperupr: "mouthUpperUpRight",
    cheeksquintl: "cheekSquintLeft",
    cheeksquintr: "cheekSquintRight",
    nosesneerl: "noseSneerLeft",
    nosesneerr: "noseSneerRight",
    tongue: "tongueOut",
  };
  for (const [k, v] of Object.entries(extra)) m.set(k, v);
  return m;
})();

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
  ["jaw", /(^|[_\s.\-])(jaw|lower[_\s-]?jaw|fb_jaw|mandible)([_\s.\-0-9]|$)/i],
  ["chin", /(^|[_\s.\-])(chin|bm_chin)([_\s.\-0-9]|$)/i],
  ["eyeL", /(^|[_\s.\-])(l|left)[_\s.\-]*(eye|eyeball)|eye[_\s.\-]*(l|left)($|[_\s.\-0-9])|左目/i],
  ["eyeR", /(^|[_\s.\-])(r|right)[_\s.\-]*(eye|eyeball)|eye[_\s.\-]*(r|right)($|[_\s.\-0-9])|右目/i],
  ["lidL", /(^|[_\s.\-])(l|left)[_\s.\-]*(eyelid|lid)|lid[_\s.\-]*(upper)?[_\s.\-]*(l|left)/i],
  ["lidR", /(^|[_\s.\-])(r|right)[_\s.\-]*(eyelid|lid)|lid[_\s.\-]*(upper)?[_\s.\-]*(r|right)/i],
  ["browOutL", /(^|[_\s.\-])(l|left)[_\s.\-]*(eyebrow|brow)[_\s.\-]*outer/i],
  ["browOutR", /(^|[_\s.\-])(r|right)[_\s.\-]*(eyebrow|brow)[_\s.\-]*outer/i],
  ["browL", /(^|[_\s.\-])(l|left)[_\s.\-]*(eyebrow|brow)|brow[_\s.\-]*(l|left)/i],
  ["browR", /(^|[_\s.\-])(r|right)[_\s.\-]*(eyebrow|brow)|brow[_\s.\-]*(r|right)/i],
  ["cheekL", /(^|[_\s.\-])(l|left)[_\s.\-]*cheek|cheek[_\s.\-]*(l|left)/i],
  ["cheekR", /(^|[_\s.\-])(r|right)[_\s.\-]*cheek|cheek[_\s.\-]*(r|right)/i],
  ["nose", /(^|[_\s.\-])(nose|nosetip)([_\s.\-0-9]|$)/i],
  ["tongue", /(^|[_\s.\-])tongue([_\s.\-0-9]|$)/i],
];

// Detects all 52 ARKit blendshapes, legacy VRM/VRChat/MMD channels, and source facial bones on SRC.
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
  const arkit = new Map();
  const addMorph = (ch, name) => {
    if (!morphs.has(ch)) morphs.set(ch, []);
    if (!morphs.get(ch).includes(name)) morphs.get(ch).push(name);
  };
  const addArkit = (id, name) => {
    if (!arkit.has(id)) arkit.set(id, []);
    if (!arkit.get(id).includes(name)) arkit.get(id).push(name);
  };

  // 1. Direct ARKit 52 matching across all morph target names.
  for (const name of allMorphNames) {
    const key = normArkitKey(name);
    const hit = ARKIT_ALIAS_MAP.get(key);
    if (hit) addArkit(hit, name);
  }

  // 2. VRM 1.0 / 0.x expression bindings when available on src.vrmExpressions.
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
        addArkit("eyeBlinkLeft", mName);
        addArkit("eyeBlinkRight", mName);
      } else {
        addMorph(mapped, mName);
      }
    }
  }

  // 3. Pattern-match morph target names for summary channels & visemes.
  for (const name of allMorphNames) {
    for (const [ch, patterns] of MORPH_PATTERNS) {
      if (patterns.some((re) => re.test(name))) {
        if (ch === "blinkBoth") {
          addMorph("blinkL", name);
          addMorph("blinkR", name);
          addArkit("eyeBlinkLeft", name);
          addArkit("eyeBlinkRight", name);
        } else {
          addMorph(ch, name);
        }
        break;
      }
    }
  }

  // Cross-populate summary channels <-> ARKit 52 so both APIs stay 100% in sync!
  const bridge = [
    ["jawOpen", "jawOpen"],
    ["eyeBlinkLeft", "blinkL"],
    ["eyeBlinkRight", "blinkR"],
    ["mouthSmileLeft", "mouthSmile"],
    ["mouthSmileRight", "mouthSmile"],
    ["mouthFrownLeft", "mouthFrown"],
    ["mouthFrownRight", "mouthFrown"],
    ["browInnerUp", "browUp"],
    ["browOuterUpLeft", "browUp"],
    ["browOuterUpRight", "browUp"],
    ["browDownLeft", "browDown"],
    ["browDownRight", "browDown"],
    ["cheekSquintLeft", "cheekSquint"],
    ["cheekSquintRight", "cheekSquint"],
    ["eyeLookUpLeft", "eyeLookUp"],
    ["eyeLookDownLeft", "eyeLookDown"],
    ["eyeLookOutLeft", "eyeLookLeft"],
    ["eyeLookOutRight", "eyeLookRight"],
    ["mouthFunnel", "visemeOH"],
    ["mouthPucker", "visemeOU"],
  ];
  const alreadyArkit = new Set([...arkit.values()].flat());
  for (const [akId, chId] of bridge) {
    for (const mName of arkit.get(akId) || []) addMorph(chId, mName);
  }
  for (const [akId, chId] of bridge) {
    if (!arkit.has(akId) && morphs.has(chId)) {
      for (const mName of morphs.get(chId)) {
        if (!alreadyArkit.has(mName)) addArkit(akId, mName);
      }
    }
  }
  if (!morphs.has("jawOpen") && morphs.has("visemeAA")) {
    morphs.set("jawOpen", [...morphs.get("visemeAA")]);
  }
  if (!arkit.has("jawOpen") && morphs.has("jawOpen")) {
    for (const mName of morphs.get("jawOpen")) addArkit("jawOpen", mName);
  }

  // 4. Detect source facial bones (skipping eye-end / IK helpers).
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

  const hasAny = arkit.size > 0 || morphs.size > 0 || bones.size > 0;
  return {
    arkit,
    morphs,
    bones,
    allMorphNames,
    bakeToBones: hasAny,
    keepMouth: arkit.has("jawOpen") || arkit.has("tongueOut") || morphs.has("jawOpen") || morphs.has("visemeAA") || bones.has("jaw"),
    calibrated: {
      jawMaxDeg: 22.0,
      eyeMaxH: 22.0,
      eyeMaxV: 15.0,
      lipAmp: 1.0,
      blinkAmp: 1.0,
      browAmp: 1.0,
      cheekAmp: 1.0,
      noseAmp: 1.0,
      tongueAmp: 1.0,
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

// Synthesizes GTA VI facial bone weights on fitted SkinnedMeshes across all 19 FB_* / FB_Retargeting_*
// facial bones from ARKit 52 & legacy morph deltas so RAGE 9's bone-only .zdd format animates full FACS expressions!
export function synthesizeFacialRig(fittedRoot, faceMap, target) {
  const usedBones = new Set();
  if (!faceMap || !faceMap.bakeToBones) return usedBones;

  const { index: targetIdx, pos: targetPos } = rest(target);
  const resolveBone = (role) => {
    const name = FACIAL_BONE_TARGETS[role];
    return name && targetIdx.has(name) ? { name, idx: targetIdx.get(name) } : null;
  };

  for (const role of faceMap.bones?.keys?.() || []) {
    const b = resolveBone(role);
    if (b) usedBones.add(b.name);
  }

  const headBone = targetIdx.get("SKEL_Head");
  const headPos = headBone !== undefined ? targetPos[headBone] : new THREE.Vector3(0, 1.6, 0);
  const boneMap = Object.fromEntries(Object.keys(FACIAL_BONE_TARGETS).map((role) => [role, resolveBone(role)]));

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

    const getAttr = (...ids) => {
      for (const id of ids) {
        for (const n of faceMap.arkit?.get?.(id) || []) {
          if (dict[n] !== undefined && morphPos[dict[n]]) return morphPos[dict[n]];
        }
        for (const n of faceMap.morphs?.get?.(id) || []) {
          if (dict[n] !== undefined && morphPos[dict[n]]) return morphPos[dict[n]];
        }
      }
      return null;
    };

    const applyMorphToBone = (attr, boneInfo, scaleFactor = 1.0, sideFilter = 0) => {
      if (!attr || !boneInfo) return 0;
      let peak = 0;
      const n = basePos.count;
      for (let i = 0; i < n; i++) {
        const mag = Math.hypot(attr.getX(i), attr.getY(i), attr.getZ(i));
        if (mag > peak) peak = mag;
      }
      if (peak < 0.0005) return 0;
      let touched = 0;
      for (let i = 0; i < n; i++) {
        const mag = Math.hypot(attr.getX(i), attr.getY(i), attr.getZ(i));
        if (mag < peak * 0.12) continue;
        if (sideFilter !== 0) {
          const x = basePos.getX(i) - headPos.x;
          // In GTA VI model space, +X is character's left and -X is character's right.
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

    // 1. Jaw & Chin (jawOpen, jawForward, jawLeft, jawRight, mouthShrugLower)
    const jawAttr = getAttr("jawOpen", "visemeAA", "visemeOH");
    if (jawAttr && boneMap.jaw) {
      const p = applyMorphToBone(jawAttr, boneMap.jaw, 0.90, 0);
      if (p > maxJawDisp) maxJawDisp = p;
    }
    applyMorphToBone(getAttr("mouthShrugLower"), boneMap.chin, 0.70, 0);

    // 2. Eyelids (eyeBlinkLeft/Right, eyeSquintLeft/Right, eyeWideLeft/Right)
    const blinkL = getAttr("eyeBlinkLeft", "blinkL", "eyeSquintLeft", "eyeWideLeft");
    const blinkR = getAttr("eyeBlinkRight", "blinkR", "eyeSquintRight", "eyeWideRight");
    if (blinkL && blinkR && blinkL === blinkR) {
      applyMorphToBone(blinkL, boneMap.lidL, 0.85, +1);
      applyMorphToBone(blinkR, boneMap.lidR, 0.85, -1);
    } else {
      applyMorphToBone(blinkL, boneMap.lidL, 0.85, 0);
      applyMorphToBone(blinkR, boneMap.lidR, 0.85, 0);
    }

    // 3. Eyebrows Inner & Outer (browInnerUp, browDownLeft/Right, browOuterUpLeft/Right)
    const browInL = getAttr("browDownLeft", "browInnerUp", "browUp", "browDown");
    const browInR = getAttr("browDownRight", "browInnerUp", "browUp", "browDown");
    applyMorphToBone(browInL, boneMap.browL, 0.75, +1);
    applyMorphToBone(browInR, boneMap.browR, 0.75, -1);
    applyMorphToBone(getAttr("browOuterUpLeft"), boneMap.browOutL, 0.75, +1);
    applyMorphToBone(getAttr("browOuterUpRight"), boneMap.browOutR, 0.75, -1);

    // 4. Upper & Lower Lips + Mouth Corners (all 23 ARKit mouth shapes)
    applyMorphToBone(getAttr("mouthFunnel", "mouthPucker", "mouthRollUpper", "mouthShrugUpper", "visemeIH"), boneMap.lipUpper, 0.68, 0);
    applyMorphToBone(getAttr("mouthUpperUpLeft"), boneMap.lipUpperL, 0.68, +1);
    applyMorphToBone(getAttr("mouthUpperUpRight"), boneMap.lipUpperR, 0.68, -1);
    applyMorphToBone(getAttr("mouthClose", "mouthRollLower", "visemeOU"), boneMap.lipLower, 0.68, 0);

    const cornerL = getAttr("mouthSmileLeft", "mouthStretchLeft", "mouthFrownLeft", "mouthDimpleLeft", "mouthLowerDownLeft", "mouthSmile", "happy", "visemeEE");
    const cornerR = getAttr("mouthSmileRight", "mouthStretchRight", "mouthFrownRight", "mouthDimpleRight", "mouthLowerDownRight", "mouthSmile", "happy", "visemeEE");
    applyMorphToBone(cornerL, boneMap.lipCornerL, 0.66, +1);
    applyMorphToBone(cornerR, boneMap.lipCornerR, 0.66, -1);

    // 5. Cheeks, Nose Sneer, and Tongue
    const cheekL = getAttr("cheekSquintLeft", "cheekPuff", "cheekSquint");
    const cheekR = getAttr("cheekSquintRight", "cheekPuff", "cheekSquint");
    applyMorphToBone(cheekL, boneMap.cheekL, 0.60, +1);
    applyMorphToBone(cheekR, boneMap.cheekR, 0.60, -1);
    applyMorphToBone(getAttr("noseSneerLeft", "noseSneerRight"), boneMap.nose, 0.65, 0);
    applyMorphToBone(getAttr("tongueOut"), boneMap.tongue, 0.85, 0);

    skinIdx.needsUpdate = true;
    skinW.needsUpdate = true;
  });

  if (maxJawDisp > 0.002) {
    const deg = (maxJawDisp / 0.085) * (180 / Math.PI);
    faceMap.calibrated.jawMaxDeg = Math.round(Math.max(12, Math.min(34, deg)) * 10) / 10;
  }

  return usedBones;
}

// Serializes full ARKit 52 + 19-bone GTA VI facial metadata for root.userData.characterswap.facial & facial.json.
export function serializeFacial(faceMap, usedBones = new Set()) {
  if (!faceMap) return null;
  const bones = [...usedBones];
  const arkitCount = faceMap.arkit?.size || 0;
  const hasAny = bones.length > 0 || arkitCount > 0 || (faceMap.morphs?.size || 0) > 0 || (faceMap.bones?.size || 0) > 0;
  if (!hasAny) return null;
  const has = (role) => {
    const g = FACIAL_BONE_TARGETS[role];
    return g && (usedBones.has(g) || faceMap.bones?.has?.(role)) ? g : "";
  };
  return {
    hasFacial: true,
    arkitCount,
    keepMouth: !!faceMap.keepMouth,
    jaw: has("jaw") || (faceMap.bakeToBones && (faceMap.arkit?.has?.("jawOpen") || faceMap.morphs?.has?.("jawOpen")) ? FACIAL_BONE_TARGETS.jaw : ""),
    chin: has("chin"),
    eyeL: has("eyeL"),
    eyeR: has("eyeR"),
    lidL: has("lidL"),
    lidR: has("lidR"),
    browL: has("browL"),
    browR: has("browR"),
    browOutL: has("browOutL"),
    browOutR: has("browOutR"),
    lipUpper: has("lipUpper"),
    lipUpperL: has("lipUpperL"),
    lipUpperR: has("lipUpperR"),
    lipLower: has("lipLower"),
    lipCornerL: has("lipCornerL"),
    lipCornerR: has("lipCornerR"),
    cheekL: has("cheekL"),
    cheekR: has("cheekR"),
    nose: has("nose"),
    tongue: has("tongue"),
    jawMaxDeg: faceMap.calibrated?.jawMaxDeg ?? 22.0,
    eyeMaxH: faceMap.calibrated?.eyeMaxH ?? 22.0,
    eyeMaxV: faceMap.calibrated?.eyeMaxV ?? 15.0,
    lipAmp: faceMap.calibrated?.lipAmp ?? 1.0,
    blinkAmp: faceMap.calibrated?.blinkAmp ?? 1.0,
    bones,
    arkit: Object.fromEntries([...(faceMap.arkit || new Map()).entries()].map(([k, v]) => [k, [...v]])),
    channels: Object.fromEntries([...(faceMap.morphs || new Map()).entries()].map(([k, v]) => [k, [...v]])),
  };
}

// FACS ARKit 52 Expression presets for instant Importer testing.
export const ARKIT_PRESETS = {
  neutral: {},
  smile: { mouthSmileLeft: 0.9, mouthSmileRight: 0.9, cheekSquintLeft: 0.55, cheekSquintRight: 0.55, mouthDimpleLeft: 0.35, mouthDimpleRight: 0.35 },
  angry: { browDownLeft: 0.9, browDownRight: 0.9, noseSneerLeft: 0.7, noseSneerRight: 0.7, eyeSquintLeft: 0.55, eyeSquintRight: 0.55, mouthPressLeft: 0.5, mouthPressRight: 0.5, mouthFrownLeft: 0.45, mouthFrownRight: 0.45 },
  sad: { browInnerUp: 0.85, mouthFrownLeft: 0.8, mouthFrownRight: 0.8, mouthShrugLower: 0.5 },
  surprised: { browInnerUp: 0.9, browOuterUpLeft: 0.85, browOuterUpRight: 0.85, eyeWideLeft: 0.9, eyeWideRight: 0.9, jawOpen: 0.65 },
  sneer: { noseSneerLeft: 0.95, noseSneerRight: 0.95, mouthUpperUpLeft: 0.75, mouthUpperUpRight: 0.75, eyeSquintLeft: 0.4, eyeSquintRight: 0.4 },
  pucker: { mouthPucker: 0.95, mouthFunnel: 0.25, jawOpen: 0.12 },
  funnel: { mouthFunnel: 0.95, jawOpen: 0.45 },
  tongue: { jawOpen: 0.45, tongueOut: 0.95 },
};

// Live viewport ARKit 52 facial & multi-phoneme lip-sync preview.
export class FacialPreview {
  constructor() {
    this.root = null;
    this.faceMap = null;
    this.speaking = false;
    this.time = 0;
    this.preset = "neutral";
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

  setPreset(name) {
    this.preset = name in ARKIT_PRESETS ? name : "neutral";
    this.apply(this.time);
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
    this.preset = "neutral";
    this.manual = { jawOpen: 0, blink: 0, smile: 0, brow: 0, gazeX: 0, gazeY: 0 };
  }

  step(dt) {
    if (!this.root || !this.faceMap) return;
    const active = this.speaking || this.preset !== "neutral" || Object.values(this.manual).some((v) => Math.abs(v) > 1e-3);
    if (!active) return;
    this.time += Math.min(dt, 0.05);
    this.apply(this.time);
  }

  apply(t) {
    if (!this.root || !this.faceMap) return;
    const ak = {};
    const addAk = (id, v) => { if (v > 1e-4) ak[id] = Math.min(1, Math.max(ak[id] || 0, v)); };

    // Apply ARKit preset first
    for (const [id, v] of Object.entries(ARKIT_PRESETS[this.preset] || {})) addAk(id, v);

    let jaw = Math.max(this.manual.jawOpen, ak.jawOpen || 0);
    let blink = this.manual.blink;
    let smile = this.manual.smile;
    let brow = this.manual.brow;
    const gazeX = this.manual.gazeX;
    const gazeY = this.manual.gazeY;
    let visAA = jaw, visEE = 0, visOH = 0, visOU = 0;

    if (this.speaking) {
      const phrase = 0.5 + 0.5 * Math.sin(t * 1.4);
      const syl = Math.max(0, Math.sin(t * 14.0) * 0.6 + Math.sin(t * 9.3 + 1.1) * 0.4);
      const env = phrase > 0.18 ? syl : 0;
      jaw = Math.max(jaw, env * 0.82);
      visAA = env * (0.5 + 0.5 * Math.sin(t * 3.1));
      visEE = env * Math.max(0, Math.sin(t * 4.7 + 1.4)) * 0.7;
      visOH = env * Math.max(0, Math.sin(t * 3.9 + 2.5)) * 0.8;
      visOU = env * Math.max(0, Math.sin(t * 5.2 + 0.4)) * 0.6;
      addAk("jawOpen", jaw);
      addAk("mouthFunnel", visOH * 0.85);
      addAk("mouthPucker", visOU * 0.85);
      addAk("mouthStretchLeft", visEE * 0.65);
      addAk("mouthStretchRight", visEE * 0.65);
      addAk("mouthLowerDownLeft", visAA * 0.55);
      addAk("mouthLowerDownRight", visAA * 0.55);
      addAk("mouthUpperUpLeft", visEE * 0.35);
      addAk("mouthUpperUpRight", visEE * 0.35);
      addAk("mouthClose", env < 0.08 ? 0.35 : 0);
      const phase = t % 3.4;
      if (phase < 0.14) blink = Math.max(blink, Math.sin((phase / 0.14) * Math.PI));
      brow = Math.max(brow, env * 0.25);
    }

    addAk("jawOpen", jaw);
    addAk("eyeBlinkLeft", blink);
    addAk("eyeBlinkRight", blink);
    if (smile > 0) addAk("mouthSmileLeft", smile), addAk("mouthSmileRight", smile);
    if (smile < 0) addAk("mouthFrownLeft", -smile), addAk("mouthFrownRight", -smile);
    if (brow > 0) addAk("browInnerUp", brow), addAk("browOuterUpLeft", brow * 0.8), addAk("browOuterUpRight", brow * 0.8);
    if (brow < 0) addAk("browDownLeft", -brow), addAk("browDownRight", -brow);
    if (gazeX < 0) addAk("eyeLookOutLeft", -gazeX), addAk("eyeLookInRight", -gazeX);
    if (gazeX > 0) addAk("eyeLookInLeft", gazeX), addAk("eyeLookOutRight", gazeX);
    if (gazeY > 0) addAk("eyeLookUpLeft", gazeY), addAk("eyeLookUpRight", gazeY);
    if (gazeY < 0) addAk("eyeLookDownLeft", -gazeY), addAk("eyeLookDownRight", -gazeY);

    const legacy = {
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

    // 1. Drive real morphTargetInfluences (both ARKit 52 and legacy channels).
    this.root.traverse((o) => {
      if (!o.isMesh || !o.morphTargetDictionary || !o.morphTargetInfluences) return;
      o.morphTargetInfluences.fill(0);
      const applyMap = (mapObj, weightObj) => {
        for (const [id, val] of Object.entries(weightObj)) {
          if (!(val > 1e-4)) continue;
          for (const name of mapObj?.get?.(id) || []) {
            const idx = o.morphTargetDictionary[name];
            if (idx !== undefined) o.morphTargetInfluences[idx] = Math.min(1, Math.max(o.morphTargetInfluences[idx], val));
          }
        }
      };
      applyMap(this.faceMap.arkit, ak);
      applyMap(this.faceMap.morphs, legacy);
    });

    // 2. Drive all 19 synthesized/mapped GTA VI facial bones from the ARKit 52 FACS weights.
    const deg = Math.PI / 180;
    const setBoneRot = (role, rxDeg, ryDeg, rzDeg) => {
      const b = this.bonesByRole.get(role), base = this.restQuat.get(role);
      if (!b || !base) return;
      const dq = new THREE.Quaternion().setFromEuler(new THREE.Euler(rxDeg * deg, ryDeg * deg, rzDeg * deg, "XYZ"));
      b.quaternion.copy(base).multiply(dq);
    };
    const w = (k) => ak[k] || 0;
    const jawDeg = (this.faceMap.calibrated?.jawMaxDeg ?? 22) * w("jawOpen");
    const jawSide = (w("jawLeft") - w("jawRight")) * 8;
    setBoneRot("jaw", jawDeg, jawSide, 0);
    setBoneRot("chin", -w("mouthShrugLower") * 10, 0, 0);
    setBoneRot("eyeL", -gazeY * 15, gazeX * 22, 0);
    setBoneRot("eyeR", -gazeY * 15, gazeX * 22, 0);
    setBoneRot("lidL", (w("eyeBlinkLeft") * 28 + w("eyeSquintLeft") * 10 - w("eyeWideLeft") * 10), 0, 0);
    setBoneRot("lidR", (w("eyeBlinkRight") * 28 + w("eyeSquintRight") * 10 - w("eyeWideRight") * 10), 0, 0);
    setBoneRot("browL", (w("browDownLeft") * 11 - w("browInnerUp") * 11), 0, (w("browInnerUp") * 6 - w("browDownLeft") * 6));
    setBoneRot("browR", (w("browDownRight") * 11 - w("browInnerUp") * 11), 0, -(w("browInnerUp") * 6 - w("browDownRight") * 6));
    setBoneRot("browOutL", -w("browOuterUpLeft") * 11, 0, w("browOuterUpLeft") * 5);
    setBoneRot("browOutR", -w("browOuterUpRight") * 11, 0, -w("browOuterUpRight") * 5);
    setBoneRot("lipUpper", -(w("mouthFunnel") * 8 + w("mouthPucker") * 6), 0, 0);
    setBoneRot("lipUpperL", -w("mouthUpperUpLeft") * 10, 0, 0);
    setBoneRot("lipUpperR", -w("mouthUpperUpRight") * 10, 0, 0);
    setBoneRot("lipLower", (w("mouthLowerDownLeft") + w("mouthLowerDownRight")) * 5 - w("mouthClose") * 6, 0, 0);
    const smL = w("mouthSmileLeft") - w("mouthFrownLeft");
    const smR = w("mouthSmileRight") - w("mouthFrownRight");
    setBoneRot("lipCornerL", -smL * 10, 0, smL * 11 + w("mouthStretchLeft") * 8);
    setBoneRot("lipCornerR", -smR * 10, 0, -(smR * 11 + w("mouthStretchRight") * 8));
    setBoneRot("cheekL", -w("cheekSquintLeft") * 8, 0, w("cheekPuff") * 10);
    setBoneRot("cheekR", -w("cheekSquintRight") * 8, 0, -w("cheekPuff") * 10);
    setBoneRot("nose", -(w("noseSneerLeft") + w("noseSneerRight")) * 5, 0, 0);
    setBoneRot("tongue", w("tongueOut") * 22, 0, 0);
  }
}
