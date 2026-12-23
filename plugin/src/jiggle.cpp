#include "jiggle.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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
constexpr float kTeleportThreshold = 1.5f;  // metres in one frame -> reset impulse
constexpr float kMaxStepDt = 1.0f / 120.0f; // 120 Hz fixed-substep KawaiiPhysics stability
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

// Tiny zero-dependency JSON reader for physics.json profiles (v1 arrays & v2 objects).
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
                } else if (field == "jointType" && readString(s, i, strVal)) {
                    cfg.jointType = jointTypeFromName(strVal);
                } else if (field == "chainDepth" && readNumber(s, i, num)) {
                    cfg.chainDepth = std::max(0, static_cast<int>(num));
                } else if (field == "stiffness") {
                    readNumber(s, i, cfg.stiffness);
                } else if (field == "damping") {
                    readNumber(s, i, cfg.damping);
                } else if (field == "gravity") {
                    readNumber(s, i, cfg.gravity);
                } else if (field == "inertia") {
                    readNumber(s, i, cfg.inertia);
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
                } else if (field == "length" && readNumber(s, i, num)) {
                    col.length = clampf(num, 0.0f, 1.50f);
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

// ---- KawaiiPhysics Geometry, Joint Angle & XPBD Solvers ----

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

bool projectCapsuleLimit(Vec3& pos, float boneRadius, const Vec3& segA, const Vec3& segB, float colRadius) {
    const Vec3 ab = vSub(segB, segA);
    const float abLenSq = vLenSq(ab);
    float t = 0.0f;
    if (abLenSq > 1e-8f) {
        t = clampf(vDot(vSub(pos, segA), ab) / abLenSq, 0.0f, 1.0f);
    }
    const Vec3 closest = vAdd(segA, vScale(ab, t));
    const Vec3 diff = vSub(pos, closest);
    const float minDist = colRadius + boneRadius;
    const float distSq = vLenSq(diff);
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
}

bool projectBoxLimit(Vec3& pos, float boneRadius, const Vec3& boxCenter, const Vec3& halfExtents) {
    Vec3 local = vSub(pos, boxCenter);
    const float hx = std::max(0.005f, halfExtents.x);
    const float hy = std::max(0.005f, halfExtents.y);
    const float hz = std::max(0.005f, halfExtents.z);

    const bool inside = std::fabs(local.x) < hx && std::fabs(local.y) < hy && std::fabs(local.z) < hz;
    if (inside) {
        // KawaiiPhysics BoxLimit minimum-penetration-axis interior push-out.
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

        // Convert current angular deflection (rx, ry) along (basisPitch, basisYaw) into 3D simulated tip.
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

    // 2. Apply Body Collision Limits (jointsMode==1: planar/floor only; jointsMode>=2: full Sphere/Capsule/Box/Planar).
    const bool fullColliders = tuning.jointsMode >= 2;
    for (size_t i = 0; i < nBones; ++i) {
        const BoneConfig& cfg = prof.bones[i];
        WorkBone& wb = work[i];
        if (!wb.active && prof.boneConstraints.empty()) continue;

        const uint32_t boneMask = cfg.regionMask & cfg.collideMask;
        for (size_t c = 0; c < prof.colliders.size(); ++c) {
            const ColliderConfig& col = prof.colliders[c];
            if (!fullColliders && col.type != ColliderType::Planar) continue;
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
                projectCapsuleLimit(wb.tip, cfg.radius, vSub(center, vScale(ax, halfL)),
                                    vAdd(center, vScale(ax, halfL)), col.radius);
            } else if (col.type == ColliderType::Box) {
                projectBoxLimit(wb.tip, cfg.radius, center, col.extent);
            } else if (col.type == ColliderType::Planar) {
                if (projectPlanarLimit(wb.tip, cfg.radius, center, col.axis)) {
                    // Slide tip tangentially along the plane so exact bone length L is satisfied without re-penetrating.
                    const Vec3 n = vNorm(col.axis, {0.0f, 1.0f, 0.0f});
                    const float rootAbove = vDot(vSub(wb.root, center), n) - cfg.radius;
                    if (rootAbove > 0.0f && rootAbove < wb.len) {
                        const Vec3 rel = vSub(wb.tip, wb.root);
                        const float alongN = vDot(rel, n);
                        Vec3 tang = vSub(rel, vScale(n, alongN));
                        if (vLenSq(tang) < 1e-8f) {
                            tang = vSub(wb.basisPitch, vScale(n, vDot(wb.basisPitch, n)));
                        }
                        const float reqTang = std::sqrt(std::max(0.0f, wb.len * wb.len - rootAbove * rootAbove));
                        wb.tip = vAdd(vSub(wb.root, vScale(n, rootAbove)), vScale(vNorm(tang, wb.basisPitch), reqTang));
                    }
                }
            }
        }

        // Apply Joint Angle Limit & preserve exact bone length.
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
        // Re-enforce body colliders, bone length, and joint angle limits after XPBD projection.
        for (size_t i = 0; i < nBones; ++i) {
            WorkBone& wb = work[i];
            const BoneConfig& cfg = prof.bones[i];
            const uint32_t boneMask = cfg.regionMask & cfg.collideMask;
            for (size_t c = 0; c < prof.colliders.size(); ++c) {
                const ColliderConfig& col = prof.colliders[c];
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
                    projectCapsuleLimit(wb.tip, cfg.radius, vSub(center, vScale(ax, halfL)),
                                        vAdd(center, vScale(ax, halfL)), col.radius);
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
        } else if (cfg.jointType == JointType::PlanarX) {
            st.rx = 0.0f;
        } else if (cfg.jointType == JointType::PlanarY) {
            st.ry = 0.0f;
        } else if (cfg.jointType == JointType::PlanarZ) {
            st.rz = 0.0f;
        }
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
        // Teleport / cut: zero impulses to prevent violent overshoot.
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

    // EMA low-pass filter on acceleration removes frame-time jitter spikes while preserving crisp impacts.
    const float emaAlpha = 1.0f - std::exp(-clampedDt * 24.0f);
    emaAx += (rawAx - emaAx) * emaAlpha;
    emaAy += (rawAy - emaAy) * emaAlpha;
    emaAz += (rawAz - emaAz) * emaAlpha;

    const float speedSq = curVx * curVx + curVy * curVy + curVz * curVz;
    const float accelMag = std::fabs(emaAx) + std::fabs(emaAy) + std::fabs(emaAz);
    const float windAmp = cfg.wind * tuning.windScale;
    const float parentMotion = std::fabs(parentWx) + std::fabs(parentWz);

    // Fast wake/sleep gate: avoid stepping completely settled bones on stationary peds.
    const bool hasExcitation = accelMag > 0.35f || std::fabs(yawRate) > 8.0f || speedSq > 0.25f ||
                               parentMotion > 1.5f || windAmp > 0.05f;
    if (sleeping && !hasExcitation) {
        return;
    }
    if (hasExcitation) {
        sleeping = false;
        sleepTimer = 0.0f;
    }

    // Transform world acceleration + airflow into ped local frame (GTA VI Z-up: +Y forward, +X right).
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

    // Subtle ambient wind oscillation + running airflow drag (pulls hair/capes back while sprinting).
    const float phase = static_cast<float>(cfg.boneTag & 0xFF) * 0.17f + static_cast<float>(cfg.chainDepth) * 0.65f;
    const float windX = windAmp > 0.01f
        ? ((std::sin(timeSec * 2.9f + phase) * 0.55f + 0.45f) * 26.0f + clampf(vFwd, -12.0f, 12.0f) * 3.8f) * windAmp
        : 0.0f;
    const float windZ = windAmp > 0.01f
        ? std::cos(timeSec * 2.1f + phase * 1.3f) * 20.0f * windAmp
        : 0.0f;

    // Inertial angular drive (deg/s^2) + subtle gravity sag + turn lag + parent chain propagation.
    const float wdScale = 1.0f - clampf(1.0f - cfg.worldDampingLoc, 0.0f, 0.85f) * 0.35f;
    const float driveX = clampf((-aFwd - aUp * 0.55f) * scale * 4.5f * wdScale - cfg.gravity * 5.0f * intensity + windX - parentWx * 0.28f, -420.0f, 420.0f);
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
                if (cfg.jointType == JointType::PlanarX) {
                    rx = 0.0f;
                    wx = 0.0f;
                } else if (cfg.jointType == JointType::PlanarY) {
                    ry = 0.0f;
                    wy = 0.0f;
                } else if (cfg.jointType == JointType::PlanarZ) {
                    rz = 0.0f;
                    wz = 0.0f;
                }
                rx = clampf(rx, pMin, pMax);
                ry = clampf(ry, -yawMax, yawMax);
                rz = clampf(rz, -rollMax, rollMax);
                // Cone bound for Ball joint so diagonal deflection never exceeds maxDeg.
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

        // Zero outward velocity if hard-stopped against asymmetric clip wall to avoid wall chatter.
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
        }
    }

    // Check sleep condition when settled (with gravity-free equilibrium or minimal velocity + displacement).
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

        if (i < s.size() && s[i] == '[') {
            // Legacy v1 flat bone array.
            parseBonesArray(s, i, prof.bones);
        } else if (i < s.size() && s[i] == '{') {
            // v2 KawaiiPhysics profile object: { "version": 2, "bones": [...], "colliders": [...], "boneConstraints": [...] }.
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
                if (field == "mode") {
                    readString(s, i, prof.configMode);
                } else if (field == "bones") {
                    parseBonesArray(s, i, prof.bones);
                } else if (field == "colliders") {
                    parseCollidersArray(s, i, prof.colliders);
                } else if (field == "boneConstraints") {
                    parseBoneConstraintsArray(s, i, prof.boneConstraints);
                } else {
                    skipValue(s, i);
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
        } else {
            skipValue(s, i);
        }

        if (!prof.bones.empty()) {
            // Sort parents before children so chain velocity propagates in a single O(N) pass.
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
            // Resolve XPBD bone constraint names into flat bone indices.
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

// Flat contiguous state cache per ped (eliminates per-bone std::map lookups each frame).
struct PedRuntime {
    uint64_t modelKey = 0;
    std::vector<SpringState> states;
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

// Convert a GTA VI world Z-up bone position relative to ped origin & heading into Importer ped-local Y-up space.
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
    // Primary authoritative source: direct .character physics headers (and story-slot merges) via ViceMaterials.dll.
    const std::string directText = char_config::mergedSectionJson(VICE_CONFIG_PHYSICS);
    if (!directText.empty()) upsert(parseProfilesJson(directText));
    if (!g_modsDir.empty()) {
        const std::string storyText = readWholeFile(g_modsDir + L"\\VicePeds.physics.json");
        if (!storyText.empty()) upsert(parseProfilesJson(storyText));
    }
    if (!g_profiles.empty()) {
        size_t totalBones = 0, totalCols = 0, totalLinks = 0;
        for (const auto& p : g_profiles) {
            totalBones += p.bones.size();
            totalCols += p.colliders.size();
            totalLinks += p.boneConstraints.size();
        }
        char buf[224];
        snprintf(buf, sizeof(buf),
                 "VicePeds: jiggle loaded %zu profile(s) from .character/config (%zu bones, %zu colliders, %zu XPBD links, slot cap %d, ViceHook pose=%s)",
                 g_profiles.size(), totalBones, totalCols, totalLinks, g_tuning.boneSlotCap,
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
    static const char* kLabels[3] = {"Off", "Angle + Floor", "Full Colliders + XPBD"};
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
        const uint64_t modelKey = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);  // GET_ENTITY_MODEL (64-bit)
        const Profile* prof = findProfile(modelKey);
        if (!prof) return;
        const Vector3 pos = isPlayer ? playerPos : ENTITY::GET_ENTITY_COORDS(ped, TRUE);
        const float dx = pos.x - playerPos.x, dy = pos.y - playerPos.y, dz = pos.z - playerPos.z;
        const float distSq = isPlayer ? 0.0f : (dx * dx + dy * dy + dz * dz);
        if (!isPlayer && distSq > maxNpcDistSq) return;
        const bool rootOnlyLod = !isPlayer && distSq > 14.0f * 14.0f;
        const float headingDeg = ENTITY::GET_ENTITY_HEADING(ped) * kRad2Deg;

        PedRuntime& rt = g_peds[ped.a];
        if (rt.modelKey != modelKey || rt.states.size() != prof->bones.size()) {
            rt.modelKey = modelKey;
            rt.states.assign(prof->bones.size(), SpringState{});
        }
        rt.lastFrame = g_frameTick;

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

        // Apply KawaiiPhysics Body Colliders & XPBD Bone-to-Bone Constraints using live ped bone anchors.
        if (g_tuning.jointsMode >= 1 && (!prof->colliders.empty() || !prof->boneConstraints.empty()) && !rootOnlyLod) {
            const float rad = headingDeg * kDeg2Rad;
            const float ch = std::cos(rad), sh = std::sin(rad);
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
            std::vector<Vec3> liveCols(prof->colliders.size());
            for (size_t c = 0; c < prof->colliders.size(); ++c) {
                const ColliderConfig& col = prof->colliders[c];
                const Vector3 cp = PED::GET_PED_BONE_COORDS(ped, col.drivingBoneTag, Vector3{0.0f, 0.0f, 0.0f});
                if (std::fabs(cp.x - pos.x) + std::fabs(cp.y - pos.y) + std::fabs(cp.z - pos.z) > 1e-4f) {
                    liveCols[c] = worldToPedLocalYup(cp, pos, ch, sh);
                } else {
                    liveCols[c] = {0.0f, 0.0f, 0.0f};
                }
            }
            solveProfileConstraints(*prof, rt.states, dt, g_tuning, &liveBones, &liveCols);
            g_stats.collidersActive += static_cast<int>(prof->colliders.size());
            g_stats.xpbdLinksActive += static_cast<int>(prof->boneConstraints.size());
        }

        for (size_t i = 0; i < count; ++i) {
            const BoneConfig& cfg = prof->bones[i];
            if (rootOnlyLod && cfg.chainDepth > 0) continue;
            const SpringState& st = rt.states[i];
            ++g_stats.totalSimulated;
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
    };

    processPed(player, true);
    for (const Ped& npc : extraPeds) {
        if (npc != player) processPed(npc, false);
    }

    // Periodically evict stale ped runtimes (> 300 frames unseen).
    if ((g_frameTick & 0x3Fu) == 0u) {
        for (auto it = g_peds.begin(); it != g_peds.end();) {
            if (g_frameTick - it->second.lastFrame > 300u) it = g_peds.erase(it);
            else ++it;
        }
    }
}
#endif

}  // namespace jiggle
