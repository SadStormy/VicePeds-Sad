// VicePhysics & ViceCloth Engine: unified Bone Cloth, Mesh Cloth (proxy reduction + vertex painting),
// and Spring Bone simulation with automatic GTA VI secondary bone slot allocation, Root->Tip Depth Curves,
// Force/Wind/Airflow, Angle Restoration & Limits, Distance/Tether/Dihedral Triangle Bending, Inertia &
// Centrifugal Acceleration, Motion Bounds & Body Backstop, Tapered Capsule/Sphere/Box/Plane Colliders,
// Self Collision, and a live 120 Hz Three.js viewport simulator matching plugin/src/jiggle.cpp.
import * as THREE from "three";
import { rest } from "./skeleton.js";

// Informational runtime active-slot budget for ViceHook (64 total; VicePeds manages 56 activity-ranked slots).
// Mapping is UNLIMITED: settled/sleeping bones consume 0 runtime slots and active nodes multiplex by priority & amplitude.
export const RUNTIME_ACTIVE_SLOT_BUDGET = 56;
export const MAX_PHYSICS_BONES = Number.POSITIVE_INFINITY;

// ViceCloth simulation types.
export const SIM_TYPES = {
  bone_cloth: { id: "bone_cloth", label: "Bone Cloth" },
  mesh_cloth: { id: "mesh_cloth", label: "Mesh Cloth" },
  spring_bone: { id: "spring_bone", label: "Spring Bone" },
};

export const CONNECTION_MODES = {
  line: { id: "line", label: "Line (Chains)" },
  sequential_loop: { id: "sequential_loop", label: "Sequential Loop (Skirt Ring)" },
  sequential_nonloop: { id: "sequential_nonloop", label: "Sequential Curtain" },
  mesh: { id: "mesh", label: "Auto Mesh Links" },
};

export const NORMAL_AXES = {
  up: { id: "up", label: "Up (+Y)", vec: [0, 1, 0] },
  right: { id: "right", label: "Right (+X)", vec: [1, 0, 0] },
  forward: { id: "forward", label: "Forward (+Z)", vec: [0, 0, 1] },
  inv_up: { id: "inv_up", label: "Inverse Up (-Y)", vec: [0, -1, 0] },
  inv_right: { id: "inv_right", label: "Inverse Right (-X)", vec: [-1, 0, 0] },
  inv_forward: { id: "inv_forward", label: "Inverse Forward (-Z)", vec: [0, 0, -1] },
};

export const FREEZE_AXES = {
  none: { id: "none", label: "None (3D)" },
  x: { id: "x", label: "Freeze X" },
  y: { id: "y", label: "Freeze Y" },
  z: { id: "z", label: "Freeze Z" },
};

export const COLLIDER_MODES = {
  none: { id: "none", label: "None" },
  point: { id: "point", label: "Point" },
  edge: { id: "edge", label: "Edge" },
};

export const SELF_COLLISION_MODES = {
  none: { id: "none", label: "None" },
  point_triangle: { id: "point_triangle", label: "Point / Triangle" },
  full_mesh: { id: "full_mesh", label: "Full Mesh" },
};

export const PAINT_ATTR = {
  IGNORE: 0,
  MOVE: 1,
  FIXED: 2,
};

// Region bitmask constants for selective collider filtering (e.g., Ribcage Plane only blocks chest nodes).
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

// VicePhysics collision volume types (Sphere, Tapered Capsule, Box, Planar half-space).
export const COLLIDER_TYPES = {
  sphere: { id: "sphere", label: "Sphere" },
  capsule: { id: "capsule", label: "Tapered Capsule" },
  box: { id: "box", label: "Box (AABB)" },
  planar: { id: "planar", label: "Planar (Half-Space)" },
};

// XPBD distance constraint compliance tiers (Macklin et al. 2016).
export const XPBD_COMPLIANCE = {
  concrete: { id: "concrete", label: "Rigid (Stiffest)", value: 4e-11 },
  wood: { id: "wood", label: "Stiff", value: 1.6e-10 },
  leather: { id: "leather", label: "Leather (Skirt / Coat)", value: 1e-9 },
  tendon: { id: "tendon", label: "Elastic", value: 2e-9 },
  rubber: { id: "rubber", label: "Soft Cloth", value: 1e-7 },
  muscle: { id: "muscle", label: "Soft Tissue", value: 2e-5 },
  fat: { id: "fat", label: "Very Soft", value: 1e-4 },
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

// Creates a single VicePhysics collider descriptor with tapered capsule & outside/inside support.
export function makeBodyCollider(overrides = {}) {
  const type = COLLIDER_TYPES[overrides.type] ? overrides.type : "sphere";
  const radius = Number.isFinite(Number(overrides.radius))
    ? +THREE.MathUtils.clamp(Number(overrides.radius), 0.005, 0.8).toFixed(4)
    : 0.10;
  const radiusEnd = Number.isFinite(Number(overrides.radiusEnd))
    ? +THREE.MathUtils.clamp(Number(overrides.radiusEnd), 0.005, 0.8).toFixed(4)
    : radius;
  const bound = overrides.bound === "inside" || overrides.limitOuter ? "inside" : "outside";
  return {
    id: overrides.id || `col_${Math.random().toString(36).slice(2, 8)}`,
    name: overrides.name || `${COLLIDER_TYPES[type].label} collider`,
    type,
    bone: overrides.bone || "SKEL_Spine3",
    offset: Array.isArray(overrides.offset) && overrides.offset.length === 3 ? overrides.offset.map((v) => +Number(v || 0).toFixed(4)) : [0, 0, 0],
    axis: Array.isArray(overrides.axis) && overrides.axis.length === 3 ? overrides.axis.map((v) => +Number(v || 0).toFixed(4)) : [0, 1, 0],
    radius,
    radiusEnd,
    alignedOnCenter: overrides.alignedOnCenter !== false,
    length: Number.isFinite(Number(overrides.length)) ? +THREE.MathUtils.clamp(Number(overrides.length), 0, 1.5).toFixed(4) : (type === "capsule" ? 0.20 : 0),
    extent: Array.isArray(overrides.extent) && overrides.extent.length === 3 ? overrides.extent.map((v) => +THREE.MathUtils.clamp(Number(v || 0.08), 0.01, 0.8).toFixed(4)) : [0.10, 0.10, 0.10],
    bound,
    limitOuter: bound === "inside",
    categoryMask: Number.isInteger(overrides.categoryMask) ? overrides.categoryMask : REGION_MASK.all,
  };
}

// Generates anatomically calibrated GTA VI body colliders (with tapered limb capsules) from TARGET.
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
  const addCapsuleBetween = (id, name, boneA, boneB, radiusStart, radiusEnd = radiusStart, lenFactor = 0.82, categoryMask = REGION_MASK.all) => {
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
      radius: radiusStart * s,
      radiusEnd: radiusEnd * s,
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
    addCapsuleBetween("neck_capsule", "Neck", "SKEL_Neck_1", "SKEL_Head", 0.064, 0.056, 0.80);
  } else if (hasBone("SKEL_Neck_1")) {
    out.push(makeBodyCollider({
      id: "neck_capsule",
      name: "Neck",
      type: "capsule",
      bone: "SKEL_Neck_1",
      offset: [0, 0.04 * s, 0],
      axis: [0, 1, 0],
      radius: 0.064 * s,
      radiusEnd: 0.056 * s,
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
      radius: 0.125 * s,
      radiusEnd: 0.138 * s,
      length: 0.18 * s,
      categoryMask: REGION_MASK.all & ~REGION_MASK.chest,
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
  addCapsuleBetween("l_thigh_capsule", "Left Thigh", "SKEL_L_Thigh", "SKEL_L_Calf", 0.098, 0.072, 0.86);
  addCapsuleBetween("r_thigh_capsule", "Right Thigh", "SKEL_R_Thigh", "SKEL_R_Calf", 0.098, 0.072, 0.86);
  addCapsuleBetween("l_arm_capsule", "Left Upper Arm", "SKEL_L_UpperArm", "SKEL_L_Forearm", 0.068, 0.054, 0.84);
  addCapsuleBetween("r_arm_capsule", "Right Upper Arm", "SKEL_R_UpperArm", "SKEL_R_Forearm", 0.068, 0.054, 0.84);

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

// ============================================================================
// ViceCloth v3: Root->Tip Depth Curves, Parameter Schema, Proxy Reduction & Auto Slot Allocator
// ============================================================================

export function makeDepthCurve(value = 0.5, start = 1.0, end = 1.0, useCurve = false) {
  const v = Number.isFinite(Number(value)) ? Number(value) : 0.5;
  const s = Number.isFinite(Number(start)) ? THREE.MathUtils.clamp(Number(start), 0, 2) : 1.0;
  const e = Number.isFinite(Number(end)) ? THREE.MathUtils.clamp(Number(end), 0, 2) : 1.0;
  return {
    value: +v.toFixed(4),
    start: +s.toFixed(3),
    end: +e.toFixed(3),
    useCurve: !!useCurve,
  };
}

export function evalDepthCurve(curve, depth = 0) {
  if (typeof curve === "number") return Number.isFinite(curve) ? curve : 0;
  if (!curve || typeof curve !== "object") return 0;
  const v = Number(curve.value) || 0;
  if (!curve.useCurve) return v;
  const t = THREE.MathUtils.clamp(Number(depth) || 0, 0, 1);
  const s = Number.isFinite(Number(curve.start)) ? Number(curve.start) : 1.0;
  const e = Number.isFinite(Number(curve.end)) ? Number(curve.end) : 1.0;
  return v * (s + (e - s) * t);
}

export function defaultViceClothParams(simType = "bone_cloth") {
  const type = SIM_TYPES[simType] ? simType : "bone_cloth";
  const isSpring = type === "spring_bone";
  const isMesh = type === "mesh_cloth";
  return {
    simType: type,
    connectionMode: isMesh ? "mesh" : "line",
    rotationalInterpolation: 0.5,
    rootRotation: 0.5,
    animationPoseRatio: 0.0,
    blendWeight: 1.0,
    normalAxis: "up",
    paintMode: "manual",
    reduction: {
      simpleDistance: 0.04,
      shapeDistance: 0.06,
      maxProxyNodes: 24,
    },
    force: {
      gravity: isSpring ? 1.5 : 5.0,
      gravityDirection: [0, -1, 0],
      gravityFalloff: 0.0,
      damping: makeDepthCurve(isSpring ? 0.18 : 0.06, 1.0, 1.0, false),
      externalForce: [0, 0, 0],
    },
    wind: {
      influence: isSpring ? 0.25 : 0.85,
      frequency: 1.0,
      turbulence: 1.0,
      blend: 0.5,
      synchronization: 0.7,
      depthWeight: 0.5,
      movingWind: isSpring ? 0.2 : 0.6,
    },
    angleRestoration: {
      enabled: true,
      stiffness: makeDepthCurve(isSpring ? 0.35 : 0.15, 1.0, 0.2, true),
      velocityAttenuation: 0.8,
      gravityFalloff: 0.0,
    },
    angleLimit: {
      enabled: true,
      limitAngle: makeDepthCurve(isSpring ? 35 : 60, 0.6, 1.0, true),
      stiffness: 1.0,
    },
    shapeRestoration: {
      distanceStiffness: makeDepthCurve(1.0, 1.0, 0.85, false),
      tetherCompression: 0.6,
      triangleBendingStiffness: isMesh ? 0.85 : 0.6,
    },
    inertia: {
      movementInertia: 0.8,
      rotationInertia: 0.7,
      depthInertia: 0.0,
      centrifugalAcceleration: isSpring ? 0.12 : 0.35,
      useMovementSpeedLimit: true,
      movementSpeedLimit: 6.0,
      useRotationSpeedLimit: true,
      rotationSpeedLimit: 720,
      useParticleSpeedLimit: true,
      particleSpeedLimit: 8.0,
      teleportDistance: 0.6,
    },
    motionBounds: {
      useMaxDistance: false,
      maxDistance: makeDepthCurve(0.25, 0.5, 1.0, true),
      useBackstop: isMesh,
      backstopRadius: 0.12,
      backstopOffset: makeDepthCurve(0.01, 1.0, 1.0, false),
      stiffness: 1.0,
    },
    springBone: {
      useSpring: isSpring,
      elasticity: 0.18,
      stiffness: 0.22,
      inert: 0.15,
      springPower: 0.025,
      limitDistance: 0.08,
      normalLimitRatio: 0.6,
      springNoise: 0.0,
      endLength: 0.08,
      freezeAxis: "none",
    },
    colliderCollision: {
      mode: isMesh ? "edge" : "point",
      radius: makeDepthCurve(0.025, 1.0, 1.0, false),
      friction: 0.05,
    },
    selfCollision: {
      mode: "none",
      surfaceThickness: makeDepthCurve(0.012, 1.0, 1.0, false),
      clothMass: 0.5,
    },
  };
}

function clampNum(v, lo, hi, fb, decimals = 4) {
  const n = Number(v);
  return Number.isFinite(n) ? +THREE.MathUtils.clamp(n, lo, hi).toFixed(decimals) : fb;
}

function sanitizeCurve(raw, fbCurve, lo, hi) {
  if (typeof raw === "number") return makeDepthCurve(THREE.MathUtils.clamp(raw, lo, hi), fbCurve.start, fbCurve.end, false);
  if (!raw || typeof raw !== "object") return { ...fbCurve };
  return makeDepthCurve(
    clampNum(raw.value, lo, hi, fbCurve.value, 4),
    clampNum(raw.start, 0, 2, fbCurve.start, 3),
    clampNum(raw.end, 0, 2, fbCurve.end, 3),
    typeof raw.useCurve === "boolean" ? raw.useCurve : fbCurve.useCurve,
  );
}

function sanitizeVec3(raw, fb) {
  if (!Array.isArray(raw) || raw.length < 3) return [...fb];
  return [
    clampNum(raw[0], -20, 20, fb[0], 3),
    clampNum(raw[1], -20, 20, fb[1], 3),
    clampNum(raw[2], -20, 20, fb[2], 3),
  ];
}

export function sanitizeViceClothParams(raw, simType = "bone_cloth") {
  const type = SIM_TYPES[raw?.simType] ? raw.simType : (SIM_TYPES[simType] ? simType : "bone_cloth");
  const d = defaultViceClothParams(type);
  if (!raw || typeof raw !== "object") return d;
  const r = raw.reduction || {};
  const f = raw.force || {};
  const w = raw.wind || {};
  const ar = raw.angleRestoration || {};
  const al = raw.angleLimit || {};
  const sr = raw.shapeRestoration || {};
  const inn = raw.inertia || {};
  const mb = raw.motionBounds || {};
  const sb = raw.springBone || {};
  const cc = raw.colliderCollision || {};
  const sc = raw.selfCollision || {};

  return {
    simType: type,
    connectionMode: CONNECTION_MODES[raw.connectionMode] ? raw.connectionMode : d.connectionMode,
    rotationalInterpolation: clampNum(raw.rotationalInterpolation, 0, 1, d.rotationalInterpolation, 3),
    rootRotation: clampNum(raw.rootRotation, 0, 1, d.rootRotation, 3),
    animationPoseRatio: clampNum(raw.animationPoseRatio, 0, 1, d.animationPoseRatio, 3),
    blendWeight: clampNum(raw.blendWeight, 0, 1, d.blendWeight, 3),
    normalAxis: NORMAL_AXES[raw.normalAxis] ? raw.normalAxis : d.normalAxis,
    paintMode: raw.paintMode === "texture" ? "texture" : "manual",
    reduction: {
      simpleDistance: clampNum(r.simpleDistance, 0.005, 0.25, d.reduction.simpleDistance, 4),
      shapeDistance: clampNum(r.shapeDistance, 0.01, 0.30, d.reduction.shapeDistance, 4),
      maxProxyNodes: Math.round(clampNum(r.maxProxyNodes, 6, 48, d.reduction.maxProxyNodes, 0)),
    },
    force: {
      gravity: clampNum(f.gravity, 0, 20, d.force.gravity, 3),
      gravityDirection: sanitizeVec3(f.gravityDirection, d.force.gravityDirection),
      gravityFalloff: clampNum(f.gravityFalloff, 0, 1, d.force.gravityFalloff, 3),
      damping: sanitizeCurve(f.damping, d.force.damping, 0.005, 1.0),
      externalForce: sanitizeVec3(f.externalForce, d.force.externalForce),
    },
    wind: {
      influence: clampNum(w.influence, 0, 2.0, d.wind.influence, 3),
      frequency: clampNum(w.frequency, 0.1, 4.0, d.wind.frequency, 3),
      turbulence: clampNum(w.turbulence, 0, 2.0, d.wind.turbulence, 3),
      blend: clampNum(w.blend, 0, 1.0, d.wind.blend, 3),
      synchronization: clampNum(w.synchronization, 0, 1.0, d.wind.synchronization, 3),
      depthWeight: clampNum(w.depthWeight, 0, 1.0, d.wind.depthWeight, 3),
      movingWind: clampNum(w.movingWind, 0, 10.0, d.wind.movingWind, 3),
    },
    angleRestoration: {
      enabled: ar.enabled !== false,
      stiffness: sanitizeCurve(ar.stiffness, d.angleRestoration.stiffness, 0.0, 1.0),
      velocityAttenuation: clampNum(ar.velocityAttenuation, 0, 1.0, d.angleRestoration.velocityAttenuation, 3),
      gravityFalloff: clampNum(ar.gravityFalloff, 0, 1.0, d.angleRestoration.gravityFalloff, 3),
    },
    angleLimit: {
      enabled: al.enabled !== false,
      limitAngle: sanitizeCurve(al.limitAngle, d.angleLimit.limitAngle, 1, 180),
      stiffness: clampNum(al.stiffness, 0, 1.0, d.angleLimit.stiffness, 3),
    },
    shapeRestoration: {
      distanceStiffness: sanitizeCurve(sr.distanceStiffness, d.shapeRestoration.distanceStiffness, 0.0, 1.0),
      tetherCompression: clampNum(sr.tetherCompression, 0, 1.0, d.shapeRestoration.tetherCompression, 3),
      triangleBendingStiffness: clampNum(sr.triangleBendingStiffness, 0, 1.0, d.shapeRestoration.triangleBendingStiffness, 3),
    },
    inertia: {
      movementInertia: clampNum(inn.movementInertia, 0, 1.0, d.inertia.movementInertia, 3),
      rotationInertia: clampNum(inn.rotationInertia, 0, 1.0, d.inertia.rotationInertia, 3),
      depthInertia: clampNum(inn.depthInertia, 0, 1.0, d.inertia.depthInertia, 3),
      centrifugalAcceleration: clampNum(inn.centrifugalAcceleration, 0, 1.0, d.inertia.centrifugalAcceleration, 3),
      useMovementSpeedLimit: inn.useMovementSpeedLimit !== false,
      movementSpeedLimit: clampNum(inn.movementSpeedLimit, 0.1, 30, d.inertia.movementSpeedLimit, 2),
      useRotationSpeedLimit: inn.useRotationSpeedLimit !== false,
      rotationSpeedLimit: clampNum(inn.rotationSpeedLimit, 30, 3600, d.inertia.rotationSpeedLimit, 1),
      useParticleSpeedLimit: inn.useParticleSpeedLimit !== false,
      particleSpeedLimit: clampNum(inn.particleSpeedLimit, 0.1, 30, d.inertia.particleSpeedLimit, 2),
      teleportDistance: clampNum(inn.teleportDistance, 0.1, 5.0, d.inertia.teleportDistance, 2),
    },
    motionBounds: {
      useMaxDistance: !!mb.useMaxDistance,
      maxDistance: sanitizeCurve(mb.maxDistance, d.motionBounds.maxDistance, 0.01, 2.0),
      useBackstop: mb.useBackstop !== undefined ? !!mb.useBackstop : d.motionBounds.useBackstop,
      backstopRadius: clampNum(mb.backstopRadius, 0.01, 2.0, d.motionBounds.backstopRadius, 4),
      backstopOffset: sanitizeCurve(mb.backstopOffset, d.motionBounds.backstopOffset, -0.5, 0.5),
      stiffness: clampNum(mb.stiffness, 0, 1.0, d.motionBounds.stiffness, 3),
    },
    springBone: {
      useSpring: sb.useSpring !== undefined ? !!sb.useSpring : d.springBone.useSpring,
      elasticity: clampNum(sb.elasticity, 0, 1.0, d.springBone.elasticity, 3),
      stiffness: clampNum(sb.stiffness, 0, 1.0, d.springBone.stiffness, 3),
      inert: clampNum(sb.inert, 0, 1.0, d.springBone.inert, 3),
      springPower: clampNum(sb.springPower, 0.001, 0.25, d.springBone.springPower, 4),
      limitDistance: clampNum(sb.limitDistance, 0, 0.5, d.springBone.limitDistance, 4),
      normalLimitRatio: clampNum(sb.normalLimitRatio, 0, 1.0, d.springBone.normalLimitRatio, 3),
      springNoise: clampNum(sb.springNoise, 0, 1.0, d.springBone.springNoise, 3),
      endLength: clampNum(sb.endLength, 0, 0.5, d.springBone.endLength, 4),
      freezeAxis: FREEZE_AXES[sb.freezeAxis] ? sb.freezeAxis : d.springBone.freezeAxis,
    },
    colliderCollision: {
      mode: COLLIDER_MODES[cc.mode] ? cc.mode : d.colliderCollision.mode,
      radius: sanitizeCurve(cc.radius, d.colliderCollision.radius, 0.002, 0.25),
      friction: clampNum(cc.friction, 0, 1.0, d.colliderCollision.friction, 3),
    },
    selfCollision: {
      mode: SELF_COLLISION_MODES[sc.mode] ? sc.mode : d.selfCollision.mode,
      surfaceThickness: sanitizeCurve(sc.surfaceThickness, d.selfCollision.surfaceThickness, 0.002, 0.15),
      clothMass: clampNum(sc.clothMass, 0, 1.0, d.selfCollision.clothMass, 3),
    },
  };
}

export function makeViceClothGroup(overrides = {}) {
  const simType = SIM_TYPES[overrides.simType] ? overrides.simType : "bone_cloth";
  return {
    id: overrides.id || `vc_${Math.random().toString(36).slice(2, 8)}`,
    name: overrides.name || SIM_TYPES[simType].label,
    enabled: overrides.enabled !== false,
    simType,
    region: overrides.region || "torso",
    rootBones: Array.isArray(overrides.rootBones) ? [...new Set(overrides.rootBones.filter(Boolean))] : [],
    excludedBones: Array.isArray(overrides.excludedBones) ? [...new Set(overrides.excludedBones.filter(Boolean))] : [],
    sourceMeshes: Array.isArray(overrides.sourceMeshes) ? [...new Set(overrides.sourceMeshes.filter(Boolean))] : [],
    params: sanitizeViceClothParams(overrides.params || overrides, simType),
  };
}

// Expands rootBones of a Bone Cloth or Spring Bone group into ordered chains with normalized Root->Tip depth [0..1].
export function expandGroupBoneChain(src, group, boneMap = null) {
  if (!src?.info?.length || !group?.rootBones?.length) return [];
  const byName = new Map(src.info.map((b, i) => [b.name, i]));
  const excluded = new Set(group.excludedBones || []);
  const mapped = boneMap ? new Set(boneMap.values()) : new Set();
  const seen = new Set();
  const chains = [];

  for (const rootName of group.rootBones) {
    const rootIdx = byName.get(rootName);
    if (rootIdx === undefined || seen.has(rootIdx) || excluded.has(rootName)) continue;

    // Collect subtree under rootIdx (excluding primary mapped skeleton bones & excludedBones).
    const nodes = [];
    const queue = [{ idx: rootIdx, parentIdx: -1, chainDepth: 0 }];
    while (queue.length) {
      const cur = queue.shift();
      if (seen.has(cur.idx)) continue;
      const info = src.info[cur.idx];
      if (!info || excluded.has(info.name)) continue;
      if (cur.chainDepth > 0 && mapped.has(cur.idx)) continue;
      seen.add(cur.idx);
      nodes.push({
        sourceIndex: cur.idx,
        sourceName: info.name,
        parentSourceIndex: cur.parentIdx,
        chainDepth: cur.chainDepth,
      });
      for (const ch of info.children || []) {
        queue.push({ idx: ch, parentIdx: cur.idx, chainDepth: cur.chainDepth + 1 });
      }
    }

    const maxDepth = nodes.reduce((m, n) => Math.max(m, n.chainDepth), 0);
    for (const n of nodes) {
      n.depth = maxDepth > 0 ? +(n.chainDepth / maxDepth).toFixed(4) : 1.0;
      n.chainRootSource = rootName;
      chains.push(n);
    }
  }
  return chains;
}

// Automatically marks top seam vertices Fixed (2) and hanging vertices Move (1) for quick Mesh Cloth setup.
export function autoPaintClothMesh(mesh, { fixedTopFraction = 0.22 } = {}) {
  const posAttr = mesh?.geometry?.attributes?.position;
  if (!posAttr || !posAttr.count) return new Uint8Array(0);
  mesh.updateMatrixWorld?.(true);
  const count = posAttr.count;
  const ys = new Float32Array(count);
  const v = new THREE.Vector3();
  let minY = Infinity;
  let maxY = -Infinity;
  for (let i = 0; i < count; i++) {
    v.fromBufferAttribute(posAttr, i);
    if (mesh.matrixWorld) v.applyMatrix4(mesh.matrixWorld);
    ys[i] = v.y;
    if (v.y < minY) minY = v.y;
    if (v.y > maxY) maxY = v.y;
  }
  const span = Math.max(1e-4, maxY - minY);
  const cutY = maxY - span * THREE.MathUtils.clamp(fixedTopFraction, 0.05, 0.75);
  const attrs = new Uint8Array(count);
  for (let i = 0; i < count; i++) {
    attrs[i] = ys[i] >= cutY ? PAINT_ATTR.FIXED : PAINT_ATTR.MOVE;
  }
  return attrs;
}

// Reduces painted Move/Fixed mesh vertices into a compact ViceCloth Proxy Mesh with distance edges,
// tether roots, directional dihedral bending quads, outward normals, and smooth render-vertex bindings.
export function buildClothProxyMesh(mesh, vertexAttributes, reduction = {}, fitted = null) {
  const geo = mesh?.geometry;
  const posAttr = geo?.attributes?.position;
  if (!posAttr || !posAttr.count) return null;
  mesh.updateMatrixWorld?.(true);

  const count = posAttr.count;
  const attrs = vertexAttributes instanceof Uint8Array && vertexAttributes.length === count
    ? vertexAttributes
    : autoPaintClothMesh(mesh);

  const nrmAttr = geo.attributes.normal;
  const worldPos = new Array(count);
  const worldNrm = new Array(count);
  const normalMat = mesh.matrixWorld ? new THREE.Matrix3().getNormalMatrix(mesh.matrixWorld) : null;
  const activeVerts = [];

  for (let i = 0; i < count; i++) {
    const a = attrs[i];
    if (a !== PAINT_ATTR.MOVE && a !== PAINT_ATTR.FIXED) continue;
    const p = new THREE.Vector3().fromBufferAttribute(posAttr, i);
    if (mesh.matrixWorld) p.applyMatrix4(mesh.matrixWorld);
    worldPos[i] = p;
    const n = nrmAttr ? new THREE.Vector3().fromBufferAttribute(nrmAttr, i) : new THREE.Vector3(0, 0, 1);
    if (normalMat) n.applyMatrix3(normalMat);
    if (n.lengthSq() > 1e-8) n.normalize();
    else n.set(0, 0, 1);
    worldNrm[i] = n;
    activeVerts.push(i);
  }
  if (!activeVerts.length) return null;

  const maxProxyNodes = Math.round(THREE.MathUtils.clamp(Number(reduction.maxProxyNodes) || 24, 6, 48));
  let cellSize = THREE.MathUtils.clamp(Number(reduction.simpleDistance) || 0.04, 0.005, 0.30);
  const shapeDist = THREE.MathUtils.clamp(Number(reduction.shapeDistance) || Math.max(cellSize * 1.6, 0.06), 0.01, 0.45);

  // Adaptive spatial voxel clustering: increases cell size cleanly if cluster count exceeds maxProxyNodes.
  let clusters = [];
  let vertToNode = new Int32Array(count).fill(-1);
  for (let attempt = 0; attempt < 8; attempt++) {
    const buckets = new Map();
    for (const vi of activeVerts) {
      const p = worldPos[vi];
      const isFixed = attrs[vi] === PAINT_ATTR.FIXED ? 1 : 0;
      const gx = Math.floor(p.x / cellSize);
      const gy = Math.floor(p.y / cellSize);
      const gz = Math.floor(p.z / cellSize);
      const key = `${isFixed}:${gx},${gy},${gz}`;
      let b = buckets.get(key);
      if (!b) {
        b = { isFixed: !!isFixed, sumPos: new THREE.Vector3(), sumNrm: new THREE.Vector3(), verts: [] };
        buckets.set(key, b);
      }
      b.sumPos.add(p);
      b.sumNrm.add(worldNrm[vi]);
      b.verts.push(vi);
    }
    clusters = [...buckets.values()];
    const moveClusters = clusters.filter((c) => !c.isFixed);
    if (moveClusters.length <= maxProxyNodes || attempt === 7) break;
    cellSize *= Math.max(1.22, Math.cbrt(moveClusters.length / maxProxyNodes));
  }

  // Keep all Fixed clusters (up to 16) + top maxProxyNodes Move clusters (merged if still over cap).
  const fixedClusters = clusters.filter((c) => c.isFixed);
  let moveClusters = clusters.filter((c) => !c.isFixed);
  if (moveClusters.length > maxProxyNodes) {
    moveClusters.sort((a, b) => b.verts.length - a.verts.length);
    const kept = moveClusters.slice(0, maxProxyNodes);
    const overflow = moveClusters.slice(maxProxyNodes);
    for (const oc of overflow) {
      const cp = oc.sumPos.clone().divideScalar(oc.verts.length);
      let best = kept[0];
      let bestD = Infinity;
      for (const kc of kept) {
        const kp = kc.sumPos.clone().divideScalar(kc.verts.length);
        const d = cp.distanceToSquared(kp);
        if (d < bestD) { bestD = d; best = kc; }
      }
      best.sumPos.add(oc.sumPos);
      best.sumNrm.add(oc.sumNrm);
      best.verts.push(...oc.verts);
    }
    moveClusters = kept;
  }

  const allClusters = [...fixedClusters, ...moveClusters];
  const nodes = allClusters.map((c, idx) => {
    const n = Math.max(1, c.verts.length);
    const p = c.sumPos.clone().divideScalar(n);
    const nrm = c.sumNrm.lengthSq() > 1e-8 ? c.sumNrm.clone().normalize() : new THREE.Vector3(0, 0, 1);
    for (const vi of c.verts) vertToNode[vi] = idx;
    return {
      index: idx,
      isFixed: c.isFixed,
      pos: [+p.x.toFixed(5), +p.y.toFixed(5), +p.z.toFixed(5)],
      normal: [+nrm.x.toFixed(4), +nrm.y.toFixed(4), +nrm.z.toFixed(4)],
      depth: c.isFixed ? 0 : 1,
      vertCount: n,
      gameBone: "",
      driverBone: "",
    };
  });

  // Build structural edges & proxy triangles from original mesh topology.
  const edgeSet = new Map();
  const triSet = new Set();
  const triangles = [];
  const addEdge = (a, b) => {
    if (a < 0 || b < 0 || a === b) return;
    if (nodes[a].isFixed && nodes[b].isFixed) return;
    const lo = Math.min(a, b);
    const hi = Math.max(a, b);
    const key = `${lo}|${hi}`;
    if (edgeSet.has(key)) return;
    const pa = nodes[lo].pos;
    const pb = nodes[hi].pos;
    const len = Math.hypot(pa[0] - pb[0], pa[1] - pb[1], pa[2] - pb[2]);
    if (len > 1e-5) edgeSet.set(key, [lo, hi, +len.toFixed(5)]);
  };

  const idxAttr = geo.index;
  const triCount = idxAttr ? Math.floor(idxAttr.count / 3) : Math.floor(count / 3);
  for (let t = 0; t < triCount; t++) {
    const i0 = idxAttr ? idxAttr.getX(t * 3) : t * 3;
    const i1 = idxAttr ? idxAttr.getX(t * 3 + 1) : t * 3 + 1;
    const i2 = idxAttr ? idxAttr.getX(t * 3 + 2) : t * 3 + 2;
    const n0 = vertToNode[i0];
    const n1 = vertToNode[i1];
    const n2 = vertToNode[i2];
    if (n0 < 0 || n1 < 0 || n2 < 0) continue;
    addEdge(n0, n1);
    addEdge(n1, n2);
    addEdge(n2, n0);
    if (n0 !== n1 && n1 !== n2 && n2 !== n0) {
      const sorted = [n0, n1, n2].sort((a, b) => a - b);
      const tkey = `${sorted[0]},${sorted[1]},${sorted[2]}`;
      if (!triSet.has(tkey)) {
        triSet.add(tkey);
        triangles.push([n0, n1, n2]);
      }
    }
  }

  // Add proximity shape links within shapeDist for cross-seam & shear cohesion.
  const shapeDistSq = shapeDist * shapeDist;
  for (let i = 0; i < nodes.length; i++) {
    const pi = nodes[i].pos;
    for (let j = i + 1; j < nodes.length; j++) {
      if (nodes[i].isFixed && nodes[j].isFixed) continue;
      const pj = nodes[j].pos;
      const d2 = (pi[0] - pj[0]) ** 2 + (pi[1] - pj[1]) ** 2 + (pi[2] - pj[2]) ** 2;
      if (d2 <= shapeDistSq && d2 > 1e-8) addEdge(i, j);
    }
  }

  // Ensure every Move node connects to at least one neighbor (nearest Fixed or Move node).
  const adj = Array.from({ length: nodes.length }, () => []);
  const rebuildAdj = () => {
    for (const a of adj) a.length = 0;
    for (const [a, b] of edgeSet.values()) {
      adj[a].push(b);
      adj[b].push(a);
    }
  };
  rebuildAdj();
  for (let i = 0; i < nodes.length; i++) {
    if (nodes[i].isFixed || adj[i].length > 0) continue;
    let bestJ = -1;
    let bestD = Infinity;
    const pi = nodes[i].pos;
    for (let j = 0; j < nodes.length; j++) {
      if (i === j) continue;
      const pj = nodes[j].pos;
      const d = (pi[0] - pj[0]) ** 2 + (pi[1] - pj[1]) ** 2 + (pi[2] - pj[2]) ** 2;
      if (d < bestD) { bestD = d; bestJ = j; }
    }
    if (bestJ >= 0) addEdge(i, bestJ);
  }
  rebuildAdj();

  // BFS from Fixed nodes to compute topological Root->Tip depth [0..1] and tether roots.
  const distHop = new Int32Array(nodes.length).fill(-1);
  const nearestRoot = new Int32Array(nodes.length).fill(-1);
  const bfs = [];
  for (let i = 0; i < nodes.length; i++) {
    if (nodes[i].isFixed) {
      distHop[i] = 0;
      nearestRoot[i] = i;
      bfs.push(i);
    }
  }
  for (let h = 0; h < bfs.length; h++) {
    const u = bfs[h];
    for (const v of adj[u]) {
      if (distHop[v] < 0) {
        distHop[v] = distHop[u] + 1;
        nearestRoot[v] = nearestRoot[u];
        bfs.push(v);
      }
    }
  }
  const maxHop = distHop.reduce((m, d) => Math.max(m, d), 1);
  const tetherRoots = [];
  for (let i = 0; i < nodes.length; i++) {
    if (nodes[i].isFixed) {
      nodes[i].depth = 0;
      continue;
    }
    let r = nearestRoot[i];
    if (r < 0 && fixedClusters.length > 0) {
      // Nearest fixed node geometrically
      let bestD = Infinity;
      const pi = nodes[i].pos;
      for (let f = 0; f < fixedClusters.length; f++) {
        const pf = nodes[f].pos;
        const d = (pi[0] - pf[0]) ** 2 + (pi[1] - pf[1]) ** 2 + (pi[2] - pf[2]) ** 2;
        if (d < bestD) { bestD = d; r = f; }
      }
    }
    nodes[i].depth = distHop[i] > 0 ? +(distHop[i] / maxHop).toFixed(4) : 1.0;
    if (r >= 0) {
      const pi = nodes[i].pos;
      const pr = nodes[r].pos;
      const restDist = Math.hypot(pi[0] - pr[0], pi[1] - pr[1], pi[2] - pr[2]);
      if (restDist > 1e-4) tetherRoots.push([i, r, +restDist.toFixed(5)]);
    }
  }

  // Build directional dihedral triangle bending pairs from triangles sharing an edge.
  const edgeToTris = new Map();
  for (let ti = 0; ti < triangles.length; ti++) {
    const [a, b, c] = triangles[ti];
    const pairs = [[a, b, c], [b, c, a], [c, a, b]];
    for (const [u, v, opp] of pairs) {
      const lo = Math.min(u, v);
      const hi = Math.max(u, v);
      const k = `${lo}|${hi}`;
      if (!edgeToTris.has(k)) edgeToTris.set(k, []);
      edgeToTris.get(k).push({ u: lo, v: hi, opp });
    }
  }
  const bendingTriangles = [];
  const vP = (idx) => new THREE.Vector3(...nodes[idx].pos);
  for (const list of edgeToTris.values()) {
    if (list.length !== 2) continue;
    const p0 = list[0].u;
    const p1 = list[0].v;
    const p2 = list[0].opp;
    const p3 = list[1].opp;
    if (p2 === p3) continue;
    if (nodes[p0].isFixed && nodes[p1].isFixed && nodes[p2].isFixed && nodes[p3].isFixed) continue;
    const a = vP(p0), b = vP(p1), c = vP(p2), d = vP(p3);
    const e = b.clone().sub(a);
    if (e.lengthSq() < 1e-10) continue;
    e.normalize();
    const n1 = new THREE.Vector3().subVectors(b, a).cross(new THREE.Vector3().subVectors(c, a));
    const n2 = new THREE.Vector3().subVectors(b, a).cross(new THREE.Vector3().subVectors(d, a));
    if (n1.lengthSq() < 1e-10 || n2.lengthSq() < 1e-10) continue;
    n1.normalize();
    n2.normalize();
    const crossN = new THREE.Vector3().crossVectors(n1, n2);
    const sinA = crossN.dot(e);
    const cosA = THREE.MathUtils.clamp(n1.dot(n2), -1, 1);
    const restAngle = Math.atan2(sinA, cosA);
    const restSign = sinA < 0 ? -1 : 1;
    bendingTriangles.push([p0, p1, p2, p3, +restAngle.toFixed(5), restSign]);
  }

  // Smooth render-vertex bindings: bind each Move render vertex to up to 4 nearest proxy nodes.
  const renderBindings = [];
  const invRad = 1.0 / Math.max(0.015, cellSize * 1.45);
  for (const vi of activeVerts) {
    if (attrs[vi] !== PAINT_ATTR.MOVE) continue;
    const p = worldPos[vi];
    const scored = [];
    for (let ni = 0; ni < nodes.length; ni++) {
      const pn = nodes[ni].pos;
      const dist = Math.hypot(p.x - pn[0], p.y - pn[1], p.z - pn[2]);
      scored.push({ ni, dist });
    }
    scored.sort((a, b) => a.dist - b.dist);
    const top = scored.slice(0, 4);
    let wSum = 0;
    const weights = top.map((t) => {
      const w = 1.0 / (Math.pow(t.dist * invRad, 2) + 0.08);
      wSum += w;
      return w;
    });
    renderBindings.push({
      vertex: vi,
      nodes: top.map((t) => t.ni),
      weights: weights.map((w) => +(w / Math.max(1e-6, wSum)).toFixed(4)),
    });
  }

  return {
    meshName: mesh.name || "mesh",
    nodes,
    distanceEdges: [...edgeSet.values()],
    tetherRoots,
    bendingTriangles,
    triangles,
    renderBindings,
    moveCount: moveClusters.length,
    fixedCount: fixedClusters.length,
  };
}

function inferPointRegion(pos, target) {
  const R = target ? rest(target) : null;
  const side = pos[0] > 0.025 ? "L" : pos[0] < -0.025 ? "R" : "C";
  if (!R) return { region: "pelvis", side, driverBone: "SKEL_Pelvis" };
  const candidates = [
    ["SKEL_Head", "head"],
    ["SKEL_Spine3", "chest"],
    ["SKEL_Spine2", "torso"],
    ["SKEL_Pelvis", "pelvis"],
    ["SKEL_L_UpperArm", "arm"],
    ["SKEL_R_UpperArm", "arm"],
    ["SKEL_L_Thigh", "leg"],
    ["SKEL_R_Thigh", "leg"],
  ];
  let best = { region: "pelvis", side, driverBone: "SKEL_Pelvis", d: Infinity };
  for (const [bName, reg] of candidates) {
    const idx = R.index.get(bName);
    if (idx === undefined) continue;
    const bp = R.pos[idx];
    const d = (pos[0] - bp.x) ** 2 + (pos[1] - bp.y) ** 2 + (pos[2] - bp.z) ** 2;
    if (d < best.d) best = { region: reg, side, driverBone: bName, d };
  }
  return { region: best.region, side: best.side, driverBone: best.driverBone };
}

// Translates a ViceCloth component parameter set + node depth into a flattened legacy-compatible bone entry
// so existing v1/v2 consumers and bone_budget remain 100% compatible alongside full v3 component data.
function makeFlattenedEntryForComponent(node, gameBone, group, chainParent = "") {
  const p = group.params;
  const depth = node.depth ?? 0.5;
  const damp = THREE.MathUtils.clamp(evalDepthCurve(p.force.damping, depth), 0.02, 0.95);
  const angleStiff = p.angleRestoration.enabled ? evalDepthCurve(p.angleRestoration.stiffness, depth) : 0.05;
  const limitDeg = p.angleLimit.enabled ? THREE.MathUtils.clamp(evalDepthCurve(p.angleLimit.limitAngle, depth), 2, 85) : 75;
  const radius = THREE.MathUtils.clamp(evalDepthCurve(p.colliderCollision.radius, depth), 0.004, 0.25);
  const stiffness = group.simType === "spring_bone"
    ? THREE.MathUtils.clamp(4 + p.springBone.elasticity * 35 + p.springBone.stiffness * 25, 4, 60)
    : THREE.MathUtils.clamp(3 + angleStiff * 38, 2, 60);
  return {
    sourceIndex: node.sourceIndex ?? -1,
    sourceName: node.sourceName || gameBone,
    gameBone,
    region: node.region || group.region || "torso",
    preset: group.simType === "spring_bone" ? "accessory" : "cloth",
    jointType: group.simType === "spring_bone" && p.springBone.freezeAxis !== "none" ? `planar_${p.springBone.freezeAxis}` : "ball",
    stiffness: +stiffness.toFixed(2),
    damping: +THREE.MathUtils.clamp(damp * 2.4, 0.08, 0.92).toFixed(3),
    gravity: +THREE.MathUtils.clamp(p.force.gravity * 0.16, 0, 2.5).toFixed(3),
    inertia: +THREE.MathUtils.clamp(0.4 + p.inertia.movementInertia * 1.1, 0.1, 2.5).toFixed(3),
    wind: +THREE.MathUtils.clamp(p.wind.influence, 0, 2.0).toFixed(3),
    maxAngle: +limitDeg.toFixed(1),
    pitchMin: +(-limitDeg).toFixed(1),
    pitchMax: +limitDeg.toFixed(1),
    yawMin: +(-limitDeg * 0.75).toFixed(1),
    yawMax: +(limitDeg * 0.75).toFixed(1),
    yawScale: 0.75,
    rollScale: 0.9,
    stretch: group.simType === "spring_bone" ? +THREE.MathUtils.clamp(p.springBone.limitDistance * 0.25, 0, 0.12).toFixed(4) : 0,
    radius: +radius.toFixed(4),
    boneLength: group.simType === "spring_bone" ? +p.springBone.endLength.toFixed(4) : 0,
    worldDampingLoc: +THREE.MathUtils.clamp(1.0 - p.inertia.movementInertia * 0.65, 0.05, 0.98).toFixed(3),
    worldDampingRot: +THREE.MathUtils.clamp(1.0 - p.inertia.rotationInertia * 0.65, 0.05, 0.98).toFixed(3),
    collideMask: REGION_MASK.all,
    chainParent,
    chainDepth: node.chainDepth ?? 0,
    depth: +depth.toFixed(4),
    componentId: group.id,
    simType: group.simType,
    isProxyNode: !!node.isProxyNode,
  };
}

// Completely hidden backend slot allocator: assigns unique unused GTA VI secondary skeleton bones to every
// Bone Cloth node, Spring Bone node, and Mesh Cloth proxy node so the user NEVER has to pick Target GTA VI bones.
export function allocateGamePhysicsSlots(components, src, target, boneMap = null, paintMaps = null, fitted = null) {
  const slots = target ? availablePhysicsSlots(target, { includeOverflow: true }) : [];
  const usedGame = new Set();
  const usedSource = new Set();
  const entries = [];
  const boundComponents = [];
  const meshClothProxies = [];

  const pickGameBone = (region, side) => {
    const curated = slots.filter((s) => !s.overflow && !usedGame.has(s.game));
    const pickFrom = (pool) => {
      const byReg = pool.filter((s) => s.region === region);
      return byReg.find((s) => s.side === side) || byReg.find((s) => s.side === "C") || byReg[0]
        || pool.find((s) => s.side === side) || pool.find((s) => s.side === "C") || pool[0] || null;
    };
    let hit = pickFrom(curated);
    if (!hit) hit = pickFrom(slots.filter((s) => !usedGame.has(s.game)));
    if (hit) usedGame.add(hit.game);
    return hit ? hit.game : null;
  };

  // Find source meshes by name on fitted or src.root
  const meshByName = new Map();
  const rootSearch = fitted?.root || src?.root;
  rootSearch?.traverse?.((o) => {
    if ((o.isMesh || o.isSkinnedMesh) && o.geometry?.attributes?.position) {
      const key = o.name || `mesh_${meshByName.size}`;
      if (!meshByName.has(key)) meshByName.set(key, o);
    }
  });

  for (const rawComp of components || []) {
    if (!rawComp || rawComp.enabled === false) continue;
    const comp = makeViceClothGroup(rawComp);

    if (comp.simType === "mesh_cloth") {
      const compProxyList = [];
      const compBones = [];
      for (const mName of comp.sourceMeshes) {
        const mesh = meshByName.get(mName);
        if (!mesh) continue;
        const paintAttrs = paintMaps instanceof Map ? paintMaps.get(mName) : paintMaps?.[mName];
        const proxy = buildClothProxyMesh(mesh, paintAttrs, comp.params.reduction, fitted);
        if (!proxy) continue;

        for (const node of proxy.nodes) {
          const info = inferPointRegion(node.pos, target);
          node.driverBone = info.driverBone;
          node.region = info.region;
          node.side = info.side;
          if (!node.isFixed) {
            const gBone = pickGameBone(info.region, info.side);
            if (gBone) {
              node.gameBone = gBone;
              const entry = makeFlattenedEntryForComponent(
                { sourceIndex: -1, sourceName: `${mName}_p${node.index}`, depth: node.depth, region: info.region, chainDepth: Math.round(node.depth * 4), isProxyNode: true },
                gBone,
                comp,
                "",
              );
              entries.push(entry);
              compBones.push({
                bone: gBone,
                source: `${mName}_p${node.index}`,
                depth: node.depth,
                isFixed: false,
                proxyIndex: node.index,
                driverBone: info.driverBone,
                restPos: node.pos,
                restNormal: node.normal,
              });
            }
          }
        }
        compProxyList.push(proxy);
        meshClothProxies.push({ componentId: comp.id, component: comp, mesh, proxy });
      }
      boundComponents.push({
        ...comp,
        allocatedBones: compBones,
        proxies: compProxyList,
      });
      continue;
    }

    // Bone Cloth or Spring Bone: expand source root chains and allocate invisible GTA VI slots.
    const chainNodes = expandGroupBoneChain(src, comp, boneMap);
    const srcToGame = new Map();
    const compBones = [];

    for (const cn of chainNodes) {
      if (usedSource.has(cn.sourceIndex)) continue;
      const guessed = classifyPhysicsBone(cn.sourceName);
      const region = guessed?.region || (boneMap ? ancestorRegion(src, cn.sourceIndex, boneMap) : null) || comp.region || "torso";
      const side = guessed?.side || guessSide(cn.sourceName);
      const gBone = pickGameBone(region, side);
      if (!gBone) continue;
      usedSource.add(cn.sourceIndex);
      srcToGame.set(cn.sourceIndex, gBone);
      const chainParent = cn.parentSourceIndex >= 0 ? (srcToGame.get(cn.parentSourceIndex) || "") : "";
      const entry = makeFlattenedEntryForComponent({ ...cn, region }, gBone, comp, chainParent);
      entries.push(entry);
      compBones.push({
        bone: gBone,
        source: cn.sourceName,
        sourceIndex: cn.sourceIndex,
        chainParent,
        chainDepth: cn.chainDepth,
        depth: cn.depth,
        region,
      });
    }

    // Build lateral distance edges for sequential_loop / sequential_nonloop / mesh connection modes.
    const lateralEdges = [];
    if (comp.params.connectionMode !== "line" && compBones.length >= 2) {
      const byDepth = new Map();
      for (const b of compBones) {
        if (!byDepth.has(b.chainDepth)) byDepth.set(b.chainDepth, []);
        byDepth.get(b.chainDepth).push(b);
      }
      for (const level of byDepth.values()) {
        if (level.length < 2) continue;
        const closeLoop = comp.params.connectionMode === "sequential_loop" && level.length >= 3;
        for (let i = 0; i < level.length; i++) {
          const j = (i + 1) % level.length;
          if (!closeLoop && j === 0) break;
          let dist = 0.14;
          const ba = src?.bones?.[level[i].sourceIndex];
          const bb = src?.bones?.[level[j].sourceIndex];
          if (ba && bb) {
            ba.updateWorldMatrix?.(true, false);
            bb.updateWorldMatrix?.(true, false);
            dist = Math.max(0.02, ba.getWorldPosition(new THREE.Vector3()).distanceTo(bb.getWorldPosition(new THREE.Vector3())));
          }
          if (comp.params.connectionMode !== "mesh" || dist <= 0.45) {
            lateralEdges.push([level[i].bone, level[j].bone, +dist.toFixed(4)]);
          }
        }
      }
    }

    boundComponents.push({
      ...comp,
      allocatedBones: compBones,
      lateralEdges,
    });
  }

  return {
    entries,
    components: boundComponents,
    meshClothProxies,
    totalAllocated: entries.length,
    slotBudget: RUNTIME_ACTIVE_SLOT_BUDGET,
  };
}

// Auto-detects secondary bone chains and builds clean ViceCloth v3 groups (Bone Cloth / Spring Bone)
// listing ONLY source root bone names (zero GTA VI target bones, zero hardcoded physics presets).
export function autoDetectViceClothGroups(src, boneMap, target) {
  if (!src?.info?.length) return [];
  const mappedIndices = new Set(boneMap?.values?.() || []);
  const candidateRoots = new Map(); // sourceIndex -> { region, simType }

  const isRootCandidate = (idx) => {
    let p = src.parent[idx];
    while (p >= 0) {
      if (candidateRoots.has(p)) return false;
      p = src.parent[p];
    }
    return true;
  };

  // 1. VRM SpringBones first
  const byDepth = src.info.map((_, i) => i).sort((a, b) => src.info[a].depth - src.info[b].depth);
  const vrmIndices = new Set();
  for (const sb of src.springBones || []) {
    const idx = Number.isInteger(sb.boneIndex) ? sb.boneIndex : src.bones.indexOf(sb.bone);
    if (idx >= 0 && src.info[idx] && !mappedIndices.has(idx)) vrmIndices.add(idx);
  }

  for (const i of byDepth) {
    if (mappedIndices.has(i)) continue;
    const info = src.info[i];
    if (!info) continue;
    const isVrm = vrmIndices.has(i);
    const hit = classifyPhysicsBone(info.name);
    if (!isVrm && !hit) continue;
    if (!isVrm && info.weight <= 1e-6 && info.children.length === 0) continue;
    if (!isRootCandidate(i)) continue;

    const region = hit
      ? (hit.region === "torso" ? (ancestorRegion(src, i, boneMap) || "torso") : hit.region)
      : (ancestorRegion(src, i, boneMap) || "head");
    const isSoftOrAccessory = hit && (hit.preset === "soft_tissue" || hit.preset === "accessory");
    const simType = isSoftOrAccessory ? "spring_bone" : "bone_cloth";
    candidateRoots.set(i, { region, simType, name: info.name });
  }

  // Group roots into clean anatomical ViceCloth groups
  const buckets = {
    hair: { name: "Hair Cloth", simType: "bone_cloth", region: "head", roots: [] },
    outfit: { name: "Outfit Cloth", simType: "bone_cloth", region: "pelvis", roots: [] },
    soft: { name: "Soft Dynamics", simType: "spring_bone", region: "chest", roots: [] },
    acc: { name: "Accessories & Ears", simType: "spring_bone", region: "torso", roots: [] },
  };

  for (const [, item] of candidateRoots) {
    if (item.simType === "bone_cloth" && item.region === "head") buckets.hair.roots.push(item.name);
    else if (item.simType === "bone_cloth") buckets.outfit.roots.push(item.name);
    else if (item.region === "chest") buckets.soft.roots.push(item.name);
    else buckets.acc.roots.push(item.name);
  }

  const groups = [];
  for (const [key, b] of Object.entries(buckets)) {
    if (!b.roots.length) continue;
    const grp = makeViceClothGroup({
      id: `vc_${key}`,
      name: b.name,
      simType: b.simType,
      region: b.region,
      rootBones: b.roots,
    });
    if (key === "outfit" && b.roots.length >= 3) {
      grp.params.connectionMode = "sequential_loop";
    }
    groups.push(grp);
  }
  return groups;
}

// Applies preset-free Simple Mode direct sliders onto all ViceCloth components smoothly without compounding drift.
export function applySimpleClothControls(components, controls = {}) {
  const grav = clampNum(controls.gravity, 0, 15, 5.0, 2);
  const damp = clampNum(controls.damping, 0.01, 0.8, 0.06, 3);
  const stiff = clampNum(controls.stiffness, 0.0, 1.0, 0.18, 3);
  const inertia = clampNum(controls.inertia, 0.0, 1.0, 0.78, 3);
  const limitAngle = clampNum(controls.limitAngle, 5, 160, 55, 1);
  const wind = clampNum(controls.wind, 0.0, 2.0, 0.8, 2);
  const useBackstop = !!controls.useBackstop;
  const useCohesion = controls.useCohesion !== false;
  const useSelfCollision = !!controls.useSelfCollision;

  return (components || []).map((c) => {
    const p = sanitizeViceClothParams(c.params, c.simType);
    const isSpring = c.simType === "spring_bone";
    p.force.gravity = isSpring ? +(grav * 0.35).toFixed(2) : grav;
    p.force.damping.value = isSpring ? +THREE.MathUtils.clamp(damp * 2.2, 0.02, 0.9).toFixed(3) : damp;
    p.angleRestoration.stiffness.value = stiff;
    p.angleLimit.limitAngle.value = isSpring ? Math.min(limitAngle, 55) : limitAngle;
    p.inertia.movementInertia = inertia;
    p.inertia.rotationInertia = +THREE.MathUtils.clamp(inertia * 0.9, 0, 1).toFixed(3);
    p.wind.influence = isSpring ? +(wind * 0.35).toFixed(2) : wind;
    p.motionBounds.useBackstop = useBackstop;
    p.shapeRestoration.distanceStiffness.value = useCohesion ? 1.0 : 0.25;
    p.shapeRestoration.tetherCompression = useCohesion ? 0.6 : 0.1;
    p.selfCollision.mode = useSelfCollision ? "point_triangle" : "none";
    if (isSpring) {
      p.springBone.elasticity = +THREE.MathUtils.clamp(stiff * 0.75 + 0.05, 0.02, 0.9).toFixed(3);
      p.springBone.stiffness = +THREE.MathUtils.clamp(stiff * 0.85 + 0.05, 0.02, 0.95).toFixed(3);
      p.springBone.inert = +THREE.MathUtils.clamp(1.0 - inertia, 0.02, 0.95).toFixed(3);
    }
    return { ...c, params: p };
  });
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

  const groups = new Map();
  for (const e of entries) {
    if (!e.gameBone) continue;
    const isCloth = e.preset === "cloth" || e.simType === "bone_cloth" || e.region === "pelvis" || e.region === "leg";
    const isHair = e.preset === "hair_soft" || e.preset === "ponytail" || e.region === "head";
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

// Sanitizes physics entries, VicePhysics tapered colliders, XPBD links, and v3 ViceCloth components
// for GLB / .character export & C++ runtime consumption.
// Keeps v1 (plain array) and v2 (object) backwards compatibility; emits v3 when components are provided.
export function serializePhysics(entries, extras = null) {
  const bones = (entries || [])
    .filter((e) => e && (e.gameBone || e.bone))
    .map((e) => {
      const maxAngle = Number(e.maxAngle) || 35;
      const yawScale = Number.isFinite(Number(e.yawScale)) ? Number(e.yawScale) : 0.65;
      const defaultYaw = Math.round(maxAngle * yawScale);
      return {
        bone: e.gameBone || e.bone,
        source: e.sourceName || e.source || "",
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
        ...(e.componentId ? { componentId: e.componentId } : {}),
        ...(e.simType ? { simType: e.simType } : {}),
        ...(e.isProxyNode ? { isProxyNode: true } : {}),
      };
    });

  const rawCols = Array.isArray(extras?.colliders) ? extras.colliders : [];
  const rawLinks = Array.isArray(extras?.boneConstraints) ? extras.boneConstraints : [];
  const rawComps = Array.isArray(extras?.components) ? extras.components : [];
  const hasMode = extras?.mode === "simple" || extras?.mode === "advanced";
  const hasSimple = !!(extras?.simple && typeof extras.simple === "object");
  const isV3 = rawComps.length > 0 || extras?.version === 3;

  if (!rawCols.length && !rawLinks.length && !hasMode && !hasSimple && !isV3 && extras?.version !== 2) return bones;

  const colliders = rawCols
    .filter((c) => c && c.bone && COLLIDER_TYPES[c.type])
    .map((c) => {
      const r = +THREE.MathUtils.clamp(Number(c.radius) || 0.08, 0.005, 0.8).toFixed(4);
      const rEnd = Number.isFinite(Number(c.radiusEnd)) ? +THREE.MathUtils.clamp(Number(c.radiusEnd), 0.005, 0.8).toFixed(4) : r;
      const bound = c.bound === "inside" || c.limitOuter ? "inside" : "outside";
      return {
        name: c.name || c.id || c.type,
        type: c.type,
        bone: c.bone,
        offset: (Array.isArray(c.offset) ? c.offset : [0, 0, 0]).slice(0, 3).map((v) => +Number(v || 0).toFixed(4)),
        axis: (Array.isArray(c.axis) ? c.axis : [0, 1, 0]).slice(0, 3).map((v) => +Number(v || 0).toFixed(4)),
        radius: r,
        radiusEnd: rEnd,
        alignedOnCenter: c.alignedOnCenter !== false,
        length: +THREE.MathUtils.clamp(Number(c.length) || 0, 0, 1.5).toFixed(4),
        extent: (Array.isArray(c.extent) ? c.extent : [0.1, 0.1, 0.1]).slice(0, 3).map((v) => +THREE.MathUtils.clamp(Number(v) || 0.1, 0.01, 0.8).toFixed(4)),
        bound,
        limitOuter: bound === "inside",
        categoryMask: Number.isInteger(c.categoryMask) ? c.categoryMask : REGION_MASK.all,
      };
    });

  const boneSet = new Set(bones.map((b) => b.bone));
  const boneConstraints = rawLinks
    .filter((l) => l && l.boneA && l.boneB && l.boneA !== l.boneB && (!boneSet.size || (boneSet.has(l.boneA) && boneSet.has(l.boneB))))
    .map((l) => ({
      boneA: l.boneA,
      boneB: l.boneB,
      restLength: +Math.max(0.01, Number(l.restLength) || 0.12).toFixed(4),
      compliance: XPBD_COMPLIANCE[l.compliance] ? l.compliance : "leather",
    }));

  if (!isV3) {
    return {
      version: 2,
      ...(hasMode ? { mode: extras.mode } : {}),
      ...(hasSimple ? { simple: sanitizeSimplePhysicsConfig(extras.simple) } : {}),
      bones,
      colliders,
      boneConstraints,
    };
  }

  const components = rawComps.map((raw) => {
    const c = makeViceClothGroup(raw);
    const out = {
      id: c.id,
      name: c.name,
      enabled: c.enabled,
      simType: c.simType,
      region: c.region,
      rootBones: c.rootBones,
      excludedBones: c.excludedBones,
      sourceMeshes: c.sourceMeshes,
      params: c.params,
      bones: Array.isArray(raw.allocatedBones)
        ? raw.allocatedBones.map((b) => ({
            bone: b.bone,
            source: b.source || "",
            chainParent: b.chainParent || "",
            chainDepth: Number(b.chainDepth) || 0,
            depth: Number.isFinite(Number(b.depth)) ? +Number(b.depth).toFixed(4) : 0.5,
            ...(b.driverBone ? { driverBone: b.driverBone } : {}),
          }))
        : [],
    };
    if (Array.isArray(raw.lateralEdges) && raw.lateralEdges.length) {
      out.lateralEdges = raw.lateralEdges;
    }
    if (Array.isArray(raw.proxies) && raw.proxies.length) {
      const p0 = raw.proxies[0];
      out.proxyNodes = p0.nodes.map((n) => ({
        index: n.index,
        bone: n.gameBone || "",
        driverBone: n.driverBone || "SKEL_Pelvis",
        isFixed: !!n.isFixed,
        depth: +Number(n.depth || 0).toFixed(4),
        pos: n.pos,
        normal: n.normal,
      }));
      out.distanceEdges = p0.distanceEdges;
      out.tetherRoots = p0.tetherRoots;
      out.bendingTriangles = p0.bendingTriangles;
    }
    return out;
  });

  return {
    version: 3,
    ...(hasMode ? { mode: extras.mode } : {}),
    components,
    bones,
    colliders,
    boneConstraints,
  };
}

// ============================================================================
// Legacy Simple Mode Helpers (retained for backwards-compatible JSON imports)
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
    regions: { head: true, chest: true, cloth: true, accessory: true },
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

export function exportPhysicsProfileJson({ mode = "advanced", simple = null, components = null, entries = [], colliders = [], boneConstraints = [] }) {
  const hasComps = Array.isArray(components) && components.length > 0;
  const payload = serializePhysics(entries, {
    version: hasComps ? 3 : 2,
    mode: mode === "simple" ? "simple" : "advanced",
    ...(hasComps ? { components } : {}),
    ...(!hasComps && simple ? { simple: sanitizeSimplePhysicsConfig(simple) } : {}),
    colliders,
    boneConstraints,
  });
  return JSON.stringify(payload, null, 2);
}

export function importPhysicsProfileJson(jsonText, src, target) {
  const parsed = JSON.parse(String(jsonText || ""));
  const hasComponents = Array.isArray(parsed?.components);
  const rawBones = Array.isArray(parsed) ? parsed : Array.isArray(parsed?.bones) ? parsed.bones : (hasComponents ? [] : null);
  if (!rawBones && !hasComponents) throw new Error("Physics JSON must be a bone array, v2 object, or v3 ViceCloth profile.");

  const byName = new Map((src?.info || []).map((b, i) => [b.name, i]));
  const validSlots = new Set(target ? availablePhysicsSlots(target, { includeOverflow: true }).map((s) => s.game) : []);
  const usedGame = new Set();
  const entries = [];

  for (const b of rawBones || []) {
    if (!b || typeof b !== "object") continue;
    const gameBone = b.gameBone || b.bone;
    if (!gameBone || (validSlots.size && !validSlots.has(gameBone)) || usedGame.has(gameBone)) continue;
    const srcName = b.sourceName || b.source || "";
    const idx = byName.has(srcName) ? byName.get(srcName) : (Number.isInteger(b.sourceIndex) ? b.sourceIndex : -1);
    if (src && !b.isProxyNode && (idx < 0 || idx >= src.bones.length)) continue;
    usedGame.add(gameBone);
    const base = makePhysicsEntry(
      idx,
      src && idx >= 0 ? src.info[idx].name : (srcName || gameBone),
      gameBone,
      b.region || "torso",
      PHYSICS_PRESETS[b.preset] ? b.preset : "accessory",
    );
    entries.push({
      ...base,
      ...b,
      sourceIndex: idx,
      sourceName: src && idx >= 0 ? src.info[idx].name : (srcName || gameBone),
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

  let components = [];
  if (hasComponents) {
    components = parsed.components
      .filter((c) => c && typeof c === "object")
      .map((c) => makeViceClothGroup(c));
  } else if (linked.length) {
    // Auto-upgrade legacy v1/v2 bone entries into clean v3 ViceCloth groups (root bones only).
    const roots = linked.filter((e) => !e.chainParent && e.sourceName);
    const clothRoots = roots.filter((e) => e.preset !== "soft_tissue" && e.preset !== "accessory").map((e) => e.sourceName);
    const springRoots = roots.filter((e) => e.preset === "soft_tissue" || e.preset === "accessory").map((e) => e.sourceName);
    if (clothRoots.length) components.push(makeViceClothGroup({ id: "vc_imp_cloth", name: "Imported Cloth", simType: "bone_cloth", rootBones: clothRoots }));
    if (springRoots.length) components.push(makeViceClothGroup({ id: "vc_imp_spring", name: "Imported Spring Bones", simType: "spring_bone", rootBones: springRoots }));
  }

  return {
    version: hasComponents ? 3 : 2,
    mode: parsed?.mode === "simple" ? "simple" : "advanced",
    simple: parsed?.simple ? sanitizeSimplePhysicsConfig(parsed.simple) : defaultSimplePhysicsConfig(),
    components,
    entries: linked,
    colliders,
    boneConstraints,
  };
}

// ============================================================================
// VicePhysics & ViceCloth Geometry & Constraint Solvers (exported for unit tests)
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

// Tapered Capsule limit: linearly interpolates radius from rStart (at segA) to rEnd (at segB).
// limitInside=false pushes particle OUTSIDE capsule; limitInside=true keeps particle INSIDE capsule.
export function projectTaperedCapsuleLimit(pos, boneRadius, segA, segB, rStart, rEnd = rStart, limitInside = false) {
  const abx = segB.x - segA.x;
  const aby = segB.y - segA.y;
  const abz = segB.z - segA.z;
  const abLenSq = abx * abx + aby * aby + abz * abz;
  let t = 0;
  if (abLenSq > 1e-8) {
    t = ((pos.x - segA.x) * abx + (pos.y - segA.y) * aby + (pos.z - segA.z) * abz) / abLenSq;
    t = Math.max(0, Math.min(1, t));
  }
  const colRadius = rStart + (rEnd - rStart) * t;
  const cx = segA.x + abx * t;
  const cy = segA.y + aby * t;
  const cz = segA.z + abz * t;
  const dx = pos.x - cx;
  const dy = pos.y - cy;
  const dz = pos.z - cz;
  const distSq = dx * dx + dy * dy + dz * dz;
  if (!limitInside) {
    const minDist = colRadius + boneRadius;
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
  } else {
    const maxDist = Math.max(0.005, colRadius - boneRadius);
    if (distSq > maxDist * maxDist) {
      const dist = Math.sqrt(distSq);
      const s = maxDist / dist;
      pos.set(cx + dx * s, cy + dy * s, cz + dz * s);
      return true;
    }
    return false;
  }
}

// Capsule limit: uniform-radius wrapper over projectTaperedCapsuleLimit.
export function projectCapsuleLimit(pos, boneRadius, segA, segB, colRadius) {
  return projectTaperedCapsuleLimit(pos, boneRadius, segA, segB, colRadius, colRadius, false);
}

// Edge-vs-Collider constraint: prevents cloth edges [posA, posB] from slicing through spheres/tapered capsules/planes.
export function projectEdgeColliderLimit(posA, posB, radius, collider, invMassA = 1.0, invMassB = 1.0) {
  const wSum = invMassA + invMassB;
  if (wSum <= 1e-8 || !collider) return false;
  const abx = posB.x - posA.x;
  const aby = posB.y - posA.y;
  const abz = posB.z - posA.z;
  const abLenSq = abx * abx + aby * aby + abz * abz;
  if (abLenSq < 1e-10) return false;

  // Find closest edge parameter s in [0, 1] to collider center / segment.
  let s = 0.5;
  if (collider.type === "sphere" && collider.center) {
    s = ((collider.center.x - posA.x) * abx + (collider.center.y - posA.y) * aby + (collider.center.z - posA.z) * abz) / abLenSq;
    s = Math.max(0, Math.min(1, s));
  } else if (collider.type === "capsule" && collider.segA && collider.segB) {
    // Closest point between two segments [posA, posB] and [segA, segB]
    const cdx = collider.segB.x - collider.segA.x;
    const cdy = collider.segB.y - collider.segA.y;
    const cdz = collider.segB.z - collider.segA.z;
    const rdx = posA.x - collider.segA.x;
    const rdy = posA.y - collider.segA.y;
    const rdz = posA.z - collider.segA.z;
    const a = abLenSq;
    const e = cdx * cdx + cdy * cdy + cdz * cdz;
    const f = cdx * rdx + cdy * rdy + cdz * rdz;
    if (e <= 1e-8) {
      s = Math.max(0, Math.min(1, -(abx * rdx + aby * rdy + abz * rdz) / a));
    } else {
      const c = abx * rdx + aby * rdy + abz * rdz;
      const b = abx * cdx + aby * cdy + abz * cdz;
      const denom = a * e - b * b;
      s = denom > 1e-8 ? Math.max(0, Math.min(1, (b * f - c * e) / denom)) : 0.5;
    }
  } else if (collider.type === "planar" && collider.center && collider.axis) {
    const dA = (posA.x - collider.center.x) * collider.axis.x + (posA.y - collider.center.y) * collider.axis.y + (posA.z - collider.center.z) * collider.axis.z;
    const dB = (posB.x - collider.center.x) * collider.axis.x + (posB.y - collider.center.y) * collider.axis.y + (posB.z - collider.center.z) * collider.axis.z;
    s = dA < dB ? 0.25 : 0.75;
  }

  const mid = new THREE.Vector3(posA.x + abx * s, posA.y + aby * s, posA.z + abz * s);
  const orig = mid.clone();
  let hit = false;
  if (collider.type === "sphere") {
    hit = projectSphereLimit(mid, radius, collider.center, collider.radius, !!collider.limitInside);
  } else if (collider.type === "capsule") {
    hit = projectTaperedCapsuleLimit(mid, radius, collider.segA, collider.segB, collider.radius, collider.radiusEnd ?? collider.radius, !!collider.limitInside);
  } else if (collider.type === "planar") {
    hit = projectPlanarLimit(mid, radius, collider.center, collider.axis);
  } else if (collider.type === "box" && collider.center && collider.deltaQ && collider.extent) {
    hit = projectBoxLimit(mid, radius, collider.center, collider.deltaQ, collider.extent);
  }
  if (!hit) return false;

  const corr = mid.sub(orig);
  const wA = (1 - s) * invMassA;
  const wB = s * invMassB;
  const denom = (1 - s) * (1 - s) * invMassA + s * s * invMassB;
  if (denom <= 1e-8) return false;
  posA.addScaledVector(corr, wA / denom);
  posB.addScaledVector(corr, wB / denom);
  return true;
}

// Oriented Box limit: closest point on local AABB + minimum-penetration-axis interior push-out.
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
    // Push out along minimum-penetration face when inside the box volume.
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
// for smooth VicePhysics Elliptical / Per-Axis angular limits without corner pinching.
export function clampEllipticalAngle(pitchDeg, yawDeg, pitchMin, pitchMax, yawMin, yawMax) {
  const a = Math.max(0.5, pitchDeg >= 0 ? Math.abs(pitchMax) : Math.abs(pitchMin));
  const b = Math.max(0.5, yawDeg >= 0 ? Math.abs(yawMax) : Math.abs(yawMin));
  const sp = pitchDeg < 0 && pitchMin >= 0 ? 0 : (pitchDeg > 0 && pitchMax <= 0 ? 0 : pitchDeg);
  const sy = yawDeg < 0 && yawMin >= 0 ? 0 : (yawDeg > 0 && yawMax <= 0 ? 0 : yawDeg);
  const normSq = (sp * sp) / (a * a) + (sy * sy) / (b * b);
  if (normSq <= 1.0) return { pitch: sp, yaw: sy, clamped: sp !== pitchDeg || sy !== yawDeg };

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

// Applies VicePhysics joint angle constraint (Ball/Cone, Elliptical, Hinge, Planar X/Y/Z) to unit direction DIR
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

  const dot = Math.max(-1, Math.min(1, out.dot(restDir)));
  const angDeg = Math.acos(dot) * rad2deg;
  if (angDeg <= maxAngle) return out;
  const tangent = out.clone().addScaledVector(restDir, -dot);
  if (tangent.lengthSq() < 1e-10) return restDir.clone();
  tangent.normalize();
  const rad = maxAngle * deg2rad;
  return restDir.clone().multiplyScalar(Math.cos(rad)).addScaledVector(tangent, Math.sin(rad)).normalize();
}

// Single XPBD bone-to-bone distance constraint projection (Macklin et al. 2016).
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

// ViceCloth Tether constraint: bounds particle distance to fixed root within [restDist*(1-compressionLimit), restDist*stretchLimit].
export function solveTetherConstraint(pos, rootPos, restDist, compressionLimit = 0.6, stretchLimit = 1.0) {
  const dx = pos.x - rootPos.x;
  const dy = pos.y - rootPos.y;
  const dz = pos.z - rootPos.z;
  const dist = Math.hypot(dx, dy, dz);
  if (dist < 1e-7 || restDist <= 1e-6) return false;
  const minDist = restDist * THREE.MathUtils.clamp(1.0 - compressionLimit, 0.05, 1.0);
  const maxDist = restDist * Math.max(1.0, stretchLimit);
  let target = dist;
  if (dist > maxDist) target = maxDist;
  else if (dist < minDist) target = minDist;
  else return false;
  const scale = target / dist;
  pos.set(rootPos.x + dx * scale, rootPos.y + dy * scale, rootPos.z + dz * scale);
  return true;
}

// ViceCloth Distance Restoration constraint (mass-weighted PBD structural/shear link).
export function solveDistanceConstraint(posA, posB, restLen, stiffness = 1.0, invMassA = 1.0, invMassB = 1.0) {
  const wSum = invMassA + invMassB;
  if (wSum <= 1e-8 || stiffness <= 1e-5) return false;
  const dx = posB.x - posA.x;
  const dy = posB.y - posA.y;
  const dz = posB.z - posA.z;
  const dist = Math.hypot(dx, dy, dz);
  if (dist < 1e-7) return false;
  const diff = (dist - restLen) / dist;
  if (Math.abs(diff) < 1e-6) return false;
  const k = THREE.MathUtils.clamp(stiffness, 0, 1);
  const cA = (invMassA / wSum) * k * diff;
  const cB = (invMassB / wSum) * k * diff;
  posA.x += dx * cA;
  posA.y += dy * cA;
  posA.z += dz * cA;
  posB.x -= dx * cB;
  posB.y -= dy * cB;
  posB.z -= dz * cB;
  return true;
}

// ViceCloth Directional Dihedral Triangle Bending constraint across shared edge (p0, p1) with opposite vertices p2, p3.
export function solveTriangleBendingConstraint(p0, p1, p2, p3, restAngle, restSign, stiffness = 0.8, invMasses = [1, 1, 1, 1]) {
  const k = THREE.MathUtils.clamp(stiffness, 0, 1);
  if (k <= 1e-5) return false;
  const [w0, w1, w2, w3] = invMasses;
  if (w0 + w1 + w2 + w3 <= 1e-8) return false;

  const e = new THREE.Vector3().subVectors(p1, p0);
  const eLen = e.length();
  if (eLen < 1e-6) return false;
  const eHat = e.clone().divideScalar(eLen);

  const p20 = new THREE.Vector3().subVectors(p2, p0);
  const p30 = new THREE.Vector3().subVectors(p3, p0);
  const n1Raw = new THREE.Vector3().crossVectors(e, p20);
  const n2Raw = new THREE.Vector3().crossVectors(e, p30);
  const n1Len = n1Raw.length();
  const n2Len = n2Raw.length();
  if (n1Len < 1e-7 || n2Len < 1e-7) return false;
  const n1 = n1Raw.divideScalar(n1Len);
  const n2 = n2Raw.divideScalar(n2Len);

  const cosPhi = THREE.MathUtils.clamp(n1.dot(n2), -1, 1);
  const sinPhi = new THREE.Vector3().crossVectors(n1, n2).dot(eHat);
  let phi = Math.atan2(sinPhi, cosPhi);
  let delta = phi - restAngle;
  // Wrap to [-PI, PI] and prevent inversion past restSign
  while (delta > Math.PI) delta -= Math.PI * 2;
  while (delta < -Math.PI) delta += Math.PI * 2;
  if (Math.abs(delta) < 1e-5) return false;

  // Gradients of dihedral angle wrt p2 and p3 (exact Bridson/PBD formulation):
  const q2 = n1.clone().multiplyScalar(eLen / n1Len);
  const q3 = n2.clone().multiplyScalar(-eLen / n2Len);
  const c20 = eHat.dot(p20) / eLen;
  const c30 = eHat.dot(p30) / eLen;
  const q1 = q2.clone().multiplyScalar(-c20).addScaledVector(q3, -c30);
  const q0 = q2.clone().multiplyScalar(c20 - 1).addScaledVector(q3, c30 - 1);

  const denom = w0 * q0.lengthSq() + w1 * q1.lengthSq() + w2 * q2.lengthSq() + w3 * q3.lengthSq();
  if (denom < 1e-10) return false;
  const signBias = restSign < 0 ? -1 : 1;
  const lambda = -(delta * k * (signBias * signBias)) / denom;

  if (w0 > 0) p0.addScaledVector(q0, w0 * lambda);
  if (w1 > 0) p1.addScaledVector(q1, w1 * lambda);
  if (w2 > 0) p2.addScaledVector(q2, w2 * lambda);
  if (w3 > 0) p3.addScaledVector(q3, w3 * lambda);
  return true;
}

// ViceCloth Motion Bounds & Body Backstop constraint:
// 1. Max Distance clamps particle within sphere of radius maxDistance around basePos.
// 2. Body Backstop places a guard sphere behind basePos along -baseNormal so cloth never tunnels into the body.
export function solveMotionBoundsConstraint(
  pos,
  basePos,
  baseNormal,
  { useMaxDistance = false, maxDistance = 0.25, useBackstop = false, backstopRadius = 0.12, backstopOffset = 0.01, stiffness = 1.0 } = {},
) {
  const k = THREE.MathUtils.clamp(stiffness, 0, 1);
  if (k <= 1e-5) return false;
  let moved = false;

  if (useBackstop && backstopRadius > 1e-4 && baseNormal && baseNormal.lengthSq() > 1e-8) {
    const n = baseNormal.clone().normalize();
    const bsCenter = basePos.clone().addScaledVector(n, -(backstopRadius + backstopOffset));
    const diff = pos.clone().sub(bsCenter);
    const dist = diff.length();
    if (dist < backstopRadius) {
      const target = dist > 1e-6
        ? bsCenter.clone().addScaledVector(diff, backstopRadius / dist)
        : basePos.clone().addScaledVector(n, Math.max(0, -backstopOffset));
      pos.lerp(target, k);
      moved = true;
    }
  }

  if (useMaxDistance && maxDistance >= 0) {
    const diff = pos.clone().sub(basePos);
    const dist = diff.length();
    if (dist > maxDistance) {
      const target = maxDistance > 1e-6
        ? basePos.clone().addScaledVector(diff, maxDistance / dist)
        : basePos.clone();
      pos.lerp(target, k);
      moved = true;
    }
  }
  return moved;
}

// ViceCloth Self Collision pass: resolves proximity below surfaceThickness between non-adjacent particles/triangles.
export function solveSelfCollisionPass(particles, triangles = [], thickness = 0.012, clothMass = 0.5) {
  if (!Array.isArray(particles) || particles.length < 2 || thickness <= 1e-4) return 0;
  let resolved = 0;
  const minDistSq = thickness * thickness;
  const massScale = THREE.MathUtils.clamp(0.5 + clothMass * 0.5, 0.25, 1.0);

  // Build adjacency exclusion from triangles so connected vertices don't fight structural links.
  const adj = new Set();
  for (const tri of triangles || []) {
    if (!Array.isArray(tri) || tri.length < 3) continue;
    const pairs = [[tri[0], tri[1]], [tri[1], tri[2]], [tri[2], tri[0]]];
    for (const [a, b] of pairs) adj.add(a < b ? `${a}|${b}` : `${b}|${a}`);
  }

  // 1. Non-adjacent particle-particle separation
  for (let i = 0; i < particles.length; i++) {
    const a = particles[i];
    if (!a || !a.pos) continue;
    const wA = a.isFixed ? 0 : (a.invMass ?? 1.0);
    for (let j = i + 1; j < particles.length; j++) {
      const b = particles[j];
      if (!b || !b.pos) continue;
      const wB = b.isFixed ? 0 : (b.invMass ?? 1.0);
      if (wA + wB <= 1e-8) continue;
      if (adj.has(`${i}|${j}`)) continue;
      const dx = b.pos.x - a.pos.x;
      const dy = b.pos.y - a.pos.y;
      const dz = b.pos.z - a.pos.z;
      const d2 = dx * dx + dy * dy + dz * dz;
      if (d2 >= minDistSq || d2 < 1e-12) continue;
      const d = Math.sqrt(d2);
      const push = (thickness - d) * massScale;
      const nx = dx / d;
      const ny = dy / d;
      const nz = dz / d;
      const invSum = 1.0 / (wA + wB);
      if (wA > 0) {
        a.pos.x -= nx * push * (wA * invSum);
        a.pos.y -= ny * push * (wA * invSum);
        a.pos.z -= nz * push * (wA * invSum);
      }
      if (wB > 0) {
        b.pos.x += nx * push * (wB * invSum);
        b.pos.y += ny * push * (wB * invSum);
        b.pos.z += nz * push * (wB * invSum);
      }
      resolved++;
    }
  }
  return resolved;
}

// VicePhysics Spring Bone elastic step: hierarchical secondary motion with elasticity, stiffness,
// inert, springPower, limitDistance, normalLimitRatio, freezeAxis (x/y/z), and virtual endLength.
export function solveSpringBoneStep(state, basePos, baseDir, parentQuat, params, dt) {
  const h = Math.max(1e-4, Math.min(dt, 0.033));
  const boneLen = Math.max(0.02, Number(state.boneLen) || Number(params.endLength) || 0.08);
  const restTip = basePos.clone().addScaledVector(baseDir, boneLen);

  if (!state.init) {
    state.pos = restTip.clone();
    state.prevPos = restTip.clone();
    state.prevBasePos = basePos.clone();
    state.init = true;
    return state.pos.clone();
  }

  const damp = THREE.MathUtils.clamp(Number(params.damping) ?? 0.18, 0.01, 0.98);
  const elasticity = THREE.MathUtils.clamp(Number(params.elasticity) ?? 0.18, 0.0, 1.0);
  const stiff = THREE.MathUtils.clamp(Number(params.stiffness) ?? 0.22, 0.0, 1.0);
  const inert = THREE.MathUtils.clamp(Number(params.inert) ?? 0.15, 0.0, 1.0);
  const grav = Number(params.gravity) || 0;
  const gravDir = Array.isArray(params.gravityDirection) ? params.gravityDirection : [0, -1, 0];
  const extForce = Array.isArray(params.externalForce) ? params.externalForce : [0, 0, 0];

  // Inert carries particle with root movement to keep fast locomotion clean.
  const baseDelta = basePos.clone().sub(state.prevBasePos);
  state.pos.addScaledVector(baseDelta, inert);
  state.prevPos.addScaledVector(baseDelta, inert);
  state.prevBasePos.copy(basePos);

  const velDamp = Math.pow(Math.max(0.01, 1.0 - damp), h * 60);
  const vel = state.pos.clone().sub(state.prevPos).multiplyScalar(velDamp);
  state.prevPos.copy(state.pos);

  // Elastic spring restoring pull + gravity + external force
  const forceX = gravDir[0] * grav + extForce[0];
  const forceY = gravDir[1] * grav + extForce[1];
  const forceZ = gravDir[2] * grav + extForce[2];
  state.pos.add(vel);
  state.pos.x += forceX * h * h;
  state.pos.y += forceY * h * h;
  state.pos.z += forceZ * h * h;

  const pull = THREE.MathUtils.clamp(elasticity * (h * 60), 0, 0.85);
  state.pos.lerp(restTip, pull);

  // Freeze axis in parent-local frame (optional X, Y, or Z planar lock)
  const freezeAxis = params.freezeAxis || "none";
  if (freezeAxis !== "none" && parentQuat) {
    const invQ = parentQuat.clone().invert();
    const localDelta = state.pos.clone().sub(restTip).applyQuaternion(invQ);
    if (freezeAxis === "x") localDelta.x = 0;
    else if (freezeAxis === "y") localDelta.y = 0;
    else if (freezeAxis === "z") localDelta.z = 0;
    state.pos.copy(restTip).add(localDelta.applyQuaternion(parentQuat));
  }

  // Stiffness limit blends position back toward rest tip if displacement exceeds (1 - stiffness)*boneLen
  if (stiff > 0.001) {
    const maxDisp = Math.max(0.002, (1.0 - stiff * 0.92) * boneLen * 2.0);
    const disp = state.pos.clone().sub(restTip);
    if (disp.length() > maxDisp) {
      state.pos.copy(restTip).add(disp.normalize().multiplyScalar(maxDisp));
    }
  }

  // Optional limitDistance + normalLimitRatio (tighter inward displacement cap along negative rest normal)
  const limitDist = Number(params.limitDistance) || 0;
  if (limitDist > 0.001) {
    const disp = state.pos.clone().sub(restTip);
    const normRatio = THREE.MathUtils.clamp(Number(params.normalLimitRatio) ?? 0.6, 0, 1);
    const inwardDot = disp.dot(baseDir);
    if (inwardDot < 0 && normRatio > 0.001) {
      const maxInward = limitDist * Math.max(0.05, 1.0 - normRatio);
      if (-inwardDot > maxInward) {
        disp.addScaledVector(baseDir, -(inwardDot + maxInward));
        state.pos.copy(restTip).add(disp);
      }
    }
    if (disp.length() > limitDist) {
      state.pos.copy(restTip).add(disp.normalize().multiplyScalar(limitDist));
    }
  }

  // Re-enforce bone length from basePos
  const curDir = state.pos.clone().sub(basePos);
  if (curDir.lengthSq() > 1e-10) {
    state.pos.copy(basePos).add(curDir.normalize().multiplyScalar(boneLen));
  } else {
    state.pos.copy(restTip);
  }
  return state.pos.clone();
}

function defaultRestTipWorldDir(region) {
  if (region === "chest") return new THREE.Vector3(0, -0.15, 0.988).normalize();
  if (region === "head") return new THREE.Vector3(0, -0.92, -0.39).normalize();
  if (region === "torso") return new THREE.Vector3(0, -0.94, -0.34).normalize();
  return new THREE.Vector3(0, -1, 0);
}

// Live 120 Hz ViceCloth & VicePhysics viewport simulator supporting Bone Cloth, Spring Bone,
// and real-time Mesh Cloth vertex deformation, matching plugin/src/jiggle.cpp.
export class PhysicsPreview {
  constructor(fitted, entries, { colliders = [], boneConstraints = [], components = [], meshClothProxies = [] } = {}) {
    this.fitted = fitted;
    this.items = [];
    this.colliders = [];
    this.boneConstraints = [];
    this.meshSims = [];
    this.impulse = new THREE.Vector3();
    this.windOn = false;
    this.time = 0;

    fitted?.root?.updateMatrixWorld(true);

    const compById = new Map((components || []).map((c) => [c.id, makeViceClothGroup(c)]));
    const byGame = new Map();
    for (const e of entries || []) {
      const boneName = e.gameBone || e.bone;
      const bone = fitted?.bones?.get(boneName);
      if (!bone || !bone.parent || e.isProxyNode) continue;

      const restQ = (fitted.restLocal.get(bone.name) || bone.quaternion).clone();
      const restP = (fitted.restPos.get(bone.name) || bone.position).clone();
      const boneWorldPos = bone.getWorldPosition(new THREE.Vector3());
      const boneWorldQ = bone.getWorldQuaternion(new THREE.Quaternion());
      const invBoneWorldQ = boneWorldQ.clone().invert();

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

      const restDirLocal = tipDirWorld.clone().applyQuaternion(invBoneWorldQ).normalize();
      const worldFwd = Math.abs(tipDirWorld.z) < 0.85 ? new THREE.Vector3(0, 0, 1) : new THREE.Vector3(0, 1, 0);
      const pitchWorld = worldFwd.clone().addScaledVector(tipDirWorld, -worldFwd.dot(tipDirWorld)).normalize();
      const yawWorld = new THREE.Vector3().crossVectors(tipDirWorld, pitchWorld).normalize();
      const pitchAxisLocal = pitchWorld.clone().applyQuaternion(invBoneWorldQ).normalize();
      const yawAxisLocal = yawWorld.clone().applyQuaternion(invBoneWorldQ).normalize();

      const restTipWorld = boneWorldPos.clone().addScaledVector(tipDirWorld, boneLen);
      const comp = e.componentId ? compById.get(e.componentId) : null;
      const item = {
        cfg: e,
        comp,
        depth: Number.isFinite(Number(e.depth)) ? Number(e.depth) : Math.min(1, (e.chainDepth || 0) * 0.35),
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
        springState: { init: false, boneLen, pos: restTipWorld.clone(), prevPos: restTipWorld.clone(), prevBasePos: boneWorldPos.clone() },
        sleepTimer: 0,
        sleeping: false,
        init: false,
      };
      this.items.push(item);
      byGame.set(boneName, item);
    }

    this.items.sort((a, b) => (a.cfg.chainDepth || 0) - (b.cfg.chainDepth || 0));
    for (const it of this.items) {
      if (it.cfg.chainParent && byGame.has(it.cfg.chainParent)) {
        it.parentItem = byGame.get(it.cfg.chainParent);
      }
    }

    // Bind tapered body colliders to live driving bones.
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

    // Bind XPBD bone-to-bone distance constraints (explicit + component lateral edges).
    const seenLinks = new Set();
    const pushLink = (boneA, boneB, restLen, compliance) => {
      const a = byGame.get(boneA);
      const b = byGame.get(boneB);
      if (!a || !b || a === b) return;
      const key = boneA < boneB ? `${boneA}|${boneB}` : `${boneB}|${boneA}`;
      if (seenLinks.has(key)) return;
      seenLinks.add(key);
      const rl = Number(restLen) > 0.005 ? Number(restLen) : a.tipPos.distanceTo(b.tipPos);
      const compVal = XPBD_COMPLIANCE[compliance]?.value ?? XPBD_COMPLIANCE.leather.value;
      this.boneConstraints.push({
        a,
        b,
        restLen: Math.max(0.01, rl),
        compliance: compVal,
        lambdaState: { lambda: 0 },
      });
    };
    for (const l of boneConstraints || []) pushLink(l.boneA, l.boneB, l.restLength, l.compliance);
    for (const c of components || []) {
      for (const [bA, bB, dist] of c.lateralEdges || []) pushLink(bA, bB, dist, "leather");
    }

    // Bind live Mesh Cloth proxies for real-time viewport vertex cloth simulation.
    for (const mp of meshClothProxies || []) {
      const { component, mesh, proxy } = mp || {};
      const posAttr = mesh?.geometry?.attributes?.position;
      if (!proxy?.nodes?.length || !posAttr) continue;
      mesh.updateMatrixWorld(true);
      const origPositions = new Float32Array(posAttr.array);
      const invMeshWorld = mesh.matrixWorld.clone().invert();
      const particles = proxy.nodes.map((n) => {
        const drvBone = fitted?.bones?.get(n.driverBone) || fitted?.bones?.get("SKEL_Pelvis") || null;
        let drvRestPos = new THREE.Vector3(...n.pos);
        let drvRestQInv = new THREE.Quaternion();
        let drvLocalOffset = new THREE.Vector3();
        if (drvBone) {
          drvBone.updateWorldMatrix(true, false);
          drvRestPos = drvBone.getWorldPosition(new THREE.Vector3());
          drvRestQInv = drvBone.getWorldQuaternion(new THREE.Quaternion()).invert();
          drvLocalOffset = new THREE.Vector3(...n.pos).sub(drvRestPos).applyQuaternion(drvRestQInv);
        }
        return {
          index: n.index,
          isFixed: !!n.isFixed,
          invMass: n.isFixed ? 0 : 1.0,
          depth: Number(n.depth) || 0,
          restPos: new THREE.Vector3(...n.pos),
          restNormal: new THREE.Vector3(...(n.normal || [0, 0, 1])).normalize(),
          pos: new THREE.Vector3(...n.pos),
          prevPos: new THREE.Vector3(...n.pos),
          basePos: new THREE.Vector3(...n.pos),
          baseNormal: new THREE.Vector3(...(n.normal || [0, 0, 1])).normalize(),
          drvBone,
          drvRestQInv,
          drvLocalOffset,
        };
      });
      this.meshSims.push({
        component: makeViceClothGroup(component),
        mesh,
        proxy,
        origPositions,
        invMeshWorld,
        particles,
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
      it.springState.init = false;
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
    for (const ms of this.meshSims) {
      const posAttr = ms.mesh?.geometry?.attributes?.position;
      if (posAttr && posAttr.array.length === ms.origPositions.length) {
        posAttr.array.set(ms.origPositions);
        posAttr.needsUpdate = true;
      }
      for (const pt of ms.particles) {
        pt.pos.copy(pt.restPos);
        pt.prevPos.copy(pt.restPos);
        pt.basePos.copy(pt.restPos);
      }
    }
  }

  dispose() {
    this.reset();
  }

  _evalColliderWorld(col) {
    col.bone.updateWorldMatrix(true, false);
    const origin = col.bone.getWorldPosition(new THREE.Vector3());
    const deltaQ = col.bone.getWorldQuaternion(new THREE.Quaternion()).multiply(col.restWorldQInv);
    const center = origin.clone().add(col.offsetVec.clone().applyQuaternion(deltaQ));
    const axis = col.axisVec.clone().applyQuaternion(deltaQ).normalize();
    return { center, axis, deltaQ };
  }

  _projectParticleColliders(pos, radius, mask, liveCols, friction = 0, prevPos = null) {
    let hitAny = false;
    for (const col of liveCols) {
      if ((col.cfg.categoryMask & mask) === 0) continue;
      let hit = false;
      const limitInside = col.cfg.bound === "inside" || !!col.cfg.limitOuter;
      if (col.cfg.type === "sphere") {
        hit = projectSphereLimit(pos, radius, col.center, col.cfg.radius, limitInside);
      } else if (col.cfg.type === "capsule") {
        hit = projectTaperedCapsuleLimit(pos, radius, col.segA, col.segB, col.cfg.radius, col.cfg.radiusEnd ?? col.cfg.radius, limitInside);
      } else if (col.cfg.type === "box") {
        hit = projectBoxLimit(pos, radius, col.center, col.deltaQ, col.extent);
      } else if (col.cfg.type === "planar") {
        hit = projectPlanarLimit(pos, radius, col.center, col.axis);
      }
      if (hit) hitAny = true;
    }
    if (hitAny && friction > 0 && prevPos) {
      prevPos.lerp(pos, THREE.MathUtils.clamp(friction * 0.5, 0, 0.7));
    }
    return hitAny;
  }

  _stepMeshCloth(ms, liveCols, h) {
    const p = ms.component.params;
    const parts = ms.particles;
    const gDir = p.force.gravityDirection || [0, -1, 0];
    const gMag = Number(p.force.gravity) || 0;
    const ext = p.force.externalForce || [0, 0, 0];
    const windInf = this.windOn ? (Number(p.wind.influence) || 0) : 0;
    const windFreq = Number(p.wind.frequency) || 1.0;
    const windTurb = Number(p.wind.turbulence) || 1.0;
    const speedCap = p.inertia.useParticleSpeedLimit ? (Number(p.inertia.particleSpeedLimit) || 8.0) : 99;
    const friction = Number(p.colliderCollision.friction) || 0;
    const colMode = p.colliderCollision.mode || "point";

    // Update animated Fixed & base reference poses from driving bones.
    for (const pt of parts) {
      if (pt.drvBone) {
        pt.drvBone.updateWorldMatrix(true, false);
        const dp = pt.drvBone.getWorldPosition(this._v1);
        const dq = pt.drvBone.getWorldQuaternion(this._q1);
        const deltaQ = this._q2.copy(dq).multiply(pt.drvRestQInv);
        pt.basePos.copy(pt.drvLocalOffset).applyQuaternion(dq).add(dp);
        pt.baseNormal.copy(pt.restNormal).applyQuaternion(deltaQ).normalize();
      }
      if (pt.isFixed) {
        pt.pos.copy(pt.basePos);
        pt.prevPos.copy(pt.basePos);
      }
    }

    // 1. Predict particle positions (Verlet + Gravity + Airflow/Wind + Depth Damping).
    for (const pt of parts) {
      if (pt.isFixed) continue;
      const damp = THREE.MathUtils.clamp(evalDepthCurve(p.force.damping, pt.depth), 0.005, 0.95);
      const velDamp = Math.exp(-damp * 18.0 * h);
      let vx = (pt.pos.x - pt.prevPos.x) * velDamp;
      let vy = (pt.pos.y - pt.prevPos.y) * velDamp;
      let vz = (pt.pos.z - pt.prevPos.z) * velDamp;
      const maxStep = speedCap * h;
      const vLen = Math.hypot(vx, vy, vz);
      if (vLen > maxStep && vLen > 1e-8) {
        const sc = maxStep / vLen;
        vx *= sc; vy *= sc; vz *= sc;
      }
      pt.prevPos.copy(pt.pos);

      const depthFactor = 1.0 - p.force.gravityFalloff * (1.0 - pt.depth);
      const phase = this.time * 3.2 * windFreq + pt.depth * 2.4 * (1.0 - p.wind.synchronization * 0.7) + pt.index * 0.4;
      const wScale = windInf * (0.35 + pt.depth * p.wind.depthWeight) * 6.5;
      const wx = windInf ? (Math.sin(phase) * 0.65 + 0.45) * wScale * (1 + Math.sin(phase * 1.9) * 0.35 * windTurb) : 0;
      const wz = windInf ? Math.cos(phase * 0.85) * wScale * 0.7 : 0;

      const ax = gDir[0] * gMag * depthFactor + ext[0] + wx - this.impulse.x * p.inertia.movementInertia * 0.55;
      const ay = gDir[1] * gMag * depthFactor + ext[1] - this.impulse.y * p.inertia.movementInertia * 0.55;
      const az = gDir[2] * gMag * depthFactor + ext[2] + wz - this.impulse.z * p.inertia.movementInertia * 0.55;

      pt.pos.x += vx + ax * h * h;
      pt.pos.y += vy + ay * h * h;
      pt.pos.z += vz + az * h * h;

      // Gentle animationPoseRatio & Angle Restoration pull toward basePos
      const posePull = THREE.MathUtils.clamp(
        p.animationPoseRatio * 0.25 + (p.angleRestoration.enabled ? evalDepthCurve(p.angleRestoration.stiffness, pt.depth) * 0.08 : 0),
        0,
        0.5,
      );
      if (posePull > 1e-4) pt.pos.lerp(pt.basePos, posePull * h * 60);
    }

    // 2. Shape Restoration (Tether + Distance + Directional Dihedral Triangle Bending) — 2 iterations.
    const tetherComp = Number(p.shapeRestoration.tetherCompression) ?? 0.6;
    const bendStiff = Number(p.shapeRestoration.triangleBendingStiffness) ?? 0.75;
    for (let iter = 0; iter < 2; iter++) {
      for (const [ni, ri, rDist] of ms.proxy.tetherRoots || []) {
        const pn = parts[ni];
        const pr = parts[ri];
        if (!pn || !pr || pn.isFixed) continue;
        solveTetherConstraint(pn.pos, pr.pos, rDist, tetherComp, 1.02);
      }
      for (const [a, b, rLen] of ms.proxy.distanceEdges || []) {
        const pa = parts[a];
        const pb = parts[b];
        if (!pa || !pb) continue;
        const dStiff = evalDepthCurve(p.shapeRestoration.distanceStiffness, (pa.depth + pb.depth) * 0.5);
        solveDistanceConstraint(pa.pos, pb.pos, rLen, dStiff, pa.invMass, pb.invMass);
      }
      if (bendStiff > 1e-4) {
        for (const [i0, i1, i2, i3, rAng, rSign] of ms.proxy.bendingTriangles || []) {
          const p0 = parts[i0], p1 = parts[i1], p2 = parts[i2], p3 = parts[i3];
          if (!p0 || !p1 || !p2 || !p3) continue;
          solveTriangleBendingConstraint(p0.pos, p1.pos, p2.pos, p3.pos, rAng, rSign, bendStiff * 0.45, [p0.invMass, p1.invMass, p2.invMass, p3.invMass]);
        }
      }
    }

    // 3. Motion Bounds & Body Backstop.
    if (p.motionBounds.useMaxDistance || p.motionBounds.useBackstop) {
      for (const pt of parts) {
        if (pt.isFixed) continue;
        solveMotionBoundsConstraint(pt.pos, pt.basePos, pt.baseNormal, {
          useMaxDistance: p.motionBounds.useMaxDistance,
          maxDistance: evalDepthCurve(p.motionBounds.maxDistance, pt.depth),
          useBackstop: p.motionBounds.useBackstop,
          backstopRadius: p.motionBounds.backstopRadius,
          backstopOffset: evalDepthCurve(p.motionBounds.backstopOffset, pt.depth),
          stiffness: p.motionBounds.stiffness,
        });
      }
    }

    // 4. Collider Collision (Point or Edge mode).
    if (colMode !== "none" && liveCols.length) {
      for (const pt of parts) {
        if (pt.isFixed) continue;
        const rad = evalDepthCurve(p.colliderCollision.radius, pt.depth);
        this._projectParticleColliders(pt.pos, rad, REGION_MASK.all, liveCols, friction, pt.prevPos);
      }
      if (colMode === "edge") {
        for (const [a, b] of ms.proxy.distanceEdges || []) {
          const pa = parts[a], pb = parts[b];
          if (!pa || !pb || (pa.isFixed && pb.isFixed)) continue;
          const rad = evalDepthCurve(p.colliderCollision.radius, (pa.depth + pb.depth) * 0.5);
          for (const col of liveCols) {
            projectEdgeColliderLimit(pa.pos, pb.pos, rad, {
              type: col.cfg.type,
              center: col.center,
              axis: col.axis,
              deltaQ: col.deltaQ,
              segA: col.segA,
              segB: col.segB,
              extent: col.extent,
              radius: col.cfg.radius,
              radiusEnd: col.cfg.radiusEnd ?? col.cfg.radius,
              limitInside: col.cfg.bound === "inside" || !!col.cfg.limitOuter,
            }, pa.invMass, pb.invMass);
          }
        }
      }
    }

    // 5. Self Collision.
    if (p.selfCollision.mode !== "none") {
      const thick = evalDepthCurve(p.selfCollision.surfaceThickness, 0.5);
      solveSelfCollisionPass(parts, ms.proxy.triangles, thick, p.selfCollision.clothMass);
    }
  }

  _writeMeshClothGeometry(ms) {
    const posAttr = ms.mesh?.geometry?.attributes?.position;
    if (!posAttr || !ms.proxy?.renderBindings?.length) return;
    ms.mesh.updateMatrixWorld(true);
    ms.invMeshWorld.copy(ms.mesh.matrixWorld).invert();
    const bw = THREE.MathUtils.clamp(ms.component.params.blendWeight ?? 1.0, 0, 1);

    // Compute world-space displacement delta for every proxy node.
    const deltas = ms.particles.map((pt) => pt.pos.clone().sub(pt.basePos));
    const arr = posAttr.array;
    const orig = ms.origPositions;
    const worldV = this._v1;
    const deltaV = this._v2;

    for (const rb of ms.proxy.renderBindings) {
      const o = rb.vertex * 3;
      deltaV.set(0, 0, 0);
      for (let k = 0; k < rb.nodes.length; k++) {
        const d = deltas[rb.nodes[k]];
        if (d) deltaV.addScaledVector(d, rb.weights[k]);
      }
      worldV.set(orig[o], orig[o + 1], orig[o + 2]).applyMatrix4(ms.mesh.matrixWorld);
      worldV.addScaledVector(deltaV, bw);
      worldV.applyMatrix4(ms.invMeshWorld);
      arr[o] = worldV.x;
      arr[o + 1] = worldV.y;
      arr[o + 2] = worldV.z;
    }
    posAttr.needsUpdate = true;
  }

  update(dt, animated = false) {
    if ((!this.items.length && !this.meshSims.length) || !(dt > 0)) return;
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
        it.prevParentQ.copy(poseWorldQ);
        it.prevVel.set(0, 0, 0);
        it.emaAccel.set(0, 0, 0);
        it.init = true;
      }

      const teleportDist = it.comp?.params?.inertia?.teleportDistance || 1.5;
      const vel = this._v1.subVectors(rootPos, it.prevParentPos).divideScalar(Math.max(stepDt, 1e-4));
      if (rootPos.distanceTo(it.prevParentPos) > teleportDist) {
        it.tipPos.copy(poseTip);
        it.prevTipPos.copy(poseTip);
        vel.set(0, 0, 0);
        it.prevVel.set(0, 0, 0);
        it.emaAccel.set(0, 0, 0);
      }

      // Compute angular speed for Centrifugal Acceleration flare (spinning spins skirts/hair outward!).
      const dotQ = Math.min(1, Math.abs(it.prevParentQ.dot(poseWorldQ)));
      const angSpeed = (2 * Math.acos(dotQ)) / Math.max(stepDt, 1e-4);
      it.prevParentQ.copy(poseWorldQ);

      const accel = this._v2.subVectors(vel, it.prevVel).divideScalar(Math.max(stepDt, 1e-4));
      it.emaAccel.lerp(accel, emaAlpha);
      const totalAccel = it.emaAccel.clone().add(this.impulse);

      const wdLoc = it.comp
        ? THREE.MathUtils.clamp(1.0 - it.comp.params.inertia.movementInertia, 0, 1)
        : THREE.MathUtils.clamp(Number(it.cfg.worldDampingLoc) ?? 0.80, 0, 1);
      const moveDelta = this._v3.subVectors(rootPos, it.prevParentPos).multiplyScalar(1 - wdLoc);
      it.prevTipPos.add(moveDelta);
      it.tipPos.add(moveDelta);

      it.prevParentPos.copy(rootPos);
      it.prevVel.copy(vel);

      return { it, rootPos, poseWorldQ, invPoseWorldQ, poseDir, poseTip, totalAccel, vel: vel.clone(), angSpeed };
    });

    // 3. Fixed-substep solver for Bone Cloth, Spring Bone, and Mesh Cloth proxies.
    for (let s = 0; s < substeps; s++) {
      for (const pd of poseData) {
        const { it, rootPos, poseWorldQ, invPoseWorldQ, poseDir, poseTip, totalAccel, vel, angSpeed } = pd;
        const cp = it.comp?.params || null;

        if (cp && it.comp.simType === "spring_bone" && cp.springBone.useSpring) {
          const sbPos = solveSpringBoneStep(
            it.springState,
            rootPos,
            poseDir,
            poseWorldQ,
            {
              ...cp.springBone,
              damping: evalDepthCurve(cp.force.damping, it.depth),
              gravity: cp.force.gravity,
              gravityDirection: cp.force.gravityDirection,
              externalForce: [
                (cp.force.externalForce[0] || 0) - totalAccel.x * cp.inertia.movementInertia * 0.4,
                (cp.force.externalForce[1] || 0) - totalAccel.y * cp.inertia.movementInertia * 0.4,
                (cp.force.externalForce[2] || 0) - totalAccel.z * cp.inertia.movementInertia * 0.4,
              ],
            },
            h,
          );
          it.tipPos.copy(sbPos);
        } else {
          const k = Math.max(1, Number(it.cfg.stiffness) || 12);
          const damp = cp
            ? THREE.MathUtils.clamp(evalDepthCurve(cp.force.damping, it.depth) * 2.2, 0.04, 0.96)
            : THREE.MathUtils.clamp(Number(it.cfg.damping) || 0.35, 0.05, 0.98);
          const inertia = Number(it.cfg.inertia) || 1.0;
          const grav = cp ? cp.force.gravity * 0.25 : (Number(it.cfg.gravity) || 0);
          const gDir = cp?.force?.gravityDirection || [0, -1, 0];
          const windGain = this.windOn ? (cp ? cp.wind.influence : (Number(it.cfg.wind) || 0.35)) : 0;
          const windFreq = cp ? cp.wind.frequency : 1.0;

          const omega = Math.sqrt(k * 4.5);
          const cDamp = 2.0 * damp * omega;
          const velDamp = Math.exp(-cDamp * h);
          const vx = (it.tipPos.x - it.prevTipPos.x) * velDamp;
          const vy = (it.tipPos.y - it.prevTipPos.y) * velDamp;
          const vz = (it.tipPos.z - it.prevTipPos.z) * velDamp;
          it.prevTipPos.copy(it.tipPos);

          const windX = windGain ? (Math.sin(this.time * 3.1 * windFreq + (it.cfg.chainDepth || 0) * 0.7) * 0.6 + 0.5) * windGain * 14.0 : 0;
          const windZ = windGain ? Math.cos(this.time * 2.3 * windFreq + (it.cfg.sourceIndex || 0) * 0.5) * windGain * 10.0 : 0;
          const moveWind = cp ? cp.wind.movingWind * 0.65 : 0;
          const centrifugal = cp ? cp.inertia.centrifugalAcceleration * Math.min(20, angSpeed * angSpeed * 0.08) : 0;
          const radialX = it.tipPos.x - rootPos.x;
          const radialZ = it.tipPos.z - rootPos.z;
          const radialLen = Math.hypot(radialX, radialZ) + 1e-4;

          const stiffK = omega * omega;
          const ax = THREE.MathUtils.clamp(-totalAccel.x * inertia * 0.85 + windX - vel.x * moveWind + (radialX / radialLen) * centrifugal + gDir[0] * grav * 4.5, -120, 120) + (poseTip.x - it.tipPos.x) * stiffK;
          const ay = THREE.MathUtils.clamp(-totalAccel.y * inertia * 0.85 + gDir[1] * grav * 4.5, -120, 120) + (poseTip.y - it.tipPos.y) * stiffK;
          const az = THREE.MathUtils.clamp(-totalAccel.z * inertia * 0.85 + windZ - vel.z * moveWind + (radialZ / radialLen) * centrifugal + gDir[2] * grav * 4.5, -120, 120) + (poseTip.z - it.tipPos.z) * stiffK;

          it.tipPos.x += vx + ax * h * h;
          it.tipPos.y += vy + ay * h * h;
          it.tipPos.z += vz + az * h * h;
        }

        // Motion Bounds & Body Backstop for v3 Bone Cloth / Spring Bone components.
        if (cp && (cp.motionBounds.useMaxDistance || cp.motionBounds.useBackstop)) {
          const outward = this._v4.copy(poseTip).sub(rootPos).normalize();
          solveMotionBoundsConstraint(it.tipPos, poseTip, outward, {
            useMaxDistance: cp.motionBounds.useMaxDistance,
            maxDistance: evalDepthCurve(cp.motionBounds.maxDistance, it.depth),
            useBackstop: cp.motionBounds.useBackstop,
            backstopRadius: cp.motionBounds.backstopRadius,
            backstopOffset: evalDepthCurve(cp.motionBounds.backstopOffset, it.depth),
            stiffness: cp.motionBounds.stiffness,
          });
        }

        // Body collision limits (supports Tapered Capsule Outside/Inside, Sphere, Box, Plane).
        const radius = cp
          ? THREE.MathUtils.clamp(evalDepthCurve(cp.colliderCollision.radius, it.depth), 0.004, 0.25)
          : THREE.MathUtils.clamp(Number(it.cfg.radius) || 0.025, 0.004, 0.25);
        const colEnabled = !cp || cp.colliderCollision.mode !== "none";
        if (colEnabled) {
          const mask = (Number.isInteger(it.cfg.collideMask) ? it.cfg.collideMask : REGION_MASK.all) & regionBit(it.cfg.region);
          for (const col of liveCols) {
            if ((col.cfg.categoryMask & mask) === 0) continue;
            const limitInside = col.cfg.bound === "inside" || !!col.cfg.limitOuter;
            if (col.cfg.type === "sphere") {
              projectSphereLimit(it.tipPos, radius, col.center, col.cfg.radius, limitInside);
            } else if (col.cfg.type === "capsule") {
              projectTaperedCapsuleLimit(it.tipPos, radius, col.segA, col.segB, col.cfg.radius, col.cfg.radiusEnd ?? col.cfg.radius, limitInside);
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
          const k = Math.max(1, Number(it.cfg.stiffness) || 12);
          const damp = THREE.MathUtils.clamp(Number(it.cfg.damping) || 0.35, 0.05, 0.98);
          const inertia = Number(it.cfg.inertia) || 1.0;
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

      // XPBD Bone-to-Bone Constraints (2 iterations per substep).
      if (this.boneConstraints.length) {
        for (const bc of this.boneConstraints) bc.lambdaState.lambda = 0;
        for (let iter = 0; iter < 2; iter++) {
          for (const bc of this.boneConstraints) {
            solveXpbdBoneConstraint(bc.a.tipPos, bc.b.tipPos, bc.restLen, bc.compliance, h, bc.lambdaState);
          }
        }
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

      // Live Mesh Cloth simulation substeps.
      for (const ms of this.meshSims) {
        this._stepMeshCloth(ms, liveCols, h);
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

    // 5. Write deformed Mesh Cloth vertex positions onto live viewport geometries.
    for (const ms of this.meshSims) {
      this._writeMeshClothGeometry(ms);
    }

    this.impulse.multiplyScalar(Math.exp(-stepDt * 18));
    if (this.impulse.lengthSq() < 1e-4) this.impulse.set(0, 0, 0);
  }
}
