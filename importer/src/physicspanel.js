// VicePhysics & Cloth Panel (Simple Mode & Advanced Mode + 3D Cloth Vertex Paint HUD):
// - Simple Mode: Active Bone Cloth / Mesh Cloth / Spring Bone groups + direct Core Physics sliders
//   & anti-clip switches (NO hardcoded physics presets, NO Target GTA VI Physics Bone dropdown).
// - Advanced Mode: Full ViceCloth & Spring Bone parameter inspector with inline green Root->Tip Depth Curves,
//   Root/Excluded source bone lists (GTA VI bone slots are allocated 100% automatically & invisibly),
//   Mesh Cloth proxy reduction + interactive 3D Move/Fixed/Ignore Cloth Vertex Paint HUD, Tapered Colliders
//   (Outside / Inside), and Save / Load JSON profiles.
import {
  SIM_TYPES,
  CONNECTION_MODES,
  NORMAL_AXES,
  FREEZE_AXES,
  COLLIDER_MODES,
  SELF_COLLISION_MODES,
  COLLIDER_TYPES,
  COLLIDER_DRIVING_BONES,
  PAINT_ATTR,
  RUNTIME_ACTIVE_SLOT_BUDGET,
  makeViceClothGroup,
  makeBodyCollider,
  autoDetectViceClothGroups,
  autoBodyColliders,
  autoPaintClothMesh,
  buildClothProxyMesh,
  applySimpleClothControls,
  exportPhysicsProfileJson,
  importPhysicsProfileJson,
} from "./physics.js";
import { ClothPainter } from "./clothpaint.js";

const $ = (id) => document.getElementById(id);

const SIMPLE_DEFAULT_CONTROLS = {
  gravity: 5.0,
  damping: 0.06,
  stiffness: 0.18,
  inertia: 0.78,
  limitAngle: 55,
  wind: 0.80,
  autoColliders: true,
  useBackstop: true,
  useCohesion: true,
  useSelfCollision: false,
};

function renderDepthCurveSvg(svgEl, curve) {
  if (!svgEl) return;
  const use = !!curve?.useCurve;
  const s = Number.isFinite(Number(curve?.start)) ? Math.max(0, Math.min(2, Number(curve.start))) : 1.0;
  const e = Number.isFinite(Number(curve?.end)) ? Math.max(0, Math.min(2, Number(curve.end))) : 1.0;
  const y0 = 16 - (use ? Math.min(1, s * 0.5) : 0.5) * 14;
  const y1 = 16 - (use ? Math.min(1, e * 0.5) : 0.5) * 14;
  const stroke = use ? "#4ade80" : "#6b5f7a";
  svgEl.innerHTML = `<path d="M 2 ${y0.toFixed(1)} L 40 ${y1.toFixed(1)}" fill="none" stroke="${stroke}" stroke-width="2" stroke-linecap="round"/>`;
}

export function physicsPanel(ctx) {
  const panel = $("physPanel");
  const paintHud = $("clothPaintHud");
  let shown = false;
  let activeTab = "params"; // "params" | "setup" | "cols"
  let selectedCompIdx = 0;
  let selectedColIdx = -1;
  let windOn = false;
  let showCols = true;
  let showLinks = true;
  let simpleControls = { ...SIMPLE_DEFAULT_CONTROLS };

  const painter = new ClothPainter(ctx.viewer, {
    onChange(meshName, attrs) {
      ctx.setPaintMap(meshName, attrs);
      updatePaintStats();
      updateMeshStats();
    },
    onExit() {
      paintHud.classList.add("hidden");
      ctx.status("Exited Cloth Vertex Paint.");
    },
  });

  // Populate static selects once
  const fillSelect = (id, dict) => {
    const el = $(id);
    if (!el) return;
    el.replaceChildren(...Object.values(dict).map((v) => new Option(v.label, v.id)));
  };
  fillSelect("vcSimType", SIM_TYPES);
  fillSelect("vcConnMode", CONNECTION_MODES);
  fillSelect("vcNormalAxis", NORMAL_AXES);
  fillSelect("vcSpringFreeze", FREEZE_AXES);
  fillSelect("vcColMode", COLLIDER_MODES);
  fillSelect("vcSelfColMode", SELF_COLLISION_MODES);
  fillSelect("physColType", COLLIDER_TYPES);
  $("physColBone").replaceChildren(...COLLIDER_DRIVING_BONES.map((n) => new Option(n, n)));

  const currentMode = () => (ctx.mode?.() === "advanced" ? "advanced" : "simple");
  const getComps = () => ctx.components?.() || [];
  const getCols = () => ctx.colliders?.() || [];
  const getSelComp = () => {
    const comps = getComps();
    if (!comps.length) return null;
    if (selectedCompIdx < 0 || selectedCompIdx >= comps.length) selectedCompIdx = 0;
    return comps[selectedCompIdx];
  };

  function getMeshList() {
    const out = [];
    const seen = new Set();
    const root = ctx.fitted()?.root || ctx.source()?.root;
    root?.traverse?.((o) => {
      if ((o.isMesh || o.isSkinnedMesh) && o.geometry?.attributes?.position) {
        const name = o.name || `mesh_${out.length}`;
        if (!seen.has(name)) {
          seen.add(name);
          out.push({ name, mesh: o });
        }
      }
    });
    return out;
  }

  function findMeshByName(name) {
    return getMeshList().find((m) => m.name === name)?.mesh || null;
  }

  function updateOverlay() {
    const fitted = ctx.fitted();
    const cols = getCols();
    const selColId = selectedColIdx >= 0 && cols[selectedColIdx] ? cols[selectedColIdx].id : "";
    const links = ctx.constraints?.() || [];
    ctx.viewer.setPhysicsOverlay(fitted, cols, links, {
      showColliders: shown && showCols,
      showLinks: shown && showLinks,
      selectedColliderId: selColId,
    });
  }

  function commitComponents(nextComps, extraCols = null) {
    if (extraCols !== null) {
      ctx.applyAll({ components: nextComps, colliders: extraCols });
    } else {
      ctx.setComponents(nextComps);
    }
    refresh();
  }

  function updateSelectedComp(mutator) {
    const comps = getComps();
    const cur = getSelComp();
    if (!cur) return;
    const copy = structuredClone(cur);
    mutator(copy);
    const next = comps.map((c, i) => (i === selectedCompIdx ? copy : c));
    commitComponents(next);
  }

  // ---- Floating 3D Cloth Vertex Paint HUD ----
  function updatePaintStats() {
    const s = painter.stats();
    $("paintHudStats").textContent = `${s.move} Move · ${s.fixed} Fixed`;
  }

  function startPaintingForComponent(comp) {
    if (!comp || comp.simType !== "mesh_cloth") return;
    const meshes = getMeshList();
    if (!meshes.length) {
      ctx.status("Fit the character first to paint Mesh Cloth vertices.", true);
      return;
    }
    const meshName = comp.sourceMeshes[0] || meshes[0].name;
    const mesh = findMeshByName(meshName) || meshes[0].mesh;
    if (!mesh) return;
    let attrs = ctx.paintMaps?.()?.get(mesh.name || meshName);
    if (!attrs) {
      attrs = autoPaintClothMesh(mesh);
      ctx.setPaintMap(mesh.name || meshName, attrs);
    }
    painter.start(mesh, attrs, comp.params.reduction);
    paintHud.classList.remove("hidden");
    updatePaintStats();
    ctx.status(`Painting "${mesh.name || meshName}" — Left-drag to paint, Alt-drag or right-drag to orbit.`);
  }

  function stopPainting() {
    if (painter.active) painter.stop();
    paintHud.classList.add("hidden");
  }

  $("paintPointSize").oninput = () => {
    const v = Number($("paintPointSize").value);
    $("paintPointSizeVal").textContent = v.toFixed(3);
    painter.setSettings({ drawPointSize: v });
  };
  $("paintBrushSize").oninput = () => {
    const v = Number($("paintBrushSize").value);
    $("paintBrushSizeVal").textContent = v.toFixed(3);
    painter.setSettings({ brushSize: v });
  };
  $("paintShowShape").onchange = () => painter.setSettings({ showShape: $("paintShowShape").checked });
  $("paintBackface").onchange = () => painter.setSettings({ backfaceCulling: $("paintBackface").checked });
  $("paintZTest").onchange = () => painter.setSettings({ zTest: $("paintZTest").checked });

  const setPaintModeBtn = (attr) => {
    painter.setSettings({ paintAttr: attr });
    $("paintModeMove").classList.toggle("on", attr === PAINT_ATTR.MOVE);
    $("paintModeFixed").classList.toggle("on", attr === PAINT_ATTR.FIXED);
    $("paintModeIgnore").classList.toggle("on", attr === PAINT_ATTR.IGNORE);
  };
  $("paintModeMove").onclick = () => setPaintModeBtn(PAINT_ATTR.MOVE);
  $("paintModeFixed").onclick = () => setPaintModeBtn(PAINT_ATTR.FIXED);
  $("paintModeIgnore").onclick = () => setPaintModeBtn(PAINT_ATTR.IGNORE);
  $("paintAutoSeam").onclick = () => painter.autoSeam(0.22);
  $("paintUndo").onclick = () => {
    if (painter.undo()) updatePaintStats();
  };
  $("paintExit").onclick = () => stopPainting();

  // ---- Simple Mode rendering & wiring (preset-free, zero Target GTA VI bones) ----
  function syncSimpleControlLabels() {
    $("physSimpleGrav").value = String(simpleControls.gravity);
    $("physSimpleGravVal").textContent = simpleControls.gravity.toFixed(1);
    $("physSimpleDamp").value = String(simpleControls.damping);
    $("physSimpleDampVal").textContent = simpleControls.damping.toFixed(2);
    $("physSimpleStiff").value = String(simpleControls.stiffness);
    $("physSimpleStiffVal").textContent = simpleControls.stiffness.toFixed(2);
    $("physSimpleInertia").value = String(simpleControls.inertia);
    $("physSimpleInertiaVal").textContent = simpleControls.inertia.toFixed(2);
    $("physSimpleAngle").value = String(simpleControls.limitAngle);
    $("physSimpleAngleVal").textContent = `${Math.round(simpleControls.limitAngle)}°`;
    $("physSimpleWind").value = String(simpleControls.wind);
    $("physSimpleWindVal").textContent = simpleControls.wind.toFixed(2);
    $("physSimpleAutoCols").checked = !!simpleControls.autoColliders;
    $("physSimpleBackstop").checked = !!simpleControls.useBackstop;
    $("physSimpleCohesion").checked = !!simpleControls.useCohesion;
    $("physSimpleSelfCol").checked = !!simpleControls.useSelfCollision;
  }

  function applySimpleDials() {
    const nextComps = applySimpleClothControls(getComps(), simpleControls);
    const target = ctx.target();
    const fitted = ctx.fitted();
    const nextCols = simpleControls.autoColliders && nextComps.length && target
      ? (getCols().length ? getCols() : autoBodyColliders(target, fitted))
      : (simpleControls.autoColliders ? getCols() : []);
    commitComponents(nextComps, nextCols);
  }

  function renderSimpleMode() {
    const comps = getComps();
    const cols = getCols();
    const entries = ctx.entries?.() || [];
    const listEl = $("physSimpleCompList");
    $("physSimpleGroupCount").textContent = `${comps.length} group${comps.length === 1 ? "" : "s"}`;

    if (!comps.length) {
      listEl.innerHTML = `<p style="padding:4px 2px">No active simulation groups. Click <b>Auto-Detect Chains</b> or <b>+ Mesh Cloth</b> above.</p>`;
    } else {
      listEl.replaceChildren(...comps.map((c, idx) => {
        const row = document.createElement("div");
        row.className = "vccomp";
        const chk = document.createElement("input");
        chk.type = "checkbox";
        chk.checked = c.enabled !== false;
        chk.onchange = () => {
          const next = comps.map((x, i) => (i === idx ? { ...x, enabled: chk.checked } : x));
          commitComponents(next);
        };
        const nm = document.createElement("span");
        nm.className = "vcname";
        nm.textContent = c.name;
        const badge = document.createElement("span");
        badge.className = `vcbadge ${c.simType}`;
        badge.textContent = SIM_TYPES[c.simType]?.label || c.simType;

        row.append(chk, nm, badge);
        if (c.simType === "mesh_cloth") {
          const paintBtn = document.createElement("button");
          paintBtn.type = "button";
          paintBtn.textContent = "Paint";
          paintBtn.onclick = () => {
            selectedCompIdx = idx;
            startPaintingForComponent(c);
          };
          row.append(paintBtn);
        }
        const del = document.createElement("button");
        del.type = "button";
        del.textContent = "✕";
        del.title = "Remove group";
        del.onclick = () => {
          const next = comps.filter((_, i) => i !== idx);
          commitComponents(next);
        };
        row.append(del);
        return row;
      }));
    }

    syncSimpleControlLabels();
    const activeNodes = entries.length;
    $("physSimpleSummary").textContent = comps.length
      ? `${comps.filter((c) => c.enabled !== false).length} active group${comps.length === 1 ? "" : "s"} · ${activeNodes} auto-allocated GTA VI simulation nodes (${RUNTIME_ACTIVE_SLOT_BUDGET}-slot dynamic budget) · ${cols.length} tapered body colliders.`
      : "No dynamic cloth or spring groups active yet.";
  }

  $("physSimpleAuto").onclick = () => {
    const src = ctx.source();
    const target = ctx.target();
    if (!src || !target) return;
    const detected = autoDetectViceClothGroups(src, ctx.map(), target);
    const applied = applySimpleClothControls(detected, simpleControls);
    const cols = simpleControls.autoColliders ? autoBodyColliders(target, ctx.fitted()) : [];
    selectedCompIdx = 0;
    commitComponents(applied, cols);
    ctx.status(
      detected.length
        ? `Detected ${detected.length} ViceCloth & Spring Bone group${detected.length === 1 ? "" : "s"} with ${cols.length} tapered colliders.`
        : "No secondary bone chains found — use + Mesh Cloth to paint cloth directly on any mesh part.",
      false,
      detected.length > 0,
    );
  };

  function addNewGroup(simType) {
    const src = ctx.source();
    const target = ctx.target();
    const comps = getComps();
    const meshes = getMeshList();
    const countOfType = comps.filter((c) => c.simType === simType).length + 1;
    let group;
    if (simType === "mesh_cloth") {
      const meshName = meshes[0]?.name || "";
      group = makeViceClothGroup({
        name: `Mesh Cloth ${countOfType}`,
        simType: "mesh_cloth",
        region: "pelvis",
        sourceMeshes: meshName ? [meshName] : [],
      });
      if (meshName && meshes[0]?.mesh && !ctx.paintMaps?.()?.has(meshName)) {
        ctx.setPaintMap(meshName, autoPaintClothMesh(meshes[0].mesh));
      }
    } else if (simType === "spring_bone") {
      group = makeViceClothGroup({
        name: `Spring Bone ${countOfType}`,
        simType: "spring_bone",
        region: "chest",
      });
    } else {
      group = makeViceClothGroup({
        name: `Bone Cloth ${countOfType}`,
        simType: "bone_cloth",
        region: "head",
      });
    }
    const nextComps = [...comps, group];
    selectedCompIdx = nextComps.length - 1;
    const nextCols = !getCols().length && target ? autoBodyColliders(target, ctx.fitted()) : getCols();
    commitComponents(nextComps, nextCols);
    if (simType === "mesh_cloth" && meshes.length) {
      startPaintingForComponent(group);
    } else if (currentMode() === "advanced") {
      setTab("setup");
    }
    if (!src) return;
  }

  $("physSimpleAddMesh").onclick = () => addNewGroup("mesh_cloth");
  $("physSimpleOff").onclick = () => {
    stopPainting();
    selectedCompIdx = 0;
    selectedColIdx = -1;
    commitComponents([], []);
    ctx.status("Cleared all VicePhysics & Cloth groups.");
  };

  $("physSimpleResetDials").onclick = () => {
    simpleControls = { ...SIMPLE_DEFAULT_CONTROLS };
    applySimpleDials();
  };

  const bindSimpleRange = (id, key) => {
    $(id).oninput = () => {
      simpleControls[key] = Number($(id).value);
      syncSimpleControlLabels();
    };
    $(id).onchange = () => applySimpleDials();
  };
  bindSimpleRange("physSimpleGrav", "gravity");
  bindSimpleRange("physSimpleDamp", "damping");
  bindSimpleRange("physSimpleStiff", "stiffness");
  bindSimpleRange("physSimpleInertia", "inertia");
  bindSimpleRange("physSimpleAngle", "limitAngle");
  bindSimpleRange("physSimpleWind", "wind");

  const bindSimpleCheck = (id, key) => {
    $(id).onchange = () => {
      simpleControls[key] = $(id).checked;
      applySimpleDials();
    };
  };
  bindSimpleCheck("physSimpleAutoCols", "autoColliders");
  bindSimpleCheck("physSimpleBackstop", "useBackstop");
  bindSimpleCheck("physSimpleCohesion", "useCohesion");
  bindSimpleCheck("physSimpleSelfCol", "useSelfCollision");

  // ---- Advanced Mode: Tabs, Group Bar, Parameters, Setup/Paint & Tapered Colliders ----
  function setTab(tab) {
    activeTab = tab;
    $("physTabBtnParams").classList.toggle("on", tab === "params");
    $("physTabBtnSetup").classList.toggle("on", tab === "setup");
    $("physTabBtnCols").classList.toggle("on", tab === "cols");
    $("physTabParams").classList.toggle("hidden", tab !== "params");
    $("physTabSetup").classList.toggle("hidden", tab !== "setup");
    $("physTabCols").classList.toggle("hidden", tab !== "cols");
  }
  $("physTabBtnParams").onclick = () => setTab("params");
  $("physTabBtnSetup").onclick = () => setTab("setup");
  $("physTabBtnCols").onclick = () => setTab("cols");

  $("physCompSelect").onchange = () => {
    selectedCompIdx = Number($("physCompSelect").value) || 0;
    renderAdvanced();
  };
  $("physCompRemove").onclick = () => {
    const comps = getComps();
    if (!comps.length) return;
    stopPainting();
    const next = comps.filter((_, i) => i !== selectedCompIdx);
    selectedCompIdx = Math.max(0, Math.min(selectedCompIdx, next.length - 1));
    commitComponents(next);
  };

  $("physAddBoneCloth").onclick = () => addNewGroup("bone_cloth");
  $("physAddMeshCloth").onclick = () => addNewGroup("mesh_cloth");
  $("physAddSpringBone").onclick = () => addNewGroup("spring_bone");
  $("physAuto").onclick = () => $("physSimpleAuto").click();

  $("physExportJson").onclick = () => {
    const json = exportPhysicsProfileJson({
      mode: currentMode(),
      components: getComps(),
      entries: ctx.entries?.() || [],
      colliders: getCols(),
      boneConstraints: ctx.constraints?.() || [],
    });
    const blob = new Blob([json], { type: "application/json" });
    const a = document.createElement("a");
    const stem = (ctx.source()?.name || "character").replace(/[^A-Za-z0-9_-]+/g, "_").toLowerCase();
    a.href = URL.createObjectURL(blob);
    a.download = `${stem}_vicephysics.json`;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 5000);
    ctx.status(`Saved ${stem}_vicephysics.json (${getComps().length} groups, ${getCols().length} colliders).`, false, true);
  };
  $("physImportJson").onclick = () => $("physJsonInput").click();
  $("physJsonInput").onchange = async () => {
    const file = $("physJsonInput").files[0];
    $("physJsonInput").value = "";
    if (!file) return;
    try {
      const text = await file.text();
      const imported = importPhysicsProfileJson(text, ctx.source(), ctx.target());
      selectedCompIdx = 0;
      selectedColIdx = -1;
      ctx.applyAll({
        mode: imported.mode,
        components: imported.components,
        colliders: imported.colliders,
      });
      refresh();
      ctx.status(`Loaded ${file.name}: ${imported.components.length} groups, ${imported.colliders.length} colliders.`, false, true);
    } catch (e) {
      ctx.status(`Could not load physics JSON: ${e.message}`, true);
    }
  };

  // Helper to bind a DepthCurve control row (slider + green SVG + C button + Root/Tip box)
  const curveBindings = [];
  function bindCurve(prefix, getter, fmt = (v) => v.toFixed(2)) {
    const valEl = $(prefix);
    const txtEl = $(`${prefix}Val`);
    const svgEl = $(`${prefix}Svg`);
    const btnEl = $(`${prefix}Curve`);
    const boxEl = $(`${prefix}CurveBox`);
    const sEl = $(`${prefix}Start`);
    const eEl = $(`${prefix}End`);

    const sync = (comp) => {
      const c = getter(comp);
      if (!c) return;
      valEl.value = String(c.value);
      txtEl.textContent = fmt(c.value);
      sEl.value = String(c.start);
      eEl.value = String(c.end);
      btnEl.classList.toggle("on", !!c.useCurve);
      renderDepthCurveSvg(svgEl, c);
    };
    valEl.oninput = () => {
      txtEl.textContent = fmt(Number(valEl.value));
    };
    valEl.onchange = () => updateSelectedComp((comp) => { getter(comp).value = Number(valEl.value); });
    btnEl.onclick = () => {
      const cur = getSelComp();
      if (!cur) return;
      const opening = boxEl.classList.contains("hidden");
      boxEl.classList.toggle("hidden", !opening);
      if (opening && !getter(cur).useCurve) {
        updateSelectedComp((comp) => { getter(comp).useCurve = true; });
      }
    };
    btnEl.ondblclick = () => updateSelectedComp((comp) => {
      const c = getter(comp);
      c.useCurve = !c.useCurve;
    });
    sEl.onchange = () => updateSelectedComp((comp) => {
      const c = getter(comp);
      c.useCurve = true;
      c.start = Number(sEl.value);
    });
    eEl.onchange = () => updateSelectedComp((comp) => {
      const c = getter(comp);
      c.useCurve = true;
      c.end = Number(eEl.value);
    });
    curveBindings.push(sync);
  }

  bindCurve("vcDamping", (c) => c.params.force.damping, (v) => v.toFixed(3));
  bindCurve("vcAngRestStiff", (c) => c.params.angleRestoration.stiffness, (v) => v.toFixed(2));
  bindCurve("vcAngLimDeg", (c) => c.params.angleLimit.limitAngle, (v) => `${Math.round(v)}°`);
  bindCurve("vcDistStiff", (c) => c.params.shapeRestoration.distanceStiffness, (v) => v.toFixed(2));
  bindCurve("vcMaxDist", (c) => c.params.motionBounds.maxDistance, (v) => v.toFixed(2));
  bindCurve("vcBackstopOff", (c) => c.params.motionBounds.backstopOffset, (v) => v.toFixed(3));
  bindCurve("vcColRad", (c) => c.params.colliderCollision.radius, (v) => v.toFixed(3));
  bindCurve("vcSelfThick", (c) => c.params.selfCollision.surfaceThickness, (v) => v.toFixed(3));

  // Helper to bind plain numeric range sliders on the active component
  const paramSyncs = [];
  function bindParamRange(id, getter, setter, fmt = (v) => v.toFixed(2)) {
    const el = $(id);
    const valEl = $(`${id}Val`);
    el.oninput = () => {
      if (valEl) valEl.textContent = fmt(Number(el.value));
    };
    el.onchange = () => updateSelectedComp((comp) => setter(comp, Number(el.value)));
    paramSyncs.push((comp) => {
      const v = getter(comp);
      el.value = String(v);
      if (valEl) valEl.textContent = fmt(v);
    });
  }

  function bindParamCheck(id, getter, setter) {
    const el = $(id);
    el.onchange = () => updateSelectedComp((comp) => setter(comp, el.checked));
    paramSyncs.push((comp) => { el.checked = !!getter(comp); });
  }

  function bindParamSelect(id, getter, setter) {
    const el = $(id);
    el.onchange = () => updateSelectedComp((comp) => setter(comp, el.value));
    paramSyncs.push((comp) => { el.value = String(getter(comp)); });
  }

  // Force
  bindParamRange("vcGravity", (c) => c.params.force.gravity, (c, v) => (c.params.force.gravity = v), (v) => v.toFixed(1));
  bindParamRange("vcGravFalloff", (c) => c.params.force.gravityFalloff, (c, v) => (c.params.force.gravityFalloff = v));
  ["X", "Y", "Z"].forEach((axis, i) => {
    const el = $(`vcGravDir${axis}`);
    el.onchange = () => updateSelectedComp((c) => { c.params.force.gravityDirection[i] = Number(el.value) || 0; });
    paramSyncs.push((c) => { el.value = String(c.params.force.gravityDirection[i] ?? 0); });
  });

  // Wind
  bindParamRange("vcWindInf", (c) => c.params.wind.influence, (c, v) => (c.params.wind.influence = v));
  bindParamRange("vcWindFreq", (c) => c.params.wind.frequency, (c, v) => (c.params.wind.frequency = v));
  bindParamRange("vcWindTurb", (c) => c.params.wind.turbulence, (c, v) => (c.params.wind.turbulence = v));
  bindParamRange("vcWindBlend", (c) => c.params.wind.blend, (c, v) => (c.params.wind.blend = v));
  bindParamRange("vcWindSync", (c) => c.params.wind.synchronization, (c, v) => (c.params.wind.synchronization = v));
  bindParamRange("vcWindDepth", (c) => c.params.wind.depthWeight, (c, v) => (c.params.wind.depthWeight = v));
  bindParamRange("vcWindMove", (c) => c.params.wind.movingWind, (c, v) => (c.params.wind.movingWind = v), (v) => v.toFixed(1));

  // Angle Restoration & Angle Limit
  bindParamCheck("vcAngRestOn", (c) => c.params.angleRestoration.enabled, (c, v) => (c.params.angleRestoration.enabled = v));
  bindParamRange("vcAngRestVelAtt", (c) => c.params.angleRestoration.velocityAttenuation, (c, v) => (c.params.angleRestoration.velocityAttenuation = v));
  bindParamRange("vcAngRestGravFall", (c) => c.params.angleRestoration.gravityFalloff, (c, v) => (c.params.angleRestoration.gravityFalloff = v));
  bindParamCheck("vcAngLimOn", (c) => c.params.angleLimit.enabled, (c, v) => (c.params.angleLimit.enabled = v));
  bindParamRange("vcAngLimStiff", (c) => c.params.angleLimit.stiffness, (c, v) => (c.params.angleLimit.stiffness = v));

  // Shape Restoration
  bindParamRange("vcTetherComp", (c) => c.params.shapeRestoration.tetherCompression, (c, v) => (c.params.shapeRestoration.tetherCompression = v));
  bindParamRange("vcTriBend", (c) => c.params.shapeRestoration.triangleBendingStiffness, (c, v) => (c.params.shapeRestoration.triangleBendingStiffness = v));

  // Inertia & Centrifugal
  bindParamRange("vcMoveInertia", (c) => c.params.inertia.movementInertia, (c, v) => (c.params.inertia.movementInertia = v));
  bindParamRange("vcRotInertia", (c) => c.params.inertia.rotationInertia, (c, v) => (c.params.inertia.rotationInertia = v));
  bindParamRange("vcDepthInertia", (c) => c.params.inertia.depthInertia, (c, v) => (c.params.inertia.depthInertia = v));
  bindParamRange("vcCentrifugal", (c) => c.params.inertia.centrifugalAcceleration, (c, v) => (c.params.inertia.centrifugalAcceleration = v));
  bindParamRange("vcTeleportDist", (c) => c.params.inertia.teleportDistance, (c, v) => (c.params.inertia.teleportDistance = v));
  bindParamCheck("vcUseMoveLim", (c) => c.params.inertia.useMovementSpeedLimit, (c, v) => (c.params.inertia.useMovementSpeedLimit = v));
  bindParamRange("vcMoveLim", (c) => c.params.inertia.movementSpeedLimit, (c, v) => (c.params.inertia.movementSpeedLimit = v), (v) => v.toFixed(1));
  bindParamCheck("vcUseRotLim", (c) => c.params.inertia.useRotationSpeedLimit, (c, v) => (c.params.inertia.useRotationSpeedLimit = v));
  bindParamRange("vcRotLim", (c) => c.params.inertia.rotationSpeedLimit, (c, v) => (c.params.inertia.rotationSpeedLimit = v), (v) => `${Math.round(v)}°`);
  bindParamCheck("vcUsePartLim", (c) => c.params.inertia.useParticleSpeedLimit, (c, v) => (c.params.inertia.useParticleSpeedLimit = v));
  bindParamRange("vcPartLim", (c) => c.params.inertia.particleSpeedLimit, (c, v) => (c.params.inertia.particleSpeedLimit = v), (v) => v.toFixed(1));

  // Motion Bounds & Backstop
  bindParamCheck("vcUseMaxDist", (c) => c.params.motionBounds.useMaxDistance, (c, v) => (c.params.motionBounds.useMaxDistance = v));
  bindParamCheck("vcUseBackstop", (c) => c.params.motionBounds.useBackstop, (c, v) => (c.params.motionBounds.useBackstop = v));
  bindParamRange("vcBackstopRad", (c) => c.params.motionBounds.backstopRadius, (c, v) => (c.params.motionBounds.backstopRadius = v));
  bindParamRange("vcMotionStiff", (c) => c.params.motionBounds.stiffness, (c, v) => (c.params.motionBounds.stiffness = v));

  // Spring Bone Dynamics
  bindParamCheck("vcSpringOn", (c) => c.params.springBone.useSpring, (c, v) => (c.params.springBone.useSpring = v));
  bindParamRange("vcSpringElast", (c) => c.params.springBone.elasticity, (c, v) => (c.params.springBone.elasticity = v));
  bindParamRange("vcSpringStiff", (c) => c.params.springBone.stiffness, (c, v) => (c.params.springBone.stiffness = v));
  bindParamRange("vcSpringInert", (c) => c.params.springBone.inert, (c, v) => (c.params.springBone.inert = v));
  bindParamRange("vcSpringPower", (c) => c.params.springBone.springPower, (c, v) => (c.params.springBone.springPower = v), (v) => v.toFixed(3));
  bindParamRange("vcSpringLimDist", (c) => c.params.springBone.limitDistance, (c, v) => (c.params.springBone.limitDistance = v));
  bindParamRange("vcSpringNormRat", (c) => c.params.springBone.normalLimitRatio, (c, v) => (c.params.springBone.normalLimitRatio = v));
  bindParamRange("vcSpringNoise", (c) => c.params.springBone.springNoise, (c, v) => (c.params.springBone.springNoise = v));
  bindParamRange("vcSpringEndLen", (c) => c.params.springBone.endLength, (c, v) => (c.params.springBone.endLength = v));
  bindParamSelect("vcSpringFreeze", (c) => c.params.springBone.freezeAxis, (c, v) => (c.params.springBone.freezeAxis = v));

  // Collider & Self Collision
  bindParamSelect("vcColMode", (c) => c.params.colliderCollision.mode, (c, v) => (c.params.colliderCollision.mode = v));
  bindParamRange("vcColFriction", (c) => c.params.colliderCollision.friction, (c, v) => (c.params.colliderCollision.friction = v));
  bindParamSelect("vcSelfColMode", (c) => c.params.selfCollision.mode, (c, v) => (c.params.selfCollision.mode = v));
  bindParamRange("vcSelfMass", (c) => c.params.selfCollision.clothMass, (c, v) => (c.params.selfCollision.clothMass = v));

  // Setup / Paint Tab bindings
  $("vcName").onchange = () => updateSelectedComp((c) => { c.name = $("vcName").value.trim() || c.name; });
  bindParamCheck("vcEnabled", (c) => c.enabled !== false, (c, v) => (c.enabled = v));
  $("vcSimType").onchange = () => updateSelectedComp((c) => {
    const t = $("vcSimType").value;
    c.simType = t;
    c.params.simType = t;
    c.params.springBone.useSpring = t === "spring_bone";
    if (t === "mesh_cloth" && !c.sourceMeshes.length) {
      const m = getMeshList()[0];
      if (m) c.sourceMeshes = [m.name];
    }
  });
  bindParamSelect("vcNormalAxis", (c) => c.params.normalAxis, (c, v) => (c.params.normalAxis = v));
  bindParamRange("vcAnimPoseRatio", (c) => c.params.animationPoseRatio, (c, v) => (c.params.animationPoseRatio = v));
  bindParamRange("vcBlendWeight", (c) => c.params.blendWeight, (c, v) => (c.params.blendWeight = v));
  bindParamSelect("vcConnMode", (c) => c.params.connectionMode, (c, v) => (c.params.connectionMode = v));
  bindParamRange("vcRotInterp", (c) => c.params.rotationalInterpolation, (c, v) => (c.params.rotationalInterpolation = v));
  bindParamRange("vcRootRot", (c) => c.params.rootRotation, (c, v) => (c.params.rootRotation = v));

  $("vcAddRootBtn").onclick = () => {
    const boneName = $("vcAddRootPick").value;
    if (!boneName) return;
    updateSelectedComp((c) => {
      if (!c.rootBones.includes(boneName)) c.rootBones.push(boneName);
    });
  };
  $("vcAddExclBtn").onclick = () => {
    const boneName = $("vcAddExclPick").value;
    if (!boneName) return;
    updateSelectedComp((c) => {
      if (!c.excludedBones.includes(boneName)) c.excludedBones.push(boneName);
    });
  };

  // Mesh Cloth setup bindings
  $("vcMeshPick").onchange = () => updateSelectedComp((c) => {
    const name = $("vcMeshPick").value;
    c.sourceMeshes = name ? [name] : [];
  });
  bindParamRange("vcRedSimple", (c) => c.params.reduction.simpleDistance, (c, v) => {
    c.params.reduction.simpleDistance = v;
    painter.setSettings({ reduction: c.params.reduction });
  }, (v) => `${(v * 100).toFixed(1)} cm`);
  bindParamRange("vcRedShape", (c) => c.params.reduction.shapeDistance, (c, v) => {
    c.params.reduction.shapeDistance = v;
    painter.setSettings({ reduction: c.params.reduction });
  }, (v) => `${(v * 100).toFixed(1)} cm`);
  bindParamRange("vcRedMaxNodes", (c) => c.params.reduction.maxProxyNodes, (c, v) => {
    c.params.reduction.maxProxyNodes = Math.round(v);
    painter.setSettings({ reduction: c.params.reduction });
  }, (v) => `${Math.round(v)}`);
  bindParamSelect("vcPaintMode", (c) => c.params.paintMode, (c, v) => (c.params.paintMode = v));

  $("vcAutoPaintBtn").onclick = () => {
    const comp = getSelComp();
    const meshName = comp?.sourceMeshes?.[0] || $("vcMeshPick").value;
    const mesh = findMeshByName(meshName);
    if (!mesh) return ctx.status("Pick a source mesh first.", true);
    const attrs = autoPaintClothMesh(mesh, { fixedTopFraction: 0.22 });
    ctx.setPaintMap(mesh.name || meshName, attrs);
    if (painter.active && painter.mesh === mesh) painter.autoSeam(0.22);
    updateMeshStats();
    ctx.status(`Auto-painted top seam Fixed (red) and hanging cloth Move (green) on "${meshName}".`, false, true);
  };
  $("vcPaintMapBtn").onclick = () => $("vcPaintMapInput").click();
  $("vcPaintMapInput").onchange = () => {
    const file = $("vcPaintMapInput").files[0];
    $("vcPaintMapInput").value = "";
    const comp = getSelComp();
    const meshName = comp?.sourceMeshes?.[0] || $("vcMeshPick").value;
    const mesh = findMeshByName(meshName);
    if (!file || !mesh) return;
    const url = URL.createObjectURL(file);
    const img = new Image();
    img.onload = () => {
      URL.revokeObjectURL(url);
      if (!painter.active || painter.mesh !== mesh) startPaintingForComponent(comp);
      painter.applyPaintMapImage(img);
      updatePaintStats();
      updateMeshStats();
      ctx.status(`Applied Paint Map PNG "${file.name}" to "${meshName}".`, false, true);
    };
    img.src = url;
  };
  $("vcStartPaintBtn").onclick = () => {
    const comp = getSelComp();
    if (!comp) return;
    if (painter.active) stopPainting();
    else startPaintingForComponent(comp);
  };

  function updateMeshStats() {
    const comp = getSelComp();
    if (!comp || comp.simType !== "mesh_cloth") {
      $("vcMeshStats").textContent = "";
      return;
    }
    const meshName = comp.sourceMeshes[0];
    const mesh = findMeshByName(meshName);
    if (!mesh) {
      $("vcMeshStats").textContent = "Select a mesh part above to generate a ViceCloth proxy mesh.";
      return;
    }
    const attrs = ctx.paintMaps?.()?.get(mesh.name || meshName) || autoPaintClothMesh(mesh);
    const proxy = buildClothProxyMesh(mesh, attrs, comp.params.reduction, ctx.fitted());
    $("vcMeshStats").textContent = proxy
      ? `Proxy Mesh: ${proxy.moveCount} Move + ${proxy.fixedCount} Fixed nodes · ${proxy.distanceEdges.length} links · ${proxy.bendingTriangles.length} bending folds.`
      : "No Move/Fixed vertices painted yet.";
  }

  function renderSetupTab(comp) {
    const src = ctx.source();
    const mappedSet = new Set(ctx.map()?.values?.() || []);
    const boneOpts = (src?.info || [])
      .filter((b, idx) => !mappedSet.has(idx))
      .map((b) => new Option("  ".repeat(Math.min(b.depth, 6)) + b.name, b.name));
    if (!boneOpts.length && src?.info?.length) {
      src.info.forEach((b) => boneOpts.push(new Option(b.name, b.name)));
    }
    $("vcAddRootPick").replaceChildren(new Option("— pick source root bone —", ""), ...boneOpts);
    $("vcAddExclPick").replaceChildren(new Option("— pick bone to exclude —", ""), ...(src?.info || []).map((b) => new Option(b.name, b.name)));

    const meshes = getMeshList();
    $("vcMeshPick").replaceChildren(
      ...(meshes.length ? meshes.map((m) => new Option(m.name, m.name)) : [new Option("— no meshes —", "")]),
    );

    if (!comp) return;
    $("vcName").value = comp.name;
    $("vcSimType").value = comp.simType;
    const isMesh = comp.simType === "mesh_cloth";
    $("vcBoneSetupBox").classList.toggle("hidden", isMesh);
    $("vcMeshSetupBox").classList.toggle("hidden", !isMesh);
    $("vcSpringAcc").open = comp.simType === "spring_bone";

    if (isMesh) {
      if (comp.sourceMeshes[0]) $("vcMeshPick").value = comp.sourceMeshes[0];
      updateMeshStats();
    } else {
      const renderChips = (el, list, isExcl) => {
        if (!list.length) {
          el.innerHTML = `<span style="font-size:10px;color:var(--dim);padding:2px 4px">${isExcl ? "None excluded" : "Add root bones below"}</span>`;
          return;
        }
        el.replaceChildren(...list.map((bName) => {
          const chip = document.createElement("span");
          chip.className = "vcchip" + (isExcl ? " excl" : "");
          chip.textContent = bName;
          const rm = document.createElement("button");
          rm.type = "button";
          rm.textContent = "×";
          rm.onclick = () => updateSelectedComp((c) => {
            if (isExcl) c.excludedBones = c.excludedBones.filter((x) => x !== bName);
            else c.rootBones = c.rootBones.filter((x) => x !== bName);
          });
          chip.append(rm);
          return chip;
        }));
      };
      renderChips($("vcRootBoneList"), comp.rootBones || [], false);
      renderChips($("vcExclBoneList"), comp.excludedBones || [], true);
    }
  }

  // ---- Colliders Tab (Tapered Capsules + Outside/Inside) ----
  function renderCollidersTab() {
    const cols = getCols();
    const listEl = $("physColList");
    if (!cols.length) {
      listEl.innerHTML = `<p style="padding:4px 2px">No body colliders. Click <b>Auto Body Colliders</b> to add Head, Chest, Tapered Thighs, Arms &amp; Floor.</p>`;
    } else {
      listEl.replaceChildren(...cols.map((c, idx) => {
        const b = document.createElement("button");
        b.type = "button";
        b.className = "part" + (idx === selectedColIdx ? " sel" : "");
        const boundLabel = (c.bound === "inside" || c.limitOuter) ? "Inside" : "Outside";
        const rTxt = c.type === "capsule" && Math.abs((c.radiusEnd ?? c.radius) - c.radius) > 1e-4
          ? `${(c.radius * 100).toFixed(1)}→${((c.radiusEnd ?? c.radius) * 100).toFixed(1)} cm`
          : `${(c.radius * 100).toFixed(1)} cm`;
        b.innerHTML = `<div class="text"><b>${c.name || c.type}</b><small>${COLLIDER_TYPES[c.type]?.label || c.type} · ${c.bone} · ${rTxt} · ${boundLabel}</small></div>`;
        b.onclick = () => {
          selectedColIdx = idx;
          renderCollidersTab();
          updateOverlay();
        };
        return b;
      }));
    }

    const col = selectedColIdx >= 0 ? cols[selectedColIdx] : null;
    $("physColEdit").classList.toggle("hidden", !col);
    if (!col) return;
    $("physColName").textContent = col.name || col.type;
    $("physColType").value = col.type;
    $("physColBone").value = COLLIDER_DRIVING_BONES.includes(col.bone) ? col.bone : "SKEL_Spine3";
    $("physColBound").value = (col.bound === "inside" || col.limitOuter) ? "inside" : "outside";
    $("physColRadius").value = String(+(col.radius * 100).toFixed(1));
    $("physColRadiusVal").textContent = `${(col.radius * 100).toFixed(1)} cm`;
    const rEnd = Number.isFinite(col.radiusEnd) ? col.radiusEnd : col.radius;
    $("physColRadiusEnd").value = String(+(rEnd * 100).toFixed(1));
    $("physColRadiusEndVal").textContent = `${(rEnd * 100).toFixed(1)} cm`;
    $("physColLen").value = String(Math.round((col.length || 0) * 100));
    $("physColLenVal").textContent = `${Math.round((col.length || 0) * 100)} cm`;
    const off = col.offset || [0, 0, 0];
    $("physColOffX").value = String(+(off[0] * 100).toFixed(1));
    $("physColOffXVal").textContent = `${(off[0] * 100).toFixed(1)} cm`;
    $("physColOffY").value = String(+(off[1] * 100).toFixed(1));
    $("physColOffYVal").textContent = `${(off[1] * 100).toFixed(1)} cm`;
    $("physColOffZ").value = String(+(off[2] * 100).toFixed(1));
    $("physColOffZVal").textContent = `${(off[2] * 100).toFixed(1)} cm`;
  }

  const updateSelectedCol = (fn) => {
    const cols = getCols();
    if (selectedColIdx < 0 || selectedColIdx >= cols.length) return;
    const copy = structuredClone(cols[selectedColIdx]);
    fn(copy);
    const next = cols.map((c, i) => (i === selectedColIdx ? makeBodyCollider(copy) : c));
    ctx.setColliders(next);
    renderCollidersTab();
    updateOverlay();
  };

  $("physAutoCols").onclick = () => {
    const target = ctx.target();
    if (!target) return;
    const cols = autoBodyColliders(target, ctx.fitted());
    selectedColIdx = cols.length ? 0 : -1;
    ctx.setColliders(cols);
    renderCollidersTab();
    updateOverlay();
    ctx.status(`Generated ${cols.length} tapered VicePhysics body colliders.`, false, true);
  };
  $("physAddCol").onclick = () => {
    const cols = [...getCols(), makeBodyCollider({ type: "capsule", name: "Tapered Capsule", bone: "SKEL_L_Thigh", radius: 0.09, radiusEnd: 0.07, length: 0.28 })];
    selectedColIdx = cols.length - 1;
    ctx.setColliders(cols);
    renderCollidersTab();
    updateOverlay();
  };
  $("physClearCols").onclick = () => {
    selectedColIdx = -1;
    ctx.setColliders([]);
    renderCollidersTab();
    updateOverlay();
  };
  $("physColRemove").onclick = () => {
    const cols = getCols().filter((_, i) => i !== selectedColIdx);
    selectedColIdx = Math.min(selectedColIdx, cols.length - 1);
    ctx.setColliders(cols);
    renderCollidersTab();
    updateOverlay();
  };
  $("physColType").onchange = () => updateSelectedCol((c) => { c.type = $("physColType").value; });
  $("physColBone").onchange = () => updateSelectedCol((c) => { c.bone = $("physColBone").value; });
  $("physColBound").onchange = () => updateSelectedCol((c) => {
    c.bound = $("physColBound").value === "inside" ? "inside" : "outside";
    c.limitOuter = c.bound === "inside";
  });
  const bindColRange = (id, fmt, apply) => {
    $(id).oninput = () => { $(`${id}Val`).textContent = fmt(Number($(id).value)); };
    $(id).onchange = () => updateSelectedCol((c) => apply(c, Number($(id).value)));
  };
  bindColRange("physColRadius", (v) => `${v.toFixed(1)} cm`, (c, v) => { c.radius = v * 0.01; });
  bindColRange("physColRadiusEnd", (v) => `${v.toFixed(1)} cm`, (c, v) => { c.radiusEnd = v * 0.01; });
  bindColRange("physColLen", (v) => `${Math.round(v)} cm`, (c, v) => { c.length = v * 0.01; });
  bindColRange("physColOffX", (v) => `${v.toFixed(1)} cm`, (c, v) => { c.offset[0] = v * 0.01; });
  bindColRange("physColOffY", (v) => `${v.toFixed(1)} cm`, (c, v) => { c.offset[1] = v * 0.01; });
  bindColRange("physColOffZ", (v) => `${v.toFixed(1)} cm`, (c, v) => { c.offset[2] = v * 0.01; });

  function renderAdvanced() {
    const comps = getComps();
    $("physCompSelect").replaceChildren(
      ...(comps.length
        ? comps.map((c, i) => new Option(`${c.enabled === false ? "○ " : "● "}${c.name} (${SIM_TYPES[c.simType]?.label || c.simType})`, String(i)))
        : [new Option("— no simulation groups —", "")]),
    );
    const cur = getSelComp();
    if (cur) $("physCompSelect").value = String(selectedCompIdx);
    $("physCompRemove").disabled = !cur;
    $("physNoCompHint").classList.toggle("hidden", !!cur);
    $("physParamsWrap").classList.toggle("hidden", !cur);

    if (cur) {
      for (const sync of paramSyncs) sync(cur);
      for (const sync of curveBindings) sync(cur);
      renderSetupTab(cur);
    }
    renderCollidersTab();
  }

  function renderModeView() {
    const mode = currentMode();
    $("physModeSimple").classList.toggle("on", mode === "simple");
    $("physModeAdvanced").classList.toggle("on", mode === "advanced");
    $("physSimpleView").classList.toggle("hidden", mode !== "simple");
    $("physAdvView").classList.toggle("hidden", mode !== "advanced");
  }

  $("physModeSimple").onclick = () => {
    ctx.setMode("simple");
    renderModeView();
    renderSimpleMode();
    ctx.status("Switched to Simple VicePhysics Mode.");
  };
  $("physModeAdvanced").onclick = () => {
    ctx.setMode("advanced");
    renderModeView();
    renderAdvanced();
    ctx.status("Switched to Advanced ViceCloth & Spring Bone Inspector.");
  };

  // Overlay & preview controls
  $("physShowCols").onchange = () => { showCols = $("physShowCols").checked; updateOverlay(); };
  $("physShowLinks").onchange = () => { showLinks = $("physShowLinks").checked; updateOverlay(); };
  $("physShake").onclick = () => ctx.shake();
  $("physWind").onclick = () => {
    windOn = !windOn;
    $("physWind").classList.toggle("on", windOn);
    ctx.setWind(windOn);
  };
  $("physResetPose").onclick = () => ctx.resetPose();
  $("physClose").onclick = () => close();
  $("physDone").onclick = () => close();

  function refresh() {
    const comps = getComps();
    const entries = ctx.entries?.() || [];
    $("physCount").textContent = `${comps.length} grp · ${entries.length} nodes`;
    renderModeView();
    if (currentMode() === "simple") renderSimpleMode();
    else renderAdvanced();
    updateOverlay();
  }

  function open() {
    if (!ctx.source()) return;
    if (ctx.before && ctx.before() === false) return;
    shown = true;
    panel.classList.remove("hidden");
    $("physBtn").classList.add("on");
    refresh();
  }

  function close() {
    if (!shown) return;
    stopPainting();
    shown = false;
    panel.classList.add("hidden");
    $("physBtn").classList.remove("on");
    if (windOn) {
      windOn = false;
      $("physWind").classList.remove("on");
      ctx.setWind(false);
    }
    ctx.viewer.setPhysicsOverlay(null, [], [], { showColliders: false, showLinks: false });
    ctx.closed?.();
  }

  function forget() {
    stopPainting();
    selectedCompIdx = 0;
    selectedColIdx = -1;
    if (shown) close();
  }

  return {
    get shown() { return shown; },
    get painting() { return painter.active; },
    open,
    close,
    refresh,
    forget,
    stopPainting,
  };
}
