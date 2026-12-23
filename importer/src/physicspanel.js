// The Physics & Joints panel: unlimited dynamic bone mapping (hair, breasts, skirt, coat,
// ears, tail, accessories), KawaiiPhysics joint angle constraints (Ball/Cone, Elliptical, Hinge,
// Planar), anatomical Body Colliders (Sphere/Capsule/Box/Planar), XPBD Bone-to-Bone Cloth/Hair
// Links, live 3D wireframe overlay, L<->R mirroring, and Shake/Wind preview.
import {
  RUNTIME_ACTIVE_SLOT_BUDGET,
  PHYSICS_PRESETS,
  JOINT_TYPES,
  COLLIDER_TYPES,
  XPBD_COMPLIANCE,
  COLLIDER_DRIVING_BONES,
  availablePhysicsSlots,
  autoPhysics,
  autoBodyColliders,
  autoBoneConstraints,
  makeBodyCollider,
  linkPhysicsChains,
  makePhysicsEntry,
  mirrorPhysicsEntry,
} from "./physics.js";

const $ = (id) => document.getElementById(id);
const WIDTH = 344;

// ctx: {
//   viewer, source(), target(), fitted(), map(),
//   entries(), setEntries(list),
//   colliders(), setColliders(list),
//   constraints(), setConstraints(list),
//   shake(), setWind?(on), status(text, isError), before(), closed()
// }
export function physicsPanel(ctx) {
  const { viewer } = ctx;
  const panel = { shown: false };
  let tab = "bones"; // "bones" | "cols" | "links"
  let chosen = -1;
  let chosenCol = -1;
  let chosenLink = -1;
  let filterRegion = "all";
  let windOn = false;
  let showCols = true;
  let showLinks = true;

  function make(tag, cls, text) {
    const el = document.createElement(tag);
    if (cls) el.className = cls;
    if (text !== undefined) el.textContent = text;
    return el;
  }

  function syncOverlay() {
    if (!panel.shown) {
      viewer.setPhysicsOverlay?.(null, [], [], { showColliders: false, showLinks: false });
      return;
    }
    const cols = ctx.colliders?.() || [];
    const links = ctx.constraints?.() || [];
    const selId = tab === "cols" && chosenCol >= 0 && cols[chosenCol] ? cols[chosenCol].id : "";
    viewer.setPhysicsOverlay?.(ctx.fitted?.(), cols, links, {
      showColliders: showCols,
      showLinks,
      selectedColliderId: selId,
    });
  }

  function renderTabs(entries, cols, links) {
    $("physTabBtnBones").textContent = `Bones (${entries.length})`;
    $("physTabBtnCols").textContent = `Colliders (${cols.length})`;
    $("physTabBtnLinks").textContent = `XPBD (${links.length})`;
    $("physTabBtnBones").classList.toggle("on", tab === "bones");
    $("physTabBtnCols").classList.toggle("on", tab === "cols");
    $("physTabBtnLinks").classList.toggle("on", tab === "links");
    $("physTabBones").classList.toggle("hidden", tab !== "bones");
    $("physTabCols").classList.toggle("hidden", tab !== "cols");
    $("physTabLinks").classList.toggle("hidden", tab !== "links");
  }

  function renderBones(src, target, entries) {
    const slots = availablePhysicsSlots(target, { includeOverflow: true });
    $("physAuto").disabled = !src?.bones?.length;
    $("physClear").disabled = !entries.length;
    $("physAdd").disabled = !src?.bones?.length || entries.length >= slots.length;

    const listEl = $("physList");
    if (!entries.length) {
      listEl.replaceChildren(make("div", "say", src?.bones?.length
        ? "No dynamic physics bones mapped. Press Auto-detect or + Add bone."
        : "Load a rigged model first."));
      $("physEdit").classList.add("hidden");
      return;
    }
    if (chosen >= entries.length) chosen = entries.length - 1;

    const visibleIndices = entries
      .map((e, idx) => ({ e, idx }))
      .filter(({ e }) => filterRegion === "all" || (e.region || "torso") === filterRegion);

    if (!visibleIndices.length) {
      listEl.replaceChildren(make("div", "say", `No mapped bones in "${filterRegion}". Switch filter to All.`));
    } else {
      listEl.replaceChildren(...visibleIndices.map(({ e, idx }) => {
        const row = make("button", `part${idx === chosen ? " sel" : ""}`);
        const txt = make("span", "text");
        const preset = PHYSICS_PRESETS[e.preset]?.label?.split(" (")[0] || e.preset;
        const jTag = JOINT_TYPES[e.jointType]?.id && e.jointType !== "ball" ? ` · ${e.jointType}` : "";
        const depthTag = e.chainDepth > 0 ? ` · L${e.chainDepth}` : "";
        txt.append(make("b", "", e.sourceName), make("small", "", `${e.gameBone} · ${preset}${jTag}${depthTag}`));
        row.append(txt);
        row.onclick = () => {
          chosen = chosen === idx ? -1 : idx;
          render();
        };
        row.onpointerenter = () => viewer.mark(src?.bones?.[e.sourceIndex] || null, e.gameBone);
        row.onpointerleave = () => viewer.mark(null, null);
        return row;
      }));
    }

    const ed = $("physEdit");
    const cur = chosen >= 0 ? entries[chosen] : null;
    ed.classList.toggle("hidden", !cur);
    if (!cur) return;

    $("physEditName").textContent = cur.sourceName;

    const usedElsewhere = new Set(entries.filter((_, i) => i !== chosen).map((x) => x.gameBone));
    const boneSel = $("physGameBone");
    boneSel.replaceChildren(...slots.map((s) => {
      const o = new Option(`${s.label} (${s.game})`, s.game);
      o.disabled = usedElsewhere.has(s.game);
      return o;
    }));
    boneSel.value = cur.gameBone;
    boneSel.onchange = () => {
      const next = linkPhysicsChains(src, entries.map((x, i) => (i === chosen ? { ...x, gameBone: boneSel.value } : x)));
      ctx.setEntries(next);
      render();
    };

    const presetSel = $("physPreset");
    presetSel.replaceChildren(...Object.values(PHYSICS_PRESETS).map((p) => new Option(p.label, p.id)));
    presetSel.value = cur.preset;
    presetSel.onchange = () => {
      const p = PHYSICS_PRESETS[presetSel.value];
      if (!p) return;
      const next = entries.map((x, i) => (i === chosen ? {
        ...x,
        preset: p.id,
        jointType: p.jointType || "ball",
        stiffness: p.stiffness,
        damping: p.damping,
        gravity: p.gravity,
        inertia: p.inertia,
        wind: p.wind ?? 0.25,
        maxAngle: p.maxAngle,
        pitchMin: p.pitchMin ?? -p.maxAngle,
        pitchMax: p.pitchMax ?? p.maxAngle,
        yawMin: p.yawMin ?? -Math.round(p.maxAngle * (p.yawScale ?? 0.65)),
        yawMax: p.yawMax ?? Math.round(p.maxAngle * (p.yawScale ?? 0.65)),
        yawScale: p.yawScale ?? 0.65,
        rollScale: p.rollScale ?? 1.0,
        stretch: p.stretch ?? 0,
        radius: p.radius ?? 0.025,
        worldDampingLoc: p.worldDampingLoc ?? 0.80,
        worldDampingRot: p.worldDampingRot ?? 0.80,
      } : x));
      ctx.setEntries(next);
      render();
    };

    const jointSel = $("physJointType");
    if (jointSel) {
      jointSel.replaceChildren(...Object.values(JOINT_TYPES).map((j) => new Option(`Joint: ${j.label}`, j.id)));
      jointSel.value = cur.jointType || "ball";
      jointSel.onchange = () => {
        const next = entries.map((x, i) => (i === chosen ? { ...x, jointType: jointSel.value } : x));
        ctx.setEntries(next);
        render();
      };
    }

    const bindSlider = (id, key, fmt, fallback = 0, scale = 1, customPatch = null) => {
      const inp = $(id), val = $(id + "Val");
      if (!inp || !val) return;
      const rawVal = Number.isFinite(Number(cur[key])) ? Number(cur[key]) : fallback;
      const dispVal = rawVal * scale;
      inp.value = String(dispVal);
      val.textContent = fmt(dispVal);
      inp.oninput = () => {
        const dv = Number(inp.value);
        val.textContent = fmt(dv);
        const v = dv / scale;
        const patch = customPatch ? customPatch(v, cur) : { [key]: v };
        const next = entries.map((x, i) => (i === chosen ? { ...x, ...patch } : x));
        ctx.setEntries(next);
      };
    };

    bindSlider("physStiff", "stiffness", (v) => `${v.toFixed(0)}`, 12);
    bindSlider("physDamp", "damping", (v) => `${v.toFixed(2)}`, 0.35);
    bindSlider("physInertia", "inertia", (v) => `${v.toFixed(2)}×`, 1.0);
    bindSlider("physGrav", "gravity", (v) => `${v.toFixed(2)}`, 0.5);
    bindSlider("physWindAmt", "wind", (v) => `${v.toFixed(2)}`, 0.25);
    bindSlider("physAngle", "maxAngle", (v) => `${v.toFixed(0)}°`, 35, 1, (v, c) => ({
      maxAngle: v,
      pitchMax: Math.min(c.pitchMax ?? v, v),
      pitchMin: Math.max(c.pitchMin ?? -v, -v),
    }));
    bindSlider("physPitchMin", "pitchMin", (v) => `${v.toFixed(0)}°`, -(cur.maxAngle || 35));
    bindSlider("physYawMax", "yawMax", (v) => `±${v.toFixed(0)}°`, Math.round((cur.maxAngle || 35) * 0.65), 1, (v) => ({
      yawMax: v,
      yawMin: -v,
    }));
    bindSlider("physRadius", "radius", (v) => `${v.toFixed(1)} cm`, 0.025, 100);
    bindSlider("physWorldDamp", "worldDampingLoc", (v) => `${v.toFixed(2)}`, 0.80, 1, (v) => ({
      worldDampingLoc: v,
      worldDampingRot: v,
    }));
    bindSlider("physStretch", "stretch", (v) => `${(v * 100).toFixed(1)} cm`, 0);

    if ($("physMirror")) {
      $("physMirror").onclick = () => {
        const { entries: next, mirroredIndex } = mirrorPhysicsEntry(entries, chosen);
        if (mirroredIndex < 0) return ctx.status(`No L↔R mirror counterpart found for ${cur.sourceName}.`, true);
        ctx.setEntries(next);
        render();
        ctx.status(`Mirrored tuning from ${cur.sourceName} → ${next[mirroredIndex].sourceName}.`, false, true);
      };
    }

    if ($("physApplyGroup")) {
      $("physApplyGroup").onclick = () => {
        const targetRegion = cur.region || "torso";
        let changed = 0;
        const next = entries.map((x) => {
          if ((x.region || "torso") !== targetRegion) return x;
          changed++;
          return {
            ...x,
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
            yawMin: cur.yawMin,
            yawMax: cur.yawMax,
            yawScale: cur.yawScale,
            rollScale: cur.rollScale,
            stretch: cur.stretch,
            radius: cur.radius,
            worldDampingLoc: cur.worldDampingLoc,
            worldDampingRot: cur.worldDampingRot,
          };
        });
        ctx.setEntries(next);
        render();
        ctx.status(`Applied fine-tuning to ${changed} ${targetRegion} bone${changed === 1 ? "" : "s"}.`, false, true);
      };
    }

    $("physRemove").onclick = () => {
      const next = linkPhysicsChains(src, entries.filter((_, i) => i !== chosen));
      chosen = Math.min(chosen, next.length - 1);
      ctx.setEntries(next);
      render();
    };
  }

  function renderColliders(cols) {
    $("physClearCols").disabled = !cols.length;
    const listEl = $("physColList");
    if (!cols.length) {
      listEl.replaceChildren(make("div", "say", "No body colliders yet. Press Auto Body Colliders to generate head, torso, thigh, arm & floor shields."));
      $("physColEdit").classList.add("hidden");
      return;
    }
    if (chosenCol >= cols.length) chosenCol = cols.length - 1;
    listEl.replaceChildren(...cols.map((c, idx) => {
      const row = make("button", `part${idx === chosenCol ? " sel" : ""}`);
      const txt = make("span", "text");
      const modeTag = c.type === "sphere" && c.limitOuter ? " · Outer" : "";
      const dim = c.type === "planar" ? "plane" : `r=${(c.radius * 100).toFixed(1)}cm`;
      txt.append(make("b", "", c.name || c.type), make("small", "", `${c.bone} · ${c.type} · ${dim}${modeTag}`));
      row.append(txt);
      row.onclick = () => {
        chosenCol = chosenCol === idx ? -1 : idx;
        render();
      };
      return row;
    }));

    const cur = chosenCol >= 0 ? cols[chosenCol] : null;
    $("physColEdit").classList.toggle("hidden", !cur);
    if (!cur) return;

    $("physColName").textContent = cur.name || cur.type;
    const typeSel = $("physColType");
    typeSel.replaceChildren(...Object.values(COLLIDER_TYPES).map((t) => new Option(`Shape: ${t.label}`, t.id)));
    typeSel.value = cur.type;
    typeSel.onchange = () => {
      const next = cols.map((c, i) => (i === chosenCol ? { ...c, type: typeSel.value } : c));
      ctx.setColliders(next);
      render();
    };

    const boneSel = $("physColBone");
    const boneNames = [...new Set([...COLLIDER_DRIVING_BONES, cur.bone])];
    boneSel.replaceChildren(...boneNames.map((n) => new Option(`Driving bone: ${n}`, n)));
    boneSel.value = cur.bone;
    boneSel.onchange = () => {
      const next = cols.map((c, i) => (i === chosenCol ? { ...c, bone: boneSel.value } : c));
      ctx.setColliders(next);
      render();
    };

    $("physColOuterRow").classList.toggle("hidden", cur.type !== "sphere");
    $("physColOuter").checked = !!cur.limitOuter;
    $("physColOuter").onchange = () => {
      const next = cols.map((c, i) => (i === chosenCol ? { ...c, limitOuter: $("physColOuter").checked } : c));
      ctx.setColliders(next);
      render();
    };

    const bindColSlider = (id, curCm, fmt, applyCm) => {
      const inp = $(id), val = $(id + "Val");
      inp.value = String(+curCm.toFixed(2));
      val.textContent = fmt(curCm);
      inp.oninput = () => {
        const cm = Number(inp.value);
        val.textContent = fmt(cm);
        const next = cols.map((c, i) => (i === chosenCol ? applyCm(c, cm) : c));
        ctx.setColliders(next);
        syncOverlay();
      };
    };

    const off = cur.offset || [0, 0, 0];
    bindColSlider("physColRadius", (cur.radius || 0.08) * 100, (v) => `${v.toFixed(1)} cm`, (c, cm) => ({ ...c, radius: +(cm / 100).toFixed(4) }));
    bindColSlider("physColLen", (cur.length || 0) * 100, (v) => `${v.toFixed(0)} cm`, (c, cm) => ({ ...c, length: +(cm / 100).toFixed(4) }));
    bindColSlider("physColOffX", (off[0] || 0) * 100, (v) => `${v.toFixed(1)} cm`, (c, cm) => ({ ...c, offset: [+(cm / 100).toFixed(4), off[1] || 0, off[2] || 0] }));
    bindColSlider("physColOffY", (off[1] || 0) * 100, (v) => `${v.toFixed(1)} cm`, (c, cm) => ({ ...c, offset: [off[0] || 0, +(cm / 100).toFixed(4), off[2] || 0] }));
    bindColSlider("physColOffZ", (off[2] || 0) * 100, (v) => `${v.toFixed(1)} cm`, (c, cm) => ({ ...c, offset: [off[0] || 0, off[1] || 0, +(cm / 100).toFixed(4)] }));

    $("physColRemove").onclick = () => {
      const next = cols.filter((_, i) => i !== chosenCol);
      chosenCol = Math.min(chosenCol, next.length - 1);
      ctx.setColliders(next);
      render();
    };
  }

  function renderLinks(entries, links) {
    $("physAutoLinks").disabled = entries.length < 2;
    $("physAddLink").disabled = entries.length < 2;
    $("physClearLinks").disabled = !links.length;
    const listEl = $("physLinkList");
    if (!links.length) {
      listEl.replaceChildren(make("div", "say", entries.length >= 2
        ? "No XPBD bone links yet. Press Auto Skirt/Cloth Ring to link adjacent skirt/cloth/hair strands."
        : "Map at least 2 dynamic physics bones first."));
      $("physLinkEdit").classList.add("hidden");
      return;
    }
    if (chosenLink >= links.length) chosenLink = links.length - 1;
    listEl.replaceChildren(...links.map((l, idx) => {
      const row = make("button", `part${idx === chosenLink ? " sel" : ""}`);
      const txt = make("span", "text");
      const compLbl = XPBD_COMPLIANCE[l.compliance]?.label?.split(" (")[0] || l.compliance;
      txt.append(make("b", "", `${l.boneA} ↔ ${l.boneB}`), make("small", "", `${compLbl} · ${((l.restLength || 0.12) * 100).toFixed(1)} cm`));
      row.append(txt);
      row.onclick = () => {
        chosenLink = chosenLink === idx ? -1 : idx;
        render();
      };
      return row;
    }));

    const cur = chosenLink >= 0 ? links[chosenLink] : null;
    $("physLinkEdit").classList.toggle("hidden", !cur);
    if (!cur) return;

    $("physLinkName").textContent = `${cur.boneA} ↔ ${cur.boneB}`;
    const opts = entries.map((e) => new Option(`${e.sourceName} (${e.gameBone})`, e.gameBone));
    const selA = $("physLinkA");
    const selB = $("physLinkB");
    selA.replaceChildren(...opts.map((o) => o.cloneNode(true)));
    selB.replaceChildren(...opts.map((o) => o.cloneNode(true)));
    selA.value = cur.boneA;
    selB.value = cur.boneB;
    selA.onchange = () => {
      const next = links.map((l, i) => (i === chosenLink ? { ...l, boneA: selA.value } : l));
      ctx.setConstraints(next);
      render();
    };
    selB.onchange = () => {
      const next = links.map((l, i) => (i === chosenLink ? { ...l, boneB: selB.value } : l));
      ctx.setConstraints(next);
      render();
    };

    const compSel = $("physLinkComp");
    compSel.replaceChildren(...Object.values(XPBD_COMPLIANCE).map((c) => new Option(`Compliance: ${c.label}`, c.id)));
    compSel.value = cur.compliance || "leather";
    compSel.onchange = () => {
      const next = links.map((l, i) => (i === chosenLink ? { ...l, compliance: compSel.value } : l));
      ctx.setConstraints(next);
      render();
    };

    const distInp = $("physLinkDist");
    const distVal = $("physLinkDistVal");
    const curCm = (cur.restLength || 0.12) * 100;
    distInp.value = String(+curCm.toFixed(1));
    distVal.textContent = `${curCm.toFixed(1)} cm`;
    distInp.oninput = () => {
      const cm = Number(distInp.value);
      distVal.textContent = `${cm.toFixed(1)} cm`;
      const next = links.map((l, i) => (i === chosenLink ? { ...l, restLength: +(cm / 100).toFixed(4) } : l));
      ctx.setConstraints(next);
    };

    $("physLinkRemove").onclick = () => {
      const next = links.filter((_, i) => i !== chosenLink);
      chosenLink = Math.min(chosenLink, next.length - 1);
      ctx.setConstraints(next);
      render();
    };
  }

  function render() {
    if (!panel.shown) return;
    const src = ctx.source();
    const target = ctx.target();
    const entries = ctx.entries();
    const cols = ctx.colliders?.() || [];
    const links = ctx.constraints?.() || [];
    const countText = entries.length > RUNTIME_ACTIVE_SLOT_BUDGET
      ? `${entries.length} bones · ${cols.length} col · ${RUNTIME_ACTIVE_SLOT_BUDGET} LOD`
      : `${entries.length} bones · ${cols.length} col · ${links.length} XPBD`;
    $("physCount").textContent = countText;
    $("physShake").disabled = !entries.length;
    if ($("physWind")) {
      $("physWind").disabled = !entries.length;
      $("physWind").classList.toggle("on", windOn);
    }
    $("physShowCols").checked = showCols;
    $("physShowLinks").checked = showLinks;

    renderTabs(entries, cols, links);
    if (tab === "bones") renderBones(src, target, entries);
    else if (tab === "cols") renderColliders(cols);
    else renderLinks(entries, links);
    syncOverlay();
  }

  panel.open = () => {
    if (panel.shown || !ctx.source()?.bones?.length) return;
    if (ctx.before() === false) return;
    panel.shown = true;
    $("physPanel").classList.remove("hidden");
    $("physBtn").classList.add("on");
    viewer.setSide(WIDTH);
    viewer.frame();
    render();
    ctx.status("KawaiiPhysics Joints & Constraints ready: tune bone joints, generate Body Colliders & XPBD Cloth Links, and test with Shake/Wind.");
  };

  panel.close = () => {
    if (!panel.shown) return;
    panel.shown = false;
    windOn = false;
    ctx.setWind?.(false);
    $("physPanel").classList.add("hidden");
    $("physBtn").classList.remove("on");
    viewer.mark(null, null);
    viewer.setPhysicsOverlay?.(null, [], [], { showColliders: false, showLinks: false });
    viewer.setSide(0);
    ctx.closed();
  };

  panel.refresh = () => render();
  panel.forget = () => {
    tab = "bones";
    chosen = -1;
    chosenCol = -1;
    chosenLink = -1;
    filterRegion = "all";
    windOn = false;
    ctx.setWind?.(false);
    if (panel.shown) panel.close();
  };

  $("physTabBtnBones").onclick = () => { tab = "bones"; render(); };
  $("physTabBtnCols").onclick = () => { tab = "cols"; render(); };
  $("physTabBtnLinks").onclick = () => { tab = "links"; render(); };

  $("physShowCols").onchange = () => { showCols = $("physShowCols").checked; syncOverlay(); };
  $("physShowLinks").onchange = () => { showLinks = $("physShowLinks").checked; syncOverlay(); };

  $("physRegionFilter")?.addEventListener("change", (e) => {
    filterRegion = e.target.value || "all";
    render();
  });

  $("physAuto").onclick = () => {
    const src = ctx.source();
    if (!src) return;
    const found = autoPhysics(src, ctx.map(), ctx.target());
    chosen = found.length ? 0 : -1;
    ctx.setEntries(found);
    render();
    ctx.status(found.length
      ? `Auto-mapped ${found.length} dynamic bone${found.length === 1 ? "" : "s"} (no 20-bone cap).`
      : "No hair, cloth, or secondary bones found automatically. Use + Add bone to pick one manually.");
  };

  $("physClear").onclick = () => {
    chosen = -1;
    ctx.setEntries([]);
    render();
    ctx.status("Cleared physics bone mappings.");
  };

  $("physAdd").onclick = () => {
    const src = ctx.source();
    if (!src) return;
    const entries = ctx.entries();
    const mapped = new Set([...ctx.map().values(), ...entries.map((e) => e.sourceIndex)]);
    const freeBone = src.info.findIndex((b, i) => !mapped.has(i) && b.weight > 0);
    const idx = freeBone >= 0 ? freeBone : src.info.findIndex((_, i) => !mapped.has(i));
    if (idx < 0) return ctx.status("Every bone in this model is already mapped.", true);
    const usedGame = new Set(entries.map((e) => e.gameBone));
    const slot = availablePhysicsSlots(ctx.target(), { includeOverflow: true }).find((s) => !usedGame.has(s.game));
    if (!slot) return ctx.status("Every secondary bone in the GTA VI skeleton is already mapped.", true);
    const next = linkPhysicsChains(src, [...entries, makePhysicsEntry(idx, src.info[idx].name, slot.game, slot.region, "accessory")]);
    chosen = next.length - 1;
    ctx.setEntries(next);
    render();
  };

  $("physSourcePick").onchange = () => {
    const entries = ctx.entries();
    const src = ctx.source();
    const idx = Number($("physSourcePick").value);
    if (chosen < 0 || !src?.info?.[idx]) return;
    const next = linkPhysicsChains(src, entries.map((x, i) => (i === chosen ? { ...x, sourceIndex: idx, sourceName: src.info[idx].name } : x)));
    ctx.setEntries(next);
    render();
  };
  $("physSourcePick").onfocus = () => {
    const src = ctx.source();
    if (!src) return;
    const sel = $("physSourcePick");
    const cur = ctx.entries()[chosen]?.sourceIndex;
    sel.replaceChildren(...src.info.map((b, i) => new Option("\u00a0".repeat(Math.min(b.depth, 10)) + b.name, String(i))));
    if (cur !== undefined) sel.value = String(cur);
  };

  $("physAutoCols").onclick = () => {
    const generated = autoBodyColliders(ctx.target(), ctx.fitted?.());
    chosenCol = generated.length ? 0 : -1;
    showCols = true;
    ctx.setColliders(generated);
    render();
    ctx.status(`Generated ${generated.length} anatomical GTA VI body colliders (head, chest, ribcage plane, pelvis, thighs, arms & floor).`, false, true);
  };
  $("physAddCol").onclick = () => {
    const cols = ctx.colliders?.() || [];
    const next = [...cols, makeBodyCollider({ name: `Collider ${cols.length + 1}`, type: "sphere", bone: "SKEL_Spine3", radius: 0.10 })];
    chosenCol = next.length - 1;
    showCols = true;
    ctx.setColliders(next);
    render();
  };
  $("physClearCols").onclick = () => {
    chosenCol = -1;
    ctx.setColliders([]);
    render();
    ctx.status("Cleared body colliders.");
  };

  $("physAutoLinks").onclick = () => {
    const generated = autoBoneConstraints(ctx.entries(), ctx.source(), ctx.fitted?.());
    chosenLink = generated.length ? 0 : -1;
    showLinks = true;
    ctx.setConstraints(generated);
    render();
    ctx.status(generated.length
      ? `Linked ${generated.length} XPBD skirt/cloth/hair bone constraint${generated.length === 1 ? "" : "s"}.`
      : "No adjacent cloth/skirt/hair pairs found automatically. Use + Link to pair two mapped bones manually.");
  };
  $("physAddLink").onclick = () => {
    const entries = ctx.entries();
    if (entries.length < 2) return;
    const links = ctx.constraints?.() || [];
    const next = [...links, {
      id: `xpbd_${Date.now().toString(36)}`,
      boneA: entries[0].gameBone,
      boneB: entries[1].gameBone,
      restLength: 0.14,
      compliance: "leather",
    }];
    chosenLink = next.length - 1;
    showLinks = true;
    ctx.setConstraints(next);
    render();
  };
  $("physClearLinks").onclick = () => {
    chosenLink = -1;
    ctx.setConstraints([]);
    render();
    ctx.status("Cleared XPBD bone links.");
  };

  $("physShake").onclick = () => ctx.shake();
  $("physWind")?.addEventListener("click", () => {
    windOn = !windOn;
    ctx.setWind?.(windOn);
    render();
    ctx.status(windOn ? "Ambient wind preview enabled." : "Ambient wind preview stopped.");
  });
  $("physClose").onclick = $("physDone").onclick = () => panel.close();
  return panel;
}
