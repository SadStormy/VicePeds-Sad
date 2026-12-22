// Checks Hand & Foot IK readjustment (palm grip centering, weapon sockets, foot/heel ground plane,
// height-scaled eyeline/aim roots) AND First-Person vertex-group / mesh-part hiding (_VICEPEDS_FP_HIDE).
import { readFileSync } from "node:fs";
import * as THREE from "three";
import { GLTFLoader } from "three/addons/loaders/GLTFLoader.js";
import { describeSource } from "../src/source.js";
import { autoMap } from "../src/bonemap.js";
import { fit } from "../src/fit.js";
import { TARGETS } from "../src/skeleton.js";
import {
  defaultFirstPersonConfig,
  guessPartHiddenInFp,
  listFirstPersonParts,
} from "../src/firstperson.js";

globalThis.self = globalThis;
let bad = 0;
const check = (ok, what) => (ok ? console.log("ok  ", what) : (bad++, console.log("FAIL", what)));

// 1. Part name heuristic for First-Person hiding.
for (const hideName of ["Head_Mesh", "Hair_Bangs", "Cap_Baseball", "Sunglasses_Lens", "Eyelash_Upper", "Beard_Stubble", "Teeth_Lower"]) {
  check(guessPartHiddenInFp(hideName), `guessPartHiddenInFp hides "${hideName}"`);
}
for (const keepName of ["Hoodie_Torso", "Sneakers_L", "Hands_Gloves", "Jeans_Pants", "Jacket_Sleeves"]) {
  check(!guessPartHiddenInFp(keepName), `guessPartHiddenInFp keeps "${keepName}" visible`);
}

// 2. Load blocky_mixamo.glb and test Hand & Foot IK anchors on both Male and Female skeletons.
const bytes = readFileSync(new URL("../test-assets/blocky_mixamo.glb", import.meta.url));
const gltf = await new GLTFLoader().parseAsync(bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.length), "");
const src = describeSource({ root: gltf.scene, animations: [], fileName: "blocky_ik_fp.glb", name: "blocky_ik_fp" });

for (const kind of ["male", "female"]) {
  const target = TARGETS[kind];
  const map = autoMap(src.info, target);
  const fpCfg = defaultFirstPersonConfig(src);
  const ikCfg = { handGripOffsetMm: [6, 0, -4], handScale: 1.0, footSoleOffsetCm: 0.0 };
  const fitted = fit(src, map, target, { firstPerson: fpCfg, ik: ikCfg });
  fitted.root.updateMatrixWorld(true);

  const worldOf = (name) => fitted.bones.get(name)?.getWorldPosition(new THREE.Vector3()) || null;

  // Hand grip & IK sockets must sit close to SKEL_*_Hand (within 15 cm) and carry the palm grip offset.
  for (const s of ["L", "R"]) {
    const hand = worldOf(`SKEL_${s}_Hand`);
    const ph = worldOf(`PH_${s}_Hand`);
    const wh = worldOf(`WH_${s}_Hand`);
    const ikh = worldOf(`IK_${s}_Hand`);
    check(hand && ph && wh && ikh, `${kind} ${s} hand grip sockets (PH/WH/IK_${s}_Hand) exist`);
    if (hand && ph && wh && ikh) {
      const dPh = hand.distanceTo(ph);
      const dWh = hand.distanceTo(wh);
      const dIk = hand.distanceTo(ikh);
      check(dPh > 0.02 && dPh < 0.16, `${kind} PH_${s}_Hand centered in palm (${(dPh * 100).toFixed(1)} cm from wrist)`);
      check(dWh > 0.02 && dWh < 0.16, `${kind} WH_${s}_Hand weapon socket centered in palm (${(dWh * 100).toFixed(1)} cm from wrist)`);
      // GTA VI male IK_*_Hand sits at the wrist (0 cm), while female IK_*_Hand sits at the palm grip center (same as PH_*_Hand).
      if (kind === "male") {
        check(dIk < 0.02, `${kind} IK_${s}_Hand tracks wrist pivot (${(dIk * 100).toFixed(2)} cm)`);
      } else {
        check(ikh.distanceTo(ph) < 0.005, `${kind} IK_${s}_Hand tracks female palm grip center (${(ikh.distanceTo(ph) * 100).toFixed(2)} cm from PH)`);
      }
    }
  }

  // Foot & Heel ground-plane IK helpers must be anchored right at ground Y = -1.0000 (within 1.5 cm).
  const gndL = worldOf("PH_L_GroundReference");
  const gndR = worldOf("PH_R_GroundReference");
  const ikFootL = worldOf("IK_L_Foot");
  const ikFootR = worldOf("IK_R_Foot");
  const heelL = worldOf("PH_L_Heel");
  check(
    gndL && Math.abs(gndL.y - -1.0) < 0.015 &&
      gndR && Math.abs(gndR.y - -1.0) < 0.015 &&
      ikFootL && Math.abs(ikFootL.y - -1.0) < 0.015 &&
      ikFootR && Math.abs(ikFootR.y - -1.0) < 0.015 &&
      heelL && Math.abs(heelL.y - -1.0) < 0.015,
    `${kind} foot/heel/ground IK helpers anchored at ground plane Y=-1.00 (gndL=${gndL?.y?.toFixed(4)}, ikL=${ikFootL?.y?.toFixed(4)}, heelL=${heelL?.y?.toFixed(4)})`,
  );

  // Verify Foot Sole offset shifts foot IK helpers cleanly.
  const fittedRaised = fit(src, map, target, { firstPerson: fpCfg, ik: { handGripOffsetMm: [0, 0, 0], handScale: 1.0, footSoleOffsetCm: 3.0 } });
  fittedRaised.root.updateMatrixWorld(true);
  const ikFootLRaised = fittedRaised.bones.get("IK_L_Foot").getWorldPosition(new THREE.Vector3());
  check(Math.abs(ikFootLRaised.y - ikFootL.y - 0.03) < 0.005, `${kind} footSoleOffsetCm=+3 cm shifts IK_L_Foot by +3.0 cm`);

  // Verify _VICEPEDS_FP_HIDE vertex attribute & head/body triangle split.
  const fpMeta = fitted.root.userData.characterswap.firstPerson;
  const fMesh = fitted.meshes[0];
  const fpAttr = fMesh.geometry.attributes._VICEPEDS_FP_HIDE;
  check(fpAttr && fpAttr.count === fMesh.geometry.attributes.position.count, `${kind} mesh carries _VICEPEDS_FP_HIDE per-vertex attribute`);
  check(
    fpMeta && fpMeta.enabled && fpMeta.headTris > 0 && fpMeta.bodyTris > 0 && fpMeta.eyeHeight > 1.2 && fpMeta.eyeHeight < 2.2,
    `${kind} First-Person split active (${fpMeta?.headTris} head tris, ${fpMeta?.bodyTris} body tris, eyeHeight=${fpMeta?.eyeHeight} m)`,
  );
}

// 3. Explicit mesh/material part override forces a custom body part hidden in First Person while keeping torso visible.
const target = TARGETS.male;
const map = autoMap(src.info, target);
const parts = listFirstPersonParts(src, defaultFirstPersonConfig(src));
check(parts.length >= 1, `listFirstPersonParts returned ${parts.length} part(s)`);

const allHiddenCfg = defaultFirstPersonConfig(src);
allHiddenCfg.hiddenParts.add(parts[0].key);
const fittedAllHidden = fit(src, map, target, { firstPerson: allHiddenCfg });
check(
  fittedAllHidden.firstPerson.headTris > 0 && fittedAllHidden.firstPerson.bodyTris === 0,
  "forcing a mesh part into hiddenParts tags all its triangles with _VICEPEDS_FP_HIDE=1",
);

const allVisibleCfg = defaultFirstPersonConfig(src);
allVisibleCfg.visibleParts.add(parts[0].key);
const fittedAllVisible = fit(src, map, target, { firstPerson: allVisibleCfg });
check(
  fittedAllVisible.firstPerson.headTris === 0 && fittedAllVisible.firstPerson.bodyTris > 0,
  "forcing a mesh part into visibleParts keeps all its triangles visible in First Person",
);

// 4. Verify finger-less rig falls back cleanly to forearm-based hand scale & grip centering.
const fingerlessMap = new Map([...map.entries()].filter(([k]) => !/^(L|R)\.(thumb|index|middle|ring|pinky)/.test(k)));
const fittedNoFingers = fit(src, fingerlessMap, TARGETS.male, { firstPerson: defaultFirstPersonConfig(src) });
fittedNoFingers.root.updateMatrixWorld(true);
const handNoF = fittedNoFingers.bones.get("SKEL_R_Hand").getWorldPosition(new THREE.Vector3());
const phNoF = fittedNoFingers.bones.get("PH_R_Hand").getWorldPosition(new THREE.Vector3());
const dNoF = handNoF.distanceTo(phNoF);
check(dNoF > 0.03 && dNoF < 0.14, `finger-less rig still centers PH_R_Hand cleanly (${(dNoF * 100).toFixed(1)} cm from wrist)`);

console.log(bad ? `${bad} failed` : "all good");
process.exit(bad ? 1 : 0);
