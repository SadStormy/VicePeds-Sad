// mods\CustomCharacters.dll: has the characters in mods\Custom Characters put into the game's archives before the game
// starts. VODKA loads the .dll files in mods in order of their names, before the game: this one comes before
// vicerpf_mods.dll, which lists the changed archives (mods\rpf) as it loads, so it finds what was just written.
// The work is done by a program of its own (src/main.rs), and this waits for it: 0.02 s when nothing changed. If that
// program is missing, fails or hangs, the game starts without it.
#include <windows.h>
#include <winternl.h>

#include <string>

#include "custom.h"

namespace {

constexpr DWORD kLongestMs = 120000;

// The process's own command line, from its PEB: VODKA answers GetCommandLineW with the game's.
std::wstring commandLine() {
    auto peb = reinterpret_cast<PEB*>(NtCurrentTeb()->ProcessEnvironmentBlock);
    if (!peb || !peb->ProcessParameters) return GetCommandLineW();
    const UNICODE_STRING& s = peb->ProcessParameters->CommandLine;
    return std::wstring(s.Buffer, s.Length / sizeof(wchar_t));
}

DWORD WINAPI warnCelMissingThread(LPVOID) {
    MessageBoxW(
        nullptr,
        L"VicePeds requires the Cel Shading Core mod (ViceCel.asi) before launching GTA VI.\n\n"
        L"Copy ViceCel.asi (and ViceCel\\cel_core.hlsl) into your VODKA\\mods folder, then launch the game again.",
        L"VicePeds — Cel Shading Core Mod Required",
        MB_OK | MB_ICONWARNING | MB_TOPMOST);
    return 0;
}

// Pre-launch dependency gate: VicePeds requires ViceCel.asi (Cel Shading Core mod) before launching GTA VI.
void verifyCelShadingCoreInstalled(const std::wstring& mods) {
    const std::wstring celPath = mods + L"\\ViceCel.asi";
    const std::wstring marker = mods + L"\\Custom Characters\\loader\\missing_cel.txt";
    if (GetFileAttributesW(celPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        DeleteFileW(marker.c_str());
        return;
    }
    CreateDirectoryW((mods + L"\\Custom Characters").c_str(), nullptr);
    CreateDirectoryW((mods + L"\\Custom Characters\\loader").c_str(), nullptr);
    if (HANDLE f = CreateFileW(marker.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        f != INVALID_HANDLE_VALUE) {
        static const char kMsg[] =
            "REQUIRED: VicePeds requires ViceCel.asi (Cel Shading Core mod) in mods\\ before launching GTA VI.\r\n"
            "Install ViceCel.asi, ViceCel\\cel_core.hlsl, ViceMaterials.dll, and ViceMaterials.asi from VicePeds-Mod into your VODKA mods folder.\r\n";
        DWORD written = 0;
        WriteFile(f, kMsg, static_cast<DWORD>(sizeof(kMsg) - 1), &written, nullptr);
        CloseHandle(f);
    }
    wchar_t headless[8]{};
    if (GetEnvironmentVariableW(L"VICEPEDS_HEADLESS", headless, 8) == 0) {
        // Show warning outside DllMain's OS loader lock to avoid deadlocking VODKA startup.
        if (HANDLE th = CreateThread(nullptr, 0, &warnCelMissingThread, nullptr, 0, nullptr)) {
            CloseHandle(th);
        }
    }
}

void loadCharacters(HINSTANCE self) {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    const std::wstring mods = std::wstring(path, n).substr(0, std::wstring(path, n).find_last_of(L"\\/"));
    verifyCelShadingCoreInstalled(mods);
    const std::wstring dir = mods + L"\\Custom Characters\\loader", exe = dir + L"\\CustomCharacters.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::wstring line = L"\"" + exe + L"\" load --mods \"" + mods + L"\"";
    SetEnvironmentVariableW(L"CUSTOMCHARACTERS_LINE", commandLine().c_str());  // names the game folder
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi);
    SetEnvironmentVariableW(L"CUSTOMCHARACTERS_LINE", nullptr);
    if (!ok) return;
    if (WaitForSingleObject(pi.hProcess, kLongestMs) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        // Jason and Lucia set in the F3 menu: normally built while the game ran and put in as it closed. When that
        // wasn't finished, now (tools/characters/places.py), before the loader: it builds on what that puts in.
        custom::init(self);
        custom::finishPlaces(15 * 60 * 1000);
        loadCharacters(self);
    }
    return TRUE;
}
