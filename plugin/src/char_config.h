// Unified .character configuration bridge for VicePeds.asi.
// Connects to ViceMaterials.dll (or ViceMaterials.asi) via ViceMaterials_GetApi() and falls back
// transparently to an in-process MaterialsRegistry reading Custom Characters\*.character directly,
// supplying Materials, Physics, Rig, Facial BlendShapes, First-Person, and IK configs to all subsystems.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "../../materials/include/vicematerials_api.h"

namespace char_config {

// Initializes the bridge, binds ViceMaterials.dll if present, claims VicePeds multi-ped renderer ownership,
// and loads all .character files and JSON overlays.
bool init(const std::wstring& modsDir);

// Reloads all .character files & JSON overlays (returns number of loaded material profiles).
int reload();

// Lightweight timestamp check for live hot-reloading of .character files and JSON overrides.
bool checkHotReload();

// Releases VicePeds renderer ownership and drops external DLL pointers cleanly on ViceHook reload.
void onUnload();

// True when bound to external ViceMaterials.dll / ViceMaterials.asi C-ABI.
bool dllConnected();
const char* modVersion();

// Human-readable diagnostic summary for F3 Settings & ViceHook.log.
std::string statusSummary();
ViceMaterialsDiagnostics diagnostics();

// Returns merged UTF-8 JSON object map (`{ "<key>": <sectionJson>, ... }`) across all loaded characters
// and story slots (Jason/Lucia), directly backed by .character headers.
std::string mergedSectionJson(ViceConfigSection section);

// Looks up a single character's resolved material profile or rig/IK summary directly by 64-bit model key.
bool findMaterialProfile(uint64_t modelKey, ViceMaterialProfileC& outProfile);
bool getRigInfo(uint64_t modelKey, ViceCharacterRigC& outRig);

// Returns (modelKey, heightMeters) pairs discovered directly from Custom Characters\*.character headers.
std::vector<std::pair<uint64_t, float>> characterHeights();

}  // namespace char_config
