// The Physics Bones (Jiggle) panel: map dynamic model bones (hair, breasts, skirt, coat, ears, tail)
// to GTA VI physics pool bones, tune spring stiffness/damping/gravity/limits, and shake-test live.
import { MAX_PHYSICS_BONES, PHYSICS_PRESETS, availablePhysicsSlots, autoPhysics } from "./physics.js";

const $ = (id) => document.getElementById(id);
const WIDTH = 340;

// ctx: { viewer, source(), target(), map(), entries(), setEntries(list), shake(), status(text, isError), before(), closed() }
export function physicsPanel(ctx) {
  const { viewer } = ctx;
  const panel = { shown: false };
  let chosen = -1;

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
    const slots = availablePhysicsSlots(target);
    $("physCount").textContent = `${entries.length} / ${MAX_PHYSICS_BONES} bones`;
    $("physAuto").disabled = !src?.bones?.length;
    $("physClear").disabled = !entries.length;
    $("physAdd").disabled = !src?.bones?.length || entries.length >= MAX_PHYSICS_BONES;
    $("physShake").disabled = !entries.length;

    const listEl = $("physList");
    if (!entries.length) {
      listEl.replaceChildren(make("div", "say", src?.bones?.length
        ? "No dynamic physics bones mapped. Press Auto-detect or + Add bone."
        : "Load a rigged model first."));
      $("physEdit").classList.add("hidden");
      return;
    }
    if (chosen >= entries.length) chosen = entries.length - 1;

    listEl.replaceChildren(...entries.map((e, idx) => {
      const row = make("button", `part${idx === chosen ? " sel" : ""}`);
      const txt = make("span", "text");
      const preset = PHYSICS_PRESETS[e.preset]?.label || e.preset;
      txt.append(make("b", "", e.sourceName), make("small", "", `${e.gameBone} · ${preset}`));
      row.append(txt);
      row.onclick = () => {
        chosen = chosen === idx ? -1 : idx;
        render();
      };
      row.onpointerenter = () => viewer.mark(src?.bones?.[e.sourceIndex] || null, e.gameBone);
      row.onpointerleave = () => viewer.mark(null, null);
      return row;
    }));

    const ed = $("physEdit");
    const cur = chosen >= 0 ? entries[chosen] : null;
    ed.classList.toggle("hidden", !cur);
    if (!cur) return;

    $("physEditName").textContent = cur.sourceName;

    // Target GTA VI bone select
    const usedElsewhere = new Set(entries.filter((_, i) => i !== chosen).map((x) => x.gameBone));
    const boneSel = $("physGameBone");
    boneSel.replaceChildren(...slots.map((s) => {
      const o = new Option(`${s.label} (${s.game})`, s.game);
      o.disabled = usedElsewhere.has(s.game);
      return o;
    }));
    boneSel.value = cur.gameBone;
    boneSel.onchange = () => {
      const next = entries.map((x, i) => (i === chosen ? { ...x, gameBone: boneSel.value } : x));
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
      const next = entries.map((x, i) => (i === chosen
        ? { ...x, preset: p.id, stiffness: p.stiffness, damping: p.damping, gravity: p.gravity, inertia: p.inertia, maxAngle: p.maxAngle, stretch: p.stretch }
        : x));
      ctx.setEntries(next);
      render();
    };

    const bindSlider = (id, key, fmt) => {
      const inp = $(id), val = $(id + "Val");
      inp.value = String(cur[key]);
      val.textContent = fmt(cur[key]);
      inp.oninput = () => {
        const v = Number(inp.value);
        val.textContent = fmt(v);
        const next = entries.map((x, i) => (i === chosen ? { ...x, [key]: v } : x));
        ctx.setEntries(next);
      };
    };
    bindSlider("physStiff", "stiffness", (v) => `${v.toFixed(0)}`);
    bindSlider("physDamp", "damping", (v) => `${v.toFixed(2)}`);
    bindSlider("physGrav", "gravity", (v) => `${v.toFixed(2)}`);
    bindSlider("physAngle", "maxAngle", (v) => `${v.toFixed(0)}°`);
    bindSlider("physStretch", "stretch", (v) => `${(v * 100).toFixed(1)} cm`);

    $("physRemove").onclick = () => {
      const next = entries.filter((_, i) => i !== chosen);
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
    ctx.status("Map dynamic bones (hair, cloth, breasts, accessories) and press Shake test to preview.");
  };

  panel.close = () => {
    if (!panel.shown) return;
    panel.shown = false;
    $("physPanel").classList.add("hidden");
    $("physBtn").classList.remove("on");
    viewer.mark(null, null);
    viewer.setSide(0);
    ctx.closed();
  };

  panel.refresh = () => render();
  panel.forget = () => {
    chosen = -1;
    if (panel.shown) panel.close();
  };

  $("physAuto").onclick = () => {
    const src = ctx.source();
    if (!src) return;
    const found = autoPhysics(src, ctx.map(), ctx.target());
    chosen = found.length ? 0 : -1;
    ctx.setEntries(found);
    render();
    ctx.status(found.length ? `Auto-mapped ${found.length} physics bone${found.length === 1 ? "" : "s"}.` : "No hair, cloth, or secondary bones found automatically. Use + Add bone to pick one manually.");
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
    const slot = availablePhysicsSlots(ctx.target()).find((s) => !usedGame.has(s.game));
    if (!slot) return ctx.status("All GTA VI physics bone slots are in use.", true);
    const p = PHYSICS_PRESETS.accessory;
    const next = [...entries, {
      sourceIndex: idx,
      sourceName: src.info[idx].name,
      gameBone: slot.game,
      region: slot.region,
      preset: p.id,
      stiffness: p.stiffness,
      damping: p.damping,
      gravity: p.gravity,
      inertia: p.inertia,
      maxAngle: p.maxAngle,
      stretch: p.stretch,
    }];
    chosen = next.length - 1;
    ctx.setEntries(next);
    render();
  };

  $("physSourcePick").onchange = () => {
    const entries = ctx.entries();
    const src = ctx.source();
    const idx = Number($("physSourcePick").value);
    if (chosen < 0 || !src?.info?.[idx]) return;
    const next = entries.map((x, i) => (i === chosen ? { ...x, sourceIndex: idx, sourceName: src.info[idx].name } : x));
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
  $("physClose").onclick = $("physDone").onclick = () => panel.close();
  return panel;
}
