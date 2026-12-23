// Runtime bridge between VicePeds.asi and the required ViceCel.asi (Cel Shading / Materials Core mod v2).
// Verifies ViceCel.asi via ViceCel_GetApi() without hijacking ViceHook's shadow-copy loader,
// drives native GTA VI emissive & whole-body alpha safely, projects custom player + NPC + F3 preview peds
// with partial-visibility bone anchoring, and syncs live F3 Settings & hot-reload with ViceCel D3D12.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "main.h"

namespace cel_bridge {

// Connects to ViceCel.asi (if already loaded by ViceHook) and loads character material profiles.
// Returns true if ViceCel Core API is connected and valid.
bool init(const std::wstring& modsDir);

// Reloads VicePeds.materials.json + Custom Characters\loader\materials.json (and ViceCel D3D12 assets if connected).
int reloadProfiles();

// Tears down active frame regions cleanly on unload.
void onUnload();

// True when ViceCel.asi is loaded and passes ViceCel_GetApi() validation.
bool connected();
const std::string& missingReason();
const char* modVersion();

// Human-readable diagnostic status for the F3 Settings detail bar (e.g. "D3D12 Ready · 4 profiles · LUT on").
std::string statusSummary();

// Per-frame update: lazily reconnects to ViceCel.asi if loaded after VicePeds, syncs preset changes,
// applies guarded native emissive & whole-body alpha, and submits screen-space ped regions
// (skipping the player ellipse while in First Person, and including the F3 preview ped).
void tick(Ped player, const std::vector<Ped>& extraPeds, bool firstPerson = false, Ped previewPed = Ped{});

// Live F3 -> Settings controls (persisted in VicePeds.ini & synced to ViceCel.asi).
int preset();
void setPreset(int p);
const char* presetLabel(int p);

int sssLevel();        // 0=Off, 1=Subtle, 2=Natural, 3=Strong
void setSssLevel(int lvl);
const char* sssLabel(int lvl);

int outlineLevel();    // 0=Off, 1=Thin, 2=Medium, 3=Bold
void setOutlineLevel(int lvl);
const char* outlineLabel(int lvl);

int emissiveLevel();   // 0=Off, 1=Subtle, 2=Normal, 3=Bright
void setEmissiveLevel(int lvl);
const char* emissiveLabel(int lvl);

}  // namespace cel_bridge
