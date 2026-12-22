#include "ik.h"

#include <algorithm>
#include <map>

#include "natives.h"
#include "swap.h"

namespace ik {

namespace {
int g_mode = static_cast<int>(Mode::Auto);

struct PedIkCache {
    uint64_t modelKey = 0;
    uint32_t lastTick = 0;
};
std::map<uint64_t, PedIkCache> g_seen;
uint32_t g_tickCount = 0;

void applyPedIk(Ped ped, bool instantLegSetup) {
    if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
    PED::SET_PED_CAN_ARM_IK(ped, TRUE);
    PED::SET_PED_CAN_HEAD_IK(ped, TRUE);
    PED::SET_PED_LEG_IK_MODE(ped, 2);  // full terrain/stair/heel leg IK
    if (instantLegSetup) {
        PED::FORCE_INSTANT_LEG_IK_SETUP(ped);
    }
}
}  // namespace

void init() {
    g_seen.clear();
    g_tickCount = 0;
}

void setMode(int m) {
    g_mode = std::clamp(m, 0, 2);
}

int mode() { return g_mode; }

const char* modeLabel(int m) {
    static const char* kLabels[3] = {"Off", "Auto (Full IK)", "Force Continuous"};
    return kLabels[std::clamp(m, 0, 2)];
}

void onSwapOrSpawn(Ped ped) {
    if (g_mode == static_cast<int>(Mode::Off)) return;
    if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
    applyPedIk(ped, true);
    const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);
    g_seen[ped.a] = {model, g_tickCount};
}

void tick(Ped player, const std::vector<Ped>& extraPeds) {
    if (g_mode == static_cast<int>(Mode::Off)) return;
    ++g_tickCount;
    const bool forceEveryFrame = (g_mode == static_cast<int>(Mode::ForceFull));

    auto handle = [&](Ped ped, bool isPlayer) {
        if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
        const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);
        auto it = g_seen.find(ped.a);
        const bool isNewOrChanged = (it == g_seen.end() || it->second.modelKey != model);
        if (isNewOrChanged) {
            applyPedIk(ped, true);
            g_seen[ped.a] = {model, g_tickCount};
        } else if (forceEveryFrame || (isPlayer && (g_tickCount % 60u) == 0u)) {
            applyPedIk(ped, false);
            it->second.lastTick = g_tickCount;
        }
    };

    handle(player, true);
    for (const Ped& npc : extraPeds) {
        if (npc != player) handle(npc, false);
    }

    if ((g_tickCount & 0x7Fu) == 0u) {
        for (auto it = g_seen.begin(); it != g_seen.end();) {
            if (g_tickCount - it->second.lastTick > 600u) it = g_seen.erase(it);
            else ++it;
        }
    }
}

void clearAll() {
    g_seen.clear();
}

}  // namespace ik
