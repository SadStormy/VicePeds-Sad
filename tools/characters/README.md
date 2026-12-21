# New characters: mods\Custom Characters

Drop a `.character` file into `VODKA\mods\Custom Characters` and the next start of the game has that person in it, with a
model, skeleton, outfit and images of their own. Nobody is replaced. Take the file out and they are gone.

| Part | What it does |
| --- | --- |
| `make.py` | Makes a `.character` file from the importer's `.glb` (the **Save as new character** button), or from the character installed in Jason's place (`--installed`, `--shelf`). Builds with `tools/zdd/build.py` (preserving mapped physics/facial bones and `--keep-mouth` when facial rigging is active) and `tools/zdd/atlas.py` (emitting colour, normal, and optional PBR `shine` textures), then embeds `physics`, `facial`, and `materials` metadata inside the `GTA6CHAR` package. Puts the loader in VODKA's mods folder when it is missing or older. |
| `loader/` | `CustomCharacters.exe` (Rust). Merges the folder's files into `mods\rpf\common.rpf` and `mods\rpf\data\ttdb\ui\platform.ttpf` (including optional `shine` maps), and writes runtime sidecar profiles (`loader\physics.json`, `loader\facial.json`, `loader\materials.json`) for `VicePeds.asi`. `load` does that; `check` only reads files and says if they are good. |
| `loader/CustomCharacters.cpp` | `mods\CustomCharacters.dll`. VODKA loads the .dll mods by name before the game, so this runs the loader before `vicerpf_mods.dll` lists `mods\rpf`. |
| `outfit.py`, `store.py`, `hashes.py` | Parts of `make.py`: the outfit file (including optional 4th `SHINE` texture hash for `_0x9D1000D8`), the image store, and the game's hashes of names. |

Times: 2 characters 0.3 s, 26 characters 0.8 s, nothing changed 0.02 s.

What the loader guards against: damaged, cut or foreign files and two files with the same id are skipped with a reason
(`loader\log.txt`, and the F3 menu). Another mod's `common.rpf` is kept in `loader\base`, built on, and put back when there are
no characters. If anything fails, its files are taken out and the game starts without characters. `loader\off.txt` (the
menu's switch) turns it off.

Limits: 500 characters. Both male (Jason) and female (Lucia) skeletons are supported (`.character` format v1 and v2). They walk with the body of the template ped they are copied from
(`cs_lance_the_dancer` / female counterpart), so a giant still fits through gaps. `common.rpf` grows by about 2 to 4 MB a character.

Build: `tools\build.ps1` does it all. By hand: `cargo build --release` in `loader/` (it uses `external/vicerpf-carve`, vicerpf with
`patches/vicerpf-carve.patch`), and the CMake target `CustomCharacters`.
