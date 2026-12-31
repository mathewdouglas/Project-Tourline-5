#pragma once
/* The engine started without its launcher (#138, #141): RecompLauncher without
 * its setup runs whichever program of the ZIP the player picked, and a double
 * click on gt5.exe does the same. The engine does not know the storage folder
 * then and used to stop with "The game files were not found". Now it starts
 * tourline5.exe, which knows it or asks for it.
 *
 * Only when nothing says where the game is: no argument, no GT5P_ROOT (the
 * launcher always sets it) and no input\EMAIN.ELF in the current folder or in
 * the folders above the exe. The launcher is looked for one folder above the
 * engine (a player package) and beside it (a source build). PT5_HANDOVER=0:
 * the message, as before; it is set to 0 for the launcher's own children, so
 * the two can never start each other in a circle. */
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>

namespace pt5_handover {
inline bool is_file(const std::wstring& p)
{
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* tourline5.exe for an engine in `dir`, or empty. */
inline std::wstring launcher_of(const std::wstring& dir)
{
    const size_t cut = dir.find_last_of(L'\\');
    const wchar_t* name = cut == std::wstring::npos ? L"" : dir.c_str() + cut + 1;
    if (!_wcsicmp(name, L"runtime") && is_file(dir.substr(0, cut) + L"\\tourline5.exe")) return dir.substr(0, cut) + L"\\tourline5.exe";
    if (is_file(dir + L"\\tourline5.exe")) return dir + L"\\tourline5.exe";
    return {};
}

/* The engine of a player package whose tourline5.exe is gone: antivirus
 * programs take it away (#138). `dir` is the engine's folder. */
inline bool launcher_gone(const std::wstring& dir)
{
    const size_t cut = dir.find_last_of(L'\\');
    return cut != std::wstring::npos && !_wcsicmp(dir.c_str() + cut + 1, L"runtime") &&
           is_file(dir.substr(0, cut) + L"\\pt5-release.ini") && !is_file(dir.substr(0, cut) + L"\\tourline5.exe");
}

inline std::wstring own_folder()
{
    wchar_t self[32768];
    const DWORD n = GetModuleFileNameW(nullptr, self, 32768);
    if (!n || n >= 32768) return {};
    std::wstring dir(self, n);
    const size_t cut = dir.find_last_of(L'\\');
    if (cut == std::wstring::npos) return {};
    dir.resize(cut);
    return dir;
}

inline bool game_known(std::wstring dir)
{
    if (is_file(L"input\\EMAIN.ELF")) return true;
    for (int up = 0; up < 5; up++) {   /* as locate_project_root() */
        if (is_file(dir + L"\\input\\EMAIN.ELF")) return true;
        const size_t cut = dir.find_last_of(L'\\');
        if (cut == std::wstring::npos) break;
        dir.resize(cut);
    }
    return false;
}

/* True when the launcher took over; `code` is what this process ends with. */
inline bool run(int argc, int& code)
{
    const char* off = getenv("PT5_HANDOVER");
    const char* root = getenv("GT5P_ROOT");
    if (argc > 1 || (off && *off == '0') || (root && *root)) return false;
    const std::wstring dir = own_folder();
    if (dir.empty() || game_known(dir)) return false;
    const std::wstring exe = launcher_of(dir);
    if (exe.empty()) return false;

    /* With a console of its own (a double click) it ends at once and takes the
     * console along. Else someone reads the output and waits for the game. */
    const bool wait = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_CHAR;
    fprintf(stderr, "[GT5P] started without its launcher: tourline5.exe takes over (PT5_HANDOVER=0: not)\n");
    fflush(stderr);
    SetEnvironmentVariableW(L"PT5_HANDOVER", L"0");
    std::wstring command = L"\"" + exe + L"\"";
    const std::wstring home = exe.substr(0, exe.find_last_of(L'\\'));
    STARTUPINFOW si = {}; si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, home.c_str(), &si, &pi)) {
        fprintf(stderr, "[GT5P] tourline5.exe could not be started (Windows error %lu)\n", GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    code = 0;
    if (wait) {
        DWORD ended = 0;
        WaitForSingleObject(pi.hProcess, INFINITE);
        if (GetExitCodeProcess(pi.hProcess, &ended)) code = (int)ended;
    }
    CloseHandle(pi.hProcess);
    return true;
}
}
