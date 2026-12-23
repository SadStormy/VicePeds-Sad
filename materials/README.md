# ViceMaterials Loader (`ViceMaterials.dll` + `ViceMaterials.asi`)

Direct `.character` Material & Character Configuration Loader for **GTA VI** under **VODKA** and **ViceHook**.

## Architecture

- **`ViceMaterials.dll`** — Resident C-ABI v1 library loaded into `mods\`. Parses `GTA6CHAR` `.character` files directly from `mods\Custom Characters\*.character` without waiting on pre-extracted JSONs, merges story-slot `VicePeds.*.json` and `mods\ViceCel\materials\*.json` overrides in deterministic priority order, exposes all 6 character configuration sections (`materials`, `physics`, `rig`, `facial`, `firstPerson`, `ik`), and lazily decodes embedded `matmask` and `emissive` PNG blobs in memory via WIC (`IWICStream::InitializeFromMemory`) with SHA-256 integrity checks.
- **`ViceMaterials.asi`** — Shadow-copied, `Insert`-reloadable ViceHook plugin. Binds `ViceMaterials.dll` outside the OS loader lock in `ViceHookOnLoad()`, monitors `.character` and override timestamps every 2 seconds for live hot-reload, synchronizes `ViceCel.asi`, and drives per-character material overrides (Emissive, Alpha, Skin SSS, Cel Shading) standalone even when `VicePeds.asi` is not installed (yielding cleanly to `VicePeds.asi` when present).

## Installation

1. Copy `ViceMaterials.dll`, `ViceMaterials.asi`, and `ViceMaterials.manifest.ini` into `%LOCALAPPDATA%\VODKA\mods\`.
2. Ensure `ViceHook.dll` and `ViceCel.asi` are also present in `mods\`.
3. Place `.character` files exported by **VicePeds Importer** into `mods\Custom Characters\`.

## Public C-ABI (`materials/include/vicematerials_api.h`)

```cpp
HMODULE mod = GetModuleHandleW(L"ViceMaterials.dll");
auto getApi = reinterpret_cast<ViceMaterialsGetApiFn>(GetProcAddress(mod, "ViceMaterials_GetApi"));
const ViceMaterialsApi* api = getApi ? getApi() : nullptr;
```
