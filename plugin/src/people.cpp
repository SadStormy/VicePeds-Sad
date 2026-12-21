#include "people.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "natives.h"
#include "util.h"

namespace people {
namespace {

constexpr size_t kMost = 12;  // out at once: each is a whole model with images of its own
std::vector<Ped> g_out;

void forgetGone() {
    g_out.erase(std::remove_if(g_out.begin(), g_out.end(), [](const Ped& p) { return !ENTITY::DOES_ENTITY_EXIST(p); }), g_out.end());
}

}  // namespace

bool spawn(uint64_t modelKey, const char* name, float height) {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid()) return notifyf("Wait until you are in control"), false;
    forgetGone();
    if (g_out.size() >= kMost) return notifyf("%d are out already: remove them first", static_cast<int>(kMost)), false;
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    const float heading = ENTITY::GET_ENTITY_HEADING(me);  // radians, 0 = +y
    const float ahead = std::clamp(height * 1.3f, 2.5f, 25.0f);
    const float side = (g_out.size() % 3 == 0 ? 0.0f : g_out.size() % 3 == 1 ? 1.0f : -1.0f) * std::max(1.2f, height * 0.6f);
    at.x += -ahead * std::sin(heading) + side * std::cos(heading);
    at.y += ahead * std::cos(heading) + side * std::sin(heading);
    Ped e{};
    if (!spawnPed(modelKey, at, heading + 3.14159265f, &e)) return notifyf("The game refused %s (ViceHook.log says why)", name), false;
    ENTITY::SET_ENTITY_VISIBLE(e, TRUE);  // ViceHook 0.9.0's spawnPed leaves peds hidden (see swap.cpp)
    g_out.push_back(e);
    notifyf("%s is here", name);
    return true;
}

int count() {
    forgetGone();
    return static_cast<int>(g_out.size());
}

const std::vector<Ped>& active() {
    forgetGone();
    return g_out;
}

void removeAll() {
    forgetGone();
    for (Ped& p : g_out) ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&p));
    notifyf(g_out.size() == 1 ? "Removed 1 character" : "Removed %d characters", static_cast<int>(g_out.size()));
    g_out.clear();
}

}  // namespace people
