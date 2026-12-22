// The Face & Blendshapes panel (#facePanel): full ARKit 52 FACS + VRM/VRChat/MMD shape key
// mapping, category filter, ARKit expression preset tester, morph-to-19-bone GTA VI facial rig
// synthesis, and live lip-sync preview.
import { ARKIT_52, ARKIT_PRESETS, FACIAL_CHANNELS, autoFaceMap } from "./facemap.js";

const $ = (id) => document.getElementById(id);
const WIDTH = 344;

// ctx: { viewer, source(), faceMap(), setFaceMap(fm), preview, before(), changed(), closed(), status(msg, isErr) }
export function facePanel(ctx) {
  const { viewer } = ctx;
  const panel = { shown: false };
  let activeGroup = "all";

  function make(tag, className, text) {
    const el = document.createElement(tag);
    if (className) el.className = className;
    if (text !== undefined) el.textContent = text;
    return el;
  }

  function show() {
    if (!panel.shown) return;
    const fm = ctx.faceMap();
    const morphCount = fm?.allMorphNames?.length || 0;
    const arkitCount = fm?.arkit?.size || 0;
    const boneCount = fm?.bones?.size || 0;

    $("faceCount").textContent = morphCount || boneCount
      ? `${arkitCount} / 52 ARKit · ${morphCount} morphs · ${boneCount} bones`
      : "No blendshapes or facial bones detected";

    const bake = $("faceBake");
    if (bake) bake.checked = !!fm?.bakeToBones;
    const keepMouth = $("faceKeepMouth");
    if (keepMouth) keepMouth.checked = !!fm?.keepMouth;
    const lipBtn = $("faceLipTest");
    if (lipBtn) {
      lipBtn.classList.toggle("on", !!ctx.preview?.speaking);
      lipBtn.textContent = ctx.preview?.speaking ? "Stop Lip-Sync" : "Test Lip-Sync";
    }
    const presetSel = $("facePresetTest");
    if (presetSel && !presetSel.options.length) {
      for (const name of Object.keys(ARKIT_PRESETS)) {
        const opt = document.createElement("option");
        opt.value = name;
        opt.textContent = `FACS: ${name[0].toUpperCase() + name.slice(1)}`;
        presetSel.append(opt);
      }
    }
    if (presetSel) presetSel.value = ctx.preview?.preset || "neutral";

    const list = $("faceList");
    if (!list) return;
    if (!fm || (!morphCount && !boneCount)) {
      list.replaceChildren(make("div", "empty", "This model has no blendshapes (morph targets) or facial bones. Models with ARKit 52, VRM, VRChat, MetaHuman, CC4, Blender Shape Keys, or jaw/eye bones will auto-map here."));
      return;
    }

    const items = activeGroup === "viseme"
      ? FACIAL_CHANNELS.map((c) => ({ ...c, isArkit: false }))
      : ARKIT_52
          .filter((c) => activeGroup === "all" || (activeGroup === "mapped" ? fm.arkit?.has?.(c.id) : c.group === activeGroup))
          .map((c) => ({ ...c, isArkit: true }));

    if (!items.length) {
      list.replaceChildren(make("div", "empty", "No ARKit shapes matched in this filter. Switch filter to All 52 to map manually."));
      return;
    }

    const rows = [];
    for (const ch of items) {
      const row = make("div", "facerow");
      const lbl = make("span", "facelbl", ch.au ? `${ch.label} (${ch.au})` : ch.label);
      lbl.title = `${ch.id}${ch.au ? ` · FACS ${ch.au}` : ""}`;
      const sel = make("select", "facesel");
      const noneOpt = document.createElement("option");
      noneOpt.value = "";
      noneOpt.textContent = "(none)";
      sel.append(noneOpt);
      for (const mName of fm.allMorphNames) {
        const opt = document.createElement("option");
        opt.value = mName;
        opt.textContent = mName;
        sel.append(opt);
      }
      const targetMap = ch.isArkit ? fm.arkit : fm.morphs;
      const cur = (targetMap?.get?.(ch.id) || [])[0] || "";
      sel.value = cur;
      sel.disabled = morphCount === 0;
      sel.onchange = () => {
        if (ch.isArkit) {
          if (sel.value) fm.arkit.set(ch.id, [sel.value]);
          else fm.arkit.delete(ch.id);
        } else {
          if (sel.value) fm.morphs.set(ch.id, [sel.value]);
          else fm.morphs.delete(ch.id);
        }
        ctx.setFaceMap(fm);
        ctx.changed();
        show();
      };
      row.append(lbl, sel);
      rows.push(row);
    }
    list.replaceChildren(...rows);
  }

  panel.open = () => {
    if (panel.shown || !ctx.source()) return;
    if (ctx.before() === false) return;
    panel.shown = true;
    $("facePanel").classList.remove("hidden");
    $("faceBtn")?.classList.add("on");
    document.body.classList.add("facing");
    viewer.setSide(WIDTH);
    viewer.frame();
    show();
  };

  panel.close = () => {
    if (!panel.shown) return;
    panel.shown = false;
    ctx.preview?.setSpeaking(false);
    ctx.preview?.setPreset("neutral");
    $("facePanel").classList.add("hidden");
    $("faceBtn")?.classList.remove("on");
    document.body.classList.remove("facing");
    viewer.setSide(0);
    ctx.closed();
  };

  panel.refresh = () => {
    if (panel.shown) show();
  };

  $("faceClose")?.addEventListener("click", () => panel.close());
  $("faceDone")?.addEventListener("click", () => panel.close());
  $("faceFilter")?.addEventListener("change", (e) => {
    activeGroup = e.target.value || "all";
    show();
  });
  $("facePresetTest")?.addEventListener("change", (e) => {
    ctx.preview?.setPreset(e.target.value || "neutral");
  });
  $("faceAuto")?.addEventListener("click", () => {
    const src = ctx.source();
    if (!src) return;
    const fm = autoFaceMap(src);
    ctx.setFaceMap(fm);
    ctx.changed();
    show();
    ctx.status(`Auto-mapped ${fm.arkit.size} / 52 ARKit blendshapes and ${fm.bones.size} facial bones.`, false, true);
  });
  $("faceBake")?.addEventListener("change", (e) => {
    const fm = ctx.faceMap();
    if (!fm) return;
    fm.bakeToBones = !!e.target.checked;
    ctx.setFaceMap(fm);
    ctx.changed();
  });
  $("faceKeepMouth")?.addEventListener("change", (e) => {
    const fm = ctx.faceMap();
    if (!fm) return;
    fm.keepMouth = !!e.target.checked;
    ctx.setFaceMap(fm);
    ctx.changed();
  });
  $("faceLipTest")?.addEventListener("click", () => {
    if (!ctx.preview) return;
    ctx.preview.setSpeaking(!ctx.preview.speaking);
    show();
  });

  for (const [id, key] of [
    ["faceJaw", "jawOpen"],
    ["faceBlink", "blink"],
    ["faceSmile", "smile"],
    ["faceBrow", "brow"],
    ["faceGazeX", "gazeX"],
    ["faceGazeY", "gazeY"],
  ]) {
    $(id)?.addEventListener("input", (e) => {
      ctx.preview?.setManual(key, parseFloat(e.target.value));
      ctx.preview?.apply(ctx.preview.time);
    });
  }

  return panel;
}
