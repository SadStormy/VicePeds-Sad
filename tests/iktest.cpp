// Portable C++17 unit tests for per-character Hand & Foot IK profile loading (.character ik + legacy firstperson.json).
#include <cmath>
#include <cstdio>
#include <string>

#include "ik.h"

namespace {

int g_fail = 0;

void check(bool ok, const char* msg) {
    if (ok) std::printf("ok   %s\n", msg);
    else {
        std::printf("FAIL %s\n", msg);
        ++g_fail;
    }
}

}  // namespace

int main() {
    // 1. Parse direct .character IK map (merged format emitted by ViceMaterials.dll / loader/ik.json).
    {
        const std::string json =
            "{"
            "\"0123456789abcdef\":{\"handScale\":0.92,\"userHandScale\":1.12,\"handGripOffsetMm\":[4.5,-2.0,3.0],\"ankleHeight\":0.085,\"heelDrop\":0.015,\"footSoleOffsetCm\":1.5},"
            "\"jason\":{\"handScale\":1.0,\"userHandScale\":1.0,\"handGripOffsetMm\":[0,0,0],\"footSoleOffsetCm\":0.0}"
            "}";
        const auto list = ik::parseProfilesJson(json);
        check(list.size() == 2, "parsed 2 direct IK calibration profiles");
        check(list[0].modelKey == 0x0123456789abcdefULL, "parsed 64-bit hex modelKey on custom character IK");
        check(std::fabs(list[0].handScale - 0.92f) < 1e-4f && std::fabs(list[0].userHandScale - 1.12f) < 1e-4f,
              "parsed handScale and userHandScale accurately");
        check(std::fabs(list[0].handGripOffsetMm[0] - 4.5f) < 1e-4f &&
              std::fabs(list[0].handGripOffsetMm[1] + 2.0f) < 1e-4f &&
              std::fabs(list[0].handGripOffsetMm[2] - 3.0f) < 1e-4f,
              "parsed 3-axis handGripOffsetMm accurately");
        check(std::fabs(list[0].footSoleOffsetCm - 1.5f) < 1e-4f, "parsed footSoleOffsetCm accurately");
        check(ik::hasCustomOffset(list[0]) && !ik::hasCustomOffset(list[1]),
              "hasCustomOffset distinguishes calibrated vs zero-offset neutral profiles");
    }

    // 2. Parse nested "ik" inside legacy firstperson.json and clamp out-of-range values safely.
    {
        const std::string legacyFp =
            "{"
            "\"lucia\":{\"enabled\":true,\"eyeHeight\":1.62,\"ik\":{\"handScale\":9.9,\"userHandScale\":0.1,\"handGripOffsetMm\":[250,-250,15],\"footSoleOffsetCm\":-99}}"
            "}";
        const auto list = ik::parseProfilesJson(legacyFp);
        check(list.size() == 1 && list[0].key == "lucia", "extracted nested ik block from legacy firstperson.json");
        check(std::fabs(list[0].handScale - 2.5f) < 1e-4f && std::fabs(list[0].userHandScale - 0.5f) < 1e-4f,
              "clamped out-of-range handScale and userHandScale safely");
        check(std::fabs(list[0].handGripOffsetMm[0] - 60.0f) < 1e-4f &&
              std::fabs(list[0].handGripOffsetMm[1] + 60.0f) < 1e-4f &&
              std::fabs(list[0].footSoleOffsetCm + 20.0f) < 1e-4f,
              "clamped extreme grip/sole offsets to safe physical limits");
    }

    if (g_fail) {
        std::printf("\n%d iktest check(s) FAILED\n", g_fail);
        return 1;
    }
    std::printf("\nAll IK profile tests passed!\n");
    return 0;
}
