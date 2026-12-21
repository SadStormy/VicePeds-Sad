// New characters out in the world: spawns one in front of the player, and takes the ones spawned here away again.
#pragma once
#include <cstdint>
#include <vector>

#include "main.h"

namespace people {

// Waits a few frames, so only from a script. HEIGHT (metres) sets how far away it appears: a giant needs room.
bool spawn(uint64_t modelKey, const char* name, float height);

// The ones spawned here that are still around.
int count();
const std::vector<Ped>& active();
void removeAll();

}  // namespace people
