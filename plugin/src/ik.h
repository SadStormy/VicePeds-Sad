// Runtime Hand & Foot IK manager for custom peds in GTA VI (VicePeds).
// Engages native Arm IK (weapon grip, two-handed aim, object handling), Head IK, and
// Leg IK (terrain/stair/curb foot planting) whenever a custom ped swaps, spawns, or switches weapons.
#pragma once

#include <cstdint>
#include <vector>

#include "main.h"

namespace ik {

enum class Mode : int {
    Off = 0,
    Auto = 1,       // Enable Arm/Head/Leg IK on custom peds & refresh on swap/weapon change
    ForceFull = 2,  // Re-assert full Leg IK (mode 2) + Arm IK continuously on custom peds
};

void init();
void setMode(int m);
int mode();
const char* modeLabel(int m);
void onSwapOrSpawn(Ped ped);
void tick(Ped player, const std::vector<Ped>& extraPeds);
void clearAll();

}  // namespace ik
