// The settings the desktop app keeps itself (the page keeps its own in localStorage): settings.json in its data folder.
// The page only ever asks for a dialog or turns something on or off. It never gives a path.
const { app, dialog, screen, shell, BrowserWindow } = require("electron");
const path = require("node:path");
const fs = require("node:fs");

const NAME = "Custom Characters";
const START = { game: null, vodka: null, folder: null, ask: true, blender: null, keepSize: true, bounds: null, maximized: false };  // what a reset puts back
const file = () => path.join(app.getPath("userData"), "settings.json");
const isFolder = (p) => {
  try {
    return fs.statSync(p).isDirectory();
  } catch {
    return false;
  }
};
const isFile = (p) => {
  try {
    return fs.statSync(p).isFile();
  } catch {
    return false;
  }
};

let kept = null;
function get() {
  if (kept) return kept;
  const read = (f) => {
    try {
      const o = JSON.parse(fs.readFileSync(f, "utf8"));
      return o && typeof o === "object" ? o : {};
    } catch {
      return {};
    }
  };
  const old = read(path.join(app.getPath("userData"), "blender.json")); // where Blender was kept before there were settings
  const now = { blender: old.blender, ...read(file()) };
  const text = (v) => (typeof v === "string" && v ? v : null);
  const size = now.bounds && ["x", "y", "width", "height"].every((k) => Number.isInteger(now.bounds[k])) ? now.bounds : null;
  return (kept = { game: text(now.game), vodka: text(now.vodka), folder: text(now.folder), ask: now.ask !== false, blender: text(now.blender), keepSize: now.keepSize !== false, bounds: size, maximized: now.maximized === true, work: text(now.work) });
}
function set(changes) {
  kept = { ...get(), ...changes };
  const to = file();
  fs.mkdirSync(path.dirname(to), { recursive: true });
  fs.writeFileSync(to + ".new", JSON.stringify(kept, null, 2));
  fs.renameSync(to + ".new", to);
}

// ---------- where install.py keeps its record ----------
// Which files in the game are its own, and the character on the shelf: VicePeds's work/installer. The .exe carries its own
// tools but must go on with that record, so each run from the project, or from a folder in it, writes down where it is.
function useWork(from) {
  if (process.env.CHARACTERSWAP_WORK) return;
  let work = null;
  for (let d = from; !work && path.dirname(d) !== d; d = path.dirname(d)) if (isFile(path.join(d, "work", "installer", "installed.json"))) work = path.join(d, "work", "installer");
  if (work && work !== get().work) set({ work });
  if (!work && get().work && isFile(path.join(get().work, "installed.json"))) work = get().work;
  process.env.CHARACTERSWAP_WORK = work || path.join(process.env.LOCALAPPDATA || app.getPath("userData"), "VicePeds", "installer");
}

// ---------- the game and VODKA ----------
// install.py looks for both the same way (settings()); what is chosen here goes to it in the environment.
function launcherPath(key) {
  try {
    const at = JSON.parse(fs.readFileSync(path.join(process.env.APPDATA || "", "app.skuza.vodka", "launcher-config.json"), "utf8")).paths[key];
    return typeof at === "string" && at ? at : null;
  } catch {
    return null;
  }
}
const launcherGame = () => launcherPath("gameDir");
// The folder of the vodka.exe the launcher starts: a VODKA unzipped somewhere else than %LOCALAPPDATA%\VODKA.
function launcherVodka() {
  const exe = launcherPath("larpExe");
  return exe && isFolder(path.join(path.dirname(exe), "mods")) ? path.dirname(exe) : null;
}
const gameFolder = () => process.env.CHARACTERSWAP_GAME || get().game || launcherGame() || "C:\\Games\\GTA6\\GTA6 Xbox";
const vodkaFolder = () => process.env.CHARACTERSWAP_VODKA || get().vodka || launcherVodka() || path.join(process.env.LOCALAPPDATA || "", "VODKA");
const hasGame = (p) => isFile(path.join(p, "packs.rpf")) && isFile(path.join(p, "game_scarlett_master.exe"));
const forTools = () => ({ ...process.env, ...(get().game ? { CHARACTERSWAP_GAME: gameFolder() } : {}), ...(get().vodka ? { CHARACTERSWAP_VODKA: vodkaFolder() } : {}) });

// ---------- the folder characters are saved in ----------
// VODKA's mods\Custom Characters, unless another was chosen. The game loads them from a folder of that name in the mods folder.
const usual = () => path.join(vodkaFolder(), "mods", NAME);
const folder = () => get().folder || usual();
const forGame = (p) => path.basename(p).toLowerCase() === NAME.toLowerCase() && isFile(path.join(path.dirname(p), "ViceHook.dll"));
// Someone who points at VODKA or its mods folder means the folder in it.
function meant(p) {
  for (const mods of [p, path.join(p, "mods")]) if (isFile(path.join(mods, "ViceHook.dll"))) return path.join(mods, NAME);
  return p;
}

const about = (findBlender) => ({
  game: gameFolder(), hasGame: hasGame(gameFolder()), vodka: vodkaFolder(), hasVodka: isFolder(path.join(vodkaFolder(), "mods")),
  hasHook: isFile(path.join(vodkaFolder(), "mods", "ViceHook.dll")),
  folder: folder(), chosen: !!get().folder, there: isFolder(folder()), forGame: forGame(folder()),
  ask: get().ask, keepSize: get().keepSize, blender: findBlender(),
});

function handle(ipcMain, findBlender, onPathsChanged) {
  const windowOf = (e) => BrowserWindow.fromWebContents(e.sender);
  const answer = (error) => ({ ...about(findBlender), ...(error ? { error } : {}) });
  ipcMain.handle("settings", async (e, what) => {
    try {
      const { action, value } = what || {};
      if (action === "ask" || action === "keepSize") set({ [action]: value === true });
      else if (action === "usualFolder") set({ folder: null });
      else if (action === "findBlender") set({ blender: null });
      else if (action === "reset") {
        set({ ...START });
        onPathsChanged?.();
        e.sender.reload(); // the page may not do that itself (will-navigate)
      }
      else if (action === "openFolder") {
        if (!isFolder(folder())) return answer("That folder isn't there.");
        const error = await shell.openPath(folder());
        if (error) return answer(error);
      } else if (action === "chooseFolder") {
        const { canceled, filePaths } = await dialog.showOpenDialog(windowOf(e), {
          title: "Choose your mods\\Custom Characters folder", buttonLabel: "Use this folder", properties: ["openDirectory", "createDirectory"],
          defaultPath: isFolder(folder()) ? folder() : undefined,
        });
        if (canceled || !filePaths.length) return answer();
        const to = meant(filePaths[0]);
        if (!isFolder(to)) fs.mkdirSync(to);
        set({ folder: to.toLowerCase() === usual().toLowerCase() ? null : to });
      } else if (action === "chooseGame" || action === "chooseVodka") {
        const game = action === "chooseGame", now = game ? gameFolder() : vodkaFolder();
        const { canceled, filePaths } = await dialog.showOpenDialog(windowOf(e), {
          title: game ? "Where is the game? Choose the folder with game_scarlett_master.exe" : "Where is VODKA? Choose the folder that has mods in it",
          buttonLabel: "Use this folder", properties: ["openDirectory"], defaultPath: isFolder(now) ? now : undefined,
        });
        if (canceled || !filePaths.length) return answer();
        let to = filePaths[0];
        if (game && !hasGame(to)) return answer("That isn't the game's folder: it has no game_scarlett_master.exe and packs.rpf.");
        if (!game && path.basename(to).toLowerCase() === "mods") to = path.dirname(to);
        if (!game && !isFolder(path.join(to, "mods"))) return answer("There is no mods folder in that one.");
        set(game ? { game: to } : { vodka: to });
        onPathsChanged?.();
      } else if (action === "chooseBlender") {
        const { canceled, filePaths } = await dialog.showOpenDialog(windowOf(e), {
          title: "Where is Blender? Choose blender.exe", properties: ["openFile"], filters: [{ name: "Blender", extensions: ["exe"] }],
          defaultPath: findBlender() || process.env.ProgramFiles,
        });
        if (canceled || !filePaths.length) return answer();
        if (path.basename(filePaths[0]).toLowerCase() !== "blender.exe") return answer("That isn't blender.exe.");
        set({ blender: filePaths[0] });
      }
      return answer();
    } catch (error) {
      return answer(error.message);
    }
  });
}

// ---------- the window's size ----------
// As it was left, if a screen still has that place.
function windowSize() {
  const { keepSize, bounds } = get();
  if (!keepSize || !bounds) return {};
  const area = screen.getDisplayMatching(bounds).workArea;
  const across = Math.min(bounds.x + bounds.width, area.x + area.width) - Math.max(bounds.x, area.x);
  const down = Math.min(bounds.y + bounds.height, area.y + area.height) - Math.max(bounds.y, area.y);
  if (across < 300 || down < 200 || bounds.y < area.y - 20) return { width: bounds.width, height: bounds.height };
  return bounds;
}
function keepWindow(win) {
  if (get().keepSize && get().maximized) win.maximize();
  win.on("close", () => {
    try {
      if (get().keepSize && !win.isMinimized()) set({ bounds: win.getNormalBounds(), maximized: win.isMaximized() });
    } catch {}
  });
}

module.exports = { useWork, get, set, gameFolder, forTools, folder, usual, isFolder, isFile, handle, windowSize, keepWindow };
