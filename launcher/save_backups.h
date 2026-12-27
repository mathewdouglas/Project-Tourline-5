// Automatic save backups. Before the game starts, the career save of the
// selected version (BCUS98114-GAME and -BKUP) is copied to
// <storage>/backups/saves/<version>/<UTC time>/<user>/ when it changed since
// the last backup. "Restore a save.cmd" (--restore-save) puts one back, after
// backing up the save it replaces. The engine never runs meanwhile: every
// caller holds the launcher's storage lock.
//
// Kept: the newest PT5_SAVE_BACKUPS backups (default 10), and the last backup
// of each day up to 7 days. PT5_SAVE_BACKUPS=0 makes none; restoring still works.
//
// A failed backup never stops the game. Results go to logs/save-backups.txt.
#pragma once
namespace save_backups {
struct File { fs::path from, relative; uint64_t bytes; };   // relative: <user>/<save folder>/<file>
struct Snapshot { fs::path path; const Target* version; uint64_t time, bytes; bool complete; };

static int keep() {
    const auto v = env(L"PT5_SAVE_BACKUPS");
    if (v == L"0") return 0;
    const int n = _wtoi(v.c_str());
    return n > 0 ? std::min(n, 500) : 10;
}
static fs::path root(const Target& v) { return data / L"backups/saves" / v.id; }
static void log(const std::wstring& line) {
    try {
        fs::create_directories(data / L"logs");
        const auto path = data / L"logs/save-backups.txt";
        std::error_code ec;
        const bool restart = fs::exists(path, ec) && fs::file_size(path, ec) > 65536;
        SYSTEMTIME t; GetLocalTime(&t);
        char head[32];
        snprintf(head, sizeof head, "%04u-%02u-%02u %02u:%02u:%02u ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        std::ofstream(path, std::ios::binary | (restart ? std::ios::trunc : std::ios::app))
            << head << crash_report::narrow(line, CP_UTF8) << '\n';
    } catch (...) {}
}
static bool linked(const fs::path& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}
// Deletes a folder this file made, directly under the version's backup root.
static void remove_own(const Target& v, const fs::path& dir) {
    if (dir.parent_path() != root(v) || !fs::exists(dir)) return;
    if (linked(dir)) fail(L"A save backup is a link; remove it by hand: " + dir.wstring());
    for (const auto& e : fs::recursive_directory_iterator(dir))
        if (linked(e.path())) fail(L"A save backup contains a link; remove it by hand: " + dir.wstring());
    fs::remove_all(dir);
}
static void add_files(const fs::path& dir, const fs::path& relative, std::vector<File>& out) {
    if (!fs::is_directory(dir)) return;
    if (linked(dir)) fail(L"The save folder is a link: " + dir.wstring());
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        if (linked(e.path())) fail(L"The save folder contains a link: " + e.path().wstring());
        if (e.is_regular_file()) out.push_back({e.path(), relative / e.path().lexically_relative(dir), e.file_size()});
    }
}
static std::vector<File> sorted(std::vector<File> files) {
    std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.relative.native() < b.relative.native(); });
    return files;
}
static std::vector<File> current_files(const Target& v) {
    std::vector<File> files;
    if (!fs::is_directory(save_home(v))) return files;
    for (const auto& user : fs::directory_iterator(save_home(v)))
        if (user.is_directory())
            for (const auto* dir : save_dirs)
                add_files(user.path() / L"savedata" / dir, user.path().filename() / dir, files);
    return sorted(files);
}
static std::vector<File> snapshot_files(const fs::path& snapshot) {
    std::vector<File> files;
    for (const auto& user : fs::directory_iterator(snapshot))
        if (user.is_directory())
            for (const auto* dir : save_dirs) add_files(user.path() / dir, user.path().filename() / dir, files);
    return sorted(files);
}
static bool same(const std::vector<File>& a, const std::vector<File>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].relative != b[i].relative || a[i].bytes != b[i].bytes) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (hash_file(a[i].from, false, 0) != hash_file(b[i].from, false, 0)) return false;
    return true;
}
// The game puts a finished save in place from .<save folder>.new. Stopped
// there, it leaves a commit file, and finishes at the next start (cellSaveData.c).
static fs::path pending(const fs::path& savedata, const wchar_t* dir) { return savedata / (L"." + std::wstring(dir) + L".new"); }
static bool any_pending(const Target& v) {
    if (!fs::is_directory(save_home(v))) return false;
    for (const auto& user : fs::directory_iterator(save_home(v)))
        for (const auto* dir : save_dirs)
            if (fs::exists(pending(user.path() / L"savedata", dir) / L"savedata-commit.txt")) return true;
    return false;
}
// Versions before 0.8.4 wrote their files in place, so a stop while saving can
// have left one empty or missing. A file cut short part-way is not detected here.
static bool complete(const std::vector<File>& files) {
    bool any = false;
    for (const auto& f : files) {
        if (f.relative.parent_path().filename() != save_dirs[0]) continue;
        const auto dir = f.relative.parent_path();
        const auto has = [&](const wchar_t* name) {
            return std::any_of(files.begin(), files.end(), [&](const File& g) { return g.relative == dir / name && g.bytes; });
        };
        if (!has(L"PARAM.SFO") || !has(L"GT5.0")) return false;
        if (f.relative.stem() == L"GT5" && !f.bytes) return false;
        any = true;
    }
    return any;
}
static uint64_t now() {
    FILETIME t; GetSystemTimeAsFileTime(&t);
    return static_cast<uint64_t>(t.dwHighDateTime) << 32 | t.dwLowDateTime;
}
static SYSTEMTIME local(uint64_t time) {
    const FILETIME f{static_cast<DWORD>(time), static_cast<DWORD>(time >> 32)};
    SYSTEMTIME utc{}, out{};
    FileTimeToSystemTime(&f, &utc); SystemTimeToTzSpecificLocalTime(nullptr, &utc, &out);
    return out;
}
// Newest first. Folders without a readable backup.ini are not ours: ignored.
static std::vector<Snapshot> list(const Target& v) {
    std::vector<Snapshot> out;
    if (!fs::is_directory(root(v))) return out;
    for (const auto& e : fs::directory_iterator(root(v))) {
        const auto ini = e.path() / L"backup.ini";
        if (!e.is_directory() || linked(e.path()) || e.path().filename().wstring()[0] == L'.' || !fs::is_regular_file(ini)) continue;
        if (profile(ini, L"game", L"target") != v.id) continue;
        const uint64_t time = _wcstoui64(profile(ini, L"game", L"time").c_str(), nullptr, 10);
        if (!time) continue;
        out.push_back({e.path(), &v, time, _wcstoui64(profile(ini, L"game", L"bytes").c_str(), nullptr, 10),
                       profile(ini, L"game", L"complete") != L"0"});
    }
    std::sort(out.begin(), out.end(), [](const Snapshot& a, const Snapshot& b) { return a.time > b.time; });
    return out;
}
static void copy_checked(const std::vector<File>& files, const fs::path& to) {
    for (const auto& f : files) {
        fs::create_directories((to / f.relative).parent_path());
        if (!CopyFileExW(f.from.c_str(), (to / f.relative).c_str(), nullptr, nullptr, nullptr, COPY_FILE_FAIL_IF_EXISTS))
            fail(L"Could not copy " + f.from.wstring() + L" (Windows error " + std::to_wstring(GetLastError()) + L").");
        if (hash_file(f.from, false, 0) != hash_file(to / f.relative, false, 0)) fail(L"Copy verification failed: " + f.from.wstring());
    }
}
static void prune(const Target& v) {
    const int newest = keep();
    if (!newest) return;
    int index = 0;
    std::vector<int> days;
    for (const auto& s : list(v)) {
        const auto t = local(s.time);
        const int day = t.wYear * 10000 + t.wMonth * 100 + t.wDay;
        const bool new_day = std::find(days.begin(), days.end(), day) == days.end();
        const bool kept = index++ < newest || (new_day && days.size() < 7);
        if (kept && new_day) days.push_back(day);
        if (!kept) { remove_own(v, s.path); log(L"removed old backup " + s.path.filename().wstring()); }
    }
}
// Backs up the version's save unless the newest backup already holds it.
// Returns that backup, or an empty path when there is no save.
static fs::path create(const Target& v) {
    const auto files = current_files(v);
    if (files.empty()) return {};
    if (const auto all = list(v); !all.empty() && same(files, snapshot_files(all[0].path))) return all[0].path;
    uint64_t bytes = 0;
    for (const auto& f : files) bytes += f.bytes;
    fs::create_directories(root(v));
    if (fs::space(root(v)).available < bytes + 64 * 1024 * 1024) fail(L"Not enough free space for a save backup.");
    const auto staged = root(v) / (L".partial-" + unique_name());
    try {
        copy_checked(files, staged);
        const auto time = now();
        atomic_ini(staged / L"backup.ini", {
            {L"target", v.id}, {L"time", std::to_wstring(time)}, {L"bytes", std::to_wstring(bytes)},
            {L"complete", complete(files) ? L"1" : L"0"}});
        const FILETIME f{static_cast<DWORD>(time), static_cast<DWORD>(time >> 32)};
        SYSTEMTIME t; FileTimeToSystemTime(&f, &t);
        wchar_t name[32];
        swprintf(name, 32, L"%04u%02u%02u-%02u%02u%02uZ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        auto final = root(v) / name;
        for (int n = 2; fs::exists(final); ++n) final = root(v) / (std::wstring(name) + L"-" + std::to_wstring(n));
        fs::rename(staged, final);
        log(L"backed up GT5 " + std::wstring(v.version) + L" save: " + final.filename().wstring() + L", " + std::to_wstring(bytes) + L" bytes");
        return final;
    } catch (...) { try { remove_own(v, staged); } catch (...) {} throw; }
}
// True when a copy of the save as it is now exists.
static bool before_play() {
    if (!keep()) return false;
    try {
        // Left by a launcher that was stopped part-way. A replaced save
        // (.replaced-*) is never removed here: it may be the only copy.
        if (fs::is_directory(root(*target))) {
            std::vector<fs::path> partial;
            for (const auto& e : fs::directory_iterator(root(*target)))
                if (e.is_directory() && e.path().filename().wstring().rfind(L".partial-", 0) == 0) partial.push_back(e.path());
            for (const auto& p : partial) remove_own(*target, p);
        }
        if (any_pending(*target)) {
            log(L"not backed up: the game was stopped while it put a GT5 " + std::wstring(target->version) + L" save in place. It finishes that now.");
            return false;
        }
        const auto files = current_files(*target);
        if (files.empty()) return false;
        if (!complete(files)) {
            log(L"not backed up: the GT5 " + std::wstring(target->version) + L" save has empty or missing files. Restore a save.cmd can bring back an earlier one.");
            return false;
        }
        create(*target); prune(*target);
        return true;
    } catch (const Failure& f) { log(L"backup failed: " + f.message); }
      catch (const std::exception& e) { log(L"backup failed: " + crash_report::widen(e.what())); }
    return false;
}
// Replaces the version's save with a backup. The current save is backed up
// first; if anything fails, the save that was there is put back.
static void restore(const Snapshot& s) {
    const Target& v = *s.version;
    const auto id = unique_name();
    const auto staged = root(v) / (L".partial-" + id), replaced = root(v) / (L".replaced-" + id);
    struct Swap { fs::path live, next, old; bool moved = false, placed = false; };
    std::vector<Swap> swaps;
    try {
        const auto files = snapshot_files(s.path);
        if (files.empty()) fail(L"This backup holds no save files.");
        copy_checked(files, staged);
        for (const auto& user : fs::directory_iterator(s.path)) {
            if (!user.is_directory()) continue;
            const auto name = user.path().filename();
            const auto live = save_home(v) / name / L"savedata";
            for (const auto* dir : save_dirs) {
                swaps.push_back({live / dir, staged / name / dir, replaced / name / dir});
                // A save still waiting to be put in place would go over the restored one.
                const auto wait = pending(live, dir);
                swaps.push_back({wait, staged / name / wait.filename(), replaced / name / wait.filename()});
            }
        }
        if (!current_files(v).empty()) create(v);
        for (auto& w : swaps) {
            if (fs::exists(w.live)) { fs::create_directories(w.old.parent_path()); fs::rename(w.live, w.old); w.moved = true; }
            if (fs::exists(w.next)) { fs::create_directories(w.live.parent_path()); fs::rename(w.next, w.live); w.placed = true; }
        }
    } catch (...) {
        bool undone = true;
        for (auto w = swaps.rbegin(); w != swaps.rend(); ++w) {
            std::error_code ec;
            if (w->placed) fs::rename(w->live, w->next, ec);
            if (!ec && w->moved) fs::rename(w->old, w->live, ec);
            if (ec) undone = false;
        }
        try { remove_own(v, staged); } catch (...) {}
        if (!undone) {
            log(L"restore failed; the previous save is in " + replaced.wstring());
            fail(L"The save could not be restored, and part of your previous save could not be put back. It is safe in:\n\n" + replaced.wstring());
        }
        try {   // everything moved back: only empty folders are left
            bool empty = true;
            if (fs::exists(replaced)) for (const auto& e : fs::recursive_directory_iterator(replaced)) empty = empty && e.is_directory();
            if (empty) remove_own(v, replaced);
        } catch (...) {}
        throw;
    }
    // The game's cached databases belong to the replaced save (as in F1's garage repair).
    try {
        const auto cache = target_data(v) / L"gamedata/dev_hdd1";
        std::vector<fs::path> cached;
        if (fs::is_directory(cache)) for (const auto& e : fs::directory_iterator(cache))
            if (e.is_regular_file() && e.path().filename().wstring().rfind(L"game", 0) == 0 && e.path().extension() == L".db") cached.push_back(e.path());
        for (const auto& p : cached) fs::remove(p);
    } catch (const std::exception& e) { log(L"could not clear the game's cached databases: " + crash_report::widen(e.what())); }
    log(L"restored GT5 " + std::wstring(v.version) + L" save from " + s.path.filename().wstring());
    // create() above holds a verified copy of what was replaced.
    try { remove_own(v, staged); remove_own(v, replaced); prune(v); } catch (...) {}
}

// "27 December 2026, 20:14"
static std::wstring when(const Snapshot& s) {
    const auto t = local(s.time); wchar_t date[128]{}, time[64]{};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &t, L"d MMMM yyyy", date, 128, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &t, nullptr, time, 64);
    return std::wstring(date) + L", " + time;
}
static std::wstring describe(const Snapshot& s) {
    const auto t = local(s.time);
    wchar_t date[128]{}, time[64]{}, size[32]{};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &t, nullptr, date, 128, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &t, nullptr, time, 64);
    swprintf(size, 32, L"%.1f MB", std::max(0.1, s.bytes / 1048576.0));
    return std::wstring(date) + L", " + time + L"  (" + size + (s.complete ? L")" : L", incomplete)");
}
static const Target& choose_version(bool explicit_target) {
    if (explicit_target) return *target;
    const bool has[] = {!list(targets[0]).empty(), !list(targets[1]).empty()};
    if (has[0] != has[1]) return targets[has[1] ? 1 : 0];
    if (!has[0] || silent_errors) return *target;
    TASKDIALOG_BUTTON buttons[] = {{104, L"GT5 01.04"}, {211, L"GT5 2.11"}};
    TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
    td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
    td.pszWindowTitle = L"Project Tourline 5 - restore a save";
    td.pszMainInstruction = L"Which version's save do you want to restore?";
    td.pszContent = L"Each version keeps its own save. The other version's save is not changed.";
    td.pButtons = buttons; td.cButtons = 2; td.nDefaultButton = target == &targets[1] ? 211 : 104;
    td.dwCommonButtons = TDCBF_CANCEL_BUTTON; brand(td);
    int choice = IDCANCEL;
    if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) fail(L"Could not open save selection.");
    if (choice == IDCANCEL) throw Cancelled{};
    return targets[choice == 211 ? 1 : 0];
}
// --restore-save: choose a backup. --restore-save=<folder name>: that one, without asking.
static void restore_command(const std::wstring& wanted, bool explicit_target) {
    const Target& v = choose_version(explicit_target);
    const auto all = list(v);
    if (all.empty())
        fail(L"There are no save backups for GT5 " + std::wstring(v.version) + L" yet.\n\nThe launcher makes one when you start the game after your save has changed.");
    if (!wanted.empty() || silent_errors) {
        for (const auto& s : all) if (s.path.filename() == wanted) { restore(s); return; }
        std::wstring names;
        for (const auto& s : all) names += L"\n" + s.path.filename().wstring();
        fail(L"Choose a save backup with --restore-save=<name>. Backups of GT5 " + std::wstring(v.version) + L":" + names);
    }
    std::vector<std::wstring> labels;
    const auto live = current_files(v);
    for (const auto& s : all) labels.push_back(describe(s));
    // The newest usually holds what the player has now; start on the first that differs.
    const bool newest_is_current = same(live, snapshot_files(all[0].path));
    if (newest_is_current) labels[0] += L"  - your save now";
    std::vector<TASKDIALOG_BUTTON> radios;
    const size_t shown = std::min<size_t>(all.size(), 20);
    for (size_t i = 0; i < shown; ++i) radios.push_back({static_cast<int>(1000 + i), labels[i].c_str()});
    TASKDIALOG_BUTTON buttons[] = {{100, L"Restore"}};
    const std::wstring title = L"Restore a GT5 " + std::wstring(v.version) + L" save";
    TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
    td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT);
    td.pszWindowTitle = L"Project Tourline 5 - restore a save";
    td.pszMainInstruction = title.c_str();
    td.pszContent = L"Your garage, credits and progress go back to the chosen time. The save you have now is backed up first, so you can undo this.";
    td.pRadioButtons = radios.data(); td.cRadioButtons = static_cast<UINT>(radios.size());
    td.nDefaultRadioButton = newest_is_current && shown > 1 ? 1001 : 1000;
    td.pButtons = buttons; td.cButtons = 1; td.nDefaultButton = IDCANCEL;
    td.dwCommonButtons = TDCBF_CANCEL_BUTTON; brand(td);
    int choice = IDCANCEL, radio = 0;
    if (FAILED(task_dialog(&td, &choice, &radio, nullptr))) fail(L"Could not open save selection.");
    if (choice != 100 || radio < 1000 || radio >= 1000 + static_cast<int>(shown)) throw Cancelled{};
    restore(all[radio - 1000]);
    message_box((L"Your GT5 " + std::wstring(v.version) + L" save was restored:\n\n" + labels[radio - 1000]).c_str(),
                L"Project Tourline 5 - restore a save", MB_OK | MB_ICONINFORMATION);
}
}
