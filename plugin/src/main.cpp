// VicePeds: a ViceHook plugin that turns the player into any character in the game.
// F3 opens the menu: arrow keys or d-pad move, Enter or A picks, Backspace or B goes back. Settings in the menu
// changes the keys, the menu's location and its color, and saves them in VicePeds.ini beside the .asi.
//
// Custom Characters lists the new people that CustomCharacters.dll loaded from mods\Custom Characters: play as one, or
// put one in front of you.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <atomic>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "bone_budget.h"
#include "cel_bridge.h"
#include "char_config.h"
#include "custom.h"
#include "facial.h"
#include "firstperson.h"
#include "follow.h"
#include "ik.h"
#include "jiggle.h"
#include "movement.h"
#include "clearance.h"
#include "natives.h"
#include "modelkey.h"
#include "mouse.h"
#include "peds.h"
#include "people.h"
#include "preview.h"
#include "probe.h"
#include "search.h"
#include "style.h"
#include "swap.h"
#include "phone.h"
#include "lead.h"
#include "places.h"
#include "util.h"
#include "vh_ext.h"
#include "welcome.h"

namespace {

HMODULE g_module;

// ---- Settings (VicePeds.ini beside the .asi) ------------------------------------------------------------

std::wstring g_iniPath;

// The keys the menu answers to. Settings -> Keybinds changes them; the controller's d-pad, A and B always work.
enum BindId { kBindMenu, kBindBack, kBindSelect, kBindUp, kBindDown, kBindPageUp, kBindPageDown, kBindCount };
struct Bind {
    const wchar_t* id;  // its name in [keys]
    const char* label;
    DWORD def;
    DWORD key;
};
Bind g_binds[kBindCount] = {
    {L"menu", "Open / close menu", VK_F3, VK_F3},
    {L"back", "Back", VK_BACK, VK_BACK},
    {L"select", "Select", VK_RETURN, VK_RETURN},
    {L"up", "Up", VK_UP, VK_UP},
    {L"down", "Down", VK_DOWN, VK_DOWN},
    {L"pageup", "Page up", VK_PRIOR, VK_PRIOR},
    {L"pagedown", "Page down", VK_NEXT, VK_NEXT},
};
DWORD bound(BindId b) { return g_binds[b].key; }

// Where the menu is drawn: col 0 left, 1 centre, 2 right; row 0 top, 1 middle, 2 bottom.
struct Location {
    const wchar_t* id;
    const char* label;
    int col, row;
};
const Location kLocations[] = {
    {L"top_left", "Top left", 0, 0},       {L"top_center", "Top center", 1, 0},
    {L"top_right", "Top right", 2, 0},     {L"middle_left", "Middle left", 0, 1},
    {L"center", "Center", 1, 1},           {L"middle_right", "Middle right", 2, 1},
    {L"bottom_left", "Bottom left", 0, 2}, {L"bottom_center", "Bottom center", 1, 2},
    {L"bottom_right", "Bottom right", 2, 2},
};
constexpr int kLocationCount = static_cast<int>(std::size(kLocations));
int g_location = 0;  // top left

// The menu's colors: the title bar, and the accent of the selected row, values and buttons. 0xRRGGBBAA.
// A color theme: the neon gradient (bar to bar2) of title bars, lines and the selection, and the accent colors of
// text. Vice Nights, the first, is the default.
struct Theme {
    const wchar_t* id;
    const char* label;
    uint32_t bar, bar2, accent, accent2;
};
const Theme kThemes[] = {
    {L"vice_nights", "Vice Nights", 0xFF2E88FF, 0x22D3EEFF, 0xFF7AC0FF, 0x6FF3FFFF},
    {L"ocean_drive", "Ocean Drive Sunset", 0xFF6B35FF, 0xFF2E88FF, 0xFFB36BFF, 0xFF8AC6FF},
    {L"miami_teal", "Miami Teal", 0x14B8A6FF, 0xF472B6FF, 0x5CF2DAFF, 0xFF9AD5FF},
    {L"palm_purple", "Palm Purple", 0x8B5CF6FF, 0xFF2E88FF, 0xC4A8FFFF, 0xFF8AC6FF},
    {L"crimson", "Crimson", 0x9A1F3AFF, 0xE0457BFF, 0xFF6F96FF, 0xFFA0BCFF},
    {L"vice_pink", "Vice Pink", 0xC2187AFF, 0xFF5FB8FF, 0xFF85CCFF, 0xFFB8E2FF},
    {L"sunset", "Sunset Orange", 0xC2501AFF, 0xFF9A3DFF, 0xFFA466FF, 0xFFD0A0FF},
    {L"gold", "Gold", 0x9A7410FF, 0xFFD34DFF, 0xFFD34DFF, 0xFFE9A0FF},
    {L"green", "Green", 0x2E7D32FF, 0x7CF08AFF, 0x82F08CFF, 0xC0FFC8FF},
    {L"teal", "Teal", 0x00796BFF, 0x2DE2D0FF, 0x5CF2DAFF, 0xB0FFF4FF},
    {L"ocean", "Ocean Blue", 0x1565C0FF, 0x4FC3FFFF, 0x74C3FFFF, 0xC0E4FFFF},
    {L"purple", "Purple", 0x5E35B1FF, 0xA67CFFFF, 0xBCA2FFFF, 0xDCD0FFFF},
    {L"graphite", "Graphite", 0x3A3F47FF, 0x8A929EFF, 0xD0D6DEFF, 0xF0F2F5FF},
};
constexpr int kThemeCount = static_cast<int>(std::size(kThemes));
int g_theme = 0;  // Vice Nights

bool g_adjustCamera = false;
bool g_previewOn = true;  // the live character preview beside the list
bool g_fullscreen = true;  // the menu fills the screen (else a window at g_location)
bool g_hideMe = true;     // hide the player while a preview is up
bool g_welcome = true;    // the notice on loading into the game
bool g_animate = true;    // the menu glides and fades (it is painted again only while something moves)
bool g_mouseOn = true;    // point, click and scroll in the menu with the mouse
bool g_closeOnPick = true;  // the menu closes once you become someone
bool g_picked = false;      // an action just made you someone: the menu may close

const char* kDefaultIni =
    "; VicePeds settings. Settings in the menu changes [keys] and [menu] and saves them here.\r\n"
    "; After editing this file by hand, restart the game or press Insert to reload plugins.\r\n"
    "[keys]\r\n"
    "; Windows virtual-key codes in decimal: 114 = F3, 8 = Backspace, 13 = Enter, 38 / 40 = Up / Down,\r\n"
    "; 33 / 34 = Page Up / Page Down\r\n"
    "menu=114\r\n"
    "back=8\r\n"
    "select=13\r\n"
    "up=38\r\n"
    "down=40\r\n"
    "pageup=33\r\n"
    "pagedown=34\r\n"
    "\r\n"
    "[menu]\r\n"
    "; style: fullscreen, or window (a smaller menu at location)\r\n"
    "style=fullscreen\r\n"
    "; location: top_left, top_center, top_right, middle_left, center, middle_right, bottom_left,\r\n"
    ";           bottom_center or bottom_right\r\n"
    "; color: vice_nights, ocean_drive, miami_teal, palm_purple, crimson, vice_pink, sunset, gold, green,\r\n"
    ";        teal, ocean, purple or graphite\r\n"
    "location=top_left\r\n"
    "color=vice_nights\r\n"
    "; preview: 1 shows the highlighted character beside the list, 0 turns it off\r\n"
    "preview=1\r\n"
    "; hide_player: 1 hides you while a preview is up (so you don't stand in front of it), 0 doesn't\r\n"
    "hide_player=1\r\n"
    "; animate: 1 lets the menu glide and fade, 0 makes every change instant\r\n"
    "animate=1\r\n"
    "; welcome: 1 shows the mod's name and the menu key when you load into the game, 0 doesn't\r\n"
    "welcome=1\r\n"
    "\r\n"
    "; [my_list] is your own list of characters, one model name per line (the menu shows a character's model\r\n"
    "; name at the bottom while it is selected),\r\n"
    "; for example: cs_dirtycop_01=\r\n"
    "; \"Save to My list\" in the menu adds lines here too (and rewrites this section).\r\n"
    "[my_list]\r\n";

bool isPadKey(DWORD key) { return key >= VK_GAMEPAD_A && key <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT; }

// Why a key can't be a menu key, or nullptr when it can. The keys ViceMenu refuses: they are taken by ViceHook
// (Insert reloads plugins, ` opens the console), cancel a change (Esc), or are modifiers and toggles. And larp's and
// VODKA's live hotkeys (F5 to F10, [ and ]): the layer reads them itself, so a menu key there would also, say, unlock
// the mouse cursor (F6) every time it is pressed, and ViceHook can't keep them from it.
const char* whyNotBindable(DWORD key) {
    if (isPadKey(key) || key < VK_BACK || key >= 256) return "Keyboard keys only";
    switch (key) {
    case VK_F5: return "VODKA uses F5 (on-foot toggle)";
    case VK_F6: return "VODKA uses F6 (cursor lock)";
    case VK_F7: return "VODKA uses F7 (first person)";
    case VK_F8: return "VODKA uses F8 (vehicle camera)";
    case VK_F9: return "VODKA uses F9 (performance HUD)";
    case VK_F10: return "VODKA uses F10 (its settings)";
    case VK_OEM_4: case VK_OEM_6: return "VODKA uses [ and ] (aim sensitivity)";
    case VK_ESCAPE: return "Esc cancels";
    case VK_INSERT: return "Insert reloads plugins";
    case VK_OEM_3: return "` opens the console";
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN: case VK_APPS:
    case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
    case VK_PAUSE: case VK_SNAPSHOT: return "Can't use that key";
    default: return nullptr;
    }
}

template <typename T, size_t N>
int findId(const T (&list)[N], const wchar_t* id, int def) {
    for (size_t i = 0; i < N; i++)
        if (_wcsicmp(list[i].id, id) == 0) return static_cast<int>(i);
    return def;
}

bool saveValue(const wchar_t* section, const wchar_t* key, const std::wstring& value) {
    if (WritePrivateProfileStringW(section, key, value.c_str(), g_iniPath.c_str())) return true;
    notifyf("Could not write VicePeds.ini (error %lu)", GetLastError());
    return false;
}

void saveBinds() {
    for (const Bind& b : g_binds)
        if (!saveValue(L"keys", b.id, std::to_wstring(b.key))) return;
}

std::string keyName(DWORD vk);

void loadSettings() {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(g_module, path, MAX_PATH);
    g_iniPath.assign(path, n);
    size_t dot = g_iniPath.find_last_of(L'.');
    g_iniPath = (dot == std::wstring::npos ? g_iniPath : g_iniPath.substr(0, dot)) + L".ini";

    if (GetFileAttributesW(g_iniPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        HANDLE f = CreateFileW(g_iniPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD wrote = 0;
            WriteFile(f, kDefaultIni, static_cast<DWORD>(strlen(kDefaultIni)), &wrote, nullptr);
            CloseHandle(f);
        }
    }

    std::string moved;  // keys saved on one of VODKA's hotkeys (F6 was the menu key before): set back and saved
    for (Bind& b : g_binds) {
        UINT key = GetPrivateProfileIntW(L"keys", b.id, b.def, g_iniPath.c_str());
        b.key = whyNotBindable(key) ? b.def : key;
        if (b.key != key) {
            moved += (moved.empty() ? "" : ", ") + std::string(b.label) + " is now " + keyName(b.key);
            WritePrivateProfileStringW(L"keys", b.id, std::to_wstring(b.key).c_str(), g_iniPath.c_str());
        }
    }
    if (!moved.empty()) notifyf("VODKA uses F5 to F10 itself (F6 unlocks the cursor): %s", moved.c_str());
    // Two actions on one key: back to the default keys rather than guess which one was meant.
    bool same = false;
    for (int i = 0; i < kBindCount; i++)
        for (int j = i + 1; j < kBindCount; j++) same = same || g_binds[i].key == g_binds[j].key;
    if (same) {
        for (Bind& b : g_binds) b.key = b.def;
        notifyf("Two menu actions had the same key in VicePeds.ini: keybinds are back to the defaults");
    }

    wchar_t value[64];
    GetPrivateProfileStringW(L"menu", L"location", L"", value, 64, g_iniPath.c_str());
    g_location = findId(kLocations, value, 0);
    GetPrivateProfileStringW(L"menu", L"style", L"fullscreen", value, 64, g_iniPath.c_str());
    g_fullscreen = _wcsicmp(value, L"window") != 0;
    GetPrivateProfileStringW(L"menu", L"color", L"", value, 64, g_iniPath.c_str());
    g_theme = findId(kThemes, value, 0);
    g_adjustCamera = GetPrivateProfileIntW(L"menu", L"custom_camera", 0, g_iniPath.c_str()) != 0;
    follow::zoom = std::clamp(GetPrivateProfileIntW(L"menu", L"camera_distance", 100, g_iniPath.c_str()), 30u, 300u) / 100.f;
    g_previewOn = GetPrivateProfileIntW(L"menu", L"preview", 1, g_iniPath.c_str()) != 0;
    g_hideMe = GetPrivateProfileIntW(L"menu", L"hide_player", 1, g_iniPath.c_str()) != 0;
    g_animate = GetPrivateProfileIntW(L"menu", L"animate", 1, g_iniPath.c_str()) != 0;
    g_mouseOn = GetPrivateProfileIntW(L"menu", L"mouse", 1, g_iniPath.c_str()) != 0;
    g_closeOnPick = GetPrivateProfileIntW(L"menu", L"close_on_pick", 1, g_iniPath.c_str()) != 0;
    g_welcome = GetPrivateProfileIntW(L"menu", L"welcome", 1, g_iniPath.c_str()) != 0;
    jiggle::setMode(static_cast<int>(GetPrivateProfileIntW(L"menu", L"jiggle", 2, g_iniPath.c_str())));
    jiggle::setStiffnessLevel(static_cast<int>(GetPrivateProfileIntW(L"menu", L"jiggle_stiff", 1, g_iniPath.c_str())));
    jiggle::setDampingLevel(static_cast<int>(GetPrivateProfileIntW(L"menu", L"jiggle_damp", 1, g_iniPath.c_str())));
    jiggle::setWindLevel(static_cast<int>(GetPrivateProfileIntW(L"menu", L"jiggle_wind", 1, g_iniPath.c_str())));
    jiggle::setJointsMode(static_cast<int>(GetPrivateProfileIntW(L"menu", L"jiggle_joints", 2, g_iniPath.c_str())));
    facial::setMode(static_cast<int>(GetPrivateProfileIntW(L"menu", L"facial", 2, g_iniPath.c_str())));
    ik::setMode(static_cast<int>(GetPrivateProfileIntW(L"menu", L"ik_mode", 1, g_iniPath.c_str())));
    firstperson::setMode(static_cast<int>(GetPrivateProfileIntW(L"menu", L"fp_mode", 1, g_iniPath.c_str())));
    firstperson::setNearClipLevel(static_cast<int>(GetPrivateProfileIntW(L"menu", L"fp_clip", 0, g_iniPath.c_str())));
    {
        const int p = static_cast<int>(GetPrivateProfileIntW(L"menu", L"cel_preset", -1, g_iniPath.c_str()));
        const int s = static_cast<int>(GetPrivateProfileIntW(L"menu", L"cel_sss", -1, g_iniPath.c_str()));
        const int o = static_cast<int>(GetPrivateProfileIntW(L"menu", L"cel_outline", -1, g_iniPath.c_str()));
        const int e = static_cast<int>(GetPrivateProfileIntW(L"menu", L"cel_emissive", -1, g_iniPath.c_str()));
        if (p >= 0) cel_bridge::setPreset(p);
        if (s >= 0) cel_bridge::setSssLevel(s);
        if (o >= 0) cel_bridge::setOutlineLevel(o);
        if (e >= 0) cel_bridge::setEmissiveLevel(e);
    }
    preview::setHidePlayer(g_hideMe);
}

// The name of a key as the menu shows it: "F6", "Backspace", "Num 5".
std::string keyName(DWORD vk) {
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return std::string(1, static_cast<char>(vk));
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num " + std::to_string(vk - VK_NUMPAD0);
    switch (vk) {
    case VK_BACK: return "Backspace";
    case VK_TAB: return "Tab";
    case VK_RETURN: return "Enter";
    case VK_SPACE: return "Space";
    case VK_PRIOR: return "Page Up";
    case VK_NEXT: return "Page Down";
    case VK_END: return "End";
    case VK_HOME: return "Home";
    case VK_LEFT: return "Left";
    case VK_UP: return "Up";
    case VK_RIGHT: return "Right";
    case VK_DOWN: return "Down";
    case VK_DELETE: return "Delete";
    case VK_MULTIPLY: return "Num *";
    case VK_ADD: return "Num +";
    case VK_SUBTRACT: return "Num -";
    case VK_DECIMAL: return "Num .";
    case VK_DIVIDE: return "Num /";
    default: break;
    }
    // Punctuation and the rest: the name Windows gives the key on this keyboard layout.
    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    char name[64];
    if (scan && GetKeyNameTextA(static_cast<LONG>(scan << 16), name, sizeof(name)) > 0) return name;
    return "Key " + std::to_string(vk);
}

// What else opens on a key while the menu is closed (from ViceHook's README), for the Open menu key.
const char* alsoUsedBy(DWORD vk) {
    if (vk >= VK_F1 && vk <= VK_F3) return "VIctory (another Xbox layer)";
    if (vk == VK_F4) return "ViceMenu";
    if (vk >= VK_F5 && vk <= VK_F10) return "larp / VODKA";
    if (vk == VK_F11) return "the Garage mod";
    if (vk == VK_F12) return "ViceHook's templates";
    return nullptr;
}

std::string narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s += (c < 128) ? static_cast<char>(c) : '?';
    return s;
}

std::string trim(std::string s) {
    auto sp = [](unsigned char c) { return std::isspace(c) != 0; };
    s.erase(s.begin(), std::find_if_not(s.begin(), s.end(), sp));
    s.erase(std::find_if_not(s.rbegin(), s.rend(), sp).base(), s.end());
    return s;
}

// The lines of an ini SECTION ([my_list], [recent]): model names, written "name=" (a bare "name" line works too).
// FALSE when the section is too big to read whole, so it is never written back cut short.
bool readList(const wchar_t* section, std::vector<std::string>* out) {
    out->clear();
    std::vector<wchar_t> buf(32768);
    DWORD n;
    for (;;) {
        n = GetPrivateProfileSectionW(section, buf.data(), static_cast<DWORD>(buf.size()), g_iniPath.c_str());
        if (n < buf.size() - 2) break;  // size - 2 means it did not fit
        if (buf.size() >= (1u << 22)) return false;
        buf.resize(buf.size() * 2);
    }
    for (DWORD i = 0; i < n;) {
        std::wstring line(buf.data() + i);
        i += static_cast<DWORD>(line.size()) + 1;
        std::string s = narrow(line);
        s = trim(s.substr(0, s.find('=')));
        if (!s.empty() && s[0] != ';' && s[0] != '#') out->push_back(s);
    }
    return true;
}
bool readMyList(std::vector<std::string>* out) { return readList(L"my_list", out); }

bool writeList(const wchar_t* section, const std::vector<std::string>& list) {
    std::wstring text;
    for (const std::string& s : list) text += std::wstring(s.begin(), s.end()) + L"=" + L'\0';
    text += L'\0';
    return WritePrivateProfileSectionW(section, text.c_str(), g_iniPath.c_str()) != FALSE;
}

// [recent]: the last characters swapped to, newest first.
constexpr size_t kRecentMax = 15;
void addRecent(const std::string& name) {
    std::vector<std::string> list;
    if (!readList(L"recent", &list)) return;
    list.erase(std::remove(list.begin(), list.end(), name), list.end());
    list.insert(list.begin(), name);
    if (list.size() > kRecentMax) list.resize(kRecentMax);
    writeList(L"recent", list);
}

enum class AddResult { Added, Duplicate, Failed };

AddResult addToMyList(const std::string& name) {
    std::vector<std::string> list;
    if (!readMyList(&list)) return AddResult::Failed;
    if (std::find(list.begin(), list.end(), name) != list.end()) return AddResult::Duplicate;
    list.push_back(name);
    return writeList(L"my_list", list) ? AddResult::Added : AddResult::Failed;
}

// ---- Model names ---------------------------------------------------------------------------------------------

const PedModel* findModel(uint64_t key) {
    for (const PedGroup& g : kPedGroups)
        for (int i = 0; i < g.count; i++)
            if (g.models[i].key == key) return &g.models[i];
    return nullptr;
}

// The readable label of a model name ("player_story000_01" -> "Jason"), or the name itself when it has none.
std::string labelOf(const std::string& name) {
    const PedModel* m = findModel(modelkey::of(name));
    return m ? m->label : name;
}

// The new characters of this start. The loader only runs before the game does, so reading its list once is enough.
std::vector<custom::Loaded> g_characters;

const custom::Loaded* findCharacter(uint64_t key) {
    for (const custom::Loaded& c : g_characters)
        if (c.key == key) return &c;
    return nullptr;
}

// What the menu calls the character with this model key, or "" when nobody knows it.
std::string nameOf(uint64_t key) {
    if (const PedModel* m = findModel(key)) return m->label;
    const custom::Loaded* c = findCharacter(key);
    return c ? c->name : "";
}

// ---- Menu ----------------------------------------------------------------------------------------------------

struct Item {
    std::string label;
    std::function<void()> action;  // none: an info line
    int link = -1;                 // a page to open (after the action, when it has both)
    std::string detail;            // shown at the bottom while selected: the model name
    std::string value;             // right-aligned, grey: a setting's current value
    std::string button;            // right-aligned, accent color: "Edit..."
    std::string chip;              // at the right: the colors of the theme with this id
    uint64_t model = 0;            // a character: its model key, for the preview
    std::string stage;             // no model: what the preview stage says instead
    bool head = false;             // a heading over the items below it
    bool search = false;           // drawn with a magnifier: opens the search
};
struct Page {
    std::string title;
    std::vector<Item> items;
    int sel = 0;
    std::function<void(Page&)> build;  // fills items when the page is shown and after each change
};

std::vector<Page> g_pages;  // 0 is the main page
std::vector<int> g_stack;   // open pages, top last; empty = menu closed
// How far Page Up and Page Down go: about what is in sight.
int rows() { return g_fullscreen ? 14 : 9; }
Item heading(const char* label) {
    Item it{label, nullptr};
    it.head = true;
    return it;
}

int addPage(Page p) {
    g_pages.push_back(std::move(p));
    return static_cast<int>(g_pages.size()) - 1;
}

bool selectable(const Item& it) { return it.action || it.link >= 0; }

// Moves the selection BY rows, onto the nearest item that can be picked (info lines are skipped).
void moveSel(Page& p, int by) {
    const int n = static_cast<int>(p.items.size());
    if (n == 0) return;
    const int dir = by > 0 ? 1 : -1;
    const int s = std::clamp(p.sel + by, 0, n - 1);
    int t = s;
    while (t >= 0 && t < n && !selectable(p.items[t])) t += dir;
    if (t < 0 || t >= n)
        for (t = s; t >= 0 && t < n && !selectable(p.items[t]);) t -= dir;
    if (t < 0 || t >= n) return;  // nothing to pick on this page
    p.sel = t;
}

// Refills a page that changes (the main page, My list, the settings pages), keeping the selection in range.
void rebuild(int index) {
    Page& p = g_pages[index];
    if (!p.build) return;
    p.items.clear();
    p.build(p);
    const int n = static_cast<int>(p.items.size());
    p.sel = std::clamp(p.sel, 0, std::max(0, n - 1));
    if (n > 0 && !selectable(p.items[p.sel])) moveSel(p, 1);
}

void openPage(int index) {
    rebuild(index);
    g_stack.push_back(index);
    Page& p = g_pages[index];
    if (!p.items.empty() && !selectable(p.items[p.sel])) moveSel(p, 1);
}

// A character to become: shown by its label, with the model name at the bottom of the menu.
Item changeItem(const std::string& label, const std::string& name, uint64_t key) {
    Item it{label, [label, name, key] {
                if (swap::changeTo(key, label.c_str())) addRecent(name), g_picked = true;
            }, -1, name};
    it.model = key;
    return it;
}

int g_searchPage = -1;
int g_firstGroupPage = -1, g_myListPage = -1, g_recentPage = -1, g_customPage = -1, g_characterPage = -1, g_settingsPage = -1;
int g_movementPage = -1, g_speedPage = -1, g_jumpPage = -1;
int g_placesPage = -1, g_pickPage = -1, g_pickFor = 0;  // Jason and Lucia; whose pick is being chosen
int g_locationPage = -1, g_colorPage = -1, g_keybindsPage = -1;

// Settings -> Keybinds: the action waiting for its new key (-1: none), and why the last key was refused.
int g_capture = -1;
std::string g_captureMsg;

void buildMyList(Page& p) {
    std::vector<std::string> list;
    if (!readMyList(&list)) p.items.push_back({"[my_list] in VicePeds.ini is too big to read", nullptr});
    for (const std::string& name : list) p.items.push_back(changeItem(labelOf(name), name, modelkey::of(name)));
    if (p.items.empty()) p.items.push_back({"Empty: add characters from the main page or VicePeds.ini", nullptr});
}

void buildRecent(Page& p) {
    std::vector<std::string> list;
    readList(L"recent", &list);
    for (const std::string& name : list) p.items.push_back(changeItem(labelOf(name), name, modelkey::of(name)));
    if (p.items.empty()) p.items.push_back({"Nobody yet: the characters you become show up here", nullptr});
}

// A random character from every group but the story characters (not all of those load: see their page).
void surpriseMe() {
    std::vector<const PedModel*> pool;
    for (const PedGroup& g : kPedGroups)
        if (strcmp(g.title, "Story characters") != 0)
            for (int i = 0; i < g.count; i++) pool.push_back(&g.models[i]);
    if (pool.empty()) return;
    static unsigned seed = static_cast<unsigned>(GetTickCount64());
    seed = seed * 1103515245u + 12345u;
    const PedModel* m = pool[(seed >> 8) % pool.size()];
    if (m->key == swap::currentModelKey()) m = pool[((seed >> 8) + 1) % pool.size()];
    if (swap::changeTo(m->key, m->label)) addRecent(m->name), g_picked = true;
}
void backHome() {
    if (swap::backToOwn()) g_picked = true, places::holdOff();
}

custom::Loaded g_character{};  // whose page is open

// One new character: become them, or have them stand in front of you.
void buildCharacter(Page& p) {
    const custom::Loaded c = g_character;
    p.title = c.name;
    const bool me = swap::currentModelKey() == c.key;
    Item play{"Play as " + c.name, [c] {
        if (swap::changeTo(c.key, c.name.c_str())) g_picked = true;
    }};
    play.value = me ? "You now" : "";
    play.detail = "Save first: missions expect your own character";
    play.model = c.key;
    p.items.push_back(std::move(play));
    Item put{"Put in front of me", [c] { people::spawn(c.key, c.name.c_str(), c.height); }};
    put.detail = "Puts " + c.name + " in front of you";
    put.model = c.key;
    p.items.push_back(std::move(put));
    if (swap::isChanged()) p.items.push_back({"Back to my own character", [] { backHome(); }});
    if (const int out = people::count()) p.items.push_back({"Remove the ones I put here (" + std::to_string(out) + ")", [] { people::removeAll(); }});
}

// mods\\Custom Characters: who was loaded at this start, and the other files there. Read again each time it is shown.
void buildCustom(Page& p) {
    const custom::Start now = custom::start();
    for (const custom::Loaded& c : now.loaded) {
        Item it{c.name, [c] { g_character = c, g_pages[g_characterPage].sel = 0; }, g_characterPage};
        char tall[24];
        snprintf(tall, sizeof(tall), "%.2f m", c.height);
        it.detail = "Play as " + c.name + ", or put them in front of you";
        it.value = swap::currentModelKey() == c.key ? "You now" : c.height > 0 ? tall : "";
        it.model = c.key;
        p.items.push_back(std::move(it));
    }
    if (swap::isChanged()) p.items.push_back({"Back to my own character", [] { backHome(); }});
    if (const int out = people::count()) p.items.push_back({"Remove the ones I put here (" + std::to_string(out) + ")", [] { people::removeAll(); }});
    for (const std::string& file : now.added) p.items.push_back({"After a restart: " + file, nullptr});
    for (const custom::LeftOut& c : now.leftOut) {
        if (!c.file.empty()) p.items.push_back({"Left out: " + c.file, nullptr, -1, c.why});
        else p.items.push_back({"Nothing was loaded", nullptr, -1, c.why});
    }
    if (now.loaded.empty() && now.added.empty() && now.leftOut.empty()) {
        p.items.push_back({now.loader ? "Empty: put .character files from the importer in" : "The character loader isn't installed", nullptr});
        if (now.loader) p.items.push_back({"mods\\Custom Characters", nullptr});
    }
    if (now.loader) {
        Item it{"Load characters when the game starts", [] {
                    const bool on = !custom::loadsAtStart();
                    if (!custom::setLoadsAtStart(on)) return notifyf("Couldn't change it (error %lu)", GetLastError());
                    notifyf(on ? "The next start loads your characters" : "The next start leaves your characters out");
                }};
        it.value = custom::loadsAtStart() ? "On" : "Off";
        it.detail = "Takes effect at the next start of the game";
        p.items.push_back(std::move(it));
    }
    for (const custom::Character& c : custom::scan(true)) {  // .glb files: the importer turns them into .character files
        Item it{c.label, [label = c.label] { notifyf("%s is a .glb: open it in the importer and save it as a new character", label.c_str()); }};
        it.detail = c.file;
        it.value = c.fitted ? "Not saved as a character" : "Not fitted";
        it.stage = "Open it in the importer first";
        p.items.push_back(std::move(it));
    }
}

// ---- Jason and Lucia: a character of your own for each (places.h) ----
// The name of who is set for WHO, "" for the game's own, and "(not loaded)" when the file wasn't loaded at this start.
std::string pickName(int who, const custom::Start& now) {
    const std::string file = custom::place(who);
    std::string name;
    for (const custom::Loaded& c : now.loaded)
        if (c.file == file) name = c.name;
    if (name.empty() && !file.empty()) name = file.substr(0, file.rfind('.'));
    if (file.empty()) name = std::string("Normal ") + places::name(who);
    // in the game's files only from the next start: until then the right-away change stands in
    if (custom::builtAtStart(who) != file) name += " (next start)";
    return name;
}

void buildPlaces(Page& p) {
    const custom::Start now = custom::start();
    for (int who = 0; who < 2; who++) {
        const std::string pick = pickName(who, now);
        Item it{places::name(who), [who] { g_pickFor = who, g_pages[g_pickPage].sel = 0; }, g_pickPage};
        it.value = pick;
        it.detail = std::string("Choose who ") + places::name(who) + " is";
        p.items.push_back(std::move(it));
    }
    const std::string doing = custom::placesStatus();
    if (!doing.empty()) {
        p.items.push_back(heading("Now"));
        p.items.push_back({doing, nullptr, -1, doing});
    }
    p.items.push_back(heading("How it works"));
    p.items.push_back({"VicePeds builds your picks into the game while you play", nullptr});
    p.items.push_back({"From the next start the game itself draws them: switching,", nullptr});
    p.items.push_back({"missions, your partner and cutscenes", nullptr});
    p.items.push_back({"Until then you become them for a moment instead", nullptr});
    if (!custom::canBuildPlaces()) p.items.push_back({"Open the importer once so VicePeds can build them in", nullptr});
}

void setPick(int who, const custom::Loaded* c) {
    const std::string old = custom::place(who);
    if (!custom::setPlace(who, c ? c->file : std::string())) return notifyf("Couldn't save it (error %lu)", GetLastError());
    places::changed(who);
    // Normal again while you are the old pick as that lead: back to the game's own
    if (!c && swap::isChanged() && places::whoOf(lead::noted()) == who) {
        for (const custom::Loaded& l : custom::start().loaded)
            if (l.file == old && swap::currentModelKey() == l.key) backHome();
    }
    if (c && !c->source)
        notifyf("%s was saved with an older importer: open it in the importer and Save as new character again to build it in", c->name.c_str());
    const bool building = custom::builtAtStart(who) != custom::place(who) && custom::buildPlaces();
    if (c) notifyf(building ? "%s is now %s: building it in for the next start" : "%s is now %s", places::name(who), c->name.c_str());
    else notifyf(building ? "%s will be the game's own again from the next start" : "%s is the game's own again", places::name(who));
}

void buildPick(Page& p) {
    const int who = g_pickFor;
    const bool female = who == 1;
    p.title = std::string(places::name(who)) + " as...";
    const std::string set = custom::place(who);
    Item normal{std::string("Normal ") + places::name(who), [who] { setPick(who, nullptr); }};
    normal.value = set.empty() ? "Set" : "";
    normal.stage = std::string("The game's own ") + places::name(who);
    p.items.push_back(std::move(normal));
    p.items.push_back(heading(female ? "Your female characters" : "Your male characters"));
    int shown = 0;
    for (const custom::Loaded& c : custom::start().loaded) {
        if (c.female != female) continue;
        Item it{c.name, [who, c] { setPick(who, &c); }};
        it.value = c.file == set ? "Set" : c.source ? "" : "Save again";
        it.detail = c.source ? std::string("Be ") + c.name + " whenever you are " + places::name(who)
                             : std::string("Saved with an older importer: only right away, not built in. Save ") + c.name +
                                   " again in the importer";
        it.model = c.key;
        p.items.push_back(std::move(it));
        shown++;
    }
    if (!shown) {
        p.items.push_back({female ? "None yet: in the importer, set Game skeleton to female" : "None yet: save a character with the importer", nullptr});
        p.items.push_back({female ? "and Save as new character" : "(Game skeleton: male)", nullptr});
    }
}

// ---- Search: every character, by name, misspellings and all (see search.h) ----
struct Findable {
    std::string label, name, group;
    uint64_t key;
    int custom;  // into g_characters, or -1: one of the game's
};
std::vector<Findable> g_findable;
std::unique_ptr<search::Index> g_index;
std::string g_query;
std::atomic<bool> g_searching{false};  // the search page is in front: Backspace repeats (read by onKey)

void indexCharacters() {
    std::vector<search::Entry> entries;
    const auto add = [&](const std::string& label, const std::string& name, const char* group, uint64_t key, int custom, int rank) {
        for (const Findable& f : g_findable)
            if (f.key == key) return;  // in two groups: once, in the first
        g_findable.push_back({label, name, group, key, custom});
        entries.push_back({label, name, rank});
    };
    for (int i = 0; i < static_cast<int>(g_characters.size()); i++)
        add(g_characters[i].name, "", "Custom", g_characters[i].key, i, 0);
    for (int g = kPedGroupCount - 1; g >= 0; g--)  // the leads and story characters first, as on the main page
        for (int i = 0; i < kPedGroups[g].count; i++) {
            const PedModel& m = kPedGroups[g].models[i];
            add(m.label, m.name, kPedGroups[g].title, m.key, -1, strcmp(kPedGroups[g].title, "Leads") == 0 ? 0 : 1);
        }
    g_index = std::make_unique<search::Index>(entries);
}

void buildSearch(Page& p) {
    if (g_query.empty()) {
        p.items.push_back({"Type a name. Misspellings are fine.", nullptr});
        p.items.push_back({"Searches all " + std::to_string(g_findable.size()) + " characters", nullptr});
        return;
    }
    const std::vector<search::Hit> hits = g_index ? g_index->find(g_query, 60) : std::vector<search::Hit>{};
    if (hits.empty()) p.items.push_back({"Nobody has a name like \"" + g_query + "\"", nullptr});
    bool guessing = false;
    for (const search::Hit& h : hits) {
        if (h.close && !guessing) {
            p.items.push_back(heading(hits.front().close ? "Did you mean" : "Close to that"));
            guessing = true;
        }
        const Findable& f = g_findable[static_cast<size_t>(h.index)];
        Item it;
        if (f.custom >= 0) {
            const custom::Loaded c = g_characters[static_cast<size_t>(f.custom)];
            it = {c.name, [c] { g_character = c, g_pages[g_characterPage].sel = 0; }, g_characterPage};
            it.detail = "Play as " + c.name + ", or put them in front of you";
            it.model = c.key;
        } else {
            it = changeItem(f.label, f.name, f.key);
        }
        it.value = swap::currentModelKey() == f.key ? "You now" : f.group;
        p.items.push_back(std::move(it));
    }
}

// The text a key types into the search, or 0: letters, digits, space and a few marks (the match ignores marks).
char typedChar(DWORD key) {
    if (key >= 'A' && key <= 'Z') return static_cast<char>(key - 'A' + 'a');
    if (key >= '0' && key <= '9') return static_cast<char>(key);
    if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) return static_cast<char>('0' + (key - VK_NUMPAD0));
    switch (key) {
    case VK_SPACE: return ' ';
    case VK_OEM_MINUS: case VK_SUBTRACT: return '-';
    case VK_OEM_7: return '\'';
    case VK_OEM_PERIOD: return '.';
    default: return 0;
    }
}

std::string movementValue() {
    const bool changed = movement::speed || movement::jump;
    return changed ? "Changed" : "Normal";
}

void buildMain(Page& p) {
    {
        Item find{"Search characters", [] { g_query.clear(); }, g_searchPage, "", "Type a name"};
        find.search = true;
        p.items.push_back(std::move(find));
    }
    if (!swap::available()) p.items.push_back({"This game build has no CHANGE_PLAYER_PED: swapping is off", nullptr});
    p.items.push_back({"Back to my own character", [] { backHome(); }});
    p.items.push_back({"Save to My list", [] {
                           const PedModel* m = findModel(swap::currentModelKey());
                           if (const custom::Loaded* c = findCharacter(swap::currentModelKey()))
                               return notifyf("%s is always on the Custom Characters page", c->name.c_str());
                           if (!m) return notifyf("This model has no known name");
                           switch (addToMyList(m->name)) {
                           case AddResult::Added: notifyf("Added %s to My list", m->label); break;
                           case AddResult::Duplicate: notifyf("%s is already in My list", m->label); break;
                           case AddResult::Failed:
                               notifyf("Could not write VicePeds.ini (error %lu)", GetLastError());
                               break;
                           }
                       }});
    p.items.push_back({"Surprise me", [] { surpriseMe(); }});
    p.items.push_back({"Recent", nullptr, g_recentPage});
    p.items.push_back({"My list", nullptr, g_myListPage});
    p.items.push_back({"Custom Characters", nullptr, g_customPage, "", std::to_string(custom::start().loaded.size())});
    p.items.push_back({"Jason and Lucia", nullptr, g_placesPage, "Choose who Jason and Lucia are"});
    p.items.push_back(heading("All characters"));
    // Leads and story characters first: they are the ones people look for.
    for (int i = kPedGroupCount - 1; i >= 0; i--) {
        p.items.push_back({kPedGroups[i].title, nullptr, g_firstGroupPage + i, "", std::to_string(kPedGroups[i].count)});
    }
    p.items.push_back(heading("Options"));
    p.items.push_back({"Movement", nullptr, g_movementPage, "", movementValue()});
    p.items.push_back({"Settings", nullptr, g_settingsPage});
}

void buildSettings(Page& p) {
    p.items.push_back({"Menu style", [] {
                           g_fullscreen = !g_fullscreen;
                           saveValue(L"menu", L"style", g_fullscreen ? L"fullscreen" : L"window");
                       },
                       -1, "", g_fullscreen ? "Fullscreen" : "Window"});
    p.items.push_back({"Menu location", nullptr, g_locationPage, "",
                       kLocations[g_location].label});
    {
        Item color{"Color", nullptr, g_colorPage, "", kThemes[g_theme].label};
        color.chip = narrow(kThemes[g_theme].id);
        p.items.push_back(std::move(color));
    }
    p.items.push_back({"Keybinds", nullptr, g_keybindsPage, "", keyName(bound(kBindMenu)) + " opens the menu"});
    p.items.push_back({"Character preview", [] {
                           g_previewOn = !g_previewOn;
                           saveValue(L"menu", L"preview", g_previewOn ? L"1" : L"0");
                       },
                       -1, "", g_previewOn ? "On" : "Off"});
    p.items.push_back({"Animations", [] {
                           g_animate = !g_animate;
                           saveValue(L"menu", L"animate", g_animate ? L"1" : L"0");
                       },
                       -1, "", g_animate ? "On" : "Off"});
    p.items.push_back({"Close after picking", [] {
                           g_closeOnPick = !g_closeOnPick;
                           saveValue(L"menu", L"close_on_pick", g_closeOnPick ? L"1" : L"0");
                       },
                       -1, "", g_closeOnPick ? "On" : "Off"});
    p.items.push_back({"Use the mouse", [] {
                           g_mouseOn = !g_mouseOn;
                           saveValue(L"menu", L"mouse", g_mouseOn ? L"1" : L"0");
                       },
                       -1, "", g_mouseOn ? "On" : "Off"});
    p.items.push_back({"Hide me during preview", [] {
                           g_hideMe = !g_hideMe;
                           preview::setHidePlayer(g_hideMe);
                           saveValue(L"menu", L"hide_player", g_hideMe ? L"1" : L"0");
                       },
                       -1, "", g_hideMe ? "On" : "Off"});
    p.items.push_back({"Message when you load in", [] {
                           g_welcome = !g_welcome;
                           saveValue(L"menu", L"welcome", g_welcome ? L"1" : L"0");
                       },
                       -1, "", g_welcome ? "On" : "Off"});
    p.items.push_back(heading("Custom characters"));
    p.items.push_back({"Fit the camera to my size", [] {
                           g_adjustCamera = !g_adjustCamera;
                           saveValue(L"menu", L"custom_camera", g_adjustCamera ? L"1" : L"0");
                           if (g_adjustCamera) follow::describe();
                       },
                       -1, "", g_adjustCamera ? "On" : "Off"});
    p.items.push_back({"Camera distance", [] {
                           constexpr int steps[] = {100, 125, 150, 200, 50, 75};  // percent, in the order Enter walks them
                           int next = 0;
                           for (int i = 0; i < 6; i++)
                               if (std::fabs(follow::zoom * 100 - steps[i]) < 1) next = (i + 1) % 6;
                           follow::zoom = steps[next] / 100.f;
                           saveValue(L"menu", L"camera_distance", std::to_wstring(steps[next]));
                           if (!g_adjustCamera) notifyf("Camera distance works while camera adjustment is on");
                       },
                       -1, "", std::to_string(std::lround(follow::zoom * 100)) + "%"});
    {
        const jiggle::Stats js = jiggle::stats();
        std::string physDesc = "Unlimited ViceCloth (Bone Cloth, Mesh Cloth) and Spring Bone physics";
        if (js.totalSimulated > 0 || js.meshClothNodesActive > 0) {
            char sbuf[160];
            std::snprintf(sbuf, sizeof(sbuf),
                          "Active: %d/%d slots (%d cloth groups, %d mesh nodes, %d spring bones)",
                          js.activeSubmitted, js.totalSimulated,
                          js.clothComponentsActive, js.meshClothNodesActive, js.springBonesActive);
            physDesc = sbuf;
        }
        p.items.push_back({"Cloth & Spring physics", [] {
                               if (!jiggle::available()) return notifyf("Update ViceHook.dll for bone physics support");
                               const int next = (jiggle::mode() + 1) % 4;
                               jiggle::setMode(next);
                               saveValue(L"menu", L"jiggle", std::to_wstring(next));
                           },
                           -1, physDesc,
                           jiggle::available() ? jiggle::modeLabel(jiggle::mode()) : "Needs newer ViceHook"});
    }
    p.items.push_back({"Physics stiffness", [] {
                           const int next = (jiggle::stiffnessLevel() + 1) % 4;
                           jiggle::setStiffnessLevel(next);
                           saveValue(L"menu", L"jiggle_stiff", std::to_wstring(next));
                       },
                       -1, "Restoring tension multiplier for Bone Cloth, Mesh Cloth, and Spring Bones",
                       jiggle::stiffnessLabel(jiggle::stiffnessLevel())});
    p.items.push_back({"Physics damping", [] {
                           const int next = (jiggle::dampingLevel() + 1) % 4;
                           jiggle::setDampingLevel(next);
                           saveValue(L"menu", L"jiggle_damp", std::to_wstring(next));
                       },
                       -1, "Motion decay and settling speed for cloth and spring bones",
                       jiggle::dampingLabel(jiggle::dampingLevel())});
    p.items.push_back({"Physics wind / airflow", [] {
                           const int next = (jiggle::windLevel() + 1) % 4;
                           jiggle::setWindLevel(next);
                           saveValue(L"menu", L"jiggle_wind", std::to_wstring(next));
                       },
                       -1, "Ambient breeze and sprinting airflow drag on hair and cloth",
                       jiggle::windLabel(jiggle::windLevel())});
    p.items.push_back({"Physics colliders & constraints", [] {
                           const int next = (jiggle::jointsMode() + 1) % 3;
                           jiggle::setJointsMode(next);
                           saveValue(L"menu", L"jiggle_joints", std::to_wstring(next));
                       },
                       -1, "VicePhysics joint angle limits, tapered body colliders, and cloth constraints",
                       jiggle::jointsModeLabel(jiggle::jointsMode())});
    {
        static const char* kFaceModes[] = {"Off", "Player", "Player & NPCs"};
        p.items.push_back({"Facial animation", [] {
                               if (!jiggle::available()) return notifyf("Update ViceHook.dll for facial bone support");
                               const int next = (facial::mode() + 1) % 3;
                               facial::setMode(next);
                               saveValue(L"menu", L"facial", std::to_wstring(next));
                           },
                           -1, "ARKit 52 FACS lip-sync, blinking, eye gaze, and cutscene expressions",
                           jiggle::available() ? kFaceModes[std::clamp(facial::mode(), 0, 2)] : "Needs newer ViceHook"});
        p.items.push_back({"Facial expression", [] {
                               const int next = (static_cast<int>(facial::moodOverride()) + 1) % 8;
                               facial::setMoodOverride(static_cast<facial::Mood>(next));
                           },
                           -1, "Test or lock an ARKit FACS facial expression on the player",
                           facial::moodName(facial::moodOverride())});
    }
    p.items.push_back({"Hand & Foot IK", [] {
                           const int next = (ik::mode() + 1) % 3;
                           ik::setMode(next);
                           saveValue(L"menu", L"ik_mode", std::to_wstring(next));
                       },
                       -1, "Natural weapon grip, object handling, and terrain/stair foot planting",
                       ik::modeLabel(ik::mode())});
    p.items.push_back({"First-Person camera", [] {
                           const int next = (firstperson::mode() + 1) % 3;
                           firstperson::setMode(next);
                           saveValue(L"menu", L"fp_mode", std::to_wstring(next));
                       },
                       -1, "Hides head & tagged parts in First Person while keeping shadows and mirrors",
                       firstperson::modeLabel(firstperson::mode())});
    p.items.push_back({"First-Person near clip", [] {
                           const int next = (firstperson::nearClipLevel() + 1) % 4;
                           firstperson::setNearClipLevel(next);
                           saveValue(L"menu", L"fp_clip", std::to_wstring(next));
                       },
                       -1, "Near-plane guard distance for legacy single-carrier models in First Person",
                       firstperson::nearClipLabel(firstperson::nearClipLevel())});
    p.items.push_back({"Cel shading (Toon / Anime)", [] {
                           if (!cel_bridge::connected()) return notifyf("REQUIRED: Install ViceCel.asi in mods\\ before launching GTA VI");
                           const int next = (cel_bridge::preset() + 1) % 6;
                           cel_bridge::setPreset(next);
                           saveValue(L"menu", L"cel_preset", std::to_wstring(next));
                       },
                       -1, "ViceCel (" + cel_bridge::statusSummary() + ") — Ctrl+F11 cycles",
                       cel_bridge::connected() ? cel_bridge::presetLabel(cel_bridge::preset()) : "MISSING ViceCel.asi"});
    p.items.push_back({"Skin subsurface scattering", [] {
                           if (!cel_bridge::connected()) return notifyf("REQUIRED: Install ViceCel.asi in mods\\ before launching GTA VI");
                           const int next = (cel_bridge::sssLevel() + 1) % 4;
                           cel_bridge::setSssLevel(next);
                           saveValue(L"menu", L"cel_sss", std::to_wstring(next));
                       },
                       -1, "Warm hemoglobin scatter across custom character skin",
                       cel_bridge::connected() ? cel_bridge::sssLabel(cel_bridge::sssLevel()) : "Needs ViceCel.asi"});
    p.items.push_back({"Anime ink outlines", [] {
                           if (!cel_bridge::connected()) return notifyf("REQUIRED: Install ViceCel.asi in mods\\ before launching GTA VI");
                           const int next = (cel_bridge::outlineLevel() + 1) % 4;
                           cel_bridge::setOutlineLevel(next);
                           saveValue(L"menu", L"cel_outline", std::to_wstring(next));
                       },
                       -1, "Sobel cel-shading edge outline weight in ViceCel Core",
                       cel_bridge::connected() ? cel_bridge::outlineLabel(cel_bridge::outlineLevel()) : "Needs ViceCel.asi"});
    p.items.push_back({"Emissive glow & bloom", [] {
                           if (!cel_bridge::connected()) return notifyf("REQUIRED: Install ViceCel.asi in mods\\ before launching GTA VI");
                           const int next = (cel_bridge::emissiveLevel() + 1) % 4;
                           cel_bridge::setEmissiveLevel(next);
                           saveValue(L"menu", L"cel_emissive", std::to_wstring(next));
                       },
                       -1, "Custom material emissive intensity & HDR bloom",
                       cel_bridge::connected() ? cel_bridge::emissiveLabel(cel_bridge::emissiveLevel()) : "Needs ViceCel.asi"});
    p.items.push_back({"Reload .character configs & shaders", [] {
                           char_config::reload();
                           const int n = cel_bridge::reloadProfiles();
                           jiggle::reload();
                           facial::reload();
                           firstperson::reload();
                           ik::reload();
                           notifyf("Reloaded %d material(s), physics, rig, facial, FP & IK (%s)",
                                   n, char_config::statusSummary().c_str());
                       },
                       -1, "Materials Loader (" + char_config::statusSummary() + ") — reloads .character, shader & LUT",
                       "Reload"});
    p.items.push_back(heading("For testing the mod"));
    p.items.push_back({"Clearance diagnostic", [] {
                           if (!g_adjustCamera) return notifyf("Enable camera adjustment first");
                           clearance::start();
                       }, -1, "", "Start / stop"});
    {
        // For the model writer: which kits (clothes, body skin, teeth) the player's inventory holds. Reads only.
        Item it{"Outfit probe", [] { probe::request(); }, -1, "",
                probe::running() ? "Running" : ""};
        it.button = probe::running() ? "" : "Run";
        it.stage = "Lists the kits your character holds into mods\\VicePeds-probe.txt";
        p.items.push_back(std::move(it));
    }
}

// ---- Movement: walk and run speed, jump height, staying upright ----
std::string optionValue(const movement::Option& o, bool forJump) {
    if (o.times > 0) return o.label;
    return std::string(o.label) + " (" + movement::matchText(forJump, follow::modelHeight()) + ")";
}

void buildMovement(Page& p) {
    p.items.push_back({"Walk and run speed", nullptr, g_speedPage, "", optionValue(movement::kSpeeds[movement::speed], false)});
    p.items.push_back({"Jump height", nullptr, g_jumpPage, "", optionValue(movement::kJumps[movement::jump], true)});
    const char* kinds[] = {"Off", "With the custom camera", "Always"};
    p.items.push_back({"Stay on my feet", [] {
                           movement::upright = static_cast<movement::Upright>((int(movement::upright) + 1) % 3);
                           saveValue(L"movement", L"upright", std::to_wstring(int(movement::upright)));
                       },
                       -1, "", kinds[int(movement::upright)]});
    p.items.push_back({"Back to normal", [] {
                           movement::speed = movement::jump = 0;
                           movement::upright = movement::Upright::WithCamera;
                           for (const wchar_t* key : {L"speed", L"jump", L"upright"}) WritePrivateProfileStringW(L"movement", key, nullptr, g_iniPath.c_str());
                           notifyf("Speed and jumping are back to normal");
                       }});
}

void buildOptions(Page& p, const movement::Option* list, int count, int* chosen, const wchar_t* key, bool forJump) {
    for (int i = 0; i < count; i++)
        p.items.push_back({optionValue(list[i], forJump), [=] {
                               *chosen = i;
                               // By its number, so adding to the list later doesn't change what was chosen.
                               wchar_t times[24];
                               swprintf_s(times, L"%g", list[i].times);
                               saveValue(L"movement", key, times);
                               if (list[i].times <= 0 && follow::modelHeight() <= 0)
                                   notifyf("Match my size starts when you play as a custom character");
                           }, -1, "", i == *chosen ? "Current" : ""});
}
void buildSpeed(Page& p) { buildOptions(p, movement::kSpeeds, movement::kSpeedCount, &movement::speed, L"speed", false); }
void buildJump(Page& p) { buildOptions(p, movement::kJumps, movement::kJumpCount, &movement::jump, L"jump", true); }

void loadMovement() {
    const auto pick = [](const wchar_t* key, const movement::Option* list, int count) {
        wchar_t value[24];
        GetPrivateProfileStringW(L"movement", key, L"1", value, 24, g_iniPath.c_str());
        const double times = _wtof(value);
        for (int i = 0; i < count; i++)
            if (std::fabs(list[i].times - times) < 0.001) return i;
        return 0;
    };
    movement::speed = pick(L"speed", movement::kSpeeds, movement::kSpeedCount);
    movement::jump = pick(L"jump", movement::kJumps, movement::kJumpCount);
    const UINT kind = GetPrivateProfileIntW(L"movement", L"upright", 1, g_iniPath.c_str());
    movement::upright = static_cast<movement::Upright>(kind <= 2 ? kind : 1);
}

void setLocation(int i) {
    g_location = i;
    saveValue(L"menu", L"location", kLocations[i].id);
}

void buildLocation(Page& p) {
    for (int i = 0; i < kLocationCount; i++)
        p.items.push_back({kLocations[i].label, [i] { setLocation(i); }, -1, "", i == g_location ? "Current" : ""});
    p.items.push_back({"Reset location", [] {
                           setLocation(0);
                           notifyf("Menu location is back to %s", kLocations[0].label);
                       }});
}

void setTheme(int i) {
    g_theme = i;
    saveValue(L"menu", L"color", kThemes[i].id);
}

void buildColor(Page& p) {
    for (int i = 0; i < kThemeCount; i++) {
        Item it{kThemes[i].label, [i] { setTheme(i); }, -1, "", i == g_theme ? "Current" : ""};
        it.chip = narrow(kThemes[i].id);
        p.items.push_back(std::move(it));
    }
    p.items.push_back({"Reset color", [] {
                           setTheme(0);
                           notifyf("Menu color is back to %s", kThemes[0].label);
                       }});
}

void buildKeybinds(Page& p) {
    for (int i = 0; i < kBindCount; i++) {
        Item it{g_binds[i].label, [i] {
                    g_capture = i;
                    g_captureMsg.clear();
                }};
        if (g_capture == i) {
            it.button = g_captureMsg.empty() ? "Press a key (Esc cancels)" : g_captureMsg;
        } else {
            it.value = keyName(g_binds[i].key);
            it.button = "Change";
        }
        p.items.push_back(std::move(it));
    }
    p.items.push_back({"Reset keybinds", [] {
                           for (Bind& b : g_binds) b.key = b.def;
                           saveBinds();
                           notifyf("Keybinds are back to the defaults: %s opens the menu",
                                   keyName(bound(kBindMenu)).c_str());
                       }});
    p.items.push_back({"Controller: d-pad moves, A selects, B goes back", nullptr});
}

void buildStaticPages() {
    g_pages.assign(1, Page{"Characters", {}, 0, buildMain});
    g_firstGroupPage = static_cast<int>(g_pages.size());
    for (const PedGroup& g : kPedGroups) {
        Page p{g.title, {}};
        // The cutscene characters were added in bulk from SixNG's list and not each tried in game.
        if (strcmp(g.title, "Story characters") == 0) {
            p.items.push_back({"Not all of these were tried: some may not work", nullptr});
        }
        for (int i = 0; i < g.count; i++)
            p.items.push_back(changeItem(g.models[i].label, g.models[i].name, g.models[i].key));
        addPage(std::move(p));
    }
    g_searchPage = addPage(Page{"Search", {}, 0, buildSearch});
    g_myListPage = addPage(Page{"My list", {}, 0, buildMyList});
    g_recentPage = addPage(Page{"Recent", {}, 0, buildRecent});
    g_customPage = addPage(Page{"Custom Characters", {}, 0, buildCustom});
    g_characterPage = addPage(Page{"Character", {}, 0, buildCharacter});
    g_placesPage = addPage(Page{"Jason and Lucia", {}, 0, buildPlaces});
    g_pickPage = addPage(Page{"Pick", {}, 0, buildPick});
    g_movementPage = addPage(Page{"Movement", {}, 0, buildMovement});
    g_speedPage = addPage(Page{"Walk and run speed", {}, 0, buildSpeed});
    g_jumpPage = addPage(Page{"Jump height", {}, 0, buildJump});
    g_settingsPage = addPage(Page{"Settings", {}, 0, buildSettings});
    g_locationPage = addPage(Page{"Menu location", {}, 0, buildLocation});
    g_colorPage = addPage(Page{"Color", {}, 0, buildColor});
    g_keybindsPage = addPage(Page{"Keybinds", {}, 0, buildKeybinds});
}

// The key pressed while an action waits for its new key (Settings -> Keybinds).
void captureKey(DWORD key) {
    if (key == VK_ESCAPE || key == VK_GAMEPAD_B) {
        g_capture = -1;
        g_captureMsg.clear();
        return;
    }
    if (const char* why = whyNotBindable(key)) {
        g_captureMsg = std::string(why) + ", try again";
        return;
    }
    for (int j = 0; j < kBindCount; j++)
        if (j != g_capture && g_binds[j].key == key) {
            g_captureMsg = std::string("Used by ") + g_binds[j].label + ", try again";
            return;
        }
    const int changed = g_capture;
    g_binds[changed].key = key;
    g_capture = -1;
    g_captureMsg.clear();
    saveBinds();
    if (changed == kBindMenu)
        if (const char* other = alsoUsedBy(key))
            notifyf("%s now opens the menu. It also opens %s", keyName(key).c_str(), other);
}

// Key presses arrive in onKey; the menu acts on them in the script loop, where natives may be called.
struct KeyPress {
    DWORD key;
    bool repeat;  // held down: only moving the selection repeats
};
KeyPress g_keys[32];
int g_keyCount;
bool g_dropQueued;  // an action ran (and waited frames): drop the keys pressed meanwhile, the menu wasn't shown
// Keys the menu took, kept from the game until they are released, even after the menu closes on them.
bool g_held[256];

bool isNavKey(DWORD key) {
    return key == bound(kBindUp) || key == bound(kBindDown) || key == bound(kBindPageUp) ||
           key == bound(kBindPageDown) || key == VK_GAMEPAD_DPAD_UP || key == VK_GAMEPAD_DPAD_DOWN || key == VK_HOME ||
           key == VK_END || (key == VK_BACK && g_searching);
}

void onKey(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDownBefore, BOOL isUpNow) {
    if (key < 256) {
        if (isUpNow) g_held[key] = false;
        else if (!g_stack.empty() || key == bound(kBindMenu)) g_held[key] = true;
    }
    if (isUpNow) return;
    // Repeats move the selection (held arrow keys); other keys only on the first press.
    if (wasDownBefore && !isNavKey(key)) return;
    if (g_keyCount < 32) g_keys[g_keyCount++] = {key, wasDownBefore != FALSE};
}

void keyboardTakesOver();
void handleKey(DWORD key, bool repeat) {
    keyboardTakesOver();
    if (g_capture >= 0 && !g_stack.empty()) {
        if (!repeat) captureKey(key);  // a key still held from before doesn't count
        rebuild(g_stack.back());
        return;
    }
    if (key == bound(kBindMenu)) {
        if (g_stack.empty()) openPage(0);
        else g_stack.clear();
        g_capture = -1;
        return;
    }
    if (g_stack.empty()) return;
    // The search: letters type into it, from any page; Backspace takes one off, Esc empties it, then goes back.
    const bool inSearch = g_stack.back() == g_searchPage;
    const auto searchChanged = [] {
        Page& s = g_pages[g_searchPage];
        s.sel = 0;
        rebuild(g_searchPage);  // onto the first result, past a heading
    };
    if (inSearch && (key == VK_BACK || key == VK_ESCAPE) && !g_query.empty()) {
        if (key == VK_BACK) g_query.pop_back();
        else g_query.clear();
        return searchChanged();
    }
    if (inSearch && key == VK_ESCAPE) {
        g_stack.pop_back();
        if (!g_stack.empty()) rebuild(g_stack.back());
        return;
    }
    if (const char c = typedChar(key)) {
        bool isBound = false;
        for (const Bind& b : g_binds) isBound = isBound || b.key == key;
        if (inSearch || (!isBound && c != ' ')) {
            if (!inSearch) {
                g_query.clear();
                openPage(g_searchPage);
            }
            if (g_query.size() < 40 && !(c == ' ' && (g_query.empty() || g_query.back() == ' '))) g_query += c;
            return searchChanged();
        }
    }
    Page& p = g_pages[g_stack.back()];
    if (key == bound(kBindUp) || key == VK_GAMEPAD_DPAD_UP) {
        moveSel(p, -1);
    } else if (key == bound(kBindDown) || key == VK_GAMEPAD_DPAD_DOWN) {
        moveSel(p, 1);
    } else if (key == bound(kBindPageUp)) {
        moveSel(p, -rows());
    } else if (key == bound(kBindPageDown)) {
        moveSel(p, rows());
    } else if (key == VK_HOME) {
        moveSel(p, -static_cast<int>(p.items.size()));
    } else if (key == VK_END) {
        moveSel(p, static_cast<int>(p.items.size()));
    } else if (key == bound(kBindBack) || key == VK_GAMEPAD_B) {
        g_stack.pop_back();
        if (!g_stack.empty()) rebuild(g_stack.back());
    } else if (key == bound(kBindSelect) || key == VK_GAMEPAD_A) {
        if (p.items.empty()) return;
        Item it = p.items[p.sel];  // a copy: the action may rebuild pages
        if (it.link >= 0) {
            if (it.action) it.action();
            openPage(it.link);
        } else if (it.action) {
            preview::pause();  // a swap spawns too: never two at once, and the player is shown again first
            g_picked = false;
            it.action();
            preview::resume();
            g_dropQueued = true;
            if (g_picked && g_closeOnPick) g_stack.clear();  // you are someone new: back to the game
            g_picked = false;
            if (!g_stack.empty()) rebuild(g_stack.back());
        }
    }
}

// The preview box's two lines: what it shows, or why it shows nothing.
const char* previewStatus(const Item* it) {
    if (it && !it->model && !it->stage.empty()) return it->stage.c_str();
    if (!it || !it->model) return "Highlight a character";
    switch (preview::state()) {
    case preview::State::Shown: return it->label.c_str();
    case preview::State::Refused: return "The game refused this one";
    default: return "Loading...";
    }
}

// Who the player is now, for the header. Cached: finding a model's label walks the whole list.
const char* whoNow() {
    static uint64_t lastKey = ~0ull;
    static std::string label;
    static ULONGLONG checked = 0;
    const ULONGLONG now = GetTickCount64();
    if (checked && now - checked < 500) return label.c_str();  // twice a second is enough for a header
    checked = now;
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return label.c_str();
    const uint64_t key = swap::currentModelKey();
    if (key != lastKey) {
        lastKey = key;
        label = nameOf(key);
    }
    return label.c_str();
}

// What an item does, said at the foot of the menu while it is selected (a character's model name, where it has one).
std::string helpOf(const Item& it) {
    static const std::pair<const char*, const char*> kHelp[] = {
        {"Back to my own character", "Turns you back into the character you were before the first swap."},
        {"Save to My list", "Keeps the character you are now, so they are quick to find again."},
        {"Surprise me", "Turns you into someone at random."},
        {"Recent", "The last characters you were."},
        {"My list", "The characters you saved."},
        {"Custom Characters", "New people of your own, made in the importer. Play as them, or have them stand with you."},
        {"Movement", "How fast you walk and run, how high you jump, and whether you can trip."},
        {"Settings", "The menu's look, its keys, and the camera."},
        {"Menu style", "Fullscreen, or a small window that leaves the game in view."},
        {"Menu location", "Where the menu stands when it is a window."},
        {"Color", "The color of the selection and the switches."},
        {"Keybinds", "Change any key the menu uses."},
        {"Character preview", "Shows the character you are on before you pick them."},
        {"Animations", "Lets the menu glide and fade. Off, every change is instant."},
        {"Close after picking", "Closes the menu once you become someone."},
        {"Search characters", "Find anyone in every list by typing their name. Misspellings are fine."},
        {"Use the mouse", "Point and click, scroll with the wheel, drag the scroll bar. Right click goes back."},
        {"Hide me during preview", "Keeps you out of the picture while a character is shown."},
        {"Message when you load in", "Shows the mod's name and its menu key when the game has loaded."},
        {"Fit the camera to my size", "Moves the camera to suit characters that are taller or smaller than a person."},
        {"Camera distance", "How far off that camera stays."},
        {"Clearance diagnostic", "Writes how much room the camera finds into ViceHook.log."},
        {"Outfit probe", "Lists the clothes your character holds into mods\\VicePeds-probe.txt."},
        {"Walk and run speed", "Match my size suits it to how tall you are."},
        {"Jump height", "Match my size suits it to how tall you are."},
        {"Stay on my feet", "No trips and no tumbles: always, or only with the camera for custom characters."},
        {"Back to normal", "Puts speed, jumping and tripping back as the game has them."},
    };
    if (!it.detail.empty()) return it.detail;
    for (const auto& [label, help] : kHelp)
        if (it.label == label) return help;
    for (const PedGroup& g : kPedGroups)
        if (it.label == g.title) return "Save your game first: missions expect your own character.";
    return "";
}

// Where everything that moves is at the moment.
struct View {
    int page = -1;
    size_t depth = 0;
    float from = 0;  // the side a new page slides in from: -1 left, 1 right
    float scrollTo = 0;
    bool free = false;      // the mouse scrolled the list: the selection may leave sight
    bool dragging = false;  // the scroll bar's handle is held
    float grab = 0;         // where on the handle, from its top
    bool barHot = false;    // the pointer is on the scroll bar
    bool pointer = false;   // the mouse was used since the last key: its pointer is shown
    style::Glide open, enter, pill, scroll, palm, named, bar;
    std::string name;
    LARGE_INTEGER last{};
} g_view;
// A key was pressed: the list keeps the selection in sight again, and the mouse's pointer hides.
void keyboardTakesOver() { g_view.free = g_view.pointer = false; }

// Where the list was last drawn, for the mouse: its box, each item's part of it and the scroll bar.
struct Hits {
    int page = -1;
    float x = 0, y = 0, w = 0, h = 0, rowH = 0;
    std::vector<std::pair<float, float>> rows;  // each item's top and bottom on screen; equal: out of sight
    float barX = 0, barW = 0, thumbY = 0, thumbH = 0, room = 0;  // room 0: no scroll bar
} g_hits;

// Seconds since the menu was last drawn; nothing glides with the animations off.
float g_seconds = 0;
float glide(style::Glide& g, float target, float quickness = 18) {
    if (!g_animate) g.jump(target);
    return g.to(target, g_seconds, quickness);
}

constexpr uint32_t kWhite = 0xFBF6F9FF, kSoft = 0xD6CBDBFF, kDim = 0x9D90A8FF, kInk = 0x1A1022FF;
uint32_t faint(uint32_t rgba, float solid) { return style::alpha(rgba, static_cast<uint8_t>(static_cast<float>(rgba & 0xFF) * solid)); }

// One row: the label, then from the right edge in: an arrow, a theme's colors, a switch or a value. Sizes are of the
// height. A selected one stands on the pill, so its text is dark.
void drawRow(const Item& it, float x, float mid, float w, float size, bool selected, float solid, const Theme& theme) {
    const float u = style::unit(), pad = 0.016f * u;
    if (it.head) return style::text(it.label, x + pad, mid + size * 0.32f, size * 0.82f, faint(kDim, solid));
    const uint32_t quiet = selected ? style::alpha(kInk, 0xC0) : kDim;
    float labelX = x + pad;
    if (it.search) {
        const float icon = size * 1.15f;
        style::image(selected ? "search-ink" : "search", labelX, mid - icon / 2, icon * u, icon, solid);
        labelX += icon * u + 0.010f * u;
    }
    const uint32_t accent = selected ? kInk : theme.accent;
    float right = x + w - pad;
    if (it.link >= 0) {
        style::text("\xE2\x80\xBA", right, mid - size * 0.06f, size * 1.25f, faint(quiet, solid), 2);
        right -= 0.020f * u;
    }
    if (!it.chip.empty()) {
        const float cw = 0.040f, ch = 0.0225f;
        style::image("dot-" + it.chip, right - cw * u, mid - ch / 2, cw * u, ch, solid);
        right -= (cw + 0.010f) * u;
    }
    if (it.button.empty() && (it.value == "On" || it.value == "Off")) {
        const float sw = 0.040f, sh = 0.0225f;
        const std::string name = it.value == "On" ? (selected ? "on-sel" : "on-" + narrow(theme.id)) : (selected ? "off-sel" : "off");
        if (!style::image(name, right - sw * u, mid - sh / 2, sw * u, sh, solid)) style::text(it.value, right, mid, size, faint(quiet, solid), 2);
        right -= (sw + 0.012f) * u;
    } else {
        // The room the label leaves, for a long button (a key change's prompt) or value.
        const float small = size * 0.9f, room = std::max(0.f, right - x - pad - style::textWidth(it.label, size) - 0.016f * u);
        if (!it.button.empty()) {
            const std::string s = style::fit(it.button, small, room);
            style::text(s, right, mid, small, faint(accent, solid), 2);
            right -= style::textWidth(s, small) + 0.014f * u;
        }
        if (it.value == "Current") {
            style::text("\xE2\x9C\x93", right, mid, size, faint(accent, solid), 2);
            right -= 0.026f * u;
        } else if (!it.value.empty()) {
            const std::string s = style::fit(it.value, small, std::max(room, 0.12f * u));
            style::text(s, right, mid, small, faint(quiet, solid), 2);
            right -= style::textWidth(s, small) + 0.014f * u;
        }
    }
    style::text(style::fit(it.label, size, right - labelX), labelX, mid, size, faint(selected ? kInk : selectable(it) ? kWhite : kDim, solid));
}

// The items of a page in a box: the selection's pill glides, and a long list scrolls under it, fading at its ends.
void drawList(const Page& p, float x, float y, float w, float h, float rowH, float size, const Theme& theme) {
    const int n = static_cast<int>(p.items.size());
    std::vector<float> top(static_cast<size_t>(n) + 1, 0.f);
    for (int i = 0; i < n; i++) top[i + 1] = top[i] + rowH * (p.items[i].head ? 1.3f : 1.f);
    const float room = std::max(0.f, top[n] - h);
    if (n > 0 && !g_view.free) {
        const int s = std::clamp(p.sel, 0, n - 1);
        // The nearest rows stay in sight too, and the lines above the first item that can be picked.
        g_view.scrollTo = std::min(g_view.scrollTo, top[s] - rowH * 1.5f);
        g_view.scrollTo = std::max(g_view.scrollTo, top[s + 1] + rowH * 1.5f - h);
        bool above = false;
        for (int i = 0; i < s && !above; i++) above = selectable(p.items[i]);
        if (!above) g_view.scrollTo = 0;
    }
    g_view.scrollTo = std::clamp(g_view.scrollTo, 0.f, room);
    const float scroll = glide(g_view.scroll, g_view.scrollTo);
    const auto seen = [&](float at) {  // how solid a row at AT is: less where it leaves the box
        const float in = std::min(at + rowH - y, y + h - at) / rowH;
        return in >= 0.99f ? 1.f : std::clamp(in * 1.4f - 0.5f, 0.f, 1.f);
    };
    if (n > 0 && selectable(p.items[p.sel])) {
        const float at = y + glide(g_view.pill, top[p.sel], 26) - scroll, on = std::max(0.35f, seen(at));
        if (!style::image("pill-" + narrow(theme.id), x, at, w, rowH, on)) style::rect(x, at, w, rowH, theme.accent);
    }
    for (int i = 0; i < n; i++) {
        const float at = y + top[i] - scroll, height = top[i + 1] - top[i], solid = seen(at + (height - rowH) / 2);
        if (solid > 0) drawRow(p.items[i], x, at + height / 2, w, size, i == p.sel && selectable(p.items[i]), solid, theme);
    }
    g_hits = {};
    g_hits.page = g_stack.empty() ? -1 : g_stack.back();
    g_hits.x = x, g_hits.y = y, g_hits.w = w, g_hits.h = h, g_hits.rowH = rowH;
    for (int i = 0; i < n; i++) {
        const float a = std::max(y, y + top[i] - scroll), b = std::min(y + h, y + top[i + 1] - scroll);
        g_hits.rows.push_back({a, std::max(a, b)});
    }
    if (room > 0.001f) {  // where in the list this is; wider under the pointer, to be held and dragged
        const float u = style::unit(), bar = std::max(0.04f, h * h / top[n]), bx = x + w + 0.008f * u;
        const float wide = glide(g_view.bar, g_view.barHot ? 1.f : 0.f, 20), bw = (0.0025f + 0.0035f * wide) * u;
        const float at = y + (h - bar) * scroll / room;
        style::rect(bx - (bw - 0.0025f * u) / 2, y, bw, h, wide > 0.01f ? 0xFFFFFF24 : 0xFFFFFF14);
        style::rect(bx - (bw - 0.0025f * u) / 2, at, bw, bar, theme.accent);
        g_hits.barX = bx, g_hits.barW = 0.0025f * u, g_hits.thumbY = at, g_hits.thumbH = bar, g_hits.room = room;
    }
}

// The search page's box: what has been typed, with a blinking caret.
void drawSearchBox(float x, float y, float w, float h, float size, const Theme& theme) {
    const float u = style::unit(), icon = size * 1.2f, pad = 0.014f * u;
    style::rect(x, y, w, h, 0xFFFFFF14);
    style::rect(x, y + h - 0.0028f, w, 0.0028f, theme.accent);
    style::image("search", x + pad, y + (h - icon) / 2, icon * u, icon);
    const float tx = x + pad + icon * u + 0.012f * u, mid = y + h / 2, room = w - (tx - x) - pad;
    std::string shown = g_query;
    while (!shown.empty() && style::textWidth(shown, size) > room) shown.erase(0, 1);  // the end stays in sight
    if (shown.empty()) style::text("Type a name", tx, mid, size, kDim);
    else style::text(shown, tx, mid, size, kWhite);
    if ((GetTickCount64() / 530) % 2 == 0)
        style::rect(tx + style::textWidth(shown, size) + 0.002f * u, mid - size * 0.62f, 0.0016f * u, size * 1.1f, theme.accent);
}

// "6 of 373" for long pages: the place among the items that can be picked.
std::string placeOf(const Page& p) {
    int at = 0, all = 0;
    for (int i = 0; i < static_cast<int>(p.items.size()); i++) {
        if (!selectable(p.items[i])) continue;
        all++;
        if (i <= p.sel) at++;
    }
    return all > 16 ? std::to_string(at) + " of " + std::to_string(all) : "";
}
// The line under a page's title: who you are, or the pages that led here.
std::string pathLine() {
    if (g_stack.size() <= 1) return *whoNow() ? std::string("You are ") + whoNow() : "Pick who you want to be";
    std::string path;
    for (size_t i = 0; i + 1 < g_stack.size(); i++) path += (i ? "  \xE2\x80\xBA  " : "") + g_pages[g_stack[i]].title;
    return path;
}
std::vector<std::pair<std::string, std::string>> keyHints(bool character) {
    std::vector<std::pair<std::string, std::string>> hints;
    const bool searching = !g_stack.empty() && g_stack.back() == g_searchPage;
    if (searching) hints.push_back({"A-Z", "Type"});
    else if (character) hints.push_back({"\xE2\x86\x90 \xE2\x86\x92", "Turn"});
    hints.push_back({keyName(bound(kBindSelect)), "Select"});
    if (searching) hints.push_back({"Esc", "Back"});
    else if (g_stack.size() > 1) hints.push_back({keyName(bound(kBindBack)), "Back"});
    hints.push_back({keyName(bound(kBindMenu)), "Close"});
    return hints;
}

// The menu filling the screen: the list on a dark panel at the left, and beside it the stage: the character that is
// highlighted (in the studio's sky, see preview.h), or Ocean Drive at dusk.
void drawFullscreen(const Page& p, const Theme& theme) {
    const float u = style::unit(), panel = 0.64f * u, pad = 0.034f * u;
    const int n = static_cast<int>(p.items.size());
    const Item* item = (p.sel >= 0 && p.sel < n) ? &p.items[p.sel] : nullptr;
    const bool character = item && item->model && g_previewOn;
    const float stageW = 1 - panel, foot = 0.052f * u;
    if (character) {
        preview::setBox(panel + 0.06f, 0.128f, stageW - 0.12f, 0.697f);
        style::image("shade", panel, 0, stageW, 1);
    } else {
        // The scene covers the window whatever its shape; the palm in front slides a little as pages open.
        const float wide = (16.f / 9) * u, sw = std::max(1.f, wide), sh = std::max(1.f, 1 / wide);
        if (!style::image("scene", 1 - sw, (1 - sh) / 2, sw, sh)) style::rect(0, 0, 1, 1, 0x2A1C38FF);
        const float palm = glide(g_view.palm, static_cast<float>(g_stack.size() - 1) * 0.022f, 7);
        style::image("palm", 1 - (0.36f + palm) * u, 0.10f, 0.42f * u, 0.90f);
    }
    // The panel, and its shadow on the stage.
    style::rect(0, 0, panel, 1, 0x15101CFA);
    for (int i = 0; i < 10; i++) style::rect(panel + 0.004f * u * static_cast<float>(i), 0, 0.004f * u, 1, static_cast<uint32_t>(0x50 - i * 8));

    const float enter = glide(g_view.enter, 1, 14), slide = (1 - enter) * 0.030f * u * g_view.from;
    if (!style::image("logo", pad, 0.026f, 0.2557f * u, 0.042f)) style::text("VicePeds", pad, 0.048f, 0.022f, kWhite);
    const std::string place = placeOf(p);
    style::text(style::fit(p.title, 0.044f, panel - pad * 2 - style::textWidth(place, 0.019f)), pad + slide, 0.118f, 0.044f, faint(kWhite, enter));
    style::text(place, panel - pad, 0.126f, 0.019f, kDim, 2);
    style::text(style::fit(pathLine(), 0.019f, panel - pad * 2), pad + slide, 0.160f, 0.019f, faint(kDim, enter));

    style::begin(g_view.open.at * enter, 1 / u);
    float listY = 0.196f, listH = 0.668f;
    if (g_stack.back() == g_searchPage) {
        drawSearchBox(0.018f * u + slide, listY, 0.596f * u, 0.054f, 0.0215f, theme);
        listY += 0.070f, listH -= 0.070f;
    }
    drawList(p, 0.018f * u + slide, listY, 0.596f * u, listH, 0.0378f, 0.0205f, theme);
    style::begin(g_view.open.at, 1 / u);
    if (item && !helpOf(*item).empty()) style::rect(pad, 0.886f, panel - pad * 2, 0.0012f, 0xFFFFFF1C);
    if (item) {
        float y = 0.914f;
        for (const std::string& line : style::wrap(helpOf(*item), 0.0185f, panel - pad * 2, 3)) style::text(line, pad, y, 0.0185f, kSoft), y += 0.0262f;
    }

    // Who stands on the stage: their name large, fading in as it changes.
    std::string over, name, under;
    if (character) {
        const custom::Loaded* own = findCharacter(item->model);
        name = own ? own->name : item->label;
        over = own ? "Custom character" : p.title;
        switch (preview::state()) {
        case preview::State::Shown:
            if (own && own->height > 0) {
                char tall[32];
                snprintf(tall, sizeof(tall), "%.2f m tall", own->height);
                under = tall;
            }
            break;
        case preview::State::Refused: under = "The game refused this one"; break;
        default: under = "Loading..."; break;
        }
    } else {
        over = "Playing as";
        name = *whoNow() ? whoNow() : "Your own character";
        if (item && !item->stage.empty()) under = item->stage;
    }
    if (name != g_view.name) g_view.name = name, g_view.named.jump(0);
    const float named = glide(g_view.named, 1, 12), x = panel + foot + (1 - named) * 0.016f * u;
    style::text(over, panel + foot, 0.838f, 0.0215f, theme.accent);
    style::text(style::fit(name, 0.066f, stageW - foot * 2), x, 0.886f, 0.066f, faint(kWhite, named));
    style::text(under, panel + foot, 0.942f, 0.0195f, kSoft);

    // The keys, along the stage's foot from the right.
    float right = 1 - foot;
    const auto hints = keyHints(character);
    for (auto h = hints.rbegin(); h != hints.rend(); ++h) {
        style::text(h->second, right, 0.942f, 0.0185f, kSoft, 2);
        right -= style::textWidth(h->second, 0.0185f) + 0.010f * u + style::keyWidth(h->first, 0.0175f);
        style::key(h->first, right, 0.942f, 0.0175f);
        right -= 0.026f * u;
    }
}

// The menu as a window at g_location, with the preview box beside the list.
void drawWindow(const Page& p, const Theme& theme) {
    const float u = style::unit(), w = 0.50f * u, pad = 0.026f * u, margin = 0.045f;
    const float headH = 0.092f, rowH = 0.0345f, bodyH = rowH * 11, footH = 0.112f, h = headH + bodyH + footH;
    const bool box = g_previewOn;
    const float boxW = box ? 0.38f * u : 0, all = w + boxW;
    const Location& loc = kLocations[g_location];
    const int n = static_cast<int>(p.items.size());
    const Item* item = (p.sel >= 0 && p.sel < n) ? &p.items[p.sel] : nullptr;
    const float x0 = loc.col == 0 ? margin * u : loc.col == 1 ? (1 - all) / 2 : 1 - all - margin * u;
    // The box is on the side away from the screen's edge: right of the list, or left of it when on the right.
    const float x = (box && loc.col == 2) ? x0 + boxW : x0, boxX = loc.col == 2 ? x0 : x0 + w;
    const float y = loc.row == 0 ? margin * 1.6f : loc.row == 1 ? (1 - h) / 2 : 1 - h - margin;

    style::rect(x, y, w, h, 0x15101CF7);
    style::rect(x, y, w, 0.003f, theme.accent);
    const float enter = glide(g_view.enter, 1, 14), slide = (1 - enter) * 0.020f * u * g_view.from;
    const std::string place = placeOf(p);
    style::image("mark", x + w - pad - 0.038f * u, y + 0.014f, 0.038f * u, 0.038f);
    style::text(style::fit(p.title, 0.030f, w - pad * 2 - 0.05f * u), x + pad + slide, y + 0.033f, 0.030f, faint(kWhite, enter));
    style::text(style::fit(pathLine(), 0.0165f, w - pad * 2 - style::textWidth(place, 0.0165f)), x + pad + slide, y + 0.064f, 0.0165f, faint(kDim, enter));
    style::text(place, x + w - pad, y + 0.064f, 0.0165f, kDim, 2);
    style::begin(g_view.open.at * enter, 1 / u);
    float listY = y + headH, listH = bodyH;
    if (g_stack.back() == g_searchPage) {
        drawSearchBox(x + 0.010f * u + slide, listY, w - 0.030f * u, 0.046f, 0.0190f, theme);
        listY += 0.058f, listH -= 0.058f;
    }
    drawList(p, x + 0.010f * u + slide, listY, w - 0.030f * u, listH, rowH, 0.0183f, theme);
    style::begin(g_view.open.at, 1 / u);

    const float foot = y + headH + bodyH + 0.010f;
    style::rect(x + pad, foot, w - pad * 2, 0.0012f, 0xFFFFFF1C);
    float line = foot + 0.022f;
    if (item)
        for (const std::string& s : style::wrap(helpOf(*item), 0.0165f, w - pad * 2, 2)) style::text(s, x + pad, line, 0.0165f, kSoft), line += 0.023f;
    float at = x + pad;
    for (const auto& [name, does] : keyHints(false)) {
        at += style::key(name, at, y + h - 0.024f, 0.0150f) + 0.007f * u;
        style::text(does, at, y + h - 0.024f, 0.0160f, kSoft);
        at += style::textWidth(does, 0.0160f) + 0.018f * u;
    }
    if (!box) return;
    // Only a frame: the preview character stands behind it, in the studio or the world (see preview.h).
    const float strip = 0.052f, t = 0.0014f;
    style::rect(boxX, y, boxW, 0.003f, theme.accent);
    style::rect(loc.col == 2 ? boxX : boxX + boxW - t * u, y, t * u, h, 0xFFFFFF30);
    style::rect(boxX, y + h - strip, boxW, strip, 0x15101CF0);
    style::text(style::fit(previewStatus(item), 0.0185f, boxW - 0.03f * u), boxX + boxW / 2, y + h - strip / 2, 0.0185f, item && item->model ? kWhite : kDim, 1);
    preview::setBox(boxX, y + 0.02f, boxW, h - strip - 0.04f);
}

void draw() {
    LARGE_INTEGER rate, now;
    QueryPerformanceFrequency(&rate);
    QueryPerformanceCounter(&now);
    g_seconds = static_cast<float>(std::min(0.1, static_cast<double>(now.QuadPart - g_view.last.QuadPart) / static_cast<double>(rate.QuadPart)));
    const bool opened = g_view.page < 0;
    g_view.last = now;
    if (opened) {
        g_seconds = 0;
        g_view.open.jump(0);
        g_view.palm.set = false;
        g_view.name.clear();
    }
    if (opened || g_view.page != g_stack.back() || g_view.depth != g_stack.size()) {
        g_view.from = opened ? 0.f : g_stack.size() > g_view.depth ? 1.f : -1.f;
        g_view.page = g_stack.back();
        g_view.depth = g_stack.size();
        g_view.enter.jump(opened ? 1.f : 0.f);
        g_view.pill.set = g_view.scroll.set = false;
        g_view.scrollTo = 0;
        g_view.free = g_view.dragging = false;
    }
    const float open = glide(g_view.open, 1, 16);
    style::begin(open, preview::aspect());
    const Page& p = g_pages[g_stack.back()];
    if (g_fullscreen) drawFullscreen(p, kThemes[g_theme]);
    else drawWindow(p, kThemes[g_theme]);
}

// The mouse, with where the list was last drawn: the pointer picks the row under it, a click selects, a right click
// goes back, the wheel scrolls the list and the scroll bar can be dragged.
void handleMouse(const mouse::Frame& m) {
    if (!m.on || g_stack.empty()) {
        g_view.dragging = g_view.barHot = false;
        return;
    }
    if (m.moved || m.wheel || m.leftDown || m.rightDown) g_view.pointer = true;
    if (g_capture >= 0) return;  // waiting for a key
    const int index = g_stack.back();
    const Hits& h = g_hits;
    if (h.page != index) return;
    Page& p = g_pages[index];
    const bool onBar = h.room > 0 && m.x >= h.barX - h.barW * 3 && m.x < h.barX + h.barW * 4 && m.y >= h.y && m.y < h.y + h.h;
    g_view.barHot = onBar || g_view.dragging;
    const auto dragTo = [&](float y) {
        g_view.free = true;
        g_view.scrollTo = std::clamp((y - g_view.grab - h.y) / std::max(0.001f, h.h - h.thumbH), 0.f, 1.f) * h.room;
        g_view.scroll.jump(g_view.scrollTo);
    };
    if (g_view.dragging) {
        if (m.leftHeld) dragTo(m.y);
        else g_view.dragging = false;
        return;
    }
    if (m.leftDown && onBar) {
        g_view.dragging = true;
        // Held by the handle: it stays under the pointer. Elsewhere on the bar: the handle jumps there.
        g_view.grab = m.y >= h.thumbY && m.y < h.thumbY + h.thumbH ? m.y - h.thumbY : h.thumbH / 2;
        dragTo(m.y);
        return;
    }
    if (m.wheel && h.room > 0) {
        g_view.free = true;
        g_view.scrollTo = std::clamp(g_view.scrollTo - static_cast<float>(m.wheel) * h.rowH * 3, 0.f, h.room);
    }
    int under = -1;
    if (m.x >= h.x && m.x < h.x + h.w)
        for (int i = 0; i < static_cast<int>(h.rows.size()) && i < static_cast<int>(p.items.size()); i++)
            if (m.y >= h.rows[i].first && m.y < h.rows[i].second && selectable(p.items[i])) under = i;
    if (under >= 0 && (m.moved || m.leftDown)) {
        p.sel = under;
        g_view.free = true;  // the list stays still under the pointer
    }
    if (m.leftDown && under >= 0) {
        handleKey(bound(kBindSelect), false);
        g_view.free = g_view.pointer = true;
    } else if (m.rightDown) {
        handleKey(bound(kBindBack), false);
        g_view.pointer = true;
    }
}

// The menu's own pointer, where the game hides the real one.
void drawPointer(const mouse::Frame& m) {
    if (!m.on || !m.drawOwn || !g_view.pointer || g_stack.empty()) return;
    style::begin(1, preview::aspect());
    const float u = style::unit(), h = 0.030f, w = 0.75f * h * u;
    if (!style::image("pointer", m.x - 0.1067f * w, m.y - 0.06f * h, w, h)) style::rect(m.x, m.y, 0.006f * u, 0.010f, kWhite);
}

// The card for the Jason / Lucia build, while it runs and for a while once it is ready.
void buildCardTick() {
    const ULONGLONG now = GetTickCount64();
    static ULONGLONG readAt = 0, readyAt = 0;
    static std::string line;
    static float progress = -1;
    if (now - readAt > 500) {
        readAt = now;
        line = custom::placesStatus();
        progress = custom::placesProgress();
        if (line.rfind("Ready", 0) != 0) readyAt = 0;
        else if (!readyAt) readyAt = now;
    }
    const bool ready = readyAt != 0;
    if (!line.empty() && progress >= 0 && (!ready || now - readyAt < 12000)) {
        const size_t colon = line.find(": ");
        welcome::drawBuild(ready ? "Your Jason and Lucia are ready"
                                 : "Building your Jason and Lucia" + (progress >= 0 ? " (" + std::to_string(int(progress * 100)) + "%)" : std::string()),
                           ready ? "They go in when you close the game. Restart to see them"
                                 : (colon == std::string::npos ? line : line.substr(colon + 2)) + ". Keep playing",
                           ready ? 1.0f : progress, preview::aspect());
    }
}

// The notice on loading into the game. Opening the menu ends it: its reader has found the key.
void welcomeTick() {
    static welcome::Arrival arrival;
    static ULONGLONG shownAt = 0;
    const ULONGLONG now = GetTickCount64();
    const Ped me = PLAYER::PLAYER_PED_ID();
    const bool player = me.valid() && ENTITY::DOES_ENTITY_EXIST(me);
    if (arrival.step(player, DLC::GET_IS_LOADING_SCREEN_ACTIVE(), CAM::IS_SCREEN_FADED_OUT(), now)) {
        logLine(g_welcome ? "VicePeds: you are in the game: showing the menu key" : "VicePeds: you are in the game");
        if (g_welcome) shownAt = now;
    }
    if (!g_stack.empty()) shownAt = 0;
    if (!shownAt) return;
    const float strength = welcome::strength(now - shownAt);
    if (now - shownAt >= welcome::kShown) shownAt = 0;
    else welcome::draw(keyName(bound(kBindMenu)).c_str(), strength, preview::aspect());
}

void onUnload() {
    bone_budget::shared().clearAll(
        [](Ped p, int t) { vh_ext::clearBoneRotation(p, t); },
        [](Ped p, int t) { vh_ext::clearBoneTransform(p, t); });
    jiggle::clearAll();
    facial::clearAll();
    ik::clearAll();
    firstperson::clearAll();
    cel_bridge::onUnload();
    char_config::onUnload();
    lead::remove();
}

void scriptMain() {
    // Set up here rather than in DllMain, outside the loader lock.
    loadSettings();
    loadMovement();
    const std::wstring modsSlash = g_iniPath.substr(0, g_iniPath.find_last_of(L"\\/") + 1);
    const std::wstring modsDir = (!modsSlash.empty() && (modsSlash.back() == L'\\' || modsSlash.back() == L'/'))
                                     ? modsSlash.substr(0, modsSlash.size() - 1)
                                     : modsSlash;
    follow::init(modsSlash);
    vh_ext::init();
    char_config::init(modsDir);
    jiggle::init(modsDir);
    facial::init(modsDir);
    ik::init(modsDir);
    firstperson::init(modsDir);
    const bool hasCelCore = cel_bridge::init(modsDir);
    if (!hasCelCore) {
        showNotification("VicePeds: REQUIRED ViceCel.asi (Cel Shading Core mod) is missing from mods\\");
    }
    if (GetPrivateProfileIntW(L"menu", L"clearance_once", 0, g_iniPath.c_str()) &&
        WritePrivateProfileStringW(L"menu", L"clearance_once", nullptr, g_iniPath.c_str())) clearance::start();
    style::init(g_module);   // the menu's pictures, into mods/VicePeds
    custom::init(g_module);  // creates mods\Custom Characters when it is missing
    {   // what the character loader did at this start, for ViceHook.log: reports about refused characters start here
        const custom::Start now = custom::start();
        g_characters = now.loaded;
        const std::wstring mods = custom::folder().substr(0, custom::folder().find_last_of(L"\\/") + 1);
        const auto there = [&](const wchar_t* rel) { return GetFileAttributesW((mods + rel).c_str()) != INVALID_FILE_ATTRIBUTES; };
        char line[440];
        snprintf(line, sizeof(line),
                 "VicePeds: custom characters: loader %s, %zu loaded, %zu left out, %zu waiting for a restart; "
                 "CustomCharacters.dll %s, vicerpf_mods.dll %s, ViceCel.asi %s, ViceMaterials.dll %s, ViceMaterials.asi %s, rpf\\common.rpf %s",
                 now.loader ? "installed" : "missing", now.loaded.size(), now.leftOut.size(), now.added.size(),
                 there(L"CustomCharacters.dll") ? "there" : "MISSING", there(L"vicerpf_mods.dll") ? "there" : "MISSING",
                 hasCelCore ? cel_bridge::modVersion() : "MISSING (REQUIRED)",
                 char_config::dllConnected() ? char_config::modVersion() : (there(L"ViceMaterials.dll") ? "there" : "built-in"),
                 there(L"ViceMaterials.asi") ? "there" : "absent",
                 there(L"rpf\\common.rpf") ? "there" : "missing");
        logLine(line);
        for (const custom::LeftOut& c : now.leftOut) {
            snprintf(line, sizeof(line), "VicePeds: left out %s: %s", c.file.empty() ? "everything" : c.file.c_str(), c.why.c_str());
            logLine(line);
        }
    }
    auto syncCharacterHeights = [&]() {
        std::vector<std::pair<uint64_t, float>> heights;
        for (const custom::Loaded& c : g_characters) heights.push_back({c.key, c.height});
        // Enrich or override heights directly from .character rig headers so freshly exported .character configs stay authoritative.
        for (const auto& [key, h] : char_config::characterHeights()) {
            bool found = false;
            for (auto& kv : heights) {
                if (kv.first == key) {
                    kv.second = h;
                    found = true;
                    break;
                }
            }
            if (!found) heights.push_back({key, h});
        }
        follow::setHeights(std::move(heights));
    };
    syncCharacterHeights();
    probe::init(g_module);
    buildStaticPages();
    indexCharacters();
    g_keyCount = 0;  // keys pressed before the pages existed
    swap::recall();
    lead::install();
    LARGE_INTEGER simFreq{}, simPrev{};
    QueryPerformanceFrequency(&simFreq);
    QueryPerformanceCounter(&simPrev);
    ULONGLONG lastCharHotCheck = GetTickCount64();
    for (;;) {
        LARGE_INTEGER simNow{};
        QueryPerformanceCounter(&simNow);
        const float simDt = simFreq.QuadPart > 0
                                ? std::clamp(static_cast<float>(static_cast<double>(simNow.QuadPart - simPrev.QuadPart) /
                                                                static_cast<double>(simFreq.QuadPart)),
                                             0.001f, 0.05f)
                                : (1.0f / 60.0f);
        simPrev = simNow;
        g_searching = !g_stack.empty() && g_stack.back() == g_searchPage;
        mouse::want(!g_stack.empty() && g_mouseOn);
        const mouse::Frame pointing = mouse::take();
        // Handle the keys of this frame (copied first: an action can WAIT, and onKey runs between frames).
        KeyPress keys[32];
        int count = g_keyCount;
        std::copy(g_keys, g_keys + count, keys);
        g_keyCount = 0;
        for (int i = 0; i < count && !g_dropQueued; i++) handleKey(keys[i].key, keys[i].repeat);
        if (!g_dropQueued) handleMouse(pointing);
        if (g_dropQueued) {
            g_dropQueued = false;
            g_keyCount = 0;
            mouse::take();  // nor the clicks
        }

        bool padHeld = false;
        for (int vk = 1; vk < 256; vk++) {
            if (!g_held[vk]) continue;
            if (isPadKey(static_cast<DWORD>(vk))) padHeld = true;
            else blockGameKey(vk);
        }
        // The character to preview: the highlighted one, while the menu is open.
        uint64_t show = 0;
        if (!g_stack.empty() && g_previewOn) {
            const Page& p = g_pages[g_stack.back()];
            if (p.sel >= 0 && p.sel < static_cast<int>(p.items.size())) show = p.items[p.sel].model;
        }
        // Live hot-reload of .character configs (Materials, Physics, Rig, Facial, FP, IK) when updated on disk.
        {
            const ULONGLONG nowTick = GetTickCount64();
            if (nowTick - lastCharHotCheck >= 2500ull) {
                lastCharHotCheck = nowTick;
                if (char_config::checkHotReload()) {
                    cel_bridge::reloadProfiles();
                    jiggle::reload();
                    facial::reload();
                    firstperson::reload();
                    ik::reload();
                    syncCharacterHeights();
                }
            }
        }
        follow::tick(g_adjustCamera && g_stack.empty() && preview::state() == preview::State::None);
        movement::tick(follow::modelHeight(), follow::active());
        // Drive First-Person state, Hand/Foot IK, unlimited jiggle physics, ARKit 52 facial animation, and ViceCel Core.
        {
            const Ped me = PLAYER::PLAYER_PED_ID();
            const std::vector<Ped>& spawned = people::active();
            firstperson::tick(me);
            const bool inFp = firstperson::active();
            auto& budget = bone_budget::shared();
            budget.beginFrame();
            ik::tick(me, spawned, &budget);
            jiggle::tick(me, spawned, simDt);
            facial::tick(me, spawned, simDt, budget, inFp);
            budget.commit(
                jiggle::slotCap(),
                [](Ped p, int t, float rx, float ry, float rz) { return vh_ext::setBoneRotation(p, t, rx, ry, rz); },
                [](Ped p, int t) { vh_ext::clearBoneRotation(p, t); },
                [](Ped p, int t, float tx, float ty, float tz, float sx, float sy, float sz) {
                    return vh_ext::setBoneTransform(p, t, tx, ty, tz, sx, sy, sz);
                },
                [](Ped p, int t) { vh_ext::clearBoneTransform(p, t); });
            cel_bridge::tick(me, spawned, inFp, preview::currentPed());
        }
        preview::want(show, follow::heightOf(show));
        // Left / Right turn the preview while held (unless a menu key was moved onto them).
        int turn = 0;
        if (!g_stack.empty()) {
            bool leftFree = true, rightFree = true;
            for (const Bind& b : g_binds) {
                leftFree = leftFree && b.key != VK_LEFT;
                rightFree = rightFree && b.key != VK_RIGHT;
            }
            if ((leftFree && g_held[VK_LEFT]) || g_held[VK_GAMEPAD_DPAD_LEFT]) turn -= 1;
            if ((rightFree && g_held[VK_RIGHT]) || g_held[VK_GAMEPAD_DPAD_RIGHT]) turn += 1;
        }
        preview::setTurning(turn);
        welcomeTick();
        buildCardTick();
        lead::tick(swap::isChanged());
        places::tick(!g_stack.empty());
        {   // how the Jason / Lucia build is going (places.py's status line), as a notification when it changes
            static ULONGLONG lastRead = 0;
            static std::string lastStatus;
            static bool building = false;
            if (GetTickCount64() - lastRead > 1500) {
                lastRead = GetTickCount64();
                const std::string now = custom::placesStatus();
                if (now != lastStatus) {
                    // the card shows the steps; a message only for what goes wrong
                    if (!now.empty() && now.rfind("Building", 0) != 0 && now.rfind("Ready", 0) != 0) notifyf("%s", now.c_str());
                    else if (building) notifyf("Your Jason and Lucia are built in");
                    building = !now.empty() && now.rfind("Ready", 0) != 0;
                    if (now.rfind("Ready", 0) == 0)
                        notifyf("Done. Close the game whenever you like: they go in as it closes");
                    lastStatus = now;
                }
            }
        }
        phone::tick(swap::isChanged() && !lead::covers());  // a phone app in a swapped ped crashes the game without lead
        if (!g_stack.empty()) {
            for (const Bind& b : g_binds) blockGameKey(static_cast<int>(b.key));
            draw();
            drawPointer(pointing);
        } else {
            g_view.page = -1;  // it opens anew
        }
        if (!g_stack.empty() || padHeld) blockGameInput(VH_BLOCK_PAD_NAV);
        WAIT(0);
    }
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID exiting) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        scriptRegister(module, scriptMain);
        scriptRegister(module, preview::scriptMain);  // its own script: spawning waits frames, the menu doesn't
        scriptRegister(module, probe::scriptMain);    // its own script: a fault in the game stops only the probe
        keyboardHandlerRegister(onKey);
        // The game's code mustn't jump into an unloaded plugin: hooks & bone overrides come off before a reload
        // (ViceHook newer than 0.9.1 says when), else as the plugin is unloaded. At the game's exit nothing is unloaded.
        if (const HMODULE hook = GetModuleHandleW(L"ViceHook.dll"))
            if (const auto reg = reinterpret_cast<void (*)(HMODULE, void (*)())>(GetProcAddress(hook, "unloadHandlerRegister")))
                reg(module, onUnload);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (!exiting) onUnload();
        keyboardHandlerUnregister(onKey);
        scriptUnregister(module);
    }
    return TRUE;
}
