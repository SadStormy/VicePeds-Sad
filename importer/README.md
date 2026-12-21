# VicePeds Importer

Step 2 of VicePeds. A desktop app: drop in a character (OBJ, FBX, glTF, VRM, `.blend` and more, see Formats) and it fits the character
onto GTA VI's male (Jason) or female (Lucia) skeleton, configures dynamic physics bones, per-material PBR presets, and facial blendshapes/rigging,
and **puts it into the game** with its own textures, shine/material atlas, and runtime physics/facial profiles.

## Run

Needs Node.js. Installing into the game also needs Python 3.10 or newer with Pillow (`python -m pip install pillow`),
the game folder VODKA's launcher uses, and about 7 GB free.

```
npm install
npm start
```

`npm install` asks before running esbuild's and Electron's install scripts. Allow both with
`npm install-scripts approve esbuild electron`, then `npm rebuild esbuild electron`.

## As a program

`npm run exe` makes the folder `VicePeds Importer` beside this one, with **VicePeds Importer.exe** in it
(`tools/make-exe.mjs`; `tools/exe_icon.py` puts the icon on). It carries Electron and the tools it needs, so the whole folder can be
moved; the .exe alone can't. Installing still needs Python 3.10 or newer with Pillow. Run it again after changing the importer.
It shares its settings and remembered models with `npm start`, and goes on with the record in `work/installer` (the project writes
down where that is, see `useWork` in `electron/settings.cjs`).

## Use

1. **Drop a character** anywhere in the window, or click the drop box. A model without bones
   opens the rigging screen, see below. Textures next to the model, or in folders under
   it, are found by themselves. If they're somewhere else, drop them together with the model.
2. **Check the bone mapping** on the right. The importer matches bones by name and knows Mixamo, Unreal, Unity / VRM
   / VRoid, Character Creator, Daz, Blender Rigify, 3ds Max Biped, numbered Bip_ rigs, Japanese MMD names in supported files, Source, GTA V and GTA VI naming. VRM 0.x and 1.0 humanoid roles can identify joints with arbitrary names. To replace a saved map, click **Map automatically**. Rows marked `*`
   are needed. Pick any other bone from a row's list to change it. Changes are remembered for that skeleton.
3. **Pick the game skeleton**: male (Jason's) or female (Lucia's). **Height** keeps the model's own height, uses the
   game character's, or a height you type.
4. **Configure Physics, Materials, and Face** (optional): open **Physics bones** (`P`) to auto-map and tune dynamic jiggle bones (hair, cloth, chest, tails, VRM SpringBones), **Textures & Materials** (`X`) to assign PBR Material Presets and drop ORM/roughness/metallic/emissive maps, and **Face & Blendshapes** (`V`) to preview/calibrate lip-sync, blinks, eye gaze, and morph-to-bone facial synthesis.
5. **Test motion** moves the fitted model (arms up, elbows, marching, head turn, fists) to show how it bends, with live jiggle physics simulation.
   **Game animations** (`A`) plays the game's own animations on it, see below.
6. **Install…** puts the character into the game. Close the game first. It takes a minute or two: it combines the
   colour, normal, and PBR shine textures, builds the game's files (protecting mapped physics and facial bones), packs them, reads them back to check them, and only then changes anything in
   VODKA's `mods\rpf` (along with runtime `VicePeds.physics.json`, `VicePeds.facial.json`, and `VicePeds.materials.json` sidecars). The same window has **Back to normal Jason**, and **Bring back …** for the character before
   this one. One earlier character is kept; the window says so before it deletes an older one.
7. **Export…** saves a `.glb`, named from the model (`average_man.glb`), including `characterswap` metadata for physics, material presets, and facial mapping plus preserved morph targets. The Save dialog opens in the Custom Characters
   folder (see Settings), where the plugin's menu lists it as "Average Man".

The bar at the top shows where you are: **Load**, **Map bones**, **Check fit**, **Install**. A summary above the
bone list says how many of the needed bones are mapped and names any that are missing. Beside the fitted model a
ruler shows its height (pink) against the game character's (aqua).

**Neon lights** adds pink and aqua rim lights; turn it off (L) for neutral light when judging colours.

| Key | Does |
| --- | --- |
| O | open a character |
| 1 / 2 / 3 | Original / Both / Fitted |
| Space | test motion on or off |
| B, G, L | bones, game skeleton, neon lights |
| F | frame the view |
| R | rig the model; then Enter rigs it, Esc cancels, Ctrl+Z undoes a drag |
| P | Physics bones (jiggle) panel |
| X | Textures & Material Presets panel |
| V | Face & Blendshapes panel |
| I | install into the game |
| E | export |
| , | settings |
| ? | the shortcut list |

**Save as new character** (in the Install window) makes a new person instead of replacing Jason: a `.character` file in VODKA's
`mods\Custom Characters`, which the game loads at its next start (including shine textures and runtime physics, facial, and material profiles). The game may stay open while it saves. See
[tools/characters](../tools/characters/README.md).

## Settings

The cog at the top right, or the comma key.

- **Game folder** and **VODKA folder**: found by themselves (the game folder is the one VODKA's launcher uses). Choose them if they
  are somewhere else.
- **Custom Characters folder**: where **Save as new character** and **Export** put their files. It is VODKA's `mods\Custom Characters`
  until you choose another. Choosing VODKA's folder or its `mods` folder means the one inside. The game only loads characters from a
  folder of that name in the mods folder, and the window says so when you choose one elsewhere.
- **Export straight into that folder**: Export saves without asking. A file of the same name is kept: the new one gets a number.
- **Game skeleton / Height to start with**, for when the importer opens.
- **Keep the view's buttons as I left them**, **Sunset behind the model**, **Faster view** (fewer pixels), and the window's size.
- **Blender**: which one opens `.blend` files, if the one that was found isn't right.
- **Remembered models**: forget the bone mappings, placed joints and rigs that are kept for models you opened.

What the app needs itself is in `settings.json` in its data folder (`electron/settings.cjs`), the rest in the page's localStorage
(`src/settings.js`).

## The look

Vice City at dusk, kept quiet: flat plum panels, pink for what you do, aqua for what is on or done, peach for warnings. All
styles are in `index.html`, colours at the top under `:root`. The logo is `art/logo.png`, and `art/icon.ico` for Windows. The sunset and palms in `art/` are drawn by
`tools/make-art.mjs` (`node tools/make-art.mjs` redraws them). They sit behind the 3D view, which is see-through, and dim once
a model is loaded. The colours of the bone lines, joints and lights are in `src/viewer.js` and `src/main.js`.

## Game look

The view shows each part using its resolved **Material Preset** (`src/look.js` and `src/materialpresets.js`, matching the PBR shine atlas built by
`tools/zdd/atlas.py`): cloth, organic skin, leather, glossy plastic/vinyl, metal/chrome, wet eye, emissive glow, hair cutout, and clear glass.
**Game look** (T) toggles between this game preview and the model's raw source materials. A part whose colour image is
blank white is named under Checks: it will be white in the game.

## Game animations

**Game animations** (A) lists all 52,923 animation sets in the game's `anim.rpf`, straight from the game files, which are only
read. Search by words (each must start a word in the name), or use a quick pick; a set opens into its clips, and a clip plays
on the fitted model. **Stay in place** leaves out the walking; the bar scrubs. Sitting and lying clips count their height from a
seat that isn't here, so their first pose is set down on the floor. Nothing that plays changes what is exported or installed.

`src/clips.js` reads the clip dictionaries (`.zcd`); the layout is in its comments. Bones turn exactly as the game says; only
the hips also move, to the model's size. Not read: faces, props, and the cutscene animations in `story000.rpf`. The game also
bends feet to the ground and blends clips, which the preview doesn't. Checked: 9,654 clips from 360 sets read without an error,
every stored check value met.

## Physics bones (jiggle)

**Physics bones** (`P`) maps secondary dynamic bones (breasts, hair strands, ponytails, skirts, capes, tails, ears, accessories, and VRM 1.0 `VRMC_springBone` / VRM 0.x `secondaryAnimation` chains) onto verified GTA VI skeleton bones (`SEC_L/R_Full_Breast`, `Ponytail_Root`, `EarRig_*`, `BM_L/R_Butt`, `Tuck_L/R_Tgt`, `PH_BackpackPlayer`, etc., up to 20 per character).

- **Auto-detect** reads VRM spring chains first, then classifies remaining weighted secondary bones by name across English and Japanese rigs.
- Each bone has a preset (`Soft tissue`, `Loose hair`, `Ponytail`, `Cloth`, `Accessory`) plus live tuning for **Stiffness**, **Damping**, **Gravity**, **Max angle**, and optional **Stretch**.
- **Shake test** and **Test motion** (`Space`) run a live 120 Hz spring-pendulum preview (`src/physics.js`) matching the runtime solver in `plugin/src/jiggle.cpp`.
- Mapped physics bones are preserved by `tools/zdd/build.py` (never merged away during bone reduction) and driven in-game by `VicePeds.asi` via ViceHook `pedBoneRotationSet` / `pedBoneTransformSet` (toggleable in the F3 Settings menu).

## Textures & Material Presets

**Fix textures / Materials** (`X`) lists the model's parts with their textures and per-material **Material Preset** (`src/materialpresets.js`, `src/texturepanel.js`).

- **13 Material Presets & Controls**: **Cloth**, **Organic skin (SSS)**, **Leather**, **Glossy plastic**, **Metal / Armor**, **Wet eye**, **Emissive / Neon**, **Hair / Fur / Alpha Cutout**, **Alpha Cutout / Lace**, **Glass / Translucent Alpha**, **Cel / Toon (Anime)**, **Anime Skin (Cel + SSS)**, and **Anime Hair (Cel + Alpha)** — plus quick buttons **Auto presets** (auto-detects VRM 0.x/1.0 MToon shaders, PBR maps, and names), **Anime Cel**, and **Classic**.
- Fine-tune per part: **Alpha Mode** (`OPAQUE` / `MASK` / `BLEND`), **Opacity**, **Skin SSS** strength & tint, **Emissive** intensity & tint, **Cel Toon** toggle, **Cel Bands**, **Cel Rim**, **Ink Outline**, **Roughness**, **Metallic**, and **Specular**, with live GLSL preview in `src/look.js`.
- `tools/zdd/atlas.py` preserves real **RGBA alpha** (with non-premultiplied RGB bleed dilation to prevent dark mipmap halos), builds `shine.png` (`_0x9D1000D8`), optional `emissive.png` & `material_mask.png`, and writes full Alpha/SSS/Emissive/Cel profiles to `materials.json` for `VicePeds.asi` and the required **`ViceCel.asi`** Core mod (`celshading/`).
- **From images** (`.png` `.jpg` `.webp` `.bmp` `.gif` `.tga` `.tif`): drop them on the window or choose them, and they go on the parts they
  are named after. Opening the panel does the same with images in the model's own folder, for parts that have none. Where the names say
  nothing, nothing is guessed: click the part, in the list or on the model, and then its image, or drop the image on the part. Surface
  images (`_N`, `_Normal`) and PBR maps (`_ORM`, `_Roughness`, `_Metallic`, `_Emissive`, `_Opacity`) are recognized automatically.
  **Flip image** is for one that sits upside down. A model without texture coordinates can't take images. `src/texturepanel.js` is the
  panel, `matchPictures` in `src/materials.js` and `pbrRole` in `src/materialpresets.js` handle matching.
- **From .blend file**: exporting from Blender keeps only colours that are one plain image; what a material works out with nodes is lost.
  This gets it back from the `.blend` file: the one beside the model under its name, one dropped on the window, or one you choose. It needs
  Blender (found in Program Files and Steam libraries, or asked for once), takes from seconds to a minute, and runs with the file's own
  scripts switched off. The `.blend` file is only read.

`tools/blender/fix_textures.py` bakes each material that isn't plain into a colour and a surface image on the model's own texture
coordinates; `src/textures.js` puts them on the model. Clear glass overlays are removed unless assigned the `Glass / Visor` preset.
Export or install to keep the result: the model's file stays as it was. Left alone, with the reason under Checks: materials the
`.blend` file lacks or whose images are missing from it, and textures that repeat across single faces.

## Face & Blendshapes

**Face & Blendshapes** (`V`) maps morph targets (ARKit 52, VRM 0.x/1.0 expressions, VRChat `vrc.v_*`, CC4/DAZ, and Japanese MMD shapes) and source facial bones onto GTA VI's real facial rig (`FB_Jaw`, `FB_L/R_Eyeball`, `FB_Retargeting_L/R_EyeLid`, `FB_Retargeting_L/R_EyebrowInner`, `FB_Retargeting_L/R_LipLower`, etc.; `src/facemap.js`, `src/facepanel.js`).

- **Bake morphs to GTA VI facial bones** (on by default): converts blendshape vertex displacements into skin weights on GTA VI's facial bones so RAGE 9's bone-only `.zdd` mesh format animates jaw/lip-sync, blinks, brows, and smiles in-game, while keeping transformed `morphAttributes` in exported `.glb` files.
- **Keep mouth / teeth / tongue** (`--keep-mouth`): preserves interior mouth meshes when a jaw/viseme rig is present.
- **Test speech** and live sliders (Jaw, Blink, Smile/Frown, Brows, Eye gaze X/Y) preview both real morph targets and synthesized facial bones in the viewport.
- In-game, `plugin/src/facial.cpp` drives player, NPC, and cutscene lip-sync (polling speech/phone/shooting/ragdoll/dead natives plus `nativeWatch` hooks on `PLAY_FACIAL_ANIM` and `PLAY_PED_AMBIENT_SPEECH_NATIVE`), blinks, gaze, and F3 mood presets.

## Formats

| File | Comes with |
| --- | --- |
| `.fbx` `.glb` `.gltf` `.vrm` | model, textures, skeleton |
| `.blend` | the same, read through Blender (it must be installed); what is visible in the file, scripts in it stay off |
| `.obj` | model, and its `.mtl` and textures from the same folder; no skeleton |
| `.dae` `.usdz` | model, textures, a skeleton if it has one |
| `.3ds` | model, textures |
| `.ply` | model, painted colours or one texture |
| `.stl` | the shape only |

Models without a skeleton go to the rigging screen.

**OBJ:** drop just the `.obj`. Its `.mtl` is found by the name it gives; if that was changed, by the model's name, or because it's the only one
there. Paths in it that point at another computer are looked up by file name, here and up to three folders down, and a picture that was saved as
another type counts too. Materials still without a texture get one with a matching name (`Body_BaseColor.png` for `Body`); Checks says
when that happened. Pictures that don't clearly belong are left alone.

**Painted colours** (on the points themselves, as sculpting programs and scans save them) become a small texture, as the game only knows those.

Dropping the `.blend` file of the model that's open brings its colours back (see Fix textures); any other `.blend` is opened.
Textures in `.dds` files can't be read: save them as `.png` under the same name.

## Rig a model

A model without a skeleton opens this by itself; **Rig model** (R) opens it for any model, and replaces the bones of one that has them.

1. The importer stands the model up and puts a dot on the chin, groin, shoulders, elbows, wrists, knees and ankles. If it lies down,
   stands on its head or looks away, use **Tip over** and **Turn**.
2. Drag the dots that are off. From the front a dot keeps to the middle of the limb; from the side a drag sets its depth.
3. **Rig it** builds 22 bones and the skin weights, and the rest goes on as for any rigged model.

**Stiff parts** keeps separate plates from bending, for robots and armor. The dots are remembered per file.

It is made for shapes like a person's: two arms, two legs, a head. Best is a pose with the arms away from the body. Where arms or legs
touch something (a coat, a weapon, long hair), check the test motion. The hands get no finger bones; add them with **+** (below).

How (`src/rig.js`): the model is filled with small cubes (about 190 along its height), and each bone's distance to every cube is measured
through the solid, so an arm beside the hip doesn't pull on the leg. Small separate pieces never follow two limbs at once.

## Place joints by hand

Press **Place joints** (J), or the target button beside a joint in the list. Click a joint's dot, then drag its arrows or type where
it goes. **Move the other side the same way** keeps left and right alike. Undo with Ctrl+Z.

A joint the model has no bone for has a **+** button: it adds the joint where the game's proportions suggest, and gives it the skin
beyond it. This works for the neck, forearms, hands, calves, feet, toes, shoulders and fingers. Hips, head, upper arms and thighs need
a bone of the model's.

**Camera to joint** (C) flies to a joint when you add or pick it. Places are remembered per model, and follow its height.

## What the fit does

1. Turns the model upright, facing forward, left side on +X (the game's model space), in metres. Centimetres and
   other units are detected from the height. Z-up models are turned.
2. Poses the limbs and fingers into the game's rest pose (an A-pose with slightly bent fingers) using the model's own
   skin, the way you'd apply a pose as the new rest pose in Blender.
3. Moves the game skeleton's joints onto the model's joints and keeps the game's bone orientations. Game animations
   turn bones, so this is what makes them move the model the way they move the game's characters. The model's spine
   (usually 3 bones) is spread along the game's 7, the neck along its 3. Bones the model has no match for (palm,
   muscle, clothing and face helpers) are placed in proportion.
4. Moves the skin weights: each model bone's weights go to the game bone it's mapped to (including mapped physics
   bones and source facial bones). Spine and neck weights are blended along the game's spine and neck by height.
   Unmapped extra bones give their weights to the nearest mapped bone above them. At most 4 weights per vertex.
5. Preserves transformed morph targets (`morphAttributes.position` / `normal`) in the exported `.glb` and synthesizes
   GTA VI facial bone weights (`FB_Jaw`, `FB_Retargeting_*_EyeLid`, `FB_Retargeting_*_Eyebrow*`, `FB_Retargeting_*_Lip*`)
   so RAGE 9's bone-only `.zdd` mesh format animates expressions and lip-sync in-game.

three.js reads at most 4 bone weights per vertex, so models with more lose the smallest ones.

## Tested

- Blocky test characters with Mixamo names, Unreal names, and Z-up (`npm run test-models` writes them to
  `test-assets/`): mapped fully, units and orientation detected, posed from T-pose into the A-pose. The test motion
  bends them correctly.
- Jason's own SixNG export: comes back the same. Every vertex within 1 µm, every bone within 0.5 mm, and the same
  skin weights on all 48,184 vertices.
- Exporting and importing the export again changes nothing.
- The desktop app loads Jason's 40 textures from the folder beside the model, and refuses files outside it.
- `npm test` checks the bone name matcher (71 names + Rigify/Meshy/Bip/VRM), joint placing, auto-rigging, `.mtl`/texture matching,
  jiggle physics (`test-physics.mjs`), material presets (`test-materials.mjs`), and facial blendshapes/rig synthesis (`test-facial.mjs`).
- Formats: one character saved as OBJ (with its .mtl, with a renamed one full of dead paths, and with none), DAE, 3DS, STL, PLY, USDZ and
  .blend, all opened in the app. `npm test` checks .mtl reading, finding textures and painted colours.
- Rigging: `npm test` rigs the blocky characters and checks the joints, the mapping and the weights. Real models without their bones
  (Jason, Spider-Man, an Optimus Prime, and an FBX) were rigged in the app; Jason's was then built into a `.character` file, which passed
  its checks. Compared with the rigs they came with, Jason and Spider-Man share 84 to 88% of their weights. Optimus needs his dots
  moved by hand. Not seen in the game yet.
- Installing, worked through the app's own buttons into a stand-in VODKA folder: a rigged FBX from Meshy (no
  textures), a .glb with 16 textures, and Jason's SixNG export (14 materials, 40 textures, 370 bones joined into 210).
  Also bringing back, normal Jason, and the game being open before and during an install.
- In the game: the .glb with 16 textures (the same files, put in by hand).

**Not tested yet:** the other two in the game.

## What the install can't do yet

- Models over 5 m can look choppy when they move in the game (a 9.15 m one did; the cause isn't settled). The importer warns under
  Fit and in the Install window (`TALL` in `src/main.js`).
- Single-carrier `hair_cutout` / `glass` transparency depends on the target RAGE 9 shader carrier (`tools/zdd/material_probe.py` inspects game `.zdd` / `metaped_textures_*.zmt` carriers; opaque carriers still flatten alpha to the average colour while packing per-material roughness/metallic/specular into the PBR `shine.png` atlas).
- A texture that repeats inside one triangle is cut at its edge.
- Clothes that Jason shares with other characters can show over him when a mission dresses him in them.
- After a game update, install again: the window says when that's needed.
- **Collision that fits the model** gives Jason a body of the model's size: what he bumps into, and where bullets and cars hit him.
  It needs the model's own proportions. A giant won't fit through doors.
- **Keep the model's own proportions** gives Jason a skeleton with the model's bone lengths, so a model built unlike him isn't
  bent to fit. Ticked by default; seen in the game with Shrek. Without it the model is reshaped onto Jason's joints.

It stops when another mod has its own `packs.rpf` or `ttdb_peds_3_3.ttpf` in `mods\rpf`. The details of a failure are in
`last_error.txt` in `%LOCALAPPDATA%\VicePeds\installer` (`work/installer` when run from a project that has one).

## Files

```
electron/main.cjs            window, texture access beside the model, save dialog, starting install.py
electron/preload.cjs         what the page may ask the app for
index.html                   the page and its styles
src/main.js                  the interface
src/source.js                loading models, VRM SpringBone/expression metadata, textures, checks
src/formats.js               OBJ, Collada, STL, PLY, 3DS and USDZ
src/materials.js             .mtl files, and finding textures by name
src/materialpresets.js       9 PBR Material Presets, PBR map role detection, serialization
src/look.js                  preset-aware Game Look preview materials
src/paint.js                 painted colours as a texture
src/bonemap.js               bone name matching and the slots to map
src/physics.js               dynamic bone (jiggle) auto-detection, GTA VI slot pool, 120 Hz spring preview
src/physicspanel.js          the Physics bones (P) panel
src/facemap.js               ARKit/VRM/VRChat/MMD facial mapping, morph-to-bone synthesis, live speech preview
src/facepanel.js             the Face & Blendshapes (V) panel
src/texturepanel.js          the Textures & Material Presets (X) panel
src/rig.js                   a skeleton and skin weights for a model without them
src/rigpanel.js              the rigging screen
src/fit.js                   the fit (bones, weights, morphs, physics/materials/facial metadata)
src/motion.js                the test motion
src/clips.js                 reads the game's animations
src/gameanims.js             the Game animations panel, and a clip on the fitted model
src/viewer.js                the 3D view
src/exporters/               the exporters
../tools/zdd/install.py      installing: atlas.py (textures & shine), build.py (game files), vicerpf (packing), probes
data/skeleton_*.json         the game skeletons, from SixNG exports (npm run skeletons)
tools/                       skeleton extraction, test models, unit test suites
```

`npm run skeletons` rebuilds `data/` from SixNG's `work/out` folder (path at the top of
`tools/extract-skeleton.mjs`).
