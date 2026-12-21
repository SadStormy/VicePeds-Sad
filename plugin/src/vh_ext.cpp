#include "vh_ext.h"

#ifndef VP_UNIT_TEST
#include <windows.h>

namespace vh_ext {
namespace {
using FeatureFn = int (*)(const char*);
using BoneRotSetFn = BOOL (*)(Ped, int, float, float, float);
using BoneRotClrFn = void (*)(Ped, int);
using BoneXformSetFn = BOOL (*)(Ped, int, float, float, float, float, float, float);
using BoneXformClrFn = void (*)(Ped, int);
using TexReplaceFn = int (*)(const char*, uint64_t, const char*);
using NativeWatchFn = BOOL (*)(uint64_t, NativeWatcher);

bool g_inited = false;
FeatureFn g_feature = nullptr;
BoneRotSetFn g_rotSet = nullptr;
BoneRotClrFn g_rotClr = nullptr;
BoneXformSetFn g_xformSet = nullptr;
BoneXformClrFn g_xformClr = nullptr;
TexReplaceFn g_texReplace = nullptr;
NativeWatchFn g_nativeWatch = nullptr;

template <typename T>
T lookup(HMODULE h, const char* name) {
    return h ? reinterpret_cast<T>(GetProcAddress(h, name)) : nullptr;
}

bool featureOk(const char* name) {
    // Older ViceHook builds before 0.12.0 lack getHookFeature; if the export exists, trust it.
    return !g_feature || g_feature(name) != 0;
}
}  // namespace

void init() {
    if (g_inited) return;
    g_inited = true;
    const HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    g_feature = lookup<FeatureFn>(vh, "getHookFeature");
    g_rotSet = lookup<BoneRotSetFn>(vh, "pedBoneRotationSet");
    g_rotClr = lookup<BoneRotClrFn>(vh, "pedBoneRotationClear");
    g_xformSet = lookup<BoneXformSetFn>(vh, "pedBoneTransformSet");
    g_xformClr = lookup<BoneXformClrFn>(vh, "pedBoneTransformClear");
    g_texReplace = lookup<TexReplaceFn>(vh, "textureReplace");
    g_nativeWatch = lookup<NativeWatchFn>(vh, "nativeWatch");
}

bool hasBoneRotation() {
    init();
    return g_rotSet && g_rotClr && featureOk("pedBoneRotationSet");
}

bool hasBoneTransform() {
    init();
    return g_xformSet && g_xformClr && featureOk("pedBoneTransformSet");
}

bool hasTextureReplace() {
    init();
    return g_texReplace && featureOk("textureReplace");
}

bool setBoneRotation(Ped ped, int boneTag, float xDeg, float yDeg, float zDeg) {
    if (!hasBoneRotation()) return false;
    return g_rotSet(ped, boneTag, xDeg, yDeg, zDeg) != FALSE;
}

void clearBoneRotation(Ped ped, int boneTag) {
    init();
    if (g_rotClr) g_rotClr(ped, boneTag);
}

bool setBoneTransform(Ped ped, int boneTag, float tx, float ty, float tz, float sx, float sy, float sz) {
    if (!hasBoneTransform()) return false;
    return g_xformSet(ped, boneTag, tx, ty, tz, sx, sy, sz) != FALSE;
}

void clearBoneTransform(Ped ped, int boneTag) {
    init();
    if (g_xformClr) g_xformClr(ped, boneTag);
}

int replaceTexture(const char* store, uint64_t key, const char* pngPath) {
    if (!hasTextureReplace()) return -1;
    return g_texReplace(store, key, pngPath);
}

bool watchNative(uint64_t id, NativeWatcher watcher) {
    init();
    return g_nativeWatch && g_nativeWatch(id, watcher) != FALSE;
}

}  // namespace vh_ext
#endif
