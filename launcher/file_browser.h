// Choosing a folder or a file inside the launcher's window: Windows' own dialog cannot be used with a
// controller. Offered only while a controller is in use; "Use Windows' own window" is always a choice.
#pragma once
#include <shlwapi.h>
#include "../src/pt5_wine.h"
#pragma comment(lib, "shlwapi")
namespace file_browser {
struct Result { bool windows = false; fs::path path; };   // windows: open Windows' dialog instead
inline std::vector<fs::path> drives() {
    std::vector<fs::path> out; wchar_t names[512]{};
    if (GetLogicalDriveStringsW(511, names)) for (const wchar_t* p = names; *p; p += wcslen(p) + 1) if (GetDriveTypeW(p) != DRIVE_NO_ROOT_DIR) out.push_back(p);
    return out;
}
inline Result choose(bool folder, const wchar_t* title, const wchar_t* pattern, const fs::path& initial) {
    static fs::path last;                                  // where the player was before
    enum { cancel = 1, windows, here, up, desktop, downloads, first = 100 };
    const auto known = [](REFKNOWNFOLDERID id) { PWSTR p = nullptr; fs::path r; if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) r = p; CoTaskMemFree(p); return r; };
    std::error_code e;
    fs::path at = !initial.empty() && fs::is_directory(initial, e) ? initial : last;
    for (;;) {
        ui::Question q; q.head = folder ? L"Choose a folder" : L"Choose a file"; q.cancel = cancel;
        std::vector<fs::path> paths;
        if (at.empty()) {
            q.title = L"This PC"; q.text = title;
            for (const auto& d : drives()) { wchar_t label[MAX_PATH]{}; GetVolumeInformationW(d.c_str(), label, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0);
                q.choices.push_back({first + static_cast<int>(paths.size()), d.wstring(), label, L""}); paths.push_back(d); }
            q.choices.push_back({desktop, L"Desktop", L"", L""}); q.choices.push_back({downloads, L"Downloads", L"", L""});
            if (pt5_wine_active()) {
                struct LinuxRoot { const wchar_t *label, *note, *path; };
                static const LinuxRoot roots[] = {
                    {L"Linux Home", L"Z:\\home", L"Z:\\home"},
                    {L"Removable / SD Card", L"Z:\\run\\media", L"Z:\\run\\media"},
                };
                for (const auto& r : roots) {
                    const fs::path dir(r.path);
                    if (fs::is_directory(dir, e)) {
                        q.choices.push_back({first + static_cast<int>(paths.size()), r.label, r.note, L""});
                        paths.push_back(dir);
                    }
                }
            }
        } else {
            q.title = at.filename().empty() ? at.wstring() : at.filename().wstring(); q.text = std::wstring(title) + L"\n\n" + at.wstring();
            const bool disc = fs::exists(at / L"PS3_GAME", e) || fs::exists(at / L"PARAM.SFO", e);
            if (folder) q.choices.push_back({here, L"Use this folder", disc ? L"It holds a game disc" : L"", L""});
            q.choices.push_back({up, L"Up one folder", L"", L""});
            if (folder && !disc) q.chosen = 1;
            std::vector<fs::path> folders, files;
            for (fs::directory_iterator i(at, fs::directory_options::skip_permission_denied, e), end; !e && i != end && folders.size() + files.size() < 2000; i.increment(e)) {
                const DWORD a = GetFileAttributesW(i->path().c_str());
                if (a == INVALID_FILE_ATTRIBUTES || a & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
                if (a & FILE_ATTRIBUTE_DIRECTORY) folders.push_back(i->path());
                else if (!folder && PathMatchSpecW(i->path().filename().c_str(), pattern)) files.push_back(i->path());
            }
            const auto by_name = [](const fs::path& a, const fs::path& b) { return StrCmpLogicalW(a.filename().c_str(), b.filename().c_str()) < 0; };
            std::sort(folders.begin(), folders.end(), by_name); std::sort(files.begin(), files.end(), by_name);
            if (!files.empty()) q.chosen = static_cast<int>(q.choices.size());
            for (auto* list : {&files, &folders}) for (auto& p : *list) { q.choices.push_back({first + static_cast<int>(paths.size()), p.filename().wstring(), L"", list == &folders ? L"Folder" : L""}); paths.push_back(p); }
        }
        q.choices.push_back({windows, L"Use Windows' own window", L"For a mouse", L""});
        const int id = ui::ask(q).id;
        if (id == windows) return {true, {}};
        if (id == here) { last = at; return {false, at}; }
        if (id == up) { const auto p = at.parent_path(); at = p == at ? fs::path{} : p; }
        else if (id == desktop) at = known(FOLDERID_Desktop);
        else if (id == downloads) at = known(FOLDERID_Downloads);
        else if (id >= first && id - first < static_cast<int>(paths.size())) {
            const auto& p = paths[id - first];
            if (!fs::is_directory(p, e)) { last = at; return {false, p}; }
            at = p;
        } else return {};
    }
}
}
