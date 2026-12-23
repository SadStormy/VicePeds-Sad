// Puts the importer in a folder of its own with VicePeds Importer.exe: node tools/make-exe.mjs (npm run exe).
// It is the Electron from node_modules with the logo on it, and under resources/app the same folders as here, as far as
// the importer needs them. The folder can be copied anywhere. Installing into the game still needs Python with Pillow.
import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { fileURLToPath } from "node:url";

const NAME = "VicePeds Importer";
const importer = path.join(path.dirname(fileURLToPath(import.meta.url)), ".."), root = path.join(importer, "..");
const out = path.resolve(process.argv[2] || path.join(root, NAME)), app = path.join(out, "resources", "app");
const electron = path.join(importer, "node_modules", "electron", "dist");
const version = JSON.parse(fs.readFileSync(path.join(importer, "package.json"), "utf8")).version;

if (fs.existsSync(out)) {
  // Only ever a folder that this made.
  if (!fs.existsSync(path.join(app, "made-by-make-exe.txt"))) throw new Error(`${out} is there already, and isn't one of these.`);
  fs.rmSync(out, { recursive: true });
}
fs.cpSync(electron, out, { recursive: true, filter: (f) => !/default_app\.asar$/.test(f) && !(/[\\/]locales[\\/]/.test(f) && !/en-US\.pak$/.test(f)) });
const copy = (rel, filter) => {
  const from = path.join(root, rel);
  if (!fs.existsSync(from)) throw new Error(`Missing, build it first: ${from}`);
  fs.cpSync(from, path.join(app, rel), { recursive: true, filter });
};
fs.mkdirSync(app, { recursive: true });
fs.writeFileSync(path.join(app, "made-by-make-exe.txt"), "Made by importer/tools/make-exe.mjs. Making it again replaces this folder.\n");
// The same name as in importer/package.json: the settings and remembered models are kept under it, so both share them.
fs.writeFileSync(path.join(app, "package.json"), JSON.stringify({ name: "characterswap-importer", version, main: "importer/electron/main.cjs" }, null, 2));
for (const rel of ["electron", "art", "data", "index.html"]) copy(`importer/${rel}`);
copy("importer/dist/app.js");
for (const rel of ["tools/zdd", "tools/characters", "tools/blender"])
  copy(rel, (f) => fs.statSync(f).isDirectory() ? !/__pycache__|[\\/]loader$/.test(f) : /\.py$/.test(f) && !/[\\/](test_|size_test|setup\.py)/.test(f));
for (const rel of ["tools/characters/loader/target/release/CustomCharacters.exe", "build/Release/CustomCharacters.dll", "build/Release/ViceCel.asi", "celshading/ViceCel.manifest.ini", "celshading/shaders/cel_core.hlsl", "build/Release/ViceMaterials.dll", "build/Release/ViceMaterials.asi", "materials/ViceMaterials.manifest.ini", "build/modloader/Release/vicerpf_mods.dll", "external/vicerpf/target/release/vicerpf.exe",
  "external/vicerpf-carve/target/release/vicerpf.exe", "tools/data/names.txt", "tools/data/kits.json", "LICENSE", "THIRD-PARTY-NOTICES.md", "licenses/rust-crates.txt"]) copy(rel);

const exe = path.join(out, `${NAME}.exe`);
fs.renameSync(path.join(out, "electron.exe"), exe);
const r = spawnSync("python", ["-I", path.join(importer, "tools", "exe_icon.py"), exe, path.join(importer, "art", "icon.ico"), NAME, version], { encoding: "utf8" });
if (r.status !== 0) throw new Error(`The icon didn't go on: ${r.stderr}`);
let size = 0;
for (const f of fs.readdirSync(out, { recursive: true, withFileTypes: true })) if (f.isFile()) size += fs.statSync(path.join(f.parentPath, f.name)).size;
console.log(`${exe}\n${Math.round(size / 1048576)} MB in the folder`);
