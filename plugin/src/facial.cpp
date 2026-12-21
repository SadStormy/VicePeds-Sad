#include "facial.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

#ifndef VP_UNIT_TEST
#include <windows.h>
#include <fstream>
#include <map>
#include <sstream>
#include "main.h"
#include "natives.h"
#endif

namespace facial {

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kBlinkDuration = 0.14f;
constexpr float kBlinkCloseEnd = 0.05f;
constexpr float kSpeechTailSec = 0.30f;

float clampf(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }

float approach(float cur, float target, float rate, float dt) {
    const float k = 1.0f - std::exp(-rate * dt);
    return cur + (target - cur) * k;
}

float nextRand01(uint32_t& state) {
    // xorshift32 for deterministic, allocation-free blink / micro-saccade timing.
    uint32_t x = state ? state : 0x51A7F3C1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

// Tiny zero-dependency JSON reader for facial.json profiles.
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

int tagIfNamed(const std::string& name) {
    return name.empty() ? 0 : vh_ext::boneTagOf(name);
}
}  // namespace

const char* moodName(Mood m) {
    switch (m) {
        case Mood::Auto: return "Auto";
        case Mood::Neutral: return "Neutral";
        case Mood::Happy: return "Happy";
        case Mood::Angry: return "Angry";
        case Mood::Sad: return "Sad";
        case Mood::Surprised: return "Surprised";
        case Mood::Focused: return "Focused";
        case Mood::Pain: return "Pain";
    }
    return "Auto";
}

void PedFaceState::reset(uint32_t seed) {
    time = 0.0f;
    rng = seed ? seed : 0x51A7F3C1u;
    blinkCountdown = 2.5f + nextRand01(rng) * 3.0f;
    blinkElapsed = -1.0f;
    speechTime = 0.0f;
    speechTail = 0.0f;
    jawEnv = 0.0f;
    curGazeYaw = curGazePitch = 0.0f;
    saccadeTimer = 1.0f + nextRand01(rng) * 1.5f;
    saccadeYaw = saccadePitch = 0.0f;
    wHappy = wAngry = wSad = wSurprised = wPain = wFocused = 0.0f;
}

PedFaceOutput PedFaceState::step(const FaceProfile& prof, const PedFaceInput& in, float dt) {
    PedFaceOutput out{};
    if (!(dt > 0.0f)) return out;
    const float h = clampf(dt, 1e-4f, 0.05f);
    time += h;

    // Dead ped: closed eyes, slack jaw, neutral brows.
    if (in.dead) {
        out.lidLCloseDeg = 28.0f * prof.blinkAmp;
        out.lidRCloseDeg = 28.0f * prof.blinkAmp;
        out.jawPitchDeg = 4.0f;
        return out;
    }

    // 1. Natural blinking (2.5-6.0s interval, asymmetric 140ms curve: fast shut 50ms, smooth open 90ms).
    float blinkWeight = 0.0f;
    if (blinkElapsed >= 0.0f) {
        blinkElapsed += h;
        if (blinkElapsed >= kBlinkDuration) {
            blinkElapsed = -1.0f;
            blinkCountdown = 2.5f + nextRand01(rng) * 3.5f;
        } else if (blinkElapsed < kBlinkCloseEnd) {
            const float u = blinkElapsed / kBlinkCloseEnd;
            blinkWeight = u * u * (3.0f - 2.0f * u);
        } else {
            const float u = 1.0f - (blinkElapsed - kBlinkCloseEnd) / (kBlinkDuration - kBlinkCloseEnd);
            blinkWeight = u * u * (3.0f - 2.0f * u);
        }
    } else {
        blinkCountdown -= h;
        if (blinkCountdown <= 0.0f) blinkElapsed = 0.0f;
    }

    // 2. Clamped eye gaze + subtle micro-saccades.
    saccadeTimer -= h;
    if (saccadeTimer <= 0.0f) {
        saccadeTimer = 1.1f + nextRand01(rng) * 2.1f;
        saccadeYaw = (nextRand01(rng) * 2.0f - 1.0f) * 3.2f;
        saccadePitch = (nextRand01(rng) * 2.0f - 1.0f) * 1.8f;
    }
    const float targetYaw = clampf(in.gazeYawDeg + saccadeYaw, -prof.eyeMaxH, prof.eyeMaxH);
    const float targetPitch = clampf(in.gazePitchDeg + saccadePitch, -prof.eyeMaxV, prof.eyeMaxV);
    curGazeYaw = approach(curGazeYaw, targetYaw, 10.0f, h);
    curGazePitch = approach(curGazePitch, targetPitch, 10.0f, h);
    out.eyeYawDeg = clampf(curGazeYaw, -prof.eyeMaxH, prof.eyeMaxH);
    out.eyePitchDeg = clampf(curGazePitch, -prof.eyeMaxV, prof.eyeMaxV);

    // 3. Mood resolution & smooth blending.
    Mood activeMood = in.forcedMood;
    if (activeMood == Mood::Auto) {
        if (in.ragdoll) activeMood = Mood::Pain;
        else if (in.shooting) activeMood = Mood::Angry;
        else if (in.speed > 5.0f) activeMood = Mood::Focused;
        else activeMood = Mood::Neutral;
    }
    wHappy = approach(wHappy, activeMood == Mood::Happy ? 1.0f : 0.0f, 5.0f, h);
    wAngry = approach(wAngry, activeMood == Mood::Angry ? 1.0f : 0.0f, 6.0f, h);
    wSad = approach(wSad, activeMood == Mood::Sad ? 1.0f : 0.0f, 4.5f, h);
    wSurprised = approach(wSurprised, activeMood == Mood::Surprised ? 1.0f : 0.0f, 8.0f, h);
    wPain = approach(wPain, activeMood == Mood::Pain ? 1.0f : 0.0f, 10.0f, h);
    wFocused = approach(wFocused, activeMood == Mood::Focused ? 1.0f : 0.0f, 5.0f, h);

    // 4. Co-articulated multi-syllable lip-sync envelope when speaking or in a cutscene dialogue.
    if (in.speaking) {
        speechTail = kSpeechTailSec;
    } else if (speechTail > 0.0f) {
        speechTail = std::max(0.0f, speechTail - h);
    }
    float targetJaw = 0.0f;
    float spread = 0.0f;
    if (speechTail > 0.0f) {
        speechTime += h;
        const float tailGain = in.speaking ? 1.0f : (speechTail / kSpeechTailSec);
        // 3.8-6.2 Hz syllable cadence modulated by phrasing envelope (avoids robotic sine flap).
        const float phrase = 0.55f + 0.45f * std::sin(speechTime * 2.1f);
        const float sylA = std::sin(speechTime * 15.5f);
        const float sylB = std::sin(speechTime * 9.7f + 1.3f);
        const float sylC = std::sin(speechTime * 21.3f + 0.6f);
        const float raw = clampf(0.48f + 0.34f * sylA + 0.24f * sylB + 0.14f * sylC, 0.0f, 1.0f);
        const float gate = phrase > 0.22f ? raw : raw * 0.2f;
        targetJaw = gate * tailGain * prof.lipAmp;
        spread = (0.5f * std::sin(speechTime * 6.3f + 0.9f) + 0.5f) * gate * tailGain;
    }
    jawEnv = approach(jawEnv, targetJaw, 18.0f, h);

    // Combine lip-sync jaw opening with expression jaw contribution (e.g. Surprised / Pain).
    const float exprJaw = wSurprised * 0.45f + wPain * 0.35f + wAngry * 0.12f;
    const float finalJaw = clampf(std::max(jawEnv, exprJaw), 0.0f, 1.0f);
    out.jawPitchDeg = finalJaw * clampf(prof.jawMaxDeg, 8.0f, 36.0f);
    out.jawRollDeg = (in.speaking ? std::sin(speechTime * 4.2f) * 1.2f * jawEnv : 0.0f);

    // Eyelids combine natural blink + squint from Happy/Angry/Pain + wide-open for Surprised.
    const float squint = wHappy * 0.22f + wAngry * 0.28f + wPain * 0.55f + wFocused * 0.15f - wSurprised * 0.18f;
    const float lidVal = clampf(std::max(blinkWeight, squint), -0.2f, 1.0f);
    out.lidLCloseDeg = lidVal * 28.0f * prof.blinkAmp;
    out.lidRCloseDeg = lidVal * 28.0f * prof.blinkAmp;

    // Eyebrows: speech accent + mood.
    const float speechBrow = jawEnv * (in.cutscene ? 3.5f : 2.0f);
    out.browPitchDeg = clampf(
        -wSurprised * 11.0f - wHappy * 3.0f - speechBrow + wAngry * 9.0f + wFocused * 4.5f + wPain * 7.5f + wSad * 2.5f,
        -15.0f, 15.0f);
    out.browRollDeg = clampf(wSad * 8.0f - wAngry * 7.0f + wSurprised * 3.0f, -12.0f, 12.0f);

    // Lip corners: smile / frown + viseme width.
    out.lipSmileDeg = clampf(wHappy * 12.0f - wSad * 8.0f - wAngry * 6.0f - wPain * 7.0f + spread * 4.0f, -14.0f, 14.0f);
    out.lipSpreadDeg = clampf(wHappy * 6.0f + spread * 5.0f + wPain * 4.0f, -10.0f, 12.0f);

    return out;
}

std::vector<FaceProfile> parseProfilesJson(const std::string& s) {
    std::vector<FaceProfile> out;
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
        if (i >= s.size() || s[i] != '{') {
            skipValue(s, i);
        } else {
            ++i;
            FaceProfile prof;
            prof.key = key;
            parseHexKey(key, prof.modelKey);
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
                std::string sv;
                if (field == "hasFacial") {
                    readBool(s, i, prof.hasFacial);
                } else if (field == "jaw" && readString(s, i, sv)) {
                    prof.jawTag = tagIfNamed(sv);
                } else if (field == "eyeL" && readString(s, i, sv)) {
                    prof.eyeLTag = tagIfNamed(sv);
                } else if (field == "eyeR" && readString(s, i, sv)) {
                    prof.eyeRTag = tagIfNamed(sv);
                } else if (field == "lidL" && readString(s, i, sv)) {
                    prof.lidLTag = tagIfNamed(sv);
                } else if (field == "lidR" && readString(s, i, sv)) {
                    prof.lidRTag = tagIfNamed(sv);
                } else if (field == "browL" && readString(s, i, sv)) {
                    prof.browLTag = tagIfNamed(sv);
                } else if (field == "browR" && readString(s, i, sv)) {
                    prof.browRTag = tagIfNamed(sv);
                } else if (field == "lipCornerL" && readString(s, i, sv)) {
                    prof.lipLTag = tagIfNamed(sv);
                } else if (field == "lipCornerR" && readString(s, i, sv)) {
                    prof.lipRTag = tagIfNamed(sv);
                } else if (field == "jawMaxDeg") {
                    readNumber(s, i, prof.jawMaxDeg);
                } else if (field == "eyeMaxH") {
                    readNumber(s, i, prof.eyeMaxH);
                } else if (field == "eyeMaxV") {
                    readNumber(s, i, prof.eyeMaxV);
                } else if (field == "lipAmp") {
                    readNumber(s, i, prof.lipAmp);
                } else if (field == "blinkAmp") {
                    readNumber(s, i, prof.blinkAmp);
                } else {
                    skipValue(s, i);
                }
                skipWs(s, i);
                if (i < s.size() && s[i] == ',') ++i;
            }
            const bool anyTag = prof.jawTag || prof.eyeLTag || prof.eyeRTag || prof.lidLTag || prof.lidRTag ||
                                prof.browLTag || prof.browRTag || prof.lipLTag || prof.lipRTag;
            if (prof.hasFacial || anyTag) {
                prof.hasFacial = true;
                out.push_back(std::move(prof));
            }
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
constexpr uint64_t kNativePlayFacialAnim = 0x5363FF121E19A357ull;
constexpr uint64_t kNativePlayAmbientSpeech = 0xD72BDB9D71FB0122ull;
constexpr int kMaxEvents = 16;

struct SpeechPulse {
    std::atomic<uint64_t> pedA{0};
    std::atomic<uint64_t> tickMs{0};
    std::atomic<bool> cutscene{false};
};
SpeechPulse g_events[kMaxEvents];
std::atomic<uint32_t> g_eventCursor{0};

void onWatchedNative(uint64_t id, const uint64_t* args, int argc, const uint64_t*) {
    if (!args || argc < 2) return;
    const uint32_t slot = g_eventCursor.fetch_add(1, std::memory_order_relaxed) % kMaxEvents;
    g_events[slot].pedA.store(args[0], std::memory_order_relaxed);
    g_events[slot].cutscene.store(id == kNativePlayFacialAnim, std::memory_order_relaxed);
    g_events[slot].tickMs.store(GetTickCount64(), std::memory_order_release);
}

bool recentWatchedSpeech(Ped ped, bool& isCutscene) {
    const uint64_t now = GetTickCount64();
    for (int i = 0; i < kMaxEvents; ++i) {
        const uint64_t t = g_events[i].tickMs.load(std::memory_order_acquire);
        if (t && now - t < 1800 && g_events[i].pedA.load(std::memory_order_relaxed) == ped.a) {
            isCutscene = g_events[i].cutscene.load(std::memory_order_relaxed);
            return true;
        }
    }
    return false;
}

std::wstring g_modsDir;
int g_mode = 2;  // Player & NPCs
Mood g_moodOverride = Mood::Auto;
bool g_watchersInstalled = false;
std::vector<FaceProfile> g_profiles;
std::map<uint64_t, PedFaceState> g_states;

std::string readWholeFile(const std::wstring& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

const FaceProfile* findProfile(uint64_t modelKey) {
    for (const FaceProfile& p : g_profiles) {
        if (p.modelKey && p.modelKey == modelKey) return &p;
    }
    if (modelKey == kJasonKey) {
        for (const FaceProfile& p : g_profiles) if (p.key == "jason") return &p;
    }
    if (modelKey == kLuciaKey) {
        for (const FaceProfile& p : g_profiles) if (p.key == "lucia") return &p;
    }
    return nullptr;
}

void computeGazeToPoint(const Vector3& pedPos, float headingDeg, const Vector3& targetPos, float& yawDeg, float& pitchDeg) {
    const float dx = targetPos.x - pedPos.x;
    const float dy = targetPos.y - pedPos.y;
    const float dz = targetPos.z - (pedPos.z + 0.65f);
    const float horiz = std::sqrt(dx * dx + dy * dy);
    if (horiz < 0.25f || horiz > 18.0f) {
        yawDeg = pitchDeg = 0.0f;
        return;
    }
    // GTA VI heading: 0 deg = +Y (North), +90 deg = -X (West).
    const float rad = headingDeg * (kPi / 180.0f);
    const float fwdX = -std::sin(rad), fwdY = std::cos(rad);
    const float rightX = std::cos(rad), rightY = std::sin(rad);
    const float dotFwd = dx * fwdX + dy * fwdY;
    const float dotRight = dx * rightX + dy * rightY;
    if (dotFwd <= 0.0f) {
        // Target is behind the ped -> look straight ahead rather than rolling eyes backwards.
        yawDeg = pitchDeg = 0.0f;
        return;
    }
    yawDeg = std::atan2(dotRight, dotFwd) * (180.0f / kPi);
    pitchDeg = std::atan2(dz, horiz) * (180.0f / kPi);
}

void stepPed(Ped ped, bool isPlayer, const Vector3& camPos, float dt, bone_budget::Allocator& budget) {
    if (!ped.valid() || !ENTITY::DOES_ENTITY_EXIST(ped)) return;
    const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ped);  // GET_ENTITY_MODEL (64-bit)
    const FaceProfile* prof = findProfile(model);
    if (!prof || !prof->hasFacial) return;

    const Vector3 pos = ENTITY::GET_ENTITY_COORDS(ped, TRUE);
    const float dx = pos.x - camPos.x, dy = pos.y - camPos.y, dz = pos.z - camPos.z;
    const float distSq = dx * dx + dy * dy + dz * dz;
    if (!isPlayer && distSq > 25.0f * 25.0f) return;  // skip distant NPCs

    PedFaceInput in{};
    bool watchedCutscene = false;
    const bool watchedSpeech = recentWatchedSpeech(ped, watchedCutscene);
    in.speaking = watchedSpeech ||
                  AUDIO::IS_AMBIENT_SPEECH_PLAYING(ped) != FALSE ||
                  AUDIO::IS_SCRIPTED_SPEECH_PLAYING(ped) != FALSE ||
                  PED::IS_PED_RUNNING_MOBILE_PHONE_TASK(ped, TRUE) != FALSE;
    in.cutscene = watchedCutscene;
    in.shooting = PED::IS_PED_SHOOTING(ped) != FALSE;
    in.ragdoll = PED::IS_PED_RAGDOLL(ped) != FALSE;
    in.dead = PED::IS_PED_DEAD_OR_DYING(ped, TRUE) != FALSE || ENTITY::IS_ENTITY_DEAD(ped) != FALSE;
    in.speed = ENTITY::GET_ENTITY_SPEED(ped);
    in.forcedMood = isPlayer ? g_moodOverride : Mood::Auto;

    const float headingDeg = ENTITY::GET_ENTITY_HEADING(ped) * (180.0f / kPi);
    computeGazeToPoint(pos, headingDeg, camPos, in.gazeYawDeg, in.gazePitchDeg);

    auto it = g_states.find(ped.a);
    if (it == g_states.end()) {
        PedFaceState fresh{};
        fresh.reset(static_cast<uint32_t>((ped.a ^ (ped.a >> 32)) | 1u));
        it = g_states.emplace(ped.a, fresh).first;
    }
    const PedFaceOutput out = it->second.step(*prof, in, dt);
    const bone_budget::Priority prio = isPlayer ? bone_budget::Priority::PlayerFacial : bone_budget::Priority::NpcFacial;

    auto submitRot = [&](int tag, float rx, float ry, float rz) {
        if (!tag) return;
        if (std::fabs(rx) < 0.05f && std::fabs(ry) < 0.05f && std::fabs(rz) < 0.05f) return;
        bone_budget::Request req{};
        req.ped = ped;
        req.boneTag = tag;
        req.priority = prio;
        req.distanceSq = distSq;
        req.hasRot = true;
        req.rx = rx;
        req.ry = ry;
        req.rz = rz;
        budget.submit(req);
    };

    submitRot(prof->jawTag, out.jawPitchDeg, 0.0f, out.jawRollDeg);
    submitRot(prof->eyeLTag, -out.eyePitchDeg, out.eyeYawDeg, 0.0f);
    submitRot(prof->eyeRTag, -out.eyePitchDeg, out.eyeYawDeg, 0.0f);
    submitRot(prof->lidLTag, out.lidLCloseDeg, 0.0f, 0.0f);
    submitRot(prof->lidRTag, out.lidRCloseDeg, 0.0f, 0.0f);
    submitRot(prof->browLTag, out.browPitchDeg, 0.0f, out.browRollDeg);
    submitRot(prof->browRTag, out.browPitchDeg, 0.0f, -out.browRollDeg);
    submitRot(prof->lipLTag, -out.lipSmileDeg * 0.7f, 0.0f, out.lipSpreadDeg);
    submitRot(prof->lipRTag, -out.lipSmileDeg * 0.7f, 0.0f, -out.lipSpreadDeg);
}
}  // namespace

void init(const std::wstring& modsDir) {
    g_modsDir = modsDir;
    reload();
    if (!g_watchersInstalled) {
        vh_ext::watchNative(kNativePlayFacialAnim, &onWatchedNative);
        vh_ext::watchNative(kNativePlayAmbientSpeech, &onWatchedNative);
        g_watchersInstalled = true;
    }
}

void reload() {
    g_profiles.clear();
    if (g_modsDir.empty()) return;
    const std::wstring customPath = g_modsDir + L"\\Custom Characters\\loader\\facial.json";
    const std::wstring storyPath = g_modsDir + L"\\VicePeds.facial.json";
    for (const std::wstring& path : {customPath, storyPath}) {
        const std::string text = readWholeFile(path);
        if (text.empty()) continue;
        auto parsed = parseProfilesJson(text);
        g_profiles.insert(g_profiles.end(), parsed.begin(), parsed.end());
    }
}

void setMode(int m) {
    g_mode = std::clamp(m, 0, 2);
    if (g_mode == 0) g_states.clear();
}

int mode() { return g_mode; }

void setMoodOverride(Mood m) { g_moodOverride = m; }

Mood moodOverride() { return g_moodOverride; }

void tick(Ped player, const std::vector<Ped>& npcs, float dt, bone_budget::Allocator& budget) {
    if (g_mode == 0 || g_profiles.empty() || !vh_ext::hasBoneRotation()) return;
    const Vector3 camPos = CAM::GET_FINAL_RENDERED_CAM_COORD();
    stepPed(player, true, camPos, dt, budget);
    if (g_mode >= 2) {
        for (const Ped& npc : npcs) {
            if (npc != player) stepPed(npc, false, camPos, dt, budget);
        }
    }
}

void clearAll() {
    if (g_watchersInstalled) {
        vh_ext::watchNative(kNativePlayFacialAnim, nullptr);
        vh_ext::watchNative(kNativePlayAmbientSpeech, nullptr);
        g_watchersInstalled = false;
    }
    g_states.clear();
}
#endif

}  // namespace facial
