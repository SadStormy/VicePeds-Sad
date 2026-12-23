// Dynamic bone (jiggle) physics: unlimited auto-detection (VRM SpringBone + name heuristics),
// expanded 140+ GTA VI secondary physics bone pool (+ any unused non-primary skeleton bone),
// parent-chain hierarchy, KawaiiPhysics-inspired Joints & Constraints (Ball/Cone, Per-Axis Elliptical
// Newton-Eberly, Hinge, Planar X/Y/Z; Sphere Inner/Outer, Capsule, Box, Planar + Ground colliders;
// XPBD Bone-to-Bone Constraints), wind/airflow drag, L<->R mirroring, and a live 3D Verlet + XPBD
// preview matching plugin/src/jiggle.cpp.
import * as THREE from "three";
import { rest } from "./skeleton.js";

// Informational runtime active-slot budget for upstream ViceHook (kMaxBones = 64; VicePeds reserves 56).
// Mapping is UNLIMITED: settled/sleeping bones consume 0 runtime slots and active bones multiplex by priority & amplitude.
export const RUNTIME_ACTIVE_SLOT_BUDGET = 56;
// Kept as Infinity for backward compatibility with any external code checking MAX_PHYSICS_BONES.
export const MAX_PHYSICS_BONES = Number.POSITIVE_INFINITY;

// Region bitmask constants for selective collider filtering (e.g., Ribcage Plane only blocks chest bones).
export const REGION_MASK = {
  chest: 1 << 0,
  head: 1 << 1,
  pelvis: 1 << 2,
  torso: 1 << 3,
  arm: 1 << 4,
  leg: 1 << 5,
  all: 0x3f,
};

export function regionBit(region) {
  return REGION_MASK[region] || REGION_MASK.torso;
}

// Joint angle constraint types matching plugin/src/jiggle.h JointType.
export const JOINT_TYPES = {
  ball: { id: "ball", label: "Ball / Cone (3D)" },
  elliptical: { id: "elliptical", label: "Elliptical (Per-Axis)" },
  hinge: { id: "hinge", label: "Hinge (Single Axis)" },
  planar_x: { id: "planar_x", label: "Planar Lock X" },
  planar_y: { id: "planar_y", label: "Planar Lock Y" },
  planar_z: { id: "planar_z", label: "Planar Lock Z" },
};

// Collision volume types matching KawaiiPhysics Spherical / Capsule / Box / Planar limits.
export const COLLIDER_TYPES = {
  sphere: { id: "sphere", label: "Sphere" },
  capsule: { id: "capsule", label: "Capsule" },
  box: { id: "box", label: "Box (AABB)" },
  planar: { id: "planar", label: "Planar (Half-Space)" },
};

// Exact KawaiiPhysics XPBD compliance table (AnimNode_KawaiiPhysics.cpp, Macklin et al. 2016).
export const XPBD_COMPLIANCE = {
  concrete: { id: "concrete", label: "Concrete (Rigid)", value: 4e-11 },
  wood: { id: "wood", label: "Wood (Stiff)", value: 1.6e-10 },
  leather: { id: "leather", label: "Leather (Skirt / Coat)", value: 1e-9 },
  tendon: { id: "tendon", label: "Tendon (Elastic)", value: 2e-9 },
  rubber: { id: "rubber", label: "Rubber (Soft Cloth)", value: 1e-7 },
  muscle: { id: "muscle", label: "Muscle (Soft Tissue)", value: 2e-5 },
  fat: { id: "fat", label: "Fat (Very Soft)", value: 1e-4 },
};

export const COLLIDER_DRIVING_BONES = [
  "SKEL_Head",
  "SKEL_Neck_1",
  "SKEL_Spine3",
  "SKEL_Spine2",
  "SKEL_Spine1",
  "SKEL_Pelvis",
  "SKEL_L_Thigh",
  "SKEL_R_Thigh",
  "SKEL_L_Calf",
  "SKEL_R_Calf",
  "SKEL_L_UpperArm",
  "SKEL_R_UpperArm",
  "SKEL_L_Forearm",
  "SKEL_R_Forearm",
  "SKEL_ROOT",
];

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
    yawMin: -12,
    yawMax: 12,
    yawScale: 0.55,
    rollScale: 0.75,
    stretch: 0.022,
    jointType: "elliptical",
    radius: 0.045,
    worldDampingLoc: 0.80,
    worldDampingRot: 0.80,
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
    yawMin: -28,
    yawMax: 28,
    yawScale: 0.70,
    rollScale: 1.0,
    stretch: 0,
    jointType: "ball",
    radius: 0.025,
    worldDampingLoc: 0.82,
    worldDampingRot: 0.82,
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
    yawMin: -42,
    yawMax: 42,
    yawScale: 0.75,
    rollScale: 1.0,
    stretch: 0,
    jointType: "ball",
    radius: 0.032,
    worldDampingLoc: 0.85,
    worldDampingRot: 0.85,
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
    yawMin: -28,
    yawMax: 28,
    yawScale: 0.65,
    rollScale: 0.90,
    stretch: 0,
    jointType: "elliptical",
    radius: 0.030,
    worldDampingLoc: 0.82,
    worldDampingRot: 0.82,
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
    yawMin: -25,
    yawMax: 25,
    yawScale: 0.70,
    rollScale: 1.0,
    stretch: 0,
    jointType: "ball",
    radius: 0.020,
    worldDampingLoc: 0.80,
    worldDampingRot: 0.80,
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
  const yawDefault = Math.round(maxAngle * (p.yawScale ?? 0.65));
  return {
    sourceIndex,
    sourceName,
    gameBone,
    region: region || "torso",
    preset: p.id,
    jointType: JOINT_TYPES[overrides.jointType] ? overrides.jointType : (p.jointType || "ball"),
    stiffness: overrides.stiffness ?? p.stiffness,
    damping: overrides.damping ?? p.damping,
    gravity: overrides.gravity ?? p.gravity,
    inertia: overrides.inertia ?? p.inertia,
    wind: overrides.wind ?? p.wind ?? 0.25,
    maxAngle,
    pitchMin: overrides.pitchMin ?? p.pitchMin ?? -maxAngle,
    pitchMax: overrides.pitchMax ?? p.pitchMax ?? maxAngle,
    yawMin: overrides.yawMin ?? p.yawMin ?? -yawDefault,
    yawMax: overrides.yawMax ?? p.yawMax ?? yawDefault,
    yawScale: overrides.yawScale ?? p.yawScale ?? 0.65,
    rollScale: overrides.rollScale ?? p.rollScale ?? 1.0,
    stretch: overrides.stretch ?? p.stretch ?? 0,
    radius: overrides.radius ?? p.radius ?? 0.025,
    boneLength: overrides.boneLength ?? 0,
    worldDampingLoc: overrides.worldDampingLoc ?? p.worldDampingLoc ?? 0.80,
    worldDampingRot: overrides.worldDampingRot ?? p.worldDampingRot ?? 0.80,
    collideMask: overrides.collideMask ?? REGION_MASK.all,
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
    jointType: cur.jointType || "ball",
    stiffness: cur.stiffness,
    damping: cur.damping,
    gravity: cur.gravity,
    inertia: cur.inertia,
    wind: cur.wind,
    maxAngle: cur.maxAngle,
    pitchMin: cur.pitchMin,
    pitchMax: cur.pitchMax,
    yawMin: Number.isFinite(cur.yawMax) ? -cur.yawMax : e.yawMin,
    yawMax: Number.isFinite(cur.yawMin) ? -cur.yawMin : e.yawMax,
    yawScale: cur.yawScale,
    rollScale: cur.rollScale,
    stretch: cur.stretch,
    radius: cur.radius,
    worldDampingLoc: cur.worldDampingLoc,
    worldDampingRot: cur.worldDampingRot,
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
    const radius = Number.isFinite(sb.hitRadius) ? THREE.MathUtils.clamp(sb.hitRadius, 0.005, 0.15) : undefined;
    addEntry(idx, region, preset, {
      fromVrm: true,
      stiffness: +stiffness.toFixed(1),
      damping: +damping.toFixed(2),
      gravity: +gravity.toFixed(2),
      ...(radius !== undefined ? { radius: +radius.toFixed(3) } : {}),
    });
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

// Creates a single collider descriptor with sane defaults.
export function makeBodyCollider(overrides = {}) {
  const type = COLLIDER_TYPES[overrides.type] ? overrides.type : "sphere";
  return {
    id: overrides.id || `col_${Math.random().toString(36).slice(2, 8)}`,
    name: overrides.name || `${COLLIDER_TYPES[type].label} collider`,
    type,
    bone: overrides.bone || "SKEL_Spine3",
    offset: Array.isArray(overrides.offset) && overrides.offset.length === 3 ? overrides.offset.map((v) => +Number(v || 0).toFixed(4)) : [0, 0, 0],
    axis: Array.isArray(overrides.axis) && overrides.axis.length === 3 ? overrides.axis.map((v) => +Number(v || 0).toFixed(4)) : [0, 1, 0],
    radius: Number.isFinite(Number(overrides.radius)) ? +THREE.MathUtils.clamp(Number(overrides.radius), 0.005, 0.8).toFixed(4) : 0.10,
    length: Number.isFinite(Number(overrides.length)) ? +THREE.MathUtils.clamp(Number(overrides.length), 0, 1.5).toFixed(4) : (type === "capsule" ? 0.20 : 0),
    extent: Array.isArray(overrides.extent) && overrides.extent.length === 3 ? overrides.extent.map((v) => +THREE.MathUtils.clamp(Number(v || 0.08), 0.01, 0.8).toFixed(4)) : [0.10, 0.10, 0.10],
    limitOuter: !!overrides.limitOuter,
    categoryMask: Number.isInteger(overrides.categoryMask) ? overrides.categoryMask : REGION_MASK.all,
  };
}

// Generates anatomically calibrated GTA VI body colliders from TARGET (and optionally FITTED proportions).
// Offsets and axes are in ped-local rest frame relative to the driving bone's world origin so they
// remain intuitive across both male/female GTA VI skeletons and follow live animation cleanly.
export function autoBodyColliders(target, fitted = null) {
  if (!target) return [];
  const R = rest(target);
  const s = fitted?.height && target.height ? THREE.MathUtils.clamp(fitted.height / target.height, 0.35, 3.0) : 1.0;

  const bonePos = (name) => {
    if (fitted?.bones?.has(name)) {
      const b = fitted.bones.get(name);
      b.updateWorldMatrix(true, false);
      return b.getWorldPosition(new THREE.Vector3()).sub(fitted.root?.parent?.position || new THREE.Vector3());
    }
    const idx = R.index.get(name);
    return idx !== undefined ? R.pos[idx].clone() : null;
  };
  const hasBone = (name) => (fitted?.bones ? fitted.bones.has(name) : R.index.has(name));

  const out = [];
  const addCapsuleBetween = (id, name, boneA, boneB, radius, lenFactor = 0.82, categoryMask = REGION_MASK.all) => {
    const pA = bonePos(boneA);
    const pB = bonePos(boneB);
    if (!pA || !pB) return;
    const diff = pB.clone().sub(pA);
    const dist = diff.length();
    if (dist < 0.04) return;
    const axis = diff.clone().divideScalar(dist);
    const mid = diff.clone().multiplyScalar(0.5);
    out.push(makeBodyCollider({
      id,
      name,
      type: "capsule",
      bone: boneA,
      offset: [mid.x, mid.y, mid.z],
      axis: [axis.x, axis.y, axis.z],
      radius: radius * s,
      length: dist * lenFactor,
      categoryMask,
    }));
  };

  if (hasBone("SKEL_Head")) {
    out.push(makeBodyCollider({
      id: "head_sphere",
      name: "Head",
      type: "sphere",
      bone: "SKEL_Head",
      offset: [0, 0.045 * s, 0.015 * s],
      radius: 0.115 * s,
    }));
  }
  if (hasBone("SKEL_Neck_1") && hasBone("SKEL_Head")) {
    addCapsuleBetween("neck_capsule", "Neck", "SKEL_Neck_1", "SKEL_Head", 0.062, 0.80);
  } else if (hasBone("SKEL_Neck_1")) {
    out.push(makeBodyCollider({
      id: "neck_capsule",
      name: "Neck",
      type: "capsule",
      bone: "SKEL_Neck_1",
      offset: [0, 0.04 * s, 0],
      axis: [0, 1, 0],
      radius: 0.062 * s,
      length: 0.10 * s,
    }));
  }
  if (hasBone("SKEL_Spine3")) {
    out.push(makeBodyCollider({
      id: "chest_capsule",
      name: "Chest / Torso",
      type: "capsule",
      bone: "SKEL_Spine3",
      offset: [0, 0.01 * s, -0.02 * s],
      axis: [0, 1, 0],
      radius: 0.135 * s,
      length: 0.18 * s,
      categoryMask: REGION_MASK.all & ~REGION_MASK.chest, // Ribcage Plane guards chest inward clip cleanly
    }));
    out.push(makeBodyCollider({
      id: "ribcage_plane",
      name: "Ribcage Plane (Chest)",
      type: "planar",
      bone: "SKEL_Spine3",
      offset: [0, 0.02 * s, 0.065 * s],
      axis: [0, 0, 1],
      radius: 0.01,
      categoryMask: REGION_MASK.chest,
    }));
  }
  if (hasBone("SKEL_Pelvis")) {
    out.push(makeBodyCollider({
      id: "pelvis_sphere",
      name: "Pelvis",
      type: "sphere",
      bone: "SKEL_Pelvis",
      offset: [0, -0.01 * s, 0],
      radius: 0.135 * s,
    }));
  }
  addCapsuleBetween("l_thigh_capsule", "Left Thigh", "SKEL_L_Thigh", "SKEL_L_Calf", 0.092, 0.85);
  addCapsuleBetween("r_thigh_capsule", "Right Thigh", "SKEL_R_Thigh", "SKEL_R_Calf", 0.092, 0.85);
  addCapsuleBetween("l_arm_capsule", "Left Upper Arm", "SKEL_L_UpperArm", "SKEL_L_Forearm", 0.066, 0.84);
  addCapsuleBetween("r_arm_capsule", "Right Upper Arm", "SKEL_R_UpperArm", "SKEL_R_Forearm", 0.066, 0.84);

  const rootPos = bonePos("SKEL_ROOT") || bonePos("SKEL_Pelvis");
  const floorY = target.feetY ?? -1.0;
  if (hasBone("SKEL_ROOT") && rootPos) {
    out.push(makeBodyCollider({
      id: "ground_floor",
      name: "Ground Floor",
      type: "planar",
      bone: "SKEL_ROOT",
      offset: [0, floorY - rootPos.y, 0],
      axis: [0, 1, 0],
      radius: 0.01,
      categoryMask: REGION_MASK.all,
    }));
  }
  return out;
}

// Auto-generates XPBD bone-to-bone distance constraints connecting adjacent skirt/cloth/cape/hair chains
// at matching chainDepth into a smooth ring or curtain (preventing skirt panels from splitting apart).
export function autoBoneConstraints(entries, src = null, fitted = null) {
  if (!entries || entries.length < 2) return [];
  const posOf = (e) => {
    if (fitted?.bones?.has(e.gameBone)) {
      const b = fitted.bones.get(e.gameBone);
      b.updateWorldMatrix(true, false);
      return b.getWorldPosition(new THREE.Vector3());
    }
    if (src?.bones?.[e.sourceIndex]) {
      src.bones[e.sourceIndex].updateWorldMatrix(true, false);
      return src.bones[e.sourceIndex].getWorldPosition(new THREE.Vector3());
    }
    return null;
  };

  // Group candidate cloth/pelvis/leg/torso/head bones by (groupKey, chainDepth).
  const groups = new Map();
  for (const e of entries) {
    if (!e.gameBone) continue;
    const isCloth = e.preset === "cloth" || e.region === "pelvis" || e.region === "leg";
    const isHair = e.preset === "hair_soft" || e.preset === "ponytail";
    if (!isCloth && !isHair) continue;
    const groupKind = isCloth ? "cloth" : "hair";
    const key = `${groupKind}:${e.chainDepth || 0}`;
    if (!groups.has(key)) groups.set(key, { kind: groupKind, items: [] });
    groups.get(key).items.push({ entry: e, pos: posOf(e) });
  }

  const out = [];
  const seenPairs = new Set();
  const addLink = (a, b, dist, compliance) => {
    if (!a || !b || a === b) return;
    const pairKey = a < b ? `${a}|${b}` : `${b}|${a}`;
    if (seenPairs.has(pairKey)) return;
    seenPairs.add(pairKey);
    out.push({
      id: `xpbd_${out.length + 1}`,
      boneA: a,
      boneB: b,
      restLength: +Math.max(0.02, dist).toFixed(4),
      compliance: XPBD_COMPLIANCE[compliance] ? compliance : "leather",
    });
  };

  for (const { kind, items } of groups.values()) {
    if (items.length < 2) continue;
    const compliance = kind === "cloth" ? "leather" : "rubber";
    const withPos = items.filter((it) => it.pos);
    if (withPos.length >= 2) {
      const center = new THREE.Vector3();
      for (const it of withPos) center.add(it.pos);
      center.divideScalar(withPos.length);
      // Order radially around centroid in XZ plane so skirt panels form a continuous ring.
      const ordered = [...withPos].sort(
        (a, b) => Math.atan2(a.pos.z - center.z, a.pos.x - center.x) - Math.atan2(b.pos.z - center.z, b.pos.x - center.x),
      );
      const count = ordered.length;
      const closeRing = kind === "cloth" && count >= 3;
      const maxSpan = kind === "cloth" ? 0.55 : 0.28;
      for (let i = 0; i < count; i++) {
        const j = (i + 1) % count;
        if (!closeRing && j === 0) break;
        const d = ordered[i].pos.distanceTo(ordered[j].pos);
        if (d > 1e-3 && d <= maxSpan) {
          addLink(ordered[i].entry.gameBone, ordered[j].entry.gameBone, d, compliance);
        }
      }
    } else if (kind === "cloth") {
      for (let i = 0; i + 1 < items.length; i++) {
        addLink(items[i].entry.gameBone, items[i + 1].entry.gameBone, 0.14, compliance);
      }
    }
  }
  return out;
}

// Sanitizes ALL physics entries (unlimited), plus optional KawaiiPhysics colliders & XPBD bone constraints,
// for GLB export & C++ runtime consumption.
// Returns a plain array when called without colliders/boneConstraints (v1 backwards-compatible) and a v2
// object `{ version: 2, bones, colliders, boneConstraints }` whenever colliders or boneConstraints are present.
export function serializePhysics(entries, extras = null) {
  const bones = (entries || [])
    .filter((e) => e && e.gameBone)
    .map((e) => {
      const maxAngle = Number(e.maxAngle) || 35;
      const yawScale = Number.isFinite(Number(e.yawScale)) ? Number(e.yawScale) : 0.65;
      const defaultYaw = Math.round(maxAngle * yawScale);
      return {
        bone: e.gameBone,
        source: e.sourceName || "",
        region: e.region || "torso",
        preset: e.preset || "accessory",
        jointType: JOINT_TYPES[e.jointType] ? e.jointType : "ball",
        stiffness: Number(e.stiffness) || 12,
        damping: Number(e.damping) || 0.35,
        gravity: Number(e.gravity) || 0.5,
        inertia: Number(e.inertia) || 1.0,
        wind: Number.isFinite(Number(e.wind)) ? Number(e.wind) : 0.25,
        maxAngle,
        pitchMin: Number.isFinite(Number(e.pitchMin)) ? Number(e.pitchMin) : -maxAngle,
        pitchMax: Number.isFinite(Number(e.pitchMax)) ? Number(e.pitchMax) : maxAngle,
        yawMin: Number.isFinite(Number(e.yawMin)) ? Number(e.yawMin) : -defaultYaw,
        yawMax: Number.isFinite(Number(e.yawMax)) ? Number(e.yawMax) : defaultYaw,
        yawScale,
        rollScale: Number.isFinite(Number(e.rollScale)) ? Number(e.rollScale) : 1.0,
        stretch: Number(e.stretch) || 0,
        radius: Number.isFinite(Number(e.radius)) ? +Number(e.radius).toFixed(4) : 0.025,
        boneLength: Number.isFinite(Number(e.boneLength)) ? +Number(e.boneLength).toFixed(4) : 0,
        worldDampingLoc: Number.isFinite(Number(e.worldDampingLoc)) ? +Number(e.worldDampingLoc).toFixed(3) : 0.80,
        worldDampingRot: Number.isFinite(Number(e.worldDampingRot)) ? +Number(e.worldDampingRot).toFixed(3) : 0.80,
        collideMask: Number.isInteger(e.collideMask) ? e.collideMask : REGION_MASK.all,
        chainParent: e.chainParent || "",
        chainDepth: Number(e.chainDepth) || 0,
      };
    });

  const rawCols = Array.isArray(extras?.colliders) ? extras.colliders : [];
  const rawLinks = Array.isArray(extras?.boneConstraints) ? extras.boneConstraints : [];
  const hasMode = extras?.mode === "simple" || extras?.mode === "advanced";
  const hasSimple = !!(extras?.simple && typeof extras.simple === "object");
  if (!rawCols.length && !rawLinks.length && !hasMode && !hasSimple && extras?.version !== 2) return bones;

  const colliders = rawCols
    .filter((c) => c && c.bone && COLLIDER_TYPES[c.type])
    .map((c) => ({
      name: c.name || c.id || c.type,
      type: c.type,
      bone: c.bone,
      offset: (Array.isArray(c.offset) ? c.offset : [0, 0, 0]).slice(0, 3).map((v) => +Number(v || 0).toFixed(4)),
      axis: (Array.isArray(c.axis) ? c.axis : [0, 1, 0]).slice(0, 3).map((v) => +Number(v || 0).toFixed(4)),
      radius: +THREE.MathUtils.clamp(Number(c.radius) || 0.08, 0.005, 0.8).toFixed(4),
      length: +THREE.MathUtils.clamp(Number(c.length) || 0, 0, 1.5).toFixed(4),
      extent: (Array.isArray(c.extent) ? c.extent : [0.1, 0.1, 0.1]).slice(0, 3).map((v) => +THREE.MathUtils.clamp(Number(v) || 0.1, 0.01, 0.8).toFixed(4)),
      limitOuter: !!c.limitOuter,
      categoryMask: Number.isInteger(c.categoryMask) ? c.categoryMask : REGION_MASK.all,
    }));

  const boneSet = new Set(bones.map((b) => b.bone));
  const boneConstraints = rawLinks
    .filter((l) => l && l.boneA && l.boneB && l.boneA !== l.boneB && (!boneSet.size || (boneSet.has(l.boneA) && boneSet.has(l.boneB))))
    .map((l) => ({
      boneA: l.boneA,
      boneB: l.boneB,
      restLength: +Math.max(0.01, Number(l.restLength) || 0.12).toFixed(4),
      compliance: XPBD_COMPLIANCE[l.compliance] ? l.compliance : "leather",
    }));

  return {
    version: 2,
    ...(hasMode ? { mode: extras.mode } : {}),
    ...(hasSimple ? { simple: sanitizeSimplePhysicsConfig(extras.simple) } : {}),
    bones,
    colliders,
    boneConstraints,
  };
}

// ============================================================================
// Simple & Advanced Physics Configuration Mode (Presets, Drift-Free Macro Scaling, JSON I/O)
// ============================================================================

export const SIMPLE_PHYSICS_PRESETS = {
  natural: {
    id: "natural",
    label: "Natural",
    summary: "Balanced weight, smooth settle",
    bounciness: 0.90,
    softness: 0.90,
    gravity: 1.00,
    wind: 0.75,
    autoColliders: true,
    clothCohesion: true,
    antiClipSafety: true,
  },
  anime_flow: {
    id: "anime_flow",
    label: "Anime Flow",
    summary: "Fluid hair & skirt drift, crisp wind",
    bounciness: 1.15,
    softness: 1.25,
    gravity: 0.95,
    wind: 1.30,
    autoColliders: true,
    clothCohesion: true,
    antiClipSafety: true,
  },
  soft_bouncy: {
    id: "soft_bouncy",
    label: "Soft & Bouncy",
    summary: "Lively inertia, elastic rebound",
    bounciness: 1.45,
    softness: 1.35,
    gravity: 0.85,
    wind: 1.00,
    autoColliders: true,
    clothCohesion: true,
    antiClipSafety: true,
  },
  firm_tactical: {
    id: "firm_tactical",
    label: "Firm / Tactical",
    summary: "Tight armor & strap control",
    bounciness: 0.55,
    softness: 0.55,
    gravity: 0.75,
    wind: 0.35,
    autoColliders: true,
    clothCohesion: false,
    antiClipSafety: true,
  },
  subtle: {
    id: "subtle",
    label: "Subtle GTA",
    summary: "Gentle motion matching stock peds",
    bounciness: 0.65,
    softness: 0.70,
    gravity: 0.60,
    wind: 0.50,
    autoColliders: true,
    clothCohesion: true,
    antiClipSafety: true,
  },
};

export function defaultSimplePhysicsConfig(presetId = "natural") {
  const p = SIMPLE_PHYSICS_PRESETS[presetId] || SIMPLE_PHYSICS_PRESETS.natural;
  return {
    preset: p.id,
    bounciness: p.bounciness,
    softness: p.softness,
    gravity: p.gravity,
    wind: p.wind,
    regions: {
      head: true,
      chest: true,
      cloth: true,
      accessory: true,
    },
    autoColliders: p.autoColliders,
    clothCohesion: p.clothCohesion,
    antiClipSafety: p.antiClipSafety,
  };
}

export function sanitizeSimplePhysicsConfig(raw) {
  const base = defaultSimplePhysicsConfig(raw?.preset);
  if (!raw || typeof raw !== "object") return base;
  const clamp = (v, lo, hi, fb) => {
    const n = Number(v);
    return Number.isFinite(n) ? +THREE.MathUtils.clamp(n, lo, hi).toFixed(2) : fb;
  };
  const r = raw.regions && typeof raw.regions === "object" ? raw.regions : {};
  return {
    preset: SIMPLE_PHYSICS_PRESETS[raw.preset] ? raw.preset : base.preset,
    bounciness: clamp(raw.bounciness, 0.2, 2.0, base.bounciness),
    softness: clamp(raw.softness, 0.3, 2.0, base.softness),
    gravity: clamp(raw.gravity, 0.0, 2.0, base.gravity),
    wind: clamp(raw.wind, 0.0, 2.0, base.wind),
    regions: {
      head: r.head !== false,
      chest: r.chest !== false,
      cloth: r.cloth !== false,
      accessory: r.accessory !== false,
    },
    autoColliders: raw.autoColliders !== false,
    clothCohesion: raw.clothCohesion !== false,
    antiClipSafety: raw.antiClipSafety !== false,
  };
}

// Classifies any physics bone entry into one of the 4 user-friendly Simple Mode regions.
export function classifySimpleRegion(entry) {
  if (!entry) return "accessory";
  if (entry.region === "chest" || entry.preset === "soft_tissue") {
    return entry.region === "pelvis" ? "cloth" : "chest";
  }
  if (entry.region === "head" || entry.preset === "hair_soft" || entry.preset === "ponytail") {
    return entry.preset === "accessory" ? "accessory" : "head";
  }
  if (entry.preset === "cloth" || entry.region === "pelvis" || entry.region === "torso" || entry.region === "arm" || entry.region === "leg") {
    return entry.preset === "accessory" ? "accessory" : "cloth";
  }
  return "accessory";
}

// Deterministically derives active bones, body colliders, and XPBD links from an immutable base bone pool
// and Simple Mode settings—preventing floating-point compounding drift across repeated slider drags.
export function applySimplePhysicsConfig(baseEntries, simpleRaw, src, target, fitted = null) {
  const cfg = sanitizeSimplePhysicsConfig(simpleRaw);
  const pool = Array.isArray(baseEntries) ? baseEntries : [];

  const bounce = cfg.bounciness;
  const soft = cfg.softness;
  const grav = cfg.gravity;
  const wind = cfg.wind;

  const active = [];
  for (const raw of pool) {
    if (!raw) continue;
    const grp = classifySimpleRegion(raw);
    if (!cfg.regions[grp]) continue;

    // Derive from the bone's clean preset baseline (or its initial base snapshot) so repeated calls never drift.
    const presetBase = PHYSICS_PRESETS[raw.preset] || PHYSICS_PRESETS.accessory;
    const baseStiff = Number(raw._baseStiffness ?? raw.stiffness ?? presetBase.stiffness);
    const baseDamp = Number(raw._baseDamping ?? raw.damping ?? presetBase.damping);
    const baseInertia = Number(raw._baseInertia ?? raw.inertia ?? presetBase.inertia);
    const baseGrav = Number(raw._baseGravity ?? raw.gravity ?? presetBase.gravity);
    const baseWind = Number(raw._baseWind ?? raw.wind ?? presetBase.wind ?? 0.25);
    const baseAngle = Number(raw._baseMaxAngle ?? raw.maxAngle ?? presetBase.maxAngle);
    const basePitchMin = Number(raw._basePitchMin ?? raw.pitchMin ?? presetBase.pitchMin ?? -baseAngle);
    const basePitchMax = Number(raw._basePitchMax ?? raw.pitchMax ?? presetBase.pitchMax ?? baseAngle);
    const baseYawMax = Number(raw._baseYawMax ?? raw.yawMax ?? presetBase.yawMax ?? Math.round(baseAngle * 0.65));
    const baseStretch = Number(raw._baseStretch ?? raw.stretch ?? presetBase.stretch ?? 0);

    // Higher softness -> lower stiffness & slightly wider cone; higher bounciness -> lower damping & higher inertia.
    const stiff = +THREE.MathUtils.clamp(baseStiff / Math.pow(soft, 0.85), 2, 60).toFixed(1);
    const damp = +THREE.MathUtils.clamp(baseDamp / Math.pow(bounce, 0.55), 0.08, 0.92).toFixed(3);
    const inertia = +THREE.MathUtils.clamp(baseInertia * Math.pow(bounce, 0.65), 0.2, 2.5).toFixed(2);
    const gravity = +THREE.MathUtils.clamp(baseGrav * grav, 0, 2.5).toFixed(2);
    const windAmt = +THREE.MathUtils.clamp(baseWind * wind, 0, 2.0).toFixed(2);
    const maxAngle = +THREE.MathUtils.clamp(baseAngle * (0.72 + 0.28 * soft), 5, 85).toFixed(1);
    let pitchMin = +THREE.MathUtils.clamp(basePitchMin * (0.78 + 0.22 * soft), -maxAngle, 0).toFixed(1);
    const pitchMax = +THREE.MathUtils.clamp(basePitchMax * (0.72 + 0.28 * soft), 0, maxAngle).toFixed(1);
    const yawMax = +THREE.MathUtils.clamp(baseYawMax * (0.75 + 0.25 * soft), 2, maxAngle).toFixed(1);
    const stretch = baseStretch > 0 ? +THREE.MathUtils.clamp(baseStretch * Math.pow(bounce, 0.5), 0, 0.12).toFixed(4) : 0;

    if (cfg.antiClipSafety) {
      if (grp === "chest") pitchMin = Math.max(pitchMin, -6);
      else if (grp === "cloth") pitchMin = Math.max(pitchMin, -12);
      else if (grp === "head") pitchMin = Math.max(pitchMin, -28);
    }

    active.push({
      ...raw,
      stiffness: stiff,
      damping: damp,
      inertia,
      gravity,
      wind: windAmt,
      maxAngle,
      pitchMin,
      pitchMax,
      yawMin: -yawMax,
      yawMax,
      stretch,
      _baseStiffness: baseStiff,
      _baseDamping: baseDamp,
      _baseInertia: baseInertia,
      _baseGravity: baseGrav,
      _baseWind: baseWind,
      _baseMaxAngle: baseAngle,
      _basePitchMin: basePitchMin,
      _basePitchMax: basePitchMax,
      _baseYawMax: baseYawMax,
      _baseStretch: baseStretch,
    });
  }

  const linked = src ? linkPhysicsChains(src, active) : active;
  const colliders = cfg.autoColliders && linked.length && target ? autoBodyColliders(target, fitted) : [];
  const boneConstraints = cfg.clothCohesion && linked.length >= 2 && src ? autoBoneConstraints(linked, src, fitted) : [];
  return { entries: linked, colliders, boneConstraints, simple: cfg };
}

export function exportPhysicsProfileJson({ mode = "advanced", simple = null, entries = [], colliders = [], boneConstraints = [] }) {
  const payload = serializePhysics(entries, {
    version: 2,
    mode: mode === "simple" ? "simple" : "advanced",
    simple: simple ? sanitizeSimplePhysicsConfig(simple) : null,
    colliders,
    boneConstraints,
  });
  return JSON.stringify(payload, null, 2);
}

export function importPhysicsProfileJson(jsonText, src, target) {
  const parsed = JSON.parse(String(jsonText || ""));
  const rawBones = Array.isArray(parsed) ? parsed : Array.isArray(parsed?.bones) ? parsed.bones : null;
  if (!rawBones) throw new Error("Physics JSON must be a bone array or v2 object with a 'bones' array.");

  const byName = new Map((src?.info || []).map((b, i) => [b.name, i]));
  const validSlots = new Set(availablePhysicsSlots(target, { includeOverflow: true }).map((s) => s.game));
  const usedGame = new Set();
  const entries = [];

  for (const b of rawBones) {
    if (!b || typeof b !== "object") continue;
    const gameBone = b.gameBone || b.bone;
    if (!gameBone || (validSlots.size && !validSlots.has(gameBone)) || usedGame.has(gameBone)) continue;
    const srcName = b.sourceName || b.source || "";
    const idx = byName.has(srcName) ? byName.get(srcName) : (Number.isInteger(b.sourceIndex) ? b.sourceIndex : -1);
    if (src && (idx < 0 || idx >= src.bones.length)) continue;
    usedGame.add(gameBone);
    const base = makePhysicsEntry(
      idx,
      src ? src.info[idx].name : (srcName || gameBone),
      gameBone,
      b.region || "torso",
      PHYSICS_PRESETS[b.preset] ? b.preset : "accessory",
    );
    entries.push({
      ...base,
      ...b,
      sourceIndex: idx,
      sourceName: src ? src.info[idx].name : (srcName || gameBone),
      gameBone,
      jointType: JOINT_TYPES[b.jointType] ? b.jointType : base.jointType,
    });
  }

  const linked = src ? linkPhysicsChains(src, entries) : entries;
  const colliders = Array.isArray(parsed?.colliders)
    ? parsed.colliders.filter((c) => c && COLLIDER_TYPES[c.type] && c.bone).map((c) => makeBodyCollider(c))
    : [];
  const boneSet = new Set(linked.map((e) => e.gameBone));
  const boneConstraints = Array.isArray(parsed?.boneConstraints)
    ? parsed.boneConstraints
        .filter((l) => l && l.boneA && l.boneB && l.boneA !== l.boneB && (!boneSet.size || (boneSet.has(l.boneA) && boneSet.has(l.boneB))))
        .map((l, idx) => ({
          id: l.id || `xpbd_imp_${idx}`,
          boneA: l.boneA,
          boneB: l.boneB,
          restLength: Math.max(0.01, Number(l.restLength) || 0.12),
          compliance: XPBD_COMPLIANCE[l.compliance] ? l.compliance : "leather",
        }))
    : [];

  return {
    mode: parsed?.mode === "simple" ? "simple" : "advanced",
    simple: parsed?.simple ? sanitizeSimplePhysicsConfig(parsed.simple) : defaultSimplePhysicsConfig(),
    entries: linked,
    colliders,
    boneConstraints,
  };
}

// ============================================================================
// KawaiiPhysics-faithful Geometry & Constraint Solvers (exported for unit tests)
// ============================================================================

// Spherical limit: limitOuter=false pushes particle OUTSIDE sphere (body collision);
// limitOuter=true pulls particle INSIDE sphere (containment limit).
export function projectSphereLimit(pos, boneRadius, center, colRadius, limitOuter = false) {
  const dx = pos.x - center.x;
  const dy = pos.y - center.y;
  const dz = pos.z - center.z;
  const distSq = dx * dx + dy * dy + dz * dz;
  if (!limitOuter) {
    const minDist = colRadius + boneRadius;
    if (distSq < minDist * minDist) {
      const dist = Math.sqrt(distSq);
      if (dist > 1e-6) {
        const s = minDist / dist;
        pos.set(center.x + dx * s, center.y + dy * s, center.z + dz * s);
      } else {
        pos.set(center.x, center.y + minDist, center.z);
      }
      return true;
    }
    return false;
  } else {
    const maxDist = Math.max(0.005, colRadius - boneRadius);
    if (distSq > maxDist * maxDist) {
      const dist = Math.sqrt(distSq);
      const s = maxDist / dist;
      pos.set(center.x + dx * s, center.y + dy * s, center.z + dz * s);
      return true;
    }
    return false;
  }
}

// Capsule limit: closest point on segment [segA, segB] -> sphere push-out.
export function projectCapsuleLimit(pos, boneRadius, segA, segB, colRadius) {
  const abx = segB.x - segA.x;
  const aby = segB.y - segA.y;
  const abz = segB.z - segA.z;
  const abLenSq = abx * abx + aby * aby + abz * abz;
  let t = 0;
  if (abLenSq > 1e-8) {
    t = ((pos.x - segA.x) * abx + (pos.y - segA.y) * aby + (pos.z - segA.z) * abz) / abLenSq;
    t = Math.max(0, Math.min(1, t));
  }
  const cx = segA.x + abx * t;
  const cy = segA.y + aby * t;
  const cz = segA.z + abz * t;
  const dx = pos.x - cx;
  const dy = pos.y - cy;
  const dz = pos.z - cz;
  const minDist = colRadius + boneRadius;
  const distSq = dx * dx + dy * dy + dz * dz;
  if (distSq < minDist * minDist) {
    const dist = Math.sqrt(distSq);
    if (dist > 1e-6) {
      const s = minDist / dist;
      pos.set(cx + dx * s, cy + dy * s, cz + dz * s);
    } else {
      pos.set(cx + minDist, cy, cz);
    }
    return true;
  }
  return false;
}

// Oriented Box limit (KawaiiPhysics BoxLimit): closest point on local AABB + minimum-penetration-axis interior push-out.
export function projectBoxLimit(pos, boneRadius, boxCenter, boxQuat, halfExtents) {
  const invQ = boxQuat.clone().invert();
  const local = pos.clone().sub(boxCenter).applyQuaternion(invQ);
  const hx = Math.max(0.005, halfExtents.x);
  const hy = Math.max(0.005, halfExtents.y);
  const hz = Math.max(0.005, halfExtents.z);

  const clampedX = Math.max(-hx, Math.min(hx, local.x));
  const clampedY = Math.max(-hy, Math.min(hy, local.y));
  const clampedZ = Math.max(-hz, Math.min(hz, local.z));

  const inside = Math.abs(local.x) < hx && Math.abs(local.y) < hy && Math.abs(local.z) < hz;
  if (inside) {
    // Push out along minimum-penetration face (matches KawaiiPhysics BoxLimit interior handling).
    const px = hx - Math.abs(local.x);
    const py = hy - Math.abs(local.y);
    const pz = hz - Math.abs(local.z);
    if (px <= py && px <= pz) local.x = (local.x >= 0 ? 1 : -1) * (hx + boneRadius);
    else if (py <= pz) local.y = (local.y >= 0 ? 1 : -1) * (hy + boneRadius);
    else local.z = (local.z >= 0 ? 1 : -1) * (hz + boneRadius);
    pos.copy(local.applyQuaternion(boxQuat).add(boxCenter));
    return true;
  }

  const dx = local.x - clampedX;
  const dy = local.y - clampedY;
  const dz = local.z - clampedZ;
  const distSq = dx * dx + dy * dy + dz * dz;
  if (distSq < boneRadius * boneRadius) {
    const dist = Math.sqrt(distSq);
    if (dist > 1e-6) {
      const s = boneRadius / dist;
      local.set(clampedX + dx * s, clampedY + dy * s, clampedZ + dz * s);
    } else {
      local.y = hy + boneRadius;
    }
    pos.copy(local.applyQuaternion(boxQuat).add(boxCenter));
    return true;
  }
  return false;
}

// Planar half-space limit: keeps particle on the +normal side of plane at distance >= boneRadius.
export function projectPlanarLimit(pos, boneRadius, planePoint, planeNormal) {
  const nLen = planeNormal.length();
  if (nLen < 1e-6) return false;
  const nx = planeNormal.x / nLen;
  const ny = planeNormal.y / nLen;
  const nz = planeNormal.z / nLen;
  const signedDist = (pos.x - planePoint.x) * nx + (pos.y - planePoint.y) * ny + (pos.z - planePoint.z) * nz;
  if (signedDist < boneRadius) {
    const push = boneRadius - signedDist;
    pos.x += nx * push;
    pos.y += ny * push;
    pos.z += nz * push;
    return true;
  }
  return false;
}

// Exact Newton-Eberly closest-point-on-ellipse projection supporting asymmetric semi-axes per quadrant
// (matches KawaiiPhysics Elliptical / Per-Axis angular limits without corner pinching).
export function clampEllipticalAngle(pitchDeg, yawDeg, pitchMin, pitchMax, yawMin, yawMax) {
  const a = Math.max(0.5, pitchDeg >= 0 ? Math.abs(pitchMax) : Math.abs(pitchMin));
  const b = Math.max(0.5, yawDeg >= 0 ? Math.abs(yawMax) : Math.abs(yawMin));
  // Handle zero-allowance half-space (e.g. pitchMin == 0 -> hard stop on negative side)
  const sp = pitchDeg < 0 && pitchMin >= 0 ? 0 : (pitchDeg > 0 && pitchMax <= 0 ? 0 : pitchDeg);
  const sy = yawDeg < 0 && yawMin >= 0 ? 0 : (yawDeg > 0 && yawMax <= 0 ? 0 : yawDeg);
  const normSq = (sp * sp) / (a * a) + (sy * sy) / (b * b);
  if (normSq <= 1.0) return { pitch: sp, yaw: sy, clamped: sp !== pitchDeg || sy !== yawDeg };

  // First-quadrant Newton-Eberly root solve for g(t) = (e0*y0/(t+e0^2))^2 + (e1*y1/(t+e1^2))^2 - 1 = 0
  const signP = sp < 0 ? -1 : 1;
  const signY = sy < 0 ? -1 : 1;
  const swapped = b > a;
  const e0 = swapped ? b : a;
  const e1 = swapped ? a : b;
  const y0 = swapped ? Math.abs(sy) : Math.abs(sp);
  const y1 = swapped ? Math.abs(sp) : Math.abs(sy);

  let x0 = 0;
  let x1 = 0;
  if (y1 > 1e-9) {
    if (y0 > 1e-9) {
      const z0 = y0 / e0;
      const z1 = y1 / e1;
      const r0 = (e0 / e1) * (e0 / e1);
      let t = Math.max(r0 * z0 - 1, z1 - 1);
      const tMin = -1 + 1e-12;
      if (t < tMin) t = tMin;
      for (let iter = 0; iter < 12; iter++) {
        const d0 = t + r0;
        const d1 = t + 1;
        const n0 = (r0 * z0) / d0;
        const n1 = z1 / d1;
        const g = n0 * n0 + n1 * n1 - 1;
        if (Math.abs(g) < 1e-10) break;
        const dg = -2 * ((n0 * n0) / d0 + (n1 * n1) / d1);
        if (Math.abs(dg) < 1e-14) break;
        t = Math.max(tMin, t - g / dg);
      }
      x0 = (r0 * y0) / (t + r0);
      x1 = y1 / (t + 1);
    } else {
      x0 = 0;
      x1 = e1;
    }
  } else {
    const num0 = e0 * y0;
    const denom = e0 * e0 - e1 * e1;
    if (denom > 1e-9 && num0 < denom) {
      const xde0 = num0 / denom;
      x0 = e0 * xde0;
      x1 = e1 * Math.sqrt(Math.max(0, 1 - xde0 * xde0));
    } else {
      x0 = e0;
      x1 = 0;
    }
  }

  const outP = signP * (swapped ? x1 : x0);
  const outY = signY * (swapped ? x0 : x1);
  return { pitch: outP, yaw: outY, clamped: true };
}

// Applies KawaiiPhysics joint angle constraint (Ball/Cone, Elliptical, Hinge, Planar X/Y/Z) to unit direction DIR
// relative to REST_DIR and orthonormal tangent frame (BASIS_PITCH_AXIS, BASIS_YAW_AXIS).
export function applyJointAngleLimit(dir, restDir, basisPitch, basisYaw, cfg) {
  const out = dir.clone().normalize();
  const jointType = cfg.jointType || "ball";
  const maxAngle = THREE.MathUtils.clamp(Number(cfg.maxAngle) || 35, 1, 88);
  const pMin = THREE.MathUtils.clamp(Number.isFinite(Number(cfg.pitchMin)) ? Number(cfg.pitchMin) : -maxAngle, -88, 0);
  const pMax = THREE.MathUtils.clamp(Number.isFinite(Number(cfg.pitchMax)) ? Number(cfg.pitchMax) : maxAngle, 0, 88);
  const yMin = THREE.MathUtils.clamp(Number.isFinite(Number(cfg.yawMin)) ? Number(cfg.yawMin) : -maxAngle * (cfg.yawScale ?? 0.65), -88, 0);
  const yMax = THREE.MathUtils.clamp(Number.isFinite(Number(cfg.yawMax)) ? Number(cfg.yawMax) : maxAngle * (cfg.yawScale ?? 0.65), 0, 88);

  const rad2deg = 180 / Math.PI;
  const deg2rad = Math.PI / 180;

  // Planar axis locks project out displacement along the locked axis in local frame first.
  if (jointType === "planar_x" || jointType === "planar_y" || jointType === "planar_z") {
    const lockAxis = jointType === "planar_x"
      ? new THREE.Vector3(1, 0, 0)
      : jointType === "planar_y"
        ? new THREE.Vector3(0, 1, 0)
        : new THREE.Vector3(0, 0, 1);
    const delta = out.clone().sub(restDir);
    delta.addScaledVector(lockAxis, -delta.dot(lockAxis));
    out.copy(restDir).add(delta);
    if (out.lengthSq() > 1e-8) out.normalize();
    else out.copy(restDir);
  }

  if (jointType === "hinge") {
    // Hinge constrains motion strictly to the (restDir, basisPitch) plane, clamping signed angle to [pMin, pMax].
    const cRest = out.dot(restDir);
    const cPitch = out.dot(basisPitch);
    const ang = THREE.MathUtils.clamp(Math.atan2(cPitch, cRest) * rad2deg, pMin, pMax) * deg2rad;
    return restDir.clone().multiplyScalar(Math.cos(ang)).addScaledVector(basisPitch, Math.sin(ang)).normalize();
  }

  if (jointType === "elliptical") {
    const cRest = Math.max(-0.9999, Math.min(1, out.dot(restDir)));
    const cPitch = out.dot(basisPitch);
    const cYaw = out.dot(basisYaw);
    const totalRad = Math.acos(cRest);
    const planarLen = Math.hypot(cPitch, cYaw);
    if (planarLen < 1e-7 || totalRad < 1e-7) return out;
    const totalDeg = totalRad * rad2deg;
    const pitchDeg = totalDeg * (cPitch / planarLen);
    const yawDeg = totalDeg * (cYaw / planarLen);
    const clamped = clampEllipticalAngle(pitchDeg, yawDeg, pMin, pMax, yMin, yMax);
    if (!clamped.clamped) return out;
    const newTotalRad = Math.hypot(clamped.pitch, clamped.yaw) * deg2rad;
    if (newTotalRad < 1e-7) return restDir.clone();
    const sinT = Math.sin(newTotalRad);
    const cosT = Math.cos(newTotalRad);
    const invNorm = 1 / Math.hypot(clamped.pitch, clamped.yaw);
    return restDir.clone()
      .multiplyScalar(cosT)
      .addScaledVector(basisPitch, sinT * clamped.pitch * invNorm)
      .addScaledVector(basisYaw, sinT * clamped.yaw * invNorm)
      .normalize();
  }

  // Default: Ball / Cone limit (plus planar_* after projection)
  const dot = Math.max(-1, Math.min(1, out.dot(restDir)));
  const angDeg = Math.acos(dot) * rad2deg;
  if (angDeg <= maxAngle) return out;
  const tangent = out.clone().addScaledVector(restDir, -dot);
  if (tangent.lengthSq() < 1e-10) return restDir.clone();
  tangent.normalize();
  const rad = maxAngle * deg2rad;
  return restDir.clone().multiplyScalar(Math.cos(rad)).addScaledVector(tangent, Math.sin(rad)).normalize();
}

// Single XPBD distance constraint projection (KawaiiPhysics AnimNode_KawaiiPhysics_Constraint).
export function solveXpbdBoneConstraint(posA, posB, restLen, complianceVal, dt, lambdaState) {
  const dx = posA.x - posB.x;
  const dy = posA.y - posB.y;
  const dz = posA.z - posB.z;
  const dist = Math.hypot(dx, dy, dz);
  if (dist < 1e-6) return false;
  const C = dist - restLen;
  if (Math.abs(C) < 1e-6) return false;
  const alpha = complianceVal / Math.max(1e-8, dt * dt);
  const deltaLambda = (-C - alpha * (lambdaState.lambda || 0)) / (2.0 + alpha);
  lambdaState.lambda = (lambdaState.lambda || 0) + deltaLambda;
  const nx = dx / dist;
  const ny = dy / dist;
  const nz = dz / dist;
  posA.x += nx * deltaLambda;
  posA.y += ny * deltaLambda;
  posA.z += nz * deltaLambda;
  posB.x -= nx * deltaLambda;
  posB.y -= ny * deltaLambda;
  posB.z -= nz * deltaLambda;
  return true;
}

function defaultRestTipWorldDir(region) {
  if (region === "chest") return new THREE.Vector3(0, -0.15, 0.988).normalize();
  if (region === "head") return new THREE.Vector3(0, -0.92, -0.39).normalize();
  if (region === "torso") return new THREE.Vector3(0, -0.94, -0.34).normalize();
  return new THREE.Vector3(0, -1, 0);
}

// Live viewport KawaiiPhysics Verlet + Colliders + Joint Angle Limits + XPBD Bone-to-Bone simulator
// matching plugin/src/jiggle.cpp.
export class PhysicsPreview {
  constructor(fitted, entries, { colliders = [], boneConstraints = [] } = {}) {
    this.fitted = fitted;
    this.items = [];
    this.colliders = [];
    this.boneConstraints = [];
    this.impulse = new THREE.Vector3();
    this.windOn = false;
    this.time = 0;

    fitted?.root?.updateMatrixWorld(true);

    const byGame = new Map();
    for (const e of entries || []) {
      const boneName = e.gameBone || e.bone;
      const bone = fitted?.bones?.get(boneName);
      if (!bone || !bone.parent) continue;

      const restQ = (fitted.restLocal.get(bone.name) || bone.quaternion).clone();
      const restP = (fitted.restPos.get(bone.name) || bone.position).clone();
      const boneWorldPos = bone.getWorldPosition(new THREE.Vector3());
      const boneWorldQ = bone.getWorldQuaternion(new THREE.Quaternion());
      const invBoneWorldQ = boneWorldQ.clone().invert();

      // Determine rest tip vector in bone-local frame (from first child bone if present, else region heuristic).
      let tipDirWorld = defaultRestTipWorldDir(e.region);
      let boneLen = Number(e.boneLength) > 0.01 ? Number(e.boneLength) : 0;
      const childBone = bone.children?.find((c) => c.isBone);
      if (childBone) {
        const childPos = childBone.getWorldPosition(new THREE.Vector3());
        const diff = childPos.sub(boneWorldPos);
        if (diff.length() > 0.015) {
          if (!boneLen) boneLen = THREE.MathUtils.clamp(diff.length(), 0.05, 0.45);
          tipDirWorld = diff.normalize();
        }
      }
      if (!boneLen) {
        boneLen = e.region === "chest" ? 0.08 : e.preset === "ponytail" ? 0.18 : 0.12;
      }

      // Build orthonormal rest basis (restDir, pitchAxis, yawAxis) in bone-local space.
      const restDirLocal = tipDirWorld.clone().applyQuaternion(invBoneWorldQ).normalize();
      const worldFwd = Math.abs(tipDirWorld.z) < 0.85 ? new THREE.Vector3(0, 0, 1) : new THREE.Vector3(0, 1, 0);
      const pitchWorld = worldFwd.clone().addScaledVector(tipDirWorld, -worldFwd.dot(tipDirWorld)).normalize();
      const yawWorld = new THREE.Vector3().crossVectors(tipDirWorld, pitchWorld).normalize();
      const pitchAxisLocal = pitchWorld.clone().applyQuaternion(invBoneWorldQ).normalize();
      const yawAxisLocal = yawWorld.clone().applyQuaternion(invBoneWorldQ).normalize();

      const restTipWorld = boneWorldPos.clone().addScaledVector(tipDirWorld, boneLen);
      const item = {
        cfg: e,
        bone,
        boneName,
        parentItem: null,
        restQ,
        restP,
        boneLen,
        restDirLocal,
        pitchAxisLocal,
        yawAxisLocal,
        tipPos: restTipWorld.clone(),
        prevTipPos: restTipWorld.clone(),
        prevParentPos: boneWorldPos.clone(),
        prevParentQ: bone.parent.getWorldQuaternion(new THREE.Quaternion()),
        prevVel: new THREE.Vector3(),
        emaAccel: new THREE.Vector3(),
        offset: new THREE.Vector3(),
        linVel: new THREE.Vector3(),
        lastDeltaQ: new THREE.Quaternion(),
        sleepTimer: 0,
        sleeping: false,
        init: false,
      };
      this.items.push(item);
      byGame.set(boneName, item);
    }

    // Sort parents before children so chain propagation and world matrices stay top-down.
    this.items.sort((a, b) => (a.cfg.chainDepth || 0) - (b.cfg.chainDepth || 0));
    for (const it of this.items) {
      if (it.cfg.chainParent && byGame.has(it.cfg.chainParent)) {
        it.parentItem = byGame.get(it.cfg.chainParent);
      }
    }

    // Bind body colliders to live driving bones and capture rest world quaternion for delta rotation.
    for (const c of colliders || []) {
      const drv = fitted?.bones?.get(c.bone);
      if (!drv) continue;
      this.colliders.push({
        cfg: c,
        bone: drv,
        restWorldQInv: drv.getWorldQuaternion(new THREE.Quaternion()).invert(),
        offsetVec: new THREE.Vector3(...(c.offset || [0, 0, 0])),
        axisVec: new THREE.Vector3(...(c.axis || [0, 1, 0])).normalize(),
        extentVec: new THREE.Vector3(...(c.extent || [0.1, 0.1, 0.1])),
      });
    }

    // Bind XPBD bone-to-bone constraints.
    for (const l of boneConstraints || []) {
      const a = byGame.get(l.boneA);
      const b = byGame.get(l.boneB);
      if (!a || !b || a === b) continue;
      const restLen = Number(l.restLength) > 0.005 ? Number(l.restLength) : a.tipPos.distanceTo(b.tipPos);
      const comp = XPBD_COMPLIANCE[l.compliance]?.value ?? XPBD_COMPLIANCE.leather.value;
      this.boneConstraints.push({
        cfg: l,
        a,
        b,
        restLen: Math.max(0.01, restLen),
        compliance: comp,
        lambdaState: { lambda: 0 },
      });
    }

    this._v1 = new THREE.Vector3();
    this._v2 = new THREE.Vector3();
    this._v3 = new THREE.Vector3();
    this._v4 = new THREE.Vector3();
    this._q1 = new THREE.Quaternion();
    this._q2 = new THREE.Quaternion();
  }

  shake(strength = 18) {
    const sx = (Math.random() < 0.5 ? -1 : 1) * (0.65 + Math.random() * 0.35) * strength;
    const sz = (Math.random() < 0.5 ? -1 : 1) * (0.55 + Math.random() * 0.45) * strength;
    this.impulse.set(sx, strength * 0.45, sz);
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
      it.offset.set(0, 0, 0);
      it.linVel.set(0, 0, 0);
      it.emaAccel.set(0, 0, 0);
      it.lastDeltaQ.identity();
      it.sleepTimer = 0;
      it.sleeping = false;
      it.init = false;
      it.bone.quaternion.copy(it.restQ);
      it.bone.position.copy(it.restP);
    }
    this.fitted?.root?.updateMatrixWorld(true);
    for (const it of this.items) {
      const p = it.bone.getWorldPosition(new THREE.Vector3());
      const q = it.bone.getWorldQuaternion(new THREE.Quaternion());
      const tip = p.clone().addScaledVector(it.restDirLocal.clone().applyQuaternion(q), it.boneLen);
      it.tipPos.copy(tip);
      it.prevTipPos.copy(tip);
      it.prevParentPos.copy(p);
    }
  }

  _evalColliderWorld(col) {
    col.bone.updateWorldMatrix(true, false);
    const origin = col.bone.getWorldPosition(new THREE.Vector3());
    const deltaQ = col.bone.getWorldQuaternion(new THREE.Quaternion()).multiply(col.restWorldQInv);
    const center = origin.clone().add(col.offsetVec.clone().applyQuaternion(deltaQ));
    const axis = col.axisVec.clone().applyQuaternion(deltaQ).normalize();
    return { center, axis, deltaQ };
  }

  update(dt, animated = false) {
    if (!this.items.length || !(dt > 0)) return;
    const stepDt = Math.min(dt, 0.05);
    this.time += stepDt;
    const substeps = Math.max(1, Math.min(4, Math.ceil(stepDt / (1 / 120))));
    const h = stepDt / substeps;
    const emaAlpha = 1 - Math.exp(-stepDt * 24);

    // 1. Pre-evaluate live world poses of all body colliders for this frame.
    const liveCols = this.colliders.map((col) => {
      const w = this._evalColliderWorld(col);
      const halfL = (Number(col.cfg.length) || 0) * 0.5;
      return {
        cfg: col.cfg,
        center: w.center,
        axis: w.axis,
        deltaQ: w.deltaQ,
        segA: w.center.clone().addScaledVector(w.axis, -halfL),
        segB: w.center.clone().addScaledVector(w.axis, halfL),
        extent: col.extentVec,
      };
    });

    // 2. Capture posed root positions & posed rest-frame orientations before physics override.
    const poseData = this.items.map((it) => {
      if (!animated) {
        it.bone.quaternion.copy(it.restQ);
        it.bone.position.copy(it.restP);
      } else {
        // Strip previous frame's physics delta before reading live animation pose.
        it.bone.quaternion.multiply(it.lastDeltaQ.clone().invert());
      }
      it.bone.updateWorldMatrix(true, false);
      const rootPos = it.bone.getWorldPosition(new THREE.Vector3());
      const poseWorldQ = it.bone.getWorldQuaternion(new THREE.Quaternion());
      const invPoseWorldQ = poseWorldQ.clone().invert();
      const poseDir = it.restDirLocal.clone().applyQuaternion(poseWorldQ).normalize();
      const poseTip = rootPos.clone().addScaledVector(poseDir, it.boneLen);

      if (!it.init) {
        it.tipPos.copy(poseTip);
        it.prevTipPos.copy(poseTip);
        it.prevParentPos.copy(rootPos);
        it.prevVel.set(0, 0, 0);
        it.emaAccel.set(0, 0, 0);
        it.init = true;
      }

      const vel = this._v1.subVectors(rootPos, it.prevParentPos).divideScalar(Math.max(stepDt, 1e-4));
      if (rootPos.distanceTo(it.prevParentPos) > 1.5) {
        // Teleport guard
        it.tipPos.copy(poseTip);
        it.prevTipPos.copy(poseTip);
        vel.set(0, 0, 0);
        it.prevVel.set(0, 0, 0);
        it.emaAccel.set(0, 0, 0);
      }
      const accel = this._v2.subVectors(vel, it.prevVel).divideScalar(Math.max(stepDt, 1e-4));
      it.emaAccel.lerp(accel, emaAlpha);
      const totalAccel = it.emaAccel.clone().add(this.impulse);

      // World damping translates prevTipPos with root movement so fast locomotion stays stable.
      const wdLoc = THREE.MathUtils.clamp(Number(it.cfg.worldDampingLoc) ?? 0.80, 0, 1);
      const moveDelta = this._v3.subVectors(rootPos, it.prevParentPos).multiplyScalar(1 - wdLoc);
      it.prevTipPos.add(moveDelta);
      it.tipPos.add(moveDelta);

      it.prevParentPos.copy(rootPos);
      it.prevVel.copy(vel);

      return { it, rootPos, poseWorldQ, invPoseWorldQ, poseDir, poseTip, totalAccel };
    });

    // 3. Fixed-substep Verlet + Stiffness + Collision Limits + Joint Angle Limits + Bone Length + XPBD.
    for (let s = 0; s < substeps; s++) {
      for (const pd of poseData) {
        const { it, rootPos, poseWorldQ, invPoseWorldQ, poseTip, totalAccel } = pd;
        const k = Math.max(1, Number(it.cfg.stiffness) || 12);
        const damp = THREE.MathUtils.clamp(Number(it.cfg.damping) || 0.35, 0.05, 0.98);
        const inertia = Number(it.cfg.inertia) || 1.0;
        const grav = Number(it.cfg.gravity) || 0;
        const windGain = this.windOn ? (Number(it.cfg.wind) || 0.35) : 0;
        const radius = THREE.MathUtils.clamp(Number(it.cfg.radius) || 0.025, 0.004, 0.25);

        // Verlet velocity with exponential frame-rate-independent damping.
        const omega = Math.sqrt(k * 4.5);
        const cDamp = 2.0 * damp * omega;
        const velDamp = Math.exp(-cDamp * h);
        const vx = (it.tipPos.x - it.prevTipPos.x) * velDamp;
        const vy = (it.tipPos.y - it.prevTipPos.y) * velDamp;
        const vz = (it.tipPos.z - it.prevTipPos.z) * velDamp;
        it.prevTipPos.copy(it.tipPos);

        // External acceleration (gravity + wind + inertial reaction) + Hooke spring pull toward posed tip.
        const windX = windGain ? (Math.sin(this.time * 3.1 + (it.cfg.chainDepth || 0) * 0.7) * 0.6 + 0.5) * windGain * 14.0 : 0;
        const windZ = windGain ? Math.cos(this.time * 2.3 + (it.cfg.sourceIndex || 0) * 0.5) * windGain * 10.0 : 0;
        const stiffK = omega * omega;
        const ax = THREE.MathUtils.clamp(-totalAccel.x * inertia * 0.85 + windX, -120, 120) + (poseTip.x - it.tipPos.x) * stiffK;
        const ay = THREE.MathUtils.clamp(-totalAccel.y * inertia * 0.85 - grav * 4.5, -120, 120) + (poseTip.y - it.tipPos.y) * stiffK;
        const az = THREE.MathUtils.clamp(-totalAccel.z * inertia * 0.85 + windZ, -120, 120) + (poseTip.z - it.tipPos.z) * stiffK;

        it.tipPos.x += vx + ax * h * h;
        it.tipPos.y += vy + ay * h * h;
        it.tipPos.z += vz + az * h * h;

        // Body collision limits filtered by region bitmask.
        const mask = (Number.isInteger(it.cfg.collideMask) ? it.cfg.collideMask : REGION_MASK.all) & regionBit(it.cfg.region);
        for (const col of liveCols) {
          if ((col.cfg.categoryMask & mask) === 0) continue;
          if (col.cfg.type === "sphere") {
            projectSphereLimit(it.tipPos, radius, col.center, col.cfg.radius, !!col.cfg.limitOuter);
          } else if (col.cfg.type === "capsule") {
            projectCapsuleLimit(it.tipPos, radius, col.segA, col.segB, col.cfg.radius);
          } else if (col.cfg.type === "box") {
            projectBoxLimit(it.tipPos, radius, col.center, col.deltaQ, col.extent);
          } else if (col.cfg.type === "planar") {
            if (projectPlanarLimit(it.tipPos, radius, col.center, col.axis)) {
              const rootAbove = this._v4.subVectors(rootPos, col.center).dot(col.axis) - radius;
              if (rootAbove > 0 && rootAbove < it.boneLen) {
                const rel = it.tipPos.clone().sub(rootPos);
                const tang = rel.addScaledVector(col.axis, -rel.dot(col.axis));
                if (tang.lengthSq() < 1e-8) tang.set(0, 0, 1);
                tang.normalize();
                const reqTang = Math.sqrt(Math.max(0, it.boneLen * it.boneLen - rootAbove * rootAbove));
                it.tipPos.copy(rootPos).addScaledVector(col.axis, -rootAbove).addScaledVector(tang, reqTang);
              }
            }
          }
        }

        // Joint angle limit in pose-local space + bone length preservation.
        const localDir = this._v4.subVectors(it.tipPos, rootPos);
        if (localDir.lengthSq() < 1e-10) localDir.copy(pd.poseDir);
        localDir.applyQuaternion(invPoseWorldQ).normalize();
        const clampedLocal = applyJointAngleLimit(localDir, it.restDirLocal, it.pitchAxisLocal, it.yawAxisLocal, it.cfg);
        const clampedWorld = clampedLocal.applyQuaternion(poseWorldQ).normalize();
        it.tipPos.copy(rootPos).addScaledVector(clampedWorld, it.boneLen);

        // Optional linear soft-tissue stretch along local acceleration.
        const stretch = THREE.MathUtils.clamp(Number(it.cfg.stretch) || 0, 0, 0.15);
        if (stretch > 0) {
          const localA = totalAccel.clone().applyQuaternion(invPoseWorldQ);
          const c = 2 * damp * Math.sqrt(k);
          const expD = Math.exp(-c * h);
          it.linVel.x = (it.linVel.x + (THREE.MathUtils.clamp(-localA.x * 0.002 * inertia, -0.5, 0.5) - k * it.offset.x) * h) * expD;
          it.linVel.y = (it.linVel.y + (THREE.MathUtils.clamp(-localA.y * 0.003 * inertia, -0.5, 0.5) - k * it.offset.y) * h) * expD;
          it.linVel.z = (it.linVel.z + (THREE.MathUtils.clamp(-localA.z * 0.002 * inertia, -0.5, 0.5) - k * it.offset.z) * h) * expD;
          it.offset.x = THREE.MathUtils.clamp(it.offset.x + it.linVel.x * h, -stretch, stretch);
          it.offset.y = THREE.MathUtils.clamp(it.offset.y + it.linVel.y * h, -stretch, stretch);
          it.offset.z = THREE.MathUtils.clamp(it.offset.z + it.linVel.z * h, -stretch, stretch);
        }
      }

      // XPBD Bone-to-Bone Constraints (2 iterations per substep; reset lambda each substep per Macklin XPBD).
      if (this.boneConstraints.length) {
        for (const bc of this.boneConstraints) bc.lambdaState.lambda = 0;
        for (let iter = 0; iter < 2; iter++) {
          for (const bc of this.boneConstraints) {
            solveXpbdBoneConstraint(bc.a.tipPos, bc.b.tipPos, bc.restLen, bc.compliance, h, bc.lambdaState);
          }
        }
        // Re-enforce bone lengths & joint limits after XPBD projection.
        for (const pd of poseData) {
          const { it, rootPos, poseWorldQ, invPoseWorldQ } = pd;
          const localDir = this._v4.subVectors(it.tipPos, rootPos);
          if (localDir.lengthSq() < 1e-10) continue;
          localDir.applyQuaternion(invPoseWorldQ).normalize();
          const clampedLocal = applyJointAngleLimit(localDir, it.restDirLocal, it.pitchAxisLocal, it.yawAxisLocal, it.cfg);
          const clampedWorld = clampedLocal.applyQuaternion(poseWorldQ).normalize();
          it.tipPos.copy(rootPos).addScaledVector(clampedWorld, it.boneLen);
        }
      }
    }

    // 4. Write final bone-local delta quaternions & offsets back onto Three.js skeleton.
    for (const pd of poseData) {
      const { it, rootPos, invPoseWorldQ } = pd;
      const simLocalDir = this._v4.subVectors(it.tipPos, rootPos).applyQuaternion(invPoseWorldQ).normalize();
      it.lastDeltaQ.setFromUnitVectors(it.restDirLocal, simLocalDir);
      it.bone.quaternion.multiply(it.lastDeltaQ);
      if (Number(it.cfg.stretch) > 0) it.bone.position.add(it.offset);
    }

    this.impulse.multiplyScalar(Math.exp(-stepDt * 18));
    if (this.impulse.lengthSq() < 1e-4) this.impulse.set(0, 0, 0);
  }
}
