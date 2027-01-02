// Native first-run launcher. No game code, decryption keys or game data belong here.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <commctrl.h>
#include <bcrypt.h>
#include <winhttp.h>
#include <uiautomation.h>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
#include <array>
#include <cstdio>
#include <algorithm>
#include <cwctype>
#include <atomic>
#include <thread>
#include <mutex>
#include <exception>
#include "pt5_launcher_config.h"
#include "storage_link.h"
#include "../src/pt5_restart.h"
#include "crash_report.h"
#include "ui/settings_list.h"
#include "ui/ui.h"
#ifndef PT5_UPDATE_PACKAGES_HEADER
#define PT5_UPDATE_PACKAGES_HEADER "update_packages.h"
#endif
#include PT5_UPDATE_PACKAGES_HEADER
#ifndef PT5_ELF_211_SHA256
#define PT5_ELF_211_SHA256 L""
#define PT5_ELF_211_BYTES 0ull
#endif

namespace fs = std::filesystem;
// mine: something the player can put right (another folder, more space), so the launcher's window offers no
// problem report for it. label: the same in a word or two, for a list.
struct Failure { std::wstring message; bool mine = false; std::wstring label; };
[[noreturn]] static void fail(const std::wstring& s) { throw Failure{s}; }
[[noreturn]] static void wrong(const std::wstring& s, const std::wstring& label = {}) { throw Failure{s, true, label}; }
// Text for a player in the launcher's window; everyone else (RecompLauncher, the command line, the plain
// dialogs) has other names for the same places.
static bool for_window = false;   // the window's pages are being made, perhaps before it opens
static std::wstring in_window(const std::wstring& window, const std::wstring& elsewhere) { return for_window || ui::is_open() ? window : elsewhere; }
struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE v) : h(v) {}
    ~Handle() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    Handle(const Handle&) = delete;
};
static fs::path install, data;
static bool quiet = false;
static bool silent_errors = false;
static bool easy_setup = false;
struct Target { const wchar_t *id, *version, *sha256, *engine; uint64_t bytes; };
static const Target targets[] = {
    {L"BCUS98114-v104", L"01.04", PT5_ELF_SHA256, L"gt5.exe", PT5_ELF_BYTES},
    {L"BCUS98114-v211", L"02.11", PT5_ELF_211_SHA256, L"gt5_211.exe", PT5_ELF_211_BYTES}
};
static const Target* target = &targets[0];
static fs::path package_folder;
// Where each of update_packages[] was found in package_folder (find_packages).
static std::vector<fs::path> package_files;
static fs::path target_data(const Target& version = *target) {
    return &version == &targets[0] ? data : data/L"targets"/version.id;
}
static const Target* find_target(const std::wstring& id) {
    for (const auto& t : targets) if (id == t.id || id == t.version || (id == L"2.11" && t.version == std::wstring(L"02.11")) || (id == L"1.04" && t.version == std::wstring(L"01.04"))) return &t;
    fail(L"Supported GT5 versions are 01.04 and 2.11 exactly. 2.17 is not supported.");
}

// RecompLauncher consumes these lines from its redirected preparation stdout.
static void show_step(const char* message, bool can_stop);
static void setup_progress(double fraction, const char* message) {
    show_step(message, fraction < 0.95);   // from there the new setup is being switched on
    if (!easy_setup) return;
    static double previous = 0; fraction = std::max(previous, fraction); previous = fraction;
    printf("progress %.3f %s\n", fraction, message);
    fflush(stdout);
}
static std::wstring profile(const fs::path& file, const wchar_t* section, const wchar_t* key) {
    std::array<wchar_t, 32768> b{};
    const DWORD n = GetPrivateProfileStringW(section, key, L"", b.data(), (DWORD)b.size(), file.c_str());
    if (n == b.size() - 1) fail(L"A configuration path is too long.");
    return b.data();
}
static void setting(const fs::path& file, const wchar_t* key, const fs::path& value) {
    if (!WritePrivateProfileStringW(L"game", key, value.c_str(), file.c_str()))
        fail(L"Could not save setup: " + file.wstring());
}
static std::wstring env(const wchar_t* key) {
    DWORD n = GetEnvironmentVariableW(key, nullptr, 0);
    if (!n) return {};
    std::vector<wchar_t> b(n);
    GetEnvironmentVariableW(key, b.data(), n);
    return b.data();
}
static void setenv(const wchar_t* key, const std::wstring& value) {
    if (!SetEnvironmentVariableW(key, value.c_str())) fail(L"Could not set launch environment.");
}
static void log_storage_link_problem(const std::wstring& problem) {
    if (problem.empty()) return;
    fwprintf(stderr, L"%ls\n", problem.c_str());
    try {
        fs::create_directories(data/L"logs");
        std::wofstream(data/L"logs/storage-link.err", std::ios::app) << problem << L'\n';
    } catch (...) {}
}
// Stable paths for RecompLauncher's settings, folder buttons and saves.
static void link_storage(const fs::path& home) {
    if (env(L"PT5_STORAGE_LINK") == L"0") return;
    log_storage_link_problem(storage_link::sync(home, data == home ? fs::path{} : data));
    // Saves accepts fixed paths rather than the conditional paths used for settings.
    // Link the parent of the save root so the root itself is an ordinary directory.
    log_storage_link_problem(storage_link::sync(home, target_data(targets[0]) / L"gamedata/dev_hdd0", storage_link::save_104));
    log_storage_link_problem(storage_link::sync(home, target_data(targets[1]) / L"gamedata/dev_hdd0",
                                                storage_link::save_211));
}
static HICON brand_icon() {
    static HICON icon = reinterpret_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101),
        IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
    return icon;
}
static void brand(TASKDIALOGCONFIG& td) {
    HICON icon = brand_icon();
    if (!icon) return;
    td.dwFlags |= TDF_USE_HICON_MAIN;
    td.hMainIcon = icon;
}
#include "dialogs.h"
#include "file_browser.h"
// The current runtime's VFS uses ANSI CRT file paths. Reject lossy conversion
// instead of accepting a path which will silently refer to a different file.
static void runtime_path(const fs::path& p) {
    BOOL lossy = FALSE;
    UINT cp = GetACP();
    int n = WideCharToMultiByte(cp, cp == CP_UTF8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS,
        p.c_str(), -1, nullptr, 0, nullptr, cp == CP_UTF8 ? nullptr : &lossy);
    if (!n || lossy || n >= 480)
        fail(L"The current game runtime cannot use this path. Choose a shorter folder with characters supported by your Windows language:\n\n" + p.wstring());
}
static std::wstring hash_file(const fs::path& file, bool sha1, uint64_t omit);
// One start checks the same engines and executables several times (selected
// and other version, before and after setup): about 1.4 GB of SHA-256. A file
// is hashed once per launcher run while its size and write time are unchanged.
// PT5_HASH_MEMO=0: every check reads the file again.
static std::wstring hash(const fs::path& file, bool sha1 = false, uint64_t omit = 0) {
    static std::vector<std::pair<std::wstring, std::wstring>> memo;
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    const auto time = ec ? 0 : fs::last_write_time(file, ec).time_since_epoch().count();
    const bool use = !sha1 && !omit && !ec && env(L"PT5_HASH_MEMO") != L"0";
    const std::wstring key = fs::absolute(file).lexically_normal().wstring() + L"|" + std::to_wstring(size) + L"|" + std::to_wstring(time);
    if (use) for (const auto& [k, v] : memo) if (k == key) return v;
    const auto h = hash_file(file, sha1, omit);
    if (use) memo.push_back({key, h});
    return h;
}
static std::wstring hash_file(const fs::path& file, bool sha1, uint64_t omit) {
    std::ifstream in(file, std::ios::binary);
    if (!in) fail(L"Cannot read: " + file.wstring());
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE ctx = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, sha1 ? BCRYPT_SHA1_ALGORITHM : BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        fail(L"Windows SHA-256 is unavailable.");
    DWORD bytes = 0, got = 0;
    NTSTATUS rc = BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&bytes, sizeof bytes, &got, 0);
    std::vector<unsigned char> obj(bytes), block(65536);
    std::array<unsigned char, 32> digest{};
    if (rc >= 0) rc = BCryptCreateHash(alg, &ctx, obj.data(), bytes, nullptr, 0, 0);
    if (fs::file_size(file) < omit) fail(L"Truncated package.");
    uint64_t remaining = fs::file_size(file) - omit;
    while (rc >= 0 && in && remaining) {
        in.read((char*)block.data(), static_cast<std::streamsize>(std::min<uint64_t>(remaining, block.size())));
        remaining -= static_cast<uint64_t>(in.gcount());
        if (in.gcount()) rc = BCryptHashData(ctx, block.data(), (ULONG)in.gcount(), 0);
    }
    if (rc >= 0 && !in.bad() && !remaining) rc = BCryptFinishHash(ctx, digest.data(), sha1 ? 20 : (ULONG)digest.size(), 0);
    else rc = (NTSTATUS)0xC0000001L;
    if (ctx) BCryptDestroyHash(ctx);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (rc < 0) fail(L"Could not hash: " + file.wstring());
    std::wstring out;
    for (size_t i = 0; i < (sha1 ? 20 : digest.size()); ++i) { auto b = digest[i]; out += L"0123456789abcdef"[b >> 4]; out += L"0123456789abcdef"[b & 15]; }
    return out;
}
static std::vector<unsigned char> read_small(const fs::path& p) {
    if (!fs::is_regular_file(p) || fs::file_size(p) > 65536) fail(L"Missing or invalid PARAM.SFO:\n\n"+p.wstring());
    std::ifstream f(p, std::ios::binary);
    return std::vector<unsigned char>(std::istreambuf_iterator<char>(f), {});
}
static unsigned le(const std::vector<unsigned char>& b, size_t at, size_t n) {
    if (at > b.size() || n > b.size() - at) fail(L"Malformed PARAM.SFO.");
    unsigned v = 0;
    for (size_t i = 0; i < n; ++i) v |= unsigned(b[at+i]) << (8*i);
    return v;
}
static std::string text_at(const std::vector<unsigned char>& b, size_t at, size_t n) {
    if (at > b.size() || n > b.size() - at) fail(L"Malformed PARAM.SFO.");
    std::string s;
    for (size_t i = 0; i < n && b[at+i]; ++i) s += char(b[at+i]);
    return s;
}
static std::string sfo_value(const fs::path& p, const char* wanted) {
    auto b = read_small(p);
    if (le(b, 0, 4) != 0x46535000) wrong(L"This is not a valid PS3 PARAM.SFO.");
    const size_t keys = le(b, 8, 4), values = le(b, 12, 4), count = le(b, 16, 4);
    if (count > 256 || 20 + count * 16 > b.size() || keys > b.size() || values > b.size()) fail(L"Malformed PARAM.SFO table.");
    std::string result;
    for (size_t i = 0; i < count; ++i) {
        const size_t at = 20 + i * 16, key = keys + le(b, at, 2);
        if (key >= b.size()) fail(L"Malformed PARAM.SFO key.");
        auto name = text_at(b, key, b.size() - key);
        const auto size = le(b, at + 4, 4), maximum = le(b, at + 8, 4);
        if (size > maximum) fail(L"Malformed PARAM.SFO value.");
        auto value = text_at(b, values + le(b, at + 12, 4), size);
        if (name == wanted) result = value;
    }
    return result;
}
// ---- A disc dump split for a FAT32 drive -----------------------------------
// FAT32 holds no file of 4 GiB or more, so PS3 dump tools (multiMAN, webMAN,
// IRISMAN) store such a file as NAME.66600, NAME.66601, ... GT5's GT.VOL is
// 12 GB: a dump kept on a FAT32 drive has GT.VOL.66600-66602 and no GT.VOL.
// Setup joins the parts into <storage>\disc-join\GT.VOL before the disc check
// (the disc folder is only read, and a FAT32 drive could not hold the result),
// and the engine reads GT.VOL from there (GT5P_GT_VOL). The parts are left
// where they are. PT5_SPLIT_VOL=0: parts are not looked for (old behaviour:
// such a dump is refused as missing GT.VOL).
static std::vector<fs::path> volume_parts(const fs::path& game) {
    std::vector<fs::path> parts;
    if (env(L"PT5_SPLIT_VOL") == L"0") return parts;
    for (int i = 0; i < 100; i++) {
        wchar_t name[32]; swprintf(name, 32, L"GT.VOL.666%02d", i);
        const auto part = game / L"USRDIR" / name;
        std::error_code ec;
        if (!fs::is_regular_file(part, ec)) break;
        parts.push_back(part);
    }
    return parts;
}
static fs::path joined_volume() { return data / L"disc-join" / L"GT.VOL"; }
// The GT.VOL the engine reads: the disc folder's own, else the joined parts.
static fs::path volume_of(const fs::path& game) {
    const auto own = game / L"USRDIR" / L"GT.VOL";
    std::error_code ec;
    if (fs::is_regular_file(own, ec) || volume_parts(game).empty()) return own;
    return joined_volume();
}
#include "disc_iso.h"
// The accepted disc versions, for messages. PT5_DISC_0400=0: 02.00 only (disc_0400.h).
static bool disc_0400_enabled() { return env(L"PT5_DISC_0400") != L"0"; }
static std::wstring disc_versions() { return disc_0400_enabled() ? L"02.00 or 04.00" : L"02.00"; }
// "the European disc (BCES00569, Gran Turismo 5)": what a PARAM.SFO that is not ours belongs to.
static std::wstring game_name(const fs::path& sfo, const std::string& title_id) {
    static const struct { const char* start; const wchar_t* name; } regions[] = {
        {"BCUS", L"another US disc"}, {"BLUS", L"another US disc"}, {"BCES", L"the European disc"}, {"BLES", L"a European disc"}, {"BCJ", L"the Japanese disc"}, {"BLJ", L"a Japanese disc"},
        {"BCAS", L"the Asian disc"}, {"BLAS", L"an Asian disc"}, {"BCKS", L"the Korean disc"}, {"BLKS", L"a Korean disc"}, {"NP", L"a download from the PlayStation Store"}};
    std::wstring name = L"another game";
    std::string title = sfo_value(sfo, "TITLE"); for (auto& c : title) if (c == '\n' || c == '\r') c = ' ';
    const bool gt5 = title.find("Gran Turismo") != std::string::npos || title.empty();
    if (gt5) for (const auto& r : regions) if (title_id.rfind(r.start, 0) == 0) { name = r.name; break; }
    name += L" (" + crash_report::widen(title_id);
    return name + (title.empty() ? L")" : L", " + crash_report::widen(title) + L")");
}
static fs::path game_folder(fs::path p) {
    const bool strict = env(L"PT5_STRICT_GAME_FOLDER") == L"1";
    std::error_code ec;
    // A disc image, or a folder with nothing but one: read in place (disc_iso.h).
    if (disc_iso::named(p) && !fs::is_directory(p, ec)) p = disc_iso::folder_of(p);
    else if (fs::is_directory(p, ec) && !fs::exists(p / L"PARAM.SFO", ec) && !fs::exists(p / L"PS3_GAME", ec))
        if (const auto iso = disc_iso::only_image(p); !iso.empty()) p = disc_iso::folder_of(iso);
    if (!fs::exists(p / L"PARAM.SFO", ec) && fs::exists(p / L"PS3_GAME", ec)) p /= L"PS3_GAME";
    const std::wstring here = disc_iso::image_of(p).empty() ? L"This folder holds " : L"This disc image holds ";
    if (!strict && !fs::exists(p / L"PARAM.SFO", ec) && fs::is_directory(p, ec)) {
        // Unwrap a single wrapping subfolder (e.g. archive extracted into an extra folder).
        std::vector<fs::path> subdirs;
        for (const auto& e : fs::directory_iterator(p, ec))
            if (e.is_directory(ec)) subdirs.push_back(e.path());
        if (subdirs.size() == 1) {
            if (fs::exists(subdirs[0] / L"PARAM.SFO", ec)) p = subdirs[0];
            else if (fs::exists(subdirs[0] / L"PS3_GAME" / L"PARAM.SFO", ec)) p = subdirs[0] / L"PS3_GAME";
        }
    }
    if (!strict && !fs::is_regular_file(p / L"PARAM.SFO", ec)) {
        if (fs::is_directory(p, ec)) {
            for (const auto& e : fs::directory_iterator(p, ec)) {
                if (!e.is_regular_file(ec)) continue;
                auto ext = e.path().extension().wstring();
                for (auto& ch : ext) ch = towlower(ch);
                if (ext == L".iso" || ext == L".7z" || ext == L".zip" || ext == L".rar")
                    wrong(ext == L".iso" && disc_iso::enabled()
                        ? L"This folder holds more than one disc image. Choose the .iso file of your Gran Turismo 5 disc itself."
                        : L"This folder contains an unextracted disc image or archive (" + e.path().filename().wstring() +
                          L"). Extract it first, then select the extracted folder or its PS3_GAME folder.", L"Not extracted");
            }
        }
        wrong((fs::exists(p, ec) ? L"No PS3_GAME folder or PARAM.SFO was found in:\n\n" : L"This folder is not there now:\n\n") + p.wstring() +
              L"\n\nSelect the extracted Gran Turismo 5 US disc folder (BCUS98114, disc version " + disc_versions() + L") or its PS3_GAME folder, or a decrypted disc image (.iso).", L"Not found");
    }
    const auto title_id = sfo_value(p / L"PARAM.SFO", "TITLE_ID");
    const auto version = sfo_value(p / L"PARAM.SFO", "VERSION");
    if (title_id != "BCUS98114")
        wrong(here + game_name(p / L"PARAM.SFO", title_id) + L".\n\nProject Tourline 5 works with the US disc of Gran Turismo 5 only: BCUS98114, disc version " + disc_versions() +
              L". Prologue and other regions are not supported by this build.", L"Wrong disc");
    if (version != "02.00" && !(version == "04.00" && disc_0400_enabled())) {
        if (!strict)
            wrong(L"This is Gran Turismo 5 US (BCUS98114) disc version " + std::wstring(version.begin(), version.end()) +
                 (disc_0400_enabled() ? L", but Project Tourline 5 needs disc version 02.00 (which includes the 01.04 update) or 04.00 (GT5 XL Edition, set up as 2.11)."
                                          : L", but Project Tourline 5 requires disc version 02.00 (which includes the 01.04 update on disc)."), L"Wrong disc");
        wrong(L"Select the extracted Gran Turismo 5 US disc (BCUS98114, disc version " + disc_versions() + L"), or its PS3_GAME folder. Prologue and other regions are not supported by this build.", L"Wrong disc");
    }
    if ((!fs::is_regular_file(p / L"USRDIR" / L"GT.VOL") || !fs::file_size(p / L"USRDIR" / L"GT.VOL")) && volume_parts(p).empty())
        wrong(L"The selected dump is missing USRDIR\\GT.VOL. Copy or extract the disc again. (A dump split for a FAT32 drive has "
              L"GT.VOL.66600, GT.VOL.66601, ... instead; setup joins those itself.)", L"Incomplete");
    p = fs::canonical(p); runtime_path(p); return p;
}
static fs::path installed_folder(fs::path chosen) {
    std::vector<fs::path> candidates = {chosen, chosen / L"dev_hdd0/game/BCUS98114", chosen / L"game/BCUS98114",
        chosen / L"BCUS98114", chosen / L"gamedata/dev_hdd0/game/BCUS98114"};
    if (chosen.filename() == L"USRDIR") candidates.push_back(chosen.parent_path());
    for (const auto& p : candidates) {
        if (!fs::is_directory(p / L"USRDIR/PDIPFS") || fs::is_empty(p / L"USRDIR/PDIPFS")) continue;
        if (target == &targets[1] && !fs::is_regular_file(p/L"PARAM.SFO")) wrong(L"2.11 imports require the installation PARAM.SFO. Select the complete installed game folder.", L"Incomplete");
        if (fs::is_regular_file(p / L"PARAM.SFO") &&
            (sfo_value(p / L"PARAM.SFO", "TITLE_ID") != "BCUS98114" || sfo_value(p / L"PARAM.SFO", "APP_VER") != std::string(target->version, target->version + wcslen(target->version))))
            wrong(L"The installed game data does not match GT5 BCUS98114 " + std::wstring(target->version) + L": it is " + crash_report::widen(sfo_value(p / L"PARAM.SFO", "TITLE_ID")) + L" " +
                  crash_report::widen(sfo_value(p / L"PARAM.SFO", "APP_VER")) + L". Select the matching version.", L"Wrong version");
        return fs::canonical(p);
    }
    wrong(in_window(L"No finished installation of GT5 " + std::wstring(target->version) + L" was found in this folder.\n\nChoose your RPCS3 folder, or the folder dev_hdd0\\game\\BCUS98114 in it (it has USRDIR\\PDIPFS inside).",
        L"No installed GT5 data was found. Select your RPCS3 folder or dev_hdd0\\game\\BCUS98114 containing USRDIR\\PDIPFS. Install update 01.04 in RPCS3 first. A completed GT5 install can also be imported."), L"Not found");
}
// The installed GT5 of the current target in a chosen folder, or empty; never fails.
static fs::path installation_in(const fs::path& chosen) {
    std::vector<fs::path> candidates = {chosen, chosen / L"dev_hdd0/game/BCUS98114", chosen / L"game/BCUS98114",
        chosen / L"BCUS98114", chosen / L"gamedata/dev_hdd0/game/BCUS98114"};
    if (chosen.filename() == L"USRDIR") candidates.push_back(chosen.parent_path());
    std::error_code ec;
    for (const auto& p : candidates) {
        if (!fs::is_directory(p / L"USRDIR/PDIPFS", ec) || fs::is_empty(p / L"USRDIR/PDIPFS", ec) ||
            !fs::is_regular_file(p / L"PARAM.SFO", ec)) continue;
        try {
            if (sfo_value(p / L"PARAM.SFO", "TITLE_ID") == "BCUS98114" &&
                sfo_value(p / L"PARAM.SFO", "APP_VER") == std::string(target->version, target->version + wcslen(target->version)))
                return p;
        } catch (const Failure&) {}   // a damaged PARAM.SFO: not an installation here
    }
    return {};
}
static fs::path pick(bool folder, const wchar_t* title, const wchar_t* label = L"Decrypted executable",
                     const wchar_t* pattern = L"*.elf", const fs::path& initial_folder = {}) {
    if (ui::is_open() && ui::controller_in_use())
        if (const auto r = file_browser::choose(folder, title, pattern, initial_folder); !r.windows) return r.path;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        fail(L"Windows file picker could not be opened.");
    DWORD flags = FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    dialog->SetOptions(flags | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    COMDLG_FILTERSPEC filter{label, pattern};
    if (!folder) dialog->SetFileTypes(1, &filter);
    if (!initial_folder.empty()) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(initial_folder.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
            dialog->SetFolder(item);
            item->Release();
        }
    }
    dialog->SetTitle(title);
    HRESULT hr = dialog->Show(static_cast<HWND>(ui::window()));
    fs::path result;
    if (SUCCEEDED(hr)) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) { result = path; CoTaskMemFree(path); }
            item->Release();
        }
    }
    dialog->Release();
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    if (FAILED(hr) || result.empty()) fail(L"The selected path could not be read.");
    return result;
}
// Windows argv quoting, not shell quoting. No user paths are sent to cmd.exe.
static std::wstring quote(const fs::path& p) {
    std::wstring out = L"\"";
    unsigned slashes = 0;
    for (wchar_t c : p.wstring()) {
        if (c == L'\\') { ++slashes; continue; }
        out.append(slashes * (c == L'"' ? 2 : 1), L'\\'); slashes = 0;
        if (c == L'"') out += L'\\';
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L'"';
}

#include <unordered_map>
#include "volmap.h"
#include "storage.h"
#include "disc_check.h"
#include "disc_0400.h"
#include "start_status.h"

// A setup running in the launcher's window names its step there (storage.h, with_progress).
static DWORD setup_thread = 0;                               // the launcher's own (hub.h, run_setup)
static bool setup_stopped(bool can_stop = true) {
    return !working.empty() && GetCurrentThreadId() == setup_thread && show_progress(working, working_step, -1, can_stop);
}
static void show_step(const char* message, bool can_stop) {
    if (working.empty() || GetCurrentThreadId() != setup_thread) return;   // a worker's progress is shown already
    working_step = crash_report::widen(message);
    if (setup_stopped(can_stop)) throw Cancelled{};
}
// Starts a child in a kill-on-close job with its output in logs/<tag>.*.
static void start_child(const fs::path& exe, const std::wstring& args, const fs::path& cwd, const wchar_t* tag,
                        Handle& job_out, Handle& process_out, DWORD* pid = nullptr) {
    fs::create_directories(data / L"logs");
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    Handle out(CreateFileW((data/L"logs"/(std::wstring(tag)+L".out")).c_str(), GENERIC_WRITE,
        FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    Handle err(CreateFileW((data/L"logs"/(std::wstring(tag)+L".err")).c_str(), GENERIC_WRITE,
        FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ|FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr));
    if (out.h == INVALID_HANDLE_VALUE || err.h == INVALID_HANDLE_VALUE || input.h == INVALID_HANDLE_VALUE)
        fail(L"Could not open logs in " + (data/L"logs").wstring());
    STARTUPINFOW si{}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = input.h; si.hStdOutput = out.h; si.hStdError = err.h;
    Handle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job.h || !SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &limits, sizeof limits))
        fail(L"Could not create the application process group.");
    PROCESS_INFORMATION pi{}; std::wstring command = quote(exe) + L" " + args;
    // Children get Windows' default error mode, not ours or our parent's: an
    // inherited SEM_NOGPFAULTERRORBOX (seen from some launchers and scripts)
    // stops Windows recording a crash the game's own handler misses, which
    // problem reports read back (crash_report.h). PT5_CHILD_ERROR_MODE=0: inherit.
    const DWORD error_mode = env(L"PT5_CHILD_ERROR_MODE") == L"0" ? 0 : CREATE_DEFAULT_ERROR_MODE;
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW|CREATE_SUSPENDED|error_mode,
                        nullptr, cwd.c_str(), &si, &pi))
        fail(L"Could not start " + exe.wstring() + L" (Windows error " + std::to_wstring(GetLastError()) + L"). Rebuild or re-extract the complete player folder.");
    Handle process(pi.hProcess), thread(pi.hThread);
    if (!AssignProcessToJobObject(job.h, process.h)) {
        TerminateProcess(process.h, 1); // Only our suspended child.
        fail(L"Could not attach the launched application to its process group.");
    }
    if (ResumeThread(thread.h) == static_cast<DWORD>(-1)) fail(L"Could not resume the launched application.");
    if (pid) *pid = pi.dwProcessId;
    std::swap(job_out.h, job.h); std::swap(process_out.h, process.h);
}
// The last game run, for Windows' records of how it ended (offer_report).
static DWORD last_play_pid = 0;
static ULONGLONG last_play_start = 0;
// With a start being timed (start_status.h), the wait also watches for the
// child's first visible window, which ends the start.
static DWORD run(const fs::path& exe, const std::wstring& args, const fs::path& cwd, const wchar_t* tag) {
    Handle job(INVALID_HANDLE_VALUE), process(INVALID_HANDLE_VALUE);
    DWORD pid = 0;
    start_child(exe, args, cwd, tag, job, process, &pid);
    const bool play = wcscmp(tag, L"play") == 0;   // not setup's RPCS3 runs
    if (play) { last_play_pid = pid; last_play_start = GetTickCount64(); }
    if (play) start_status::step(L"Waiting for the game window");
    const bool step = !play && !working.empty() && GetCurrentThreadId() == setup_thread;   // unpacking or decrypting in the window's setup
    for (;;) {
        const bool watching = play && start_status::active();
        const DWORD waited = MsgWaitForMultipleObjects(1, &process.h, FALSE, watching || step ? 100 : INFINITE, QS_ALLINPUT);
        if (waited == WAIT_OBJECT_0) { if (watching) start_status::end(L"game exited before showing a window"); break; }
        if (step) {
            if (setup_stopped()) { TerminateJobObject(job.h, 1); WaitForSingleObject(process.h, 5000); throw Cancelled{}; }   // only our own child
            if (waited == WAIT_TIMEOUT) continue;
        }
        if (waited == WAIT_TIMEOUT) {
            if (const HWND game = start_status::game_window(pid)) {
                start_status::end(L"game window shown");
                if (ui::is_open()) { ui::give_foreground(game); ui::close(); }   // back only after a crash
            } else if (play && ui::close_wanted()) { TerminateJobObject(job.h, 1); throw Cancelled{}; }
            continue;
        }
        if (waited == WAIT_FAILED) fail(L"Could not wait for the launched application.");
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    DWORD code = 1; GetExitCodeProcess(process.h, &code); return code;
}
// Opens a folder, a file in Explorer (args "/select,...") or a web page. PT5_OPEN_LOG=<file>: tests write it down instead.
static bool open_outside(const std::wstring& what, const std::wstring& args = {}) {
    if (const auto log = env(L"PT5_OPEN_LOG"); !log.empty()) {
        std::ofstream(fs::path(log), std::ios::app | std::ios::binary) << crash_report::narrow(what + L" " + args, CP_UTF8) << "\n"; return true;
    }
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", what.c_str(), args.empty() ? nullptr : args.c_str(), nullptr, SW_SHOWNORMAL)) > 32;
}
// How the last game run ended, for the report and the crash page (hub.h).
struct Stop { crash_report::Analysis a; bool reports = false, graphics = false; std::wstring heading, body; };
static const wchar_t* const report_privacy =
    L"A report helps get this fixed. It holds the game's logs from this run, your settings and basic PC "
    L"details (Windows version, processor, graphics card, memory). Your Windows user name, profile folder "
    L"and PC name are removed, and no game files, saves or screenshots are included.\n\n"
    L"Nothing is sent automatically: GitHub opens in your browser with a summary filled in, and you "
    L"attach the report file and submit it yourself.";
// False when there is nothing to report or reporting is off.
static bool read_stop(DWORD code, Stop& s) {
    s.reports = crash_report::enabled();
    if (!s.reports && code != pt5_restart::renderer_error) return false;
    s.a = crash_report::analyze(code, crash_report::read_tail(data/L"logs/play.err", 32ull << 20));
    if (s.a.kind == crash_report::Kind::none) return false;
    if (s.reports)
        crash_report::attach_windows_events(s.a, GetTickCount64() - last_play_start + 60000, last_play_pid, data,
                                            (code & 0xF0000000u) == 0xC0000000u ? 3000 : 0);
    s.graphics = s.a.kind == crash_report::Kind::renderer;
    s.heading = s.graphics ? L"Graphics rendering stopped"
              : s.a.kind == crash_report::Kind::crash ? L"Gran Turismo 5 crashed"
              : s.a.kind == crash_report::Kind::freeze ? L"Gran Turismo 5 froze"
              : L"Gran Turismo 5 stopped with an error";
    s.body = L"The game " + crash_report::widen(s.a.what) + L".";
    return true;
}
static crash_report::Report save_report(const crash_report::Analysis& a) {
    try { return crash_report::write(data, a, target_data()); }
    catch (const std::exception&) { fail(L"The report could not be saved. The game's logs are in:\n\n" + (data/L"logs").wstring()); }
}
static void show_report(const crash_report::Report& r, bool github) {
    open_outside(L"explorer.exe", L"/select," + quote(r.zip));
    if (github) open_outside(crash_report::widen(r.url));
}
// After a crash, freeze or error exit: offer a report (crash_report.h). False
// when there is nothing to report or reporting is off, so the caller keeps
// its old message. Silent setups (PT5_SETUP_UI=0) save the ZIP without asking.
static bool offer_report(DWORD code, bool* restart = nullptr) {
    if (restart) *restart = false;
    Stop stop;
    if (!read_stop(code, stop)) return false;
    const auto& a = stop.a; const bool graphics = stop.graphics; const auto& heading = stop.heading;
    if (!stop.reports) {
        if (silent_errors) fwprintf(stderr, L"Graphics rendering stopped. See logs\\play.err.\n");
        else {
            const std::wstring message = L"The game " + crash_report::widen(a.what) +
                L". Details are in logs\\play.err.\n\nRestart the game?";
            if (message_box(message.c_str(), L"Project Tourline 5 - graphics error",
                            MB_YESNO | MB_ICONERROR) == IDYES && restart) *restart = true;
        }
        return true;
    }
    if (silent_errors) {
        try {
            const auto r = crash_report::write(data, a, target_data());
            fwprintf(stderr, L"The game %ls. Report saved: %ls\n", crash_report::widen(a.what).c_str(), r.zip.c_str());
            if (const auto url_file = env(L"PT5_CRASH_REPORT_URL_FILE"); !url_file.empty())
                std::ofstream(fs::path(url_file), std::ios::binary) << r.url;
        } catch (const std::exception&) { fwprintf(stderr, L"The game stopped; the report could not be saved.\n"); }
        return true;
    }
    const std::wstring body = stop.body + L"\n\n" + report_privacy;
    TASKDIALOG_BUTTON buttons[] = {
        {100, L"Report this on GitHub\nSaves the report, shows it in Explorer and opens a new GitHub issue (needs a GitHub account)."},
        {101, L"Save the report only\nSaves it and shows it in Explorer, to share another way."},
        {102, L"Save report and restart\nKeeps the diagnostics from this run, then starts the game again."}};
    TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
    td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
    td.pszWindowTitle = L"Project Tourline 5 - problem report";
    td.pszMainInstruction = heading.c_str(); td.pszContent = body.c_str();
    td.cButtons = graphics ? 3 : 2; td.pButtons = buttons; td.dwCommonButtons = TDCBF_CLOSE_BUTTON; brand(td);
    int choice = IDCLOSE;
    if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) {
        if (!graphics) return true;
        const std::wstring fallback = L"The game " + crash_report::widen(a.what) +
            L".\n\nSave a report and restart?\nYes: save and restart. No: save and close. Cancel: close without saving.";
        const int answer = message_box(fallback.c_str(), L"Project Tourline 5 - graphics error",
                                       MB_YESNOCANCEL | MB_ICONERROR);
        choice = answer == IDYES ? 102 : answer == IDNO ? 101 : IDCLOSE;
    }
    if (choice != 100 && choice != 101 && !(graphics && choice == 102)) return true;
    const auto r = save_report(a);
    if (choice == 102) { if (restart) *restart = true; return true; }
    show_report(r, choice == 100);
    return true;
}
// ---- Setup-owned RPCS3 -----------------------------------------------------
// When the player supplies only the disc, setup downloads one pinned official
// RPCS3 build into <storage>/tools/rpcs3, uses it to install the disc's bundled
// package and decrypt its executable, then removes it. RPCS3 holds the keys;
// none are in this launcher. PT5_RPCS3_DOWNLOAD=0 turns this off,
// PT5_RPCS3_ARCHIVE=<file> uses a local copy of the pinned archive instead of
// downloading it, PT5_KEEP_RPCS3=1 keeps the tool after setup.
static bool managed_rpcs3_enabled() { return env(L"PT5_RPCS3_DOWNLOAD") != L"0"; }
static fs::path tools_root() { return data / (target == &targets[0] ? L"tools" : L"tools-v211"); }
static void remove_tools() {
    const auto root = tools_root();
    if (!fs::exists(root)) return;
    if (GetFileAttributesW(root.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)
        fail(L"The setup tools folder is a link; remove it by hand: " + root.wstring());
    for (const auto& entry : fs::recursive_directory_iterator(root))
        if (GetFileAttributesW(entry.path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)
            fail(L"The setup tools folder contains a link; remove it by hand: " + root.wstring());
    fs::remove_all(root);
}
struct Internet {
    HINTERNET h = nullptr;
    explicit Internet(HINTERNET v) : h(v) {}
    ~Internet() { if (h) WinHttpCloseHandle(h); }
    Internet(const Internet&) = delete;
};
// HTTPS GET into a file. Follows redirects; progress through state.
// again: what the player can do when it fails. plain_too: http is accepted as well (the updater's tests).
static void http_download(const std::wstring& url, const fs::path& destination, CopyState& state, const std::wstring& again = L"run setup again", bool plain_too = false) {
    URL_COMPONENTS parts{}; parts.dwStructSize = sizeof parts;
    std::wstring host(256, L'\0'), path(2048, L'\0');
    parts.lpszHostName = host.data(); parts.dwHostNameLength = static_cast<DWORD>(host.size());
    parts.lpszUrlPath = path.data(); parts.dwUrlPathLength = static_cast<DWORD>(path.size());
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || (parts.nScheme != INTERNET_SCHEME_HTTPS && !plain_too))
        fail(L"Invalid download address: " + url);
    host.resize(parts.dwHostNameLength); path.resize(parts.dwUrlPathLength);
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
    Internet session(WinHttpOpen(L"ProjectTourline5-setup", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) session.h = WinHttpOpen(L"ProjectTourline5-setup", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    Internet connection(session.h ? WinHttpConnect(session.h, host.c_str(), parts.nPort, 0) : nullptr);
    Internet request(connection.h ? WinHttpOpenRequest(connection.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr);
    const std::wstring offline = L"Could not download " + url +
        L"\n\nCheck your internet connection, then " + again + L". Windows error ";
    // Stop is heard while the server does not answer too: closing the request ends the call that waits for it.
    struct Stopper {
        std::atomic<HINTERNET> live; std::atomic<bool> over{false}; std::thread watch;
        Stopper(HINTERNET h, CopyState& state) : live(h), watch([this, &state] { while (!over) { if (state.cancel) { end(); return; } Sleep(50); } }) {}
        void end() { if (const HINTERNET h = live.exchange(nullptr)) WinHttpCloseHandle(h); }
        ~Stopper() { over = true; watch.join(); end(); }
    } stopper(request.h, state);
    const HINTERNET asked = std::exchange(request.h, nullptr);
    const auto lost = [&] { const DWORD e = GetLastError(); if (state.cancel) throw Cancelled{}; fail(offline + std::to_wstring(e) + L"."); };
    if (!asked || !WinHttpSendRequest(asked, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(asked, nullptr))
        lost();
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(asked, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) fail(L"Could not download " + url + L" (server answered " + std::to_wstring(status) + L"). Later, " + again + L".");
    std::ofstream out(destination, std::ios::binary | std::ios::trunc);
    if (!out) fail(L"Could not write " + destination.wstring());
    std::vector<char> buffer(1 << 16);
    ULONGLONG last = 0;
    for (;;) {
        if (state.cancel) throw Cancelled{};
        DWORD got = 0;
        if (!WinHttpReadData(asked, buffer.data(), static_cast<DWORD>(buffer.size()), &got)) lost();
        if (!got) break;
        out.write(buffer.data(), got);
        if (!out) fail(L"Could not write " + destination.wstring() + L". Check free space.");
        state.copied += got;
        if (easy_setup && GetTickCount64() - last >= 250) {
            last = GetTickCount64();
            setup_progress(0.03 + 0.02 * state.copied / std::max<uint64_t>(state.total, 1), "Downloading RPCS3 (used only to unpack your disc's update)");
        }
    }
}
// Download (or take PT5_RPCS3_ARCHIVE / an earlier download) and check the pinned identity.
//
// When the official address fails (blocked, offline, moved), setup tries the
// mirrors (pt5-player.json rpcs3_mirror_urls / sevenzip_mirror_urls, or
// PT5_RPCS3_MIRRORS / PT5_SEVENZIP_MIRRORS, '|'-separated), then a copy the
// player downloaded themselves: the same file name in <storage>\downloads or
// their Downloads folder (PT5_DOWNLOADS_DIR overrides it; PT5_MANUAL_DOWNLOADS=0
// looks in neither). Every copy must match the pinned size and SHA-256, so only
// the exact official file is ever used. If all fail, the error says where to
// get the file and where to put it.
#ifndef PT5_RPCS3_MIRRORS
#define PT5_RPCS3_MIRRORS L""
#endif
#ifndef PT5_SEVENZIP_MIRRORS
#define PT5_SEVENZIP_MIRRORS L""
#endif
static std::vector<std::wstring> split_bar(const std::wstring& s) {
    std::vector<std::wstring> out;
    for (size_t at = 0; at <= s.size();) {
        const size_t end = std::min(s.find(L'|', at), s.size());
        if (end > at) out.push_back(s.substr(at, end - at));
        at = end + 1;
    }
    return out;
}
static std::vector<fs::path> manual_download_dirs() {
    if (env(L"PT5_MANUAL_DOWNLOADS") == L"0") return {};
    std::vector<fs::path> dirs{data / L"downloads"};
    if (const auto o = env(L"PT5_DOWNLOADS_DIR"); !o.empty()) dirs.push_back(o);
    else {
        PWSTR known = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &known)) && known) dirs.push_back(known);
        CoTaskMemFree(known);
    }
    return dirs;
}
static bool pinned_match(const fs::path& p, const std::wstring& sha256, uint64_t bytes) {
    std::error_code ec;
    return fs::is_regular_file(p, ec) && fs::file_size(p, ec) == bytes && !ec && hash(p) == sha256;
}
static fs::path pinned_file(const std::wstring& url, const fs::path& destination, const std::wstring& sha256,
                            uint64_t bytes, const std::wstring& local_override, const wchar_t* what,
                            const std::wstring& mirrors = {}) {
    const fs::path local = local_override.empty() ? destination : fs::absolute(local_override);
    if (pinned_match(local, sha256, bytes)) return local;
    if (!local_override.empty())
        fail(local.wstring() + L" is not the pinned " + what + L" this launcher was built for. Remove the override or supply the matching file.");
    const std::wstring name = url.substr(url.find_last_of(L'/') + 1);
    std::vector<std::wstring> urls{url};
    for (const auto& m : split_bar(mirrors)) urls.push_back(m);
    for (;;) {   // again when the player asks for it, in the launcher's window
    for (const auto& dir : manual_download_dirs())
        if (pinned_match(dir / name, sha256, bytes)) return dir / name;
    std::wstring tried;
    for (const auto& from : urls) {
        CopyState state; state.total = bytes;
        {
            std::lock_guard<std::mutex> guard(state.mutex);
            state.current = std::wstring(L"Downloading the official ") + what +
                L" build that setup uses to unpack the update on your disc. It is removed when setup finishes.";
        }
        try {
            with_progress(L"Preparing Gran Turismo 5", state.current.c_str(), state, [&] { http_download(from, destination, state); });
            if (pinned_match(destination, sha256, bytes)) return destination;
            tried += L"\n- " + from + L": the file was incomplete or not the pinned build";
        } catch (const Failure& f) {
            const auto cut = f.message.find(L"\n\n");
            tried += L"\n- " + (cut == std::wstring::npos ? f.message : f.message.substr(0, cut));
        }
        std::error_code ignored; fs::remove(destination, ignored);
    }
    const auto dirs = manual_download_dirs();
    wchar_t size[32]; swprintf(size, 32, L"%.1f MB", bytes / 1048576.0);
    if (ui::is_open() && !silent_errors) {
        ui::Question q; q.head = L"Game setup"; q.title = std::wstring(what) + L" could not be downloaded"; q.cancel = 3;
        q.text = L"Check your internet connection, then try again." + (dirs.empty() ? std::wstring{} :
                 L"\n\nYour browser may get through where setup did not. Save the file " + name + L" (" + size + L") in your Downloads folder and keep its name. Then choose \"Try again\": "
                 L"setup finds it there, and only accepts the exact official file.") + L"\n\nWhat was tried:" + tried;
        q.choices = {{1, L"Try again"}};
        if (!dirs.empty()) q.choices.push_back({2, L"Open the download page", L"Your browser downloads " + name});
        q.choices.push_back({3, L"Stop the setup", L"Nothing was changed"});
        int id;
        while ((id = ui::ask(q).id) == 2) { q.chosen = 0; open_outside(url); }
        if (id != 1) throw Cancelled{};
        continue;
    }
    if (dirs.empty()) fail(std::wstring(L"Setup could not download ") + what + L"." + tried + L"\n\nRun setup again later.");
    std::wstring where;
    for (const auto& d : dirs) where += L"\n  " + d.wstring();
    fail(std::wstring(L"Setup could not download ") + what + L"." + tried + L"\n\n"
         L"Download it yourself from this address (your browser may get through where setup could not):\n  " + url +
         L"\n\nKeep its name, " + name + L" (" + size + L"), and save it in one of these folders:" + where +
         L"\n\nThen run setup again. Setup checks the file's SHA-256, so only the exact official file is used.");
    }
}
static fs::path managed_rpcs3() {
    const auto dir = tools_root() / L"rpcs3", exe = dir / L"rpcs3.exe", stamp = dir / L"pt5-rpcs3.txt";
    if (fs::is_regular_file(exe) && fs::is_regular_file(stamp)) {
        std::wifstream in(stamp); std::wstring pinned; std::getline(in, pinned);
        if (pinned == PT5_RPCS3_SHA256) { fs::create_directories(dir / L"log"); return exe; }
    }
    steps.begin(Stage::tools);
    setup_progress(0.03, "Downloading RPCS3 (used only to unpack your disc's update)");
    if (fs::exists(dir)) remove_tools();
    fs::create_directories(dir);
    const auto mirrors = env(L"PT5_RPCS3_MIRRORS");
    const auto archive = pinned_file(PT5_RPCS3_URL, tools_root() / L"rpcs3.7z", PT5_RPCS3_SHA256, PT5_RPCS3_BYTES,
                                     env(L"PT5_RPCS3_ARCHIVE"), L"RPCS3", mirrors.empty() ? PT5_RPCS3_MIRRORS : mirrors);
    setup_progress(0.05, "Unpacking RPCS3");
    std::array<wchar_t, MAX_PATH> system{};
    const UINT length = GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size()));
    const fs::path tar = length ? fs::path(system.data()) / L"tar.exe" : fs::path{};
    // Windows 11's tar reads 7z; older Windows uses 7-Zip's own pinned extractor.
    if (!tar.empty() && fs::is_regular_file(tar) && env(L"PT5_RPCS3_NO_TAR") != L"1")
        run(tar, L"-xf " + quote(archive) + L" -C " + quote(dir), dir, L"unpack-rpcs3");
    if (!fs::is_regular_file(exe)) {
        const auto zip_mirrors = env(L"PT5_SEVENZIP_MIRRORS");
        const auto sevenzip = pinned_file(PT5_SEVENZIP_URL, tools_root() / L"7zr.exe", PT5_SEVENZIP_SHA256,
                                          PT5_SEVENZIP_BYTES, env(L"PT5_SEVENZIP_EXE"), L"7-Zip extractor",
                                          zip_mirrors.empty() ? PT5_SEVENZIP_MIRRORS : zip_mirrors);
        run(sevenzip, L"x -y " + quote(L"-o" + dir.wstring()) + L" " + quote(archive), dir, L"unpack-rpcs3");
    }
    if (!fs::is_regular_file(exe)) fail(L"RPCS3 could not be unpacked. See logs\\unpack-rpcs3.err, then run setup again.");
    std::error_code ignored;
    if (archive == tools_root() / L"rpcs3.7z") fs::remove(archive, ignored);
    // Nothing but the install dialog setup answers: no welcome or notice boxes.
    // Pre-create log/ so headless RPCS3 can open log/RPCS3.log before any GUI run (#91).
    fs::create_directories(dir / L"GuiConfigs");
    fs::create_directories(dir / L"log");
    std::ofstream(dir / L"GuiConfigs/CurrentSettings.ini", std::ios::binary)
        << "[main_window]\r\ninfoBoxEnabledWelcome=false\r\ninfoBoxEnabledInstallPUP=false\r\ninfoBoxEnabledInstallPKG=false\r\n";
    std::wofstream(stamp) << PT5_RPCS3_SHA256 << L'\n';
    return exe;
}
// ---- Answering RPCS3's package dialog --------------------------------------
template <class T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** put() { if (p) { p->Release(); p = nullptr; } return &p; }
    T* operator->() const { return p; }
};
static Com<IUIAutomationElement> find_named(IUIAutomation* uia, IUIAutomationElement* root, CONTROLTYPEID type, const wchar_t* name) {
    Com<IUIAutomationElement> found;
    VARIANT t{}; t.vt = VT_I4; t.lVal = type;
    VARIANT n{}; n.vt = VT_BSTR; n.bstrVal = SysAllocString(name);
    Com<IUIAutomationCondition> by_type, by_name, both;
    if (SUCCEEDED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, t, by_type.put())) &&
        SUCCEEDED(uia->CreatePropertyCondition(UIA_NamePropertyId, n, by_name.put())) &&
        SUCCEEDED(uia->CreateAndCondition(by_type.p, by_name.p, both.put())))
        root->FindFirst(TreeScope_Descendants, both.p, found.put());
    VariantClear(&n);
    return found;
}
// RPCS3's "PKG Installation" dialog: untick "Precompile caches" (which would
// compile the whole game in RPCS3) and press Install. True once pressed.
static bool press_install(IUIAutomation* uia, DWORD pid) {
    Com<IUIAutomationElement> root; Com<IUIAutomationCondition> mine; Com<IUIAutomationElementArray> windows;
    VARIANT v{}; v.vt = VT_I4; v.lVal = static_cast<LONG>(pid);
    if (FAILED(uia->GetRootElement(root.put())) || FAILED(uia->CreatePropertyCondition(UIA_ProcessIdPropertyId, v, mine.put())) ||
        FAILED(root->FindAll(TreeScope_Children, mine.p, windows.put())) || !windows.p) return false;
    int count = 0; windows->get_Length(&count);
    for (int i = 0; i < count; ++i) {
        Com<IUIAutomationElement> window;
        if (FAILED(windows->GetElement(i, window.put()))) continue;
        auto install_button = find_named(uia, window.p, UIA_ButtonControlTypeId, L"Install");
        if (!install_button.p) continue;
        auto precompile = find_named(uia, window.p, UIA_CheckBoxControlTypeId, L"Precompile caches");
        Com<IUIAutomationTogglePattern> toggle;
        if (precompile.p && SUCCEEDED(precompile->GetCurrentPatternAs(UIA_TogglePatternId, IID_PPV_ARGS(toggle.put()))) && toggle.p) {
            ToggleState state = ToggleState_Off;
            if (SUCCEEDED(toggle->get_CurrentToggleState(&state)) && state == ToggleState_On) toggle->Toggle();
        }
        Com<IUIAutomationInvokePattern> invoke;
        if (SUCCEEDED(install_button->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(invoke.put()))) && invoke.p &&
            SUCCEEDED(invoke->Invoke())) return true;
    }
    return false;
}
// The package's files are all present: the pinned count and total size.
// Files and bytes under a folder; {0, 0} when it cannot be read.
struct Inventory { uint64_t files = 0, bytes = 0; };
static Inventory inventory(const fs::path& folder) {
    Inventory r; std::error_code error;
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
        if (it->is_regular_file(error)) { ++r.files; r.bytes += it->file_size(error); }
    return error ? Inventory{} : r;
}
// Set while a 04.00 disc's files are installed (disc_0400.h): their number is
// not known beforehand, so the version and a least amount of data are checked.
struct Loose { std::string version; uint64_t least_files = 0, least_bytes = 0; };
static const Loose* loose = nullptr;
static bool package_installed(const fs::path& game, uint64_t expected_files = PT5_DISC_PKG_INSTALLED_FILES, uint64_t expected_bytes = PT5_DISC_PKG_INSTALLED_BYTES) {
    if (!fs::is_regular_file(game / L"PARAM.SFO")) return false;
    const auto have = inventory(game);
    if (loose) return have.files >= loose->least_files && have.bytes >= loose->least_bytes && sfo_value(game / L"PARAM.SFO", "APP_VER") == loose->version;
    return have.files && have.files == expected_files && have.bytes == expected_bytes;
}
static BOOL CALLBACK close_window(HWND window, LPARAM pid) {
    DWORD owner = 0; GetWindowThreadProcessId(window, &owner);
    if (owner == static_cast<DWORD>(pid) && IsWindowVisible(window) && !GetWindow(window, GW_OWNER))
        PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}
static CopyState* package_progress = nullptr;
// Opens RPCS3's installer, answers it, and closes RPCS3 once every file is in
// place. A player can also click Install themselves (PT5_RPCS3_AUTOCLICK=0).
static DWORD install_package(const fs::path& rpcs3, const std::wstring& args, const fs::path& game, uint64_t expected_files = PT5_DISC_PKG_INSTALLED_FILES, uint64_t expected_bytes = PT5_DISC_PKG_INSTALLED_BYTES) {
    Handle job(INVALID_HANDLE_VALUE), process(INVALID_HANDLE_VALUE); DWORD pid = 0;
    const bool headless = package_progress != nullptr;
    const auto rpcs3_log = rpcs3.parent_path() / L"log/RPCS3.log";
    if (headless) { std::error_code ignored; fs::remove(rpcs3_log, ignored); }
    start_child(rpcs3, (headless ? L"--headless " : L"") + args, rpcs3.parent_path(), L"install-package", job, process, &pid);
    if (headless) {
        const auto deadline = GetTickCount64() + 30ull * 60 * 1000;
        while (WaitForSingleObject(process.h, 250) != WAIT_OBJECT_0) {
            if (package_progress->cancel) { TerminateJobObject(job.h, 1); WaitForSingleObject(process.h, 5000); throw Cancelled{}; }
            if (GetTickCount64() > deadline) { TerminateJobObject(job.h, 1); fail(L"The background package installer timed out. See logs\\install-package.err and retry setup."); }
        }
        DWORD code = 1; GetExitCodeProcess(process.h, &code);
        // Pinned RPCS3 0.0.43-20583 extracts successfully, then its headless
        // manual_typemap destructor aborts (0xC0000409). From a console parent
        // it writes fixed_typemap.hpp:220 to stderr; from the GUI launcher
        // (no parent console), install-package.err is empty while log/RPCS3.log
        // records "GUI: Successfully installed ... (title_id=BCUS98114" (#103).
        // PT5_RPCS3_HEADLESS_TEARDOWN_FIX=0 restores the stderr-only check.
        const bool installed = package_installed(game, expected_files, expected_bytes);
        if (code == 0xc0000409 && installed) {
            std::ifstream f(data/L"logs/install-package.err", std::ios::binary);
            std::string error((std::istreambuf_iterator<char>(f)), {});
            if (error.find("Emulation object is unavailable (process teardown)") != std::string::npos &&
                error.find("fixed_typemap.hpp:220") != std::string::npos) {
                code = 0;
            } else if (error.empty() && env(L"PT5_RPCS3_HEADLESS_TEARDOWN_FIX") != L"0") {
                std::ifstream lf(rpcs3_log, std::ios::binary);
                std::string rlog((std::istreambuf_iterator<char>(lf)), {});
                if (rlog.find("GUI: Successfully installed ") != std::string::npos &&
                    rlog.find("title_id=BCUS98114") != std::string::npos) {
                    code = 0;
                }
            }
        }
        if (code != 0 || !installed) {
            std::ofstream f(data/L"logs/install-package.err", std::ios::binary | std::ios::app);
            char diag[128];
            snprintf(diag, sizeof diag, "\n[pt5-launcher] headless RPCS3 exited with code 0x%08lX (installed=%d)\n",
                     (unsigned long)code, installed ? 1 : 0);
            f << diag;
        }
        return code == 0 && installed ? 0 : (code ? code : 1);
    }
    Com<IUIAutomation> uia;
    if (env(L"PT5_RPCS3_AUTOCLICK") != L"0")
        CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(uia.put()));
    bool pressed = false, complete = false; int stable = 0;
    const ULONGLONG deadline = GetTickCount64() + 15ull * 60 * 1000;
    for (;;) {
        const DWORD waited = MsgWaitForMultipleObjects(1, &process.h, FALSE, 500, QS_ALLINPUT);
        if (waited == WAIT_OBJECT_0) break;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (!pressed && uia.p) {
            pressed = press_install(uia.p, pid);
            if (pressed && package_folder.empty()) setup_progress(0.07, "RPCS3 is installing the update from your disc");
        }
        stable = package_installed(game, expected_files, expected_bytes) ? stable + 1 : 0;
        if (stable >= 3) { complete = true; break; }
        if (GetTickCount64() > deadline) break;
    }
    if (complete) {
        EnumWindows(close_window, static_cast<LPARAM>(pid));
        if (WaitForSingleObject(process.h, 20000) != WAIT_OBJECT_0) TerminateJobObject(job.h, 0); // Only our RPCS3.
        return 0;
    }
    if (WaitForSingleObject(process.h, 0) != WAIT_OBJECT_0) {
        TerminateJobObject(job.h, 1);
        fail(L"RPCS3 did not finish installing the package from your disc within 15 minutes. See logs\\install-package.err, then run setup again.");
    }
    DWORD code = 1; GetExitCodeProcess(process.h, &code); return code;
}
static fs::path decrypt_executable(const fs::path& installed, const fs::path& temporary, const fs::path& rpcs3, bool managed = false) {
    const auto original = installed / L"USRDIR/EBOOT.BIN";
    if (!fs::is_regular_file(original)) fail(L"The installed update is missing USRDIR\\EBOOT.BIN. Select your decrypted matching update ELF instead.");
    fs::copy_file(original, temporary / L"EBOOT.BIN");
    if (run(rpcs3, std::wstring(managed ? L"--allow-any-location " : L"") + L"--decrypt " + quote(temporary / L"EBOOT.BIN"),
            rpcs3.parent_path(), L"decrypt") != 0)
        fail(L"RPCS3 decryption failed. See logs\\decrypt.err, or use RPCS3's Decrypt PS3 Binaries menu and select the resulting ELF.");
    const auto result = temporary / L"EBOOT.elf";
    if (!fs::is_regular_file(result)) fail(L"RPCS3 did not produce EBOOT.elf. Decrypt the selected update in RPCS3 and select the ELF.");
    return result;
}
static fs::path installed_executable(const fs::path& installed) {
    for (const wchar_t* name : {L"EBOOT.elf", L"EBOOT.ELF", L"EMAIN.ELF"}) {
        const auto candidate = installed / L"USRDIR" / name;
        if (fs::is_regular_file(candidate) && hash(candidate) == target->sha256) return candidate;
    }
    return {};
}
static fs::path executable_for(const fs::path& installed, const fs::path& temporary, bool* managed) {
    if (const auto found = installed_executable(installed); !found.empty()) return found;
    // PT5_IMPORT_MANAGED_DECRYPT=0: no setup-owned RPCS3 for an imported installation.
    const bool own = managed_rpcs3_enabled() && env(L"PT5_IMPORT_MANAGED_DECRYPT") != L"0";
    TASKDIALOG_BUTTON buttons[] = {{102,L"Decrypt it with setup's own RPCS3 (recommended)\nSetup downloads the official RPCS3 build (37 MB) only to decrypt a temporary copy of EBOOT.BIN, then removes it."},
                                   {100,L"Select my decrypted executable"}, {101,L"Decrypt it using my installed RPCS3"}};
    TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
    td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
    td.pszWindowTitle = L"Project Tourline 5 - game executable";
    td.pszMainInstruction = L"Select the matching GT5 update executable";
    const std::wstring content = L"Choose the decrypted EBOOT.elf from your installed GT5 update " + std::wstring(target->version) +
        L", or let RPCS3 decrypt a temporary copy of EBOOT.BIN. The original files are left unchanged. No game files, keys or RPCS3 are included.";
    td.pszContent = content.c_str();
    td.cButtons = own ? 3 : 2; td.pButtons = own ? buttons : buttons + 1; td.dwCommonButtons = TDCBF_CANCEL_BUTTON; brand(td);
    int choice = IDCANCEL;
    if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) fail(L"Could not open executable setup.");
    if (choice == IDCANCEL) throw Cancelled{};
    if (choice == 102) { *managed = true; return decrypt_executable(installed, temporary, managed_rpcs3(), true); }
    if (choice == 100) return pick(false, L"Select the matching decrypted GT5 EBOOT.elf");
    auto rpcs3 = pick(false, L"Select your installed RPCS3", L"RPCS3 executable", L"rpcs3.exe");
    if (rpcs3.empty()) throw Cancelled{};
    return decrypt_executable(installed, temporary, rpcs3);
}
static fs::path validate_engine();
// The update on the 02.00 disc: there and complete. read: its contents too, once for the same file.
// A real file with it, for hashing and for RPCS3. From a disc image it is copied out, beside the image's disc folder
// (disc_iso.h); configure() removes the copy.
static fs::path disc_package_file(const fs::path& disc) {
    const auto package = disc/L"INSDIR/DATA000.PKG"; std::error_code ec;
    const auto from = extent_of(package, ec);
    if (ec || !from.image) return package;
    const auto copy = disc.parent_path()/L"DATA000.PKG";
    if (fs::file_size(copy, ec) == from.size && !ec) return copy;
    if (fs::space(disc).available < from.size + (64ull << 20)) wrong(L"There is not enough free space in " + data.wstring() + L" to copy the update out of your disc image.");
    const fs::path part = copy.wstring() + L".part";
    CopyState state; state.total = from.size; state.current = L"Copying the game's update out of your disc image.";
    const auto body = [&] {
        std::ifstream in(from.host, std::ios::binary); in.seekg(static_cast<std::streamoff>(from.at));
        std::ofstream out(part, std::ios::binary | std::ios::trunc); std::vector<char> b(4 << 20);
        for (uint64_t left = from.size; left;) {
            if (state.cancel || (package_progress && package_progress->cancel)) throw Cancelled{};
            const auto n = static_cast<std::streamsize>(std::min<uint64_t>(left, b.size()));
            if (!in.read(b.data(), n)) fail(L"Could not read " + from.host.wstring());
            if (!out.write(b.data(), n)) fail(L"Could not write " + part.wstring() + L". Check free space.");
            left -= n; state.copied += n;
        }
        out.close(); if (!out) fail(L"Could not write " + part.wstring() + L". Check free space.");
    };
    try { if (package_progress) body(); else with_progress(L"Preparing Gran Turismo 5", state.current.c_str(), state, body); }   // a worker has its own bar
    catch (...) { fs::remove(part, ec); throw; }
    fs::rename(part, copy); return copy;
}
static void disc_package(const fs::path& disc, bool read = true) {
    auto package = disc/L"INSDIR/DATA000.PKG"; std::error_code e;
    const auto bytes = disc_size(package, e);
    if (e || !bytes)
        wrong(in_window(L"Your disc copy has no PS3_GAME\\INSDIR\\DATA000.PKG. That is the update stored on the disc, and the game needs it.\n\nCopy or extract the disc again with its INSDIR folder. Or keep this copy and choose a finished installation under \"Game data\".",
            L"Your disc dump is missing PS3_GAME\\INSDIR\\DATA000.PKG, which contains the required 01.04 files. Restore the INSDIR folder from your supported BCUS98114 v02.00 disc, or import an existing 01.04 installation. No separate update download is needed for this disc."), L"Incomplete");
    if (read && bytes == PT5_DISC_PKG_BYTES) package = disc_package_file(disc);
    static std::wstring good; const auto id = disc_check::identity(package);
    if (bytes != PT5_DISC_PKG_BYTES || (read && (id.empty() || id != good) && hash(package) != PT5_DISC_PKG_SHA256))
        wrong(in_window(L"The update stored on your disc (PS3_GAME\\INSDIR\\DATA000.PKG) is damaged or incomplete in this copy.\n\nCopy or extract the disc again. Or keep this copy and choose a finished installation under \"Game data\".",
            L"The disc's DATA000.PKG does not match the supported BCUS98114 v02.00 package. Check your dump, or import matching installed 01.04 data. RPCS3 has not been started."), L"Damaged");
    if (read) good = id;
}
// The finished 01.04 in the player's own RPCS3, or empty when there is no GT5 in it. Refuses an RPCS3 that
// setup must not touch.
static fs::path rpcs3_installation(const fs::path& rpcs3, bool managed) {
    if (_wcsicmp(rpcs3.filename().c_str(), L"rpcs3.exe") || !fs::is_regular_file(rpcs3))
        wrong(L"Select your installed rpcs3.exe to prepare the game from your disc.", L"Not found");
    const auto root = rpcs3.parent_path();
    // A custom VFS can redirect installation to an unrelated game directory.
    // Leave it to the explicit existing-installation route, rather than guess.
    // Setup's own copy writes a default vfs.yml on its first start.
    if (!managed && (fs::exists(root/L"config/vfs.yml") || fs::exists(root/L"vfs.yml")))
        wrong(L"This RPCS3 folder has a custom virtual-filesystem configuration. Import your existing 01.04 game-data folder, or use a separate RPCS3 folder with default paths for disc preparation.", L"Cannot be used");
    const auto game = root/L"dev_hdd0/game/BCUS98114";
    // Never replace another version of the player's RPCS3 game data.
    if (!fs::exists(game)) return {};
    if (!fs::is_regular_file(game/L"PARAM.SFO") ||
        sfo_value(game/L"PARAM.SFO", "TITLE_ID") != "BCUS98114" ||
        sfo_value(game/L"PARAM.SFO", "APP_VER") != "01.04")
        wrong(L"This RPCS3 folder already contains another GT5 version or an incomplete installation. To keep it unchanged, use a separate RPCS3 folder for setup, or import an existing 01.04 installation.", L"Cannot be used");
    return installed_folder(game);
}
// Install the package supplied on the supported disc, without booting the game
// or asking the player to locate an update download. RPCS3 owns PKG decryption.
static fs::path disc_update(const fs::path& disc, const fs::path& rpcs3, bool managed = false) {
    if (const auto there = rpcs3_installation(rpcs3, managed); !there.empty()) return there;
    const auto game = rpcs3.parent_path()/L"dev_hdd0/game/BCUS98114";
    disc_package(disc);
    const auto package = disc_package_file(disc);
    if (!silent_errors && !managed) {
        TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
        td.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
        td.pszWindowTitle = L"Project Tourline 5 - prepare from disc";
        td.pszMainInstruction = L"Install the files already on your disc";
        td.pszContent = L"Close any running RPCS3 window first. Setup will open your disc's bundled package in your RPCS3, press Install, and close RPCS3 when the files are in place. Leave its window alone until it closes. You do not need to boot GT5 or download an update.\n\nRPCS3 installs the package into its own game-data folder. Setup then imports a verified copy and decrypts a temporary copy of its executable.";
        td.dwCommonButtons = TDCBF_OK_BUTTON | TDCBF_CANCEL_BUTTON; brand(td);
        int choice = IDCANCEL;
        if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) fail(L"Could not open disc preparation instructions.");
        if (choice != IDOK) throw Cancelled{};
    }
    setup_progress(0.06, package_progress ? "Installing the base files from your disc" : "Installing the update from your disc with RPCS3 (its window opens and closes by itself)");
    if (install_package(rpcs3, std::wstring(managed ? L"--allow-any-location " : L"") + L"--installpkg " + quote(package), game) != 0)
        fail(L"RPCS3 could not install the package from your disc. See logs\\install-package.err. Close other RPCS3 windows and retry.");
    if (!fs::is_regular_file(game/L"PARAM.SFO"))
        fail(L"The disc package was not found in RPCS3's standard game-data folder after installation. Close other RPCS3 windows and retry; if RPCS3 asks, click Install and close RPCS3 when finished. If you use a custom dev_hdd0 location, " + in_window(L"choose that installed 01.04 folder with \"Use an installation\" instead.", L"select that installed 01.04 folder in the optional Installed data input instead."));
    return installed_folder(game);
}
// Validate every input before RPCS3 starts. These pins cover the complete
// official chain through 2.11; later updates and other regions are never inferred.
// Packages are matched by size and SHA-1, so their file names do not matter, in
// the chosen folder and up to three folders below it (links are not followed).
// PT5_UPDATE_SCAN=0: only the official file names at the top level (the old rule).
// first: the packages before it are on the player's disc already (disc 04.00).
struct PackageScan { std::vector<fs::path> files; std::vector<std::wstring> damaged; };   // damaged: an official name with the wrong size
static PackageScan scan_packages(const fs::path& folder, size_t first) {   // regular files whose size is a pinned package size
    PackageScan r; std::error_code ec;
    fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end;
    for (size_t seen = 0; !ec && it != end && seen < 50000; it.increment(ec), ++seen) {
        const fs::path p = it->path();
        const DWORD attributes = GetFileAttributesW(p.c_str());
        std::error_code e2;
        const bool dir = it->is_directory(e2);
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            if (dir) it.disable_recursion_pending();
            continue;
        }
        if (dir) { if (it.depth() >= 3) it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(e2)) continue;
        const auto size = it->file_size(e2);
        if (e2) continue;
        bool sized = false;
        for (size_t i = first; i < std::size(update_packages); ++i) {
            const auto& pkg = update_packages[i];
            if (size == pkg.bytes) sized = true;
            else if (_wcsicmp(p.filename().c_str(), pkg.file) == 0) r.damaged.push_back(std::wstring(pkg.version) + L": " + p.wstring());
        }
        if (sized) r.files.push_back(p);
    }
    std::sort(r.files.begin(), r.files.end());
    return r;
}
static void verify_packages(const fs::path& folder, size_t first = 0) {
    const size_t count = std::size(update_packages);
    const std::wstring all = std::to_wstring(count - first) + L" BCUS98114 update packages, " +
        (first < count ? update_packages[first].version : L"") + L" through 02.11";
    package_files.assign(count, {});
    if (env(L"PT5_UPDATE_SCAN") == L"0") {
        CopyState state; state.total = count - first;
        with_progress(L"Checking GT5 2.11 update packages", L"Checking every required package before installation. No game files are downloaded.", state, [&] {
            for (size_t i = first; i < count; ++i) {
                const auto& pkg = update_packages[i];
                if (state.cancel) throw Cancelled{};
                const auto file = folder/pkg.file;
                if (fs::exists(file) && (GetFileAttributesW(file.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT))
                    fail(L"Update package links are not supported: " + file.wstring());
                if (!fs::is_regular_file(file) || fs::file_size(file) != pkg.bytes || hash(file, true, 32) != pkg.sha1)
                    fail(L"Missing or damaged GT5 update " + std::wstring(pkg.version) + L":\n\n" + file.wstring() + L"\n\nProvide all " + all + L". No installed version has been changed.");
                package_files[i] = file;
                ++state.copied;
            }
        });
        return;
    }
    if (!fs::is_directory(folder)) wrong(L"The update packages folder was not found:\n\n" + folder.wstring());
    const auto scan = scan_packages(folder, first);
    const auto& candidates = scan.files; const auto& damaged = scan.damaged;
    std::vector<std::wstring> wrong;     // right size, other contents
    CopyState state; state.total = candidates.size();
    with_progress(L"Checking GT5 2.11 update packages", L"Finding and checking every required package before installation. File names do not matter. No game files are downloaded.", state, [&] {
        for (const auto& file : candidates) {
            if (state.cancel) throw Cancelled{};
            bool open = false;
            for (size_t i = first; i < count; ++i)
                if (package_files[i].empty() && fs::file_size(file) == update_packages[i].bytes) open = true;
            if (open) {
                const auto sha1 = hash(file, true, 32);
                bool matched = false;
                for (size_t i = first; i < count; ++i)
                    if (package_files[i].empty() && fs::file_size(file) == update_packages[i].bytes && sha1 == update_packages[i].sha1) {
                        package_files[i] = file; matched = true; break;
                    }
                if (!matched && _wcsicmp(file.extension().c_str(), L".pkg") == 0) wrong.push_back(file.wstring());
            }
            ++state.copied;
        }
    });
    std::wstring missing;
    size_t missing_n = 0;
    for (size_t i = first; i < count; ++i)
        if (package_files[i].empty()) { missing += (missing.empty() ? L"" : L", ") + std::wstring(update_packages[i].version); ++missing_n; }
    for (size_t i = 0; i < count; ++i)
        if (!package_files[i].empty())
            fwprintf(stderr, L"[updates] %ls: %ls\n", update_packages[i].version, package_files[i].c_str());
    if (!missing_n) return;
    std::wstring message = L"GT5 2.11 setup needs all " + all + L". " +
        std::to_wstring(missing_n) + L" of them " + (missing_n == 1 ? L"was" : L"were") + L" not found in\n\n" + folder.wstring() +
        L"\n\nMissing: " + missing + L".\n\nSetup looks in that folder and up to three folders below it, and recognises each package by its "
        L"contents, so the file names do not matter.";
    for (const auto& d : damaged) message += L"\n\nWrong size (incomplete download?): " + d;
    for (size_t i = 0; i < wrong.size() && i < 4; ++i) message += L"\n\nNot a matching official package: " + wrong[i];
    message += L"\n\nNo installed version has been changed.";
    ::wrong(message);
}
// Disc 04.00: its own package first, then the player's packages after it. Each
// completed step is recorded (tools-v211/rpcs3/disc-0400.ini), so a retry goes
// on only from a folder that still holds exactly what that step left.
static void install_updates_0400(const fs::path& disc, const disc0400::Bundled& own, size_t first, const fs::path& rpc, const fs::path& game) {
    const size_t count = std::size(update_packages);
    const auto record = rpc.parent_path()/L"disc-0400.ini";
    const auto narrow = [](const wchar_t* v) { return std::string(v, v + wcslen(v)); };
    size_t done = 0;   // steps completed: 1 = the disc's package, then one per update
    if (fs::exists(game)) {
        const auto have = inventory(game);
        const auto stored = profile(record, L"game", L"step");
        if (have.files && fs::is_regular_file(game/L"PARAM.SFO")) {
            const auto version = sfo_value(game/L"PARAM.SFO", "APP_VER");
            for (size_t step = 1; step <= 1 + count - first; ++step)
                if (version == (step == 1 ? own.app_ver : narrow(update_packages[first + step - 2].version)) &&
                    stored == std::wstring(version.begin(), version.end()) + L"|" + std::to_wstring(have.files) + L"|" + std::to_wstring(have.bytes)) done = step;
        }
        if (!done) fs::rename(game, game.parent_path()/(L"incomplete-"+unique_name()));
    }
    steps.begin(Stage::install);
    CopyState progress; progress.total = 1 + count - first; progress.copied = done;
    with_progress(L"Installing GT5 2.11", L"Installing your disc's update and your update packages in the background. RPCS3 does not open a window.", progress, [&] {
    struct Scope { explicit Scope(CopyState& p) { package_progress = &p; } ~Scope() { package_progress = nullptr; loose = nullptr; } } scope(progress);
    for (size_t step = done; step <= count - first; ++step) {
        if (progress.cancel) throw Cancelled{};
        const bool base = step == 0;
        const std::string version = base ? own.app_ver : narrow(update_packages[first + step - 1].version);
        const std::wstring wide(version.begin(), version.end());
        const auto before = base ? Inventory{} : inventory(game);
        // The disc package's data is its files plus a table of about 70 bytes a file.
        const uint64_t table = own.items * 400 + 65536;
        const Loose expect{version, base ? 1 : before.files, base && own.data > table ? own.data - table : 0};
        loose = &expect;
        { std::lock_guard<std::mutex> guard(progress.mutex); progress.current = base ? L"Installing update " + wide + L" from your disc" : L"Installing GT5 update " + wide; }
        setup_progress(0.06 + 0.035 * step / (1 + count - first), ((base ? "Installing from your disc: update " : "Installing GT5 update ") + version).c_str());
        const auto package = base ? disc_package_file(disc) : package_files[first + step - 1];
        if (install_package(rpc, L"--allow-any-location --installpkg " + quote(package), game) != 0 || !package_installed(game))
            fail(L"RPCS3 did not finish GT5 update " + wide + (base ? L" from your disc" : L"") + L". See logs\\install-package.err and retry. Existing playable installations are unchanged.");
        loose = nullptr;
        const auto now = inventory(game);
        fwprintf(stderr, L"[disc-0400] %ls: %llu files, %llu bytes\n", wide.c_str(), static_cast<unsigned long long>(now.files), static_cast<unsigned long long>(now.bytes));
        atomic_ini(record, {{L"step", wide + L"|" + std::to_wstring(now.files) + L"|" + std::to_wstring(now.bytes)}});
        progress.copied = step + 1;
    }
    });
    // The 02.00 disc's chain ends at a known number of files. This one should
    // too; a difference is not an error (nobody has measured it) but is logged.
    const auto end = inventory(game); const auto& last = update_packages[count - 1];
    const bool same = end.files == last.files && end.bytes == last.installed_bytes;
    fwprintf(stderr, L"[disc-0400] finished: %llu files, %llu bytes; the 02.00 disc's chain ends at %llu files, %llu bytes (%ls)\n",
             static_cast<unsigned long long>(end.files), static_cast<unsigned long long>(end.bytes), last.files, last.installed_bytes, same ? L"the same" : L"DIFFERENT");
    try {
        std::ofstream f(data/L"logs/disc-0400-install.txt", std::ios::binary);
        f << "disc update " << own.app_ver << "\ninstalled files " << end.files << " bytes " << end.bytes << "\n02.00 disc's chain files " << last.files << " bytes " << last.installed_bytes
          << (same ? "\nthe same\n" : "\nDIFFERENT\n");
    } catch (...) {}
}
static fs::path install_updates(const fs::path& disc, fs::path& executable) {
    const bool disc04 = disc0400::is(disc);
    disc0400::Bundled own;
    size_t first = 0;
    if (disc04) { setup_progress(0.03, "Checking the update on your disc"); own = disc0400::bundled(disc); first = disc0400::covered(own); }
    if (first < std::size(update_packages)) {
        if (package_folder.empty())
            wrong(L"Your disc is GT5 04.00 (XL Edition) and carries update " + std::wstring(own.app_ver.begin(), own.app_ver.end()) +
                 L". It is set up as GT5 2.11, which also needs these official BCUS98114 update packages from you:\n\n" + disc0400::wanted(first) +
                 L"\n\nPut them in one folder and select it as the GT5 2.11 update packages. Setup does not download them.");
        verify_packages(package_folder, first);
    } else package_files.assign(std::size(update_packages), {});
    if (!managed_rpcs3_enabled()) fail(L"2.11 package installation requires setup's isolated RPCS3. Enable it, supply its pinned archive with PT5_RPCS3_ARCHIVE, or import an existing 2.11 installation.");
    if (fs::space(data).available < 2ull * update_packages[std::size(update_packages)-1].installed_bytes + (512ull<<20))
        wrong(L"GT5 2.11 setup needs about 8.3 GiB free for its isolated installation and verified import. Free some space and retry.");
    const auto rpc = managed_rpcs3();
    const auto game = rpc.parent_path()/L"dev_hdd0/game/BCUS98114";
    if (disc04) { install_updates_0400(disc, own, first, rpc, game); executable = rpc; return game; }
    int completed = -1;
    if (fs::exists(game)) {
        if (fs::is_regular_file(game/L"PARAM.SFO") && sfo_value(game/L"PARAM.SFO", "TITLE_ID") == "BCUS98114") {
            const auto version = sfo_value(game/L"PARAM.SFO", "APP_VER");
            if (version == "01.04" && package_installed(game)) completed = 0;
            for (size_t i = 0; i < std::size(update_packages); ++i) {
                const auto& p = update_packages[i];
                if (version == std::string(p.version, p.version+wcslen(p.version)) && package_installed(game, p.files, p.installed_bytes)) completed = static_cast<int>(i)+1;
            }
        }
        // Preserve a partial attempt for inspection. Never repair a live profile.
        if (completed < 0) fs::rename(game, game.parent_path()/(L"incomplete-"+unique_name()));
    }
    steps.begin(Stage::install);
    CopyState progress; progress.total = std::size(update_packages)+1;
    progress.copied = completed < 0 ? 0 : completed+1;
    with_progress(L"Installing GT5 2.11", L"Applying your update packages in the background. RPCS3 does not open a window.", progress, [&] {
    struct ProgressScope { ProgressScope(CopyState& p) { package_progress=&p; } ~ProgressScope() { package_progress=nullptr; } } scope(progress);
    if (completed < 0) {
        { std::lock_guard<std::mutex> guard(progress.mutex); progress.current=L"Installing base files from your disc"; }
        const Target* selected = target; target = &targets[0];
        try { disc_update(disc, rpc, true); } catch (...) { target = selected; throw; }
        target = selected; completed = 0; progress.copied=1;
    }
    for (size_t i = static_cast<size_t>(completed); i < std::size(update_packages); ++i) {
        const auto& p = update_packages[i];
        if (progress.cancel) throw Cancelled{};
        { std::lock_guard<std::mutex> guard(progress.mutex); progress.current=L"Installing GT5 update "+std::wstring(p.version); }
        std::string message = "Installing GT5 update " + std::string(p.version, p.version+wcslen(p.version));
        setup_progress(0.07 + 0.025 * i / std::size(update_packages), message.c_str());
        if (install_package(rpc, L"--allow-any-location --installpkg " + quote(package_files[i]), game, p.files, p.installed_bytes) != 0 ||
            !package_installed(game, p.files, p.installed_bytes) ||
            sfo_value(game/L"PARAM.SFO", "APP_VER") != std::string(p.version, p.version+wcslen(p.version)))
            fail(L"RPCS3 did not finish GT5 update " + std::wstring(p.version) + L". See logs\\install-package.err and retry. Existing playable installations are unchanged.");
        progress.copied=i+2;
    }
    });
    executable = rpc; return game;
}
// The player chose Quit at the game copy warning. RecompLauncher maps the exit
// code to its own message (launcher/recomplauncher.json, exit_codes).
struct DiscRefused {};
constexpr int disc_refused_exit = 3;
enum class DiscCheck { setup, play, verify };
// Joins a split GT.VOL (volume_parts) into joined_volume(), unless that is
// already a join of these same parts (disc-join\join.ini records each part's
// path, size and write time). The parts must add up to the retail GT.VOL's
// size; the storage drive needs that much free space and must not be FAT.
static void join_split_volume(const fs::path& game) {
    if (fs::is_regular_file(game / L"USRDIR" / L"GT.VOL")) return;
    const auto parts = volume_parts(game);
    if (parts.empty()) return;
    const auto out = joined_volume(), dir = out.parent_path(), ini = dir / L"join.ini";
    std::wstring signature; uint64_t total = 0;
    for (const auto& part : parts) { total += fs::file_size(part); signature += disc_check::identity(part); }
    std::error_code ec;
    if (fs::file_size(out, ec) == total && !ec && profile(ini, L"game", L"parts") == signature) return;
    uint64_t expected = 0;
    if (!disc0400::is(game))   // that disc's size is not known: its parts must look complete instead
        for (const auto& e : disc_check::reference()) if (e.path == L"USRDIR/GT.VOL") expected = e.bytes;
    if (!expected && parts.size() > 1)
        for (size_t i = 0; i < parts.size(); ++i)
            if (i + 1 < parts.size() ? fs::file_size(parts[i]) != fs::file_size(parts[0]) : fs::file_size(parts[i]) > fs::file_size(parts[0]))
                wrong(L"Your disc copy has GT.VOL split into " + std::to_wstring(parts.size()) + L" parts (GT.VOL.66600 ...) in\n  " +
                     (game / L"USRDIR").wstring() + L"\nbut part " + std::to_wstring(i + 1) + L" has an unexpected size. Copy the GT.VOL.666xx files again, then run setup again.");
    if (expected && total != expected)
        wrong(L"Your disc copy has GT.VOL split into " + std::to_wstring(parts.size()) + L" parts (GT.VOL.66600 ...) in\n  " +
             (game / L"USRDIR").wstring() + L"\nbut they add up to " + std::to_wstring(total) + L" bytes, and the retail GT.VOL is " +
             std::to_wstring(expected) + L". A part is missing or incomplete: copy the GT.VOL.666xx files again, then run setup again.");
    fs::create_directories(dir);
    runtime_path(out);
    std::array<wchar_t, MAX_PATH> root{}, fsname{};
    if (GetVolumePathNameW(dir.c_str(), root.data(), static_cast<DWORD>(root.size())) &&
        GetVolumeInformationW(root.data(), nullptr, 0, nullptr, nullptr, nullptr, fsname.data(), static_cast<DWORD>(fsname.size())) &&
        _wcsnicmp(fsname.data(), L"FAT", 3) == 0)
        wrong(L"Your disc copy has GT.VOL split into parts, which setup joins into one 12 GB file in the storage folder, but the storage drive ("
             + std::wstring(root.data()) + L") is " + fsname.data() + L", which cannot hold a file that large. Choose storage on an NTFS or exFAT drive.");
    ULARGE_INTEGER free{};
    const uint64_t have = fs::exists(out) ? fs::file_size(out) : 0;
    if (GetDiskFreeSpaceExW(dir.c_str(), &free, nullptr, nullptr) && free.QuadPart + have < total + (256ull << 20)) {
        wchar_t need[64]; swprintf(need, 64, L"%.1f GB", total / 1e9);
        wrong(L"Your disc copy has GT.VOL split into parts, which setup joins into one file in the storage folder. That needs " +
             std::wstring(need) + L" free on " + root.data() + L". Free some space or choose storage on another drive, then run setup again.");
    }
    const fs::path tmp = out.wstring() + L".part";
    CopyState state; state.total = total;
    {
        std::lock_guard<std::mutex> guard(state.mutex);
        state.current = L"Your disc copy stores GT.VOL in parts (GT.VOL.66600 ...), as a FAT32 drive requires. Setup joins them "
                        L"into one file in the storage folder; the parts are only read.";
    }
    try {
        with_progress(L"Preparing Gran Turismo 5", state.current.c_str(), state, [&] {
            std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
            if (!o) fail(L"Could not write " + tmp.wstring());
            std::vector<char> buffer(4 << 20);
            for (const auto& part : parts) {
                std::ifstream in(part, std::ios::binary);
                if (!in) fail(L"Could not read " + part.wstring());
                while (in) {
                    if (state.cancel) throw Cancelled{};
                    in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
                    const auto got = in.gcount();
                    if (got <= 0) break;
                    o.write(buffer.data(), got);
                    if (!o) fail(L"Could not write " + tmp.wstring() + L". Check free space.");
                    state.copied += static_cast<uint64_t>(got);
                    const auto now = GetTickCount64();
                    if (easy_setup && now - state.last_progress_ms >= 250) {
                        state.last_progress_ms = now;
                        setup_progress(0.015 + 0.005 * state.copied / std::max<uint64_t>(total, 1), "Joining your disc's split GT.VOL");
                    }
                }
                if (in.bad()) fail(L"Could not read " + part.wstring());
            }
            o.close();
            if (!o) fail(L"Could not write " + tmp.wstring() + L". Check free space.");
        });
        if (fs::file_size(tmp) != total) fail(L"The joined GT.VOL is incomplete. Run setup again.");
        fs::remove(out, ec);
        fs::rename(tmp, out);
    } catch (...) {
        std::error_code ignored; fs::remove(tmp, ignored);
        throw;
    }
    if (!WritePrivateProfileStringW(L"game", L"parts", signature.c_str(), ini.c_str()))
        fail(L"Could not save " + ini.wstring());
    fwprintf(stderr, L"[split-vol] joined %zu parts (%llu bytes) into %ls\n", parts.size(),
             static_cast<unsigned long long>(total), out.c_str());
}
// Checks the disc folder (disc_check.h). Every file is read once; later checks
// reuse the stored results. Setup refuses a copy with problems (the player may
// continue in the dialog); play warns with Play anyway / Quit. Returns the
// status line the engine and crash reports carry (GT5P_DISC_CHECK).
static std::wstring check_disc(const fs::path& game, DiscCheck mode) {
    join_split_volume(game);
    disc_check::volume_override() = volume_of(game) == game / L"USRDIR" / L"GT.VOL" ? fs::path{} : volume_of(game);
    if (!disc_check::enabled()) return L"not checked (PT5_DISC_CHECK=0)";
    if (disc0400::is(game)) {   // no reference list yet: disc_0400.h says what is checked
        if (mode != DiscCheck::play) disc0400::describe(game, volume_of(game), data/L"logs/disc-0400.txt");
        if (!disc0400::volume_header_ok(volume_of(game))) {
            if (mode == DiscCheck::play) return L"problems: USRDIR/GT.VOL is not a GT5 volume (disc 04.00)";
            wrong(L"USRDIR\\GT.VOL in your disc copy is damaged: it does not start like a Gran Turismo 5 volume. Files extracted from an encrypted "
                 L"PS3 disc image (ISO) look like this. Extract the files from a decrypted disc image, or dump the disc again, then select the new folder.");
        }
        if (mode == DiscCheck::verify) {
            disc0400::bundled(game);
            if (!silent_errors)
                message_box(L"The parts of your Gran Turismo 5 disc (04.00) that can be checked are fine: GT.VOL's start and the update package on the disc.\n\n"
                            L"There is no list of this disc's retail files yet, so the rest was not compared.", L"Project Tourline 5", MB_OK | MB_ICONINFORMATION);
        }
        return L"not checked (disc 04.00 has no reference list yet)";
    }
    const auto cache = data / L"disc-check.ini";
    const bool refresh = mode == DiscCheck::verify;
    CopyState state; state.total = 1000;
    disc_check::Result result;
    auto body = [&] {
        result = disc_check::full(game, cache, refresh, state.cancel, [&](const std::wstring& file, double f) {
            state.copied = static_cast<uint64_t>(1000 * f);
            {
                std::lock_guard<std::mutex> guard(state.mutex);
                state.current = L"Comparing your disc with the retail Gran Turismo 5 disc. Your files are only read; each is checked once.\n\n" + file;
            }
            const auto now = GetTickCount64();
            if (easy_setup && now - state.last_progress_ms >= 250) {
                state.last_progress_ms = now;
                setup_progress(0.02 + 0.008 * f, "Checking your disc copy");
            }
        });
    };
    // A fast pass first (sizes, stored results, a sample of each unread file):
    // a wrong copy is reported without reading 18 GiB. Then the full read.
    if (!refresh) result = disc_check::screen(game, cache);
    if (!result.problems.empty()) result.complete = true;   // the verdict needs no full read
    else if (!disc_check::pending(game, cache, refresh)) body();   // all stored: no window
    else with_progress(L"Checking your game disc", L"Comparing your disc with the retail Gran Turismo 5 disc.", state, body);
    const auto status = disc_check::status(result);
    if (result.read_bytes) fwprintf(stderr, L"[disc-check] read %.2f GiB: %ls\n", result.read_bytes / 1073741824.0, status.c_str());
    if (!result.complete && mode != DiscCheck::play) throw Cancelled{};
    if (result.problems.empty()) {
        if (result.complete) { std::error_code ec; fs::remove(data/L"logs/disc-check.txt", ec); }
        if (mode == DiscCheck::verify && !silent_errors)
            message_box(L"Your Gran Turismo 5 disc files match the retail disc.", L"Project Tourline 5", MB_OK | MB_ICONINFORMATION);
        return status;
    }
    const std::wstring choose = mode == DiscCheck::setup ? in_window(L"then choose the new folder under \"Your disc\".", L"then select the new folder with \"Change game files\".")
                                                         : in_window(L"then choose the new folder: System > Game files > Set up again.", L"then select the new folder with \"Change game files\".");
    const std::wstring text = L"Your copy of the Gran Turismo 5 disc does not match the retail disc (BCUS98114, disc version 02.00):\n\n" +
        disc_check::describe(result) +
        (disc_check::same_size_different_bytes(result)
            ? L"\nThe files have the right size but different contents. This is what files extracted from an encrypted "
              L"PS3 disc image (ISO) look like: the game cannot start from them, in this port or in RPCS3. Extract the "
              L"files from a decrypted disc image, or dump the disc again, "
            : L"\nA damaged or incomplete copy causes freezes, crashes and missing videos. Extract or dump the disc again, ") + choose +
        L" Your saves are not affected.";
    try {
        fs::create_directories(data/L"logs");
        const std::wstring all = text + L"\n\nFolder: " + game.wstring() + L"\n";
        const int n = WideCharToMultiByte(CP_UTF8, 0, all.c_str(), static_cast<int>(all.size()), nullptr, 0, nullptr, nullptr);
        std::string utf8(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, all.c_str(), static_cast<int>(all.size()), utf8.data(), n, nullptr, nullptr);
        std::ofstream(data/L"logs/disc-check.txt", std::ios::binary) << utf8;
    } catch (...) {}
    if (mode == DiscCheck::setup && silent_errors) fail(text + L"\n\nSetup was not changed.");
    if (silent_errors) { fwprintf(stderr, L"%ls\n", text.c_str()); if (mode == DiscCheck::verify) throw DiscRefused{}; return status; }
    TASKDIALOG_BUTTON buttons[] = {
        {100, mode == DiscCheck::setup ? L"Continue setup anyway\nThe game may freeze or crash." : L"Play anyway\nThe game may freeze or crash. Problem reports will say the copy differs."},
        {101, mode == DiscCheck::setup ? L"Cancel setup\nFix the disc copy first." : L"Quit\nFix the disc copy first."}};
    TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
    td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
    td.pszWindowTitle = L"Project Tourline 5 - game copy check";
    td.pszMainIcon = TD_WARNING_ICON;
    td.pszMainInstruction = L"Your game disc copy has problems";
    td.pszContent = text.c_str();
    td.pButtons = mode == DiscCheck::verify ? buttons + 1 : buttons; td.cButtons = mode == DiscCheck::verify ? 0 : 2;
    td.dwCommonButtons = mode == DiscCheck::verify ? TDCBF_OK_BUTTON : 0;
    int choice = 101;
    if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) choice = 101;
    if (mode == DiscCheck::verify) throw DiscRefused{};
    if (choice == 100) return status;
    if (mode == DiscCheck::setup) throw Cancelled{};
    throw DiscRefused{};
}
// from_disc: the launcher's window already asked how (hub.h): everything from the disc and package_folder.
static void configure(fs::path disc, fs::path installed, fs::path executable, bool from_disc = false) {
    setup_progress(0.02, "Checking GT5 disc and update folders");
    if (disc.empty()) disc = pick(true, L"Select your Gran Turismo 5 disc: the extracted folder, or the folder with your decrypted .iso");
    if (disc.empty()) throw Cancelled{};
    disc = game_folder(disc);
    const bool disc04 = disc0400::is(disc);
    if (disc04 && target != &targets[1]) {   // it carries no 01.04
        target = &targets[1];
        fwprintf(stderr, L"[disc-0400] this disc is set up as GT5 2.11\n");
    }
    // The disc's own update is small, and without it nothing works: before the 18 GB are read.
    if ((from_disc || silent_errors) && !disc04 && installed.empty() &&
        (package_folder.empty() ? target == &targets[0] : env(L"PT5_UPDATES_INSTALLED") == L"0" || installation_in(package_folder).empty()) &&
        (executable.empty() || !fs::exists(executable.parent_path()/L"dev_hdd0/game/BCUS98114"))) disc_package(disc);
    check_disc(disc, DiscCheck::setup);
    bool managed = false;
    // A 04.00 disc without another choice from the player: its own package plus theirs
    // (install_updates names the ones to provide when none were given).
    const bool own_chain = disc04 && package_folder.empty() && installed.empty() && (easy_setup || silent_errors || from_disc || !executable.empty());
    if (!package_folder.empty() || own_chain) {
        if (!installed.empty()) fail(L"Choose update packages or an existing installation, not both.");
        // An installed or unpacked 2.11 game folder (RPCS3's dev_hdd0\game\BCUS98114,
        // a console backup, an RPCS3 folder) in the packages input is imported as an
        // installation. PT5_UPDATES_INSTALLED=0: packages only.
        if (!own_chain && env(L"PT5_UPDATES_INSTALLED") != L"0" && !installation_in(package_folder).empty()) {
            installed = package_folder;
            fwprintf(stderr, L"[updates] %ls holds an installed GT5 2.11; importing it\n", package_folder.c_str());
            setup_progress(0.05, "Importing your installed GT5 2.11");
        } else { installed = install_updates(disc, executable); managed = true; }
    }
    if (target == &targets[1] && installed.empty() && !easy_setup && executable.empty() && !silent_errors && !from_disc) {
        const disc0400::Bundled own = disc04 ? disc0400::bundled(disc, false) : disc0400::Bundled{};
        const size_t first = disc04 ? disc0400::covered(own) : 0;
        const bool complete = first == std::size(update_packages);   // the disc's own update is 2.11
        const std::wstring span = complete ? std::wstring{} : std::wstring(update_packages[first].version) + L"-2.11";
        const std::wstring install_label = complete ? std::wstring(L"Install 2.11 from my disc") : L"Install my " + span + L" update packages";
        TASKDIALOG_BUTTON buttons[] = {{100,install_label.c_str()}, {101,L"Import my existing 2.11 installation"}};
        TASKDIALOGCONFIG td{}; td.cbSize=sizeof td;
        td.dwFlags=static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS|TDF_ALLOW_DIALOG_CANCELLATION);
        td.pszWindowTitle=L"Project Tourline 5 - GT5 2.11 setup";
        td.pszMainInstruction=L"Set up GT5 2.11";
        const std::wstring content04 = L"Your disc is GT5 04.00 (XL Edition). It carries update " + std::wstring(own.app_ver.begin(), own.app_ver.end()) + L" and is set up as GT5 2.11." +
            (complete ? std::wstring{} : L" Provide these official BCUS98114 update packages in one folder:\n\n" + disc0400::wanted(first) + L"\n\nNo game files are downloaded.");
        td.pszContent=disc04 ? content04.c_str() : L"2.11 keeps separate game data, saves and shaders. Your 01.04 progression is retained. Supply the full official update chain; no game files are downloaded.";
        td.pButtons=buttons;td.cButtons=2;td.dwCommonButtons=TDCBF_CANCEL_BUTTON;brand(td);
        int choice=IDCANCEL; if(FAILED(task_dialog(&td,&choice,nullptr,nullptr))) fail(L"Could not open 2.11 setup.");
        if(choice==IDCANCEL) throw Cancelled{};
        if(choice==100) {
            if(!complete) {
                const std::wstring title=L"Select the folder with your "+std::to_wstring(std::size(update_packages)-first)+L" GT5 BCUS98114 update packages ("+update_packages[first].version+L" through 02.11; any file names)";
                package_folder=pick(true,title.c_str());
                if(package_folder.empty()) throw Cancelled{};
            }
            installed=install_updates(disc,executable);managed=true;
        } else {
            installed=pick(true,L"Select installed GT5 2.11 data or its RPCS3 folder");
            if(installed.empty()) throw Cancelled{};
        }
    }
    if (target == &targets[0] && installed.empty() && !easy_setup && executable.empty() && !silent_errors && !from_disc) {
        const bool automatic = managed_rpcs3_enabled();
        TASKDIALOG_BUTTON buttons[] = {
            {100, L"Prepare from my disc (recommended)\nNothing else to select. Setup downloads the official RPCS3 build (37 MB) only to unpack the update already on your disc, then removes it."},
            {102, L"Prepare from my disc with my installed RPCS3\nSelect rpcs3.exe. Setup presses its Install button and closes it for you."},
            {101, L"Import an existing 01.04 installation\nSelect installed GT5 data or an RPCS3 folder."}};
        TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
        td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
        td.pszWindowTitle = L"Project Tourline 5 - game setup";
        td.pszMainInstruction = L"Prepare Gran Turismo 5";
        td.cButtons = automatic ? 3 : 2; td.pButtons = automatic ? buttons : buttons + 1;
        td.dwCommonButtons = TDCBF_CANCEL_BUTTON; brand(td);
        int choice = IDCANCEL;
        if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) fail(L"Could not open game setup.");
        if (choice == IDCANCEL) throw Cancelled{};
        if (choice == 100) managed = true;
        else if (choice == 102) executable = pick(false, L"Select your installed RPCS3", L"RPCS3 executable", L"rpcs3.exe");
        else installed = pick(true, L"Select your GT5 1.04 installed data or RPCS3 folder");
        if (installed.empty() && executable.empty() && !managed) throw Cancelled{};
    }
    if (installed.empty()) {
        if (target == &targets[1]) fail(L"2.11 requires the full update-packages folder or an existing 2.11 installation.");
        if (executable.empty()) {
            if (!managed_rpcs3_enabled())
                fail(L"Select rpcs3.exe in the RPCS3 / Executable input to prepare from your disc, or supply an existing 01.04 installation in Installed data. You do not need to find an update download.");
            managed = true;
            executable = managed_rpcs3();
        } else if (_wcsicmp(executable.filename().c_str(), L"rpcs3.exe"))
            wrong(in_window(L"Choose the rpcs3.exe of your own RPCS3, or let setup use its own.",
                L"Select rpcs3.exe in the RPCS3 / Executable input to prepare from your disc, leave it empty to let setup fetch RPCS3, or supply an existing 01.04 installation in Installed data. You do not need to find an update download."));
        if (managed && !working.empty()) {   // in the launcher's window: without RPCS3's own window
            CopyState state; steps.begin(Stage::install);
            with_progress(L"Installing the update from your disc", L"This takes a few minutes. RPCS3 does not open a window.", state, [&] {
                struct Scope { explicit Scope(CopyState& p) { package_progress = &p; } ~Scope() { package_progress = nullptr; } } scope(state);
                installed = disc_update(disc, executable, true);
            });
        } else installed = disc_update(disc, executable, managed);
    }
    validate_engine();
    const auto selected_update = installed;
    installed = installed_folder(installed);
    Import staging;
    if (easy_setup || (!executable.empty() && _wcsicmp(executable.extension().c_str(), L".exe") == 0)) {
        setup_progress(0.10, "Checking the update executable");
        if (executable.empty()) executable = installed_executable(installed);
        if (executable.empty()) {
            // Only search the folder the player supplied and its standard RPCS3 layout.
            std::vector<fs::path> roots{selected_update};
            if (installed.parent_path().filename() == L"game" && installed.parent_path().parent_path().filename() == L"dev_hdd0")
                roots.push_back(installed.parent_path().parent_path().parent_path());
            for (const auto& folder : roots) {
                const auto candidate = folder/L"rpcs3.exe";
                if (fs::is_regular_file(candidate)) { executable = candidate; break; }
            }
        }
        // An imported installation with no decrypted executable and no RPCS3 beside it:
        // setup's own RPCS3 decrypts a temporary copy (PT5_IMPORT_MANAGED_DECRYPT=0 off).
        if (executable.empty() && managed_rpcs3_enabled() && env(L"PT5_IMPORT_MANAGED_DECRYPT") != L"0") {
            managed = true; executable = managed_rpcs3();
        }
        if (executable.empty())
            fail(L"No matching decrypted update executable was found. " + in_window(L"Put your update " + std::wstring(target->version) + L" EBOOT.elf into the USRDIR folder of the installation, then try again.",
                L"Add your update " + std::wstring(target->version) + L" EBOOT.elf or installed rpcs3.exe to the optional Executable / RPCS3 input in Easy Setup, then retry."));
        if (_wcsicmp(executable.extension().c_str(), L".exe") == 0) {
            if (_wcsicmp(executable.filename().c_str(), L"rpcs3.exe") != 0 || !fs::is_regular_file(executable))
                fail(L"Select your installed rpcs3.exe or the decrypted matching GT5 EBOOT.elf.");
            steps.begin(Stage::copy);
            setup_progress(0.12, managed ? "Decrypting a temporary copy with RPCS3" : "Decrypting a temporary copy with your RPCS3");
            executable = decrypt_executable(installed, staging.path, executable, managed);
        }
    } else if (executable.empty()) executable = executable_for(installed, staging.path, &managed);
    if (executable.empty()) throw Cancelled{};
    if (!fs::is_regular_file(executable) || fs::file_size(executable) != target->bytes || hash(executable) != target->sha256)
        wrong(L"That executable does not match GT5 BCUS98114 update " + std::wstring(target->version) + L". The original disc executable and other updates are different builds. Select the decrypted EBOOT.elf of update " + target->version + L".");
    const fs::path game = target_data() / L"gamedata/dev_hdd0/game/BCUS98114";
    if (within(staging.path, installed) || within(installed, staging.path) || (within(data, installed) && !(managed && within(tools_root(), installed))))
        wrong(L"Choose the source installation outside the launcher's import/storage root.");
    const bool reuse = fs::exists(game) && fs::equivalent(game, installed);
    steps.begin(Stage::copy);
    setup_progress(0.20, "Copying and verifying installed update data");
    if (!reuse) copy_verified(installed, staging.path / L"game", L"Importing GT5 installed data", false,
                              volume_of(disc));
    setup_progress(0.90, "Verifying imported executable");
    fs::copy_file(executable, staging.path / L"EMAIN.ELF");
    if (hash(staging.path / L"EMAIN.ELF") != target->sha256) fail(L"The executable changed during import. Previous setup is unchanged.");
    fs::create_directories(game.parent_path()); fs::create_directories(target_data() / L"input");
    const auto backup = data / L"backups" / unique_name(); const auto elf = target_data() / L"input/EMAIN.ELF";
    bool old_game = false, old_elf = false, new_game = false, new_elf = false;
    setup_progress(0.95, "Activating verified GT5 setup");
    try {
        if (!reuse && fs::exists(game)) { fs::create_directories(backup); fs::rename(game, backup/L"game"); old_game = true; }
        if (!reuse) { fs::rename(staging.path/L"game", game); new_game = true; }
        if (fs::exists(elf)) { fs::create_directories(backup); fs::rename(elf, backup/L"EMAIN.ELF"); old_elf = true; }
        fs::rename(staging.path/L"EMAIN.ELF", elf); new_elf = true;
        atomic_ini(target_data()/L"setup.ini", {{L"directory", disc_iso::stored(disc)}, {L"target", target->id}});
    } catch (...) {
        if (new_elf) fs::rename(elf, staging.path/L"EMAIN.ELF");
        if (old_elf) fs::rename(backup/L"EMAIN.ELF", elf);
        if (new_game) fs::rename(game, staging.path/L"game");
        if (old_game) fs::rename(backup/L"game", game);
        throw;
    }
    // Setup's RPCS3 and its install have served their purpose; a failed setup keeps them for the retry.
    if (!disc_iso::image_of(disc).empty()) { std::error_code ec; fs::remove(disc.parent_path()/L"DATA000.PKG", ec); }   // its copy of the update
    if (managed && env(L"PT5_KEEP_RPCS3") != L"1") {
        setup_progress(0.97, "Removing setup's temporary RPCS3");
        try { remove_tools(); } catch (...) {} // Leftovers are harmless and reused next time.
    }
}
static fs::path storage_picker() {
    TASKDIALOG_BUTTON buttons[] = {{100,L"Keep the current storage folder"}, {101,L"Choose a folder (including an external SSD)"}};
    TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
    td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
    td.pszWindowTitle = L"Project Tourline 5 - storage location";
    td.pszMainInstruction = L"Where should Project Tourline 5 store its files?";
    const auto content = L"Saves, settings, shaders and an imported copy of the installed game data will be stored here:\n\n" + data.wstring() +
        L"\n\nYour disc dump stays where it is. The launcher stays where you extracted it. Changing storage copies existing data and keeps the original as a backup.";
    td.pszContent = content.c_str(); td.cButtons = 2; td.pButtons = buttons; td.dwCommonButtons = TDCBF_CANCEL_BUTTON; brand(td);
    int choice = IDCANCEL;
    if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) fail(L"Could not open storage selection.");
    if (choice == IDCANCEL) throw Cancelled{};
    return choice == 100 ? data : pick(true, L"Choose a folder for Project Tourline 5 storage");
}
static void validate_setup() {
    if (profile(target_data()/L"setup.ini", L"game", L"target") != target->id) wrong(in_window(L"This version is not set up yet.", L"Setup is missing. Run tourline5.exe --setup."));
    const auto disc = game_folder(profile(target_data()/L"setup.ini", L"game", L"directory"));
    if (target == &targets[0] && disc0400::is(disc)) wrong(L"Your disc is GT5 04.00 (XL Edition), which is set up as GT5 2.11 only." + in_window(L"", L" Run tourline5.exe --setup."));
    installed_folder(target_data()/L"gamedata/dev_hdd0/game/BCUS98114");
    const auto elf = target_data()/L"input/EMAIN.ELF";
    if (!fs::is_regular_file(elf) || fs::file_size(elf) != target->bytes || hash(elf) != target->sha256)
        wrong(L"The imported executable is missing or changed." + in_window(L" Set this version up again; your saves are kept.", L" Run tourline5.exe --setup."));
}
// Virtual install after the game's own first-boot install (or any other new
// copies): records replace verified copies of GT.VOL ranges (volmap.h). Runs
// only when the installed files changed since the last pass; a cancelled pass
// is not offered again until they change. PT5_VOLMAP=0 off.
static void link_installed_data(const fs::path& disc) {
    const auto pdipfs = target_data()/L"gamedata/dev_hdd0/game/BCUS98114/USRDIR/PDIPFS";
    const auto volume = volume_of(disc);
    if (!volmap::enabled() || !fs::is_directory(pdipfs) || !fs::is_regular_file(volume)) return;
    const auto ini = target_data()/L"volmap.ini";
    const auto stored = profile(ini, L"game", L"signature"), now = volmap::signature(pdipfs);
    // pass: when the last completed pass started (file-time ticks). Only files
    // written later are candidates next time. PT5_VOLMAP_ALL=1: every file.
    const auto pass_now = std::to_wstring(fs::file_time_type::clock::now().time_since_epoch().count());
    const auto stored_pass = profile(ini, L"game", L"pass");
    if (stored == now) {
        // Unchanged since a pass by a launcher that kept no pass time: every
        // file present was considered then.
        if (stored_pass.empty() && !stored.empty()) setting(ini, L"pass", pass_now);
        return;
    }
    const long long since = env(L"PT5_VOLMAP_ALL") == L"1" || stored_pass.empty() ? 0 : _wtoi64(stored_pass.c_str());
    // Stored by an older launcher (every file opened): compare that way once,
    // then keep the listing-only signature.
    if (!stored.empty() && stored.rfind(L"v2:", 0) != 0 && now.rfind(L"v2:", 0) == 0 &&
        stored == volmap::signature_v1(pdipfs)) { setting(ini, L"signature", now); setting(ini, L"pass", pass_now); return; }
    CopyState state; state.total = 1000;
    volmap::Result result;
    with_progress(L"Freeing disk space", L"Game data that is already on your disc is replaced by links to the disc. This runs once after the game installs its data.", state, [&] {
        {
            std::lock_guard<std::mutex> guard(state.mutex);
            state.current = L"Matching installed game data with your disc. Your disc files are only read.";
        }
        result = volmap::convert(pdipfs, volume, state.cancel,
                                 [&](double f) { state.copied = static_cast<uint64_t>(1000 * f); }, since);
    });
    setting(ini, L"signature", volmap::signature(pdipfs));
    if (!result.cancelled) setting(ini, L"pass", pass_now);
    fwprintf(stderr, L"[volmap] %llu candidate files, %llu installed files (%.2f GiB) now read from the disc%ls\n",
             static_cast<unsigned long long>(result.candidates),
             static_cast<unsigned long long>(result.files), result.bytes / 1073741824.0,
             result.cancelled ? L"; cancelled" : L"");
}
static fs::path validate_engine() {
    const auto release = install/L"pt5-release.ini";
    const auto engine = fs::is_regular_file(install/target->engine) ? install/target->engine : install/L"runtime"/target->engine;
    auto expected = profile(release, target->id, L"engine_sha256");
    if (expected.empty() && profile(release, L"game", L"target") == target->id)
        expected = profile(release, L"game", L"engine_sha256");
    if (expected.empty() || !fs::is_regular_file(engine) || hash(engine) != expected)
        wrong(in_window(std::wstring(target->engine) + L", the program that runs GT5 " + target->version + L", is missing or damaged in\n\n" + install.wstring() +
                  L"\n\nExtract the whole ZIP again into a new folder and start tourline5.exe there. If your antivirus took the file away, restore it there first. Your saves and settings are kept.",
              L"The engine for GT5 " + std::wstring(target->version) + L" is missing or mismatched. Re-extract the complete player package containing that version."), fs::exists(engine) ? L"Damaged" : L"Missing");
    return engine;
}
static bool target_ready(const Target& candidate, bool setup = true) {
    const Target* previous = target; target = &candidate;
    try { validate_engine(); if (setup) validate_setup(); target = previous; return true; }
    catch (...) { target = previous; return false; }
}
static void report(std::wstring message, bool mine = false) {
    fwprintf(stderr, L"%ls\n", message.c_str());
    std::string utf8;
    try {
        const int n = WideCharToMultiByte(CP_UTF8, 0, message.c_str(), static_cast<int>(message.size()), nullptr, 0, nullptr, nullptr);
        if (n > 0) {
            utf8.assign(static_cast<size_t>(n), '\0');
            WideCharToMultiByte(CP_UTF8, 0, message.c_str(), static_cast<int>(message.size()), utf8.data(), n, nullptr, nullptr);
        }
        if (!data.empty() && fs::is_directory(data)) {
            fs::create_directories(data/L"logs");
            std::ofstream(data/L"logs/setup.err") << utf8 << '\n';
        }
    } catch (...) {}
    if (quiet) return;
    // A problem report for setup and launcher errors too (crash_report.h,
    // PT5_SETUP_REPORT=0 off): the message plus the launcher's setup, install
    // and RPCS3 logs. Silent setups (RecompLauncher) save it without asking.
    const bool can_report = crash_report::enabled() && crash_report::setup_reports_enabled() &&
                            !data.empty() && fs::is_directory(data);
    const auto save = [&]() -> crash_report::Report* {
        static crash_report::Report r;
        try {
            auto a = crash_report::setup_failure(!utf8.empty() ? utf8 : crash_report::narrow(message, CP_UTF8));
            crash_report::attach_windows_events(a, 30 * 60000ull, 0, data);
            r = crash_report::write(data, a, target ? target_data() : fs::path{}); return &r;
        }
        catch (...) { return nullptr; }
    };
    if (silent_errors) {
        if (can_report) if (const auto* r = save()) fwprintf(stderr, L"Problem report saved: %ls\n", r->zip.c_str());
        return;
    }
    if (!can_report || (mine && ui::is_open())) { message_box(message.c_str(), L"Project Tourline 5", MB_OK|MB_ICONERROR); return; }
    TASKDIALOG_BUTTON buttons[] = {
        {100, L"Report this on GitHub\nSaves a problem report, shows it in Explorer and opens a new GitHub issue (needs a GitHub account)."},
        {101, L"Save a problem report\nSaves it and shows it in Explorer, to share another way."}};
    const std::wstring footer = L"A report holds the launcher's setup logs, your settings and basic PC details. "
        L"Your Windows user name, profile folder and PC name are removed; no game files or saves are included.";
    TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
    td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
    td.pszWindowTitle = L"Project Tourline 5"; td.pszMainIcon = TD_ERROR_ICON;
    td.pszMainInstruction = L"Setup could not continue"; td.pszContent = message.c_str();
    td.pszFooter = footer.c_str();
    td.cButtons = 2; td.pButtons = buttons; td.dwCommonButtons = TDCBF_CLOSE_BUTTON; brand(td);
    int choice = IDCLOSE;
    if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) {
        message_box(message.c_str(), L"Project Tourline 5", MB_OK|MB_ICONERROR); return;
    }
    if (choice != 100 && choice != 101) return;
    const auto* r = save();
    if (!r) { message_box((L"The report could not be saved. The logs are in:\n\n" + (data/L"logs").wstring()).c_str(),
                          L"Project Tourline 5", MB_OK|MB_ICONERROR); return; }
    show_report(*r, choice == 100);
}
/* Copy 01.04's GT5 save into 2.11's own storage, so a player starting 2.11 can
 * carry their progress over. Each version keeps its own saves; 2.11 reads an
 * 01.04 save as the console's update does (checked: it loads it, writes its
 * backup save, menus and Arcade work). The 01.04 save is only read. Whatever
 * 2.11 already has in those folders moves to backups/ first.
 * PT5_SAVE_COPY=0: never offer; =1: copy without asking (tests, silent runs). */
static const wchar_t* const save_dirs[] = {L"BCUS98114-GAME", L"BCUS98114-BKUP"};
static fs::path save_home(const Target& t) {
    return target_data(t) / L"gamedata/dev_hdd0/home";
}
/* User folders (normally 00000001) holding a 01.04 GT5 save. */
static std::vector<fs::path> users_with_104_save() {
    std::vector<fs::path> users;
    std::error_code ec;
    if (!fs::is_directory(save_home(targets[0]), ec)) return users;
    for (const auto& user : fs::directory_iterator(save_home(targets[0]), ec))
        if (user.is_directory() && fs::is_regular_file(user.path()/L"savedata"/save_dirs[0]/L"PARAM.SFO"))
            users.push_back(user.path().filename());
    return users;
}
static bool has_211_save() {
    std::error_code ec;
    if (!fs::is_directory(save_home(targets[1]), ec)) return false;
    for (const auto& user : fs::directory_iterator(save_home(targets[1]), ec))
        if (fs::exists(user.path()/L"savedata"/save_dirs[0])) return true;
    return false;
}
static void copy_104_save() {
    const auto users = users_with_104_save();
    if (users.empty()) fail(L"No GT5 01.04 save was found to copy.");
    const auto backup = data / L"backups" / (L"save-211-" + unique_name());
    for (const auto& user : users) {
        const auto from = save_home(targets[0]) / user / L"savedata";
        const auto to = save_home(targets[1]) / user / L"savedata";
        fs::create_directories(to);
        for (const auto* dir : save_dirs) {
            if (!fs::is_directory(from/dir)) continue;
            const auto staged = to / (std::wstring(dir) + L".copy-" + unique_name());
            try { copy_verified(from/dir, staged, L"Copying your GT5 01.04 save"); }
            catch (...) { std::error_code ec; fs::remove_all(staged, ec); throw; }   // launcher-owned staging only
            if (fs::exists(to/dir)) { fs::create_directories(backup/user); fs::rename(to/dir, backup/user/dir); }
            fs::rename(staged, to/dir);
        }
    }
}
/* Before 2.11 starts: once, if 2.11 has no save of its own and 01.04 has one. */
static void offer_104_save() {
    if (target != &targets[1]) return;
    const auto mode = env(L"PT5_SAVE_COPY");
    const auto answered = data/L"targets"/targets[1].id/L"save-copy.ini";
    if (mode == L"0" || fs::exists(answered) || has_211_save() || users_with_104_save().empty()) return;
    bool copy = mode == L"1";
    if (!copy) {
        if (silent_errors || quiet) return;   // ask on the next interactive launch
        TASKDIALOG_BUTTON buttons[] = {
            {100, L"Copy my 01.04 progress\nYour garage, credits and progress continue in 2.11. Your 01.04 save is not changed; from then on the two versions progress separately."},
            {101, L"Start 2.11 with a new save\nYou can copy it later with tourline5.exe --copy-104-save."}};
        TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
        td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
        td.pszWindowTitle = L"Project Tourline 5 - GT5 2.11";
        td.pszMainInstruction = L"Continue your 01.04 progress in 2.11?";
        td.pszContent = L"GT5 2.11 has no save yet. It can start from a copy of your 01.04 save, as the console's update would. "
                        L"Once 2.11 saves, do not copy that save back to 01.04.";
        td.pButtons = buttons; td.cButtons = 2; td.dwCommonButtons = TDCBF_CANCEL_BUTTON; brand(td);
        int choice = IDCANCEL;
        if (FAILED(task_dialog(&td, &choice, nullptr, nullptr)) || choice == IDCANCEL) return;   // ask again next time
        copy = choice == 100;
    }
    if (copy) copy_104_save();
    fs::create_directories(answered.parent_path());
    atomic_ini(answered, {{L"save_copy", copy ? L"copied" : L"declined"}});
}
/* --copy-104-save: copy later, replacing 2.11's save (moved to backups/ first). */
static void copy_104_save_command() {
    if (users_with_104_save().empty()) fail(L"No GT5 01.04 save was found to copy.");
    if (!fs::is_directory(data/L"targets"/targets[1].id/L"gamedata"))
        wrong(L"GT5 2.11 is not set up in this storage. Set it up first" + in_window(L".", L": F1 > Game > Set up 2.11, or tourline5.exe --setup."));
    if (!silent_errors && has_211_save() &&
        message_box(L"Replace your GT5 2.11 save with a copy of your 01.04 save?\n\n"
                             L"Your current 2.11 save is moved to the backups folder in your storage, and your 01.04 save is not changed.",
                    L"Project Tourline 5 - copy 01.04 save", MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
        throw Cancelled{};
    copy_104_save();
    atomic_ini(data/L"targets"/targets[1].id/L"save-copy.ini", {{L"save_copy", L"copied"}});
    if (!silent_errors) message_box(L"Your 01.04 save was copied to GT5 2.11.", L"Project Tourline 5", MB_OK | MB_ICONINFORMATION);
}
#include "unzip.h"
#include "mods.h"
#include "save_backups.h"
#include "update_check.h"
// Safe mode, for one start: no mods and none of the extras that ask most of a graphics driver.
struct SafeMode {
    std::vector<std::pair<const wchar_t*, std::wstring>> before;
    explicit SafeMode(bool on) {
        if (!on) return;
        fwprintf(stderr, L"[launcher] safe mode: no mods, ray tracing, upscaling or Frame Generation\n");
        for (const auto& [key, value] : {std::pair{L"PS3_FS_OVERLAY", L""}, {L"GT5P_MOD_ACTIVE", L"0"}, {L"RSX_RT", L"0"}, {L"RSX_FG", L"0"}, {L"RSX_AA", L"off"}, {L"GT5P_VR", L"0"}}) {
            before.push_back({key, env(key)}); SetEnvironmentVariableW(key, *value ? value : nullptr);
        }
    }
    ~SafeMode() { for (const auto& [key, value] : before) SetEnvironmentVariableW(key, value.empty() ? nullptr : value.c_str()); }
};
// After a graphics error the next start writes down what the graphics card is doing (RSX_DRED=1, a little slower), so a second
// error names the thing it was drawing. Kept in a file: the next start can be another launcher. PT5_LAUNCHER_DRED=0: never.
struct GraphicsNotes {
    bool on = false;
    static fs::path mark() { return target_data()/L"graphics-error.ini"; }
    GraphicsNotes() {
        std::error_code e;
        on = fs::exists(mark(), e) && env(L"RSX_DRED").empty() && env(L"PT5_LAUNCHER_DRED") != L"0";
        if (!on) return;
        fwprintf(stderr, L"[launcher] the last start ended with a graphics error: this one keeps notes for a report (RSX_DRED=1)\n");
        SetEnvironmentVariableW(L"RSX_DRED", L"1");
    }
    void ended(DWORD code) {
        std::error_code e;
        if (code != pt5_restart::renderer_error) fs::remove(mark(), e);
        else try { atomic_ini(mark(), {{L"graphics_error", L"1"}}); } catch (...) {}
    }
    ~GraphicsNotes() { if (on) SetEnvironmentVariableW(L"RSX_DRED", nullptr); }
};
// Starts the game, and again after each restart it asks for (F1). With stopped (the launcher's window),
// a game that crashed, froze or failed is not asked about here: -1, its exit code and last_stop.
// safe: safe mode for the first start.
static Stop last_stop; static bool last_stop_known = false;
constexpr int ask_in_window = -1;
static int play(const fs::path& home, bool offer_update, const std::wstring& cache_override, const std::wstring& overlay_override,
                bool safe = false, DWORD* stopped = nullptr) {
    for (;;) { // A version change starts a fresh engine under the same storage lease.
    start_status::step(L"Checking the game engine and your setup");
    validate_setup(); const auto engine = validate_engine();
    atomic_ini(data/L"selection.ini", {{L"target", target->id}});
    if (!fs::is_directory(install/L"assets/glyphs")) fail(L"The player assets folder is missing. Rebuild or re-extract the complete player folder.");
    start_status::step(L"Copying button art");
    fs::create_directories(target_data()/L"assets");
    fs::copy(install/L"assets/glyphs", target_data()/L"assets/glyphs", fs::copy_options::recursive|fs::copy_options::overwrite_existing);
    const auto settings = data/L"gt5p_settings.toml";
    if (!fs::exists(settings)) {
        std::ofstream f(settings);
        // Keep in step with config.new in launcher/recomplauncher.json.
        f << "# Project Tourline 5 first-run preset. F1 opens settings.\n[video]\nresolution = \"720p\"\nmsaa = 2\nshader_compiler = \"dxc\"\nshader_warmup = true\n";
        if (!f) fail(L"Could not write initial settings.");
    }
    setenv(L"GT5P_ROOT", target_data().wstring()); setenv(L"PS3_VFS_ROOT", target_data().wstring());
    setenv(L"GT5P_SETTINGS", settings.wstring());
    start_status::step(L"Checking your game folder");
    const auto selected_game = game_folder(profile(target_data()/L"setup.ini", L"game", L"directory"));
    setenv(L"GT5P_GAME_DIR", selected_game.wstring()+L"/");
    setenv(L"GT5P_DISC_IMAGE", disc_iso::image_of(selected_game).wstring());   // empty: an ordinary disc folder
    // Once per launcher run and disc folder; a version change keeps the result.
    static fs::path disc_checked;
    if (disc_checked != selected_game) {
        start_status::step(L"Checking your game disc");
        setenv(L"GT5P_DISC_CHECK", check_disc(selected_game, DiscCheck::play));
        disc_checked = selected_game;
    }
    // A split dump's joined GT.VOL (join_split_volume); empty: the disc folder's own.
    {
        const auto volume = volume_of(selected_game);
        setenv(L"GT5P_GT_VOL", volume == selected_game / L"USRDIR" / L"GT.VOL" ? std::wstring{} : volume.wstring());
    }
    start_status::step(L"Checking installed game data");
    link_installed_data(selected_game);
    start_status::step(L"Checking saves");
    try { offer_104_save(); }
    catch (const Cancelled&) {}   // copy cancelled: nothing recorded, offered again next launch
    catch (const Failure& f) { report(L"Your 01.04 save was not copied; 2.11 starts with its own save.\n\n" + f.message); }
    catch (const fs::filesystem_error&) { report(L"Your 01.04 save could not be copied (check free space and folder access); 2.11 starts with its own save."); }
    setenv(L"RSX_SHADER_CACHE", cache_override.empty() ? (target_data()/L"shadercache").wstring() : cache_override);
    setenv(L"GT5P_GAME_VERSION", target->version);
    start_status::step(L"Checking both game versions");
    setenv(L"GT5P_VERSION_211_SUPPORTED", target_ready(targets[1], false) ? L"1" : L"0");
    setenv(L"GT5P_VERSION_104_SUPPORTED", disc0400::is(selected_game) && !target_ready(targets[0]) ? L"0" : L"1");
    setenv(L"GT5P_VERSION_104_READY", target_ready(targets[0]) ? L"1" : L"0");
    setenv(L"GT5P_VERSION_211_READY", target_ready(targets[1]) ? L"1" : L"0");
    setenv(L"GT5P_LAUNCHER_RESTART", L"1");
    if (env(L"PS3_VERBOSE").empty()) setenv(L"PS3_VERBOSE", L"0");
    static bool update_offered = false;   // once per launcher run, not after F1 restarts
    if (offer_update && !std::exchange(update_offered, true) && update_check::offer(home)) return 0;
    bool version_change = false;
    for (;;) {
        if (start_status::active()) start_status::step(L"Backing up your save");
        save_backups::before_play();
        mods::apply_environment(overlay_override);
        const SafeMode safe_mode(std::exchange(safe, false));
        GraphicsNotes graphics_notes;
        if (start_status::active()) start_status::step(L"Starting the game");
        else start_status::begin(L"Starting the game");   // F1 restarts and mod changes
        const auto code = run(engine, quote(target_data()/L"input/EMAIN.ELF"), target_data(), L"play");
        graphics_notes.ended(code);
        update_check::collect(home);
        if (code == pt5_restart::exit_code) continue;
        if (code == pt5_restart::mods_manage || (code & pt5_restart::mod_select_mask) == pt5_restart::mod_select) {
            try {
                if (code == pt5_restart::mods_manage) mods::manage();
                else mods::select(code & ~pt5_restart::mod_select_mask);
            } catch (const Cancelled&) {}
              catch (const Failure& f) { report(f.message); }
              catch (const fs::filesystem_error&) { report(L"A mod file operation failed. Check free space and folder access. Your installed game data is unchanged."); }
            continue;
        }
        if (code == pt5_restart::version_104 || code == pt5_restart::version_211 || code == pt5_restart::setup_211) {
            const Target* previous=target;
            target = code == pt5_restart::version_104 ? &targets[0] : &targets[1];
            try {
                validate_engine();
                if (code == pt5_restart::setup_211) configure(selected_game, {}, {});
                validate_setup();
                atomic_ini(data/L"selection.ini", {{L"target",target->id}});
            } catch (const Cancelled&) { target=previous; }
              catch (const Failure& f) { report(f.message); target=previous; }
              catch (const fs::filesystem_error&) { report(L"A setup file operation failed. Your previous game version remains selected. Check free space and folder access, then retry setup."); target=previous; }
            version_change = true; break;
        }
        if (stopped) {
            last_stop = {}; last_stop_known = read_stop(code, last_stop);
            if (code || last_stop_known) { *stopped = code; return ask_in_window; }
            return 0;
        }
        bool restart = false;
        if (offer_report(code, &restart)) { if (restart) continue; if (code) return 1; break; }
        if (code) fail(L"The game exited with code " + std::to_wstring(code) + L". Logs are in:\n\n" + (data/L"logs").wstring());
        break;
    }
    if (version_change) continue;
    return 0;
    }
}
static void reopen_data_lock(Handle& lock) {
    CloseHandle(lock.h);
    lock.h = CreateFileW((data/L"launcher.lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (lock.h == INVALID_HANDLE_VALUE) fail(L"The selected storage is in use or not writable.");
}
#include "hub.h"
// The launcher with its window (docs/plan-launcher-ui.md): it closes when the game's own window is there
// and comes back only when the game did not end by itself. straight: --play, RecompLauncher or "Skip this
// window": the window opens only for a step of the setup that is missing. False: no window could be made.
static bool with_window(const fs::path& home, bool straight, int& result) {
    const auto cache_override = env(L"RSX_SHADER_CACHE"), overlay_override = env(L"PS3_FS_OVERLAY");
    struct Closed { ~Closed() { ui::close(); } } closed;
    auto page = ui::Page::play; DWORD code = 0;
    result = 0;
    for (;; straight = false) {
        bool safe = false;
        if (!straight || !hub::ready(*target)) {
            const auto end = hub::run(page, code, straight, &safe);
            if (end == hub::End::no_window) return false;
            if (end == hub::End::quit) { result = code ? 1 : 0; return true; }
        }
        code = 0; page = ui::Page::play;
        try {
            start_status::begin(L"Checking your setup");
            try { validate_setup(); }
            catch (const Failure& f) {
                if (!ui::is_open()) throw;
                start_status::end(L"setup is not valid"); report(f.message, f.mine); hub::setup_for(*target, true); page = ui::Page::setup; continue;
            }
            const int r = play(home, straight, cache_override, overlay_override, safe, &code);
            if (r != ask_in_window) { result = r; return true; }
            start_status::end(L"stopped"); page = ui::Page::crash;
        } catch (const Cancelled&) { start_status::end(L"cancelled"); if (!ui::is_open()) return true; }
          catch (const DiscRefused&) { start_status::end(L"disc copy refused"); if (!ui::is_open()) { result = disc_refused_exit; return true; } }
          catch (const Failure& e) { start_status::end(L"stopped"); report(e.message, e.mine); if (!ui::is_open()) { result = 1; return true; } }
          catch (const std::exception&) {
              start_status::end(L"stopped"); report(L"A file operation failed. Check free space and folder access. Your original game files are unchanged.");
              if (!ui::is_open()) { result = 1; return true; }
          }
    }
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    struct Com { HRESULT result; ~Com() { if (SUCCEEDED(result)) CoUninitialize(); } } apartment{com};
    silent_errors = env(L"PT5_SETUP_UI") == L"0";
    try {
        bool force = false, open = false, change_storage = false, configure_only = false, copy_save = false, mods_ui = false, verify_disc = false, restore_save = false, check_updates = false, straight = false, launcher = false;
        fs::path storage, disc, installed, elf, mod_zip; DWORD updated_by = 0;
        self_update::remember_environment();
        std::wstring mod_remove, restore_name;
        bool explicit_target = false;
        int argc = 0; auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (!argv) fail(L"Could not read launcher options.");
        struct Arguments { LPWSTR* value; ~Arguments() { LocalFree(value); } } arguments{argv};
        for (int i = 1; i < argc; ++i) {
            const std::wstring arg = argv[i];
            if (arg == L"--play" || arg == L"--direct" || arg == L"--launcher" || arg == L"--vr" || arg == L"--no-vr" || arg.rfind(L"--target=", 0) == 0) self_update::arguments += L" " + arg;
            if (arg.rfind(L"--target=",0)==0) { target=find_target(arg.substr(9)); explicit_target=true; }
            else if (arg.rfind(L"--updates=",0)==0) {
                if(arg.size()==10) fail(L"The update packages input is empty.");
                package_folder=fs::absolute(arg.substr(10)); target=&targets[1]; explicit_target=true;
            }
            else if (arg == L"--setup") force = true;
            else if (arg == L"--recomplauncher-prepare") { easy_setup = true; force = true; configure_only = true; silent_errors = true; }
            else if (arg == L"--configure") { force = true; configure_only = true; silent_errors = true; }
            else if (arg == L"--check") { quiet = true; silent_errors = true; }
            else if (arg == L"--open-data") open = true;
            else if (arg == L"--copy-104-save") copy_save = true;
            else if (arg == L"--verify-disc") verify_disc = true;
            else if (arg == L"--restore-save") restore_save = true;
            else if (arg.rfind(L"--restore-save=", 0) == 0) { restore_save = true; restore_name = arg.substr(15); }
            else if (arg == L"--check-updates") check_updates = true;
            else if (arg == L"--play" || arg == L"--direct") straight = true;
            else if (arg == L"--launcher") launcher = true;
            else if (arg == L"--vr") setenv(L"GT5P_VR", L"1");
            else if (arg == L"--no-vr") setenv(L"GT5P_VR", L"0");
            else if (arg.rfind(L"--after-update=", 0) == 0) updated_by = wcstoul(arg.c_str() + 15, nullptr, 10);   // from updater.h
            else if (arg == L"--mods") mods_ui = true;
            else if (arg == L"--install-mod" && i+1 < argc) mod_zip = fs::absolute(argv[++i]);
            else if (arg == L"--remove-mod" && i+1 < argc) mod_remove = argv[++i];
            else if (arg == L"--choose-storage") change_storage = true;
            else if (arg.rfind(L"--executable=", 0) == 0) {
                if (arg.size() == 13) fail(L"The Executable / RPCS3 input is empty.");
                elf = fs::absolute(arg.substr(13));
            }
            else if (arg.rfind(L"--game-data=", 0) == 0) {
                if (arg.size() == 12) fail(L"The Installed data input is empty.");
                installed = fs::absolute(arg.substr(12));
            }
            else if ((arg == L"--set-storage" || arg == L"--game" || arg == L"--game-data" || arg == L"--elf") && i+1 < argc) {
                const fs::path value = fs::absolute(argv[++i]);
                if (arg == L"--set-storage") { storage = value; silent_errors = true; }
                else if (arg == L"--game") disc = value;
                else if (arg == L"--game-data") installed = value;
                else elf = value;
            } else fail(L"Supported options: --play, --launcher, --setup, --check, --open-data, --copy-104-save, --restore-save[=<backup>], --check-updates, --verify-disc, --mods, --install-mod <zip>, --remove-mod <id>, --choose-storage, --set-storage <empty folder>, --configure --game <dump> [--elf <ELF or rpcs3.exe>] [--game-data <installation> --elf <ELF or rpcs3.exe>], --recomplauncher-prepare --game <dump> [--game-data=<installation>] [--executable=<ELF or rpcs3.exe>].");
        }
        if (!package_folder.empty() && target != &targets[1]) fail(L"Update packages select GT5 2.11; remove the conflicting --target option.");
        if ((quiet && (force || open || change_storage || !storage.empty())) ||
            (open && (force || change_storage || !storage.empty())) ||
            (copy_save && (quiet || open || force || change_storage || !storage.empty() || explicit_target)) ||
            (verify_disc && (quiet || open || force || copy_save || change_storage || !storage.empty() || mods_ui || !mod_zip.empty() || !mod_remove.empty())) ||
            ((mods_ui || !mod_zip.empty() || !mod_remove.empty()) &&
             (quiet || open || force || copy_save || change_storage || !storage.empty() || (mods_ui + !mod_zip.empty() + !mod_remove.empty()) > 1)) ||
            ((restore_save || check_updates) &&
             (quiet || open || force || copy_save || verify_disc || change_storage || !storage.empty() || mods_ui || !mod_zip.empty() || !mod_remove.empty() || (restore_save && check_updates))) ||
            ((straight || launcher) && (straight == launcher || quiet || open || force || copy_save || restore_save || check_updates || verify_disc || change_storage ||
                !storage.empty() || mods_ui || !mod_zip.empty() || !mod_remove.empty())) ||
            (force && (change_storage || !storage.empty())) ||
            (change_storage && !storage.empty()) ||
            (configure_only && (disc.empty() || (!easy_setup && elf.empty() && !installed.empty()))) ||
            (!configure_only && (!disc.empty() || !installed.empty() || !elf.empty() || !package_folder.empty())))
            fail(L"Use --configure with --game (setup fetches RPCS3), optionally --elf, and --game-data with --elf when importing existing data, or --setup for the file pickers. --check cannot change setup or storage.");
        if (FAILED(com)) fail(L"Windows COM initialization failed.");
        std::array<wchar_t, 32768> module{};
        const DWORD length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
        if (!length || length >= module.size()) fail(L"Could not locate the launcher.");
        install = fs::canonical(fs::path(module.data()).parent_path()); runtime_path(install);
        self_update::news = self_update::recover(updated_by);
        PWSTR local = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) fail(L"Could not locate Local AppData.");
        const auto home = fs::weakly_canonical(env(L"PT5_LAUNCHER_HOME").empty() ? fs::path(local)/L"ProjectTourline5" : fs::absolute(env(L"PT5_LAUNCHER_HOME")));
        CoTaskMemFree(local);
        const bool override_data = !env(L"PT5_USER_DIR").empty();
        data = override_data ? fs::weakly_canonical(fs::absolute(env(L"PT5_USER_DIR"))) : home;
        if (override_data && (change_storage || !storage.empty())) fail(L"Unset PT5_USER_DIR before changing remembered storage.");
        if (!override_data) {
            const auto saved = profile(home/L"storage.ini", L"game", L"directory");
            if (!saved.empty()) {
                data = saved;
                if (!data.is_absolute() || !fs::is_directory(data))
                    fail(L"Your selected Project Tourline 5 storage is unavailable:\n\n" + saved + L"\n\nReconnect the drive. Your saved selection has been kept.");
                data = fs::canonical(data);
            }
        }
        runtime_path(data);
        if (!explicit_target && !installed.empty()) {
            for (const auto& p : {installed, installed/L"dev_hdd0/game/BCUS98114", installed/L"gamedata/dev_hdd0/game/BCUS98114", installed/L"game/BCUS98114", installed/L"BCUS98114", installed.parent_path()})
                if (fs::is_regular_file(p/L"PARAM.SFO") && sfo_value(p/L"PARAM.SFO","TITLE_ID")=="BCUS98114") {
                    const auto version=sfo_value(p/L"PARAM.SFO","APP_VER"); target=find_target(std::wstring(version.begin(),version.end())); explicit_target=true;break;
                }
        }
        if (!explicit_target) {
            auto selected=profile(data/L"selection.ini",L"game",L"target");
            if(!selected.empty()) target=find_target(selected);
        }
        if (explicit_target && target == &targets[0] && !disc.empty() && disc0400::is(game_folder(disc)))
            fail(L"Your disc is GT5 04.00 (XL Edition). It carries no 01.04 and is set up as GT5 2.11 only: remove --target=01.04, or select a 2.11 installation.");
        if (quiet) { validate_setup(); validate_engine(); return 0; }
        if (check_updates) { fs::create_directories(home); return update_check::command(home) ? 0 : 1; }
        // A Play start is timed, with a status window once it is slow (start_status.h).
        const bool play_start = !open && !change_storage && storage.empty() && !copy_save && !restore_save && !verify_disc &&
            !mods_ui && mod_zip.empty() && mod_remove.empty() && !configure_only && !force;
        struct EndStart { ~EndStart() { start_status::end(L"stopped"); } } end_start;
        // The launcher's window (launcher/ui, hub.h). PT5_LAUNCHER_UI=0: the plain dialogs of before.
        const bool window = play_start && !silent_errors && !quiet && env(L"PT5_LAUNCHER_UI") != L"0";
        if (play_start && !window) start_status::begin(L"Checking the game engine");
        if (!open && !change_storage && storage.empty() && !restore_save) {
            if (window) {}   // Play and setup check the version they are for
            else if (!force || configure_only || explicit_target) validate_engine(); // Native setup chooses its version below.
            if (!fs::is_directory(install/L"assets/glyphs")) fail(L"The player assets folder is missing. Rebuild or re-extract the complete player folder.");
        }
        fs::create_directories(home); fs::create_directories(data);
        if (open) {
            if (!open_outside(data.wstring()))
                fail(L"Explorer could not open storage.");
            return 0;
        }
        Handle home_lock(CreateFileW((home/L"storage.lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, 0, nullptr));
        Handle data_lock(CreateFileW((data/L"launcher.lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, 0, nullptr));
        if (home_lock.h == INVALID_HANDLE_VALUE || data_lock.h == INVALID_HANDLE_VALUE)
            fail(L"Project Tourline 5 is already running, or this storage is not writable.");
        if (!override_data) link_storage(home);
        if (copy_save) { copy_104_save_command(); return 0; }
        if (restore_save) { save_backups::restore_command(restore_name, explicit_target); return 0; }
        if (play_start) { update_check::by_itself(home); update_check::start(home); }
        if (verify_disc) {   // "Verify game files": reads every disc file again
            validate_setup();
            check_disc(game_folder(profile(target_data()/L"setup.ini", L"game", L"directory")), DiscCheck::verify);
            return 0;
        }
        if (mods_ui || !mod_zip.empty() || !mod_remove.empty()) {
            if (!mods::enabled()) fail(L"Mods are turned off (PT5_MODS=0).");
            validate_setup();
            if (!mod_zip.empty()) mods::install(mod_zip);
            else if (!mod_remove.empty()) mods::remove(mod_remove);
            else mods::manage();
            return 0;
        }
        const bool first = !fs::exists(data/L"setup.ini") && !fs::exists(data/L"selection.ini") && !override_data && !configure_only && env(L"PT5_STORAGE_PICKER") != L"0" && !silent_errors;
        if (window) {
            hub::home = home; hub::fixed_storage = override_data; hub::data_lock = &data_lock; hub::storage_new = first;
            Gt5pSettings saved;
            const bool skip = gt5p_settings_read(hub::utf8(hub::settings_file()), saved) && saved.launcher_skip;
            int result = 0;
            if (with_window(home, !launcher && (straight || !env(L"RL_SESSION").empty() || (skip && !ui::open_held(hub::sdl_file()))), result)) return result;
        }
        if (!override_data && (change_storage || !storage.empty() || first)) {
            auto selected = storage.empty() ? storage_picker() : storage;
            if (selected.empty()) throw Cancelled{};
            const auto before = data; relocate(selected, home);
            if (data != before) reopen_data_lock(data_lock);
            link_storage(home);
            if (change_storage || !storage.empty()) return 0;
        }
        if (force && !configure_only && !explicit_target && !silent_errors) {
            TASKDIALOG_BUTTON buttons[]={{104,L"GT5 01.04 - prepare from disc or import"},{211,L"GT5 2.11 - update packages or import"}};
            TASKDIALOGCONFIG td{};td.cbSize=sizeof td;td.dwFlags=static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS|TDF_ALLOW_DIALOG_CANCELLATION);
            td.pszWindowTitle=L"Project Tourline 5 - game setup";td.pszMainInstruction=L"Choose the game version to set up";
            td.pszContent=L"Each version keeps separate game data and saves. Your current installation is retained.";
            td.pButtons=buttons;td.cButtons=2;td.dwCommonButtons=TDCBF_CANCEL_BUTTON;brand(td);int choice=IDCANCEL;
            if(FAILED(task_dialog(&td,&choice,nullptr,nullptr))) fail(L"Could not open version selection.");
            if(choice==IDCANCEL) throw Cancelled{};
            target=choice==211 ? &targets[1] : &targets[0];validate_engine();
        }
        start_status::step(L"Checking your setup");
        bool valid = false;
        if (!force) { try { validate_setup(); valid = true; } catch (const Failure&) {} catch (const fs::filesystem_error&) {} }
        if (!valid) {
            if (silent_errors && !configure_only) fail(L"Setup is missing or invalid. Run tourline5.exe --setup.");
            if (disc.empty() && target == &targets[1]) disc=profile(data/L"setup.ini", L"game", L"directory");
            configure(disc, installed, elf);
            validate_setup();
            atomic_ini(data/L"selection.ini", {{L"target", target->id}});
        }
        if (configure_only) {
            if (easy_setup) { validate_setup(); setup_progress(1.0, "GT5 setup complete"); }
            return 0;
        }
        const auto cache_override = env(L"RSX_SHADER_CACHE");
        const auto overlay_override = env(L"PS3_FS_OVERLAY");   // a developer's own overlay wins over the mod selection
        return play(home, play_start, cache_override, overlay_override);
    } catch (const Cancelled&) { return 0; }
      catch (const self_update::Restarting&) { return 0; }
      catch (const DiscRefused&) { return disc_refused_exit; }
      catch (const Failure& e) { report(e.message); }
      catch (const std::exception&) { report(L"A file operation failed. Check free space and folder access, then run tourline5.exe --setup again. Your original game files are unchanged."); }
    return 1;
}
