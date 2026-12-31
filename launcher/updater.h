// The launcher updates itself: it downloads the release's ZIP, checks it, puts the files in place and starts again.
//
// Only when the player asks for it ("Update now"), or has turned on "Update by itself" (update.ini, auto=1).
// Where it cannot work the notice offers the download page, as before: under RecompLauncher (it updates the port),
// in the AppImage (its files cannot be changed), in a folder Windows does not let us write in, in a folder that is
// not an unpacked player ZIP, and without Windows' tar.exe. PT5_SELF_UPDATE=0 turns all of it off.
//
// What is trusted: the answer of the address the launcher was built with (GitHub, over HTTPS) names the ZIP, its size
// and its SHA-256. The ZIP must come from this project's releases and match both, and its version must be newer.
//
// Everything happens in <launcher folder>\.update, on the same drive, so files are only renamed into place:
//   new\        the unpacked ZIP. Complete and checked before anything is touched.
//   old\        the files it replaces.
//   journal.txt written before the first rename: R <file> replaced, A <file> added, D <file> no longer shipped.
// tourline5.exe goes last. When a step fails, everything is put back. When the PC goes off in between, the next start
// puts it back (recover), or finishes when only the clean-up was left. Only files a release lists are touched
// (player-files.txt), never the player's own; saves, settings and game data are in the storage folder.
#pragma once
#include <set>

namespace self_update {
struct Restarting {};                                       // the new launcher runs already: leave quietly
static std::wstring arguments;                              // what this start was asked for, for the new launcher
static std::wstring news;                                   // "Updated to version ...", for the window
// The environment this launcher was started with: a start of the game adds to it, and the new launcher would take
// those for the player's own.
static std::vector<wchar_t> environment;
static void remember_environment() {
    const wchar_t* e = GetEnvironmentStringsW(); if (!e) return;
    const wchar_t* end = e; while (*end) end += wcslen(end) + 1;
    environment.assign(e, end + 1); FreeEnvironmentStringsW(const_cast<wchar_t*>(e));
}
static std::string number(const std::string& tag) { return !tag.empty() && (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag; }
struct Release { std::string tag, url, sha256; uint64_t bytes = 0; };

// ---- as much JSON as GitHub's answer needs -------------------------------------------------------------
struct Json {
    enum Kind { none, text, number, list, object } kind = none;
    std::string s; std::vector<Json> items; std::vector<std::pair<std::string, Json>> fields;
    const Json* get(const char* key) const { for (const auto& [k, v] : fields) if (k == key) return &v; return nullptr; }
    std::string string(const char* key) const { const auto* v = get(key); return v && v->kind == text ? v->s : std::string{}; }
    uint64_t whole(const char* key) const { const auto* v = get(key); return v && v->kind == number ? _strtoui64(v->s.c_str(), nullptr, 10) : 0; }
};
class Parser {
    const std::string& t; size_t at = 0;
    void space() { while (at < t.size() && (t[at] == ' ' || t[at] == '\t' || t[at] == '\r' || t[at] == '\n')) ++at; }
    bool take(char c) { space(); if (at < t.size() && t[at] == c) { ++at; return true; } return false; }
    bool text(std::string& out) {
        if (!take('"')) return false;
        while (at < t.size() && t[at] != '"') {
            char c = t[at++];
            if (c == '\\') {
                if (at >= t.size()) return false;
                c = t[at++];
                if (c == 'u') { if (t.size() - at < 4) return false; at += 4; c = '?'; }   // not needed in the fields used
                else if (c == 'n' || c == 'r' || c == 't' || c == 'b' || c == 'f') c = ' ';
            }
            out += c;
        }
        return at++ < t.size();
    }
    bool value(Json& v, int depth) {
        if (depth > 32) return false;
        space(); if (at >= t.size()) return false;
        if (t[at] == '"') { v.kind = Json::text; return text(v.s); }
        if (take('{')) {
            v.kind = Json::object; if (take('}')) return true;
            do { std::string k; Json x; if (!text(k) || !take(':') || !value(x, depth + 1)) return false; v.fields.push_back({std::move(k), std::move(x)}); } while (take(','));
            return take('}');
        }
        if (take('[')) {
            v.kind = Json::list; if (take(']')) return true;
            do { Json x; if (!value(x, depth + 1)) return false; v.items.push_back(std::move(x)); } while (take(','));
            return take(']');
        }
        const size_t from = at;   // a number, true, false or null
        while (at < t.size() && (isalnum(static_cast<unsigned char>(t[at])) || t[at] == '-' || t[at] == '+' || t[at] == '.')) ++at;
        v.s = t.substr(from, at - from); v.kind = !v.s.empty() && isdigit(static_cast<unsigned char>(v.s[0])) ? Json::number : Json::none;
        return at > from;
    }
public:
    explicit Parser(const std::string& text) : t(text) {}
    bool parse(Json& v) { if (!value(v, 0)) return false; space(); return at == t.size(); }
};

// Files of a release may only come from here. PT5_UPDATE_URL (tests): from that address's server.
static std::wstring allowed() {
    if (const auto e = env(L"PT5_UPDATE_URL"); !e.empty()) return e.substr(0, e.find(L'/', e.find(L"://") + 3) + 1);
    std::wstring r = PT5_RELEASES_URL; const std::wstring end = L"latest";
    return r.size() > end.size() && r.compare(r.size() - end.size(), end.size(), end) == 0 ? r.substr(0, r.size() - end.size()) + L"download/" : L"";
}
// The player ZIP named in the answer, or an empty tag when it is not there or not described well enough to be checked.
static Release release_in(const std::string& body) {
    Json j; if (!Parser(body).parse(j)) return {};
    Release r{j.string("tag_name")}; const auto* assets = j.get("assets");
    if (r.tag.empty() || !assets) return {};
    for (const auto& a : assets->items) {
        if (a.string("name") != "project-tourline-5-" + r.tag + "-windows-x64.zip") continue;
        const auto digest = a.string("digest");
        r.url = a.string("browser_download_url"); r.bytes = a.whole("size"); r.sha256 = digest.rfind("sha256:", 0) == 0 ? digest.substr(7) : "";
        const auto from = crash_report::narrow(allowed(), CP_UTF8);
        const bool hex = r.sha256.size() == 64 && r.sha256.find_first_not_of("0123456789abcdef") == std::string::npos;
        if (from.empty() || r.url.rfind(from, 0) != 0 || r.url.find("..") != std::string::npos || !hex || r.bytes < 1024 || r.bytes > (2ull << 30)) return {};
        return r;
    }
    return {};
}

// ---- the launcher's folder --------------------------------------------------------------------------------
static fs::path work() { return install / L".update"; }
static const wchar_t* const list_name = L"player-files.txt";
static bool link(const fs::path& p) { const DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_REPARSE_POINT; }
static bool there(const fs::path& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
// Why it cannot update itself here; empty: it can.
static std::wstring obstacle() {
    if (env(L"PT5_SELF_UPDATE") == L"0") return L"turned off";
    if (!env(L"RL_SESSION").empty()) return L"RecompLauncher updates it";
    if (pt5_appimage_active()) return L"the AppImage is updated as a whole";
    std::error_code e;
    if (!fs::is_regular_file(install / list_name, e) || !fs::is_regular_file(install / L"release.ini", e)) return L"not an unpacked player ZIP";
    if (link(install) || link(work())) return L"the folder is a link";
    if (mods::tar_path().empty() && !mods::own_unzip()) return L"tar.exe is missing";
    const auto probe = install / (L".tourline5-" + unique_name());
    Handle test(CreateFileW(probe.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    return test.h == INVALID_HANDLE_VALUE ? L"the folder cannot be written in" : L"";
}
static void clear_work() {
    const auto w = work(); std::error_code e;
    if (!there(w)) return;
    if (link(w)) fail(L"This folder is a link; remove it by hand: " + w.wstring());
    for (const auto& entry : fs::recursive_directory_iterator(w)) if (link(entry.path())) fail(L"This folder contains a link; remove it by hand: " + w.wstring());
    DeleteFileW((w / L"journal.txt").c_str());              // from here on nothing in it is needed
    for (int i = 0;; ++i) { fs::remove_all(w, e); if (!e || i == 20) return; Sleep(100); }   // the old launcher may still be closing
}
// "licenses/x.txt" -> a path below the launcher's folder. False for anything else.
static bool inside(const std::string& name, fs::path& out) {
    if (name.empty() || name.size() > 200 || name.find_first_of("\\:*?\"<>|") != std::string::npos || name[0] == '/') return false;
    for (const char c : name) if (static_cast<unsigned char>(c) < 32) return false;
    out = fs::path(crash_report::widen(name)).make_preferred();
    for (const auto& part : out) if (part == L".." || part == L"." || part.empty() || _wcsicmp(part.c_str(), L".update") == 0) return false;
    return true;
}
static std::vector<fs::path> list_in(const fs::path& folder) {
    std::vector<fs::path> r; std::ifstream f(folder / list_name, std::ios::binary); std::string l; fs::path p;
    while (std::getline(f, l)) { if (!l.empty() && l.back() == '\r') l.pop_back(); if (!l.empty() && r.size() < 5000 && inside(l, p)) r.push_back(p); }
    return r;
}
static void move(const fs::path& from, const fs::path& to) {
    fs::create_directories(to.parent_path());
    for (int i = 0;; ++i) {   // an antivirus may hold a new file for a moment
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) return;
        const DWORD e = GetLastError();
        if (i == 30 || (e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED && e != ERROR_LOCK_VIOLATION))
            fail(L"Windows did not let the update move " + from.filename().wstring() + L" (error " + std::to_wstring(e) + L"). Close other programs that use this folder, then try again.");
        Sleep(100);
    }
}
// One launcher at a time: held while the folder is changed. Windows removes the file with the handle.
static HANDLE hold() { return CreateFileW((work() / L"busy").c_str(), GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr); }
struct Step { char what; fs::path file; };
static std::vector<Step> journal() {
    std::vector<Step> r; std::ifstream f(work() / L"journal.txt", std::ios::binary); std::string l; fs::path p;
    while (std::getline(f, l)) if (l.size() > 2 && l[1] == ' ' && strchr("RAD", l[0]) && inside(l.substr(2), p)) r.push_back({l[0], p});
    return r;
}
// Puts back whatever was moved. Safe to run again.
static void put_back(const std::vector<Step>& steps) {
    const auto old = work() / L"old", fresh = work() / L"new", away = work() / L"undone";
    for (auto s = steps.rbegin(); s != steps.rend(); ++s) {
        const auto here = install / s->file;
        if (s->what == 'A') { if (there(here) && !there(fresh / s->file)) move(here, away / s->file); continue; }
        if (!there(old / s->file)) continue;                // never moved
        if (there(here)) move(here, away / s->file);
        move(old / s->file, here);
    }
}
static void swap_in(const std::vector<Step>& steps) {
    const auto old = work() / L"old", fresh = work() / L"new";
    const auto broken = env(L"PT5_UPDATE_FAIL");            // tests: stop before this file, "!" in front: as a power cut
    for (const auto& s : steps) {
        if (!broken.empty() && s.file == fs::path(broken.substr(broken[0] == L'!')).make_preferred()) { if (broken[0] == L'!') TerminateProcess(GetCurrentProcess(), 9); fail(L"The update stopped (test)."); }
        if (s.what != 'A') move(install / s.file, old / s.file);
        if (s.what != 'D') move(fresh / s.file, install / s.file);
    }
}
// At every start, before anything else looks at the folder. An update that was cut off is put back; one that was done
// is cleaned up. The version now in place ("Updated to ...") when this start comes from an update.
static std::wstring recover(DWORD updated_by) {
    if (updated_by) if (Handle p(OpenProcess(SYNCHRONIZE, FALSE, updated_by)); p.h) WaitForSingleObject(p.h, 15000);
    if (!there(work()) || link(work())) return {};
    Handle busy(hold());
    if (busy.h == INVALID_HANDLE_VALUE) wrong(L"Project Tourline 5 is being updated.\n\nWait until that has finished, then start it again.");
    if (const auto steps = journal(); !steps.empty()) {
        bool done = true;
        for (const auto& s : steps) if (s.what != 'D' ? there(work() / L"new" / s.file) || !there(install / s.file) : there(install / s.file)) done = false;
        if (!done) { put_back(steps); fwprintf(stderr, L"[update] an update that was cut off was put back\n"); }
    }
    CloseHandle(busy.h); busy.h = INVALID_HANDLE_VALUE;
    try { clear_work(); } catch (const Failure&) {} catch (const std::exception&) {}   // tried again at the next start
    return updated_by ? L"Updated to version " PT5_WIDE_VERSION : L"";
}

// ---- the update --------------------------------------------------------------------------------------------
static void unpack(const fs::path& zip, const Release& r, CopyState& state) {
    const auto fresh = work() / L"new";
    fs::create_directories(fresh);
    if (mods::own_unzip()) {
        std::atomic<uint64_t> done{0};
        const auto why = unzip::extract(zip, fresh, state.cancel, done);
        if (state.cancel) throw Cancelled{};
        if (!why.empty()) fail(L"The new version could not be unpacked. " + why);
    } else { Handle job(INVALID_HANDLE_VALUE), process(INVALID_HANDLE_VALUE);
      start_child(mods::tar_path(), L"-xf " + quote(zip) + L" -C " + quote(fresh), fresh, L"unpack-update", job, process);
      while (WaitForSingleObject(process.h, 100) == WAIT_TIMEOUT) if (state.cancel) { TerminateJobObject(job.h, 1); WaitForSingleObject(process.h, 5000); throw Cancelled{}; }
      DWORD code = 1; GetExitCodeProcess(process.h, &code);
      if (code) fail(L"The new version could not be unpacked. Check free space, then try again."); }
    const std::wstring incomplete = L"The new version is not complete, so nothing was changed. Try again later, or use the download page.";
    for (const auto& e : fs::recursive_directory_iterator(fresh)) if (link(e.path())) fail(incomplete);
    if (profile(fresh / L"release.ini", L"release", L"port_version") != crash_report::widen(number(r.tag))) fail(incomplete);
    const auto files = list_in(fresh); std::set<std::wstring> names;
    for (const auto& f : files) { std::error_code e; if (!fs::is_regular_file(fresh / f, e)) fail(incomplete); names.insert(f.wstring()); }
    if (!names.count(L"tourline5.exe") || !names.count(L"pt5-release.ini") || !names.count(list_name)) fail(incomplete);
    for (const auto& t : targets) {
        const auto expected = profile(fresh / L"pt5-release.ini", t.id, L"engine_sha256");
        if (!expected.empty() && (!there(fresh / t.engine) || hash(fresh / t.engine) != expected)) fail(incomplete);
    }
}
static void start_again() {
    // From its window the launcher comes back with its window; a direct start goes on to the game.
    std::wstring command = quote(install / L"tourline5.exe") + (ui::is_open() ? L" --launcher" : arguments) + L" --after-update=" + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
    if (!CreateProcessW((install / L"tourline5.exe").c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT, environment.empty() ? nullptr : environment.data(), install.c_str(), &si, &pi))
        fail(L"The new version did not start (Windows error " + std::to_wstring(GetLastError()) + L"), so the version you had was put back.");
    AllowSetForegroundWindow(pi.dwProcessId); CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
}
// Downloads, checks, swaps and starts the new launcher; throws Restarting then. Cancelled or a
// Failure: this version is as it was.
[[noreturn]] static void run(const Release& r) {
    if (const auto why = obstacle(); !why.empty()) fail(L"This copy cannot update itself (" + why + L"). Use the download page.");
    const auto version = crash_report::widen(number(r.tag));
    if (there(work())) { Handle busy(hold()); if (busy.h == INVALID_HANDLE_VALUE) wrong(L"Project Tourline 5 is being updated already."); }
    clear_work();
    // The ZIP, its files (about three times as much) and some room.
    std::error_code e; if (fs::space(install, e).available < r.bytes * 5 && !e)
        wrong(L"The update needs about " + std::to_wstring(r.bytes * 5 / 1000000) + L" MB of free space on the drive of\n\n" + install.wstring());
    std::vector<Step> steps; Handle busy(INVALID_HANDLE_VALUE);
    try {
        fs::create_directories(work());
        SetFileAttributesW(work().c_str(), FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN);
        busy.h = hold(); if (busy.h == INVALID_HANDLE_VALUE) fail(L"Could not write in " + work().wstring());
        const auto zip = work() / L"new.zip"; const auto title = L"Updating to version " + version;
        CopyState get; get.total = r.bytes;
        with_progress(title.c_str(), L"Downloading the new version. Your saves, settings and game data are not touched.", get, [&] {
            http_download(crash_report::widen(r.url), zip, get, L"try again", !env(L"PT5_UPDATE_URL").empty());
            if (fs::file_size(zip) != r.bytes || hash(zip) != crash_report::widen(r.sha256))
                fail(L"The download was incomplete or changed on the way, so nothing was changed. Try again.");
        });
        CopyState open;
        with_progress(title.c_str(), L"Unpacking and checking the new version.", open, [&] { unpack(zip, r, open); });
        fs::remove(zip, e);
        // What is replaced, what is new, and what this version ships that the next one does not.
        std::set<std::wstring> next; std::vector<Step> last;
        for (const auto& f : list_in(work() / L"new")) {
            next.insert(f.wstring());
            if (link(install / f) || fs::is_directory(install / f, e)) fail(L"In the launcher's folder, " + f.wstring() + L" is not an ordinary file. Extract the new version to a folder of its own.");
            (f == L"tourline5.exe" ? last : steps).push_back({there(install / f) ? 'R' : 'A', f});
        }
        for (const auto& f : list_in(install)) if (!next.count(f.wstring()) && fs::is_regular_file(install / f, e) && !link(install / f)) steps.push_back({'D', f});
        steps.insert(steps.end(), last.begin(), last.end());
        std::string text; for (const auto& s : steps) text += std::string(1, s.what) + ' ' + crash_report::narrow(s.file.generic_wstring(), CP_UTF8) + '\n';
        { std::ofstream f(work() / L"journal.txt", std::ios::binary | std::ios::trunc); f << text; f.close(); if (!f) fail(L"Could not write in " + work().wstring()); }
        swap_in(steps);
        start_again();
    } catch (...) {
        put_back(steps);                                    // should this fail, the journal stays for the next start
        if (busy.h != INVALID_HANDLE_VALUE) { CloseHandle(busy.h); busy.h = INVALID_HANDLE_VALUE; }
        try { clear_work(); } catch (...) {}
        throw;
    }
    fwprintf(stderr, L"[update] version %ls is in place\n", version.c_str());
    ui::close();
    throw Restarting{};
}
}  // namespace self_update
