# ViceCel — Cel Shading (Toon / Anime), Skin SSS, Emissive & Alpha Core Mod

**ViceCel (`ViceCel.asi`)** is the required Core rendering mod for **VicePeds** on GTA VI (Xbox Series S|X 1.0.2.1 running via VODKA + ViceHook D3D12).

## What It Provides

Plugs directly into ViceHook's D3D12 frame hook (`presentRegister` / `VhPresent`) and executes a custom HLSL SM 5.0 pass (`mods\ViceCel\cel_core.hlsl`, with embedded fallback):

1. **Cel Shading (Toon / Anime)**: Luminance-preserving stepped diffuse bands (`2..6` bands), configurable transition softness, anime shadow color shift, stylized specular highlight step, directional rim light, and 3×3 Sobel ink outlines.
2. **Subsurface Scattering (Skin SSS)**: Edge-preserving warm hemoglobin scatter across skin shadow terminators guided by per-character `sssStrength`, `sssTint`, and `sssRadius`.
3. **Emissive HDR Glow / Bloom**: Thresholded radial bloom tuned by each character's `emissiveScale` and `emissiveColor` (paired with `PED::SET_PED_EMISSIVE_SCALE`).
4. **Alpha Cutout Edge Refinement**: Silhouette anti-aliasing on high-contrast cutout hair/eyelash cards (paired with RGBA alpha preservation in `tools/zdd/atlas.py` and `ENTITY::SET_ENTITY_ALPHA` for translucent characters).
5. **Dual Scope**:
   - **Custom Peds (Default)**: Applies Cel Shading, Skin SSS, Emissive Bloom, and Alpha Edge Refinement per-character using live 3D-to-screen projected ped bounds submitted by `VicePeds.asi` via the `ViceCel_GetApi()` Core C-ABI.
   - **Full World Anime Modes**: `Anime Soft`, `Anime Crisp`, `Manga Ink`, and `Full World Anime` (cycle anytime with **F4** or from VicePeds's **F3 -> Settings -> Cel Shading**).

## Required Before Launch

`VicePeds` requires `ViceCel.asi` to be installed in `%LOCALAPPDATA%\VODKA\mods\ViceCel.asi` **before launching GTA VI**:

- `CustomCharacters.dll` (loaded by VODKA before the game starts) verifies `mods\ViceCel.asi` exists and alerts immediately if missing.
- `VicePeds.asi` connects to `ViceCel_GetApi()` on startup, verifies `apiVersion >= 1`, and displays an on-screen requirement banner if `ViceCel.asi` is absent.
- `tools/zdd/install.py`, `tools/characters/make.py`, and `tools/package.py` bundle and deploy `ViceCel.asi` + `ViceCel\cel_core.hlsl` automatically.

## Files

- `include/vicecel_api.h` — Versioned C-ABI (`ViceCel_GetApi`, `ViceCelConfig`, `ViceCelPedRegion`, `ViceCelStatus`).
- `shaders/cel_core.hlsl` — HLSL SM 5.0 fullscreen Cel / SSS / Emissive / Alpha shader (hot-editable in `mods\ViceCel\cel_core.hlsl`).
- `src/cel_params.h`, `src/cel_params.cpp` — Portable C++17 presets, `ViceCel.ini` parser/serializer, `materials.json` parser, ped screen projection, and HLSL CB packer.
- `src/d3d12_pass.h`, `src/d3d12_pass.cpp` — D3D12 `presentRegister` pass (`d3dcompiler_47.dll` dynamic compiler, swapchain format adaptation, triple-buffered upload CBV).
- `src/main.cpp` — `ViceCel.asi` ViceHook entry point, F4 cycle hotkey, and `ViceCel_GetApi` export.
