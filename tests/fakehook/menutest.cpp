// Drives the built VicePeds.asi through its menu in a pretend game: playing as the new characters, the camera
// and movement that go with them, and the way back. menutest <VicePeds.asi>
#include <cmath>
#include <cstdio>
#include <string>
#include "fakehook.h"

namespace {
constexpr uint64_t jason = 0xFBF1DAE41545B75Dull, optimus = 0x41938395c43c4a52ull, spider = 0x98abec4b79092d2full;
int bad;
std::wstring mods;  // a throwaway mods folder
void check(bool ok, const char* what) { printf("%s %s\n", ok ? "ok  " : "BAD ", what); if (!ok) ++bad, fake::print(); }
void write(const std::wstring& path, const std::string& text) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") == 0) fwrite(text.data(), 1, text.size(), f), fclose(f);
}
void keys(std::initializer_list<DWORD> list) { for (DWORD k : list) fake::press(k); }
// Where the preview's frame has him: the heights on screen (0 top, 1 bottom) of his head and his feet, straight up from AT.
bool framed(uint64_t model, float height, float* head, float* feet, float* across) {
    Vector3 at, cam, to;
    if (!fake::find(model, &at, &cam, &to)) return false;
    const float tanV = std::tan(20 * 3.14159265f / 180), aspect = 16.f / 9;  // 40 degrees
    Vector3 f{to.x - cam.x, to.y - cam.y, to.z - cam.z};
    const float l = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z);
    f = {f.x / l, f.y / l, f.z / l};
    const float rl = std::sqrt(f.x * f.x + f.y * f.y);
    const Vector3 r{f.y / rl, -f.x / rl, 0}, u{r.y * f.z, -r.x * f.z, r.x * f.y - r.y * f.x};
    for (int i = 0; i < 2; i++) {
        const Vector3 d{at.x - cam.x, at.y - cam.y, at.z + (i ? height : 0) - cam.z};
        const float depth = d.x * f.x + d.y * f.y + d.z * f.z;
        *(i ? head : feet) = .5f - (d.x * u.x + d.y * u.y + d.z * u.z) / depth / tanV / 2;
        *across = .5f + (d.x * r.x + d.y * r.y) / depth / tanV / aspect / 2;
    }
    return true;
}
// Both stand whole in the frame, the giant as tall on screen as the person.
int seePreview(const wchar_t* asi) {
    if (!LoadLibraryW(asi)) return 4;
    fake::frames(20);
    keys({VK_F3, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN});
    const struct { uint64_t model; float height; const char* name; } who[] = {{optimus, 9.15f, "Optimus Prime"}, {spider, 1.92f, "Spider-Man"}};
    for (const auto& w : who) {
        fake::frames(300);
        float head = 0, feet = 0, across = 0;
        check(framed(w.model, w.height, &head, &feet, &across), w.name);
        printf("    head %.2f, feet %.2f of the screen's height, %.2f across\n", head, feet, across);
        check(head > .128f && feet < .825f && head < feet, "whole, inside the frame");
        check(feet - head > .45f, "and big in it");
        check(std::fabs(across - .67f) < .02f, "in the middle of it");
        check(fake::now().model == jason && fake::now().bodies == 2, "nobody else is there");
        fake::press(VK_DOWN);
    }
    printf(bad ? "BAD\n" : "all good\n");
    return bad ? 1 : 0;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 && argc != 3) return 2;
    const bool preview = argc == 3;  // any third word: the preview instead of the menu
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    mods = std::wstring(temp) + L"characterswap-menutest-" + std::to_wstring(GetCurrentProcessId()) + L"\\";
    for (const wchar_t* d : {L"", L"rpf", L"Custom Characters", L"Custom Characters\\loader"}) CreateDirectoryW((mods + d).c_str(), nullptr);
    const std::wstring asi = mods + L"VicePeds.asi", celAsi = mods + L"ViceCel.asi", folder = mods + L"Custom Characters\\";
    if (!CopyFileW(argv[1], asi.c_str(), FALSE)) return 3;
    // Load the required Cel Shading Core mod (ViceCel.asi) from the same build directory before VicePeds.asi.
    const std::wstring arg1(argv[1]);
    const size_t slash = arg1.find_last_of(L"\\/");
    const std::wstring celSrc = (slash != std::wstring::npos ? arg1.substr(0, slash + 1) : L"") + L"ViceCel.asi";
    HMODULE celMod = nullptr;
    if (CopyFileW(celSrc.c_str(), celAsi.c_str(), FALSE)) celMod = LoadLibraryW(celAsi.c_str());
    write(mods + L"VicePeds.ini", std::string("[menu]\r\nclose_on_pick=0\r\ncustom_camera=1\r\npreview=") + (preview ? "1" : "0") + "\r\n[movement]\r\nspeed=0\r\njump=0\r\n");
    write(folder + L"loader\\CustomCharacters.exe", "x");
    write(folder + L"loader\\list.txt", "41938395c43c4a52\t9.15\tOptimus Prime\tOptimus Prime.character\n98abec4b79092d2f\t1.92\tSpider-Man\tSpider-Man.character\n"
                                        "0000000000000bad\t1.80\tNobody\tNobody.character\n");
    // A model installed in Jason's place, 1.916 m, as the importer's installer writes it down.
    write(mods + L"rpf\\packs.rpf", "12345");
    WIN32_FILE_ATTRIBUTE_DATA a{};
    GetFileAttributesExW((mods + L"rpf\\packs.rpf").c_str(), GetFileExInfoStandard, &a);
    write(mods + L"VicePeds.camera", "1916 5 " + std::to_string(uint64_t(a.ftLastWriteTime.dwHighDateTime) << 32 | a.ftLastWriteTime.dwLowDateTime));

    fake::start(jason);
    if (preview) return seePreview(asi.c_str());
    if (!LoadLibraryW(asi.c_str())) return printf("the plugin didn't load: error %lu\n", GetLastError()), 4;
    check(celMod != nullptr, "required Cel Shading Core mod (ViceCel.asi) loaded alongside VicePeds.asi");
    // The notice on loading in: not during the loading screen or in the dark, once, and again after the next load.
    const auto wait = [](int ms) { for (const ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(15)) fake::frames(1); };
    fake::screen(true, false);
    wait(1800);
    check(!fake::shows("VicePeds"), "nothing while the game loads");
    fake::screen(false, true);
    wait(1800);
    check(!fake::shows("VicePeds"), "nor while the screen is black");
    fake::screen(false, false);
    wait(2200);
    check(fake::shows("VicePeds") && fake::shows("F3") && fake::shows("to open the menu"), "then the mod's name and the menu key");
    wait(9000);
    check(!fake::shows("VicePeds"), "which goes away by itself");
    fake::screen(false, true);
    wait(300);
    fake::screen(false, false);
    wait(2200);
    check(!fake::shows("VicePeds"), "and doesn't come back after a black screen");
    fake::screen(true, false);
    wait(300);
    fake::screen(false, false);
    wait(2200);
    check(fake::shows("to open the menu"), "but does after another load");
    keys({VK_F3});
    check(!fake::shows("to open the menu"), "opening the menu ends it");
    keys({VK_F3});
    check(!fake::shows("to open the menu"), "for good");
    fake::frames(20);
    fake::State s = fake::now();
    const float plain = std::sqrt(10.f);  // the pretend game's camera, from him
    check(s.camera && std::fabs(s.cameraOff / plain - 1.916f / 1.83f) < .02f, "camera fits the installed model in Jason's place");

    keys({VK_F3, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN});  // the seventh choice is Custom Characters, under the search
    check(!fake::now().camera, "the plugin's camera rests while the menu is open");
    check(fake::shows("Nobody") && fake::shows("9.15 m"), "the page lists them");
    keys({VK_RETURN});
    check(fake::shows("Play as Optimus Prime") && fake::shows("Put in front of me") && !fake::shows("Back to my own character"), "Optimus has his own page");
    keys({VK_DOWN, VK_RETURN});
    s = fake::now();
    check(s.model == jason && s.bodies == 2 && fake::said("Optimus Prime is here"), "put in front: he stands there, you are still you");
    check(fake::shows("Remove the ones I put here (1)"), "and can be removed here");
    keys({VK_UP, VK_RETURN});
    s = fake::now();
    check(s.model == optimus && s.visible && !s.frozen && s.bodies == 3 && fake::said("You are now Optimus Prime"), "play as: you are Optimus");
    check(fake::shows("You now") && fake::shows("Back to my own character"), "the page says so and offers the way back");
    keys({VK_RETURN});
    check(fake::now().bodies == 3 && fake::said("You are already Optimus Prime"), "picking him again changes nothing");
    keys({VK_F3});
    fake::frames(20);
    s = fake::now();
    check(s.camera && s.cameraOff > 14 && s.cameraOff < 18, "camera backs off for 9.15 m");
    check(std::fabs(s.moveRate - .45f) < .01f, "match my size: slow long steps");
    printf("    camera %.1f m away, step rate %.2f\n", s.cameraOff, s.moveRate);

    const float from = fake::now().at.y;
    check(fake::run(300) == 1, "running: how evenly he is pushed along is logged once in 130 times");
    check(fake::now().at.y - from > 300 * .008f * 4.5f, "and he runs faster than a person");
    keys({VK_F3});
    check(fake::shows("You are Optimus Prime"), "the main page knows his name");
    for (int i = 0; i < 3; i++) fake::press(VK_HOME);
    keys({VK_DOWN, VK_DOWN, VK_RETURN});
    check(fake::said("Optimus Prime is always on the Custom Characters page"), "My list sends you to his page");
    keys({VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN});
    keys({VK_DOWN, VK_RETURN});
    check(fake::shows("Play as Spider-Man"), "Spider-Man's page");
    keys({VK_RETURN});
    s = fake::now();
    check(s.model == spider && s.visible && s.bodies == 3, "from one to the other: Optimus's body is gone, yours is kept");
    keys({VK_F3});
    fake::frames(20);
    s = fake::now();
    check(s.camera && std::fabs(s.cameraOff / plain - 1.92f / 1.83f) < .02f, "camera is Spider-Man's, not Optimus's");
    check(s.moveRate > .9f, "and so are his steps");

    keys({VK_F3, VK_RETURN});  // the main page again, on Custom Characters
    keys({VK_DOWN, VK_RETURN, VK_RETURN});
    s = fake::now();
    check(s.model == spider && s.visible && !s.frozen && s.bodies == 3 && fake::said("The game refused Nobody (ViceHook.log says why)"), "a refused one leaves you as you were");
    keys({VK_DOWN, VK_DOWN});
    check(fake::shows("Back to my own character"), "back is on this page too");
    keys({VK_RETURN});
    s = fake::now();
    check(s.model == jason && s.visible && !s.frozen && s.bodies == 2, "back to your own character");
    keys({VK_F3});
    fake::frames(20);
    s = fake::now();
    check(s.camera && std::fabs(s.cameraOff / plain - 1.916f / 1.83f) < .02f, "with his own camera again");

    // The mouse: pointing picks, a click opens, a right click goes back, the wheel and the scroll bar scroll.
    keys({VK_F3, VK_END});
    float mx = 0, my = 0;
    check(fake::where("Movement", &mx, &my), "the main page shows Movement");
    fake::mouse(mx + .02f, my);
    keys({VK_RETURN});
    check(fake::shows("Walk and run speed"), "pointing at Movement picks it");
    keys({VK_BACK});
    check(fake::where("Settings", &mx, &my), "and Settings");
    fake::mouse(mx + .02f, my);
    fake::mouse(mx + .02f, my, 0, 1);
    fake::mouse(mx + .02f, my, 0, 0);
    fake::frames(20);
    check(fake::shows("Menu style") && fake::shows("Use the mouse"), "a click opens it, with the mouse's own switch");
    fake::mouse(mx + .02f, my, 0, 2);
    fake::mouse(mx + .02f, my, 0, 0);
    fake::frames(20);
    check(!fake::shows("Menu style") && fake::shows("Surprise me"), "a right click goes back");
    check(fake::where("Ambient men", &mx, &my), "the main page lists the groups of people");
    fake::mouse(mx + .02f, my, 0, 1);  // a long list
    fake::mouse(mx + .02f, my, 0, 0);
    fake::frames(60);
    float bar = 0;
    const float top = fake::listScroll(&bar);
    check(top >= 0 && top < .05f, "a long page starts at its top, with a scroll bar");
    fake::mouse(.3f, .5f, -4);
    fake::frames(60);
    const float wheeled = fake::listScroll();
    check(wheeled > top + .01f, "the wheel scrolls it down");
    printf("    scroll bar at %.3f, then %.3f\n", top, wheeled);
    fake::mouse(bar, .3f, 0, 1);
    fake::mouse(bar, .95f, 0, 1);
    fake::mouse(bar, .95f, 0, 0);
    fake::frames(30);
    check(fake::listScroll() > .98f, "dragging the bar takes it to the end");
    fake::mouse(.3f, .5f, 8);
    fake::frames(60);
    check(fake::listScroll() < .95f, "and the wheel scrolls back up");
    keys({VK_F3});

    // The search: typing opens it from any page, misspellings find who was meant, picking closes the menu.
    constexpr uint64_t lucia = 0x6B13B6B43F959856ull;
    keys({VK_F3, 'J', 'E', 'S', 'O', 'N'});
    check(fake::shows("jeson") && fake::shows("Did you mean") && fake::shows("Jason"), "typing \"jeson\" searches: did you mean Jason");
    keys({VK_BACK, VK_BACK, VK_BACK, VK_BACK, 'U', 'C', 'A', 'I'});
    check(fake::shows("jucai") || fake::shows("Lucia"), "Backspace takes letters off");
    keys({VK_ESCAPE});
    check(fake::shows("Type a name") && !fake::shows("Lucia's Dad"), "Esc empties it");
    keys({'L', 'U', 'S', 'I', 'A'});
    check(fake::shows("Lucia") && fake::shows("Leads"), "\"lusia\" finds Lucia, among the leads");
    fake::frames(30);
    check(fake::where("Close after picking", &mx, &my) == false, "(Settings isn't shown here)");
    keys({VK_ESCAPE, VK_ESCAPE});
    check(fake::shows("Search characters"), "Esc again goes back to the main page, the search at its top");
    keys({VK_END, VK_RETURN});  // Settings
    check(fake::where("Close after picking", &mx, &my), "Settings has Close after picking");
    fake::mouse(mx + .02f, my, 0, 1);
    fake::mouse(mx + .02f, my, 0, 0);
    fake::frames(20);
    keys({'L', 'U', 'S', 'I', 'A'});
    fake::frames(30);
    check(fake::shows("player_story000_00"), "the first result is highlighted: Lucia herself");
    keys({VK_RETURN});
    fake::frames(20);
    s = fake::now();
    check(s.model == lucia && fake::said("You are now Lucia"), "picking a result: you are Lucia");
    check(!fake::shows("Search characters") && !fake::shows("Type a name") && !fake::shows("lusia"), "and the menu closed by itself");
    keys({VK_F3, VK_HOME, VK_DOWN, VK_RETURN});  // the main page: Back to my own character
    check(fake::now().model == jason && !fake::shows("Search characters"), "Back to my own character closes it too");
    for (const wchar_t* f : {L"VicePeds.ini", L"ViceCel.ini", L"VicePeds.camera", L"rpf\\packs.rpf", L"Custom Characters\\loader\\list.txt",
                             L"Custom Characters\\loader\\CustomCharacters.exe"}) DeleteFileW((mods + f).c_str());
    int pictures = 0;
    WIN32_FIND_DATAW d;
    if (const HANDLE f = FindFirstFileW((mods + L"VicePeds\\*.*").c_str(), &d); f != INVALID_HANDLE_VALUE) {
        do pictures += DeleteFileW((mods + L"VicePeds\\" + d.cFileName).c_str()) ? 1 : 0;
        while (FindNextFileW(f, &d));
        FindClose(f);
    }
    check(pictures > 40, "the menu's pictures were put beside the plugin");
    FreeLibrary(GetModuleHandleW(asi.c_str()));
    DeleteFileW(asi.c_str());
    if (celMod) {
        FreeLibrary(celMod);
        DeleteFileW(celAsi.c_str());
    }
    for (const wchar_t* d : {L"rpf", L"VicePeds", L"Custom Characters\\loader", L"Custom Characters", L""}) RemoveDirectoryW((mods + d).c_str());
    if (bad) printf("%d BAD\n", bad);
    else printf("all good\n");
    return bad ? 1 : 0;
}
