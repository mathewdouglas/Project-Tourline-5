// Data mods for the selected game version (GT5 Master Mod and the like).
//
// A mod lives in <version storage>/mods/<id>/: its PDIPFS folder, optional
// add-ons under addons/<name>/PDIPFS, and mod.ini. Only PDIPFS trees are taken
// from a mod's ZIP; nothing else in it is kept or run. The runtime reads them
// over the installed data (PS3_FS_OVERLAY, cellFs.c), so the installed data is
// never changed and Off is the unmodded game. A ZIP that carries the files it
// replaces (PDIPFS_ORIGINAL, as Master Mod does) is installed only when those
// match this installation: a mod made for another version or region is refused.
// Turning a mod on from Off first copies the version's save to backups/.
//
// The engine shows the choices in F1 > Game > Mod (GT5P_MOD_CHOICES,
// GT5P_MOD_ACTIVE) and asks for a change or the manager by exit code
// (pt5_restart::mod_select | N, pt5_restart::mods_manage).
// PT5_MODS=0: no mod support (nothing loaded, no F1 row). A PS3_FS_OVERLAY set
// before the launcher starts wins over the selection.
// PT5_MOD_STACK=0: restore single-mod-only selection (no multi-mod stacking).
#pragma once
namespace mods {

inline bool enabled() { return env(L"PT5_MODS") != L"0"; }
inline bool stack_enabled() { return env(L"PT5_MOD_STACK") != L"0"; }
inline fs::path root() { return target_data() / L"mods"; }
inline fs::path selection_ini() { return root() / L"mods.ini"; }

static constexpr size_t kMaxLayers = 8;   // matches cellFs.c fs_overlay dirs[8]

struct Mod { std::wstring id, name; std::vector<std::wstring> addons; };
struct Layer {
    std::wstring id, addon;   // addon empty: base mod; non-empty: mods/<id>/addons/<addon>
    bool operator==(const Layer& o) const { return id == o.id && addon == o.addon; }
};
struct Choice { std::vector<Layer> layers; std::wstring label; };   // layers empty: Off

// Deletes a launcher-owned folder. Links inside it are removed as links,
// never followed.
static void remove_tree(const fs::path& dir) {
    std::error_code ec;
    const DWORD top = GetFileAttributesW(dir.c_str());
    if (top == INVALID_FILE_ATTRIBUTES) return;
    if (top & FILE_ATTRIBUTE_REPARSE_POINT) { RemoveDirectoryW(dir.c_str()) || DeleteFileW(dir.c_str()); return; }
    std::vector<fs::path> links;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (GetFileAttributesW(it->path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) {
            links.push_back(it->path());
            it.disable_recursion_pending();
        }
    for (const auto& link : links)
        if (!RemoveDirectoryW(link.c_str()) && !DeleteFileW(link.c_str()))
            fail(L"Could not remove a linked item from a mod folder: " + link.wstring());
    fs::remove_all(dir);
}

// Printable ASCII, so the name reaches the engine's ANSI environment intact.
static std::wstring ascii(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) out += (c >= 0x20 && c < 0x7F && c != L'|') ? c : L' ';
    return out;
}
static std::wstring pretty(std::wstring s) {
    std::replace(s.begin(), s.end(), L'_', L' ');
    s = ascii(s);
    std::wstring out;
    for (wchar_t c : s) if (!(c == L' ' && (out.empty() || out.back() == L' '))) out += c;
    while (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}
// "Debug_Cam_Addon" -> "Debug Cam": the page's value box is narrow.
static std::wstring addon_label(const std::wstring& folder) {
    std::wstring s = pretty(folder);
    for (const wchar_t* tail : {L" Addon", L" Add-on", L" Add on", L" addon", L" add-on"}) {
        const size_t n = wcslen(tail);
        if (s.size() > n && s.compare(s.size() - n, n, tail) == 0) { s.resize(s.size() - n); break; }
    }
    return s;
}
// "GT5_2.11_Master_Mod_2.0.0_(US-BCUS98114)" -> "Master Mod 2.0.0": the game
// name, its version and a trailing region tag say nothing the page does not.
static std::wstring display_name(const std::wstring& stem) {
    std::wstring s = pretty(stem);
    const auto paren = s.rfind(L" (");
    if (paren != std::wstring::npos && s.back() == L')') s.erase(paren);
    auto drop = [&](const std::wstring& word) {
        if (s.size() > word.size() + 1 && s.compare(0, word.size() + 1, word + L" ") == 0) { s.erase(0, word.size() + 1); return true; }
        return false;
    };
    drop(L"GT5"); drop(L"2.11") || drop(L"02.11") || drop(L"1.04") || drop(L"01.04");
    return s.empty() ? pretty(stem) : s;
}
static std::wstring make_id(const std::wstring& name) {
    std::wstring id;
    for (wchar_t c : name) {
        const wchar_t l = towlower(c);
        if ((l >= L'a' && l <= L'z') || (l >= L'0' && l <= L'9') || l == L'.') id += l;
        else if (!id.empty() && id.back() != L'-') id += L'-';
    }
    while (!id.empty() && (id.back() == L'-' || id.back() == L'.')) id.pop_back();
    if (id.size() > 48) id.resize(48);
    return id.empty() ? L"mod" : id;
}

static std::vector<Mod> list() {
    std::vector<Mod> out;
    std::error_code ec;
    if (!fs::is_directory(root(), ec)) return out;
    for (const auto& e : fs::directory_iterator(root(), ec)) {
        const auto dir = e.path();
        if (!e.is_directory() || dir.filename().wstring()[0] == L'.' ||
            !fs::is_regular_file(dir / L"mod.ini") || !fs::is_directory(dir / L"PDIPFS")) continue;
        Mod m{dir.filename().wstring(), ascii(profile(dir / L"mod.ini", L"game", L"name")), {}};
        if (m.name.empty()) m.name = m.id;
        std::error_code ec2;
        if (fs::is_directory(dir / L"addons", ec2))
            for (const auto& a : fs::directory_iterator(dir / L"addons", ec2))
                if (a.is_directory() && fs::is_directory(a.path() / L"PDIPFS")) m.addons.push_back(a.path().filename().wstring());
        std::sort(m.addons.begin(), m.addons.end());
        out.push_back(m);
    }
    std::sort(out.begin(), out.end(), [](const Mod& a, const Mod& b) { return a.id < b.id; });
    return out;
}
static const Mod* find_mod(const std::vector<Mod>& mods, const std::wstring& id) {
    for (const auto& m : mods) if (m.id == id) return &m;
    return nullptr;
}
static bool layer_exists(const std::vector<Mod>& mods, const Layer& l) {
    const Mod* m = find_mod(mods, l.id);
    if (!m) return false;
    if (l.addon.empty()) return true;
    return std::find(m->addons.begin(), m->addons.end(), l.addon) != m->addons.end();
}
static std::wstring layer_name(const std::vector<Mod>& mods, const Layer& l) {
    const Mod* m = find_mod(mods, l.id);
    const std::wstring base = m ? m->name : l.id;
    return l.addon.empty() ? base : (base + L" (" + addon_label(l.addon) + L")");
}
static std::wstring short_mod_name(std::wstring s) {
    const auto space = s.rfind(L' ');
    if (space != std::wstring::npos && space + 1 < s.size() && iswdigit(s[space + 1])) s.erase(space);
    return s;
}
static std::vector<Layer> active_layers(const std::vector<Mod>& mods) {
    const auto active = profile(selection_ini(), L"game", L"active");
    const auto addon = profile(selection_ini(), L"game", L"addon");
    std::vector<Layer> out;
    auto push = [&](const Layer& l) {
        if (out.size() >= kMaxLayers || !layer_exists(mods, l)) return;
        if (std::find(out.begin(), out.end(), l) == out.end()) out.push_back(l);
    };
    if (active.empty()) return out;
    if (active.find(L';') != std::wstring::npos || active.find(L'/') != std::wstring::npos) {
        for (size_t at = 0; at <= active.size();) {
            const auto semi = active.find(L';', at);
            const auto tok = active.substr(at, semi == std::wstring::npos ? std::wstring::npos : semi - at);
            if (!tok.empty()) {
                const auto slash = tok.find(L'/');
                if (slash == std::wstring::npos) push({tok, L""});
                else push({tok.substr(0, slash), tok.substr(slash + 1)});
            }
            if (semi == std::wstring::npos) break;
            at = semi + 1;
        }
        if (!stack_enabled() && !out.empty()) {
            Layer top = out[0];
            out.clear();
            push(top);
            if (!top.addon.empty()) push({top.id, L""});
        }
    } else {
        if (!addon.empty()) push({active, addon});
        push({active, L""});
    }
    return out;
}
static std::wstring stack_summary(const std::vector<Mod>& mods, const std::vector<Layer>& layers) {
    if (layers.empty()) return L"Off";
    std::wstring s;
    for (size_t i = 0; i < layers.size(); ++i) s += (i ? L" -> " : L"") + layer_name(mods, layers[i]);
    return s;
}
static std::wstring stack_short_label(const std::vector<Mod>& mods, const std::vector<Layer>& layers) {
    if (layers.empty()) return L"Off";
    if (layers.size() == 1) return layer_name(mods, layers[0]);
    std::wstring joined;
    for (size_t i = 0; i < layers.size(); ++i) {
        const std::wstring part = layers[i].addon.empty() ? short_mod_name(layer_name(mods, layers[i])) : addon_label(layers[i].addon);
        joined += (i ? L" + " : L"") + part;
    }
    if (joined.size() <= 26) return joined;
    return std::to_wstring(layers.size()) + L" mods stacked";
}

// Off, each mod, each mod with one of its bundled add-ons, plus the current
// multi-mod stack if 2+ mods are layered together.
static std::vector<Choice> choices() {
    const auto mods = list();
    std::vector<Choice> c{{{}, L"Off"}};
    for (const auto& m : mods) {
        c.push_back({{{m.id, L""}}, m.name});
        for (const auto& a : m.addons) {
            // The page's value box holds about 26 characters: drop the mod's
            // version number from the pair first ("Master Mod + Debug Cam").
            std::wstring base = m.name;
            if ((base + L" + " + addon_label(a)).size() > 26) base = short_mod_name(base);
            c.push_back({{{m.id, a}, {m.id, L""}}, base + L" + " + addon_label(a)});
        }
    }
    const auto cur = active_layers(mods);
    if (!cur.empty()) {
        bool found = false;
        for (const auto& ch : c) if (ch.layers == cur) { found = true; break; }
        if (!found) c.push_back({cur, stack_short_label(mods, cur)});
    }
    if (c.size() > 255) c.resize(255);   // the exit code carries the index in 8 bits
    return c;
}
static size_t active_index(const std::vector<Choice>& c) {
    const auto cur = active_layers(list());
    for (size_t i = 0; i < c.size(); ++i)
        if (c[i].layers == cur) return i;
    return 0;
}

// Copies this version's save to backups/save-before-mod-<time> (a mod can add
// cars or events the unmodded game does not know).
static void backup_save() {
    const auto home = target_data() / L"gamedata/dev_hdd0/home";
    std::error_code ec;
    if (!fs::is_directory(home, ec)) return;
    const auto backup = data / L"backups" / (L"save-before-mod-" + unique_name());
    for (const auto& user : fs::directory_iterator(home, ec))
        for (const wchar_t* dir : {L"BCUS98114-GAME", L"BCUS98114-BKUP"}) {
            const auto from = user.path() / L"savedata" / dir;
            if (!fs::is_directory(from)) continue;
            fs::create_directories(backup / user.path().filename());
            fs::copy(from, backup / user.path().filename() / dir, fs::copy_options::recursive);
        }
}
static void save_layers(const std::vector<Layer>& raw) {
    const auto mods = list();
    const bool was_off = active_layers(mods).empty();
    std::vector<Layer> clean;
    for (const auto& l : raw) {
        if (clean.size() >= kMaxLayers || !layer_exists(mods, l)) continue;
        if (std::find(clean.begin(), clean.end(), l) == clean.end()) clean.push_back(l);
    }
    if (!clean.empty() && was_off) backup_save();
    fs::create_directories(root());
    if (clean.empty()) {
        atomic_ini(selection_ini(), {{L"active", L""}, {L"addon", L""}});
    } else if (clean.size() == 1 && clean[0].addon.empty()) {
        atomic_ini(selection_ini(), {{L"active", clean[0].id}, {L"addon", L""}});
    } else if (clean.size() == 2 && !clean[0].addon.empty() && clean[1].addon.empty() && clean[0].id == clean[1].id) {
        atomic_ini(selection_ini(), {{L"active", clean[0].id}, {L"addon", clean[0].addon}});
    } else {
        std::wstring spec;
        for (size_t i = 0; i < clean.size(); ++i)
            spec += (i ? L";" : L"") + (clean[i].addon.empty() ? clean[i].id : (clean[i].id + L"/" + clean[i].addon));
        atomic_ini(selection_ini(), {{L"active", spec}, {L"addon", L""}});
    }
}
static void select(size_t index) {
    const auto c = choices();
    if (index >= c.size()) fail(L"That mod is no longer installed.");
    save_layers(c[index].layers);
}

// The engine's environment for the next start.
static void apply_environment(const std::wstring& user_overlay) {
    std::wstring overlay = user_overlay, labels;
    size_t active = 0;
    if (enabled()) {
        const auto c = choices();
        active = active_index(c);
        for (size_t i = 0; i < c.size(); ++i) labels += (i ? L"|" : L"") + c[i].label;
        if (user_overlay.empty() && !c[active].layers.empty()) {
            for (const auto& l : c[active].layers) {
                const auto dir = l.addon.empty() ? (root() / l.id) : (root() / l.id / L"addons" / l.addon);
                overlay += (overlay.empty() ? L"" : L";") + dir.wstring();
                runtime_path(dir);
            }
        }
    }
    SetEnvironmentVariableW(L"PS3_FS_OVERLAY", overlay.empty() ? nullptr : overlay.c_str());
    SetEnvironmentVariableW(L"GT5P_MOD_CHOICES", labels.empty() ? nullptr : labels.c_str());
    setenv(L"GT5P_MOD_ACTIVE", std::to_wstring(active));
}

static uint64_t tree_bytes(const fs::path& dir) {
    uint64_t n = 0;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec)) n += it->file_size(ec);
    return n;
}
static fs::path tar_path() {   // Windows' own; empty when it is missing
    std::array<wchar_t, MAX_PATH> system{}; std::error_code e;
    const UINT length = GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size()));
    const fs::path tar = length ? fs::path(system.data()) / L"tar.exe" : fs::path{};
    return !tar.empty() && fs::is_regular_file(tar, e) ? tar : fs::path{};
}
// Whether a ZIP is unpacked by the launcher itself (unzip.h): without tar.exe, or when asked (PT5_UNZIP).
static bool own_unzip() {
    const auto how = env(L"PT5_UNZIP");
    return how == L"1" || (how != L"0" && tar_path().empty());
}
static fs::path tar_exe() {
    const fs::path tar = tar_path();
    if (tar.empty()) fail(L"Windows' tar.exe is missing; installing a mod needs Windows 10 (version 1803) or later.");
    return tar;
}
static bool same_bytes(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
    return std::equal(std::istreambuf_iterator<char>(x), std::istreambuf_iterator<char>(),
                      std::istreambuf_iterator<char>(y), std::istreambuf_iterator<char>());
}

// Installs a mod ZIP for the selected version and selects it. Returns its name.
static std::wstring install(const fs::path& zip) {
    if (!fs::is_regular_file(zip)) fail(L"The mod file was not found: " + zip.wstring());
    const auto installed = target_data() / L"gamedata/dev_hdd0/game/BCUS98114/USRDIR/PDIPFS";
    if (!fs::is_directory(installed)) fail(L"GT5 " + std::wstring(target->version) + L" is not set up in this storage.");
    const auto sha = hash(zip);
    for (const auto& m : list())
        if (profile(root() / m.id / L"mod.ini", L"game", L"sha256") == sha)
            fail(L"This mod is already installed as \"" + m.name + L"\". Choose it in F1 > Game > Mod.");
    fs::create_directories(root());
    const auto zip_bytes = fs::file_size(zip);
    if (fs::space(root()).available < zip_bytes + zip_bytes / 4 + 64ull * 1024 * 1024)
        fail(L"Not enough free space in " + root().wstring() + L" to install this mod.");
    const auto staging = root() / (L".unpack-" + unique_name());
    const auto final_dir = root() / (L".new-" + unique_name());
    struct Cleanup {
        fs::path a, b;
        ~Cleanup() { try { remove_tree(a); remove_tree(b); } catch (...) {} }
    } cleanup{staging, final_dir};
    fs::create_directories(staging);

    CopyState state; state.total = std::max<uint64_t>(zip_bytes, 1);
    with_progress(L"Installing a mod", L"Unpacking the mod. Your installed game data is not changed.", state, [&] {
        {
            std::lock_guard<std::mutex> guard(state.mutex);
            state.current = L"Unpacking " + zip.filename().wstring() + L". Your installed game data is not changed.";
        }
        if (own_unzip()) {
            const auto why = unzip::extract(zip, staging, state.cancel, state.copied);
            if (state.cancel) throw Cancelled{};
            if (!why.empty()) fail(why + L" Nothing was installed.");
            state.copied = state.total;
            return;
        }
        Handle job(INVALID_HANDLE_VALUE), process(INVALID_HANDLE_VALUE);
        start_child(tar_exe(), L"-xf " + quote(zip) + L" -C " + quote(staging), staging, L"unpack-mod", job, process);
        while (WaitForSingleObject(process.h, 250) == WAIT_TIMEOUT) {
            if (state.cancel) {
                TerminateJobObject(job.h, 1);
                WaitForSingleObject(process.h, 10000);
                throw Cancelled{};
            }
            state.copied = std::min<uint64_t>(tree_bytes(staging), state.total - 1);
        }
        DWORD code = 1; GetExitCodeProcess(process.h, &code);
        if (code) fail(L"The mod's ZIP could not be unpacked (logs\\unpack-mod.err). Nothing was installed.");
        state.copied = state.total;
    });

    // The mod's files: nothing in it may link elsewhere.
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(staging, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (GetFileAttributesW(it->path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)
            fail(L"The mod's ZIP contains a link (" + it->path().filename().wstring() + L"). Nothing was installed.");
    // Its PDIPFS folder sits at the top or inside one wrapping folder.
    fs::path top = staging;
    if (!fs::is_directory(top / L"PDIPFS")) {
        std::vector<fs::path> dirs;
        for (const auto& e : fs::directory_iterator(staging)) if (e.is_directory()) dirs.push_back(e.path());
        if (dirs.size() == 1 && fs::is_directory(dirs[0] / L"PDIPFS")) top = dirs[0];
    }
    if (!fs::is_directory(top / L"PDIPFS") || fs::is_empty(top / L"PDIPFS"))
        fail(L"This ZIP has no PDIPFS folder, so it is not a GT5 data mod this launcher can install. Nothing was installed.");
    // Files the mod replaces, when it says which: they must be this installation's.
    const auto original = top / L"PDIPFS_ORIGINAL";
    if (fs::is_directory(original)) {
        size_t compared = 0;
        for (const auto& e : fs::recursive_directory_iterator(original)) {
            if (!e.is_regular_file()) continue;
            const auto mine = installed / e.path().lexically_relative(original);
            // A file that is read from the disc is a record here, with the length and CRC of the whole file.
            const bool same = fs::is_regular_file(mine) &&
                (volmap::is_record(mine) ? volmap::same_as_record(e.path(), mine) : same_bytes(e.path(), mine));
            if (!same)
                fail(L"This mod was made for a different game version or region than your GT5 " + std::wstring(target->version) +
                     L" (" + e.path().lexically_relative(original).wstring() + L" differs). Nothing was installed.");
            ++compared;
        }
        if (!compared) fail(L"The mod's original files could not be checked against your installation. Nothing was installed.");
    }

    const auto name = display_name(zip.stem().wstring());
    std::wstring id = make_id(name);
    for (int n = 2; fs::exists(root() / id); ++n) id = make_id(name) + L"-" + std::to_wstring(n);
    fs::create_directories(final_dir);
    fs::rename(top / L"PDIPFS", final_dir / L"PDIPFS");
    std::vector<std::wstring> addons;
    for (const auto& e : fs::directory_iterator(top)) {
        const auto folder = e.path().filename().wstring();
        if (!e.is_directory() || folder == L"PDIPFS_ORIGINAL" || !fs::is_directory(e.path() / L"PDIPFS")) continue;
        std::wstring addon;   // a folder name that stays readable on the page ("Debug Cam Addon")
        for (wchar_t ch : folder)
            addon += (iswalnum(ch) && ch < 0x80) || ch == L'-' || ch == L'.' ? ch : L'_';
        if (addon.empty() || addon[0] == L'.' || fs::exists(final_dir / L"addons" / addon)) continue;
        fs::create_directories(final_dir / L"addons" / addon);
        fs::rename(e.path() / L"PDIPFS", final_dir / L"addons" / addon / L"PDIPFS");
        addons.push_back(pretty(folder));
    }
    std::wstring addon_list;
    for (const auto& a : addons) addon_list += (addon_list.empty() ? L"" : L", ") + a;
    atomic_ini(final_dir / L"mod.ini", {{L"name", name}, {L"source", zip.filename()}, {L"sha256", sha}, {L"addons", addon_list}});
    fs::rename(final_dir, root() / id);
    if (stack_enabled()) {
        auto layers = active_layers(list());
        layers.insert(layers.begin(), {id, L""});   // new mod wins over previously active mods (e.g. Sound Mod over Master Mod)
        save_layers(layers);
    } else {
        save_layers({{id, L""}});
    }
    fwprintf(stderr, L"[mods] installed %ls as %ls (%llu bytes)\n", zip.filename().c_str(), id.c_str(),
             static_cast<unsigned long long>(tree_bytes(root() / id)));
    return name;
}

static void remove(const std::wstring& id) {
    const auto mods = list();
    if (!find_mod(mods, id)) fail(L"No installed mod is called \"" + id + L"\".");
    auto layers = active_layers(mods);
    layers.erase(std::remove_if(layers.begin(), layers.end(), [&](const Layer& l) { return l.id == id; }), layers.end());
    save_layers(layers);
    remove_tree(root() / id);
}

static void manage_order() {
    for (;;) {
        const auto mods = list();
        auto layers = active_layers(mods);
        if (layers.size() < 2) return;
        std::vector<std::wstring> texts;
        std::vector<TASKDIALOG_BUTTON> buttons;
        for (size_t i = 1; i < layers.size() && texts.size() < 28; ++i)
            texts.push_back(L"Move #" + std::to_wstring(i + 1) + L" " + layer_name(mods, layers[i]) + L" to top (#1)\nFiles in #1 override all layers below it.");
        texts.push_back(L"Disable all mods\nStart the unmodded game.");
        for (size_t i = 0; i < texts.size(); ++i) buttons.push_back({static_cast<int>(100 + i), texts[i].c_str()});
        std::wstring content = L"Current load order (top wins):\n\n";
        for (size_t i = 0; i < layers.size(); ++i)
            content += L"#" + std::to_wstring(i + 1) + L"  " + layer_name(mods, layers[i]) + L"\n";
        content += L"\nFor example, put Sound Mod above Master Mod so Sound Mod's volume index and audio override Master Mod while keeping Master Mod's other files.";
        TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
        td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
        td.pszWindowTitle = L"Project Tourline 5 - mod load order";
        td.pszMainInstruction = L"Mod load order";
        td.pszContent = content.c_str();
        td.pButtons = buttons.data(); td.cButtons = static_cast<UINT>(buttons.size());
        td.dwCommonButtons = TDCBF_CLOSE_BUTTON; brand(td);
        int choice = IDCLOSE;
        if (FAILED(task_dialog(&td, &choice, nullptr, nullptr)) || choice < 100) return;
        const size_t idx = static_cast<size_t>(choice - 100);
        if (idx + 1 == texts.size()) { save_layers({}); return; }
        Layer moved = layers[idx + 1];
        layers.erase(layers.begin() + static_cast<ptrdiff_t>(idx + 1));
        layers.insert(layers.begin(), moved);
        save_layers(layers);
    }
}

static void manage_remove() {
    for (;;) {
        const auto installed_mods = list();
        if (installed_mods.empty()) return;
        std::vector<std::wstring> texts;
        std::vector<TASKDIALOG_BUTTON> buttons;
        for (const auto& m : installed_mods)
            texts.push_back(L"Remove " + m.name + L"\nDeletes its files from your storage. Your save is not changed.");
        for (size_t i = 0; i < texts.size() && i < 30; ++i) buttons.push_back({static_cast<int>(100 + i), texts[i].c_str()});
        TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
        td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
        td.pszWindowTitle = L"Project Tourline 5 - remove a mod";
        td.pszMainInstruction = L"Remove a mod";
        td.pszContent = L"Choose a mod to delete from your storage.";
        td.pButtons = buttons.data(); td.cButtons = static_cast<UINT>(buttons.size());
        td.dwCommonButtons = TDCBF_CLOSE_BUTTON; brand(td);
        int choice = IDCLOSE;
        if (FAILED(task_dialog(&td, &choice, nullptr, nullptr)) || choice < 100) return;
        const auto& m = installed_mods.at(static_cast<size_t>(choice - 100));
        if (message_box((L"Remove " + m.name + L"?\n\nIf your save has cars or events from it, keep the mod or restore the save copied to the backups folder when it was turned on.").c_str(),
                        L"Project Tourline 5 - mods", MB_OKCANCEL | MB_ICONQUESTION) == IDOK)
            remove(m.id);
    }
}

// F1 > Game > Mods: install from a ZIP, toggle/stack mods, reorder, or remove, until closed.
static void manage() {
    for (;;) {
        const auto installed_mods = list();
        const auto layers = active_layers(installed_mods);
        const bool stacking = stack_enabled();
        std::vector<std::wstring> texts;
        std::vector<TASKDIALOG_BUTTON> buttons;
        struct Action { int kind; Layer layer; };   // 0=install, 1=toggle, 2=order, 3=remove_menu, 4=remove_one
        std::vector<Action> actions;
        auto add_btn = [&](const std::wstring& label, int kind, Layer l = {}) {
            if (texts.size() >= 30) return;
            texts.push_back(label);
            actions.push_back({kind, std::move(l)});
        };
        add_btn(L"Install a mod from a ZIP file\nFor example GT5 Master Mod or Sound Mod for 2.11. Your installed game data is not changed; Off in F1 is the unmodded game.", 0);
        if (stacking) {
            for (const auto& m : installed_mods) {
                auto add_toggle = [&](const Layer& l, const std::wstring& name) {
                    const auto it = std::find(layers.begin(), layers.end(), l);
                    if (it != layers.end()) {
                        const size_t pos = static_cast<size_t>(it - layers.begin()) + 1;
                        add_btn(L"Disable " + name + L" (active #" + std::to_wstring(pos) + L")\nRemoves this layer from the active mod stack.", 1, l);
                    } else {
                        add_btn(L"Enable " + name + L"\nAdds this layer on top (#1) of the active mod stack.", 1, l);
                    }
                };
                add_toggle({m.id, L""}, m.name);
                for (const auto& a : m.addons)
                    add_toggle({m.id, a}, m.name + L" + " + addon_label(a));
            }
            if (layers.size() >= 2)
                add_btn(L"Change load order\nReorder the " + std::to_wstring(layers.size()) + L" active layers (top layer wins when two mods change the same file).", 2);
            if (!installed_mods.empty())
                add_btn(L"Remove a mod...\nDelete an installed mod's files from your storage.", 3);
        } else {
            for (const auto& m : installed_mods)
                add_btn(L"Remove " + m.name + L"\nDeletes its files from your storage. Your save is not changed.", 4, {m.id, L""});
        }
        for (size_t i = 0; i < texts.size(); ++i) buttons.push_back({static_cast<int>(100 + i), texts[i].c_str()});
        std::wstring content = L"Mods for GT5 " + std::wstring(target->version) + L". Toggle mods here to stack them, or pick a single mod in F1 > Game > Mod.\n\nInstalled: ";
        if (installed_mods.empty()) content += L"none.";
        for (size_t i = 0; i < installed_mods.size(); ++i) content += (i ? L", " : L"") + installed_mods[i].name;
        content += L"\nLoaded at start" + std::wstring(layers.size() >= 2 ? L" (top wins): " : L": ") + stack_summary(installed_mods, layers) + L".\n\n"
                   L"Turning a mod on keeps a copy of your save in the backups folder first. "
                   L"Progress made with a mod stays in this version's save.";
        TASKDIALOGCONFIG td{}; td.cbSize = sizeof td;
        td.dwFlags = static_cast<TASKDIALOG_FLAGS>(TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION);
        td.pszWindowTitle = L"Project Tourline 5 - mods";
        td.pszMainInstruction = L"Game mods";
        td.pszContent = content.c_str();
        td.pButtons = buttons.data(); td.cButtons = static_cast<UINT>(buttons.size());
        td.dwCommonButtons = TDCBF_CLOSE_BUTTON; brand(td);
        int choice = IDCLOSE;
        if (FAILED(task_dialog(&td, &choice, nullptr, nullptr))) fail(L"Could not open the mod manager.");
        if (choice < 100) return;
        const auto& act = actions.at(static_cast<size_t>(choice - 100));
        try {
            if (act.kind == 0) {
                const auto zip = pick(false, L"Choose a mod ZIP file", L"Mod archive (ZIP)", L"*.zip", root());
                if (zip.empty()) continue;
                const auto name = install(zip);
                const auto now_layers = active_layers(list());
                const std::wstring msg = now_layers.size() >= 2
                    ? (name + L" is installed and enabled on top of your active stack:\n" + stack_summary(list(), now_layers) + L"\n\nUse this window to toggle mods or change load order.")
                    : (name + L" is installed and loads when the game starts. F1 > Game > Mod turns it off or picks another.");
                message_box(msg.c_str(), L"Project Tourline 5 - mods", MB_OK | MB_ICONINFORMATION);
            } else if (act.kind == 1) {
                auto next = layers;
                const auto it = std::find(next.begin(), next.end(), act.layer);
                if (it != next.end()) {
                    next.erase(it);
                } else {
                    if (next.size() >= kMaxLayers)
                        fail(L"At most " + std::to_wstring(kMaxLayers) + L" mod layers can be active at once. Disable one first.");
                    next.insert(next.begin(), act.layer);
                    if (!act.layer.addon.empty() && std::find(next.begin(), next.end(), Layer{act.layer.id, L""}) == next.end())
                        next.push_back({act.layer.id, L""});
                }
                save_layers(next);
            } else if (act.kind == 2) {
                manage_order();
            } else if (act.kind == 3) {
                manage_remove();
            } else if (act.kind == 4) {
                const Mod* m = find_mod(installed_mods, act.layer.id);
                const std::wstring mname = m ? m->name : act.layer.id;
                if (message_box((L"Remove " + mname + L"?\n\nIf your save has cars or events from it, keep the mod or restore the save copied to the backups folder when it was turned on.").c_str(),
                                L"Project Tourline 5 - mods", MB_OKCANCEL | MB_ICONQUESTION) == IDOK)
                    remove(act.layer.id);
            }
        } catch (const Cancelled&) {
        } catch (const Failure& f) {
            message_box(f.message.c_str(), L"Project Tourline 5 - mods", MB_OK | MB_ICONERROR);
        } catch (const fs::filesystem_error&) {
            message_box(L"A mod file operation failed. Check free space and folder access. Your installed game data is unchanged.",
                        L"Project Tourline 5 - mods", MB_OK | MB_ICONERROR);
        }
    }
}

}  // namespace mods
