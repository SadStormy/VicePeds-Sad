#include "preview.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <vector>

#include "natives.h"
#include "util.h"

namespace preview {
namespace {

constexpr uint64_t kGetEntityModel64 = 0x6DEF2C9A2589560Cull;  // natives.h types the result 32-bit; it is 64
// Kept in the process environment, which outlives a plugin reload, so the reloaded plugin can clean up:
constexpr const wchar_t* kPedVar = L"CHARACTERSWAP_PREVIEW";           // the preview ped and its model
constexpr const wchar_t* kHiddenVar = L"CHARACTERSWAP_HIDDEN_PLAYER";  // the player ped hidden for the preview
constexpr const wchar_t* kCamVar = L"CHARACTERSWAP_STUDIO_CAM";        // the studio camera

constexpr ULONGLONG kSettleMs = 250;  // spawn once the selection has rested this long: scrolling spawns nothing
constexpr float kWorldHeight = 2.3f;  // metres of world that fill the box's height: a person with some room
// A ped's position is at its feet in GTA VI (seen in game 2026-12-14), so the feet go this far below the middle.
constexpr float kFeetBelowMiddle = 0.9f;
constexpr float kPersonHeight = 1.9f;  // up to this tall the box has room as it is
constexpr float kTurnPerSec = 2.5f;   // radians a second while Left / Right is held
constexpr float kPi = 3.14159265f;
constexpr float kDeg = kPi / 180.0f;  // the field of view comes in degrees; angles and headings in radians

// The studio: the plugin's own camera this far above the player, in open sky, looking slightly up so the
// background is sky, and away from the sun so the character is lit from the front.
constexpr float kStudioHeight = 250.0f;
constexpr float kStudioPitch = 0.12f;  // radians above level
constexpr float kStudioFov = 40.0f;    // degrees

struct Box {
    float x, y, w, h;
};
Box g_box{0.35f, 0.2f, 0.2f, 0.45f};

uint64_t g_want;          // the model the menu wants shown, 0 for none
ULONGLONG g_wantSince;    // when g_want last changed
float g_scale = 1;        // how many times a person's size it is: 1, or more for a giant
bool g_paused;
volatile bool g_spawning;  // read in a loop by the menu's script while this one waits
Ped g_ped;                // the preview ped
uint64_t g_pedKey;        // its model
Vector3 g_pedAt;          // where it was last put, and its heading: it is only moved when that changes
float g_pedHeading;
Ped g_hidden;             // the player ped this plugin hid, to show again
std::vector<uint64_t> g_refused;  // models the game would not spawn: not asked again
float g_turn;             // the player's own turn of the preview (Left / Right), radians; 0 faces the camera
int g_turning;            // -1, 0 or 1 while Left / Right is held
bool g_hideMe = true;     // hide the player while a preview is up (in the world; the studio doesn't need it)
// What the screen check measured: an offset, in -1..1 view units, that puts the ped in the box's centre.
float g_corrX, g_corrY;
// Conventions worked out from the player (see learn): +1 / -1, 0 until known.
int g_yawSign, g_headingSign;
bool g_logged;
ULONGLONG g_logAt;

int g_cam = -1;            // the studio camera, -1 for none
bool g_noStudio;           // the game would not make one: the preview stands in the world instead
Vector3 g_camAt, g_camDir;  // where the studio camera is and which way it looks

uint32_t joaat(const char* s) {  // as ViceMenu's
    uint32_t h = 0;
    for (; *s; s++) {
        h += static_cast<uint8_t>(tolower(static_cast<uint8_t>(*s)));
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

uint64_t modelOf(Entity e) { return vh::invoke<uint64_t>(kGetEntityModel64, e); }

void setVar(const wchar_t* name, Entity e, uint64_t key) {
    wchar_t v[80];
    swprintf(v, 80, L"%llx %llx %llx", static_cast<unsigned long long>(e.a), static_cast<unsigned long long>(e.b),
             static_cast<unsigned long long>(key));
    SetEnvironmentVariableW(name, e.valid() ? v : nullptr);
}

bool getVar(const wchar_t* name, Entity* e, uint64_t* key) {
    wchar_t v[80];
    unsigned long long n[3];
    if (!GetEnvironmentVariableW(name, v, 80) || swscanf_s(v, L"%llx %llx %llx", &n[0], &n[1], &n[2]) != 3)
        return false;
    *e = Entity{n[0], n[1]};
    *key = n[2];
    return true;
}

Vector3 v3(float x, float y, float z) {
    Vector3 v;
    v.x = x, v.y = y, v.z = z;
    return v;
}
float len(Vector3 v) { return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }
Vector3 unit(Vector3 v) {
    float l = len(v);
    return l > 1e-4f ? v3(v.x / l, v.y / l, v.z / l) : v3(0, 0, 0);
}
float dist(Vector3 a, Vector3 b) { return len(v3(a.x - b.x, a.y - b.y, a.z - b.z)); }

void removePed() {
    if (g_ped.valid() && ENTITY::DOES_ENTITY_EXIST(g_ped) && modelOf(g_ped) == g_pedKey) {
        Ped p = g_ped;
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&p));
    }
    g_ped = Ped{};
    g_pedKey = 0;
    setVar(kPedVar, Ped{}, 0);
}

// Hides the player while a preview stands in the world; shows them again after. A player already hidden by
// something else (ViceMenu's invisibility, a swap under way) is left alone, and so never shown by this plugin.
void hidePlayer(bool hide) {
    Ped me = PLAYER::PLAYER_PED_ID();
    if (hide) {
        if (g_hidden.valid() && g_hidden == me) return;
        hidePlayer(false);  // the player ped changed: show the old one again first
        if (!me.valid() || !ENTITY::IS_ENTITY_VISIBLE(me)) return;
        ENTITY::SET_ENTITY_VISIBLE(me, FALSE);
        g_hidden = me;
        setVar(kHiddenVar, me, 1);
    } else if (g_hidden.valid()) {
        if (ENTITY::DOES_ENTITY_EXIST(g_hidden)) ENTITY::SET_ENTITY_VISIBLE(g_hidden, TRUE);
        g_hidden = Ped{};
        setVar(kHiddenVar, Ped{}, 0);
    }
}

void endStudio() {
    if (g_cam < 0) return;
    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
    if (CAM::DOES_CAM_EXIST(g_cam)) CAM::DESTROY_CAM(g_cam, FALSE);
    g_cam = -1;
    g_corrX = g_corrY = 0;  // what the screen check learned was for the studio camera
    SetEnvironmentVariableW(kCamVar, nullptr);
}

// The plugin was reloaded with a preview up: remove it, give the game its camera back and show the player.
void recall() {
    Entity e;
    uint64_t key;
    if (getVar(kPedVar, &e, &key)) {
        g_ped = e;
        g_pedKey = key;
        removePed();
    }
    if (getVar(kHiddenVar, &e, &key)) {
        g_hidden = e;
        hidePlayer(false);
    }
    wchar_t v[16];
    if (GetEnvironmentVariableW(kCamVar, v, 16)) {
        g_cam = _wtoi(v);
        endStudio();
    }
}

// The game window's width / height: the overlay's 0..1 coordinates are of its client area.
float windowAspect() {
    static float aspect = 16.0f / 9.0f;
    static ULONGLONG checked;
    ULONGLONG now = GetTickCount64();
    if (checked && now - checked < 2000) return aspect;
    checked = now;
    struct Best {
        LONG area = 0;
        float aspect = 0;
    } best;
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            RECT r;
            if (pid != GetCurrentProcessId() || !IsWindowVisible(h) || !GetClientRect(h, &r) || r.bottom <= 0)
                return TRUE;
            Best* b = reinterpret_cast<Best*>(l);
            if (r.right * r.bottom > b->area) {
                b->area = r.right * r.bottom;
                b->aspect = static_cast<float>(r.right) / static_cast<float>(r.bottom);
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&best));
    if (best.aspect > 0.5f && best.aspect < 5.0f) aspect = best.aspect;
    return aspect;
}

// The studio camera: above the player, looking away from the sun (east in the morning, north at noon, west
// in the evening, as the sun goes in Florida) and a little up. Made on first use; false when the game won't.
bool studio() {
    if (g_noStudio) return false;
    const Vector3 p = ENTITY::GET_ENTITY_COORDS(PLAYER::PLAYER_PED_ID(), FALSE);
    const Vector3 at = v3(p.x, p.y, p.z + kStudioHeight);
    if (g_cam < 0 || !CAM::DOES_CAM_EXIST(g_cam)) {
        const float hours = static_cast<float>(CLOCK::GET_CLOCK_HOURS()) + CLOCK::GET_CLOCK_MINUTES() / 60.0f;
        // The sun's compass bearing (clockwise from north): east at 6, south at 12, west at 18. At night any.
        const float sun = (hours >= 6 && hours <= 20 ? 90.0f + (hours - 6) * 15.0f : 0.0f) * kDeg;
        const float look = sun + kPi;
        g_camDir = v3(sinf(look) * cosf(kStudioPitch), cosf(look) * cosf(kStudioPitch), sinf(kStudioPitch));
        g_cam = CAM::CREATE_CAMERA_WITH_PARAMS(joaat("DEFAULT_SCRIPTED_CAMERA"), at, v3(0, 0, 0), kStudioFov, TRUE, 2);
        if (g_cam < 0 || !CAM::DOES_CAM_EXIST(g_cam)) {
            g_noStudio = true;
            g_cam = -1;
            logLine("VicePeds: the game would not make a studio camera: the preview stands in the world");
            return false;
        }
        wchar_t v[16];
        swprintf(v, 16, L"%d", g_cam);
        SetEnvironmentVariableW(kCamVar, v);
        CAM::SET_CAM_FOV(g_cam, kStudioFov);
        CAM::POINT_CAM_AT_COORD(g_cam, v3(at.x + g_camDir.x * 10, at.y + g_camDir.y * 10, at.z + g_camDir.z * 10));
        CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
        g_camAt = at;
        g_corrX = g_corrY = 0;
    }
    if (dist(at, g_camAt) > 0.05f) {  // the player moved
        g_camAt = at;
        CAM::SET_CAM_COORD(g_cam, at, FALSE);
        CAM::POINT_CAM_AT_COORD(g_cam, v3(at.x + g_camDir.x * 10, at.y + g_camDir.y * 10, at.z + g_camDir.z * 10));
    }
    return true;
}

// GTA VI's angles are radians (ViceHook docs/lua-api.md, research/garage.md), but which way they turn is not
// written down. Learned from the player: their heading against the way they face, and (in the world) the
// camera's yaw against the way from the camera to them, close to the view direction in third person.
void learn(Vector3 cam, Vector3 rot, bool fromGameplayCam) {
    Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid()) return;
    if (!g_headingSign) {
        const float h = ENTITY::GET_ENTITY_HEADING(me);
        const Vector3 fwd = ENTITY::GET_ENTITY_FORWARD_VECTOR(me);
        // GTA V's way: heading 0 faces north (+y) and grows to the west, so forward = (-sin h, cos h).
        const float gtaV = -sinf(h) * fwd.x + cosf(h) * fwd.y, other = sinf(h) * fwd.x + cosf(h) * fwd.y;
        if (fabsf(gtaV - other) > 0.5f) g_headingSign = gtaV > other ? 1 : -1;
    }
    if (!g_yawSign && fromGameplayCam) {
        const Vector3 p = ENTITY::GET_ENTITY_COORDS(me, FALSE);
        Vector3 t = v3(p.x - cam.x, p.y - cam.y, 0);
        if (len(t) < 1.0f) return;  // first person, or the camera is right over the player
        t = unit(t);
        const float gtaV = -sinf(rot.z) * t.x + cosf(rot.z) * t.y, other = sinf(rot.z) * t.x + cosf(rot.z) * t.y;
        if (std::max(gtaV, other) > 0.8f && fabsf(gtaV - other) > 0.3f) g_yawSign = gtaV > other ? 1 : -1;
    }
}

// Where to put the ped so it stands in the middle of the box (TARGET, its middle) and which way it faces, seen
// from the studio camera or else the game's. False when the camera looks straight up or down.
bool placement(bool inStudio, Vector3* target, float* heading) {
    const Vector3 rendered = CAM::GET_FINAL_RENDERED_CAM_COORD();
    Vector3 cam, f;
    float fov;
    if (inStudio) {
        cam = g_camAt;
        f = g_camDir;
        fov = kStudioFov;
        learn(rendered, v3(0, 0, 0), false);
    } else {
        cam = rendered;
        const Vector3 rot = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
        learn(cam, rot, true);
        // The view direction: x is the pitch, z the yaw, 0 = north. GTA V's way until the player shows otherwise.
        const float ys = g_yawSign ? static_cast<float>(g_yawSign) : 1.0f;
        f = v3(-ys * sinf(rot.z) * cosf(rot.x), cosf(rot.z) * cosf(rot.x), sinf(rot.x));
        fov = CAM::GET_FINAL_RENDERED_CAM_FOV();
        if (!(fov > 10.0f && fov < 130.0f)) fov = 50.0f;
    }
    if (fabsf(f.z) > 0.98f) return false;
    const Vector3 r = unit(v3(f.y, -f.x, 0));                                                 // right
    const Vector3 u = v3(r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x);  // up

    const float tanV = tanf(fov * 0.5f * kDeg), aspect = windowAspect();
    // The box's centre, from 0..1 of the window to -1..1 of the view, and the depth at which kWorldHeight fills it.
    const float cx = g_box.x + g_box.w / 2, cy = g_box.y + g_box.h / 2;
    const float nx = (cx - 0.5f) * 2 + g_corrX, ny = (0.5f - cy) * 2 + g_corrY;
    const float depth = kWorldHeight * g_scale / (2 * g_box.h * tanV);
    const float sx = nx * tanV * aspect, sy = ny * tanV;
    *target = v3(cam.x + depth * (f.x + r.x * sx + u.x * sy), cam.y + depth * (f.y + r.y * sx + u.y * sy),
                 cam.z + depth * (f.z + r.z * sx + u.z * sy));
    // Facing the camera (forward = -f), then the player's own turn.
    const float face = g_headingSign >= 0 ? atan2f(f.x, -f.y) : atan2f(-f.x, -f.y);
    *heading = face + g_turn;

    // Where the target really lands on screen: what is left of an error is taken out over the next frames. Only
    // while the game renders the camera this was worked out for (the studio camera starts a frame late), and
    // only 0..1 answers are trusted.
    float px = -1, py = -1;
    if (dist(rendered, cam) < 0.5f &&
        GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(*target, reinterpret_cast<Any>(&px), reinterpret_cast<Any>(&py)) &&
        px >= 0 && px <= 1 && py >= 0 && py <= 1) {
        g_corrX = std::clamp(g_corrX + 0.3f * (cx - px) * 2, -0.5f, 0.5f);
        g_corrY = std::clamp(g_corrY - 0.3f * (cy - py) * 2, -0.5f, 0.5f);
    }
    if (!g_logged && g_logAt && GetTickCount64() >= g_logAt) {
        g_logged = true;
        char l[240];
        snprintf(l, sizeof(l),
                 "VicePeds: preview %s, fov %.1f, yaw sign %d, heading sign %d, aspect %.2f, depth %.1f m, "
                 "on screen (%.3f %.3f) for (%.3f %.3f), correction (%.3f %.3f)",
                 inStudio ? "in the studio" : "in the world", fov, g_yawSign, g_headingSign, aspect, depth, px, py, cx,
                 cy, g_corrX, g_corrY);
        logLine(l);
    }
    return true;
}

void setUp(Ped e) {
    ENTITY::SET_ENTITY_VISIBLE(e, TRUE);  // ViceHook 0.9.0's spawnPed leaves peds hidden (see swap.cpp)
    ENTITY::FREEZE_ENTITY_POSITION(e, TRUE);
    ENTITY::SET_ENTITY_COLLISION(e, FALSE, FALSE, FALSE);
    ENTITY::SET_ENTITY_INVINCIBLE(e, TRUE);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(e, TRUE);
    PED::SET_PED_CAN_RAGDOLL(e, FALSE);
    // Nothing to do but stand: a ped left to its own tasks, held in place, plays them at speed.
    TASK::TASK_STAND_STILL(e, -1);
}

// Puts the ped at AT facing HEADING, only when that changed: moving it every frame races its idle animation.
void put(Vector3 at, float heading) {
    if (dist(at, g_pedAt) > 0.03f) {
        ENTITY::SET_ENTITY_COORDS(g_ped, at, FALSE, FALSE, FALSE, FALSE, -1.0f);
        g_pedAt = at;
    }
    if (fabsf(heading - g_pedHeading) > 0.01f) {
        ENTITY::SET_ENTITY_HEADING(g_ped, heading);
        PED::SET_PED_DESIRED_HEADING(g_ped, heading);
        g_pedHeading = heading;
    }
}

// A soft white light between the camera and the character, so it is never in shadow. Drawn every frame.
void light(Vector3 target, bool inStudio) {
    const Vector3 cam = inStudio ? g_camAt : CAM::GET_FINAL_RENDERED_CAM_COORD();
    const Vector3 toCam = unit(v3(cam.x - target.x, cam.y - target.y, cam.z - target.z));
    const float away = 1.6f * g_scale;
    GRAPHICS::DRAW_LIGHT_WITH_RANGE(v3(target.x + toCam.x * away, target.y + toCam.y * away, target.z + 0.4f * g_scale), 255,
                                    246, 235, 4.0f * g_scale, 2.0f);
}

void tick(float dt) {
    if (g_paused || g_want == 0) {
        removePed();
        endStudio();
        hidePlayer(false);
        return;
    }
    const bool inStudio = studio();
    hidePlayer(!inStudio && g_hideMe);  // in the studio the player is out of sight anyway
    g_turn = fmodf(g_turn + g_turning * kTurnPerSec * dt, 2 * kPi);
    if (g_ped.valid() && (!ENTITY::DOES_ENTITY_EXIST(g_ped) || modelOf(g_ped) != g_pedKey)) {
        g_ped = Ped{};  // the game removed it
        g_pedKey = 0;
    }

    Vector3 target;
    float heading;
    if (!placement(inStudio, &target, &heading)) return;
    Vector3 at = v3(target.x, target.y, target.z - kFeetBelowMiddle * g_scale);
    if (g_pedKey != g_want) {
        removePed();
        if (std::find(g_refused.begin(), g_refused.end(), g_want) != g_refused.end()) return;
        if (GetTickCount64() - g_wantSince < kSettleMs) return;
        const uint64_t key = g_want;
        Ped e{};
        g_spawning = true;
        BOOL ok = spawnPed(key, at, heading, &e);  // waits a few frames: the menu keeps drawing meanwhile
        // Spawning has only been seen working on the ground: in case the sky is refused, once more at the player's
        // feet (it is moved into the studio right after) before the model counts as refused.
        if (!ok && !g_paused && g_want == key)
            ok = spawnPed(key, ENTITY::GET_ENTITY_COORDS(PLAYER::PLAYER_PED_ID(), FALSE), heading, &e);
        g_spawning = false;
        if (!ok) {
            g_refused.push_back(key);
            return;
        }
        if (g_paused || g_want != key) {  // the selection moved on while it loaded
            ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&e));
            return;
        }
        setUp(e);
        g_ped = e;
        g_pedKey = key;
        g_pedAt = v3(1e9f, 0, 0);  // not placed yet
        g_pedHeading = 1e9f;
        setVar(kPedVar, e, key);
        if (!g_logged) g_logAt = GetTickCount64() + 1500;  // log the placement once it has settled
        if (!placement(inStudio, &target, &heading)) return;
        at = v3(target.x, target.y, target.z - kFeetBelowMiddle * g_scale);
    }
    put(at, heading);
    light(target, inStudio);
}

}  // namespace

float aspect() { return windowAspect(); }

void setBox(float x, float y, float w, float h) { g_box = Box{x, y, w, h}; }

void want(uint64_t modelKey, float height) {
    if (modelKey == g_want) return;
    g_want = modelKey;
    g_scale = std::max(1.0f, height / kPersonHeight);
    g_wantSince = GetTickCount64();
    g_turn = 0;  // a new character starts facing the camera
}

State state() {
    if (g_want == 0) return State::None;
    if (g_pedKey == g_want && g_ped.valid()) return State::Shown;
    if (std::find(g_refused.begin(), g_refused.end(), g_want) != g_refused.end()) return State::Refused;
    return State::Waiting;
}

Ped currentPed() {
    return (g_want != 0 && g_pedKey == g_want && g_ped.valid()) ? g_ped : Ped{};
}

void pause() {
    g_paused = true;
    while (g_spawning) WAIT(0);
    removePed();
    endStudio();
    hidePlayer(false);
}

void resume() { g_paused = false; }

void setTurning(int dir) { g_turning = dir; }

void setHidePlayer(bool hide) { g_hideMe = hide; }

void scriptMain() {
    recall();
    ULONGLONG last = GetTickCount64();
    for (;;) {
        ULONGLONG now = GetTickCount64();
        tick(std::min(0.1f, static_cast<float>(now - last) / 1000.0f));
        last = now;
        WAIT(0);
    }
}

}  // namespace preview
