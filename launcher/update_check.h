// Update notice. At most once a day, while the game starts, a background thread
// asks GitHub for the newest release's version number. If it is newer than this
// launcher, the player is told before the game starts: now if the answer is
// already there, else at the next start. A start never waits for the answer, and
// nothing is downloaded or installed. The request carries no player data.
//
// PT5_UPDATE_CHECK=0: never check. "Check for updates.cmd" (--check-updates)
// checks at once, and turns the automatic check back on after the notice's
// "Don't check" box. Runs without UI (PT5_SETUP_UI=0) and under RecompLauncher
// (RL_SESSION), which updates the port itself, do not check.
// PT5_UPDATE_URL=<address>: ask there instead (tests).
#pragma once
#include <memory>
#ifndef PT5_UPDATE_API
#define PT5_UPDATE_API L""
#endif
#ifndef PT5_RELEASES_URL
#define PT5_RELEASES_URL L"https://github.com/mathewdouglas/Project-Tourline-5/releases/latest"
#endif
#define PT5_WIDE_VERSION L"" PT5_VERSION
namespace update_check {
using Version = std::array<int, 3>;
struct Answer { std::atomic<bool> done{false}; std::string tag; };   // tag: written before done
static std::shared_ptr<Answer> pending;
struct Info { uint64_t checked = 0, remind = 0; std::wstring latest, skip; bool off = false; };

static std::wstring address() { const auto e = env(L"PT5_UPDATE_URL"); return e.empty() ? std::wstring(PT5_UPDATE_API) : e; }
static uint64_t now() { return static_cast<uint64_t>(time(nullptr)); }
// "v0.8.1" or "0.8.1" only; anything else is not a release this can compare.
static bool parse(const std::string& s, Version& v) {
    size_t at = !s.empty() && (s[0] == 'v' || s[0] == 'V') ? 1 : 0;
    for (int i = 0; i < 3; ++i) {
        const size_t start = at; int n = 0;
        while (at < s.size() && s[at] >= '0' && s[at] <= '9' && at - start < 5) n = n * 10 + (s[at++] - '0');
        if (at == start) return false;
        v[i] = n;
        if (i < 2 && (at >= s.size() || s[at++] != '.')) return false;
    }
    return at == s.size();
}
static bool newer(const std::string& tag) {
    Version latest, mine;
    return parse(tag, latest) && parse(PT5_VERSION, mine) && latest > mine;
}
static std::string number(const std::string& tag) { return !tag.empty() && (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag; }

static Info load(const fs::path& home) {
    const auto ini = home / L"update.ini";
    const auto n = [&](const wchar_t* key) { return _wcstoui64(profile(ini, L"game", key).c_str(), nullptr, 10); };
    return {n(L"checked"), n(L"remind"), profile(ini, L"game", L"latest"), profile(ini, L"game", L"skip"), profile(ini, L"game", L"off") == L"1"};
}
static void save(const fs::path& home, const Info& i) {
    atomic_ini(home / L"update.ini", {{L"checked", std::to_wstring(i.checked)}, {L"remind", std::to_wstring(i.remind)},
                                      {L"latest", i.latest}, {L"skip", i.skip}, {L"off", i.off ? L"1" : L"0"}});
}
// The newest release's tag, or "" on any failure. Uses no launcher state: it may
// still be running when the launcher exits.
static std::string fetch(const std::wstring& url) {
    URL_COMPONENTS parts{}; parts.dwStructSize = sizeof parts;
    std::wstring host(256, L'\0'), path(2048, L'\0');
    parts.lpszHostName = host.data(); parts.dwHostNameLength = static_cast<DWORD>(host.size());
    parts.lpszUrlPath = path.data(); parts.dwUrlPathLength = static_cast<DWORD>(path.size());
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return {};
    host.resize(parts.dwHostNameLength); path.resize(parts.dwUrlPathLength);
    Internet session(WinHttpOpen(L"ProjectTourline5-launcher", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) session.h = WinHttpOpen(L"ProjectTourline5-launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) return {};
    WinHttpSetTimeouts(session.h, 5000, 5000, 5000, 5000);
    Internet connection(WinHttpConnect(session.h, host.c_str(), parts.nPort, 0));
    Internet request(connection.h ? WinHttpOpenRequest(connection.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr);
    if (!request.h || !WinHttpSendRequest(request.h, L"Accept: application/vnd.github+json", static_cast<DWORD>(-1),
                                          WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(request.h, nullptr)) return {};
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) return {};
    std::string body; char block[8192]; DWORD got = 0;
    while (body.size() < (1 << 20) && WinHttpReadData(request.h, block, sizeof block, &got) && got) body.append(block, got);
    // Quotes inside the release notes are escaped, so this matches the field only.
    const std::string field = "\"tag_name\"";
    size_t at = body.find(field);
    if (at == std::string::npos) return {};
    at = body.find_first_not_of(" \t\r\n:", at + field.size());
    if (at == std::string::npos || body[at] != '"') return {};
    const size_t end = body.find('"', at + 1);
    const auto tag = end == std::string::npos ? std::string{} : body.substr(at + 1, end - at - 1);
    Version v;
    return parse(tag, v) ? tag : std::string{};
}
static void start(const fs::path& home) {
    if (silent_errors || quiet || env(L"PT5_UPDATE_CHECK") == L"0" || !env(L"RL_SESSION").empty() || address().empty()) return;
    const auto info = load(home);
    if (info.off || (info.checked <= now() && now() - info.checked < 20 * 3600)) return;
    pending = std::make_shared<Answer>();
    std::thread([answer = pending, url = address()] {
        try { answer->tag = fetch(url); } catch (...) {}
        answer->done = true;
    }).detach();
}
// Stores an answer that has arrived. A failed check is tried again next start.
static void collect(const fs::path& home) {
    if (!pending || !pending->done) return;
    const auto answer = std::exchange(pending, nullptr);
    if (answer->tag.empty()) return;
    try { auto i = load(home); i.checked = now(); i.latest = crash_report::widen(answer->tag); save(home, i); }
    catch (const Failure&) {} catch (const std::exception&) {}
}
static void open_page() {
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", PT5_RELEASES_URL, nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        fail(L"Could not open your browser. Project Tourline 5 releases are at:\n\n" PT5_RELEASES_URL);
}
static const wchar_t* const open_link = L"Open the download page\nExtract the new version to a folder of your choice and run its tourline5.exe. "
                                        L"Your saves, settings and game data stay in your storage.";
static bool notice(const fs::path& home);
// The notice before a start. True when the player chose the download page instead of playing.
static bool offer(const fs::path& home) {
    if (silent_errors || quiet || env(L"PT5_UPDATE_CHECK") == L"0" || !env(L"RL_SESSION").empty()) return false;
    collect(home);
    auto info = load(home);
    const auto tag = crash_report::narrow(info.latest, CP_UTF8);
    // A reminder more than 3 days ahead means the PC's clock went back.
    if (info.off || !newer(tag) || info.skip == info.latest || (info.remind > now() && info.remind - now() <= 3 * 86400)) return false;
    return notice(home);
}
// The same without a start waiting for it: the launcher's window (hub.h).
static bool notice(const fs::path& home) {
    auto info = load(home);
    const auto tag = crash_report::narrow(info.latest, CP_UTF8);
    TASKDIALOG_BUTTON buttons[] = {{100, open_link}, {101, ui::is_open() ? L"Later\nYou will be reminded in 3 days." : L"Play now\nYou will be reminded in 3 days."}, {102, L"Skip this version"}};
    const std::wstring title = L"Version " + crash_report::widen(number(tag)) + L" is available";
    TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
    td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
    td.pszWindowTitle = L"Project Tourline 5 - update";
    td.pszMainInstruction = title.c_str();
    td.pszContent = L"You have version " PT5_WIDE_VERSION L".";
    td.pButtons = buttons; td.cButtons = 3; td.nDefaultButton = 101;
    td.pszVerificationText = L"Don't check for updates"; brand(td);
    int choice = IDCANCEL; BOOL never = FALSE;
    if (FAILED(task_dialog(&td, &choice, nullptr, &never))) return false;
    if (choice == 102) info.skip = info.latest;
    info.remind = now() + 3 * 86400; info.off = never;
    try { save(home, info); } catch (const Failure&) {} catch (const std::exception&) {}
    if (choice != 100) return false;
    open_page();
    return true;
}
// --check-updates. False when the check could not be made.
static bool command(const fs::path& home) {
    const auto tag = address().empty() ? std::string{} : fetch(address());
    if (tag.empty()) {
        fwprintf(stderr, L"Could not check for updates.\n");
        if (!silent_errors) message_box(L"Could not check for updates. Check your internet connection, or look at:\n\n" PT5_RELEASES_URL,
                                        L"Project Tourline 5 - update", MB_OK | MB_ICONWARNING);
        return false;
    }
    save(home, {now(), 0, crash_report::widen(tag), L"", false});
    const auto latest = crash_report::widen(number(tag));
    if (!newer(tag)) {
        fwprintf(stderr, L"Up to date: %ls (newest release: %ls).\n", PT5_WIDE_VERSION, latest.c_str());
        if (!silent_errors) message_box(L"You have the newest version (" PT5_WIDE_VERSION L").", L"Project Tourline 5 - update", MB_OK | MB_ICONINFORMATION);
        return true;
    }
    fwprintf(stderr, L"Version %ls is available; this is %ls.\n", latest.c_str(), PT5_WIDE_VERSION);
    if (silent_errors) return true;
    TASKDIALOG_BUTTON buttons[] = {{100, open_link}};
    const std::wstring title = L"Version " + latest + L" is available";
    TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
    td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
    td.pszWindowTitle = L"Project Tourline 5 - update"; td.pszMainInstruction = title.c_str();
    td.pszContent = L"You have version " PT5_WIDE_VERSION L".";
    td.pButtons = buttons; td.cButtons = 1; td.dwCommonButtons = TDCBF_CLOSE_BUTTON; brand(td);
    int choice = IDCLOSE;
    if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) fail(L"Could not open the update notice.");
    if (choice == 100) open_page();
    return true;
}
}
