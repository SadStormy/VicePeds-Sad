// The live character preview. ViceHook's overlay is 2D only, so the highlighted character is a real ped, spawned in
// the world in front of the camera and kept where the menu's preview box is on screen, facing the camera (Left and
// Right turn it). The player is hidden meanwhile, unless Settings says not to, so they don't stand in front of it.
//
// It runs as a second script (preview::scriptMain): spawning takes a few frames, and the menu's script keeps
// drawing meanwhile. Both scripts are fibers on the game's script thread, so they share this state without locks.
#pragma once
#include <cstdint>

#include "main.h"

namespace preview {

// Where the preview box is, in 0..1 of the game window. The menu sets it every frame it draws the box.
void setBox(float x, float y, float w, float h);
// The model to show (its 64-bit key), or 0 for none. The menu sets it every frame. HEIGHT: how tall it is in metres, 0 for
// a normal person: a giant stands further off, so all of him is in the box.
void want(uint64_t modelKey, float height);

enum class State { None, Waiting, Shown, Refused };
State state();
// The live preview ped currently spawned in the studio/world, or an invalid Ped when none is shown.
Ped currentPed();

// From the menu's script, around a swap: waits for a spawn under way to end, then removes the preview and shows
// the player, until resume.
void pause();
void resume();

// -1 or 1 while Left / Right is held (turns the preview), else 0.
void setTurning(int dir);
// Whether the player is hidden while a preview is up (Settings).
void setHidePlayer(bool hide);

// The game window's width over height (checked every 2 s).
float aspect();

// The preview's script.
void scriptMain();

}  // namespace preview
