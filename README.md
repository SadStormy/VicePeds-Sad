<p align="center"><img src="docs/images/logo.png" width="150" alt="VicePeds logo"></p>
<h1 align="center">VicePeds_Sad</h1>
<p align="center">Play GTA VI as anyone, including characters you bring yourself.</p>
<p align="center">
  <a href="https://github.com/FrosttysBots/VicePeds/releases/latest"><b>Download</b></a> ·
  <a href="#installation">Installation</a> ·
  <a href="#your-model-in-the-game-start-to-finish">Model to game</a> ·
  <a href="#usage">Usage</a> ·
  <a href="#supported-files">Supported files</a> ·
  <a href="#important-info">Important info</a> ·
  <a href="#troubleshooting">Troubleshooting</a>
</p>

![The VicePeds menu in front of a Vice City sunset](docs/images/Spiderman-Preview-Menu.png)
![Spiderman In Game](docs/images/Spiderman-In-The-World.png)

VicePeds works as three tightly integrated pieces:

| | What it does |
| --- | --- |
| **ViceCel Core (`ViceCel.asi`)** | **Required before launching the game.** D3D12 Core rendering mod (using ViceHook `presentRegister`) providing **Cel Shading (Toon / Anime)**, **Skin Subsurface Scattering (SSS)**, **Emissive HDR bloom**, and **Alpha cutout edge refinement** (`F4` cycles presets anytime). See [celshading/README.md](celshading/README.md). |
| **VicePeds Mod (`VicePeds.asi`)** | In-game menu (**F3**) for ~1,400 game peds and custom characters, plus real-time **Jiggle Physics**, **Facial animation & lip-sync**, and live **ViceCel Core** material control. |
| **VicePeds Importer** | Windows desktop app. Drop in a 3D character (`.fbx`, `.glb`, `.gltf`, `.vrm`, `.blend`, `.obj`, etc.), map humanoid/physics/facial bones, tune Alpha/SSS/Emissive/Cel materials, and install into GTA VI. |

> **Story mode only.** VicePeds is for offline play with your own copy of the game. It contains no game files.

---

## Installation

### What you need

| | For | |
| --- | --- | --- |
| Windows 10 or 11, 64-bit | all | |
| Your own copy of GTA VI for Xbox Series, version **1.0.2.1** | all | Other versions won't work |
| [VODKA](https://github.com/skuza-oss/vodka) | all | What runs the game on your PC. Start the game with it once before adding mods |
| [ViceHook](https://github.com/0x000NULL/vicehook/releases) **0.14.0 or newer** | the mods | Loads `ViceCel.asi` (D3D12 `presentRegister`), `VicePeds.asi`, and bone-pose hooks |
| **ViceCel Core (`ViceCel.asi`)** | **required** | Included in `VicePeds-Mod-*.zip` and `ViceCel-Core-*.zip`; must be in `mods\` before launching |
| [Python](https://www.python.org/downloads/) 3.10 or newer, with Pillow | the importer | Builds the game files |
| About 7 GB of free space | the importer | Only for putting a character in Jason's or Lucia's place |
| [Blender](https://www.blender.org/download/) (free) | optional | Only for `.blend` files |

### 1. The mod (and required ViceCel Core mod)

1. **Close the game.**
2. Install **ViceHook** by following [its own steps](https://github.com/0x000NULL/vicehook#install).
3. Download **`VicePeds-Mod-….zip`** (and/or **`ViceCel-Core-….zip`**) and unzip it.
4. Open VODKA's mods folder: paste this into File Explorer's address bar and press Enter.
   ```
   %LOCALAPPDATA%\VODKA\mods
   ```
5. Copy **everything inside the zip's `mods` folder** into it, ensuring **`ViceCel.asi`** (and `ViceCel\cel_core.hlsl`) are present **before launching the game** (`CustomCharacters.dll` checks for `ViceCel.asi` pre-launch). If Windows says `vicerpf_mods.dll` is there already, replace it:
   VicePeds' copy does the same job for other mods too, and it also works when VODKA and the game are on the same drive.

It should look like this:

```
VODKA\mods\
├── ViceHook.dll               from ViceHook (0.14.0+)
├── ViceCel.asi                REQUIRED Cel Shading / Skin SSS / Emissive / Alpha Core mod
├── ViceCel\cel_core.hlsl      editable HLSL SM 5.0 shader (optional; embedded fallback built in)
├── VicePeds.asi               the menu, jiggle physics, facial animation, and ViceCel bridge
├── CustomCharacters.dll       pre-launch ViceCel check + loads custom characters before game start
├── vicerpf_mods.dll           lets the game open changed files
└── Custom Characters\         your .character files go here
    └── loader\
```

6. Start the game. This shows up when you load in:

<p align="center"><img src="docs/images/menu-welcome.jpg" width="520" alt="A notice in the game: VicePeds, press F3 to open the menu"></p>

### 2. The importer

1. Install **Python** from [python.org](https://www.python.org/downloads/). On the first page of its setup, tick
   **Add python.exe to PATH**.
2. Open **Command Prompt** (press Start and type `cmd`) and run:
   ```
   python -m pip install pillow
   ```
3. Download **`VicePeds-Importer-….zip`** from the [latest release](https://github.com/FrosttysBots/VicePeds/releases/latest) and unzip it
   anywhere. Keep the whole folder together, because the `.exe` needs the files beside it.
4. Open **VicePeds Importer.exe**. Windows may say it doesn't know the app, because it isn't signed. If you trust it, choose
   **More info**, then **Run anyway**.
5. Click the **cog** at the top right. **Game folder** and **VODKA folder** should both say *Found*. If one doesn't, click
   **Choose…** and show it where.

![The importer's settings, with the game and VODKA folders at the top](docs/images/importer-settings.jpg)

### Updating and removing

- **Update:** close the game, then copy the new files over the old ones. Your settings and characters stay.
- **Remove a custom character:** take its file out of `Custom Characters`.
- **Remove everything:** if you put a character in Jason's or Lucia's place, first use **Install… → Back to normal Jason** (and **Lucia**) in the importer.
  Take your files out of `Custom Characters` and start the game once, so the loader can clean up. Then close the game and delete
  `VicePeds.asi`, `VicePeds.ini`, `CustomCharacters.dll` and the `VicePeds` and `Custom Characters` folders. Leave
  `vicerpf_mods.dll` if another mod uses it.

## Your model in the game, start to finish

The short version of everything below. Do the [installation](#installation) once first.

1. **Open VicePeds Importer.exe** and click the **cog** at the top right. Check that **Game folder** and **VODKA folder** both say
   *Found*. If one doesn't, click **Choose…** and pick it. Your characters are saved into that VODKA folder.
2. **Drop your model into the importer** (`.glb`, `.fbx`, `.obj`, `.blend` and [more](#3d-models)). Drop its textures in with it
   if they aren't in the same folder.
3. **Wait for the bar on the right to fill up.** That means the bones are matched. If your model has no skeleton, click
   **Rig it** first ([how](#if-your-model-has-no-skeleton)).
4. **Click Install…**, type a name and click **Save as new character**. Wait until it says the character is saved.
5. **Check the file is there.** Open your VODKA folder, then `mods\Custom Characters`. You should see
   **`Your Name.character`**. That file is your character.
6. **Start the game** (or restart it, if it was open). Characters are only loaded when the game starts.
7. In the game, press **F3** and open **Custom Characters**. Pick yours to play as them, or to put them in front of you.

```
VODKA\mods\
├── VicePeds.asi
├── CustomCharacters.dll
├── vicerpf_mods.dll
└── Custom Characters\
    ├── Your Name.character     ← made by "Save as new character"
    └── loader\
        └── log.txt             ← what the last start of the game loaded
```

---

## Usage

### Make a character

**1. Drop your model into the importer.** Textures beside it are found by themselves.

![The importer's start screen: drop in a character](docs/images/importer-start.jpg)

**2. Check the fit.** The importer matches your model's bones to the game's. When the bar at the right is full, you're good. Your
original is on the left, the version for the game on the right.

![A character fitted to the game's skeleton, next to the original](docs/images/importer-fit.jpg)

**3. Watch it move.** **Test motion** bends everything once. **Game animations** plays the game's own walks, fights and dances on
your character, read from your copy of the game.

![A character running with one of the game's animations](docs/images/importer-animations.jpg)

**4. Click Install…** and choose how it goes into the game.

![The install window](docs/images/importer-install.jpg)

| Button | What happens |
| --- | --- |
| **Save as new character** (recommended) | Makes a new person in `Custom Characters`. Nobody is replaced, and you can have up to 500. The game loads them the next time it starts |
| **Install** | Replaces Jason or Lucia with your character everywhere: pick **Jason** or **Lucia** at the top. Each keeps their own, so Jason can be one character and Lucia another. **Back to normal** undoes it for the one picked. The game has to be closed |

You can share `.character` files: anyone with the mod can drop one into their own `Custom Characters` folder. Only share models you
have the right to share.

### If your model has no skeleton

The importer makes one. It puts dots on the joints; drag any that are off, then click **Rig it**. Tick **Stiff parts** for robots and
armor.

![Placing the joints of a model without a skeleton](docs/images/importer-rig.jpg)

### If the colors are missing

Click **Fix textures**. Drop the model's images on it and they go on the parts they're named after, or click a part and pick its
image yourself. If you have the model's `.blend` file, **From .blend file** can get the colors back from there.

![The Fix textures panel with an image on every part](docs/images/importer-textures.jpg)

### In the game

Press **F3**.

| Key | Controller | Does |
| --- | --- | --- |
| F3 | | open or close the menu |
| Up / Down | d-pad | move |
| Enter | A | pick |
| Backspace | B | back |
| Left / Right | d-pad | turn the character in the preview |
| Page Up / Page Down | | jump a page |

**The mouse works too.** Point at a row to pick it, click to select, right click to go back. The wheel scrolls long lists, and
you can drag the scroll bar at the side of the list. While the menu is open, the game doesn't get your clicks or the wheel, so
you won't shoot or switch weapons. Turn it off in **Settings › Use the mouse**.

![Searching for "jeson": did you mean Jason](docs/images/menu-search.jpg)

![Pointing at a row in a long list, with the scroll bar beside it](docs/images/menu-mouse.jpg)

- **Search characters** is at the top. Just start typing a name on any page: the list under the search bar updates as
  you type and covers every list, custom characters too. Misspellings are fine: "jeson" or "jasn" still finds Jason.
  Backspace takes a letter off, Esc clears the search, then goes back.
- Picking a character closes the menu so you're straight back in the game (turn it off in **Settings › Close after picking**).
- **Custom Characters** has your own. Pick one, then **Play as** to become them or **Put in front of me** to have them stand there.
- **Jason and Lucia** lets you choose who each of them is, from your custom characters: men for Jason, women for Lucia.
  You become your pick right away. VicePeds also builds it into the game while you keep playing (a bar at the bottom of
  the screen shows how far it is), and puts it in when you close the game. From the next start the game draws them
  itself: when you switch, as your partner on missions, and in cutscenes. Characters saved before 1.0.4 show
  **Save again**: open them in the importer and **Save as new character** once more. Open the importer once after
  installing, so VicePeds knows where Python is.
- **Leads, Story characters, Gangs, Service** and **Ambient** have everyone in the game.
- **Surprise me** picks someone at random. **Recent** and **My list** keep the ones you like.
- **Back to my own character** undoes it all.
- **Movement** changes your walking speed and jump height.
- **Settings** has the look of the menu, 13 colors, the keys, the preview, and the camera for very tall or small characters.

| Fullscreen style, choosing a color | Window style |
| --- | --- |
| ![The color page](docs/images/menu-colors.jpg) | ![The smaller window style](docs/images/menu-window.jpg) |

Every item is explained in [docs/MOD.md](docs/MOD.md), and the importer in [importer/README.md](importer/README.md).

---

## Supported files

### 3D models

| File | Textures | Skeleton | Notes |
| --- | --- | --- | --- |
| `.fbx` | ✅ | ✅ | Mixamo, Unreal, Character Creator and most downloads |
| `.glb` `.gltf` | ✅ | ✅ | The safest choice: everything is in one file |
| `.vrm` | ✅ | ✅ | VRoid and VTuber models |
| `.blend` | ✅ | ✅ | Needs Blender on your PC. Scripts inside the file stay off |
| `.obj` | ✅ | ❌ | Drop only the `.obj`. Its `.mtl` and images are found in the same folder |
| `.dae` | ✅ | ✅ | Collada |
| `.usdz` | ✅ | ✅ | |
| `.3ds` | ✅ | ❌ | |
| `.ply` | painted colors or one texture | ❌ | 3D scans |
| `.stl` | ❌ | ❌ | Shape only |

✅ means it's used when the file has it. Models without a skeleton go to the rigging screen.

### Images

`.png` `.jpg` `.jpeg` `.tga` `.tif` `.tiff` `.webp` `.bmp` `.gif`. Save `.dds` files as `.png` first.

### Skeletons matched by themselves

Mixamo, Unreal, Unity / VRM / VRoid, Character Creator, Daz, Blender Rigify, 3ds Max Biped, Source, MMD (Japanese names), GTA V and
GTA VI. For anything else, pick the bones from the lists on the right, or let the importer make a new skeleton.

### What it makes

- **`.character`**: a finished character for `Custom Characters`.
- **`.glb`** (from **Export…**): your model on the game's skeleton, to open in Blender or keep.

---

## Important info

- **Save your game before you change character.** Missions expect Jason or Lucia. Changing is only tested on foot, outside missions.
- **Story mode only.** Don't use it online.
- **Your game files are never changed.** Everything goes into VODKA's `mods` folder and can be taken out again.
- **Some of the game's story characters don't work.** The game refuses them or shows them with parts missing. The preview tells you
  before you pick.
- **After a game update**, install the characters in Jason's and Lucia's places again. The importer tells you when that's needed. The mod itself may need
  a new version.

### What doesn't work yet

| | |
| --- | --- |
| Faces | They don't move, and the eyes are still |
| See-through parts | Hair and glass are solid |
| Shiny, metal and glowing materials | Only the color and the surface detail reach the game |
| Very tall characters | Over about 5 m they can look choppy when they move. New ones still fit through normal doors, since they keep a normal-sized body |
| Characters that aren't shaped like a person | The importer needs two arms, two legs and a head |

### Works with

Tested with VODKA on game version 1.0.2.1. ViceHook also runs under larp, darner and VIctory, but VicePeds hasn't been tested there.
Another mod that changes `packs.rpf` or `ttdb_peds_3_3.ttpf` can't be used together with a character in Jason's or Lucia's place. New characters
don't have that problem.

---

## Troubleshooting

| Problem | Try this |
| --- | --- |
| **F3 does nothing** | Check that `ViceHook.dll` and `VicePeds.asi` are both in VODKA's `mods` folder, then look at `ViceHook.log` there |
| **My character isn't in the menu** | Restart the game: new ones load when it starts. **Custom Characters** in the menu says why a file was left out, and so does `Custom Characters\loader\log.txt` |
| **"Installing needs Python 3.10 or newer"** | Install Python with **Add python.exe to PATH** ticked, then open the importer again |
| **"Python needs its picture library, Pillow"** | Run `python -m pip install pillow` in Command Prompt |
| **"Your Python is the Microsoft Store version"**, or **"The archive tool stopped (carve ...): The system cannot find the path specified"** | Windows keeps what the Store's Python writes under AppData in a private copy, so the files never reach VODKA's folder. Install Python from [python.org](https://www.python.org/downloads/) with **Add python.exe to PATH** ticked, run `py -3 -m pip install pillow`, then open the importer again. The Store one can stay |
| **The importer can't find the game or VODKA** | Click the cog, then **Choose…** beside the folder |
| **My model is white** | It has no colors in the file. Use **Fix textures** |
| **Arms or legs bend wrong** | Check the bone list at the right, or click **Make a new rig** |
| **Something else** | [Open an issue](https://github.com/FrosttysBots/VicePeds/issues). Say what you did, and add `ViceHook.log` or `%LOCALAPPDATA%\VicePeds\installer\last_error.txt`. They can have your Windows user name in them, so check first |

---

## For developers

[docs/BUILDING.md](docs/BUILDING.md) has how to build it all with one command, and what is in each folder.

## Credits

- **[ViceHook and vicerpf](https://github.com/0x000NULL)** by Ethan Aldrich. The mod runs on the first, and the importer packs
  files with a changed copy of the second.
- **[VODKA](https://github.com/skuza-oss/vodka)** by skuza-oss.
- [three.js](https://threejs.org), [Electron](https://www.electronjs.org), MinHook, bcpack-rs, forge9, ViceViewerVI and ScriptHook VI's
  NativeDB. All licences are in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
- Inspired by the Addon Peds mods for GTA V.

VicePeds' own code is under the [MIT licence](LICENSE).

Not made by, connected to or endorsed by Rockstar Games or Take-Two Interactive. GTA VI and Grand Theft Auto are their trademarks. The
characters you import belong to whoever made them.

<sub>The menu pictures here are drawn by the mod's own menu code outside the game, so the box that shows a live character in the game
is empty in them.</sub>

portwatch-verify-a4shqs00ndzd
