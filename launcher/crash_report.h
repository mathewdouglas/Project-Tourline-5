// Crash report: after the game exits, decide whether it crashed, froze or
// stopped with an error, and offer the player a report: a ZIP of its logs,
// settings and PC details (user and PC names removed, no game files), plus a
// pre-filled GitHub issue they submit themselves. Nothing is sent by this code.
//
// PT5_CRASH_REPORT=0: no report; the old "exited with code N" message.
// PT5_CRASH_FREEZE_MS: shortest stall counted as a freeze (default 10000).
// PT5_CRASH_REPORT_URL: the new-issue page (default PT5_ISSUES_URL).
// PT5_REPORT_SETUP_LOGS=0: leave the launcher's setup/update logs (logs/*.err,
//   *.out, *.txt and RPCS3's own log) out of reports; only play.* as before.
// PT5_SETUP_REPORT=0: a setup or launcher error shows its message only, with no
//   offer to save a report (setup_failure, launcher.cpp report()).
// PT5_REPORT_WINDOWS_EVENTS=0: leave out Windows' own records of the stop
//   (Application Error/Hang events for the game, Defender detections and
//   blocks naming it; attach_windows_events).
#pragma once
#include <windows.h>
#include <winevt.h>
#include <shlobj.h>
#include <dxgi.h>
#include <intrin.h>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>
#include "../src/pt5_zip.h"
#include "../src/pt5_restart.h"
#include "../src/pt5_wine.h"
#pragma comment(lib, "advapi32.lib")   // GetUserNameW

#ifndef PT5_VERSION
#define PT5_VERSION "dev"
#endif
#ifndef PT5_REVISION
#define PT5_REVISION "unknown"
#endif
#ifndef PT5_ISSUES_URL
#define PT5_ISSUES_URL "https://github.com/mathewdouglas/Project-Tourline-5/issues/new"
#endif

namespace crash_report {
namespace fs = std::filesystem;

enum class Kind { none, crash, freeze, renderer, error, setup, manual };   // manual: made from the launcher without a stop

struct Analysis {
    Kind kind = Kind::none;
    unsigned long code = 0;
    std::string what;                 // one line: "crashed (access violation, 0xC0000005)"
    std::vector<std::string> detail;  // the log lines that explain it
    std::string milestone;            // last [milestone] line: where in the game
    unsigned long long longest_stall_ms = 0;
    std::string windows_events;       // windows-events.txt (attach_windows_events)
    std::string defender;             // one line when Defender acted on our files
    std::string minidump;             // file name and size of the game's local crash dump
};

inline std::string read_file(const fs::path& p, size_t limit = (size_t)-1) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (s.size() > limit) s.resize(limit);
    return s;
}

// The last `limit` bytes: crash and stall lines are at the end of a long log.
inline std::string read_tail(const fs::path& p, size_t limit) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return {};
    const std::streamoff size = f.tellg();
    const std::streamoff from = size > (std::streamoff)limit ? size - (std::streamoff)limit : 0;
    f.seekg(from);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// Bounded log: the first `head` bytes (boot, versions) and the last `tail`.
inline std::string bounded(const std::string& s, size_t head = 256 * 1024, size_t tail = 3 * 1024 * 1024) {
    if (s.size() <= head + tail) return s;
    return s.substr(0, head) + "\n[... " + std::to_string(s.size() - head - tail) +
           " bytes left out of this report ...]\n" + s.substr(s.size() - tail);
}

inline std::vector<std::string> lines(const std::string& s) {
    std::vector<std::string> out; size_t at = 0;
    while (at < s.size()) {
        size_t nl = s.find('\n', at); if (nl == std::string::npos) nl = s.size();
        std::string l = s.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        out.push_back(std::move(l)); at = nl + 1;
    }
    return out;
}

inline const char* exception_name(unsigned long code) {
    switch (code) {
    case 0xC0000005: return "access violation";
    case 0xC00000FD: return "stack overflow";
    case 0xC0000409: return "fail-fast / stack buffer overrun";
    case 0xC0000374: return "heap corruption";
    case 0xC000001D: return "illegal instruction";
    case 0xC0000094: return "integer divide by zero";
    case 0xC0000096: return "privileged instruction";
    case 0xC0000602: return "fail-fast exception";
    case 0xC0000017: return "out of memory";
    case 0xE06D7363: return "unhandled C++ exception";
    case 0x80000003: return "breakpoint";
    default: return nullptr;
    }
}

inline bool starts(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

inline unsigned long long freeze_threshold() {
    char b[32]; DWORD n = GetEnvironmentVariableA("PT5_CRASH_FREEZE_MS", b, sizeof b);
    return n && n < sizeof b ? strtoull(b, nullptr, 10) : 10000ull;
}

// Classify a finished run from its exit code and stderr.
inline Analysis analyze(unsigned long code, const std::string& err) {
    Analysis a; a.code = code;
    const auto ls = lines(err);
    int crash_at = -1, stall_at = -1, renderer_at = -1;
    for (int i = 0; i < (int)ls.size(); i++) {
        const auto& l = ls[i];
        if (starts(l, "[milestone]")) a.milestone = l;
        if (renderer_at < 0 && (starts(l, "[renderer-fatal] operation=") || starts(l, "[D3D12] DEVICE REMOVED"))) renderer_at = i;
        if (crash_at < 0 && (starts(l, "[GT5P] ACCESS VIOLATION") || starts(l, "[GT5P] EXCEPTION 0x"))) crash_at = i;
        // src/main.cpp write_minidump: "[GT5P]   minidump: <full path> (<n> KB)".
        // Only the file name and size go in the report; the dump stays on the PC.
        if (starts(l, "[GT5P]   minidump: ") && l.find(".dmp") != std::string::npos) {
            const std::string rest = l.substr(19);
            const size_t dmp = rest.find(".dmp");
            const size_t slash = rest.find_last_of("\\/", dmp);
            const size_t from = slash == std::string::npos ? 0 : slash + 1;
            a.minidump = "`" + rest.substr(from, dmp + 4 - from) + "`" + rest.substr(dmp + 4);
        }
        if (starts(l, "[stall] no present for ")) {
            const unsigned long long ms = strtoull(l.c_str() + 23, nullptr, 10);
            if (stall_at < 0 || ms >= a.longest_stall_ms) stall_at = i;
            if (ms > a.longest_stall_ms) a.longest_stall_ms = ms;
        }
    }
    const bool exception_code = (code & 0xF0000000u) == 0xC0000000u || code == 0xE06D7363 || code == 0x80000003;
    char hex[16]; snprintf(hex, sizeof hex, "0x%08lX", code);
    if (exception_code || crash_at >= 0) {
        a.kind = Kind::crash;
        const char* name = exception_name(code);
        a.what = std::string("crashed (") + (name ? std::string(name) + ", " : std::string()) + hex + ")";
        if (crash_at >= 0)
            for (int i = crash_at; i < (int)ls.size() && a.detail.size() < 24; i++)
                if (starts(ls[i], "[GT5P]")) a.detail.push_back(ls[i]);
        // The game names the module the fault is in (src/main.cpp report_crash):
        // a DLL's name (driver, overlay, antivirus hook) goes in the title.
        for (int i = crash_at < 0 ? (int)ls.size() : crash_at; i < (int)ls.size(); i++) {
            static const char tag[] = "[GT5P]   faulting module: ";
            if (!starts(ls[i], tag)) continue;
            std::string m = ls[i].substr(sizeof tag - 1);
            m = m.substr(0, m.find('+'));
            std::string lower = m;
            for (auto& c : lower) c = (char)tolower((unsigned char)c);
            if (!m.empty() && m.find(' ') == std::string::npos && !(starts(lower, "gt5") && lower.size() > 4 &&
                lower.compare(lower.size() - 4, 4, ".exe") == 0))
                a.what += " in " + m;
            break;
        }
    } else if (renderer_at >= 0 || code == pt5_restart::renderer_error) {
        a.kind = Kind::renderer;
        a.what = "stopped rendering (graphics device or command failure)";
        if (renderer_at >= 0) {
            a.detail.push_back(ls[renderer_at]);
            const auto hr = ls[renderer_at].find("hr=0x");
            const auto legacy = ls[renderer_at].find("(0x");
            if (hr != std::string::npos) a.what = "stopped rendering (" + ls[renderer_at].substr(hr + 3, 10) + ")";
            else if (legacy != std::string::npos) a.what = "stopped rendering " + ls[renderer_at].substr(legacy, 12);
            // Preserve the reason and validation context before the long draw summaries.
            for (int i = renderer_at + 1; i < (int)ls.size() && a.detail.size() < 24; ++i)
                if (starts(ls[i], "[renderer-") || starts(ls[i], "[DRED]") || starts(ls[i], "GPU stamp:") ||
                    starts(ls[i], "GPU:") || starts(ls[i], "Guest compiler:")) a.detail.push_back(ls[i]);
        }
    } else if (a.longest_stall_ms >= freeze_threshold()) {
        a.kind = Kind::freeze;
        a.what = "froze (no new picture for " + std::to_string(a.longest_stall_ms / 1000) + " s)";
        if (code) a.what += ", then exited with code " + std::to_string(code);
        for (int i = stall_at; i < (int)ls.size() && a.detail.size() < 24; i++)
            if (starts(ls[i], "[stall]")) a.detail.push_back(ls[i]);
    } else if (code) {
        a.kind = Kind::error;
        a.what = "exited with code " + std::to_string(code) + (code == 3 ? " (abort)" : "") + " (" + hex + ")";
        // A game script error the port could not hand to the game's own
        // handler (src/gt5p_script_error.cpp): name it, it is the cause.
        for (int i = (int)ls.size() - 1; i >= 0; i--)
            if (starts(ls[i], "[script-error] ")) {
                const auto colon = ls[i].find(": ");
                std::string msg = colon == std::string::npos ? ls[i].substr(15) : ls[i].substr(colon + 2);
                if (msg.size() > 90) msg = msg.substr(0, 90) + "...";
                a.what = "stopped on a game script error (" + msg + "), exit code " + std::to_string(code);
                for (const auto& l : ls)
                    if (starts(l, "[script-error] ") && a.detail.size() < 4) a.detail.push_back(l);
                break;
            }
        std::vector<std::string> tail;
        for (int i = (int)ls.size() - 1; i >= 0 && tail.size() < 20; i--)
            if (!ls[i].empty()) tail.push_back(ls[i]);
        a.detail.insert(a.detail.end(), tail.rbegin(), tail.rend());
    }
    for (auto& d : a.detail) if (d.size() > 400) d = d.substr(0, 400) + " ...";
    return a;
}

// ---- Privacy: user, profile and PC names out of everything in the report ----
inline std::string narrow(const std::wstring& w, UINT cp) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(cp, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(cp, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
inline std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

// setup.ini and other profile files are UTF-16 (WritePrivateProfileStringW):
// convert them, or the byte-level scrubber below would not match names in them.
inline std::string as_utf8(const std::string& s) {
    if (s.size() < 2 || (unsigned char)s[0] != 0xFF || (unsigned char)s[1] != 0xFE) return s;
    std::wstring w((s.size() - 2) / 2, L'\0');
    memcpy(w.data(), s.data() + 2, w.size() * 2);
    return narrow(w, CP_UTF8);
}

struct Scrubber {
    struct Rule { std::string from, to; bool word; };
    std::vector<Rule> rules;
    void add(const std::wstring& w, const char* to, bool word) {
        if (w.size() < 2) return;
        for (UINT cp : {CP_UTF8, CP_ACP}) {
            std::string s = narrow(w, cp);
            if (s.empty()) continue;
            rules.push_back({s, to, word});
            if (!word) {   // the same path with the other slash
                std::string t = s; std::replace(t.begin(), t.end(), '\\', '/');
                if (t != s) rules.push_back({t, to, false});
            }
        }
    }
    static bool ieq(char a, char b) {
        return (a >= 'A' && a <= 'Z' ? a + 32 : a) == (b >= 'A' && b <= 'Z' ? b + 32 : b);
    }
    static bool wordch(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || (unsigned char)c >= 0x80; }
    std::string apply(std::string s) const {
        for (const auto& r : rules) {
            std::string out; out.reserve(s.size());
            size_t i = 0;
            while (i < s.size()) {
                bool hit = i + r.from.size() <= s.size() &&
                    std::equal(r.from.begin(), r.from.end(), s.begin() + i, ieq);
                if (hit && r.word)
                    hit = (i == 0 || !wordch(s[i - 1])) &&
                          (i + r.from.size() == s.size() || !wordch(s[i + r.from.size()]));
                if (hit) { out += r.to; i += r.from.size(); }
                else out += s[i++];
            }
            s.swap(out);
        }
        return s;
    }
};

inline Scrubber scrubber() {
    Scrubber sc;
    PWSTR prof = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &prof)) && prof) {
        sc.add(prof, "%USERPROFILE%", false);
        CoTaskMemFree(prof);
    }
    wchar_t name[256]; DWORD n = 256;
    if (GetUserNameW(name, &n)) sc.add(name, "<user>", true);
    n = 256;
    if (GetComputerNameW(name, &n)) sc.add(name, "<pc>", true);
    return sc;
}

// ---- PC details ----
inline std::string system_info() {
    std::string s;
    char b[512];
    using RtlGetVersionFn = LONG (WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW os{}; os.dwOSVersionInfoSize = sizeof os;
    if (auto fn = (RtlGetVersionFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) fn(&os);
    // Windows 11 still reports 10.0; its builds start at 22000.
    const bool win11 = os.dwMajorVersion == 10 && os.dwBuildNumber >= 22000;
    snprintf(b, sizeof b, "Windows %s (%lu.%lu build %lu)\n", win11 ? "11" : os.dwMajorVersion == 10 ? "10" : "",
             os.dwMajorVersion, os.dwMinorVersion, os.dwBuildNumber); s += b;
    {
        char wine[160] = {};
        if (pt5_wine_describe(wine, sizeof wine)) {
            snprintf(b, sizeof b, "Compatibility layer: %s\n", wine);
            s += b;
        }
        if (pt5_appimage_active()) s += "Packaging: Linux AppImage\n";
    }
    int r[4]; char brand[49] = {};
    __cpuid(r, 0x80000000);
    if ((unsigned)r[0] >= 0x80000004u)
        for (int i = 0; i < 3; i++) { __cpuid(r, 0x80000002 + i); memcpy(brand + 16 * i, r, 16); }
    std::string cpu = brand; cpu.erase(0, cpu.find_first_not_of(' '));
    SYSTEM_INFO si; GetNativeSystemInfo(&si);
    snprintf(b, sizeof b, "CPU: %s (%lu logical processors)\n", cpu.c_str(), si.dwNumberOfProcessors); s += b;
    MEMORYSTATUSEX mem{}; mem.dwLength = sizeof mem; GlobalMemoryStatusEx(&mem);
    snprintf(b, sizeof b, "Memory: %.1f GB, %.1f GB free when the report was made\n",
             mem.ullTotalPhys / 1073741824.0, mem.ullAvailPhys / 1073741824.0); s += b;
    using CreateFactoryFn = HRESULT (WINAPI*)(REFIID, void**);
    if (HMODULE dx = LoadLibraryW(L"dxgi.dll")) {
        IDXGIFactory1* f = nullptr;
        auto create = (CreateFactoryFn)GetProcAddress(dx, "CreateDXGIFactory1");
        if (create && SUCCEEDED(create(__uuidof(IDXGIFactory1), (void**)&f)) && f) {
            IDXGIAdapter1* a = nullptr;
            for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
                DXGI_ADAPTER_DESC1 d{}; a->GetDesc1(&d);
                LARGE_INTEGER umd{};
                const bool ver = SUCCEEDED(a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd));
                if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                    snprintf(b, sizeof b, "GPU: %s, %.1f GB, driver %u.%u.%u.%u\n", narrow(d.Description, CP_UTF8).c_str(),
                             d.DedicatedVideoMemory / 1073741824.0,
                             ver ? HIWORD(umd.HighPart) : 0, ver ? LOWORD(umd.HighPart) : 0,
                             ver ? HIWORD(umd.LowPart) : 0, ver ? LOWORD(umd.LowPart) : 0);
                    s += b;
                }
                a->Release();
            }
            f->Release();
        }
        FreeLibrary(dx);
    }
    return s;
}

// ---- The game being played ----
// Version, game copy check (disc_check.h, GT5P_DISC_CHECK) and active mods by
// folder name (PS3_FS_OVERLAY), all set by the launcher before the start.
inline std::string game_info() {
    auto get = [](const wchar_t* key) {
        std::vector<wchar_t> b(8192);
        const DWORD n = GetEnvironmentVariableW(key, b.data(), static_cast<DWORD>(b.size()));
        return n && n < b.size() ? std::wstring(b.data(), n) : std::wstring{};
    };
    std::string s;
    const auto version = get(L"GT5P_GAME_VERSION"), copy = get(L"GT5P_DISC_CHECK"), overlay = get(L"PS3_FS_OVERLAY");
    if (!version.empty()) s += "Game version: " + narrow(version, CP_UTF8) + "\n";
    s += "Game copy: " + (copy.empty() ? std::string("not checked") : narrow(copy, CP_UTF8)) + "\n";
    std::string mods;
    for (size_t at = 0; at < overlay.size();) {
        const size_t end = std::min(overlay.find(L';', at), overlay.size());
        const auto name = fs::path(overlay.substr(at, end - at)).filename().wstring();
        if (!name.empty()) mods += (mods.empty() ? "" : ", ") + narrow(name, CP_UTF8);
        at = end + 1;
    }
    s += "Mods: " + (mods.empty() ? std::string("none") : mods) + "\n";
    return s;
}

// ---- The issue text ----
inline const char* kind_title(Kind k) {
    return k == Kind::renderer ? "Graphics error" : k == Kind::crash ? "Crash" : k == Kind::freeze ? "Freeze"
         : k == Kind::setup ? "Setup error" : k == Kind::manual ? "Problem" : "Error exit";
}

// A setup or launcher error (the message the launcher showed), as a report.
inline Analysis setup_failure(const std::string& message) {
    Analysis a; a.kind = Kind::setup; a.milestone = "launcher setup";
    for (const auto& l : lines(message)) if (!l.empty()) a.detail.push_back(l);
    std::string first = a.detail.empty() ? std::string("unknown error") : a.detail[0];
    if (first.size() > 160) first = first.substr(0, 157) + "...";
    a.what = "stopped: " + first;
    return a;
}
inline bool setup_reports_enabled() {
    wchar_t b[8]; DWORD n = GetEnvironmentVariableW(L"PT5_SETUP_REPORT", b, 8);
    return !(n && b[0] == L'0');
}

inline std::string summary(const Analysis& a, const std::string& sys, const std::string& zip_name, size_t budget = 2400,
                           const std::string& game = {}) {
    std::string s;
    if (a.kind == Kind::setup) {
        s += "**What happened:** setup " + a.what + "\n\n";
        s += "**What were you doing?** (please describe: first setup, version change, mod install, which folders you chose)\n\n\n";
    } else if (a.kind == Kind::manual) {
        s += "**What is wrong?** (please describe, and say where: menu, mode, track, car)\n\n\n";
    } else {
        s += "**What happened:** the game " + a.what + ".\n\n";
        s += "**What were you doing?** (please describe: mode, track, car, what you pressed)\n\n\n";
    }
    s += "**Where:** " + (a.milestone.empty() ? std::string("unknown") : a.milestone) + "\n\n";
    if (!a.defender.empty()) s += "**Windows Defender:** " + a.defender + "\n\n";
    if (!a.minidump.empty())
        s += "**Crash dump:** " + a.minidump + " was saved on the player's PC (logs\\crashdumps). "
             "It is not in the report; a developer may ask for it.\n\n";
    s += "**Version:** Project Tourline 5 " PT5_VERSION " (" PT5_REVISION ")\n\n";
    if (!game.empty()) s += "**Game:**\n```\n" + game + "```\n\n";
    s += "**PC:**\n```\n" + sys + "```\n\n";
    if (!a.detail.empty() && budget) {
        s += "<details><summary>Log lines</summary>\n\n```\n";
        for (const auto& d : a.detail) {
            if (d.size() + 1 > budget) { s += "...\n"; break; }
            s += d + "\n"; budget -= d.size() + 1;
        }
        s += "```\n</details>\n\n";
    }
    s += "**Report file:** please attach `" + zip_name + "` (drag it into this box).\n";
    return s;
}

inline std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}

inline std::string issue_url(const Analysis& a, const std::string& body) {
    char b[1024]; DWORD n = GetEnvironmentVariableA("PT5_CRASH_REPORT_URL", b, sizeof b);
    std::string base = n && n < sizeof b ? std::string(b, n) : std::string(PT5_ISSUES_URL);
    std::string title = std::string(kind_title(a.kind)) + ": " + a.what;
    return base + "?title=" + url_encode(title) + "&body=" + url_encode(body);
}

struct Report { fs::path zip; std::string url, body; };

// ---- Windows' own records of the stop ---------------------------------------
// Windows logs a process that crashes (Application Error 1000: faulting module,
// exception code, offset) or hangs (Application Hang 1002) even when the game's
// handler never ran (fail-fast 0xC0000409, abort, a crash on a driver thread).
// Defender logs detections, quarantines and blocks (Controlled Folder Access,
// attack surface rules) that can stop the game or setup mid-way. Both logs are
// readable without administrator rights. Only events naming our programs or the
// storage folder, within the run, are kept.
struct WinEvent { unsigned id = 0; std::string time; std::vector<std::pair<std::string, std::string>> data; };

inline std::string xml_text(std::string v) {
    static const std::pair<const char*, const char*> ents[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
    for (const auto& [from, to] : ents)
        for (size_t at = 0; (at = v.find(from, at)) != std::string::npos; at += strlen(to)) v.replace(at, strlen(from), to);
    return v;
}
inline WinEvent parse_event(const std::string& x) {
    WinEvent e;
    if (const auto i = x.find("<EventID"); i != std::string::npos) e.id = (unsigned)strtoul(x.c_str() + x.find('>', i) + 1, nullptr, 10);
    if (const auto t = x.find("SystemTime='"); t != std::string::npos) e.time = x.substr(t + 12, 19);
    for (size_t at = 0; (at = x.find("<Data", at)) != std::string::npos; ) {
        const size_t close = x.find('>', at);
        if (close == std::string::npos) break;
        std::string name;
        if (const auto n = x.find("Name='", at); n != std::string::npos && n < close) name = x.substr(n + 6, x.find('\'', n + 6) - n - 6);
        std::string value;
        if (x[close - 1] != '/') {
            const size_t end = x.find("</Data>", close);
            if (end == std::string::npos) break;
            value = xml_text(x.substr(close + 1, end - close - 1));
            at = end + 7;
        } else at = close + 1;
        if (name.empty()) name = "Data" + std::to_string(e.data.size());
        e.data.emplace_back(name, value);
    }
    return e;
}
inline std::string event_field(const WinEvent& e, const char* name) {
    for (const auto& [k, v] : e.data) if (k == name) return v;
    return {};
}
// Newest first, at most max, from channel, matching the XPath.
// wevtapi.dll is loaded dynamically so Wine prefixes without full Event Log
// exports never fail to start tourline5.exe.
inline std::vector<WinEvent> query_events(const wchar_t* channel, const std::wstring& xpath, size_t max = 32) {
    std::vector<WinEvent> out;
    using QueryFn = EVT_HANDLE(WINAPI*)(EVT_HANDLE, LPCWSTR, LPCWSTR, DWORD);
    using NextFn = BOOL(WINAPI*)(EVT_HANDLE, DWORD, PEVT_HANDLE, DWORD, DWORD, PDWORD);
    using RenderFn = BOOL(WINAPI*)(EVT_HANDLE, EVT_HANDLE, DWORD, DWORD, PVOID, PDWORD, PDWORD);
    using CloseFn = BOOL(WINAPI*)(EVT_HANDLE);
    struct Wevt {
        HMODULE dll = nullptr;
        QueryFn query = nullptr; NextFn next = nullptr; RenderFn render = nullptr; CloseFn close = nullptr;
        Wevt() {
            dll = LoadLibraryExW(L"wevtapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!dll) return;
            query = reinterpret_cast<QueryFn>(reinterpret_cast<void*>(GetProcAddress(dll, "EvtQuery")));
            next = reinterpret_cast<NextFn>(reinterpret_cast<void*>(GetProcAddress(dll, "EvtNext")));
            render = reinterpret_cast<RenderFn>(reinterpret_cast<void*>(GetProcAddress(dll, "EvtRender")));
            close = reinterpret_cast<CloseFn>(reinterpret_cast<void*>(GetProcAddress(dll, "EvtClose")));
        }
        bool ok() const { return query && next && render && close; }
    };
    static const Wevt wevt;
    if (!wevt.ok()) return out;
    EVT_HANDLE q = wevt.query(nullptr, channel, xpath.c_str(), EvtQueryChannelPath | EvtQueryReverseDirection);
    if (!q) return out;
    EVT_HANDLE h[8]; DWORD got = 0;
    while (out.size() < max && wevt.next(q, 8, h, 1000, 0, &got)) {
        for (DWORD i = 0; i < got; i++) {
            DWORD used = 0, props = 0;
            wevt.render(nullptr, h[i], EvtRenderEventXml, 0, nullptr, &used, &props);
            std::wstring xml(used / sizeof(wchar_t) + 1, L'\0');
            if (wevt.render(nullptr, h[i], EvtRenderEventXml, (DWORD)(xml.size() * sizeof(wchar_t)), xml.data(), &used, &props) &&
                out.size() < max)
                out.push_back(parse_event(narrow(xml.c_str(), CP_UTF8)));
            wevt.close(h[i]);
        }
    }
    wevt.close(q);
    return out;
}
inline std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

// Adds Windows' records from the last window_ms to a: windows-events.txt, the
// faulting module/exception when the game's own handler left none, and a
// Defender line. pid: the game's process (0: match by program name only).
// wait_ms: Windows writes the crash record shortly after the process ends, so
// a crash exit polls for it this long.
inline void attach_windows_events(Analysis& a, unsigned long long window_ms, unsigned long pid, const fs::path& data,
                                  unsigned wait_ms = 0) {
    wchar_t b[8]; DWORD n = GetEnvironmentVariableW(L"PT5_REPORT_WINDOWS_EVENTS", b, 8);
    if (n && b[0] == L'0') return;
    if (pt5_wine_active() && !(n && b[0] == L'1')) return;
    if (window_ms < 60000) window_ms = 60000;
    if (window_ms > 86400000ull) window_ms = 86400000ull;
    const std::wstring when = L"TimeCreated[timediff(@SystemTime) <= " + std::to_wstring(window_ms) + L"]";
    static const char* programs[] = {"gt5.exe", "gt5_211.exe", "tourline5.exe", "rpcs3.exe"};
    const std::string folder = lower(narrow(data.wstring(), CP_UTF8));
    auto ours = [&](const WinEvent& e) {
        for (const auto& [k, v] : e.data) {
            const auto l = lower(v);
            if (!folder.empty() && l.find(folder) != std::string::npos) return true;
            for (const char* p : programs) if (l == p || l.find(std::string("\\") + p) != std::string::npos) return true;
        }
        return false;
    };
    auto line = [](const WinEvent& e) {
        std::string s = e.time + "Z  event " + std::to_string(e.id) + "\r\n";
        for (const auto& [k, v] : e.data) if (!v.empty()) s += "    " + k + ": " + v + "\r\n";
        return s;
    };
    std::string text;
    // Application Error (1000) and Application Hang (1002) for our programs.
    bool module_named = a.what.find(" in ") != std::string::npos;
    auto app_of = [](const WinEvent& e) {
        return lower(event_field(e, "AppName").empty() ? (e.data.empty() ? std::string() : e.data[0].second) : event_field(e, "AppName"));
    };
    std::vector<WinEvent> app_events;
    for (unsigned waited = 0;; waited += 250) {
        app_events = query_events(L"Application", L"*[System[(EventID=1000 or EventID=1002) and " + when + L"]]");
        bool found = false;
        for (const auto& e : app_events) {
            const std::string proc = event_field(e, "ProcessId");
            found |= (app_of(e) == "gt5.exe" || app_of(e) == "gt5_211.exe") && (!pid || strtoul(proc.c_str(), nullptr, 0) == pid);
        }
        if (found || waited >= wait_ms) break;
        Sleep(250);
    }
    for (const auto& e : app_events) {
        const std::string app = app_of(e);
        bool program = false;
        for (const char* p : programs) program |= app == p;
        if (!program) continue;
        const std::string proc = event_field(e, "ProcessId");
        const bool same = pid && !proc.empty() && strtoul(proc.c_str(), nullptr, 0) == pid;
        if (pid && !proc.empty() && !same && app != "tourline5.exe") continue;
        text += (e.id == 1000 ? "Application Error (crash)\r\n" : "Application Hang\r\n") + line(e);
        if (e.id == 1000 && (same || !pid) && (app == "gt5.exe" || app == "gt5_211.exe")) {
            const std::string mod = event_field(e, "ModuleName"), code = event_field(e, "ExceptionCode");
            a.detail.push_back("[windows] Application Error: " + mod + "+0x" + event_field(e, "FaultingOffset") +
                               ", exception 0x" + code);
            if (a.kind == Kind::error && !code.empty()) {   // no handler output: a crash Windows saw
                const unsigned long c = strtoul(code.c_str(), nullptr, 16);
                const char* name = exception_name(c);
                char hex[16]; snprintf(hex, sizeof hex, "0x%08lX", c);
                a.kind = Kind::crash;
                a.what = std::string("crashed (") + (name ? std::string(name) + ", " : std::string()) + hex + ")";
                module_named = false;
            }
            const std::string lm = lower(mod);
            if (!module_named && !mod.empty() && lm != "gt5.exe" && lm != "gt5_211.exe" && lm != "unknown") {
                a.what += " in " + mod;
                module_named = true;
            }
        }
    }
    // Defender: detections (1006/1015/1116-1119) and blocks (ASR 1121/1122,
    // Controlled Folder Access 1123/1124) naming our programs or storage.
    for (const auto& e : query_events(L"Microsoft-Windows-Windows Defender/Operational",
             L"*[System[(EventID=1006 or EventID=1015 or EventID=1116 or EventID=1117 or EventID=1118 or EventID=1119"
             L" or EventID=1121 or EventID=1122 or EventID=1123 or EventID=1124) and " + when + L"]]")) {
        if (!ours(e)) continue;
        text += "Windows Defender\r\n" + line(e);
        if (a.defender.empty()) {
            const bool cfa = e.id == 1123 || e.id == 1124, asr = e.id == 1121 || e.id == 1122;
            std::string what = cfa ? "Controlled Folder Access blocked a write" : asr ? "an attack surface reduction rule blocked it"
                                   : "detected or quarantined a file";
            std::string path = event_field(e, "Path");
            if (path.empty()) path = event_field(e, "Process Name");
            std::string threat = event_field(e, "Threat Name");
            a.defender = what + " (event " + std::to_string(e.id) + (threat.empty() ? "" : ", " + threat) +
                         (path.empty() ? "" : ", " + path) + ")";
            a.detail.push_back("[windows] Defender: " + a.defender);
        }
    }
    if (!text.empty())
        a.windows_events = "Windows event log records for this run (times UTC):\r\n\r\n" + text;
}

// The launcher's other logs: setup, package install, decryption, unpacking,
// mods (logs/<step>.err/.out, setup.err, ...) and the setup-owned RPCS3's own
// log, under logs/ in the ZIP, newest first, with an index of sizes and times
// so a reader can tell an old log from this run's. Each is cut to its start
// and end; the whole set stops at 8 MB. PT5_REPORT_SETUP_LOGS=0 leaves them out.
inline void add_setup_logs(std::vector<pt5_zip::Entry>& e, const fs::path& data, const Scrubber& sc) {
    wchar_t b[8]; DWORD n = GetEnvironmentVariableW(L"PT5_REPORT_SETUP_LOGS", b, 8);
    if (n && b[0] == L'0') return;
    struct Log { fs::path path; std::string name; fs::file_time_type time; uintmax_t size; };
    std::vector<Log> logs;
    std::error_code ec;
    for (fs::directory_iterator it(data / L"logs", ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const auto ext = it->path().extension().wstring();
        if (ext != L".err" && ext != L".out" && ext != L".txt" && ext != L".log") continue;
        const auto name = narrow(it->path().filename().wstring(), CP_UTF8);
        if (name == "play.err" || name == "play.out" || name == "launcher-start.txt") continue;
        logs.push_back({it->path(), "logs/" + name, it->last_write_time(ec), it->file_size(ec)});
    }
    for (const wchar_t* tools : {L"tools", L"tools-v211"}) {
        const fs::path p = data / tools / L"rpcs3" / L"log" / L"RPCS3.log";
        if (fs::is_regular_file(p, ec))
            logs.push_back({p, "logs/rpcs3-" + narrow(tools, CP_UTF8) + ".log", fs::last_write_time(p, ec), fs::file_size(p, ec)});
    }
    std::sort(logs.begin(), logs.end(), [](const Log& x, const Log& y) { return x.time > y.time; });
    std::string index = "Launcher logs in this report (newest first; times are this PC's clock):\r\n";
    size_t budget = 8u << 20;
    for (const auto& l : logs) {
        const auto t = std::chrono::clock_cast<std::chrono::system_clock>(l.time);
        const std::time_t tt = std::chrono::system_clock::to_time_t(t);
        std::tm tm{}; localtime_s(&tm, &tt);
        char when[32]; std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm);
        std::string text = budget ? bounded(read_file(l.path), 64 * 1024, 448 * 1024) : std::string();
        if (text.size() > budget) text = text.substr(text.size() - budget);
        index += std::string(when) + "  " + std::to_string(l.size) + " bytes  " + l.name +
                 (text.empty() && l.size ? "  (left out: report size limit)" : "") + "\r\n";
        if (text.empty()) continue;
        budget -= text.size();
        e.push_back({l.name, sc.apply(as_utf8(text))});
    }
    if (!logs.empty()) e.push_back({"logs/index.txt", index});
}

// Write <data>/logs/reports/<kind>-<time>.zip. Throws std::exception on failure.
// game_root: the running version's own folder (2.11 keeps its setup.ini under
// targets/); empty means data. Reports used to copy the top-level setup.ini,
// which named 01.04 for a 2.11 run (issue #28).
inline Report write(const fs::path& data, const Analysis& a, const fs::path& game_root = {}) {
    const Scrubber sc = scrubber();
    SYSTEMTIME st; GetLocalTime(&st);
    char stamp[64];
    snprintf(stamp, sizeof stamp, "%s-%04u%02u%02u-%02u%02u%02u", a.kind == Kind::renderer ? "graphics" : a.kind == Kind::crash ? "crash" : a.kind == Kind::freeze ? "freeze" : a.kind == Kind::setup ? "setup" : a.kind == Kind::manual ? "report" : "error",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    const fs::path dir = data / L"logs" / L"reports";
    fs::create_directories(dir);
    Report r; r.zip = dir / (std::string(stamp) + ".zip");
    // Two stops in one second (a quick restart) must not overwrite a report.
    for (int n = 2; fs::exists(r.zip) && n < 100; n++) r.zip = dir / (std::string(stamp) + "-" + std::to_string(n) + ".zip");
    const std::string sys = sc.apply(system_info()), game = sc.apply(game_info());
    Analysis shown = a;
    for (auto& d : shown.detail) d = sc.apply(d);
    shown.milestone = sc.apply(shown.milestone);
    // GitHub refuses very long new-issue links; the full logs are in the ZIP.
    for (size_t budget : {2400u, 1200u, 500u, 0u}) {
        r.body = summary(shown, sys, r.zip.filename().string(), budget, game);
        r.url = issue_url(shown, r.body);
        if (r.url.size() <= 7000) break;
    }
    std::vector<pt5_zip::Entry> e;
    e.push_back({"README.txt",
        "Project Tourline 5 problem report. It holds the game's logs from the run that\r\n"
        "failed, your settings and basic PC details. Your Windows user name, profile\r\n"
        "folder and PC name were replaced before it was written; no game files, saves\r\n"
        "or screenshots are included. Open the files to check before sharing.\r\n"});
    e.push_back({"summary.md", r.body});
    e.push_back({"system.txt", sys + game + "Exit code: "+ std::to_string(a.code) + "\nLauncher: " PT5_VERSION " (" PT5_REVISION ")\n"});
    for (const char* name : {"play.err", "play.out", "launcher-start.txt"}) {
        const fs::path p = data / L"logs" / name;
        if (fs::is_regular_file(p)) e.push_back({name, sc.apply(as_utf8(bounded(read_file(p))))});
    }
    add_setup_logs(e, data, sc);
    if (!a.windows_events.empty()) e.push_back({"windows-events.txt", sc.apply(a.windows_events)});
    for (const wchar_t* name : {L"gt5p_settings.toml", L"setup.ini"}) {
        const fs::path p = (name == std::wstring(L"setup.ini") && !game_root.empty() ? game_root : data) / name;
        if (fs::is_regular_file(p)) e.push_back({narrow(name, CP_UTF8), sc.apply(as_utf8(read_file(p, 256 * 1024)))});
    }
    const fs::path tmp = r.zip.wstring() + L".part";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) throw std::runtime_error("could not create the report file");
    bool ok = pt5_zip::write(f, e);
    if (fclose(f)) ok = false;
    if (!ok) { std::error_code ec; fs::remove(tmp, ec); throw std::runtime_error("could not write the report file"); }
    fs::rename(tmp, r.zip);
    return r;
}

inline bool enabled() {
    wchar_t b[8]; DWORD n = GetEnvironmentVariableW(L"PT5_CRASH_REPORT", b, 8);
    return !(n && b[0] == L'0');
}

}  // namespace crash_report
