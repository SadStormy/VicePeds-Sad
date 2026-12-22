// The Physics Bones (Jiggle) panel: unlimited dynamic bone mapping (hair, breasts, skirt, coat,
// ears, tail, accessories), region filtering, batch group tuning, L<->R mirroring, fine-tuning
// (stiffness, damping, inertia, gravity, wind, asymmetric anti-clip limits, stretch), and live Shake/Wind tests.
import {
  RUNTIME_ACTIVE_SLOT_BUDGET,
  PHYSICS_PRESETS,
  availablePhysicsSlots,
  autoPhysics,
  linkPhysicsChains,
  makePhysicsEntry,
  mirrorPhysicsEntry,
} from "./physics.js";

const $ = (id) => document.getElementById(id);
const WIDTH = 344;

// ctx: { viewer, source(), target(), map(), entries(), setEntries(list), shake(), setWind?(on), status(text, isError), before(), closed() }
export function physicsPanel(ctx) {
  const { viewer } = ctx;
  const panel = { shown: false };
  let chosen = -1;
  let filterRegion = "all";
  let windOn = false;

  function make(tag, cls, text) {
    const el = document.createElement(tag);
    if (cls) el.className = cls;
    if (text !== undefined) el.textContent = text;
    return el;
  }

  function render() {
    if (!panel.shown) return;
    const src = ctx.source();
    const target = ctx.target();
    const entries = ctx.entries();
    const slots = availablePhysicsSlots(target, { includeOverflow: true });
    const countText = entries.length > RUNTIME_ACTIVE_SLOT_BUDGET
      ? `${entries.length} bones (unlimited · ${RUNTIME_ACTIVE_SLOT_BUDGET} active LOD)`
      : `${entries.length} bone${entries.length === 1 ? "" : "s"} (unlimited)`;
    $("physCount").textContent = countText;
    $("physAuto").disabled = !src?.bones?.length;
    $("physClear").disabled = !entries.length;
    $("physAdd").disabled = !src?.bones?.length || entries.length >= slots.length;
    $("physShake").disabled = !entries.length;
    if ($("physWind")) {
      $("physWind").disabled = !entries.length;
      $("physWind").classList.toggle("on", windOn);
    }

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
        const depthTag = e.chainDepth > 0 ? ` · L${e.chainDepth}` : "";
        txt.append(make("b", "", e.sourceName), make("small", "", `${e.gameBone} · ${preset}${depthTag}`));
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

    // Target GTA VI bone select (curated + all extra unused non-primary bones)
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

    // Preset select
    const presetSel = $("physPreset");
    presetSel.replaceChildren(...Object.values(PHYSICS_PRESETS).map((p) => new Option(p.label, p.id)));
    presetSel.value = cur.preset;
    presetSel.onchange = () => {
      const p = PHYSICS_PRESETS[presetSel.value];
      if (!p) return;
      const next = entries.map((x, i) => (i === chosen ? {
        ...x,
        preset: p.id,
        stiffness: p.stiffness,
        damping: p.damping,
        gravity: p.gravity,
        inertia: p.inertia,
        wind: p.wind ?? 0.25,
        maxAngle: p.maxAngle,
        pitchMin: p.pitchMin ?? -p.maxAngle,
        pitchMax: p.pitchMax ?? p.maxAngle,
        yawScale: p.yawScale ?? 0.65,
        rollScale: p.rollScale ?? 1.0,
        stretch: p.stretch ?? 0,
      } : x));
      ctx.setEntries(next);
      render();
    };

    const bindSlider = (id, key, fmt, fallback = 0) => {
      const inp = $(id), val = $(id + "Val");
      if (!inp || !val) return;
      const curVal = Number.isFinite(Number(cur[key])) ? Number(cur[key]) : fallback;
      inp.value = String(curVal);
      val.textContent = fmt(curVal);
      inp.oninput = () => {
        const v = Number(inp.value);
        val.textContent = fmt(v);
        const patch = { [key]: v };
        if (key === "maxAngle") {
          patch.pitchMax = Math.min(cur.pitchMax ?? v, v);
          patch.pitchMin = Math.max(cur.pitchMin ?? -v, -v);
        }
        const next = entries.map((x, i) => (i === chosen ? { ...x, ...patch } : x));
        ctx.setEntries(next);
      };
    };
    bindSlider("physStiff", "stiffness", (v) => `${v.toFixed(0)}`, 12);
    bindSlider("physDamp", "damping", (v) => `${v.toFixed(2)}`, 0.35);
    bindSlider("physInertia", "inertia", (v) => `${v.toFixed(2)}×`, 1.0);
    bindSlider("physGrav", "gravity", (v) => `${v.toFixed(2)}`, 0.5);
    bindSlider("physWindAmt", "wind", (v) => `${v.toFixed(2)}`, 0.25);
    bindSlider("physAngle", "maxAngle", (v) => `${v.toFixed(0)}°`, 35);
    bindSlider("physPitchMin", "pitchMin", (v) => `${v.toFixed(0)}°`, -(cur.maxAngle || 35));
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

  panel.open = () => {
    if (panel.shown || !ctx.source()?.bones?.length) return;
    if (ctx.before() === false) return;
    panel.shown = true;
    $("physPanel").classList.remove("hidden");
    $("physBtn").classList.add("on");
    viewer.setSide(WIDTH);
    viewer.frame();
    render();
    ctx.status("Unlimited dynamic bones supported. Auto-detect, fine-tune per bone or region, and preview with Shake/Wind.");
  };

  panel.close = () => {
    if (!panel.shown) return;
    panel.shown = false;
    windOn = false;
    ctx.setWind?.(false);
    $("physPanel").classList.add("hidden");
    $("physBtn").classList.remove("on");
    viewer.mark(null, null);
    viewer.setSide(0);
    ctx.closed();
  };

  panel.refresh = () => render();
  panel.forget = () => {
    chosen = -1;
    filterRegion = "all";
    windOn = false;
    ctx.setWind?.(false);
    if (panel.shown) panel.close();
  };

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
