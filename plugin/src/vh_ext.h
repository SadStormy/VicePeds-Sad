// Dynamic ViceHook extension loader (post-0.9.1 APIs: pedBoneRotationSet, pedBoneTransformSet,
// getHookFeature, textureReplace, nativeWatch). Uses GetProcAddress so VicePeds.asi still loads
// cleanly on older ViceHook.dll versions and gracefully disables bone-pose features when unavailable.
#pragma once

#include <cstdint>
#include <string_view>

#ifndef VP_UNIT_TEST
#include "main.h"
#else
struct Entity {
    uint64_t a = 0, b = 0;
    bool valid() const { return a != 0 || b != 0; }
    bool operator==(const Entity& o) const { return a == o.a && b == o.b; }
    bool operator!=(const Entity& o) const { return !(*this == o); }
};
using Ped = Entity;
#endif

namespace vh_ext {

// GTA VI bone tag from bone name, matching ViceHook sdk/inc/main.h:
// (ElfHash of upper-case ASCII name % 0xFE8F) + 0x170
// E.g. "SKEL_HEAD" -> 21030 (0x5226), "SKEL_R_FOREARM" -> 0xD3AB.
inline int boneTagOf(std::string_view name) {
    uint32_t h = 0;
    for (unsigned char c : name) {
        if (c >= 'a' && c <= 'z') c = static_cast<unsigned char>(c - 'a' + 'A');
        h = (h << 4) + c;
        const uint32_t g = h & 0xF0000000u;
        if (g) h ^= g >> 24;
        h &= ~g;
    }
    return static_cast<int>((h % 0xFE8Fu) + 0x170u);
}

void init();
bool hasBoneRotation();
bool hasBoneTransform();
bool hasTextureReplace();

bool setBoneRotation(Ped ped, int boneTag, float xDeg, float yDeg, float zDeg);
void clearBoneRotation(Ped ped, int boneTag);

bool setBoneTransform(Ped ped, int boneTag, float tx, float ty, float tz, float sx, float sy, float sz);
void clearBoneTransform(Ped ped, int boneTag);

int replaceTexture(const char* store, uint64_t key, const char* pngPath);

#ifndef VP_UNIT_TEST
bool watchNative(uint64_t id, NativeWatcher watcher);
#endif

}  // namespace vh_ext
