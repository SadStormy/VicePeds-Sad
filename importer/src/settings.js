// The settings window (the cog). What the desktop app needs to know itself is kept by electron/settings.cjs; the rest is in
// localStorage, under cs-.
const $ = (id) => document.getElementById(id);

export const remembered = (key, on) => (localStorage.getItem(key) ?? (on ? "1" : "0")) === "1";
const remember = (key, on) => localStorage.setItem(key, on ? "1" : "0");

const VIEW = ["cs-bones", "cs-skeleton", "cs-neon", "cs-look", "cs-follow"]; // the view buttons, as they were left
const OPTIONS = ["cs-keep-view", "cs-scenery", "cs-fast", "cs-target", "cs-height", "cs-mirror", "cs-stay"];
const isModel = (key) => /^cs-(map|rig|phys|mat|face):/.test(key); // a model's bone mapping, placed joints, rig, physics, materials or facial map

if (!remembered("cs-keep-view", true)) for (const key of VIEW) localStorage.removeItem(key);

// A button of the view's toolbar that stays as it was left: PRESS it when that isn't how it starts.
export function keepButton(id, key, startsOn) {
  if (remembered(key, startsOn) !== startsOn) $(id).click();
  $(id).addEventListener("click", () => remember(key, $(id).classList.contains("on")));
}

// ctx: { host, viewer, targets, status(text) }
export function settingsWindow({ host, viewer, targets, status }) {
  const box = $("setBox");
  const panel = { get shown() { return box.classList.contains("open"); } };
  let sure = null; // the button that waits for a second click

  // ---------- what the page keeps ----------
  const check = (id, key, on, use) => {
    $(id).checked = remembered(key, on);
    $(id).onchange = () => (remember(key, $(id).checked), use?.($(id).checked));
    use?.($(id).checked);
  };
  check("setView", "cs-keep-view", true);
  check("setScenery", "cs-scenery", true, (on) => $("scene").classList.toggle("plain", !on));
  check("setFast", "cs-fast", false, (on) => viewer.setFast(on));
  for (const t of Object.values(targets)) $("setTarget").add(new Option(t.label, t.kind));
  for (const [id, key, header] of [["setTarget", "cs-target", "target"], ["setHeight", "cs-height", "heightMode"]]) {
    const start = localStorage.getItem(key);
    const apply = () => ($(header).value = $(id).value, $(header).onchange());
    if (start && [...$(id).options].some((o) => o.value === start)) $(id).value = start;
    if ($(header).value !== $(id).value) apply();
    $(id).onchange = () => (localStorage.setItem(key, $(id).value), apply());
  }

  const models = () => Object.keys(localStorage).filter(isModel);
  function renderModels() {
    const n = new Set(models().map((k) => k.replace(/:placed$/, ""))).size;
    $("setModels").textContent = n ? `The bone mapping, placed joints and rigging of ${n === 1 ? "1 model" : `${n} models`} are remembered for the next time you open them.` : "Nothing is remembered for any model.";
    $("setForget").disabled = !n;
  }
  // A button that asks once more before it does something that can't be undone.
  function twice(id, again, act) {
    const label = $(id).textContent;
    const calm = () => (($(id).textContent = label), $(id).classList.remove("sure"), (sure = null));
    $(id).onclick = async () => {
      if (sure !== calm) {
        sure?.();
        sure = calm;
        $(id).classList.add("sure");
        return ($(id).textContent = again);
      }
      calm();
      await act();
    };
  }
  twice("setForget", "Yes, forget them", () => {
    for (const key of models()) localStorage.removeItem(key);
    renderModels();
    status("The remembered models are forgotten. The one that is open stays as it is.");
  });
  twice("setReset", "Yes, reset", async () => {
    for (const key of [...OPTIONS, ...VIEW]) localStorage.removeItem(key);
    if (host) await host.settings("reset"); // which opens the page anew
    else location.reload();
  });

  // ---------- what the desktop app keeps ----------
  function render(s) {
    const place = (id, at, good, text) => {
      $(id).textContent = $(id).title = at;
      $(id + "Note").textContent = text;
      $(id + "Note").className = good ? "good" : "bad";
    };
    place("setGame", s.game, s.hasGame, s.hasGame ? "Found the game here." : "The game isn't here. Choose the folder with game_scarlett_master.exe.");
    place("setVodka", s.vodka, s.hasVodka && s.hasHook, !s.hasVodka ? "VODKA isn't here. Choose the folder that has mods in it." :
      s.hasHook ? "Found the mods folder, with ViceHook." : "ViceHook isn't in its mods folder. The F3 menu and new characters need it.");
    $("setFolder").textContent = s.folder;
    $("setFolder").title = s.folder;
    const text = s.error || (!s.there ? (s.chosen ? "This folder isn't there. Choose another one." : "It isn't there yet. The mod makes it, and so does saving a character.") : s.forGame ? "The game loads new characters from here." :
      "The game doesn't look in this folder. It loads characters from Custom Characters in VODKA's mods folder.");
    $("setFolderNote").textContent = text;
    $("setFolderNote").className = !s.error && s.there && s.forGame ? "good" : "bad";
    $("setFolderUsual").classList.toggle("hidden", !s.chosen);
    $("setFolderOpen").disabled = !s.there;
    $("setAsk").checked = !s.ask;
    $("setSize").checked = s.keepSize;
    $("setBlender").textContent = s.blender || "Not found. It's free, from blender.org.";
    $("setBlender").title = s.blender || "";
  }
  const ask = async (action, value) => {
    const s = await host.settings(action, value);
    const note = { chooseGame: "setGameNote", chooseVodka: "setVodkaNote" }[action]; // an error goes under the row it is about
    render(note ? { ...s, error: null } : s);
    if (note && s.error) ($(note).textContent = s.error), ($(note).className = "bad");
  };
  if (host) {
    for (const [id, action] of [["setFolderChoose", "chooseFolder"], ["setFolderOpen", "openFolder"], ["setFolderUsual", "usualFolder"], ["setBlenderChoose", "chooseBlender"],
      ["setGameChoose", "chooseGame"], ["setVodkaChoose", "chooseVodka"]])
      $(id).onclick = () => ask(action);
    $("setAsk").onchange = () => ask("ask", !$("setAsk").checked);
    $("setSize").onchange = () => ask("keepSize", $("setSize").checked);
  } else for (const el of box.querySelectorAll(".desktop")) el.classList.add("hidden");

  panel.open = async () => {
    renderModels();
    box.classList.add("open");
    box.firstElementChild.scrollTop = 0;
    if (host) await ask();
    $("setClose").focus({ focusVisible: false, preventScroll: true });
  };
  panel.close = () => {
    sure?.();
    box.classList.remove("open");
    document.activeElement?.blur();
  };
  $("settings").onclick = () => (panel.shown ? panel.close() : panel.open());
  $("setClose").onclick = panel.close;
  box.addEventListener("click", (e) => e.target === box && panel.close()); // not onclick: its false would undo the switches
  return panel;
}
