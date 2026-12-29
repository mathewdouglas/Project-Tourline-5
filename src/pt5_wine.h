/* Wine / Proton runtime detection shared by src/ and launcher/.
 *
 * Uses Wine's documented ntdll!wine_get_version / wine_get_host_version
 * exports so Windows builds can avoid kernel/Windows-only paths that Wine
 * stubs or emulates expensively (Event Log polling, Windows CPU parking,
 * MEM_WRITE_WATCH page-fault storms, etc.).
 *
 *   PT5_WINE=0     force native Windows behaviour (rolls back every Wine path)
 *   PT5_WINE=1     force Wine paths (for offline/Windows testing)
 *   unset / auto   detect automatically via ntdll!wine_get_version
 */
#pragma once

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

inline const char* pt5_wine_version()
{
    static int probed = 0;
    static const char* ver = nullptr;
    if (!probed) {
        using Fn = const char* (CDECL*)();
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        auto fn = nt ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(nt, "wine_get_version"))) : nullptr;
        ver = fn ? fn() : nullptr;
        probed = 1;
    }
    return ver;
}

inline void pt5_wine_host_version(const char** sysname, const char** release)
{
    static int probed = 0;
    static const char* s_sys = nullptr;
    static const char* s_rel = nullptr;
    if (!probed) {
        using Fn = void (CDECL*)(const char**, const char**);
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        auto fn = nt ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(nt, "wine_get_host_version"))) : nullptr;
        if (fn) fn(&s_sys, &s_rel);
        probed = 1;
    }
    if (sysname) *sysname = s_sys;
    if (release) *release = s_rel;
}

inline bool pt5_wine_detected() { return pt5_wine_version() != nullptr; }

inline bool pt5_wine_active()
{
    const char* e = getenv("PT5_WINE");
    if (e && e[0] == '0' && !e[1]) return false;
    if (e && e[0] == '1' && !e[1]) return true;
    return pt5_wine_detected();
}

inline bool pt5_appimage_active()
{
    char b[8] = {};
    DWORD n = GetEnvironmentVariableA("PT5_APPIMAGE", b, (DWORD)sizeof b);
    if (n == 1 && b[0] == '0') return false;
    if (n == 1 && b[0] == '1') return true;
    return GetEnvironmentVariableA("APPIMAGE", nullptr, 0) > 1;
}

inline bool pt5_wine_describe(char* out, size_t cap)
{
    if (!out || !cap) return false;
    out[0] = '\0';
    if (!pt5_wine_active()) return false;
    const char* ver = pt5_wine_version();
    const char* sys = nullptr;
    const char* rel = nullptr;
    pt5_wine_host_version(&sys, &rel);
    if (ver && sys && rel)
        snprintf(out, cap, "Wine %s (%s %s)", ver, sys, rel);
    else if (ver && sys)
        snprintf(out, cap, "Wine %s (%s)", ver, sys);
    else if (ver)
        snprintf(out, cap, "Wine %s", ver);
    else
        snprintf(out, cap, "Wine (forced by PT5_WINE=1)");
    return true;
}
#else
inline const char* pt5_wine_version() { return nullptr; }
inline void pt5_wine_host_version(const char** sysname, const char** release)
{
    if (sysname) *sysname = nullptr;
    if (release) *release = nullptr;
}
inline bool pt5_wine_detected() { return false; }
inline bool pt5_wine_active() { return false; }
inline bool pt5_appimage_active()
{
    const char* e = getenv("PT5_APPIMAGE");
    if (e && e[0] == '0' && !e[1]) return false;
    if (e && e[0] == '1' && !e[1]) return true;
    const char* a = getenv("APPIMAGE");
    return a && a[0] != '\0';
}
inline bool pt5_wine_describe(char* out, size_t cap)
{
    if (out && cap) out[0] = '\0';
    return false;
}
#endif
