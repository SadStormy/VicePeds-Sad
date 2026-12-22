// Dynamic bone (jiggle) physics: unlimited auto-detection (VRM SpringBone + name heuristics),
// expanded 140+ GTA VI secondary physics bone pool (+ any unused non-primary skeleton bone),
// parent-chain hierarchy, asymmetric anti-clipping limits, wind/airflow drag, L<->R mirroring,
// and a live 3D analytically damped spring-pendulum preview matching plugin/src/jiggle.cpp.
import * as THREE from "three";
import { rest } from "./skeleton.js";

// Informational runtime active-slot budget for upstream ViceHook (kMaxBones = 64; VicePeds reserves 56).
// Mapping is UNLIMITED: settled/sleeping bones consume 0 runtime slots and active bones multiplex by priority & amplitude.
export const RUNTIME_ACTIVE_SLOT_BUDGET = 56;
// Kept as Infinity for backward compatibility with any external code checking MAX_PHYSICS_BONES.
export const MAX_PHYSICS_BONES = Number.POSITIVE_INFINITY;

export const PHYSICS_PRESETS = {
  soft_tissue: {
    id: "soft_tissue",
    label: "Soft tissue (breast / glute)",
    stiffness: 20,
    damping: 0.42,
    gravity: 0.22,
    inertia: 1.0,
    wind: 0.0,
    maxAngle: 18,
    pitchMin: -6,   // prevents inward ribcage/torso clipping
    pitchMax: 20,
    yawScale: 0.55,
    rollScale: 0.75,
    stretch: 0.022,
  },
  hair_soft: {
    id: "hair_soft",
    label: "Loose hair / bangs",
    stiffness: 12,
    damping: 0.32,
    gravity: 0.65,
    inertia: 1.1,
    wind: 0.45,
    maxAngle: 38,
    pitchMin: -28,
    pitchMax: 40,
    yawScale: 0.70,
    rollScale: 1.0,
    stretch: 0,
  },
  ponytail: {
    id: "ponytail",
    label: "Ponytail / braid / twintail",
    stiffness: 9,
    damping: 0.28,
    gravity: 0.85,
    inertia: 1.25,
    wind: 0.65,
    maxAngle: 55,
    pitchMin: -32,
    pitchMax: 58,
    yawScale: 0.75,
    rollScale: 1.0,
    stretch: 0,
  },
  cloth: {
    id: "cloth",
    label: "Cloth (skirt / coat / cape)",
    stiffness: 10,
    damping: 0.36,
    gravity: 0.80,
    inertia: 1.15,
    wind: 0.55,
    maxAngle: 42,
    pitchMin: -10,  // soft inward stop prevents skirt clipping into thighs
    pitchMax: 46,
    yawScale: 0.65,
    rollScale: 0.90,
    stretch: 0,
  },
  accessory: {
    id: "accessory",
    label: "Accessory (ears / tail / charm)",
    stiffness: 16,
    damping: 0.34,
    gravity: 0.40,
    inertia: 1.0,
    wind: 0.30,
    maxAngle: 35,
    pitchMin: -35,
    pitchMax: 35,
    yawScale: 0.70,
    rollScale: 1.0,
    stretch: 0,
  },
};

// Verified GTA VI skeleton bones available as dynamic physics targets, grouped by anatomical parent.
// Filtered against target.bones at runtime so male-only / female-only bones are handled seamlessly.
export const PHYSICS_SLOTS = [
  // ---- Chest / Breast / Pecs (22) ----
  { game: "SEC_L_Full_Breast", label: "Left breast (main)", region: "chest", side: "L" },
  { game: "SEC_L_Mid_Breast", label: "Left breast (mid)", region: "chest", side: "L" },
  { game: "BM_L_Breast", label: "Left breast (base)", region: "chest", side: "L" },
  { game: "BM_L_Top_Breast", label: "Left breast (top)", region: "chest", side: "L" },
  { game: "BM_L_Bot_Breast", label: "Left breast (bottom)", region: "chest", side: "L" },
  { game: "PH_L_Breast", label: "Left breast (aux)", region: "chest", side: "L" },
  { game: "SEC_R_Full_Breast", label: "Right breast (main)", region: "chest", side: "R" },
  { game: "SEC_R_Mid_Breast", label: "Right breast (mid)", region: "chest", side: "R" },
  { game: "BM_R_Breast", label: "Right breast (base)", region: "chest", side: "R" },
  { game: "BM_R_Top_Breast", label: "Right breast (top)", region: "chest", side: "R" },
  { game: "BM_R_Bot_Breast", label: "Right breast (bottom)", region: "chest", side: "R" },
  { game: "PH_R_Breast", label: "Right breast (aux)", region: "chest", side: "R" },
  { game: "BM_L_Pectoralis", label: "Left chest (upper)", region: "chest", side: "L" },
  { game: "BM_L_PectoralisLo", label: "Left chest (lower)", region: "chest", side: "L" },
  { game: "BM_R_Pectoralis", label: "Right chest (upper)", region: "chest", side: "R" },
  { game: "BM_R_PectoralisLo", label: "Right chest (lower)", region: "chest", side: "R" },
  { game: "MH_L_BraStrap", label: "Left strap / chest L", region: "chest", side: "L" },
  { game: "MH_R_BraStrap", label: "Right strap / chest R", region: "chest", side: "R" },
  { game: "MH_BraStrap", label: "Center strap / chest C", region: "chest", side: "C" },
  { game: "MH_RibUpper", label: "Upper rib / chest C", region: "chest", side: "C" },
  { game: "MH_RibMid", label: "Mid rib / chest C", region: "chest", side: "C" },
  { game: "MH_RibLo", label: "Lower rib / chest C", region: "chest", side: "C" },

  // ---- Head / Hair / Ears / Strands / Accessories (39) ----
  { game: "Ponytail_Root", label: "Ponytail root", region: "head", side: "C" },
  { game: "EarRig_L_Lobe", label: "Left ear / hair L1", region: "head", side: "L" },
  { game: "EarRig_R_Lobe", label: "Right ear / hair R1", region: "head", side: "R" },
  { game: "EarRig_L_Top", label: "Left ear top / hair L2", region: "head", side: "L" },
  { game: "EarRig_R_Top", label: "Right ear top / hair R2", region: "head", side: "R" },
  { game: "EarRig_L_Side", label: "Left ear side / hair L3", region: "head", side: "L" },
  { game: "EarRig_R_Side", label: "Right ear side / hair R3", region: "head", side: "R" },
  { game: "EarRig_L_Inner", label: "Left ear inner / hair L4", region: "head", side: "L" },
  { game: "EarRig_R_Inner", label: "Right ear inner / hair R4", region: "head", side: "R" },
  { game: "EarRig_L_Canal", label: "Left hair L5", region: "head", side: "L" },
  { game: "EarRig_R_Canal", label: "Right hair R5", region: "head", side: "R" },
  { game: "FB_Earring_L_Root", label: "Left earring / hair L6", region: "head", side: "L" },
  { game: "FB_Earring_R_Root", label: "Right earring / hair R6", region: "head", side: "R" },
  { game: "FB_Earring_Alt01_L_Root", label: "Left hair strand L7", region: "head", side: "L" },
  { game: "FB_Earring_Alt01_R_Root", label: "Right hair strand R7", region: "head", side: "R" },
  { game: "FB_Earring_Alt02_L_Root", label: "Left hair strand L8", region: "head", side: "L" },
  { game: "FB_Earring_Alt02_R_Root", label: "Right hair strand R8", region: "head", side: "R" },
  { game: "TGT_L_Earring", label: "Left earring target / hair L9", region: "head", side: "L" },
  { game: "TGT_R_Earring", label: "Right earring target / hair R9", region: "head", side: "R" },
  { game: "PH_Hat", label: "Head top / ahoge", region: "head", side: "C" },
  { game: "PH_Hat_loc", label: "Head top / ahoge 2", region: "head", side: "C" },
  { game: "PH_Headphone", label: "Head accessory 1", region: "head", side: "C" },
  { game: "PH_Headphone_Loc", label: "Head accessory 2", region: "head", side: "C" },
  { game: "HatBandRoot", label: "Hair / band root", region: "head", side: "C" },
  { game: "HatBandTilt", label: "Hair / band tilt", region: "head", side: "C" },
  { game: "HatBand0", label: "Hair / strand chain 0", region: "head", side: "C" },
  { game: "HatBand1", label: "Hair / strand chain 1", region: "head", side: "C" },
  { game: "HatBand2", label: "Hair / strand chain 2", region: "head", side: "C" },
  { game: "HatBand3", label: "Hair / strand chain 3", region: "head", side: "C" },
  { game: "HatBand4", label: "Hair / strand chain 4", region: "head", side: "C" },
  { game: "HatBand5", label: "Hair / strand chain 5", region: "head", side: "C" },
  { game: "HatBand6", label: "Hair / strand chain 6", region: "head", side: "C" },
  { game: "HatBand7", label: "Hair / strand chain 7", region: "head", side: "C" },
  { game: "HatBand8", label: "Hair / strand chain 8", region: "head", side: "C" },
  { game: "HatBand9", label: "Hair / strand chain 9", region: "head", side: "C" },
  { game: "HatBandTip", label: "Hair / strand tip", region: "head", side: "C" },
  { game: "BM_HoodCollar", label: "Hood / back hair", region: "head", side: "C" },
  { game: "MH_HoodCollar", label: "Hood collar mid", region: "head", side: "C" },
  { game: "MH_L_HoodCollar1", label: "Hood / hair left", region: "head", side: "L" },
  { game: "MH_R_HoodCollar1", label: "Hood / hair right", region: "head", side: "R" },
  { game: "MH_Necklace_L_Shoulder", label: "Neck hair / collar L", region: "head", side: "L" },
  { game: "MH_Necklace_R_Shoulder", label: "Neck hair / collar R", region: "head", side: "R" },

  // ---- Pelvis / Butt / Belly / Skirt / Coat / Tail (34) ----
  { game: "BM_L_Butt", label: "Left glute / skirt L", region: "pelvis", side: "L" },
  { game: "BM_R_Butt", label: "Right glute / skirt R", region: "pelvis", side: "R" },
  { game: "MH_L_Butt", label: "Left glute lower / skirt L2", region: "pelvis", side: "L" },
  { game: "MH_R_Butt", label: "Right glute lower / skirt R2", region: "pelvis", side: "R" },
  { game: "BM_Stomach_low", label: "Lower belly / skirt front", region: "pelvis", side: "C" },
  { game: "BM_Stomach_L_low", label: "Left waist / skirt FL", region: "pelvis", side: "L" },
  { game: "BM_Stomach_R_low", label: "Right waist / skirt FR", region: "pelvis", side: "R" },
  { game: "BM_Stomach", label: "Mid belly / apron", region: "pelvis", side: "C" },
  { game: "BM_StomachUpper", label: "Upper belly / sash", region: "pelvis", side: "C" },
  { game: "BM_Stomach_WeaponTuck", label: "Front belt / coat tuck", region: "pelvis", side: "C" },
  { game: "Tuck_L_Tgt", label: "Left coat / skirt tail", region: "pelvis", side: "L" },
  { game: "Tuck_R_Tgt", label: "Right coat / skirt tail", region: "pelvis", side: "R" },
  { game: "HH_L_WaistRear_Root", label: "Rear waist root L / tail 1", region: "pelvis", side: "L" },
  { game: "HH_L_WaistRear", label: "Rear waist L / tail 2", region: "pelvis", side: "L" },
  { game: "HH_R_WaistRear_Root", label: "Rear waist root R / tail 3", region: "pelvis", side: "R" },
  { game: "HH_R_WaistRear", label: "Rear waist R / tail 4", region: "pelvis", side: "R" },
  { game: "HH_R_WaistFront_Root", label: "Front waist root / belt 1", region: "pelvis", side: "C" },
  { game: "HH_R_WaistFront", label: "Front waist / belt 2", region: "pelvis", side: "C" },
  { game: "HH_R_WaistFront_Reverse_Root", label: "Front skirt root", region: "pelvis", side: "C" },
  { game: "HH_R_WaistFront_Reverse", label: "Front skirt flap", region: "pelvis", side: "C" },
  { game: "HH_R_WaistSide_Root", label: "Side waist root / holster", region: "pelvis", side: "R" },
  { game: "HH_R_WaistSide", label: "Side waist / coat flap R", region: "pelvis", side: "R" },
  { game: "MH_L_Hip", label: "Left hip / skirt side L", region: "pelvis", side: "L" },
  { game: "MH_R_Hip", label: "Right hip / skirt side R", region: "pelvis", side: "R" },
  { game: "MH_L_HipSide", label: "Left hip outer / skirt L3", region: "pelvis", side: "L" },
  { game: "MH_R_HipSide", label: "Right hip outer / skirt R3", region: "pelvis", side: "R" },
  { game: "MH_L_HipFront", label: "Left hip front / skirt FL2", region: "pelvis", side: "L" },
  { game: "MH_R_HipFront", label: "Right hip front / skirt FR2", region: "pelvis", side: "R" },
  { game: "PH_L_StrapHip", label: "Left hip strap / coat L", region: "pelvis", side: "L" },
  { game: "PH_R_StrapHip", label: "Right hip strap / coat R", region: "pelvis", side: "R" },
  { game: "PH_CarriableWaist", label: "Waist prop / rear tail", region: "pelvis", side: "C" },
  { game: "MH_BeltLoop", label: "Belt loop center", region: "pelvis", side: "C" },
  { game: "MH_L_BeltLoop", label: "Belt loop left", region: "pelvis", side: "L" },
  { game: "MH_R_BeltLoop", label: "Belt loop right", region: "pelvis", side: "R" },

  // ---- Torso / Cape / Shoulders / Scarf / Collar (22) ----
  { game: "PH_BackpackPlayer", label: "Back / cape root", region: "torso", side: "C" },
  { game: "PH_DufflePlayer_SM", label: "Back / cape mid", region: "torso", side: "C" },
  { game: "PH_DufflePlayer", label: "Back / cape lower", region: "torso", side: "C" },
  { game: "PH_DuffleDrop_SM", label: "Back / cape tip", region: "torso", side: "C" },
  { game: "PH_L_StrapShoulder", label: "Left shoulder strap / scarf", region: "torso", side: "L" },
  { game: "PH_R_StrapShoulder", label: "Right shoulder strap / scarf", region: "torso", side: "R" },
  { game: "PH_L_CarriableShoulder", label: "Left shoulder cape / wing", region: "torso", side: "L" },
  { game: "PH_R_CarriableShoulder", label: "Right shoulder cape / wing", region: "torso", side: "R" },
  { game: "MH_Choker", label: "Neck / tie root", region: "torso", side: "C" },
  { game: "MH_Choker_Spr_01", label: "Neck / collar spring", region: "torso", side: "C" },
  { game: "MH_L_Collarbone", label: "Left collar / lapel", region: "torso", side: "L" },
  { game: "MH_R_Collarbone", label: "Right collar / lapel", region: "torso", side: "R" },
  { game: "MH_L_PoliceBadge", label: "Left lapel / charm", region: "torso", side: "L" },
  { game: "MH_R_PoliceBadge", label: "Right lapel / charm", region: "torso", side: "R" },
  { game: "BM_L_Deltoid", label: "Left shoulder armor / pad", region: "torso", side: "L" },
  { game: "BM_R_Deltoid", label: "Right shoulder armor / pad", region: "torso", side: "R" },
  { game: "BM_L_DeltoidFront", label: "Left shoulder front", region: "torso", side: "L" },
  { game: "BM_R_DeltoidFront", label: "Right shoulder front", region: "torso", side: "R" },
  { game: "BM_L_DeltoidMid", label: "Left shoulder mid", region: "torso", side: "L" },
  { game: "BM_R_DeltoidMid", label: "Right shoulder mid", region: "torso", side: "R" },
  { game: "BM_L_DeltoidBack", label: "Left shoulder back / wing", region: "torso", side: "L" },
  { game: "BM_R_DeltoidBack", label: "Right shoulder back / wing", region: "torso", side: "R" },

  // ---- Arms / Sleeves / Cuffs / Bracelets (22) ----
  { game: "BM_L_Bicep", label: "Left upper sleeve", region: "arm", side: "L" },
  { game: "BM_R_Bicep", label: "Right upper sleeve", region: "arm", side: "R" },
  { game: "MH_L_Bicep", label: "Left sleeve mid", region: "arm", side: "L" },
  { game: "MH_R_Bicep", label: "Right sleeve mid", region: "arm", side: "R" },
  { game: "BM_L_Tricep", label: "Left sleeve back", region: "arm", side: "L" },
  { game: "BM_R_Tricep", label: "Right sleeve back", region: "arm", side: "R" },
  { game: "MH_L_Tricep", label: "Left sleeve drape 1", region: "arm", side: "L" },
  { game: "MH_R_Tricep", label: "Right sleeve drape 1", region: "arm", side: "R" },
  { game: "MH_L_TricepLower", label: "Left sleeve drape 2", region: "arm", side: "L" },
  { game: "MH_R_TricepLower", label: "Right sleeve drape 2", region: "arm", side: "R" },
  { game: "BM_L_Brachioradialis", label: "Left forearm sleeve", region: "arm", side: "L" },
  { game: "BM_R_Brachioradialis", label: "Right forearm sleeve", region: "arm", side: "R" },
  { game: "MH_L_Bracelet01", label: "Left cuff / ribbon 1", region: "arm", side: "L" },
  { game: "MH_R_Bracelet01", label: "Right cuff / ribbon 1", region: "arm", side: "R" },
  { game: "MH_L_Bracelet02", label: "Left cuff / ribbon 2", region: "arm", side: "L" },
  { game: "MH_R_Bracelet02", label: "Right cuff / ribbon 2", region: "arm", side: "R" },
  { game: "MH_L_Bracelet03", label: "Left cuff / ribbon 3", region: "arm", side: "L" },
  { game: "MH_R_Bracelet03", label: "Right cuff / ribbon 3", region: "arm", side: "R" },
  { game: "Watch_L_Wrist", label: "Left wrist charm", region: "arm", side: "L" },
  { game: "Watch_R_Wrist", label: "Right wrist charm", region: "arm", side: "R" },
  { game: "Watch_Strap_Top", label: "Wrist strap 1", region: "arm", side: "L" },
  { game: "Watch_Strap_Bottom", label: "Wrist strap 2", region: "arm", side: "L" },

  // ---- Legs / Long Coats / Skirt Hems / Boots (21) ----
  { game: "BM_L_Thigh", label: "Left thigh / skirt hem L", region: "leg", side: "L" },
  { game: "BM_R_Thigh", label: "Right thigh / skirt hem R", region: "leg", side: "R" },
  { game: "BM_L_ThighInner", label: "Left inner skirt hem", region: "leg", side: "L" },
  { game: "BM_R_ThighInner", label: "Right inner skirt hem", region: "leg", side: "R" },
  { game: "MH_L_Thigh", label: "Left coat hem L", region: "leg", side: "L" },
  { game: "MH_R_Thigh", label: "Right coat hem R", region: "leg", side: "R" },
  { game: "HH_R_ThighSide", label: "Right thigh strap / bag", region: "leg", side: "R" },
  { game: "BM_L_Calf", label: "Left calf / long coat L", region: "leg", side: "L" },
  { game: "BM_R_Calf", label: "Right calf / long coat R", region: "leg", side: "R" },
  { game: "MH_L_Calf", label: "Left boot / cloak lower L", region: "leg", side: "L" },
  { game: "MH_R_Calf", label: "Right boot / cloak lower R", region: "leg", side: "R" },
  { game: "GM_U01_L_Thigh01_O", label: "Left skirt lower outer", region: "leg", side: "L" },
  { game: "GM_U01_R_Thigh01_O", label: "Right skirt lower outer", region: "leg", side: "R" },
  { game: "GM_U01_L_Thigh01_CF", label: "Left skirt lower front", region: "leg", side: "L" },
  { game: "GM_U01_R_Thigh01_CF", label: "Right skirt lower front", region: "leg", side: "R" },
  { game: "GM_U01_L_Thigh01_CB", label: "Left skirt lower back", region: "leg", side: "L" },
  { game: "GM_U01_R_Thigh01_CB", label: "Right skirt lower back", region: "leg", side: "R" },
  { game: "GM_U01_C_Thigh01_CF", label: "Center skirt lower front", region: "leg", side: "C" },
  { game: "GM_U01_C_Thigh01_CB", label: "Center skirt lower back", region: "leg", side: "C" },
  { game: "GM_SRFL_L_Thigh01_O", label: "Left coat tail lower", region: "leg", side: "L" },
  { game: "GM_SRFL_R_Thigh01_O", label: "Right coat tail lower", region: "leg", side: "R" },
];

const RESERVED_BONE_PREFIXES = /^(SKEL_|IK_|OH_|WH_|CH_|XH_|FB_Retargeting|FB_Teeth|FB_Tongue|FB_Jaw|FB_L_Eyeball|FB_R_Eyeball|FB_Root|PH_L_Hand|PH_R_Hand|PH_L_Foot|PH_R_Foot|PH_L_Ground|PH_R_Ground|PH_L_Heel|PH_R_Heel|PH_GroundReference|Camera_|Capsule_)/;

function inferBoneRegion(target, boneIdx) {
  const bones = target?.bones || [];
  let cur = boneIdx;
  let guard = 0;
  while (cur >= 0 && bones[cur] && guard++ < 64) {
    const n = bones[cur].n || "";
    if (/Head|Neck/i.test(n)) return "head";
    if (/Spine[456]|Clavicle/i.test(n)) return "chest";
    if (/UpperArm|Forearm|Hand/i.test(n)) return "arm";
    if (/Thigh|Calf|Foot/i.test(n)) return "leg";
    if (/Pelvis|Spine_Root|Spine[01]/i.test(n)) return "pelvis";
    if (/Spine[23]/i.test(n)) return "torso";
    cur = bones[cur].p;
  }
  return "torso";
}

// Returns all curated physics slots present on TARGET, plus (when includeOverflow=true) any additional
// unused non-primary skeleton bones so dynamic bone mapping has zero artificial cap.
export function availablePhysicsSlots(target, { includeOverflow = true } = {}) {
  const idx = rest(target).index;
  const curated = PHYSICS_SLOTS.filter((s) => idx.has(s.game));
  if (!includeOverflow || !target?.bones?.length) return curated;
  const seen = new Set(curated.map((s) => s.game));
  const extra = [];
  for (let i = 0; i < target.bones.length; i++) {
    const name = target.bones[i].n;
    if (!name || seen.has(name) || RESERVED_BONE_PREFIXES.test(name)) continue;
    seen.add(name);
    extra.push({
      game: name,
      label: `${name} (extra slot)`,
      region: inferBoneRegion(target, i),
      side: guessSide(name),
      overflow: true,
    });
  }
  return [...curated, ...extra];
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
  if (/(sleeve|cuff|armband|bracelet|袖)/.test(s)) {
    return { region: "arm", preset: "cloth", side };
  }
  if (/(skirt|dress|coat|cape|cloak|mantle|ribbon|scarf|tie|sash|apron|hem|flap|cloth|tunic|robe|スカート|マント|リボン)/.test(s)) {
    return { region: /(cape|cloak|scarf|tie|mantle)/.test(s) ? "torso" : "pelvis", preset: "cloth", side };
  }
  if (/(butt|glute|cheek_?butt|belly|tummy|stomach_?jiggle|hip_?jiggle|thigh_?jiggle|尻)/.test(s)) {
    return { region: /thigh/.test(s) ? "leg" : "pelvis", preset: "soft_tissue", side };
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
    if (sl === "hips") return "pelvis";
    if (sl.endsWith(".thigh") || sl.endsWith(".calf") || sl.endsWith(".foot")) return "leg";
    if (sl.endsWith(".upperArm") || sl.endsWith(".forearm") || sl.endsWith(".hand")) return "arm";
    if (sl.endsWith(".clavicle")) return "torso";
  }
  return null;
}

export function makePhysicsEntry(sourceIndex, sourceName, gameBone, region, presetId, overrides = {}) {
  const p = PHYSICS_PRESETS[presetId] || PHYSICS_PRESETS.accessory;
  const maxAngle = overrides.maxAngle ?? p.maxAngle;
  return {
    sourceIndex,
    sourceName,
    gameBone,
    region: region || "torso",
    preset: p.id,
    stiffness: overrides.stiffness ?? p.stiffness,
    damping: overrides.damping ?? p.damping,
    gravity: overrides.gravity ?? p.gravity,
    inertia: overrides.inertia ?? p.inertia,
    wind: overrides.wind ?? p.wind ?? 0.25,
    maxAngle,
    pitchMin: overrides.pitchMin ?? p.pitchMin ?? -maxAngle,
    pitchMax: overrides.pitchMax ?? p.pitchMax ?? maxAngle,
    yawScale: overrides.yawScale ?? p.yawScale ?? 0.65,
    rollScale: overrides.rollScale ?? p.rollScale ?? 1.0,
    stretch: overrides.stretch ?? p.stretch ?? 0,
    chainParent: overrides.chainParent || "",
    chainDepth: overrides.chainDepth ?? 0,
  };
}

// Recomputes parent-child chain links & chainDepth across an entries array from source hierarchy.
export function linkPhysicsChains(src, entries) {
  if (!src?.parent || !entries?.length) return entries || [];
  const bySource = new Map(entries.map((e) => [e.sourceIndex, e]));
  const depthOf = (entry, seen = new Set()) => {
    if (!entry || seen.has(entry.sourceIndex)) return 0;
    seen.add(entry.sourceIndex);
    let p = src.parent[entry.sourceIndex];
    while (p >= 0) {
      if (bySource.has(p)) return 1 + depthOf(bySource.get(p), seen);
      p = src.parent[p];
    }
    return 0;
  };
  return entries.map((e) => {
    let parentBone = "";
    let p = src.parent[e.sourceIndex];
    while (p >= 0) {
      if (bySource.has(p)) {
        parentBone = bySource.get(p).gameBone;
        break;
      }
      p = src.parent[p];
    }
    return { ...e, chainParent: parentBone, chainDepth: depthOf(e) };
  });
}

// Finds the left<->right mirror counterpart of ENTRY inside ENTRIES (if one exists) and copies fine-tuning params.
export function mirrorPhysicsEntry(entries, idx) {
  const cur = entries?.[idx];
  if (!cur) return { entries, mirroredIndex: -1 };
  const swapName = (n) => {
    const s = String(n || "");
    if (/(^|[_\s.\-])left([_\s.\-0-9]|$)/i.test(s)) return s.replace(/(^|[_\s.\-])(left)([_\s.\-0-9]|$)/i, (_, a, b, c) => a + (b[0] === "L" ? "Right" : "right") + c);
    if (/(^|[_\s.\-])right([_\s.\-0-9]|$)/i.test(s)) return s.replace(/(^|[_\s.\-])(right)([_\s.\-0-9]|$)/i, (_, a, b, c) => a + (b[0] === "R" ? "Left" : "left") + c);
    if (/(^|[_\s.\-])l([_\s.\-0-9]|$)/i.test(s)) return s.replace(/(^|[_\s.\-])(l)([_\s.\-0-9]|$)/i, (_, a, b, c) => a + (b === "L" ? "R" : "r") + c);
    if (/(^|[_\s.\-])r([_\s.\-0-9]|$)/i.test(s)) return s.replace(/(^|[_\s.\-])(r)([_\s.\-0-9]|$)/i, (_, a, b, c) => a + (b === "R" ? "L" : "l") + c);
    if (/左/.test(s)) return s.replace(/左/g, "右");
    if (/右/.test(s)) return s.replace(/右/g, "左");
    return "";
  };
  const targetName = swapName(cur.sourceName).toLowerCase();
  const targetGame = swapName(cur.gameBone).toLowerCase();
  const otherIdx = entries.findIndex((e, i) => i !== idx && (
    (targetName && e.sourceName?.toLowerCase() === targetName) ||
    (targetGame && e.gameBone?.toLowerCase() === targetGame)
  ));
  if (otherIdx < 0) return { entries, mirroredIndex: -1 };
  const next = entries.map((e, i) => (i === otherIdx ? {
    ...e,
    preset: cur.preset,
    stiffness: cur.stiffness,
    damping: cur.damping,
    gravity: cur.gravity,
    inertia: cur.inertia,
    wind: cur.wind,
    maxAngle: cur.maxAngle,
    pitchMin: cur.pitchMin,
    pitchMax: cur.pitchMax,
    yawScale: cur.yawScale,
    rollScale: cur.rollScale,
    stretch: cur.stretch,
  } : e));
  return { entries: next, mirroredIndex: otherIdx };
}

// Auto-detects dynamic bones from VRM SpringBone metadata + name heuristics with NO 20-bone cap,
// assigning unique GTA VI physics bone pool slots from TARGET (falling back to overflow slots if needed).
export function autoPhysics(src, boneMap, target) {
  const slots = availablePhysicsSlots(target, { includeOverflow: true });
  const usedGame = new Set();
  const mappedIndices = new Set(boneMap.values());
  const usedSource = new Set();
  const out = [];

  const pickGameBone = (region, side) => {
    const preferCurated = slots.filter((s) => !s.overflow && !usedGame.has(s.game));
    const pickFrom = (pool) => {
      const byRegion = pool.filter((s) => s.region === region);
      return byRegion.find((s) => s.side === side) || byRegion.find((s) => s.side === "C") || byRegion[0]
        || pool.find((s) => s.side === side) || pool.find((s) => s.side === "C") || pool[0] || null;
    };
    let hit = pickFrom(preferCurated);
    if (!hit) hit = pickFrom(slots.filter((s) => !usedGame.has(s.game)));
    if (hit) usedGame.add(hit.game);
    return hit ? hit.game : null;
  };

  const addEntry = (sourceIndex, region, presetId, overrides = {}) => {
    if (usedSource.has(sourceIndex) || mappedIndices.has(sourceIndex)) return;
    const info = src.info[sourceIndex];
    if (!info) return;
    if (!overrides.fromVrm && info.weight <= 1e-6 && info.children.length === 0) return;
    const gameBone = pickGameBone(region, overrides.side || guessSide(info.name));
    if (!gameBone) return;
    usedSource.add(sourceIndex);
    out.push(makePhysicsEntry(sourceIndex, info.name, gameBone, region, presetId, overrides));
  };

  // 1. Prefer explicit VRM 1.0 (VRMC_springBone) / VRM 0.x (secondaryAnimation) spring chains.
  for (const sb of src.springBones || []) {
    const idx = Number.isInteger(sb.boneIndex) ? sb.boneIndex : src.bones.indexOf(sb.bone);
    if (idx < 0 || !src.info[idx]) continue;
    const guessed = classifyPhysicsBone(src.info[idx].name);
    const region = guessed?.region || ancestorRegion(src, idx, boneMap) || "head";
    const preset = guessed?.preset || (region === "head" ? "hair_soft" : region === "chest" ? "soft_tissue" : "cloth");
    const rawStiff = Number.isFinite(sb.stiffness) ? (sb.stiffness < 4 ? sb.stiffness * 12 : sb.stiffness) : 12;
    const stiffness = THREE.MathUtils.clamp(rawStiff, 4, 48);
    const damping = THREE.MathUtils.clamp(sb.damping ?? sb.dragForce ?? 0.35, 0.1, 0.9);
    const gravity = THREE.MathUtils.clamp(sb.gravity ?? sb.gravityPower ?? 0.5, 0, 1.5);
    addEntry(idx, region, preset, { fromVrm: true, stiffness: +stiffness.toFixed(1), damping: +damping.toFixed(2), gravity: +gravity.toFixed(2) });
  }

  // 2. Name heuristics on all remaining unmapped bones (parents first by depth, no artificial cap).
  const byDepth = src.info.map((_, i) => i).sort((a, b) => src.info[a].depth - src.info[b].depth);
  for (const i of byDepth) {
    if (mappedIndices.has(i) || usedSource.has(i)) continue;
    const hit = classifyPhysicsBone(src.info[i].name);
    if (!hit) continue;
    const region = hit.region === "torso" ? ancestorRegion(src, i, boneMap) || hit.region : hit.region;
    addEntry(i, region, hit.preset, { side: hit.side });
  }

  return linkPhysicsChains(src, out);
}

// Sanitizes ALL physics entries (unlimited) for GLB export & C++ runtime consumption.
export function serializePhysics(entries) {
  return (entries || [])
    .filter((e) => e && e.gameBone)
    .map((e) => {
      const maxAngle = Number(e.maxAngle) || 35;
      return {
        bone: e.gameBone,
        source: e.sourceName || "",
        region: e.region || "torso",
        preset: e.preset || "accessory",
        stiffness: Number(e.stiffness) || 12,
        damping: Number(e.damping) || 0.35,
        gravity: Number(e.gravity) || 0.5,
        inertia: Number(e.inertia) || 1.0,
        wind: Number.isFinite(Number(e.wind)) ? Number(e.wind) : 0.25,
        maxAngle,
        pitchMin: Number.isFinite(Number(e.pitchMin)) ? Number(e.pitchMin) : -maxAngle,
        pitchMax: Number.isFinite(Number(e.pitchMax)) ? Number(e.pitchMax) : maxAngle,
        yawScale: Number.isFinite(Number(e.yawScale)) ? Number(e.yawScale) : 0.65,
        rollScale: Number.isFinite(Number(e.rollScale)) ? Number(e.rollScale) : 1.0,
        stretch: Number(e.stretch) || 0,
        chainParent: e.chainParent || "",
        chainDepth: Number(e.chainDepth) || 0,
      };
    });
}

// Live viewport spring-pendulum simulator matching plugin/src/jiggle.cpp (analytical damping,
// EMA acceleration smoothing, chain propagation, asymmetric clip stops, wind, and sleep culling).
export class PhysicsPreview {
  constructor(fitted, entries) {
    this.fitted = fitted;
    this.items = [];
    this.impulse = new THREE.Vector3();
    this.windOn = false;
    this.time = 0;
    const byGame = new Map();
    for (const e of entries || []) {
      const bone = fitted?.bones?.get(e.gameBone || e.bone);
      if (!bone || !bone.parent) continue;
      const item = {
        cfg: e,
        bone,
        parentItem: null,
        restQ: (fitted.restLocal.get(bone.name) || bone.quaternion).clone(),
        restP: (fitted.restPos.get(bone.name) || bone.position).clone(),
        prevWorld: bone.parent.getWorldPosition(new THREE.Vector3()),
        prevVel: new THREE.Vector3(),
        emaAccel: new THREE.Vector3(),
        angle: new THREE.Vector3(),
        angVel: new THREE.Vector3(),
        offset: new THREE.Vector3(),
        linVel: new THREE.Vector3(),
        sleepTimer: 0,
        sleeping: false,
        init: false,
      };
      this.items.push(item);
      byGame.set(e.gameBone || e.bone, item);
    }
    // Sort parents before children so parent angular velocity propagates cleanly down chains.
    this.items.sort((a, b) => (a.cfg.chainDepth || 0) - (b.cfg.chainDepth || 0));
    for (const it of this.items) {
      if (it.cfg.chainParent && byGame.has(it.cfg.chainParent)) {
        it.parentItem = byGame.get(it.cfg.chainParent);
      }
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
    for (const it of this.items) {
      it.sleeping = false;
      it.sleepTimer = 0;
    }
  }

  setWind(on) {
    this.windOn = !!on;
    if (this.windOn) {
      for (const it of this.items) {
        it.sleeping = false;
        it.sleepTimer = 0;
      }
    }
  }

  reset() {
    for (const it of this.items) {
      it.angle.set(0, 0, 0);
      it.angVel.set(0, 0, 0);
      it.offset.set(0, 0, 0);
      it.linVel.set(0, 0, 0);
      it.emaAccel.set(0, 0, 0);
      it.sleepTimer = 0;
      it.sleeping = false;
      it.init = false;
      it.bone.quaternion.copy(it.restQ);
      it.bone.position.copy(it.restP);
    }
    this.fitted?.root?.updateMatrixWorld(true);
  }

  update(dt, animated = false) {
    if (!this.items.length || !(dt > 0)) return;
    const stepDt = Math.min(dt, 0.05);
    this.time += stepDt;
    const substeps = Math.max(1, Math.min(4, Math.ceil(stepDt / (1 / 90))));
    const h = stepDt / substeps;
    const deg2rad = Math.PI / 180;
    const emaAlpha = 1 - Math.exp(-stepDt * 24);

    for (const it of this.items) {
      it.bone.parent.updateWorldMatrix(true, false);
      it.bone.parent.getWorldPosition(this._p);
      if (!it.init) {
        it.prevWorld.copy(this._p);
        it.prevVel.set(0, 0, 0);
        it.emaAccel.set(0, 0, 0);
        it.init = true;
      }
      this._v.subVectors(this._p, it.prevWorld).divideScalar(Math.max(stepDt, 1e-4));
      if (this._p.distanceTo(it.prevWorld) > 1.5) {
        it.prevVel.set(0, 0, 0);
        this._v.set(0, 0, 0);
        it.emaAccel.set(0, 0, 0);
        it.angVel.set(0, 0, 0);
      }
      this._a.subVectors(this._v, it.prevVel).divideScalar(Math.max(stepDt, 1e-4));
      it.emaAccel.lerp(this._a, emaAlpha);
      this._a.copy(it.emaAccel).add(this.impulse);
      it.prevWorld.copy(this._p);
      it.prevVel.copy(this._v);

      it.bone.parent.getWorldQuaternion(this._invQ).invert();
      this._a.applyQuaternion(this._invQ);

      const k = Math.max(1, Number(it.cfg.stiffness) || 12);
      const damp = THREE.MathUtils.clamp(Number(it.cfg.damping) || 0.35, 0.05, 0.98);
      const c = 2 * damp * Math.sqrt(k);
      const inertia = Number(it.cfg.inertia) || 1.0;
      const grav = Number(it.cfg.gravity) || 0;
      const windGain = this.windOn ? (Number(it.cfg.wind) || 0.35) : 0;
      const maxDeg = THREE.MathUtils.clamp(Number(it.cfg.maxAngle) || 35, 1, 85);
      const pMin = THREE.MathUtils.clamp(Number.isFinite(Number(it.cfg.pitchMin)) ? Number(it.cfg.pitchMin) : -maxDeg, -maxDeg, 0);
      const pMax = THREE.MathUtils.clamp(Number.isFinite(Number(it.cfg.pitchMax)) ? Number(it.cfg.pitchMax) : maxDeg, 0, maxDeg);
      const yawMax = maxDeg * THREE.MathUtils.clamp(Number(it.cfg.yawScale) || 0.65, 0.1, 1.0);
      const rollMax = maxDeg * THREE.MathUtils.clamp(Number(it.cfg.rollScale) || 1.0, 0.1, 1.0);
      const stretch = THREE.MathUtils.clamp(Number(it.cfg.stretch) || 0, 0, 0.15);

      const windX = windGain ? (Math.sin(this.time * 3.1 + (it.cfg.chainDepth || 0) * 0.7) * 0.6 + 0.5) * windGain * 45 : 0;
      const windZ = windGain ? Math.cos(this.time * 2.3 + (it.cfg.sourceIndex || 0) * 0.5) * windGain * 32 : 0;
      const pLagX = it.parentItem ? it.parentItem.angVel.x * 0.28 : 0;
      const pLagZ = it.parentItem ? it.parentItem.angVel.z * 0.28 : 0;

      const driveX = THREE.MathUtils.clamp((-this._a.z - this._a.y * 0.5) * inertia * 4.5 - grav * 6.0 + windX - pLagX, -420, 420);
      const driveY = THREE.MathUtils.clamp(this._a.x * inertia * 2.5, -420, 420);
      const driveZ = THREE.MathUtils.clamp(this._a.x * inertia * 4.5 + windZ - pLagZ, -420, 420);

      const activeInput = Math.abs(driveX) + Math.abs(driveY) + Math.abs(driveZ) > 0.6 || this.impulse.lengthSq() > 0.05 || windGain > 0;
      if (it.sleeping && !activeInput) {
        if (!animated) {
          it.bone.quaternion.copy(it.restQ);
          it.bone.position.copy(it.restP);
        }
        continue;
      }
      it.sleeping = false;

      const expDamp = Math.exp(-c * h);
      for (let s = 0; s < substeps; s++) {
        it.angVel.x = (it.angVel.x + (driveX - k * it.angle.x) * h) * expDamp;
        it.angVel.y = (it.angVel.y + (driveY - k * it.angle.y) * h) * expDamp;
        it.angVel.z = (it.angVel.z + (driveZ - k * it.angle.z) * h) * expDamp;
        it.angle.x = THREE.MathUtils.clamp(it.angle.x + it.angVel.x * h, pMin, pMax);
        it.angle.y = THREE.MathUtils.clamp(it.angle.y + it.angVel.y * h, -yawMax, yawMax);
        it.angle.z = THREE.MathUtils.clamp(it.angle.z + it.angVel.z * h, -rollMax, rollMax);
        if (stretch > 0) {
          const lx = THREE.MathUtils.clamp(-this._a.x * 0.002 * inertia, -0.5, 0.5) - k * it.offset.x;
          const ly = THREE.MathUtils.clamp(-this._a.y * 0.003 * inertia, -0.5, 0.5) - k * it.offset.y;
          const lz = THREE.MathUtils.clamp(-this._a.z * 0.002 * inertia, -0.5, 0.5) - k * it.offset.z;
          it.linVel.x = (it.linVel.x + lx * h) * expDamp;
          it.linVel.y = (it.linVel.y + ly * h) * expDamp;
          it.linVel.z = (it.linVel.z + lz * h) * expDamp;
          it.offset.x = THREE.MathUtils.clamp(it.offset.x + it.linVel.x * h, -stretch, stretch);
          it.offset.y = THREE.MathUtils.clamp(it.offset.y + it.linVel.y * h, -stretch, stretch);
          it.offset.z = THREE.MathUtils.clamp(it.offset.z + it.linVel.z * h, -stretch, stretch);
        }
      }

      const settled = Math.abs(it.angle.x) + Math.abs(it.angle.y) + Math.abs(it.angle.z) < 0.08
        && Math.abs(it.angVel.x) + Math.abs(it.angVel.y) + Math.abs(it.angVel.z) < 0.5
        && !activeInput;
      if (settled) {
        it.sleepTimer += stepDt;
        if (it.sleepTimer >= 0.25) {
          it.sleeping = true;
          it.angle.set(0, 0, 0);
          it.angVel.set(0, 0, 0);
        }
      } else {
        it.sleepTimer = 0;
      }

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
