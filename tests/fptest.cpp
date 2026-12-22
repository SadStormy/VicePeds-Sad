// Portable C++17 unit test for First-Person camera profile JSON parsing and eye-height / near-clip evaluation.
// Build & run on Linux:
//   g++ -std=c++17 -O2 -Wall -Wextra -Werror -DVP_UNIT_TEST -Iplugin/src tests/fptest.cpp plugin/src/firstperson.cpp -o /tmp/fptest && /tmp/fptest
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "firstperson.h"

namespace {
int g_passed = 0;
#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            std::exit(1);                                                                \
        }                                                                                \
        ++g_passed;                                                                      \
    } while (0)
}  // namespace

int main() {
    const std::string json = R"({
        "98abec4b79092d2f": {
            "enabled": true,
            "fpLayer": "eyewear",
            "eyeHeight": 1.56,
            "eyeOffsetYCm": 2.5,
            "eyeOffsetZCm": -1.0,
            "headTris": 3420,
            "bodyTris": 11850,
            "hiddenParts": ["Hair_Front", "Cap_Mesh"],
            "ik": {"handGripOffsetMm": [4, 0, -2], "footSoleOffsetCm": 0.5}
        },
        "jason": {
            "enabled": false,
            "fpLayer": "hat",
            "eyeHeight": 1.72,
            "headTris": 0,
            "bodyTris": 15000
        }
    })";

    const auto profiles = firstperson::parseProfilesJson(json);
    CHECK(profiles.size() == 2);
    CHECK(profiles[0].modelKey == 0x98abec4b79092d2fULL);
    CHECK(profiles[0].enabled == true);
    CHECK(profiles[0].fpLayer == "eyewear");
    CHECK(std::fabs(profiles[0].eyeHeight - 1.56f) < 1e-4f);
    CHECK(std::fabs(profiles[0].eyeOffsetYCm - 2.5f) < 1e-4f);
    CHECK(profiles[0].headTris == 3420 && profiles[0].bodyTris == 11850);
    CHECK(profiles[1].key == "jason" && profiles[1].modelKey == 0 && profiles[1].enabled == false);

    // Native dual-carrier split character in FP mode: hasSplitHead=true, respects tight near clip (5 cm), computes eye delta.
    const auto stNative = firstperson::evaluateState(&profiles[0], true, false, false, firstperson::Mode::NativeSplit, 5.0f);
    CHECK(stNative.inFirstPerson == true);
    CHECK(stNative.hasSplitHead == true);
    CHECK(std::fabs(stNative.eyeDeltaMeters - ((1.56f - 1.68f) + 0.025f)) < 1e-4f);
    CHECK(std::fabs(stNative.nearClipMeters - 0.05f) < 1e-4f);

    // Legacy single-carrier ped (headTris=0) in AdaptiveEye mode: nudges near clip to >= 11 cm to guard against clipping.
    const auto stLegacy = firstperson::evaluateState(&profiles[1], false, true, false, firstperson::Mode::AdaptiveEye, 5.0f);
    CHECK(stLegacy.inFirstPerson == true && stLegacy.aimingFp == true);
    CHECK(stLegacy.hasSplitHead == false);
    CHECK(stLegacy.nearClipMeters >= 0.11f - 1e-4f);

    // Vehicle interior FP camera triggers inFirstPerson & inVehicleFp cleanly.
    const auto stVeh = firstperson::evaluateState(&profiles[0], false, false, true, firstperson::Mode::NativeSplit, 9.0f);
    CHECK(stVeh.inFirstPerson == true && stVeh.inVehicleFp == true);
    CHECK(std::fabs(stVeh.nearClipMeters - 0.09f) < 1e-4f);

    // Third-person mode keeps inFirstPerson=false and default nearClip=5 cm.
    const auto stThird = firstperson::evaluateState(&profiles[0], false, false, false, firstperson::Mode::AdaptiveEye, 13.0f);
    CHECK(stThird.inFirstPerson == false);
    CHECK(std::fabs(stThird.nearClipMeters - 0.05f) < 1e-4f);

    std::printf("fptest: %d assertions passed\n", g_passed);
    return 0;
}
