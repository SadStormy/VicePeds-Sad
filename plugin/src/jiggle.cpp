#include "jiggle.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

#ifndef VP_UNIT_TEST
#include <windows.h>
#include <fstream>
#include <map>
#include <sstream>
#include "char_config.h"
#include "main.h"
#include "natives.h"
#include "swap.h"
#include "places.h"
#endif

namespace jiggle {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kDeg2Rad = kPi / 180.0f;
constexpr float kRad2Deg = 180.0f / kPi;
constexpr float kTeleportThreshold = 1.5f;   // metres in one frame -> reset impulse
constexpr float kMaxStepDt = 1.0f / 120.0f;  // 120 Hz fixed-substep ViceCloth & VicePhysics stability
constexpr float kSleepAngleDeg = 0.08f;
constexpr float kSleepVelDeg = 0.50f;
constexpr float kSleepStretchM = 0.0005f;
constexpr float kSleepDelaySec = 0.25f;

float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }

float wrapDeg(float d) {
    while (d > 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

Vec3 vAdd(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 vSub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 vScale(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float vDot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 vCross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float vLenSq(const Vec3& a) { return vDot(a, a); }
float vLen(const Vec3& a) { return std::sqrt(vLenSq(a)); }
Vec3 vNorm(const Vec3& a, const Vec3& fallback = {0.0f, -1.0f, 0.0f}) {
    const float l = vLen(a);
    return l > 1e-6f ? Vec3{a.x / l, a.y / l, a.z / l} : fallback;
}

void buildTangentBasis(const Vec3& restDir, Vec3& basisPitch, Vec3& basisYaw) {
    const Vec3 r = vNorm(restDir);
    const Vec3 ref = (std::fabs(r.z) < 0.85f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    basisPitch = vNorm(vSub(ref, vScale(r, vDot(ref, r))), {0.0f, 0.0f, 1.0f});
    basisYaw = vNorm(vCross(r, basisPitch), {1.0f, 0.0f, 0.0f});
}

Vec3 defaultRestPosForRegion(const std::string& region) {
    if (region == "head") return {0.0f, 0.62f, -0.04f};
    if (region == "chest") return {0.0f, 0.34f, 0.11f};
    if (region == "pelvis") return {0.0f, 0.0f, 0.0f};
    if (region == "leg") return {0.0f, -0.35f, 0.0f};
    if (region == "arm") return {0.22f, 0.36f, 0.0f};
    return {0.0f, 0.25f, -0.05f};
}

Vec3 defaultRestDirForRegion(const std::string& region) {
    if (region == "chest") return vNorm({0.0f, -0.15f, 0.988f});
    if (region == "head") return vNorm({0.0f, -0.92f, -0.39f});
    if (region == "torso") return vNorm({0.0f, -0.94f, -0.34f});
    return {0.0f, -1.0f, 0.0f};
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Tiny zero-dependency JSON reader for physics.json profiles (v1 arrays, v2 objects, v3 ViceCloth components).
void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

bool readString(const std::string& s, size_t& i, std::string& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size() && s[i] != '"') {
        if (s[i] == '\\' && i + 1 < s.size()) ++i;
        out.push_back(s[i++]);
    }
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    return true;
}

bool readNumber(const std::string& s, size_t& i, float& out) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    char* end = nullptr;
    const float v = std::strtof(s.c_str() + i, &end);
    if (!end || end == s.c_str() + i) return false;
    i = static_cast<size_t>(end - s.c_str());
    out = v;
    return true;
}

bool readBool(const std::string& s, size_t& i, bool& out) {
    skipWs(s, i);
    if (s.compare(i, 4, "true") == 0) {
        i += 4;
        out = true;
        return true;
    }
    if (s.compare(i, 5, "false") == 0) {
        i += 5;
        out = false;
        return true;
    }
    return false;
}

bool readVec3(const std::string& s, size_t& i, Vec3& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    float vals[3] = {0.0f, 0.0f, 0.0f};
    int k = 0;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        float v = 0.0f;
        if (readNumber(s, i, v)) {
            if (k < 3) vals[k++] = v;
        } else {
            break;
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    if (k < 3) return false;
    out = {vals[0], vals[1], vals[2]};
    return true;
}

void skipValue(const std::string& s, size_t& i) {
    skipWs(s, i);
    if (i >= s.size()) return;
    if (s[i] == '"') {
        std::string tmp;
        readString(s, i, tmp);
        return;
    }
    if (s[i] == '{' || s[i] == '[') {
        const char open = s[i], close = open == '{' ? '}' : ']';
        int depth = 0;
        while (i < s.size()) {
            if (s[i] == '"') {
                std::string tmp;
                readString(s, i, tmp);
                continue;
            }
            if (s[i] == open) ++depth;
            else if (s[i] == close && --depth <= 0) {
                ++i;
                return;
            }
            ++i;
        }
        return;
    }
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']') ++i;
}

bool readDepthCurve(const std::string& s, size_t& i, DepthCurve& out, float lo, float hi) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    if (s[i] != '{') {
        float num = out.value;
        if (readNumber(s, i, num)) {
            out.value = clampf(num, lo, hi);
            out.start = 1.0f;
            out.end = 1.0f;
            out.useCurve = false;
            return true;
        }
        skipValue(s, i);
        return false;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == '}') {
            ++i;
            break;
        }
        std::string field;
        if (!readString(s, i, field)) break;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') break;
        ++i;
        float num = 0.0f;
        bool bv = false;
        if (field == "value" && readNumber(s, i, num)) out.value = clampf(num, lo, hi);
        else if (field == "start" && readNumber(s, i, num)) out.start = clampf(num, 0.0f, 2.0f);
        else if (field == "end" && readNumber(s, i, num)) out.end = clampf(num, 0.0f, 2.0f);
        else if (field == "useCurve" && readBool(s, i, bv)) out.useCurve = bv;
        else skipValue(s, i);
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    return true;
}

bool parseHexKey(const std::string& k, uint64_t& out) {
    if (k.size() != 16) return false;
    uint64_t v = 0;
    for (char c : k) {
        int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = 10 + c - 'a';
        else if (c >= 'A' && c <= 'F') d = 10 + c - 'A';
        else return false;
        v = (v << 4) | static_cast<uint64_t>(d);
    }
    out = v;
    return true;
}

void parseBonesArray(const std::string& s, size_t& i, std::vector<BoneConfig>& bones) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        if (s[i] != '{') {
            skipValue(s, i);
        } else {
            ++i;
            BoneConfig cfg;
            bool hasPitchMin = false, hasPitchMax = false;
            bool hasYawMin = false, hasYawMax = false;
            bool hasRestPos = false, hasRestDir = false;
            bool hasBoneLen = false;
            while (i < s.size()) {
                skipWs(s, i);
                if (i < s.size() && s[i] == '}') {
                    ++i;
                    break;
                }
                std::string field;
                if (!readString(s, i, field)) break;
                skipWs(s, i);
                if (i >= s.size() || s[i] != ':') break;
                ++i;
                float num = 0.0f;
                std::string strVal;
                if (field == "bone") {
                    readString(s, i, cfg.boneName);
                } else if (field == "chainParent") {
                    readString(s, i, cfg.chainParentName);
                } else if (field == "region") {
                    readString(s, i, cfg.region);
                } else if (field == "simType" && readString(s, i, strVal)) {
                    cfg.simType = simTypeFromName(strVal);
                } else if (field == "jointType" && readString(s, i, strVal)) {
                    cfg.jointType = jointTypeFromName(strVal);
                } else if (field == "freezeAxis" && readString(s, i, strVal)) {
                    cfg.freezeAxis = freezeAxisFromName(strVal);
                } else if (field == "chainDepth" && readNumber(s, i, num)) {
                    cfg.chainDepth = std::max(0, static_cast<int>(num));
                } else if (field == "depth" && readNumber(s, i, num)) {
                    cfg.depthNorm = clampf(num, 0.0f, 1.0f);
                } else if (field == "stiffness") {
                    readNumber(s, i, cfg.stiffness);
                } else if (field == "damping") {
                    readNumber(s, i, cfg.damping);
                } else if (field == "gravity") {
                    readNumber(s, i, cfg.gravity);
                } else if (field == "inertia") {
                    readNumber(s, i, cfg.inertia);
                } else if (field == "centrifugal" && readNumber(s, i, num)) {
                    cfg.centrifugal = clampf(num, 0.0f, 1.0f);
                } else if (field == "wind") {
                    readNumber(s, i, cfg.wind);
                } else if (field == "maxAngle") {
                    readNumber(s, i, cfg.maxAngle);
                } else if (field == "pitchMin" && readNumber(s, i, num)) {
                    cfg.pitchMin = num;
                    hasPitchMin = true;
                } else if (field == "pitchMax" && readNumber(s, i, num)) {
                    cfg.pitchMax = num;
                    hasPitchMax = true;
                } else if (field == "yawMin" && readNumber(s, i, num)) {
                    cfg.yawMin = num;
                    hasYawMin = true;
                } else if (field == "yawMax" && readNumber(s, i, num)) {
                    cfg.yawMax = num;
                    hasYawMax = true;
                } else if (field == "yawScale") {
                    readNumber(s, i, cfg.yawScale);
                } else if (field == "rollScale") {
                    readNumber(s, i, cfg.rollScale);
                } else if (field == "stretch") {
                    readNumber(s, i, cfg.stretch);
                } else if (field == "radius" && readNumber(s, i, num)) {
                    cfg.radius = clampf(num, 0.004f, 0.25f);
                } else if (field == "boneLength" && readNumber(s, i, num)) {
                    if (num > 0.01f) {
                        cfg.boneLength = clampf(num, 0.02f, 0.80f);
                        hasBoneLen = true;
                    }
                } else if (field == "worldDampingLoc" && readNumber(s, i, num)) {
                    cfg.worldDampingLoc = clampf(num, 0.0f, 1.0f);
                } else if (field == "worldDampingRot" && readNumber(s, i, num)) {
                    cfg.worldDampingRot = clampf(num, 0.0f, 1.0f);
                } else if (field == "collideMask" && readNumber(s, i, num)) {
                    cfg.collideMask = static_cast<uint32_t>(std::max(0.0f, num));
                } else if (field == "restPos") {
                    hasRestPos = readVec3(s, i, cfg.restPos);
                } else if (field == "restDir") {
                    hasRestDir = readVec3(s, i, cfg.restDir);
                } else {
                    skipValue(s, i);
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            if (!hasPitchMin) cfg.pitchMin = -cfg.maxAngle;
            if (!hasPitchMax) cfg.pitchMax = cfg.maxAngle;
            if (!hasYawMin) cfg.yawMin = -cfg.maxAngle * clampf(cfg.yawScale, 0.1f, 1.0f);
            if (!hasYawMax) cfg.yawMax = cfg.maxAngle * clampf(cfg.yawScale, 0.1f, 1.0f);
            cfg.regionMask = regionMaskFromName(cfg.region);
            if (!hasRestPos) cfg.restPos = defaultRestPosForRegion(cfg.region);
            if (!hasRestDir) cfg.restDir = defaultRestDirForRegion(cfg.region);
            else cfg.restDir = vNorm(cfg.restDir, defaultRestDirForRegion(cfg.region));
            if (!hasBoneLen) {
                cfg.boneLength = (cfg.region == "chest") ? 0.08f : 0.12f;
            }
            if (!cfg.boneName.empty()) {
                cfg.boneTag = vh_ext::boneTagOf(cfg.boneName);
                bones.push_back(cfg);
            }
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void parseCollidersArray(const std::string& s, size_t& i, std::vector<ColliderConfig>& colliders) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        if (s[i] != '{') {
            skipValue(s, i);
        } else {
            ++i;
            ColliderConfig col;
            bool hasRadiusEnd = false;
            while (i < s.size()) {
                skipWs(s, i);
                if (i < s.size() && s[i] == '}') {
                    ++i;
                    break;
                }
                std::string field;
                if (!readString(s, i, field)) break;
                skipWs(s, i);
                if (i >= s.size() || s[i] != ':') break;
                ++i;
                float num = 0.0f;
                bool bval = false;
                std::string strVal;
                if (field == "name") {
                    readString(s, i, col.name);
                } else if (field == "bone") {
                    readString(s, i, col.boneName);
                } else if (field == "type" && readString(s, i, strVal)) {
                    col.type = colliderTypeFromName(strVal);
                } else if (field == "offset") {
                    readVec3(s, i, col.offset);
                } else if (field == "axis") {
                    if (readVec3(s, i, col.axis)) col.axis = vNorm(col.axis, {0.0f, 1.0f, 0.0f});
                } else if (field == "extent") {
                    readVec3(s, i, col.extent);
                } else if (field == "radius" && readNumber(s, i, num)) {
                    col.radius = clampf(num, 0.005f, 0.80f);
                } else if (field == "radiusEnd" && readNumber(s, i, num)) {
                    col.radiusEnd = clampf(num, 0.005f, 0.80f);
                    hasRadiusEnd = true;
                } else if (field == "length" && readNumber(s, i, num)) {
                    col.length = clampf(num, 0.0f, 1.50f);
                } else if (field == "bound" && readString(s, i, strVal)) {
                    col.limitOuter = (toLowerAscii(strVal) == "inside");
                } else if (field == "limitOuter" && readBool(s, i, bval)) {
                    col.limitOuter = bval;
                } else if (field == "categoryMask" && readNumber(s, i, num)) {
                    col.categoryMask = static_cast<uint32_t>(std::max(0.0f, num));
                } else {
                    skipValue(s, i);
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            if (!hasRadiusEnd) col.radiusEnd = col.radius;
            if (!col.boneName.empty()) {
                col.drivingBoneTag = vh_ext::boneTagOf(col.boneName);
                colliders.push_back(col);
            }
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void parseBoneConstraintsArray(const std::string& s, size_t& i, std::vector<BoneConstraintConfig>& links) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        if (s[i] != '{') {
            skipValue(s, i);
        } else {
            ++i;
            BoneConstraintConfig bc;
            while (i < s.size()) {
                skipWs(s, i);
                if (i < s.size() && s[i] == '}') {
                    ++i;
                    break;
                }
                std::string field;
                if (!readString(s, i, field)) break;
                skipWs(s, i);
                if (i >= s.size() || s[i] != ':') break;
                ++i;
                float num = 0.0f;
                std::string strVal;
                if (field == "boneA") {
                    readString(s, i, bc.boneNameA);
                } else if (field == "boneB") {
                    readString(s, i, bc.boneNameB);
                } else if (field == "restLength" && readNumber(s, i, num)) {
                    bc.restLength = std::max(0.01f, num);
                } else if (field == "compliance" && readString(s, i, strVal)) {
                    bc.compliance = complianceFromName(strVal);
                } else {
                    skipValue(s, i);
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            if (!bc.boneNameA.empty() && !bc.boneNameB.empty() && bc.boneNameA != bc.boneNameB) {
                links.push_back(bc);
            }
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void parseClothParamsObject(const std::string& s, size_t& i, ClothComponentConfig& comp) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == '}') {
            ++i;
            break;
        }
        std::string sec;
        if (!readString(s, i, sec)) break;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') break;
        ++i;
        float num = 0.0f;
        std::string strVal;
        if (sec == "simType" && readString(s, i, strVal)) {
            comp.simType = simTypeFromName(strVal);
        } else if (sec == "blendWeight" && readNumber(s, i, num)) {
            comp.blendWeight = clampf(num, 0.0f, 1.0f);
        } else if (sec == "force" || sec == "wind" || sec == "angleRestoration" || sec == "angleLimit" ||
                   sec == "shapeRestoration" || sec == "inertia" || sec == "motionBounds" ||
                   sec == "springBone" || sec == "colliderCollision" || sec == "selfCollision") {
            skipWs(s, i);
            if (i >= s.size() || s[i] != '{') {
                skipValue(s, i);
            } else {
                ++i;
                while (i < s.size()) {
                    skipWs(s, i);
                    if (i < s.size() && s[i] == '}') {
                        ++i;
                        break;
                    }
                    std::string f;
                    if (!readString(s, i, f)) break;
                    skipWs(s, i);
                    if (i >= s.size() || s[i] != ':') break;
                    ++i;
                    float fv = 0.0f;
                    bool bv = false;
                    std::string sv;
                    if (sec == "force") {
                        if (f == "gravity" && readNumber(s, i, fv)) comp.gravity = clampf(fv, 0.0f, 20.0f);
                        else if (f == "gravityDirection") readVec3(s, i, comp.gravityDir);
                        else if (f == "gravityFalloff" && readNumber(s, i, fv)) comp.gravityFalloff = clampf(fv, 0.0f, 1.0f);
                        else if (f == "damping") readDepthCurve(s, i, comp.damping, 0.005f, 1.0f);
                        else skipValue(s, i);
                    } else if (sec == "wind") {
                        if (f == "influence" && readNumber(s, i, fv)) comp.windInfluence = clampf(fv, 0.0f, 2.0f);
                        else if (f == "frequency" && readNumber(s, i, fv)) comp.windFrequency = clampf(fv, 0.1f, 4.0f);
                        else if (f == "turbulence" && readNumber(s, i, fv)) comp.windTurbulence = clampf(fv, 0.0f, 2.0f);
                        else if (f == "movingWind" && readNumber(s, i, fv)) comp.windMoving = clampf(fv, 0.0f, 10.0f);
                        else skipValue(s, i);
                    } else if (sec == "angleRestoration") {
                        if (f == "enabled" && readBool(s, i, bv)) comp.angleRestoreEnabled = bv;
                        else if (f == "stiffness") readDepthCurve(s, i, comp.angleRestoreStiffness, 0.0f, 1.0f);
                        else if (f == "velocityAttenuation" && readNumber(s, i, fv)) comp.angleRestoreVelAtten = clampf(fv, 0.0f, 1.0f);
                        else skipValue(s, i);
                    } else if (sec == "angleLimit") {
                        if (f == "enabled" && readBool(s, i, bv)) comp.angleLimitEnabled = bv;
                        else if (f == "limitAngle") readDepthCurve(s, i, comp.angleLimit, 1.0f, 180.0f);
                        else if (f == "stiffness" && readNumber(s, i, fv)) comp.angleLimitStiffness = clampf(fv, 0.0f, 1.0f);
                        else skipValue(s, i);
                    } else if (sec == "shapeRestoration") {
                        if (f == "distanceStiffness") readDepthCurve(s, i, comp.distanceStiffness, 0.0f, 1.0f);
                        else if (f == "tetherCompression" && readNumber(s, i, fv)) comp.tetherCompression = clampf(fv, 0.0f, 1.0f);
                        else if (f == "triangleBendingStiffness" && readNumber(s, i, fv)) comp.triangleBendingStiffness = clampf(fv, 0.0f, 1.0f);
                        else skipValue(s, i);
                    } else if (sec == "inertia") {
                        if (f == "movementInertia" && readNumber(s, i, fv)) comp.movementInertia = clampf(fv, 0.0f, 1.0f);
                        else if (f == "rotationInertia" && readNumber(s, i, fv)) comp.rotationInertia = clampf(fv, 0.0f, 1.0f);
                        else if (f == "depthInertia" && readNumber(s, i, fv)) comp.depthInertia = clampf(fv, 0.0f, 1.0f);
                        else if (f == "centrifugalAcceleration" && readNumber(s, i, fv)) comp.centrifugalAccel = clampf(fv, 0.0f, 1.0f);
                        else if (f == "movementSpeedLimit" && readNumber(s, i, fv)) comp.movementSpeedLimit = clampf(fv, 0.1f, 30.0f);
                        else if (f == "particleSpeedLimit" && readNumber(s, i, fv)) comp.particleSpeedLimit = clampf(fv, 0.1f, 30.0f);
                        else if (f == "teleportDistance" && readNumber(s, i, fv)) comp.teleportDistance = clampf(fv, 0.1f, 5.0f);
                        else skipValue(s, i);
                    } else if (sec == "motionBounds") {
                        if (f == "useMaxDistance" && readBool(s, i, bv)) comp.useMaxDistance = bv;
                        else if (f == "maxDistance") readDepthCurve(s, i, comp.maxDistance, 0.01f, 2.0f);
                        else if (f == "useBackstop" && readBool(s, i, bv)) comp.useBackstop = bv;
                        else if (f == "backstopRadius" && readNumber(s, i, fv)) comp.backstopRadius = clampf(fv, 0.01f, 2.0f);
                        else if (f == "backstopOffset") readDepthCurve(s, i, comp.backstopOffset, -0.5f, 0.5f);
                        else if (f == "stiffness" && readNumber(s, i, fv)) comp.motionBoundsStiffness = clampf(fv, 0.0f, 1.0f);
                        else skipValue(s, i);
                    } else if (sec == "springBone") {
                        if (f == "useSpring" && readBool(s, i, bv)) comp.useSpring = bv;
                        else if (f == "elasticity" && readNumber(s, i, fv)) comp.springElasticity = clampf(fv, 0.01f, 1.0f);
                        else if (f == "stiffness" && readNumber(s, i, fv)) comp.springStiffness = clampf(fv, 0.0f, 1.0f);
                        else if (f == "inert" && readNumber(s, i, fv)) comp.springInert = clampf(fv, 0.0f, 1.0f);
                        else if (f == "springPower" && readNumber(s, i, fv)) comp.springPower = clampf(fv, 0.0f, 0.25f);
                        else if (f == "limitDistance" && readNumber(s, i, fv)) comp.springLimitDist = clampf(fv, 0.005f, 0.50f);
                        else if (f == "normalLimitRatio" && readNumber(s, i, fv)) comp.springNormalLimit = clampf(fv, 0.0f, 1.0f);
                        else if (f == "springNoise" && readNumber(s, i, fv)) comp.springNoise = clampf(fv, 0.0f, 1.0f);
                        else if (f == "freezeAxis" && readString(s, i, sv)) comp.freezeAxis = freezeAxisFromName(sv);
                        else skipValue(s, i);
                    } else if (sec == "colliderCollision") {
                        if (f == "mode" && readString(s, i, sv)) comp.colliderMode = colliderModeFromName(sv);
                        else if (f == "radius") readDepthCurve(s, i, comp.colliderRadius, 0.004f, 0.25f);
                        else if (f == "friction" && readNumber(s, i, fv)) comp.colliderFriction = clampf(fv, 0.0f, 1.0f);
                        else skipValue(s, i);
                    } else if (sec == "selfCollision") {
                        if (f == "mode" && readString(s, i, sv)) comp.selfCollisionMode = selfCollisionModeFromName(sv);
                        else if (f == "surfaceThickness") readDepthCurve(s, i, comp.selfThickness, 0.002f, 0.15f);
                        else skipValue(s, i);
                    }
                    skipWs(s, i);
                    if (i < s.size() && s[i] == ',') ++i;
                }
            }
        } else {
            skipValue(s, i);
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void parseProxyNodesArray(const std::string& s, size_t& i, std::vector<ProxyNodeConfig>& nodes) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        if (s[i] != '{') {
            skipValue(s, i);
        } else {
            ++i;
            ProxyNodeConfig pn;
            pn.index = static_cast<int>(nodes.size());
            while (i < s.size()) {
                skipWs(s, i);
                if (i < s.size() && s[i] == '}') {
                    ++i;
                    break;
                }
                std::string f;
                if (!readString(s, i, f)) break;
                skipWs(s, i);
                if (i >= s.size() || s[i] != ':') break;
                ++i;
                float fv = 0.0f;
                bool bv = false;
                if (f == "index" && readNumber(s, i, fv)) pn.index = std::max(0, static_cast<int>(fv));
                else if (f == "bone") readString(s, i, pn.boneName);
                else if (f == "driverBone") readString(s, i, pn.driverBoneName);
                else if (f == "isFixed" && readBool(s, i, bv)) pn.isFixed = bv;
                else if (f == "depth" && readNumber(s, i, fv)) pn.depth = clampf(fv, 0.0f, 1.0f);
                else if (f == "pos") readVec3(s, i, pn.restPos);
                else if (f == "normal") {
                    if (readVec3(s, i, pn.restNormal)) pn.restNormal = vNorm(pn.restNormal, {0.0f, 0.0f, 1.0f});
                } else skipValue(s, i);
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            if (!pn.boneName.empty()) pn.boneTag = vh_ext::boneTagOf(pn.boneName);
            if (!pn.driverBoneName.empty()) pn.driverBoneTag = vh_ext::boneTagOf(pn.driverBoneName);
            nodes.push_back(std::move(pn));
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void parseTuple3Float(const std::string& s, size_t& i, int& outA, int& outB, float& outLen, bool& ok) {
    ok = false;
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    float vals[3] = {0.0f, 0.0f, 0.0f};
    int k = 0;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        float v = 0.0f;
        if (readNumber(s, i, v)) {
            if (k < 3) vals[k++] = v;
        } else {
            skipValue(s, i);
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    if (k >= 3) {
        outA = static_cast<int>(vals[0]);
        outB = static_cast<int>(vals[1]);
        outLen = std::max(0.002f, vals[2]);
        ok = true;
    }
}

void parseDistanceEdgesArray(const std::string& s, size_t& i, std::vector<DistanceEdgeConfig>& edges) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        int a = 0, b = 0;
        float rl = 0.05f;
        bool ok = false;
        parseTuple3Float(s, i, a, b, rl, ok);
        if (ok && a != b && a >= 0 && b >= 0) edges.push_back({a, b, rl});
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void parseTetherRootsArray(const std::string& s, size_t& i, std::vector<TetherRootConfig>& tethers) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        int node = 0, root = 0;
        float rl = 0.10f;
        bool ok = false;
        parseTuple3Float(s, i, node, root, rl, ok);
        if (ok && node != root && node >= 0 && root >= 0) tethers.push_back({node, root, rl});
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void parseBendingTrianglesArray(const std::string& s, size_t& i, std::vector<BendingTriConfig>& tris) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        if (s[i] == '[') {
            ++i;
            float vals[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
            int k = 0;
            while (i < s.size()) {
                skipWs(s, i);
                if (i < s.size() && s[i] == ']') {
                    ++i;
                    break;
                }
                float v = 0.0f;
                if (readNumber(s, i, v)) {
                    if (k < 6) vals[k++] = v;
                } else {
                    skipValue(s, i);
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            if (k >= 5) {
                BendingTriConfig bt;
                bt.p0 = static_cast<int>(vals[0]);
                bt.p1 = static_cast<int>(vals[1]);
                bt.p2 = static_cast<int>(vals[2]);
                bt.p3 = static_cast<int>(vals[3]);
                bt.restAngle = vals[4];
                bt.restSign = (k >= 6 && vals[5] < 0.0f) ? -1.0f : 1.0f;
                if (bt.p0 >= 0 && bt.p1 >= 0 && bt.p2 >= 0 && bt.p3 >= 0) {
                    tris.push_back(bt);
                }
            }
        } else {
            skipValue(s, i);
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void parseLateralEdgesArray(const std::string& s, size_t& i, std::vector<BoneConstraintConfig>& outLinks) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        if (s[i] == '[') {
            ++i;
            std::string ba, bb;
            float rl = 0.14f;
            readString(s, i, ba);
            skipWs(s, i);
            if (i < s.size() && s[i] == ',') ++i;
            readString(s, i, bb);
            skipWs(s, i);
            if (i < s.size() && s[i] == ',') {
                ++i;
                readNumber(s, i, rl);
            }
            while (i < s.size() && s[i] != ']') ++i;
            if (i < s.size() && s[i] == ']') ++i;
            if (!ba.empty() && !bb.empty() && ba != bb) {
                BoneConstraintConfig bc;
                bc.boneNameA = ba;
                bc.boneNameB = bb;
                bc.restLength = std::max(0.01f, rl);
                bc.compliance = ComplianceType::Leather;
                outLinks.push_back(std::move(bc));
            }
        } else {
            skipValue(s, i);
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void parseComponentsArray(const std::string& s, size_t& i, std::vector<ClothComponentConfig>& comps,
                          std::vector<BoneConstraintConfig>& lateralOut) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') {
        skipValue(s, i);
        return;
    }
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            break;
        }
        if (s[i] != '{') {
            skipValue(s, i);
        } else {
            ++i;
            ClothComponentConfig comp;
            while (i < s.size()) {
                skipWs(s, i);
                if (i < s.size() && s[i] == '}') {
                    ++i;
                    break;
                }
                std::string f;
                if (!readString(s, i, f)) break;
                skipWs(s, i);
                if (i >= s.size() || s[i] != ':') break;
                ++i;
                bool bv = true;
                std::string sv;
                if (f == "id") readString(s, i, comp.id);
                else if (f == "name") readString(s, i, comp.name);
                else if (f == "region") readString(s, i, comp.region);
                else if (f == "enabled" && readBool(s, i, bv)) comp.enabled = bv;
                else if (f == "simType" && readString(s, i, sv)) comp.simType = simTypeFromName(sv);
                else if (f == "params") parseClothParamsObject(s, i, comp);
                else if (f == "bones") {
                    skipWs(s, i);
                    if (i < s.size() && s[i] == '[') {
                        ++i;
                        while (i < s.size()) {
                            skipWs(s, i);
                            if (i < s.size() && s[i] == ']') {
                                ++i;
                                break;
                            }
                            if (s[i] == '{') {
                                ++i;
                                std::string bName;
                                while (i < s.size()) {
                                    skipWs(s, i);
                                    if (i < s.size() && s[i] == '}') {
                                        ++i;
                                        break;
                                    }
                                    std::string bf;
                                    if (!readString(s, i, bf)) break;
                                    skipWs(s, i);
                                    if (i >= s.size() || s[i] != ':') break;
                                    ++i;
                                    if (bf == "bone") readString(s, i, bName);
                                    else skipValue(s, i);
                                    skipWs(s, i);
                                    if (i < s.size() && s[i] == ',') ++i;
                                }
                                if (!bName.empty()) comp.boneNames.push_back(bName);
                            } else {
                                skipValue(s, i);
                            }
                            skipWs(s, i);
                            if (i < s.size() && s[i] == ',') ++i;
                        }
                    } else {
                        skipValue(s, i);
                    }
                } else if (f == "lateralEdges") {
                    parseLateralEdgesArray(s, i, lateralOut);
                } else if (f == "proxyNodes") {
                    parseProxyNodesArray(s, i, comp.proxyNodes);
                } else if (f == "distanceEdges") {
                    parseDistanceEdgesArray(s, i, comp.distanceEdges);
                } else if (f == "tetherRoots") {
                    parseTetherRootsArray(s, i, comp.tetherRoots);
                } else if (f == "bendingTriangles") {
                    parseBendingTrianglesArray(s, i, comp.bendingTriangles);
                } else {
                    skipValue(s, i);
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            if (comp.enabled) {
                comps.push_back(std::move(comp));
            }
        }
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
}

void projectColliderSingle(Vec3& pos, float radius, const ColliderConfig& col, const Vec3& colOrigin) {
    const Vec3 center = vAdd(colOrigin, col.offset);
    if (col.type == ColliderType::Sphere) {
        projectSphereLimit(pos, radius, center, col.radius, col.limitOuter);
    } else if (col.type == ColliderType::Capsule) {
        const Vec3 ax = vNorm(col.axis, {0.0f, 1.0f, 0.0f});
        const float halfL = col.length * 0.5f;
        projectTaperedCapsuleLimit(pos, radius, vSub(center, vScale(ax, halfL)),
                                   vAdd(center, vScale(ax, halfL)), col.radius, col.radiusEnd, col.limitOuter);
    } else if (col.type == ColliderType::Box) {
        projectBoxLimit(pos, radius, center, col.extent);
    } else if (col.type == ColliderType::Planar) {
        projectPlanarLimit(pos, radius, center, col.axis);
    }
}

}  // namespace

uint32_t regionMaskFromName(const std::string& region) {
    const std::string r = toLowerAscii(region);
    if (r == "chest") return kRegionChest;
    if (r == "head") return kRegionHead;
    if (r == "pelvis") return kRegionPelvis;
    if (r == "arm") return kRegionArm;
    if (r == "leg") return kRegionLeg;
    return kRegionTorso;
}

SimType simTypeFromName(const std::string& name) {
    const std::string s = toLowerAscii(name);
    if (s == "mesh_cloth" || s == "meshcloth" || s == "mesh") return SimType::MeshCloth;
    if (s == "spring_bone" || s == "springbone" || s == "spring") return SimType::SpringBone;
    return SimType::BoneCloth;
}

ColliderMode colliderModeFromName(const std::string& name) {
    const std::string s = toLowerAscii(name);
    if (s == "none" || s == "off") return ColliderMode::None;
    if (s == "edge") return ColliderMode::Edge;
    return ColliderMode::Point;
}

SelfCollisionMode selfCollisionModeFromName(const std::string& name) {
    const std::string s = toLowerAscii(name);
    if (s == "full_mesh" || s == "fullmesh" || s == "on") return SelfCollisionMode::FullMesh;
    return SelfCollisionMode::None;
}

FreezeAxis freezeAxisFromName(const std::string& name) {
    const std::string s = toLowerAscii(name);
    if (s == "x") return FreezeAxis::X;
    if (s == "y") return FreezeAxis::Y;
    if (s == "z") return FreezeAxis::Z;
    return FreezeAxis::None;
}

JointType jointTypeFromName(const std::string& name) {
    const std::string s = toLowerAscii(name);
    if (s == "elliptical") return JointType::Elliptical;
    if (s == "hinge") return JointType::Hinge;
    if (s == "planar_x" || s == "planarx") return JointType::PlanarX;
    if (s == "planar_y" || s == "planary") return JointType::PlanarY;
    if (s == "planar_z" || s == "planarz") return JointType::PlanarZ;
    return JointType::Ball;
}

ComplianceType complianceFromName(const std::string& name) {
    const std::string s = toLowerAscii(name);
    if (s == "concrete") return ComplianceType::Concrete;
    if (s == "wood") return ComplianceType::Wood;
    if (s == "tendon") return ComplianceType::Tendon;
    if (s == "rubber") return ComplianceType::Rubber;
    if (s == "muscle") return ComplianceType::Muscle;
    if (s == "fat") return ComplianceType::Fat;
    return ComplianceType::Leather;
}

ColliderType colliderTypeFromName(const std::string& name) {
    const std::string s = toLowerAscii(name);
    if (s == "capsule") return ColliderType::Capsule;
    if (s == "box") return ColliderType::Box;
    if (s == "planar" || s == "plane") return ColliderType::Planar;
    return ColliderType::Sphere;
}

float evalDepthCurve(const DepthCurve& curve, float depth) {
    if (!curve.useCurve) return curve.value;
    const float t = clampf(depth, 0.0f, 1.0f);
    return curve.value * (curve.start + (curve.end - curve.start) * t);
}

// ---- VicePhysics & ViceCloth Geometry, Joint Angle & Constraint Solvers ----

bool projectSphereLimit(Vec3& pos, float boneRadius, const Vec3& center, float colRadius, bool limitOuter) {
    const float dx = pos.x - center.x;
    const float dy = pos.y - center.y;
    const float dz = pos.z - center.z;
    const float distSq = dx * dx + dy * dy + dz * dz;
    if (!limitOuter) {
        const float minDist = colRadius + boneRadius;
        if (distSq < minDist * minDist) {
            const float dist = std::sqrt(distSq);
            if (dist > 1e-6f) {
                const float s = minDist / dist;
                pos = {center.x + dx * s, center.y + dy * s, center.z + dz * s};
            } else {
                pos = {center.x, center.y + minDist, center.z};
            }
            return true;
        }
        return false;
    } else {
        const float maxDist = std::max(0.005f, colRadius - boneRadius);
        if (distSq > maxDist * maxDist) {
            const float dist = std::sqrt(distSq);
            const float s = maxDist / dist;
            pos = {center.x + dx * s, center.y + dy * s, center.z + dz * s};
            return true;
        }
        return false;
    }
}

bool projectTaperedCapsuleLimit(Vec3& pos, float boneRadius, const Vec3& segA, const Vec3& segB,
                                float rStart, float rEnd, bool limitInside) {
    const Vec3 ab = vSub(segB, segA);
    const float abLenSq = vLenSq(ab);
    float t = 0.0f;
    if (abLenSq > 1e-8f) {
        t = clampf(vDot(vSub(pos, segA), ab) / abLenSq, 0.0f, 1.0f);
    }
    const float colRadius = std::max(0.004f, rStart + (rEnd - rStart) * t);
    const Vec3 closest = vAdd(segA, vScale(ab, t));
    const Vec3 diff = vSub(pos, closest);
    const float distSq = vLenSq(diff);
    if (!limitInside) {
        const float minDist = colRadius + boneRadius;
        if (distSq < minDist * minDist) {
            const float dist = std::sqrt(distSq);
            if (dist > 1e-6f) {
                pos = vAdd(closest, vScale(diff, minDist / dist));
            } else {
                pos = {closest.x + minDist, closest.y, closest.z};
            }
            return true;
        }
        return false;
    } else {
        const float maxDist = std::max(0.005f, colRadius - boneRadius);
        if (distSq > maxDist * maxDist) {
            const float dist = std::sqrt(distSq);
            pos = vAdd(closest, vScale(diff, maxDist / dist));
            return true;
        }
        return false;
    }
}

bool projectCapsuleLimit(Vec3& pos, float boneRadius, const Vec3& segA, const Vec3& segB, float colRadius) {
    return projectTaperedCapsuleLimit(pos, boneRadius, segA, segB, colRadius, colRadius, false);
}

bool projectBoxLimit(Vec3& pos, float boneRadius, const Vec3& boxCenter, const Vec3& halfExtents) {
    Vec3 local = vSub(pos, boxCenter);
    const float hx = std::max(0.005f, halfExtents.x);
    const float hy = std::max(0.005f, halfExtents.y);
    const float hz = std::max(0.005f, halfExtents.z);

    const bool inside = std::fabs(local.x) < hx && std::fabs(local.y) < hy && std::fabs(local.z) < hz;
    if (inside) {
        // Minimum-penetration-axis interior push-out.
        const float px = hx - std::fabs(local.x);
        const float py = hy - std::fabs(local.y);
        const float pz = hz - std::fabs(local.z);
        if (px <= py && px <= pz) local.x = (local.x >= 0.0f ? 1.0f : -1.0f) * (hx + boneRadius);
        else if (py <= pz) local.y = (local.y >= 0.0f ? 1.0f : -1.0f) * (hy + boneRadius);
        else local.z = (local.z >= 0.0f ? 1.0f : -1.0f) * (hz + boneRadius);
        pos = vAdd(boxCenter, local);
        return true;
    }

    const Vec3 clamped{clampf(local.x, -hx, hx), clampf(local.y, -hy, hy), clampf(local.z, -hz, hz)};
    const Vec3 diff = vSub(local, clamped);
    const float distSq = vLenSq(diff);
    if (distSq < boneRadius * boneRadius) {
        const float dist = std::sqrt(distSq);
        if (dist > 1e-6f) {
            local = vAdd(clamped, vScale(diff, boneRadius / dist));
        } else {
            local.y = hy + boneRadius;
        }
        pos = vAdd(boxCenter, local);
        return true;
    }
    return false;
}

bool projectPlanarLimit(Vec3& pos, float boneRadius, const Vec3& planePoint, const Vec3& planeNormal) {
    const float nLen = vLen(planeNormal);
    if (nLen < 1e-6f) return false;
    const Vec3 n{planeNormal.x / nLen, planeNormal.y / nLen, planeNormal.z / nLen};
    const float signedDist = vDot(vSub(pos, planePoint), n);
    if (signedDist < boneRadius) {
        pos = vAdd(pos, vScale(n, boneRadius - signedDist));
        return true;
    }
    return false;
}

bool projectEdgeColliderLimit(Vec3& posA, Vec3& posB, float invMassA, float invMassB, float radius,
                              const ColliderConfig& col, const Vec3& colOrigin) {
    if (invMassA + invMassB <= 1e-8f) return false;
    const Vec3 ab = vSub(posB, posA);
    const float a = vLenSq(ab);
    if (a < 1e-10f) return false;
    const Vec3 center = vAdd(colOrigin, col.offset);
    float s = 0.5f;
    if (col.type == ColliderType::Sphere) {
        s = clampf(vDot(vSub(center, posA), ab) / a, 0.0f, 1.0f);
    } else if (col.type == ColliderType::Capsule) {
        const Vec3 ax = vNorm(col.axis, {0.0f, 1.0f, 0.0f});
        const float halfL = col.length * 0.5f;
        const Vec3 segA = vSub(center, vScale(ax, halfL));
        const Vec3 segB = vAdd(center, vScale(ax, halfL));
        const Vec3 cd = vSub(segB, segA);
        const Vec3 r = vSub(posA, segA);
        const float e = vLenSq(cd);
        const float f = vDot(cd, r);
        if (e <= 1e-8f) {
            s = clampf(-vDot(ab, r) / a, 0.0f, 1.0f);
        } else {
            const float c = vDot(ab, r);
            const float b = vDot(ab, cd);
            const float denom = a * e - b * b;
            s = denom > 1e-8f ? clampf((b * f - c * e) / denom, 0.0f, 1.0f) : 0.5f;
        }
    } else if (col.type == ColliderType::Planar) {
        const Vec3 n = vNorm(col.axis, {0.0f, 1.0f, 0.0f});
        const float dA = vDot(vSub(posA, center), n);
        const float dB = vDot(vSub(posB, center), n);
        s = dA < dB ? 0.25f : 0.75f;
    }

    const Vec3 orig = vAdd(posA, vScale(ab, s));
    Vec3 mid = orig;
    bool hit = false;
    if (col.type == ColliderType::Sphere) {
        hit = projectSphereLimit(mid, radius, center, col.radius, col.limitOuter);
    } else if (col.type == ColliderType::Capsule) {
        const Vec3 ax = vNorm(col.axis, {0.0f, 1.0f, 0.0f});
        const float halfL = col.length * 0.5f;
        hit = projectTaperedCapsuleLimit(mid, radius, vSub(center, vScale(ax, halfL)),
                                         vAdd(center, vScale(ax, halfL)), col.radius, col.radiusEnd, col.limitOuter);
    } else if (col.type == ColliderType::Box) {
        hit = projectBoxLimit(mid, radius, center, col.extent);
    } else if (col.type == ColliderType::Planar) {
        hit = projectPlanarLimit(mid, radius, center, col.axis);
    }
    if (!hit) return false;

    const Vec3 corr = vSub(mid, orig);
    const float wA = (1.0f - s) * invMassA;
    const float wB = s * invMassB;
    const float denom = (1.0f - s) * (1.0f - s) * invMassA + s * s * invMassB;
    if (denom <= 1e-8f) return false;
    posA = vAdd(posA, vScale(corr, wA / denom));
    posB = vAdd(posB, vScale(corr, wB / denom));
    return true;
}

// Double-precision 12-iteration Newton-Eberly closest-point-on-ellipse projection with asymmetric semi-axes per quadrant.
bool clampEllipticalAngle(float& pitchDeg, float& yawDeg, float pitchMin, float pitchMax, float yawMin, float yawMax) {
    const double a = std::max(0.5, static_cast<double>(pitchDeg >= 0.0f ? std::fabs(pitchMax) : std::fabs(pitchMin)));
    const double b = std::max(0.5, static_cast<double>(yawDeg >= 0.0f ? std::fabs(yawMax) : std::fabs(yawMin)));
    const double sp = (pitchDeg < 0.0f && pitchMin >= 0.0f)
        ? 0.0
        : ((pitchDeg > 0.0f && pitchMax <= 0.0f) ? 0.0 : static_cast<double>(pitchDeg));
    const double sy = (yawDeg < 0.0f && yawMin >= 0.0f)
        ? 0.0
        : ((yawDeg > 0.0f && yawMax <= 0.0f) ? 0.0 : static_cast<double>(yawDeg));

    const double normSq = (sp * sp) / (a * a) + (sy * sy) / (b * b);
    if (normSq <= 1.0) {
        const bool changed = (static_cast<float>(sp) != pitchDeg) || (static_cast<float>(sy) != yawDeg);
        pitchDeg = static_cast<float>(sp);
        yawDeg = static_cast<float>(sy);
        return changed;
    }

    const double signP = sp < 0.0 ? -1.0 : 1.0;
    const double signY = sy < 0.0 ? -1.0 : 1.0;
    const bool swapped = b > a;
    const double e0 = swapped ? b : a;
    const double e1 = swapped ? a : b;
    const double y0 = swapped ? std::fabs(sy) : std::fabs(sp);
    const double y1 = swapped ? std::fabs(sp) : std::fabs(sy);

    double x0 = 0.0, x1 = 0.0;
    if (y1 > 1e-9) {
        if (y0 > 1e-9) {
            const double z0 = y0 / e0;
            const double z1 = y1 / e1;
            const double r0 = (e0 / e1) * (e0 / e1);
            double t = std::max(r0 * z0 - 1.0, z1 - 1.0);
            const double tMin = -1.0 + 1e-12;
            if (t < tMin) t = tMin;
            for (int iter = 0; iter < 12; ++iter) {
                const double d0 = t + r0;
                const double d1 = t + 1.0;
                const double n0 = (r0 * z0) / d0;
                const double n1 = z1 / d1;
                const double g = n0 * n0 + n1 * n1 - 1.0;
                if (std::fabs(g) < 1e-10) break;
                const double dg = -2.0 * ((n0 * n0) / d0 + (n1 * n1) / d1);
                if (std::fabs(dg) < 1e-14) break;
                t = std::max(tMin, t - g / dg);
            }
            x0 = (r0 * y0) / (t + r0);
            x1 = y1 / (t + 1.0);
        } else {
            x0 = 0.0;
            x1 = e1;
        }
    } else {
        const double num0 = e0 * y0;
        const double denom = e0 * e0 - e1 * e1;
        if (denom > 1e-9 && num0 < denom) {
            const double xde0 = num0 / denom;
            x0 = e0 * xde0;
            x1 = e1 * std::sqrt(std::max(0.0, 1.0 - xde0 * xde0));
        } else {
            x0 = e0;
            x1 = 0.0;
        }
    }

    pitchDeg = static_cast<float>(signP * (swapped ? x1 : x0));
    yawDeg = static_cast<float>(signY * (swapped ? x0 : x1));
    return true;
}

Vec3 applyJointAngleLimit(const Vec3& dir, const Vec3& restDir, const Vec3& basisPitch, const Vec3& basisYaw,
                          const BoneConfig& cfg) {
    const Vec3 r = vNorm(restDir);
    Vec3 out = vNorm(dir, r);
    const float maxAngle = clampf(cfg.maxAngle, 1.0f, 88.0f);
    const float pMin = clampf(cfg.pitchMin, -88.0f, 0.0f);
    const float pMax = clampf(cfg.pitchMax, 0.0f, 88.0f);
    const float yMin = clampf(cfg.yawMin, -88.0f, 0.0f);
    const float yMax = clampf(cfg.yawMax, 0.0f, 88.0f);

    if (cfg.jointType == JointType::PlanarX || cfg.jointType == JointType::PlanarY || cfg.jointType == JointType::PlanarZ) {
        const Vec3 lockAxis = (cfg.jointType == JointType::PlanarX)
            ? Vec3{1.0f, 0.0f, 0.0f}
            : (cfg.jointType == JointType::PlanarY ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f});
        const Vec3 delta = vSub(out, r);
        const Vec3 proj = vSub(delta, vScale(lockAxis, vDot(delta, lockAxis)));
        out = vNorm(vAdd(r, proj), r);
    }

    if (cfg.jointType == JointType::Hinge) {
        const float cRest = vDot(out, r);
        const float cPitch = vDot(out, basisPitch);
        const float ang = clampf(std::atan2(cPitch, cRest) * kRad2Deg, pMin, pMax) * kDeg2Rad;
        return vNorm(vAdd(vScale(r, std::cos(ang)), vScale(basisPitch, std::sin(ang))), r);
    }

    if (cfg.jointType == JointType::Elliptical) {
        const float cRest = clampf(vDot(out, r), -0.9999f, 1.0f);
        const float cPitch = vDot(out, basisPitch);
        const float cYaw = vDot(out, basisYaw);
        const float totalRad = std::acos(cRest);
        const float planarLen = std::hypot(cPitch, cYaw);
        if (planarLen < 1e-6f || totalRad < 1e-6f) return out;
        const float totalDeg = totalRad * kRad2Deg;
        float pitchDeg = totalDeg * (cPitch / planarLen);
        float yawDeg = totalDeg * (cYaw / planarLen);
        if (!clampEllipticalAngle(pitchDeg, yawDeg, pMin, pMax, yMin, yMax)) return out;
        const float newNorm = std::hypot(pitchDeg, yawDeg);
        const float newTotalRad = newNorm * kDeg2Rad;
        if (newTotalRad < 1e-6f) return r;
        const float sinT = std::sin(newTotalRad);
        const float cosT = std::cos(newTotalRad);
        const float invN = 1.0f / newNorm;
        return vNorm(vAdd(vScale(r, cosT),
                          vAdd(vScale(basisPitch, sinT * pitchDeg * invN),
                               vScale(basisYaw, sinT * yawDeg * invN))),
                     r);
    }

    // Ball / Cone limit
    const float d = clampf(vDot(out, r), -1.0f, 1.0f);
    const float angDeg = std::acos(d) * kRad2Deg;
    if (angDeg <= maxAngle) return out;
    const Vec3 tangent = vSub(out, vScale(r, d));
    if (vLenSq(tangent) < 1e-10f) return r;
    const Vec3 tNorm = vNorm(tangent);
    const float rad = maxAngle * kDeg2Rad;
    return vNorm(vAdd(vScale(r, std::cos(rad)), vScale(tNorm, std::sin(rad))), r);
}

void enforceBoneLength(Vec3& tipPos, const Vec3& rootPos, float boneLen) {
    const float len = std::max(0.01f, boneLen);
    const Vec3 diff = vSub(tipPos, rootPos);
    const float d = vLen(diff);
    if (d > 1e-6f) {
        tipPos = vAdd(rootPos, vScale(diff, len / d));
    } else {
        tipPos = {rootPos.x, rootPos.y - len, rootPos.z};
    }
}

bool solveXpbdBoneConstraint(Vec3& posA, Vec3& posB, float restLen, float compliance, float dt, float& lambda) {
    const Vec3 diff = vSub(posA, posB);
    const float dist = vLen(diff);
    if (dist < 1e-6f) return false;
    const float C = dist - std::max(0.005f, restLen);
    if (std::fabs(C) < 1e-6f) return false;
    const float dtSq = std::max(1e-8f, dt * dt);
    const float alpha = compliance / dtSq;
    const float deltaLambda = (-C - alpha * lambda) / (2.0f + alpha);
    lambda += deltaLambda;
    const Vec3 n{diff.x / dist, diff.y / dist, diff.z / dist};
    posA = vAdd(posA, vScale(n, deltaLambda));
    posB = vSub(posB, vScale(n, deltaLambda));
    return true;
}

bool solveTetherConstraint(Vec3& pos, const Vec3& rootPos, float restLen, float compressionLimit, float stretchLimit) {
    const Vec3 diff = vSub(pos, rootPos);
    const float dist = vLen(diff);
    if (dist < 1e-6f || restLen <= 1e-6f) return false;
    const float minDist = restLen * clampf(1.0f - compressionLimit, 0.05f, 1.0f);
    const float maxDist = restLen * std::max(1.0f, stretchLimit);
    float target = dist;
    if (dist > maxDist) target = maxDist;
    else if (dist < minDist) target = minDist;
    else return false;
    pos = vAdd(rootPos, vScale(diff, target / dist));
    return true;
}

bool solveDistanceConstraint(Vec3& posA, Vec3& posB, float invMassA, float invMassB, float restLen, float stiffness) {
    const float wSum = invMassA + invMassB;
    const float k = clampf(stiffness, 0.0f, 1.0f);
    if (wSum <= 1e-8f || k <= 1e-5f) return false;
    const Vec3 diff = vSub(posB, posA);
    const float dist = vLen(diff);
    if (dist < 1e-6f) return false;
    const float rel = (dist - std::max(0.002f, restLen)) / dist;
    if (std::fabs(rel) < 1e-6f) return false;
    const float cA = (invMassA / wSum) * k * rel;
    const float cB = (invMassB / wSum) * k * rel;
    posA = vAdd(posA, vScale(diff, cA));
    posB = vSub(posB, vScale(diff, cB));
    return true;
}

bool solveTriangleBendingConstraint(Vec3& p0, Vec3& p1, Vec3& p2, Vec3& p3,
                                    float restAngle, float restSign, float stiffness,
                                    float inv0, float inv1, float inv2, float inv3) {
    const float k = clampf(stiffness, 0.0f, 1.0f);
    if (k <= 1e-5f || (inv0 + inv1 + inv2 + inv3) <= 1e-8f) return false;

    const Vec3 e = vSub(p1, p0);
    const float eLen = vLen(e);
    if (eLen < 1e-6f) return false;
    const Vec3 eHat = vScale(e, 1.0f / eLen);

    const Vec3 p20 = vSub(p2, p0);
    const Vec3 p30 = vSub(p3, p0);
    const Vec3 n1Raw = vCross(e, p20);
    const Vec3 n2Raw = vCross(e, p30);
    const float n1Len = vLen(n1Raw);
    const float n2Len = vLen(n2Raw);
    if (n1Len < 1e-7f || n2Len < 1e-7f) return false;
    const Vec3 n1 = vScale(n1Raw, 1.0f / n1Len);
    const Vec3 n2 = vScale(n2Raw, 1.0f / n2Len);

    const float cosPhi = clampf(vDot(n1, n2), -1.0f, 1.0f);
    const float sinPhi = vDot(vCross(n1, n2), eHat);
    const float phi = std::atan2(sinPhi, cosPhi);
    float delta = phi - restAngle;
    while (delta > kPi) delta -= 2.0f * kPi;
    while (delta < -kPi) delta += 2.0f * kPi;
    if (std::fabs(delta) < 1e-5f) return false;

    const Vec3 q2 = vScale(n1, eLen / n1Len);
    const Vec3 q3 = vScale(n2, -eLen / n2Len);
    const float c20 = vDot(eHat, p20) / eLen;
    const float c30 = vDot(eHat, p30) / eLen;
    const Vec3 q1 = vAdd(vScale(q2, -c20), vScale(q3, -c30));
    const Vec3 q0 = vAdd(vScale(q2, c20 - 1.0f), vScale(q3, c30 - 1.0f));

    const float denom = inv0 * vLenSq(q0) + inv1 * vLenSq(q1) + inv2 * vLenSq(q2) + inv3 * vLenSq(q3);
    if (denom < 1e-10f) return false;
    (void)restSign;
    const float lambda = -(delta * k) / denom;
    if (inv0 > 0.0f) p0 = vAdd(p0, vScale(q0, inv0 * lambda));
    if (inv1 > 0.0f) p1 = vAdd(p1, vScale(q1, inv1 * lambda));
    if (inv2 > 0.0f) p2 = vAdd(p2, vScale(q2, inv2 * lambda));
    if (inv3 > 0.0f) p3 = vAdd(p3, vScale(q3, inv3 * lambda));
    return true;
}

bool solveMotionBoundsConstraint(Vec3& pos, const Vec3& basePos, const Vec3& baseNormal,
                                 bool useMaxDist, float maxDist,
                                 bool useBackstop, float backstopRadius, float backstopOffset,
                                 float stiffness) {
    const float k = clampf(stiffness, 0.0f, 1.0f);
    if (k <= 1e-5f) return false;
    bool moved = false;

    if (useBackstop && backstopRadius > 1e-4f && vLenSq(baseNormal) > 1e-8f) {
        const Vec3 n = vNorm(baseNormal, {0.0f, 0.0f, 1.0f});
        const Vec3 bsCenter = vSub(basePos, vScale(n, backstopRadius + backstopOffset));
        const Vec3 diff = vSub(pos, bsCenter);
        const float distSq = vLenSq(diff);
        if (distSq < backstopRadius * backstopRadius) {
            const float dist = std::sqrt(distSq);
            Vec3 target = (dist > 1e-6f)
                ? vAdd(bsCenter, vScale(diff, backstopRadius / dist))
                : vAdd(bsCenter, vScale(n, backstopRadius));
            pos = vAdd(pos, vScale(vSub(target, pos), k));
            moved = true;
        }
    }

    if (useMaxDist && maxDist > 1e-4f) {
        const Vec3 diff = vSub(pos, basePos);
        const float distSq = vLenSq(diff);
        if (distSq > maxDist * maxDist) {
            const float dist = std::sqrt(distSq);
            const Vec3 target = vAdd(basePos, vScale(diff, maxDist / dist));
            pos = vAdd(pos, vScale(vSub(target, pos), k));
            moved = true;
        }
    }
    return moved;
}

int solveSelfCollisionPass(std::vector<Vec3>& positions, const std::vector<float>& invMasses,
                           const std::vector<float>& radii, float stiffness) {
    const size_t n = positions.size();
    if (n < 2 || invMasses.size() < n || radii.size() < n) return 0;
    const float k = clampf(stiffness, 0.05f, 1.0f);
    int hits = 0;
    for (size_t i = 0; i < n; ++i) {
        for (size_t j = i + 1; j < n; ++j) {
            const float wSum = invMasses[i] + invMasses[j];
            if (wSum <= 1e-8f) continue;
            const float minDist = std::max(0.004f, radii[i] + radii[j]);
            const Vec3 diff = vSub(positions[j], positions[i]);
            const float distSq = vLenSq(diff);
            if (distSq < minDist * minDist && distSq > 1e-12f) {
                const float dist = std::sqrt(distSq);
                const float push = ((minDist - dist) / dist) * k;
                const float cI = (invMasses[i] / wSum) * push;
                const float cJ = (invMasses[j] / wSum) * push;
                positions[i] = vSub(positions[i], vScale(diff, cI));
                positions[j] = vAdd(positions[j], vScale(diff, cJ));
                ++hits;
            }
        }
    }
    return hits;
}

void applyInertiaAndCentrifugal(Vec3& vel, const Vec3& localAccel, float yawRateRad, const Vec3& localPos,
                                float movementInertia, float rotationInertia, float centrifugalAccel,
                                float maxSpeed, float dt) {
    const float h = clampf(dt, 1e-4f, 0.05f);
    const float mInert = clampf(movementInertia, 0.0f, 1.0f);
    const float rInert = clampf(rotationInertia, 0.0f, 1.0f);
    const float cAccel = clampf(centrifugalAccel, 0.0f, 1.0f);

    // Opposite inertial acceleration + tangential turn drag + outward radial centrifugal force (Y-up ped local).
    const Vec3 radial{localPos.x, 0.0f, localPos.z};
    const float rLen = std::hypot(radial.x, radial.z);
    Vec3 cent{0.0f, 0.0f, 0.0f};
    if (rLen > 1e-4f && std::fabs(yawRateRad) > 1e-3f) {
        const float mag = std::min(18.0f, yawRateRad * yawRateRad * rLen * cAccel);
        cent = {(radial.x / rLen) * mag, 0.0f, (radial.z / rLen) * mag};
    }
    const Vec3 rotDrag{-localPos.z * yawRateRad * rInert * 1.6f, 0.0f, localPos.x * yawRateRad * rInert * 1.6f};

    vel.x += (-localAccel.x * mInert + cent.x + rotDrag.x) * h;
    vel.y += (-localAccel.y * mInert) * h;
    vel.z += (-localAccel.z * mInert + cent.z + rotDrag.z) * h;

    const float spd = vLen(vel);
    const float cap = std::max(0.1f, maxSpeed);
    if (spd > cap) {
        vel = vScale(vel, cap / spd);
    }
}

void solveSpringBoneStep(Vec3& pos, Vec3& prevPos, const Vec3& basePos, const Vec3& baseNormal,
                         const Vec3& externalAccel, float elasticity, float damping, float stiffness,
                         float inert, float limitDistance, float normalLimitRatio, FreezeAxis freezeAxis, float dt) {
    const float h = clampf(dt, 1e-4f, 0.05f);
    const float dampFactor = clampf(1.0f - damping, 0.05f, 0.995f);
    const float inertScale = clampf(1.0f - inert, 0.05f, 1.0f);
    Vec3 vel = vScale(vSub(pos, prevPos), dampFactor * inertScale);

    prevPos = pos;
    pos = vAdd(pos, vel);
    pos = vAdd(pos, vScale(externalAccel, h * h));

    // Elastic restoration toward basePos
    const float pull = clampf(elasticity * (0.4f + 0.6f * stiffness) * (h * 60.0f), 0.0f, 0.95f);
    pos = vAdd(pos, vScale(vSub(basePos, pos), pull));

    // Freeze axis lock relative to basePos
    Vec3 rel = vSub(pos, basePos);
    if (freezeAxis == FreezeAxis::X) rel.x = 0.0f;
    else if (freezeAxis == FreezeAxis::Y) rel.y = 0.0f;
    else if (freezeAxis == FreezeAxis::Z) rel.z = 0.0f;

    // Asymmetric normal-direction clamping (prevents inward body clipping while preserving outward bounce)
    if (vLenSq(baseNormal) > 1e-8f && normalLimitRatio < 0.999f) {
        const Vec3 n = vNorm(baseNormal, {0.0f, 0.0f, 1.0f});
        const float along = vDot(rel, n);
        const float maxInward = -std::max(0.002f, limitDistance * clampf(1.0f - normalLimitRatio, 0.05f, 1.0f));
        if (along < maxInward) {
            rel = vAdd(rel, vScale(n, maxInward - along));
        }
    }

    const float dist = vLen(rel);
    const float maxD = std::max(0.004f, limitDistance);
    if (dist > maxD) {
        rel = vScale(rel, maxD / dist);
    }
    pos = vAdd(basePos, rel);
}

void solveProfileConstraints(const Profile& prof, std::vector<SpringState>& states, float dt, const Tuning& tuning,
                             const std::vector<Vec3>* liveBoneOrigins,
                             const std::vector<Vec3>* liveColliderOrigins) {
    if (tuning.jointsMode <= 0 || prof.bones.empty() || states.size() != prof.bones.size()) return;
    const float clampedDt = clampf(dt, 1e-4f, 0.05f);
    const size_t nBones = prof.bones.size();

    // 1. Reconstruct each bone's 3D root, orthonormal rest basis, and current simulated tip in ped-local Y-up space.
    struct WorkBone {
        Vec3 root;
        Vec3 restDir;
        Vec3 basisPitch;
        Vec3 basisYaw;
        Vec3 tip;
        float len = 0.12f;
        bool active = false;
    };
    std::vector<WorkBone> work(nBones);

    for (size_t i = 0; i < nBones; ++i) {
        const BoneConfig& cfg = prof.bones[i];
        const SpringState& st = states[i];
        WorkBone& wb = work[i];
        wb.root = (liveBoneOrigins && i < liveBoneOrigins->size()) ? (*liveBoneOrigins)[i] : cfg.restPos;
        wb.restDir = vNorm(cfg.restDir, defaultRestDirForRegion(cfg.region));
        buildTangentBasis(wb.restDir, wb.basisPitch, wb.basisYaw);
        wb.len = std::max(0.02f, cfg.boneLength);
        wb.active = !st.sleeping;

        const float pitch = st.rx;
        const float yaw = st.ry;
        const float mag = std::hypot(pitch, yaw);
        Vec3 dir = wb.restDir;
        if (mag > 1e-5f) {
            const float rad = clampf(mag, 0.0f, 88.0f) * kDeg2Rad;
            const float sinR = std::sin(rad);
            const float cosR = std::cos(rad);
            const float invM = 1.0f / mag;
            dir = vNorm(vAdd(vScale(wb.restDir, cosR),
                             vAdd(vScale(wb.basisPitch, sinR * pitch * invM),
                                  vScale(wb.basisYaw, sinR * yaw * invM))),
                        wb.restDir);
        }
        wb.tip = vAdd(wb.root, vScale(dir, wb.len));
    }

    // 2. Apply Body Collision Limits (jointsMode==1: planar/floor only; jointsMode>=2: full Sphere/Tapered Capsule/Box/Planar).
    const bool fullColliders = tuning.jointsMode >= 2;
    auto applyBodyCols = [&](size_t i, bool planarOnly) {
        const BoneConfig& cfg = prof.bones[i];
        WorkBone& wb = work[i];
        const uint32_t boneMask = cfg.regionMask & cfg.collideMask;
        for (size_t c = 0; c < prof.colliders.size(); ++c) {
            const ColliderConfig& col = prof.colliders[c];
            if (planarOnly && col.type != ColliderType::Planar) continue;
            if ((col.categoryMask & boneMask) == 0u) continue;
            const Vec3 colOrigin = (liveColliderOrigins && c < liveColliderOrigins->size())
                ? (*liveColliderOrigins)[c]
                : Vec3{0.0f, 0.0f, 0.0f};
            const Vec3 center = vAdd(colOrigin, col.offset);

            if (col.type == ColliderType::Sphere) {
                projectSphereLimit(wb.tip, cfg.radius, center, col.radius, col.limitOuter);
            } else if (col.type == ColliderType::Capsule) {
                const Vec3 ax = vNorm(col.axis, {0.0f, 1.0f, 0.0f});
                const float halfL = col.length * 0.5f;
                projectTaperedCapsuleLimit(wb.tip, cfg.radius, vSub(center, vScale(ax, halfL)),
                                           vAdd(center, vScale(ax, halfL)), col.radius, col.radiusEnd, col.limitOuter);
            } else if (col.type == ColliderType::Box) {
                projectBoxLimit(wb.tip, cfg.radius, center, col.extent);
            } else if (col.type == ColliderType::Planar) {
                if (projectPlanarLimit(wb.tip, cfg.radius, center, col.axis)) {
                    const Vec3 n = vNorm(col.axis, {0.0f, 1.0f, 0.0f});
                    const float rootAbove = vDot(vSub(wb.root, center), n) - cfg.radius;
                    if (rootAbove > 0.0f && rootAbove < wb.len) {
                        const Vec3 rel = vSub(wb.tip, wb.root);
                        Vec3 tang = vSub(rel, vScale(n, vDot(rel, n)));
                        if (vLenSq(tang) < 1e-8f) {
                            tang = vSub(wb.basisPitch, vScale(n, vDot(wb.basisPitch, n)));
                        }
                        const float reqTang = std::sqrt(std::max(0.0f, wb.len * wb.len - rootAbove * rootAbove));
                        wb.tip = vAdd(vSub(wb.root, vScale(n, rootAbove)), vScale(vNorm(tang, wb.basisPitch), reqTang));
                    }
                }
            }
        }
    };

    for (size_t i = 0; i < nBones; ++i) {
        WorkBone& wb = work[i];
        const BoneConfig& cfg = prof.bones[i];
        if (!wb.active && prof.boneConstraints.empty()) continue;
        applyBodyCols(i, !fullColliders);
        const Vec3 dir = vNorm(vSub(wb.tip, wb.root), wb.restDir);
        const Vec3 limited = applyJointAngleLimit(dir, wb.restDir, wb.basisPitch, wb.basisYaw, cfg);
        wb.tip = vAdd(wb.root, vScale(limited, wb.len));
    }

    // 3. XPBD Bone-to-Bone Constraints (2 iterations, resetting lambda per substep per Macklin XPBD).
    if (fullColliders && !prof.boneConstraints.empty()) {
        std::vector<float> lambdas(prof.boneConstraints.size(), 0.0f);
        for (int iter = 0; iter < 2; ++iter) {
            for (size_t k = 0; k < prof.boneConstraints.size(); ++k) {
                const BoneConstraintConfig& bc = prof.boneConstraints[k];
                if (bc.boneIdxA < 0 || bc.boneIdxB < 0) continue;
                const size_t ia = static_cast<size_t>(bc.boneIdxA);
                const size_t ib = static_cast<size_t>(bc.boneIdxB);
                if (ia >= nBones || ib >= nBones || ia == ib) continue;
                const float comp = kXpbdCompliance[std::min<size_t>(6u, static_cast<size_t>(bc.compliance))];
                solveXpbdBoneConstraint(work[ia].tip, work[ib].tip, bc.restLength, comp, clampedDt, lambdas[k]);
            }
        }
        for (size_t i = 0; i < nBones; ++i) {
            WorkBone& wb = work[i];
            const BoneConfig& cfg = prof.bones[i];
            applyBodyCols(i, false);
            enforceBoneLength(wb.tip, wb.root, wb.len);
            const Vec3 dir = vNorm(vSub(wb.tip, wb.root), wb.restDir);
            const Vec3 limited = applyJointAngleLimit(dir, wb.restDir, wb.basisPitch, wb.basisYaw, cfg);
            wb.tip = vAdd(wb.root, vScale(limited, wb.len));
        }
    }

    // 4. Write constrained 3D tip directions back into (rx, ry, rz) & tipPos cache.
    for (size_t i = 0; i < nBones; ++i) {
        WorkBone& wb = work[i];
        SpringState& st = states[i];
        const BoneConfig& cfg = prof.bones[i];
        st.tipPos = wb.tip;
        st.hasTipPos = true;
        if (!wb.active && prof.boneConstraints.empty()) continue;

        const Vec3 finalDir = vNorm(vSub(wb.tip, wb.root), wb.restDir);
        const float cRest = clampf(vDot(finalDir, wb.restDir), -1.0f, 1.0f);
        const float cPitch = vDot(finalDir, wb.basisPitch);
        const float cYaw = vDot(finalDir, wb.basisYaw);
        const float totalDeg = std::acos(cRest) * kRad2Deg;
        const float pLen = std::hypot(cPitch, cYaw);
        if (pLen > 1e-5f && totalDeg > 1e-4f) {
            st.rx = totalDeg * (cPitch / pLen);
            st.ry = totalDeg * (cYaw / pLen);
        } else {
            st.rx = 0.0f;
            st.ry = 0.0f;
        }
        if (cfg.jointType == JointType::Hinge) {
            st.ry = 0.0f;
            st.rz = 0.0f;
        } else if (cfg.jointType == JointType::PlanarX || cfg.freezeAxis == FreezeAxis::X) {
            st.rx = 0.0f;
        } else if (cfg.jointType == JointType::PlanarY || cfg.freezeAxis == FreezeAxis::Y) {
            st.ry = 0.0f;
        } else if (cfg.jointType == JointType::PlanarZ || cfg.freezeAxis == FreezeAxis::Z) {
            st.rz = 0.0f;
        }
    }
}

void MeshClothRuntime::reset(const ClothComponentConfig& comp) {
    const size_t n = comp.proxyNodes.size();
    positions.resize(n);
    prevPositions.resize(n);
    offsets.assign(n, Vec3{0.0f, 0.0f, 0.0f});
    rotDeg.assign(n, Vec3{0.0f, 0.0f, 0.0f});
    for (size_t i = 0; i < n; ++i) {
        positions[i] = comp.proxyNodes[i].restPos;
        prevPositions[i] = comp.proxyNodes[i].restPos;
    }
    prevVx = prevVy = prevVz = 0.0f;
    initialized = false;
}

void stepMeshClothComponent(const ClothComponentConfig& comp, MeshClothRuntime& rt,
                            const std::vector<ColliderConfig>& colliders,
                            float px, float py, float pz, float headingDeg, float dt, float intensity,
                            float timeSec, const Tuning& tuning,
                            const std::vector<Vec3>* liveColliderOrigins) {
    const size_t n = comp.proxyNodes.size();
    if (n == 0 || !(dt > 0.0f) || !(intensity > 0.0f)) return;
    if (rt.positions.size() != n) rt.reset(comp);

    const float clampedDt = clampf(dt, 1e-4f, 0.05f);
    if (!rt.initialized) {
        rt.prevX = px;
        rt.prevY = py;
        rt.prevZ = pz;
        rt.prevHeading = headingDeg;
        rt.initialized = true;
        return;
    }

    const float dx = px - rt.prevX, dy = py - rt.prevY, dz = pz - rt.prevZ;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    float curVx = 0.0f, curVy = 0.0f, curVz = 0.0f;
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
    float yawRateRad = 0.0f;
    if (dist > std::max(0.25f, comp.teleportDistance)) {
        for (size_t i = 0; i < n; ++i) {
            rt.positions[i] = comp.proxyNodes[i].restPos;
            rt.prevPositions[i] = comp.proxyNodes[i].restPos;
            rt.offsets[i] = {0.0f, 0.0f, 0.0f};
            rt.rotDeg[i] = {0.0f, 0.0f, 0.0f};
        }
        rt.prevVx = rt.prevVy = rt.prevVz = 0.0f;
    } else {
        curVx = dx / clampedDt;
        curVy = dy / clampedDt;
        curVz = dz / clampedDt;
        ax = clampf((curVx - rt.prevVx) / clampedDt, -30.0f, 30.0f);
        ay = clampf((curVy - rt.prevVy) / clampedDt, -30.0f, 30.0f);
        az = clampf((curVz - rt.prevVz) / clampedDt, -30.0f, 30.0f);
        yawRateRad = (wrapDeg(headingDeg - rt.prevHeading) / clampedDt) * kDeg2Rad;
    }
    rt.prevX = px;
    rt.prevY = py;
    rt.prevZ = pz;
    rt.prevVx = curVx;
    rt.prevVy = curVy;
    rt.prevVz = curVz;
    rt.prevHeading = headingDeg;

    // Convert GTA VI world Z-up acceleration to ped-local Y-up frame.
    const float rad = headingDeg * kDeg2Rad;
    const float ch = std::cos(rad), sh = std::sin(rad);
    const float aRight = ax * ch + ay * sh;
    const float aFwd = -ax * sh + ay * ch;
    const float vFwd = -curVx * sh + curVy * ch;
    const Vec3 localAccel{-aRight, az, aFwd};

    const Vec3 gravDir = vNorm(comp.gravityDir, {0.0f, -1.0f, 0.0f});
    const float gravMag = comp.gravity * (1.0f - comp.gravityFalloff * 0.5f) * intensity;
    const float windAmp = comp.windInfluence * tuning.windScale * intensity;
    const float dampMul = clampf(tuning.dampingScale, 0.35f, 2.5f);
    const float stiffMul = clampf(tuning.stiffnessScale, 0.35f, 2.5f);

    std::vector<float> invMasses(n, 0.0f);
    std::vector<float> colRadii(n, 0.02f);
    std::vector<float> selfRadii(n, 0.012f);
    for (size_t i = 0; i < n; ++i) {
        invMasses[i] = comp.proxyNodes[i].isFixed ? 0.0f : 1.0f;
        colRadii[i] = clampf(evalDepthCurve(comp.colliderRadius, comp.proxyNodes[i].depth), 0.004f, 0.25f);
        selfRadii[i] = clampf(evalDepthCurve(comp.selfThickness, comp.proxyNodes[i].depth), 0.002f, 0.15f);
    }

    const int substeps = std::max(1, std::min(3, static_cast<int>(std::ceil(clampedDt / kMaxStepDt))));
    const float h = clampedDt / static_cast<float>(substeps);

    for (int step = 0; step < substeps; ++step) {
        const float tNow = timeSec + h * static_cast<float>(step);

        // 1. Verlet integration + gravity + wind + inertia + centrifugal + soft rest pull
        for (size_t i = 0; i < n; ++i) {
            const ProxyNodeConfig& node = comp.proxyNodes[i];
            if (node.isFixed) {
                rt.positions[i] = node.restPos;
                rt.prevPositions[i] = node.restPos;
                continue;
            }
            const float damp = clampf(evalDepthCurve(comp.damping, node.depth) * dampMul, 0.005f, 0.95f);
            Vec3 vel = vScale(vSub(rt.positions[i], rt.prevPositions[i]), (1.0f - damp) / h);
            applyInertiaAndCentrifugal(
                vel, localAccel, yawRateRad, rt.positions[i],
                comp.movementInertia * intensity, comp.rotationInertia * intensity,
                comp.centrifugalAccel * intensity, comp.particleSpeedLimit, h);

            Vec3 force = vScale(gravDir, gravMag);
            if (windAmp > 0.01f) {
                const float phase = static_cast<float>(i) * 0.41f + node.depth * 2.4f;
                const float gust = (std::sin(tNow * (2.4f * comp.windFrequency) + phase) * 0.55f + 0.45f) *
                                   (1.0f + comp.windTurbulence * std::cos(tNow * 3.9f + phase * 1.3f) * 0.35f);
                const float airFlow = -clampf(vFwd, -12.0f, 12.0f) * comp.windMoving * 0.35f;
                force.z += (-gust * 3.8f + airFlow) * windAmp * (0.25f + 0.75f * node.depth);
                force.x += std::cos(tNow * 1.9f + phase) * 1.6f * windAmp * node.depth;
            }

            vel = vAdd(vel, vScale(force, h));
            const float spd = vLen(vel);
            if (spd > comp.particleSpeedLimit) {
                vel = vScale(vel, comp.particleSpeedLimit / spd);
            }

            rt.prevPositions[i] = rt.positions[i];
            rt.positions[i] = vAdd(rt.positions[i], vScale(vel, h));

            // Gentle angle/pose restoration toward restPos scaled by DepthCurve
            if (comp.angleRestoreEnabled) {
                const float pull = clampf(evalDepthCurve(comp.angleRestoreStiffness, node.depth) * stiffMul * 0.14f, 0.0f, 0.65f);
                rt.positions[i] = vAdd(rt.positions[i], vScale(vSub(node.restPos, rt.positions[i]), pull));
            }
        }

        // 2. Constraint projection (2 iterations for crisp inextensible cloth)
        const bool fullCols = tuning.jointsMode >= 2 && comp.colliderMode != ColliderMode::None;
        for (int iter = 0; iter < 2; ++iter) {
            // Distance edges
            for (const auto& edge : comp.distanceEdges) {
                if (edge.a < 0 || edge.b < 0 || static_cast<size_t>(edge.a) >= n || static_cast<size_t>(edge.b) >= n) continue;
                const float dAvg = 0.5f * (comp.proxyNodes[static_cast<size_t>(edge.a)].depth +
                                           comp.proxyNodes[static_cast<size_t>(edge.b)].depth);
                const float kDist = clampf(evalDepthCurve(comp.distanceStiffness, dAvg) * stiffMul, 0.05f, 1.0f);
                solveDistanceConstraint(rt.positions[static_cast<size_t>(edge.a)],
                                        rt.positions[static_cast<size_t>(edge.b)],
                                        invMasses[static_cast<size_t>(edge.a)],
                                        invMasses[static_cast<size_t>(edge.b)],
                                        edge.restLen, kDist);
            }

            // Directional dihedral triangle bending
            if (comp.triangleBendingStiffness > 0.01f) {
                const float kBend = clampf(comp.triangleBendingStiffness * stiffMul, 0.0f, 1.0f);
                for (const auto& bt : comp.bendingTriangles) {
                    if (bt.p0 < 0 || bt.p1 < 0 || bt.p2 < 0 || bt.p3 < 0) continue;
                    const size_t i0 = static_cast<size_t>(bt.p0), i1 = static_cast<size_t>(bt.p1);
                    const size_t i2 = static_cast<size_t>(bt.p2), i3 = static_cast<size_t>(bt.p3);
                    if (i0 >= n || i1 >= n || i2 >= n || i3 >= n) continue;
                    solveTriangleBendingConstraint(rt.positions[i0], rt.positions[i1], rt.positions[i2], rt.positions[i3],
                                                   bt.restAngle, bt.restSign, kBend,
                                                   invMasses[i0], invMasses[i1], invMasses[i2], invMasses[i3]);
                }
            }

            // Tether root limits
            for (const auto& t : comp.tetherRoots) {
                if (t.node < 0 || t.root < 0 || static_cast<size_t>(t.node) >= n || static_cast<size_t>(t.root) >= n) continue;
                if (comp.proxyNodes[static_cast<size_t>(t.node)].isFixed) continue;
                solveTetherConstraint(rt.positions[static_cast<size_t>(t.node)],
                                      rt.positions[static_cast<size_t>(t.root)],
                                      t.restLen, comp.tetherCompression, 1.02f);
            }

            // Motion Bounds (Max Distance + Body Backstop)
            if (comp.useMaxDistance || comp.useBackstop) {
                for (size_t i = 0; i < n; ++i) {
                    const ProxyNodeConfig& node = comp.proxyNodes[i];
                    if (node.isFixed) continue;
                    solveMotionBoundsConstraint(
                        rt.positions[i], node.restPos, node.restNormal,
                        comp.useMaxDistance, evalDepthCurve(comp.maxDistance, node.depth),
                        comp.useBackstop, comp.backstopRadius, evalDepthCurve(comp.backstopOffset, node.depth),
                        comp.motionBoundsStiffness);
                }
            }

            // Body Colliders (Point or Edge mode)
            if (fullCols && !colliders.empty()) {
                for (size_t c = 0; c < colliders.size(); ++c) {
                    const ColliderConfig& col = colliders[c];
                    const Vec3 colOrigin = (liveColliderOrigins && c < liveColliderOrigins->size())
                        ? (*liveColliderOrigins)[c]
                        : Vec3{0.0f, 0.0f, 0.0f};
                    if (comp.colliderMode == ColliderMode::Edge && !comp.distanceEdges.empty()) {
                        for (const auto& edge : comp.distanceEdges) {
                            if (edge.a < 0 || edge.b < 0 || static_cast<size_t>(edge.a) >= n || static_cast<size_t>(edge.b) >= n) continue;
                            const float rAvg = 0.5f * (colRadii[static_cast<size_t>(edge.a)] + colRadii[static_cast<size_t>(edge.b)]);
                            projectEdgeColliderLimit(rt.positions[static_cast<size_t>(edge.a)],
                                                     rt.positions[static_cast<size_t>(edge.b)],
                                                     invMasses[static_cast<size_t>(edge.a)],
                                                     invMasses[static_cast<size_t>(edge.b)],
                                                     rAvg, col, colOrigin);
                        }
                    }
                    for (size_t i = 0; i < n; ++i) {
                        if (comp.proxyNodes[i].isFixed) continue;
                        projectColliderSingle(rt.positions[i], colRadii[i], col, colOrigin);
                    }
                }
            } else if (tuning.jointsMode >= 1 && !colliders.empty()) {
                for (size_t c = 0; c < colliders.size(); ++c) {
                    if (colliders[c].type != ColliderType::Planar) continue;
                    const Vec3 colOrigin = (liveColliderOrigins && c < liveColliderOrigins->size())
                        ? (*liveColliderOrigins)[c]
                        : Vec3{0.0f, 0.0f, 0.0f};
                    for (size_t i = 0; i < n; ++i) {
                        if (comp.proxyNodes[i].isFixed) continue;
                        projectColliderSingle(rt.positions[i], colRadii[i], colliders[c], colOrigin);
                    }
                }
            }

            // Self-collision pass
            if (comp.selfCollisionMode == SelfCollisionMode::FullMesh) {
                solveSelfCollisionPass(rt.positions, invMasses, selfRadii, 0.55f);
            }
        }
    }

    // 3. Emit final bounded offsets (m) and subtle angular tilt (deg) scaled by blendWeight.
    const float wBlend = clampf(comp.blendWeight, 0.0f, 1.0f);
    for (size_t i = 0; i < n; ++i) {
        const ProxyNodeConfig& node = comp.proxyNodes[i];
        if (node.isFixed) {
            rt.offsets[i] = {0.0f, 0.0f, 0.0f};
            rt.rotDeg[i] = {0.0f, 0.0f, 0.0f};
            continue;
        }
        Vec3 off = vScale(vSub(rt.positions[i], node.restPos), wBlend);
        const float offLen = vLen(off);
        if (offLen > 0.45f) off = vScale(off, 0.45f / offLen);
        rt.offsets[i] = off;
        rt.rotDeg[i] = {
            clampf(off.z * 95.0f, -35.0f, 35.0f),
            0.0f,
            clampf(-off.x * 95.0f, -35.0f, 35.0f),
        };
    }
}

void SpringState::reset() {
    rx = ry = rz = 0;
    wx = wy = wz = 0;
    tx = ty = tz = 0;
    vx = vy = vz = 0;
    tipPos = {0.0f, 0.0f, 0.0f};
    hasTipPos = false;
    prevVx = prevVy = prevVz = 0;
    emaAx = emaAy = emaAz = 0;
    sleepTimer = 0.0f;
    sleeping = false;
    initialized = false;
}

float SpringState::activityScore() const {
    if (sleeping) return 0.0f;
    return (std::fabs(rx) + std::fabs(ry) + std::fabs(rz)) * 1.5f +
           (std::fabs(wx) + std::fabs(wy) + std::fabs(wz)) * 0.08f +
           (std::fabs(tx) + std::fabs(ty) + std::fabs(tz)) * 150.0f;
}

void SpringState::step(const BoneConfig& cfg, float px, float py, float pz, float headingDeg, float dt, float intensity,
                       float timeSec, const Tuning& tuning, float parentWx, float parentWz) {
    if (!(dt > 0.0f) || !(intensity > 0.0f)) return;
    const float clampedDt = clampf(dt, 1e-4f, 0.05f);

    if (!initialized) {
        prevX = px, prevY = py, prevZ = pz;
        prevVx = prevVy = prevVz = 0;
        emaAx = emaAy = emaAz = 0;
        prevHeading = headingDeg;
        sleepTimer = 0.0f;
        sleeping = false;
        initialized = true;
        return;
    }

    const float dx = px - prevX, dy = py - prevY, dz = pz - prevZ;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    float curVx = 0, curVy = 0, curVz = 0;
    float rawAx = 0, rawAy = 0, rawAz = 0;
    float yawRate = 0;
    if (dist > kTeleportThreshold) {
        wx = wy = wz = 0;
        vx = vy = vz = 0;
        prevVx = prevVy = prevVz = 0;
        emaAx = emaAy = emaAz = 0;
    } else {
        curVx = dx / clampedDt;
        curVy = dy / clampedDt;
        curVz = dz / clampedDt;
        rawAx = (curVx - prevVx) / clampedDt;
        rawAy = (curVy - prevVy) / clampedDt;
        rawAz = (curVz - prevVz) / clampedDt;
        yawRate = wrapDeg(headingDeg - prevHeading) / clampedDt;
    }
    prevX = px, prevY = py, prevZ = pz;
    prevVx = curVx, prevVy = curVy, prevVz = curVz;
    prevHeading = headingDeg;

    const float emaAlpha = 1.0f - std::exp(-clampedDt * 24.0f);
    emaAx += (rawAx - emaAx) * emaAlpha;
    emaAy += (rawAy - emaAy) * emaAlpha;
    emaAz += (rawAz - emaAz) * emaAlpha;

    const float speedSq = curVx * curVx + curVy * curVy + curVz * curVz;
    const float accelMag = std::fabs(emaAx) + std::fabs(emaAy) + std::fabs(emaAz);
    const float windAmp = cfg.wind * tuning.windScale;
    const float parentMotion = std::fabs(parentWx) + std::fabs(parentWz);

    const bool hasExcitation = accelMag > 0.35f || std::fabs(yawRate) > 8.0f || speedSq > 0.25f ||
                               parentMotion > 1.5f || windAmp > 0.05f;
    if (sleeping && !hasExcitation) {
        return;
    }
    if (hasExcitation) {
        sleeping = false;
        sleepTimer = 0.0f;
    }

    const float rad = headingDeg * kDeg2Rad;
    const float ch = std::cos(rad), sh = std::sin(rad);
    const float aRight = emaAx * ch + emaAy * sh;
    const float aFwd = -emaAx * sh + emaAy * ch;
    const float aUp = emaAz;
    const float vFwd = -curVx * sh + curVy * ch;

    const float k = std::max(1.0f, cfg.stiffness * clampf(tuning.stiffnessScale, 0.35f, 2.5f));
    const float damp = clampf(cfg.damping * clampf(tuning.dampingScale, 0.35f, 2.5f), 0.05f, 0.98f);
    const float c = 2.0f * damp * std::sqrt(k);
    const float scale = cfg.inertia * intensity;
    const float maxDeg = clampf(cfg.maxAngle * std::min(1.35f, intensity), 1.0f, 85.0f);
    const float pMin = clampf(cfg.pitchMin * std::min(1.0f, intensity), -maxDeg, 0.0f);
    const float pMax = clampf(cfg.pitchMax * std::min(1.0f, intensity), 0.0f, maxDeg);
    const float yMin = clampf(cfg.yawMin * std::min(1.0f, intensity), -maxDeg, 0.0f);
    const float yMax = clampf(cfg.yawMax * std::min(1.0f, intensity), 0.0f, maxDeg);
    const float yawMax = maxDeg * clampf(cfg.yawScale, 0.1f, 1.0f);
    const float rollMax = maxDeg * clampf(cfg.rollScale, 0.1f, 1.0f);
    const float stretch = clampf(cfg.stretch * intensity, 0.0f, 0.15f);

    const float phase = static_cast<float>(cfg.boneTag & 0xFF) * 0.17f + static_cast<float>(cfg.chainDepth) * 0.65f;
    const float windX = windAmp > 0.01f
        ? ((std::sin(timeSec * 2.9f + phase) * 0.55f + 0.45f) * 26.0f + clampf(vFwd, -12.0f, 12.0f) * 3.8f) * windAmp
        : 0.0f;
    const float windZ = windAmp > 0.01f
        ? std::cos(timeSec * 2.1f + phase * 1.3f) * 20.0f * windAmp
        : 0.0f;

    // Centrifugal outward fling on rapid character turns (especially noticeable on hair/skirts/accessories).
    const float yawRad = yawRate * kDeg2Rad;
    const float centFling = std::min(140.0f, yawRad * yawRad * 22.0f * cfg.centrifugal * intensity);

    const float wdScale = 1.0f - clampf(1.0f - cfg.worldDampingLoc, 0.0f, 0.85f) * 0.35f;
    const float driveX = clampf((-aFwd - aUp * 0.55f) * scale * 4.5f * wdScale - cfg.gravity * 5.0f * intensity +
                                windX + centFling - parentWx * 0.28f, -420.0f, 420.0f);
    const float driveY = clampf((aRight * 2.2f - yawRate * 0.18f) * scale * wdScale, -420.0f, 420.0f);
    const float driveZ = clampf((-aRight * 4.2f - yawRate * 0.22f) * scale * wdScale + windZ - parentWz * 0.28f, -420.0f, 420.0f);

    const int substeps = std::max(1, std::min(4, static_cast<int>(std::ceil(clampedDt / kMaxStepDt))));
    const float h = clampedDt / static_cast<float>(substeps);
    const float expDamp = std::exp(-c * h);

    for (int s = 0; s < substeps; ++s) {
        wx = (wx + (driveX - k * rx) * h) * expDamp;
        wy = (wy + (driveY - k * ry) * h) * expDamp;
        wz = (wz + (driveZ - k * rz) * h) * expDamp;
        rx += wx * h;
        ry += wy * h;
        rz += wz * h;

        if (tuning.jointsMode >= 1) {
            if (cfg.jointType == JointType::Hinge) {
                rx = clampf(rx, pMin, pMax);
                ry = 0.0f;
                rz = 0.0f;
                wy = 0.0f;
                wz = 0.0f;
            } else if (cfg.jointType == JointType::Elliptical) {
                clampEllipticalAngle(rx, ry, pMin, pMax, yMin, yMax);
                rz = clampf(rz, -rollMax, rollMax);
            } else {
                if (cfg.jointType == JointType::PlanarX || cfg.freezeAxis == FreezeAxis::X) {
                    rx = 0.0f;
                    wx = 0.0f;
                } else if (cfg.jointType == JointType::PlanarY || cfg.freezeAxis == FreezeAxis::Y) {
                    ry = 0.0f;
                    wy = 0.0f;
                } else if (cfg.jointType == JointType::PlanarZ || cfg.freezeAxis == FreezeAxis::Z) {
                    rz = 0.0f;
                    wz = 0.0f;
                }
                rx = clampf(rx, pMin, pMax);
                ry = clampf(ry, -yawMax, yawMax);
                rz = clampf(rz, -rollMax, rollMax);
                if (cfg.jointType == JointType::Ball) {
                    const float coneMag = std::sqrt(rx * rx + ry * ry + rz * rz);
                    if (coneMag > maxDeg) {
                        const float sc = maxDeg / coneMag;
                        rx *= sc;
                        ry *= sc;
                        rz *= sc;
                    }
                }
            }
        } else {
            rx = clampf(rx, pMin, pMax);
            ry = clampf(ry, -yawMax, yawMax);
            rz = clampf(rz, -rollMax, rollMax);
        }

        if ((rx <= pMin && wx < 0.0f) || (rx >= pMax && wx > 0.0f)) wx *= -0.15f;

        if (stretch > 0.0f) {
            const float lx = clampf(-aRight * 0.002f * scale, -0.5f, 0.5f) - k * tx;
            const float ly = clampf(-aFwd * 0.002f * scale, -0.5f, 0.5f) - k * ty;
            const float lz = clampf(-aUp * 0.003f * scale, -0.5f, 0.5f) - k * tz;
            vx = (vx + lx * h) * expDamp;
            vy = (vy + ly * h) * expDamp;
            vz = (vz + lz * h) * expDamp;
            tx = clampf(tx + vx * h, -stretch, stretch);
            ty = clampf(ty + vy * h, -stretch, stretch);
            tz = clampf(tz + vz * h, -stretch, stretch);
            if (cfg.freezeAxis == FreezeAxis::X) { tx = 0.0f; vx = 0.0f; }
            else if (cfg.freezeAxis == FreezeAxis::Y) { ty = 0.0f; vy = 0.0f; }
            else if (cfg.freezeAxis == FreezeAxis::Z) { tz = 0.0f; vz = 0.0f; }
        }
    }

    const float angMag = std::fabs(rx) + std::fabs(ry) + std::fabs(rz);
    const float velMag = std::fabs(wx) + std::fabs(wy) + std::fabs(wz);
    const float linMag = std::fabs(tx) + std::fabs(ty) + std::fabs(tz);
    if (!hasExcitation && angMag < kSleepAngleDeg && velMag < kSleepVelDeg && linMag < kSleepStretchM) {
        sleepTimer += clampedDt;
        if (sleepTimer >= kSleepDelaySec) {
            sleeping = true;
            rx = ry = rz = 0.0f;
            wx = wy = wz = 0.0f;
            tx = ty = tz = 0.0f;
            vx = vy = vz = 0.0f;
        }
    } else {
        sleepTimer = 0.0f;
    }
}

std::vector<Profile> parseProfilesJson(const std::string& s) {
    std::vector<Profile> out;
    size_t i = 0;
    skipWs(s, i);
    if (i >= s.size() || s[i] != '{') return out;
    ++i;
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == '}') break;
        std::string key;
        if (!readString(s, i, key)) break;
        skipWs(s, i);
        if (i >= s.size() || s[i] != ':') break;
        ++i;
        skipWs(s, i);

        Profile prof;
        prof.key = key;
        parseHexKey(key, prof.modelKey);
        std::vector<BoneConstraintConfig> compLateralLinks;

        if (i < s.size() && s[i] == '[') {
            // Legacy v1 flat bone array.
            prof.schemaVersion = 1;
            parseBonesArray(s, i, prof.bones);
        } else if (i < s.size() && s[i] == '{') {
            // v2 or v3 ViceCloth profile object.
            prof.schemaVersion = 2;
            ++i;
            while (i < s.size()) {
                skipWs(s, i);
                if (i < s.size() && s[i] == '}') {
                    ++i;
                    break;
                }
                std::string field;
                if (!readString(s, i, field)) break;
                skipWs(s, i);
                if (i >= s.size() || s[i] != ':') break;
                ++i;
                float num = 0.0f;
                if (field == "version" && readNumber(s, i, num)) {
                    prof.schemaVersion = std::max(1, static_cast<int>(num));
                } else if (field == "mode") {
                    readString(s, i, prof.configMode);
                } else if (field == "bones") {
                    parseBonesArray(s, i, prof.bones);
                } else if (field == "colliders") {
                    parseCollidersArray(s, i, prof.colliders);
                } else if (field == "boneConstraints") {
                    parseBoneConstraintsArray(s, i, prof.boneConstraints);
                } else if (field == "components") {
                    parseComponentsArray(s, i, prof.components, compLateralLinks);
                    if (prof.schemaVersion < 3) prof.schemaVersion = 3;
                } else {
                    skipValue(s, i);
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
        } else {
            skipValue(s, i);
        }

        // Remove any flattened Mesh Cloth proxy bones from prof.bones so they are driven solely by MeshClothRuntime.
        std::set<std::string> meshProxyBones;
        for (const auto& comp : prof.components) {
            if (comp.simType == SimType::MeshCloth) {
                for (const auto& pn : comp.proxyNodes) {
                    if (!pn.boneName.empty()) meshProxyBones.insert(pn.boneName);
                }
            }
        }
        if (!meshProxyBones.empty()) {
            prof.bones.erase(
                std::remove_if(prof.bones.begin(), prof.bones.end(),
                               [&](const BoneConfig& b) { return meshProxyBones.count(b.boneName) > 0; }),
                prof.bones.end());
        }

        // Merge component lateral edges into prof.boneConstraints (deduped).
        for (auto& link : compLateralLinks) {
            bool dup = false;
            for (const auto& existing : prof.boneConstraints) {
                if ((existing.boneNameA == link.boneNameA && existing.boneNameB == link.boneNameB) ||
                    (existing.boneNameA == link.boneNameB && existing.boneNameB == link.boneNameA)) {
                    dup = true;
                    break;
                }
            }
            if (!dup) prof.boneConstraints.push_back(std::move(link));
        }

        // Synthesize BoneConfig entries if a v3 BoneCloth/SpringBone component listed bones not present in top-level bones[].
        for (size_t ci = 0; ci < prof.components.size(); ++ci) {
            ClothComponentConfig& comp = prof.components[ci];
            if (comp.simType == SimType::MeshCloth) continue;
            for (const std::string& bn : comp.boneNames) {
                bool found = false;
                for (const auto& b : prof.bones) {
                    if (b.boneName == bn) {
                        found = true;
                        break;
                    }
                }
                if (!found && !bn.empty()) {
                    BoneConfig cfg;
                    cfg.boneName = bn;
                    cfg.boneTag = vh_ext::boneTagOf(bn);
                    cfg.region = comp.region;
                    cfg.regionMask = regionMaskFromName(cfg.region);
                    cfg.simType = comp.simType;
                    cfg.componentIdx = static_cast<int>(ci);
                    cfg.freezeAxis = comp.freezeAxis;
                    cfg.centrifugal = comp.centrifugalAccel;
                    cfg.springElasticity = comp.springElasticity;
                    cfg.springLimitDist = comp.springLimitDist;
                    cfg.restPos = defaultRestPosForRegion(cfg.region);
                    cfg.restDir = defaultRestDirForRegion(cfg.region);
                    prof.bones.push_back(std::move(cfg));
                }
            }
        }

        bool hasAnyMeshNodes = false;
        for (const auto& comp : prof.components) {
            if (comp.simType == SimType::MeshCloth && !comp.proxyNodes.empty()) {
                hasAnyMeshNodes = true;
                break;
            }
        }

        if (!prof.bones.empty() || hasAnyMeshNodes) {
            std::stable_sort(prof.bones.begin(), prof.bones.end(),
                             [](const BoneConfig& a, const BoneConfig& b) { return a.chainDepth < b.chainDepth; });
            for (size_t idx = 0; idx < prof.bones.size(); ++idx) {
                if (prof.bones[idx].chainParentName.empty()) continue;
                for (size_t p = 0; p < idx; ++p) {
                    if (prof.bones[p].boneName == prof.bones[idx].chainParentName) {
                        prof.bones[idx].chainParentIdx = static_cast<int>(p);
                        break;
                    }
                }
            }
            // Bind component boneIndices and enrich BoneConfig from owning v3 component parameters.
            for (size_t ci = 0; ci < prof.components.size(); ++ci) {
                ClothComponentConfig& comp = prof.components[ci];
                if (comp.simType == SimType::MeshCloth) continue;
                comp.boneIndices.clear();
                for (const std::string& bn : comp.boneNames) {
                    for (size_t idx = 0; idx < prof.bones.size(); ++idx) {
                        if (prof.bones[idx].boneName == bn) {
                            comp.boneIndices.push_back(static_cast<int>(idx));
                            prof.bones[idx].componentIdx = static_cast<int>(ci);
                            prof.bones[idx].simType = comp.simType;
                            prof.bones[idx].centrifugal = comp.centrifugalAccel;
                            if (comp.simType == SimType::SpringBone) {
                                prof.bones[idx].freezeAxis = comp.freezeAxis;
                                prof.bones[idx].springElasticity = comp.springElasticity;
                                prof.bones[idx].springLimitDist = comp.springLimitDist;
                            }
                            break;
                        }
                    }
                }
            }
            for (auto& bc : prof.boneConstraints) {
                bc.boneIdxA = -1;
                bc.boneIdxB = -1;
                for (size_t idx = 0; idx < prof.bones.size(); ++idx) {
                    if (prof.bones[idx].boneName == bc.boneNameA) bc.boneIdxA = static_cast<int>(idx);
                    if (prof.bones[idx].boneName == bc.boneNameB) bc.boneIdxB = static_cast<int>(idx);
                }
            }
            prof.boneConstraints.erase(
                std::remove_if(prof.boneConstraints.begin(), prof.boneConstraints.end(),
                               [](const BoneConstraintConfig& bc) {
                                   return bc.boneIdxA < 0 || bc.boneIdxB < 0 || bc.boneIdxA == bc.boneIdxB;
                               }),
                prof.boneConstraints.end());
            out.push_back(std::move(prof));
        }

        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
    }
    return out;
}

#ifndef VP_UNIT_TEST
namespace {
constexpr uint64_t kJasonKey = 0xFBF1DAE41545B75Dull;
constexpr uint64_t kLuciaKey = 0x6B13B6B43F959856ull;
constexpr float kModeScale[4] = {0.0f, 0.55f, 1.0f, 1.6f};
constexpr float kStiffScale[4] = {0.70f, 1.00f, 1.35f, 1.70f};
constexpr float kDampScale[4] = {0.65f, 1.00f, 1.35f, 1.75f};
constexpr float kWindScale[4] = {0.0f, 0.55f, 1.00f, 1.65f};

std::wstring g_modsDir;
int g_mode = 2;
int g_stiffLvl = 1;
int g_dampLvl = 1;
int g_windLvl = 1;
int g_jointsMode = 2;
Tuning g_tuning{};
Stats g_stats{};
float g_simTime = 0.0f;
std::vector<Profile> g_profiles;

struct PedRuntime {
    uint64_t modelKey = 0;
    std::vector<SpringState> states;
    std::vector<MeshClothRuntime> meshCloths;
    uint32_t lastFrame = 0;
};
std::map<uint64_t, PedRuntime> g_peds;
uint32_t g_frameTick = 0;

std::string readWholeFile(const std::wstring& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

const Profile* findProfile(uint64_t modelKey) {
    for (const Profile& p : g_profiles) {
        if (p.modelKey && p.modelKey == modelKey) return &p;
    }
    if (modelKey == kJasonKey) {
        for (const Profile& p : g_profiles) if (p.key == "jason") return &p;
    }
    if (modelKey == kLuciaKey) {
        for (const Profile& p : g_profiles) if (p.key == "lucia") return &p;
    }
    return nullptr;
}

Vec3 worldToPedLocalYup(const Vector3& worldPt, const Vector3& pedOrigin, float ch, float sh) {
    const float dx = worldPt.x - pedOrigin.x;
    const float dy = worldPt.y - pedOrigin.y;
    const float dz = worldPt.z - pedOrigin.z;
    const float right = dx * ch + dy * sh;
    const float fwd = -dx * sh + dy * ch;
    return {-right, dz, fwd};
}
}  // namespace

void init(const std::wstring& modsDir) {
    g_modsDir = modsDir;
    vh_ext::init();
    reload();
}

void reload() {
    g_profiles.clear();
    g_peds.clear();
    auto upsert = [](std::vector<Profile>&& incoming) {
        for (auto& prof : incoming) {
            bool replaced = false;
            for (auto& existing : g_profiles) {
                const bool same = (prof.modelKey != 0 && existing.modelKey == prof.modelKey) ||
                                  (!prof.key.empty() && existing.key == prof.key);
                if (same) {
                    existing = std::move(prof);
                    replaced = true;
                    break;
                }
            }
            if (!replaced) g_profiles.push_back(std::move(prof));
        }
    };
    if (!g_modsDir.empty()) {
        const std::string loaderText = readWholeFile(g_modsDir + L"\\Custom Characters\\loader\\physics.json");
        if (!loaderText.empty()) upsert(parseProfilesJson(loaderText));
    }
    const std::string directText = char_config::mergedSectionJson(VICE_CONFIG_PHYSICS);
    if (!directText.empty()) upsert(parseProfilesJson(directText));
    if (!g_modsDir.empty()) {
        const std::string storyText = readWholeFile(g_modsDir + L"\\VicePeds.physics.json");
        if (!storyText.empty()) upsert(parseProfilesJson(storyText));
    }
    if (!g_profiles.empty()) {
        size_t totalBones = 0, totalCols = 0, totalLinks = 0, totalComps = 0, totalMeshNodes = 0;
        for (const auto& p : g_profiles) {
            totalBones += p.bones.size();
            totalCols += p.colliders.size();
            totalLinks += p.boneConstraints.size();
            totalComps += p.components.size();
            for (const auto& c : p.components) {
                if (c.simType == SimType::MeshCloth) totalMeshNodes += c.proxyNodes.size();
            }
        }
        char buf[256];
        snprintf(buf, sizeof(buf),
                 "VicePeds: VicePhysics loaded %zu profile(s) (%zu bones, %zu cloth groups, %zu mesh nodes, %zu colliders, %zu links, slot cap %d, pose=%s)",
                 g_profiles.size(), totalBones, totalComps, totalMeshNodes, totalCols, totalLinks, g_tuning.boneSlotCap,
                 vh_ext::hasBoneRotation() ? "ready" : "unavailable");
        logLine(buf);
    }
}

void setMode(int m) {
    g_mode = std::clamp(m, 0, 3);
    if (g_mode == 0) clearAll();
}
int mode() { return g_mode; }
bool available() { return vh_ext::hasBoneRotation(); }
const char* modeLabel(int m) {
    static const char* kLabels[4] = {"Off", "Subtle", "Normal", "Strong"};
    return kLabels[std::clamp(m, 0, 3)];
}

Tuning& tuning() { return g_tuning; }

void setStiffnessLevel(int lvl) {
    g_stiffLvl = std::clamp(lvl, 0, 3);
    g_tuning.stiffnessScale = kStiffScale[g_stiffLvl];
}
int stiffnessLevel() { return g_stiffLvl; }
const char* stiffnessLabel(int lvl) {
    static const char* kLabels[4] = {"Soft", "Normal", "Firm", "Tight"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

void setDampingLevel(int lvl) {
    g_dampLvl = std::clamp(lvl, 0, 3);
    g_tuning.dampingScale = kDampScale[g_dampLvl];
}
int dampingLevel() { return g_dampLvl; }
const char* dampingLabel(int lvl) {
    static const char* kLabels[4] = {"Bouncy", "Normal", "Controlled", "Heavy"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

void setWindLevel(int lvl) {
    g_windLvl = std::clamp(lvl, 0, 3);
    g_tuning.windScale = kWindScale[g_windLvl];
}
int windLevel() { return g_windLvl; }
const char* windLabel(int lvl) {
    static const char* kLabels[4] = {"Off", "Breeze", "Windy", "Storm"};
    return kLabels[std::clamp(lvl, 0, 3)];
}

void setJointsMode(int m) {
    g_jointsMode = std::clamp(m, 0, 2);
    g_tuning.jointsMode = g_jointsMode;
}
int jointsMode() { return g_jointsMode; }
const char* jointsModeLabel(int m) {
    static const char* kLabels[3] = {"Off", "Angle + Floor", "Full Colliders + Cloth"};
    return kLabels[std::clamp(m, 0, 2)];
}

void setSlotCap(int cap) { g_tuning.boneSlotCap = std::clamp(cap, 8, bone_budget::kHardCap); }
int slotCap() { return g_tuning.boneSlotCap; }
Stats stats() { return g_stats; }

void clearAll() {
    g_peds.clear();
    g_stats = {};
}

void tick(Ped player, const std::vector<Ped>& extraPeds, float dt) {
    g_stats = {};
    if (g_mode <= 0 || g_profiles.empty() || !vh_ext::hasBoneRotation()) return;
    const float intensity = kModeScale[g_mode];
    g_simTime += clampf(dt, 0.0f, 0.05f);
    ++g_frameTick;

    const Vector3 playerPos = player.valid() && ENTITY::DOES_ENTITY_EXIST(player)
        ? ENTITY::GET_ENTITY_COORDS(player, TRUE)
        : Vector3{};
    const float maxNpcDistSq = g_tuning.npcLodDist * g_tuning.npcLodDist;

    auto processPed = [&](Ped ped, bool isPlayer) {
        if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
        const uint64_t modelKey = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);
        const Profile* prof = findProfile(modelKey);
        if (!prof) return;
        const Vector3 pos = isPlayer ? playerPos : ENTITY::GET_ENTITY_COORDS(ped, TRUE);
        const float dx = pos.x - playerPos.x, dy = pos.y - playerPos.y, dz = pos.z - playerPos.z;
        const float distSq = isPlayer ? 0.0f : (dx * dx + dy * dy + dz * dz);
        if (!isPlayer && distSq > maxNpcDistSq) return;
        const bool rootOnlyLod = !isPlayer && distSq > 14.0f * 14.0f;
        const float headingDeg = ENTITY::GET_ENTITY_HEADING(ped) * kRad2Deg;

        PedRuntime& rt = g_peds[ped.a];
        if (rt.modelKey != modelKey || rt.states.size() != prof->bones.size() ||
            rt.meshCloths.size() != prof->components.size()) {
            rt.modelKey = modelKey;
            rt.states.assign(prof->bones.size(), SpringState{});
            rt.meshCloths.resize(prof->components.size());
            for (size_t ci = 0; ci < prof->components.size(); ++ci) {
                rt.meshCloths[ci].reset(prof->components[ci]);
            }
        }
        rt.lastFrame = g_frameTick;

        const float rad = headingDeg * kDeg2Rad;
        const float ch = std::cos(rad), sh = std::sin(rad);

        std::vector<Vec3> liveCols;
        if (g_tuning.jointsMode >= 1 && !prof->colliders.empty() && !rootOnlyLod) {
            liveCols.resize(prof->colliders.size());
            for (size_t c = 0; c < prof->colliders.size(); ++c) {
                const ColliderConfig& col = prof->colliders[c];
                const Vector3 cp = PED::GET_PED_BONE_COORDS(ped, col.drivingBoneTag, Vector3{0.0f, 0.0f, 0.0f});
                if (std::fabs(cp.x - pos.x) + std::fabs(cp.y - pos.y) + std::fabs(cp.z - pos.z) > 1e-4f) {
                    liveCols[c] = worldToPedLocalYup(cp, pos, ch, sh);
                } else {
                    liveCols[c] = {0.0f, 0.0f, 0.0f};
                }
            }
        }

        // 1. Bone Cloth & Spring Bone simulation
        const size_t count = prof->bones.size();
        for (size_t i = 0; i < count; ++i) {
            const BoneConfig& cfg = prof->bones[i];
            if (rootOnlyLod && cfg.chainDepth > 0) continue;
            SpringState& st = rt.states[i];
            float pWx = 0.0f, pWz = 0.0f;
            if (cfg.chainParentIdx >= 0 && static_cast<size_t>(cfg.chainParentIdx) < i) {
                const SpringState& pst = rt.states[static_cast<size_t>(cfg.chainParentIdx)];
                pWx = pst.wx;
                pWz = pst.wz;
            }
            st.step(cfg, pos.x, pos.y, pos.z, headingDeg, dt, intensity, g_simTime, g_tuning, pWx, pWz);
        }

        if (g_tuning.jointsMode >= 1 && (!prof->colliders.empty() || !prof->boneConstraints.empty()) && !rootOnlyLod && count > 0) {
            std::vector<Vec3> liveBones(count);
            for (size_t i = 0; i < count; ++i) {
                const BoneConfig& cfg = prof->bones[i];
                const Vector3 bp = PED::GET_PED_BONE_COORDS(ped, cfg.boneTag, Vector3{0.0f, 0.0f, 0.0f});
                if (std::fabs(bp.x - pos.x) + std::fabs(bp.y - pos.y) + std::fabs(bp.z - pos.z) > 1e-4f) {
                    liveBones[i] = worldToPedLocalYup(bp, pos, ch, sh);
                } else {
                    liveBones[i] = cfg.restPos;
                }
            }
            solveProfileConstraints(*prof, rt.states, dt, g_tuning, &liveBones, liveCols.empty() ? nullptr : &liveCols);
            g_stats.collidersActive += static_cast<int>(prof->colliders.size());
            g_stats.xpbdLinksActive += static_cast<int>(prof->boneConstraints.size());
        }

        for (size_t i = 0; i < count; ++i) {
            const BoneConfig& cfg = prof->bones[i];
            if (rootOnlyLod && cfg.chainDepth > 0) continue;
            const SpringState& st = rt.states[i];
            ++g_stats.totalSimulated;
            if (cfg.simType == SimType::SpringBone) ++g_stats.springBonesActive;
            if (st.sleeping) {
                ++g_stats.sleepingCulled;
                continue;
            }

            bone_budget::Request req;
            req.ped = ped;
            req.boneTag = cfg.boneTag;
            req.priority = isPlayer ? bone_budget::Priority::PlayerJiggle : bone_budget::Priority::NpcJiggle;
            req.distanceSq = distSq;
            req.activityScore = st.activityScore();
            req.hasRot = true;
            req.rx = st.rx, req.ry = st.ry, req.rz = st.rz;
            if (cfg.stretch > 0.0f && vh_ext::hasBoneTransform()) {
                req.hasXform = true;
                req.tx = st.tx, req.ty = st.ty, req.tz = st.tz;
                req.sx = req.sy = req.sz = 1.0f;
            }
            bone_budget::shared().submit(req);
            ++g_stats.activeSubmitted;
        }

        // 2. v3 Mesh Cloth proxy-bone Verlet simulation & bone transform submission
        g_stats.clothComponentsActive += static_cast<int>(prof->components.size());
        if (!rootOnlyLod) {
            for (size_t ci = 0; ci < prof->components.size(); ++ci) {
                const ClothComponentConfig& comp = prof->components[ci];
                if (!comp.enabled || comp.simType != SimType::MeshCloth || comp.proxyNodes.empty()) continue;
                MeshClothRuntime& mrt = rt.meshCloths[ci];
                stepMeshClothComponent(comp, mrt, prof->colliders, pos.x, pos.y, pos.z, headingDeg,
                                       dt, intensity, g_simTime, g_tuning, liveCols.empty() ? nullptr : &liveCols);
                for (size_t ni = 0; ni < comp.proxyNodes.size(); ++ni) {
                    const ProxyNodeConfig& pn = comp.proxyNodes[ni];
                    if (pn.isFixed || pn.boneTag == 0) continue;
                    const Vec3& off = mrt.offsets[ni];
                    const Vec3& rot = mrt.rotDeg[ni];
                    const float act = (std::fabs(off.x) + std::fabs(off.y) + std::fabs(off.z)) * 220.0f +
                                      (std::fabs(rot.x) + std::fabs(rot.z)) * 1.2f;
                    ++g_stats.totalSimulated;
                    ++g_stats.meshClothNodesActive;
                    if (act < 0.08f) {
                        ++g_stats.sleepingCulled;
                        continue;
                    }
                    bone_budget::Request req;
                    req.ped = ped;
                    req.boneTag = pn.boneTag;
                    req.priority = isPlayer ? bone_budget::Priority::PlayerJiggle : bone_budget::Priority::NpcJiggle;
                    req.distanceSq = distSq;
                    req.activityScore = act;
                    req.hasRot = true;
                    req.rx = rot.x;
                    req.ry = rot.y;
                    req.rz = rot.z;
                    if (vh_ext::hasBoneTransform()) {
                        req.hasXform = true;
                        // Map ped-local Y-up offset (-right, up, fwd) into GTA VI bone-local Z-up translation.
                        req.tx = -off.x;
                        req.ty = off.z;
                        req.tz = off.y;
                        req.sx = req.sy = req.sz = 1.0f;
                    }
                    bone_budget::shared().submit(req);
                    ++g_stats.activeSubmitted;
                }
            }
        }
    };

    processPed(player, true);
    for (const Ped& npc : extraPeds) {
        if (npc != player) processPed(npc, false);
    }

    if ((g_frameTick & 0x3Fu) == 0u) {
        for (auto it = g_peds.begin(); it != g_peds.end();) {
            if (g_frameTick - it->second.lastFrame > 300u) it = g_peds.erase(it);
            else ++it;
        }
    }
}
#endif

}  // namespace jiggle
