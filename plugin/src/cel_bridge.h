// Bridge between VicePeds.asi and the required ViceCel.asi Core mod (Cel Shading, Skin SSS, Emissive & Alpha).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "main.h"

namespace cel_bridge {

// Connects to ViceCel.asi (verifying Core API >= v1) and loads loader\materials.json + VicePeds.materials.json.
bool init(const std::wstring& modsDir);
void reloadProfiles();
void onUnload();

// True when ViceCel.asi is loaded and exports a valid Core API.
bool connected();
const std::string& missingReason();
const char* modVersion();

// Per-frame tick: updates PED::SET_PED_EMISSIVE_SCALE, ENTITY::SET_ENTITY_ALPHA, and submits projected ped regions to ViceCel.asi.
// When firstPerson is true, skips projecting the player's own screen-space ellipse so looking down at torso/hands has no seam.
void tick(Ped player, const std::vector<Ped>& extraPeds, bool firstPerson = false);

// Live F3 Settings controls synced with ViceCel.asi (persisted by main.cpp to VicePeds.ini).
int preset();
void setPreset(int p);
const char* presetLabel(int p);

int sssLevel();
void setSssLevel(int lvl);
const char* sssLabel(int lvl);

int outlineLevel();
void setOutlineLevel(int lvl);
const char* outlineLabel(int lvl);

int emissiveLevel();
void setEmissiveLevel(int lvl);
const char* emissiveLabel(int lvl);

}  // namespace cel_bridge
