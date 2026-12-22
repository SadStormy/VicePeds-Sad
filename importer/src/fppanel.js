// The First Person & IK panel (#fpPanel): lets users pick which mesh parts and vertex/bone groups
// hide from GTA VI's First-Person camera (while preserving shadows & mirror reflections), preview
// the First-Person view live in the viewport, and fine-tune Hand/Weapon Grip & Foot Sole IK offsets.
import { FP_BONE_GROUPS, FP_LAYERS, defaultFirstPersonConfig, listFirstPersonParts } from "./firstperson.js";

const $ = (id) => document.getElementById(id);
const WIDTH = 344;

// ctx: { viewer, source(), fitted(), fpConfig(), setFpConfig(cfg), ikConfig(), setIkConfig(ik), setFpPreview(on), before(), changed(), closed(), status(msg, isErr) }
export function fpPanel(ctx) {
  const { viewer } = ctx;
  const panel = { shown: false };
  let previewFp = false;

  const make = (tag, cls, text) => {
    const el = document.createElement(tag);
    if (cls) el.className = cls;
    if (text !== undefined) el.textContent = text;
    return el;
  };

  function show() {
    if (!panel.shown) return;
    const src = ctx.source();
    const cfg = ctx.fpConfig();
    const ik = ctx.ikConfig();
    const fitted = ctx.fitted();
    const fpStat = fitted?.firstPerson;

    if ($("fpCount")) {
      $("fpCount").textContent = fpStat?.enabled
        ? `${fpStat.headTris.toLocaleString()} FP-hidden tris · ${fpStat.bodyTris.toLocaleString()} body tris`
        : (cfg?.enabled ? "Enabled (fit model to count)" : "Disabled");
    }
    if ($("fpEnable")) $("fpEnable").checked = !!cfg?.enabled;
    if ($("fpSplitWeights")) $("fpSplitWeights").checked = !!cfg?.splitByBoneWeights;
    if ($("fpPreviewBtn")) {
      $("fpPreviewBtn").classList.toggle("on", previewFp);
      $("fpPreviewBtn").textContent = previewFp ? "Exit FP Camera" : "Preview First Person";
      $("fpPreviewBtn").disabled = !fitted;
    }

    const layerSel = $("fpLayer");
    if (layerSel) {
      if (!layerSel.options.length) {
        for (const l of FP_LAYERS) layerSel.append(new Option(l.label, l.id));
      }
      layerSel.value = cfg?.fpLayer || "eyewear";
    }

    const setS = (id, val, fmt) => {
      const el = $(id), lbl = $(id + "Val");
      if (el) el.value = String(val);
      if (lbl) lbl.textContent = fmt(val);
    };
    setS("fpNeckCut", cfg?.neckCutOffsetCm ?? 0, (v) => `${Number(v).toFixed(1)} cm`);
    setS("fpEyeY", cfg?.eyeOffsetYCm ?? 0, (v) => `${Number(v).toFixed(1)} cm`);
    setS("ikGripFwd", ik?.handGripOffsetMm?.[0] ?? 0, (v) => `${Number(v).toFixed(0)} mm`);
    setS("ikGripUp", ik?.handGripOffsetMm?.[2] ?? 0, (v) => `${Number(v).toFixed(0)} mm`);
    setS("ikHandScale", ik?.handScale ?? 1.0, (v) => `${Number(v).toFixed(2)}×`);
    setS("ikFootSole", ik?.footSoleOffsetCm ?? 0, (v) => `${Number(v).toFixed(1)} cm`);

    // Bone vertex-group checkboxes
    const grpBox = $("fpBoneGroups");
    if (grpBox && cfg) {
      grpBox.replaceChildren(...FP_BONE_GROUPS.map((g) => {
        const lbl = make("label", "check");
        const chk = document.createElement("input");
        chk.type = "checkbox";
        chk.checked = cfg.hiddenBoneGroups.has(g.id);
        chk.onchange = () => {
          if (chk.checked) cfg.hiddenBoneGroups.add(g.id);
          else cfg.hiddenBoneGroups.delete(g.id);
          ctx.setFpConfig(cfg);
          ctx.changed();
          show();
        };
        lbl.append(chk, document.createTextNode(` ${g.label}`));
        return lbl;
      }));
    }

    // Mesh / Material parts list
    const partBox = $("fpPartsList");
    if (partBox) {
      const parts = listFirstPersonParts(src, cfg);
      if (!parts.length) {
        partBox.replaceChildren(make("div", "say", "Load a character model to select parts."));
      } else {
        partBox.replaceChildren(...parts.map((pt) => {
          const lbl = make("label", "check fppart");
          const chk = document.createElement("input");
          chk.type = "checkbox";
          chk.checked = pt.hidden;
          chk.onchange = () => {
            if (chk.checked) {
              cfg.hiddenParts.add(pt.key);
              cfg.visibleParts.delete(pt.key);
            } else {
              cfg.hiddenParts.delete(pt.key);
              cfg.visibleParts.add(pt.key);
              cfg.hiddenParts.delete(pt.meshName);
              if (pt.materialName) cfg.hiddenParts.delete(pt.materialName);
            }
            ctx.setFpConfig(cfg);
            ctx.changed();
            show();
          };
          const tag = pt.hidden ? "Hide in FP (keep shadow/mirror)" : "Visible in FP";
          const txt = make("span", "", `${pt.key} — `);
          txt.append(make("small", "", tag));
          lbl.append(chk, txt);
          return lbl;
        }));
      }
    }
  }

  panel.open = () => {
    if (panel.shown || !ctx.source()) return;
    if (ctx.before() === false) return;
    panel.shown = true;
    $("fpPanel")?.classList.remove("hidden");
    $("fpBtn")?.classList.add("on");
    viewer.setSide(WIDTH);
    viewer.frame();
    show();
    ctx.status("Choose head/hair/accessory groups hidden in First Person (shadows & mirror reflections stay intact) and fine-tune Hand/Foot IK.");
  };

  panel.close = () => {
    if (!panel.shown) return;
    panel.shown = false;
    if (previewFp) {
      previewFp = false;
      ctx.setFpPreview?.(false);
    }
    $("fpPanel")?.classList.add("hidden");
    $("fpBtn")?.classList.remove("on");
    viewer.setSide(0);
    ctx.closed();
  };

  panel.refresh = () => {
    if (panel.shown) show();
  };
  panel.forget = () => {
    if (panel.shown) panel.close();
  };

  $("fpClose")?.addEventListener("click", () => panel.close());
  $("fpDone")?.addEventListener("click", () => panel.close());
  $("fpEnable")?.addEventListener("change", (e) => {
    const cfg = ctx.fpConfig();
    if (!cfg) return;
    cfg.enabled = !!e.target.checked;
    ctx.setFpConfig(cfg);
    ctx.changed();
    show();
  });
  $("fpSplitWeights")?.addEventListener("change", (e) => {
    const cfg = ctx.fpConfig();
    if (!cfg) return;
    cfg.splitByBoneWeights = !!e.target.checked;
    ctx.setFpConfig(cfg);
    ctx.changed();
    show();
  });
  $("fpLayer")?.addEventListener("change", (e) => {
    const cfg = ctx.fpConfig();
    if (!cfg) return;
    cfg.fpLayer = e.target.value || "eyewear";
    ctx.setFpConfig(cfg);
    ctx.changed();
    show();
  });
  $("fpAuto")?.addEventListener("click", () => {
    const fresh = defaultFirstPersonConfig(ctx.source());
    ctx.setFpConfig(fresh);
    ctx.changed();
    show();
    ctx.status("Auto-detected Head, Neck, Hair & Accessory First-Person hide groups.", false, true);
  });
  $("fpPreviewBtn")?.addEventListener("click", () => {
    previewFp = !previewFp;
    ctx.setFpPreview?.(previewFp);
    show();
    ctx.status(previewFp
      ? "First-Person Preview active: head/tagged groups are hidden from camera while torso, hands & feet stay visible."
      : "Exited First-Person Preview.");
  });

  const bindFp = (id, key, fmt) => {
    $(id)?.addEventListener("input", (e) => {
      const cfg = ctx.fpConfig();
      if (!cfg) return;
      const v = parseFloat(e.target.value);
      cfg[key] = v;
      if ($(id + "Val")) $(id + "Val").textContent = fmt(v);
      ctx.setFpConfig(cfg);
      ctx.changed();
    });
  };
  bindFp("fpNeckCut", "neckCutOffsetCm", (v) => `${v.toFixed(1)} cm`);
  bindFp("fpEyeY", "eyeOffsetYCm", (v) => `${v.toFixed(1)} cm`);

  const bindIk = (id, updater, fmt) => {
    $(id)?.addEventListener("input", (e) => {
      const ik = ctx.ikConfig();
      const v = parseFloat(e.target.value);
      updater(ik, v);
      if ($(id + "Val")) $(id + "Val").textContent = fmt(v);
      ctx.setIkConfig(ik);
      ctx.changed();
    });
  };
  bindIk("ikGripFwd", (ik, v) => { ik.handGripOffsetMm[0] = v; }, (v) => `${v.toFixed(0)} mm`);
  bindIk("ikGripUp", (ik, v) => { ik.handGripOffsetMm[2] = v; }, (v) => `${v.toFixed(0)} mm`);
  bindIk("ikHandScale", (ik, v) => { ik.handScale = v; }, (v) => `${v.toFixed(2)}×`);
  bindIk("ikFootSole", (ik, v) => { ik.footSoleOffsetCm = v; }, (v) => `${v.toFixed(1)} cm`);

  return panel;
}
