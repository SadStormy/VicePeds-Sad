// First-Person (Camera Mode) vertex-group & mesh-part hiding classifier.
// Marks head, hair, hat, eyewear, and any user-selected mesh parts / vertex groups with
// per-vertex _VICEPEDS_FP_HIDE = 1 so the ZDD builder splits them onto a GTA VI native
// head-culled metaped carrier layer (hidden from the FP main camera while STILL rendering
// in shadows and mirror/RT reflections!).
import * as THREE from "three";

export const FP_LAYERS = [
  { id: "eyewear", label: "Eyewear layer (0x9C572C78 — recommended)", hash: "0x9C572C78" },
  { id: "hat", label: "Hat / Headwear layer (0xF0ACEDC1)", hash: "0xF0ACEDC1" },
  { id: "hair", label: "Head / Hair layer (0xC31870ED)", hash: "0xC31870ED" },
];

// Default bone groups whose vertices hide in First Person (keeping shadows & mirror reflections).
export const FP_BONE_GROUPS = [
  { id: "head", label: "Head & Face (SKEL_Head + FB_*)", defaultHide: true, test: (n) => /^SKEL_Head$|^FB_|^BM_Head|^BM_Chin|^MH_Head/i.test(n) },
  { id: "neck_upper", label: "Upper Neck (SKEL_Neck2)", defaultHide: true, test: (n) => /^SKEL_Neck2$/i.test(n) },
  { id: "neck_lower", label: "Lower Neck / Collar (SKEL_Neck0-1)", defaultHide: false, test: (n) => /^SKEL_Neck[01]$/i.test(n) },
  { id: "head_physics", label: "Hair / Hat / Ear Physics Bones", defaultHide: true, test: (n) => /^(Ponytail|EarRig|HatBand|PH_Hat|PH_Headphone|BM_HoodCollar|MH_HoodCollar|MH_[LR]_HoodCollar|TGT_[LR]_Earring)/i.test(n) },
  { id: "torso_collar", label: "Upper Collar / Choker", defaultHide: false, test: (n) => /^(MH_Choker|MH_Necklace)/i.test(n) },
];

const HEAD_PART_NAME = /(^|[_\s.\-])(head|face|hair|bangs|fringe|ponytail|twintail|braid|hat|cap|helmet|beanie|hood|glasses|shades|eyewear|goggle|visor|eye|eyeball|iris|sclera|cornea|eyelash|lash|eyebrow|brow|teeth|tooth|tongue|mouth|lip|ear|earring|mask|headphone|beard|mustache|stubble|horn|halo|crown|tiara|wig|ahoge)([_\s.\-0-9]|$)/i;
const BODY_PART_NAME = /(^|[_\s.\-])(body|torso|chest|shirt|jacket|hoodie|coat|pants|trouser|jeans|shorts|skirt|dress|shoe|boot|sneaker|sock|foot|feet|hand|glove|arm|sleeve|leg|thigh|calf|belt|bag|backpack|weapon|holster|watch|ring)([_\s.\-0-9]|$)/i;

export function guessPartHiddenInFp(partName) {
  const s = String(partName || "");
  if (!s) return false;
  if (HEAD_PART_NAME.test(s) && !BODY_PART_NAME.test(s)) return true;
  if (/(hair|hat|cap|glasses|shades|eyewear|helmet|eyelash|eyebrow|teeth|tongue|eyeball|earring|headphone|beard|mask)/i.test(s)) return true;
  return false;
}

export function defaultFirstPersonConfig(src = null) {
  const hiddenParts = new Set();
  const visibleParts = new Set();
  for (const mesh of src?.meshes || []) {
    const meshKey = mesh.name || "";
    if (meshKey && guessPartHiddenInFp(meshKey)) hiddenParts.add(meshKey);
    for (const m of [].concat(mesh.material || [])) {
      const mKey = m?.name || "";
      if (mKey && guessPartHiddenInFp(mKey)) hiddenParts.add(mKey);
    }
  }
  return {
    enabled: true,
    fpLayer: "eyewear",
    splitByBoneWeights: true,
    weightThreshold: 0.5,
    neckCutOffsetCm: 0.0, // relative to SKEL_Neck2 / SKEL_Head midpoint (-10..+15 cm)
    eyeOffsetYCm: 0.0,    // fine-tune vertical FP camera eye offset (-12..+12 cm)
    eyeOffsetZCm: 0.0,    // fine-tune forward FP camera offset (-8..+8 cm)
    hiddenBoneGroups: new Set(FP_BONE_GROUPS.filter((g) => g.defaultHide).map((g) => g.id)),
    hiddenParts,
    visibleParts,
  };
}

// Lists all distinct mesh/material parts in SRC with their auto-detected / overridden FP visibility state.
export function listFirstPersonParts(src, fpCfg) {
  const seen = new Map();
  let idx = 0;
  for (const mesh of src?.meshes || []) {
    const mats = [].concat(mesh.material || []);
    const meshName = mesh.name || `mesh_${idx}`;
    for (const m of mats.length ? mats : [null]) {
      const key = (m?.name && m.name !== meshName) ? `${meshName} :: ${m.name}` : (m?.name || meshName);
      if (seen.has(key)) continue;
      const autoHide = guessPartHiddenInFp(meshName) || guessPartHiddenInFp(m?.name || "");
      const forcedHide = fpCfg?.hiddenParts?.has?.(key) || fpCfg?.hiddenParts?.has?.(meshName) || (m?.name && fpCfg?.hiddenParts?.has?.(m.name));
      const forcedShow = fpCfg?.visibleParts?.has?.(key) || fpCfg?.visibleParts?.has?.(meshName) || (m?.name && fpCfg?.visibleParts?.has?.(m.name));
      seen.set(key, {
        key,
        meshName,
        materialName: m?.name || "",
        autoHide,
        hidden: forcedShow ? false : (forcedHide || autoHide),
      });
    }
    idx++;
  }
  return [...seen.values()];
}

// Tags every vertex on fitted SkinnedMeshes with `_VICEPEDS_FP_HIDE` (Float32Array 0.0 or 1.0)
// and computes exact eyeHeight + head/body vertex counts.
export function applyFirstPersonTags(fittedRoot, fpCfg, targetBones, feetY = -1.016) {
  const cfg = fpCfg || defaultFirstPersonConfig(null);
  const byName = new Map();
  fittedRoot.traverse((o) => {
    if (o.isBone) byName.set(o.name, o);
  });
  fittedRoot.updateMatrixWorld(true);

  const worldOf = (name) => (byName.has(name) ? byName.get(name).getWorldPosition(new THREE.Vector3()) : null);
  const headPos = worldOf("SKEL_Head");
  const neck2Pos = worldOf("SKEL_Neck2") || worldOf("SKEL_Neck1");
  const eyeLPos = worldOf("FB_L_Eyeball");
  const eyeRPos = worldOf("FB_R_Eyeball");

  // Compute model's real eye height above feet for First-Person camera adaptation.
  let eyeY = headPos ? headPos.y + 0.07 : feetY + 1.68;
  if (eyeLPos && eyeRPos) eyeY = 0.5 * (eyeLPos.y + eyeRPos.y);
  else if (eyeLPos) eyeY = eyeLPos.y;
  else if (eyeRPos) eyeY = eyeRPos.y;
  const eyeHeight = Math.max(0.3, eyeY - feetY);

  const baseCutY = headPos && neck2Pos ? 0.55 * neck2Pos.y + 0.45 * headPos.y : (headPos ? headPos.y - 0.03 : feetY + 1.52);
  const cutY = baseCutY + (Number(cfg.neckCutOffsetCm) || 0) * 0.01;

  // Determine which skeleton bone indices belong to active hidden bone groups.
  const activeGroups = cfg.hiddenBoneGroups instanceof Set
    ? cfg.hiddenBoneGroups
    : new Set(Array.isArray(cfg.hiddenBoneGroups) ? cfg.hiddenBoneGroups : FP_BONE_GROUPS.filter((g) => g.defaultHide).map((g) => g.id));
  const hideBoneIdx = new Set();
  for (let i = 0; i < (targetBones?.length || 0); i++) {
    const bName = targetBones[i].n || "";
    for (const grp of FP_BONE_GROUPS) {
      if (activeGroups.has(grp.id) && grp.test(bName)) {
        hideBoneIdx.add(i);
        break;
      }
    }
  }

  const hiddenParts = cfg.hiddenParts instanceof Set ? cfg.hiddenParts : new Set(cfg.hiddenParts || []);
  const visibleParts = cfg.visibleParts instanceof Set ? cfg.visibleParts : new Set(cfg.visibleParts || []);
  const threshold = Number.isFinite(cfg.weightThreshold) ? cfg.weightThreshold : 0.5;

  let headVerts = 0;
  let bodyVerts = 0;
  let headTris = 0;
  let bodyTris = 0;

  fittedRoot.traverse((obj) => {
    if (!obj.isSkinnedMesh || !obj.geometry) return;
    const geo = obj.geometry;
    const pos = geo.attributes.position;
    const si = geo.attributes.skinIndex;
    const sw = geo.attributes.skinWeight;
    if (!pos) return;
    const n = pos.count;
    const flags = new Float32Array(n);

    // Map each vertex to its material name via geometry groups (if multi-material mesh).
    const mats = [].concat(obj.material || []);
    const meshName = obj.name || "";
    const vertMat = new Int16Array(n).fill(0);
    if (Array.isArray(obj.material) && geo.groups?.length) {
      const idxAttr = geo.index;
      for (const g of geo.groups) {
        const end = Math.min(g.start + g.count, idxAttr ? idxAttr.count : n);
        for (let k = g.start; k < end; k++) {
          const vi = idxAttr ? idxAttr.getX(k) : k;
          if (vi < n) vertMat[vi] = g.materialIndex;
        }
      }
    }

    const matHideState = mats.map((m) => {
      const mName = m?.name || "";
      const combo = mName && mName !== meshName ? `${meshName} :: ${mName}` : (mName || meshName);
      if (visibleParts.has(combo) || visibleParts.has(meshName) || (mName && visibleParts.has(mName))) return -1;
      if (hiddenParts.has(combo) || hiddenParts.has(meshName) || (mName && hiddenParts.has(mName))) return 1;
      if (guessPartHiddenInFp(meshName) || guessPartHiddenInFp(mName)) return 1;
      return 0;
    });

    for (let v = 0; v < n; v++) {
      let hide = false;
      if (cfg.enabled) {
        const st = matHideState[vertMat[v]] ?? 0;
        if (st === 1) {
          hide = true;
        } else if (st === -1) {
          hide = false;
        } else if (cfg.splitByBoneWeights && si && sw) {
          let headW = 0;
          for (let c = 0; c < 4; c++) {
            const w = sw.getComponent(v, c);
            if (w > 0 && hideBoneIdx.has(si.getComponent(v, c))) headW += w;
          }
          if (headW >= threshold) {
            hide = true;
          } else if (cfg.neckCutOffsetCm !== 0 && headW > 0.15 && pos.getY(v) >= cutY) {
            hide = true;
          }
        }
      }
      flags[v] = hide ? 1.0 : 0.0;
      if (hide) headVerts++;
      else bodyVerts++;
    }

    geo.setAttribute("_VICEPEDS_FP_HIDE", new THREE.BufferAttribute(flags, 1));

    const idxAttr = geo.index;
    const triCount = Math.floor((idxAttr ? idxAttr.count : n) / 3);
    for (let t = 0; t < triCount; t++) {
      const a = idxAttr ? idxAttr.getX(t * 3) : t * 3;
      const b = idxAttr ? idxAttr.getX(t * 3 + 1) : t * 3 + 1;
      const c = idxAttr ? idxAttr.getX(t * 3 + 2) : t * 3 + 2;
      const score = (flags[a] || 0) + (flags[b] || 0) + (flags[c] || 0);
      if (score >= 2.0) headTris++;
      else bodyTris++;
    }
  });

  return {
    enabled: !!cfg.enabled && headTris > 0 && bodyTris > 0,
    fpLayer: FP_LAYERS.some((l) => l.id === cfg.fpLayer) ? cfg.fpLayer : "eyewear",
    eyeY: +eyeY.toFixed(4),
    eyeHeight: +eyeHeight.toFixed(4),
    eyeOffsetYCm: +(Number(cfg.eyeOffsetYCm) || 0).toFixed(2),
    eyeOffsetZCm: +(Number(cfg.eyeOffsetZCm) || 0).toFixed(2),
    neckCutOffsetCm: +(Number(cfg.neckCutOffsetCm) || 0).toFixed(2),
    headVerts,
    bodyVerts,
    headTris,
    bodyTris,
    hiddenBoneGroups: [...activeGroups],
    hiddenParts: [...hiddenParts],
    visibleParts: [...visibleParts],
  };
}
