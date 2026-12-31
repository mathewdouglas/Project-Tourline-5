// The launcher's pages (launcher/ui shows them): what they list, and what each button does. Everything here
// uses the same functions as the command line and the plain dialogs, on the launcher's own thread.
#pragma once
#include <dxgi1_6.h>
namespace hub {
using Action = std::function<void()>;
using Actions = std::vector<std::vector<Action>>;          // [row][button]
static fs::path home; static bool fixed_storage = false; static Handle* data_lock = nullptr;
static bool storage_new = false;                           // nobody has chosen a storage folder yet
static Gt5pSettings settings; static bool settings_exist = false, settings_broken = false;
static ui::Model model; static ui::Options options;
static Actions mod_actions[2], save_actions[2], system_actions, setup_actions, crash_actions;
static bool backed_up[2]{};
static ui::Page wanted = ui::Page::play;                   // the page to turn to after a command
static bool turn = false;
static void go(ui::Page p) { wanted = p; turn = true; }

struct As {                                                // the other version, for a moment
    const Target* before = target;
    explicit As(const Target& t) { target = &t; }
    ~As() { target = before; }
};
static int index_of(const Target* t) { return t == &targets[1] ? 1 : 0; }
static void row(ui::List& l, Actions& a, ui::Row r, std::vector<Action> f) { l.rows.push_back(std::move(r)); a.push_back(std::move(f)); }
static std::wstring size_text(uint64_t bytes) {
    wchar_t t[32]; const double mb = bytes / 1048576.0;
    if (mb >= 1000) swprintf(t, 32, L"%.*f GB", mb >= 102400 ? 0 : 1, mb / 1024); else swprintf(t, 32, L"%.*f MB", mb < 10 ? 1 : 0, std::max(.1, mb));
    return t;
}
static bool engine_here(const Target& t) { std::error_code e; return fs::is_regular_file(install/t.engine, e) || fs::is_regular_file(install/L"runtime"/t.engine, e); }
// Installed data and executable are in place. Looks only: Play checks the contents.
static bool data_here(const Target& t) {
    As as(t); std::error_code e;
    const auto elf = target_data()/L"input/EMAIN.ELF";
    return !installation_in(target_data()/L"gamedata/dev_hdd0/game/BCUS98114").empty() && fs::file_size(elf, e) == t.bytes && !e;
}
static fs::path saved_disc(const Target& t) {
    if (profile(target_data(t)/L"setup.ini", L"game", L"target") != t.id) return {};
    return profile(target_data(t)/L"setup.ini", L"game", L"directory");
}
static bool disc_here(const fs::path& disc) {
    if (disc.empty()) return false;
    try { game_folder(disc); return true; } catch (const Failure&) {} catch (const std::exception&) {}
    return false;
}
static bool ready(const Target& t) {
    try { const auto disc = saved_disc(t); return engine_here(t) && !disc.empty() && data_here(t) && disc_here(disc) && !(&t == &targets[0] && disc0400::is(game_folder(disc))); }
    catch (...) { return false; }
}

// ---- this PC, and the settings that fit it --------------------------------------------------------
static bool weak_pc = false;
static fs::path settings_file() { return data/L"gt5p_settings.toml"; }
static std::string utf8(const fs::path& p) { return crash_report::narrow(p.wstring(), CP_UTF8); }
static void look_at_pc() {
    model.recommended = Gt5pSettings{};
    uint64_t memory = 0;
    auto pick_adapter = [&](IDXGIAdapter1* a) -> bool {
        DXGI_ADAPTER_DESC1 d{};
        if (FAILED(a->GetDesc1(&d)) || d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) return false;
        model.gpu = d.Description; memory = d.DedicatedVideoMemory;
        model.gpu_maker = d.VendorId == 0x10DE ? 1 : d.VendorId == 0x1002 ? 2 : d.VendorId == 0x8086 ? 3 : 0;
        return true;
    };
    if (Com<IDXGIFactory6> f; SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory6), reinterpret_cast<void**>(f.put())))) {
        Com<IDXGIAdapter1> a;
        for (UINT i = 0; SUCCEEDED(f->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1), reinterpret_cast<void**>(a.put()))); ++i)
            if (pick_adapter(a.p)) break;
    } else if (Com<IDXGIFactory1> f1; SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(f1.put())))) {
        Com<IDXGIAdapter1> a;
        for (UINT i = 0; SUCCEEDED(f1->EnumAdapters1(i, a.put())); ++i)
            if (pick_adapter(a.p)) break;
    }
    // Asking Direct3D whether the graphics are built in takes a moment: once per graphics card.
    const auto ini = home/L"launcher.ini"; const auto forced = env(L"GT5P_WEAK_PC");
    if (forced == L"0" || forced == L"1") weak_pc = forced == L"1";
    else {
        auto known = profile(ini, L"game", L"weak");
        if (known.empty() || profile(ini, L"game", L"gpu") != model.gpu) {
            std::string name; known = gt5p_built_in_graphics(name) ? L"1" : L"0";
            try { atomic_ini(ini, {{L"gpu", model.gpu}, {L"weak", known}}); } catch (const Failure&) {}
        }
        weak_pc = known == L"1";
    }
    for (const wchar_t* brand : {L"NVIDIA ", L"AMD ", L"Intel(R) "}) if (model.gpu.rfind(brand, 0) == 0) model.gpu.erase(0, wcslen(brand));
    DEVMODEW mode{}; mode.dmSize = sizeof mode;
    int lines = 1080;
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode)) {
        model.monitor = std::to_wstring(mode.dmPelsWidth) + L" x " + std::to_wstring(mode.dmPelsHeight); lines = static_cast<int>(mode.dmPelsHeight);
    }
    model.monitor_lines = lines < 1000 ? 720 : lines < 1300 ? 1080 : lines < 2000 ? 1440 : 2160;
    SYSTEM_INFO si{}; GetSystemInfo(&si);
    const uint64_t gb = (memory + (512ull << 20)) >> 30; auto& r = model.recommended;
    if (weak_pc) { gt5p_settings_low_end(r); r.auto_detail = true; }
    else if (gb < 4 || si.dwNumberOfProcessors <= 4) { r.resolution = 720; r.auto_detail = true; }
    else { r.resolution = std::min(model.monitor_lines, gb < 8 || si.dwNumberOfProcessors < 8 ? 1080 : gb < 12 ? 1440 : 2160); r.dlss_mode = 2; }
}
static void load_settings() {
    std::error_code e; bool chosen = false;
    settings_exist = fs::exists(settings_file(), e);
    settings_broken = !gt5p_settings_read(utf8(settings_file()), settings, &chosen) && settings_exist;
    if (!settings_exist) {   // a new player: what suits this PC
        settings.msaa = 2; ui::presets()[0].set(settings, model.recommended, model.monitor_lines);
    } else if (!chosen && !settings_broken && weak_pc) gt5p_settings_low_end(settings);   // what the game's first start would do
}
static void save_settings() {
    std::error_code e;
    // Never lose a file that only has a typing mistake in it.
    if (settings_broken) { fs::copy_file(settings_file(), data/L"gt5p_settings.broken.toml", fs::copy_options::overwrite_existing, e); settings_broken = false; }
    if (!gt5p_settings_save(settings, utf8(settings_file()))) fail(L"The settings could not be saved:\n\n" + settings_file().wstring());
    settings_exist = true;
}

// ---- Mods -----------------------------------------------------------------------------------------
static void mod_errors(const Action& f) {
    try { f(); }
    catch (const Failure& e) { message_box(e.message.c_str(), L"Project Tourline 5 - mods", MB_OK | MB_ICONERROR); }
    catch (const fs::filesystem_error&) { message_box(L"A mod file operation failed. Check free space and folder access. Your installed game data is unchanged.", L"Project Tourline 5 - mods", MB_OK | MB_ICONERROR); }
}
static void add_mod(int v, const fs::path& zip) { As t(targets[v]); const auto name = mods::install(zip); ui::say(name + L" is installed and turned on"); }
static void build_mods(int v) {
    As as(targets[v]); auto& l = model.mods[v]; auto& a = mod_actions[v]; l = {}; a.clear();
    auto& version = model.versions[v]; version.mods = L"No mods";
    if (!mods::enabled()) { row(l, a, {L"Mods are turned off", L"PT5_MODS=0 is set on this PC", L"", L"Mods are turned off", L"Remove the PT5_MODS variable to use them.", {}}, {}); return; }
    const auto installed = mods::list(); const auto active = mods::active_layers(installed); const bool stack = mods::stack_enabled();
    if (!version.ready) { version.mods = L""; if (installed.empty()) { row(l, a, {L"Set up " + std::wstring(targets[v].version) + L" first", L"Mods change the installed game data", L"", L"Not set up yet", L"Mods can be added once this version is ready to play.", {L"Set up"}}, {{[v] { target = &targets[v]; go(ui::Page::setup); }}}); return; } }
    if (!active.empty()) {
        version.mods = mods::layer_name(installed, active[0]);
        if (active.size() > 1) version.mods += L" +" + std::to_wstring(active.size() - 1);
        l.end = std::to_wstring(active.size()) + L" on";
    }
    const std::wstring keep = L"If your save has cars or events from it, keep the mod, or go back to the copy of your save made when it was turned on (backups folder).";
    const auto change = [v](std::vector<mods::Layer> next) { return [v, next] { mod_errors([&] { As t(targets[v]); mods::save_layers(next); }); }; };
    row(l, a, {L"Add a mod", L"From a ZIP file", L"", L"Add a mod", v ? L"Choose the ZIP file you downloaded, for example GT5 Master Mod or Sound Mod for 02.11. A mod made for another version or region is refused. Your game data is not changed."
                                                                    : L"Choose the ZIP file you downloaded. A mod made for another version or region is refused: most mods, such as GT5 Master Mod, are for 02.11. Your game data is not changed.", {L"Choose a file"}},
        {[v] { mod_errors([&] { As t(targets[v]); const auto zip = pick(false, L"Choose a mod ZIP file", L"Mod archive (ZIP)", L"*.zip"); if (!zip.empty()) add_mod(v, zip); }); }});
    const auto add = [&](const mods::Layer& layer) {
        const auto* mod = mods::find_mod(installed, layer.id); if (!mod) return;
        const auto at = std::find(active.begin(), active.end(), layer); const bool on = at != active.end(); const size_t place = at - active.begin();
        ui::Row r; r.label = layer.addon.empty() ? mod->name : mods::addon_label(layer.addon); r.title = r.label; r.on = on;
        r.note = (layer.addon.empty() ? L"Mod" : L"Add-on for " + mod->name) + (on && active.size() > 1 ? place == 0 ? L", loads on top" : L", number " + std::to_wstring(place + 1) : L"");
        r.text = std::wstring(on ? L"Loads when the game starts. " : L"Off. ") + (active.size() > 1 ? L"When two mods change the same file, the upper one wins. " : L"") +
                 L"The first mod you turn on keeps a copy of your save." + (layer.addon.empty() ? L"\n\n" + keep : L"");
        auto next = active; const auto found = std::find(next.begin(), next.end(), layer);
        if (on) next.erase(found);
        else {
            if (!stack) next.clear();
            next.insert(next.begin(), layer);
            if (!layer.addon.empty() && std::find(next.begin(), next.end(), mods::Layer{layer.id, L""}) == next.end()) next.push_back({layer.id, L""});
        }
        r.actions = {on ? L"Turn off" : L"Turn on", L"", L""}; std::vector<Action> f(3);
        if (next.size() > mods::kMaxLayers) f[0] = [] { ui::say(L"At most 8 mods can be on at once. Turn one off first."); }; else f[0] = change(next);
        if (on && stack && active.size() > 1) {
            auto moved = active; const size_t other = place ? place - 1 : 1; std::swap(moved[place], moved[other]);
            r.actions[1] = place ? L"Move up" : L"Move down"; f[1] = change(moved);
        }
        if (layer.addon.empty()) { r.actions[2] = L"Remove"; f[2] = [v, id = layer.id, name = mod->name] { mod_errors([&] { As t(targets[v]); mods::remove(id); ui::say(name + L" was removed"); }); }; }
        row(l, a, std::move(r), std::move(f));
    };
    for (const auto& layer : active) add(layer);
    for (const auto& mod : installed) {
        std::vector<mods::Layer> all{{mod.id, L""}}; for (const auto& addon : mod.addons) all.push_back({mod.id, addon});
        for (const auto& layer : all) if (std::find(active.begin(), active.end(), layer) == active.end()) add(layer);
    }
    if (active.size() > 1) row(l, a, {L"Turn all mods off", L"Start the unmodded game", L"", L"Turn all mods off", L"They stay installed.", {L"Turn all off"}}, {change({})});
}

// ---- Saves ----------------------------------------------------------------------------------------
static void build_saves(int v) {
    auto& l = model.saves[v]; auto& a = save_actions[v]; l = {}; a.clear();
    const auto& t = targets[v];
    const auto all = save_backups::list(t);
    bool newest_is_current = false;
    if (!all.empty()) try { newest_is_current = save_backups::same(save_backups::current_files(t), save_backups::snapshot_files(all[0].path)); } catch (...) {}
    if (all.empty()) row(l, a, {L"No copies yet", L"One is made when you start the game after your save has changed", L"", L"Your saves", save_backups::keep() ? L"The newest 10 copies are kept, and one a day for a week." : L"Copies are turned off (PT5_SAVE_BACKUPS=0).", {}}, {});
    for (size_t i = 0; i < all.size() && i < 40; ++i) {
        const auto& s = all[i]; const auto when = save_backups::when(s); const bool now = !i && newest_is_current;
        row(l, a, {when, now ? L"The save you have now" : s.complete ? L"" : L"Incomplete: the game was stopped while saving", size_text(s.bytes), when,
                   L"Your garage, credits and progress go back to this time. The save you have now is kept as a copy first, so you can undo this.", {L"Restore this save"}},
            {[s, when] { ui::Question q; q.head = L"Restore a save"; q.title = L"Go back to " + when + L"?"; q.text = L"The save you have now is kept as a copy first, so you can undo this.";
                q.choices = {{1, L"Restore this save"}, {2, L"Cancel"}}; q.cancel = 2;
                if (ui::ask(q).id != 1) return;
                save_backups::restore(s); ui::say(L"Restored the save of " + when); }});
    }
    l.end = all.empty() ? L"" : std::to_wstring(all.size()) + (all.size() == 1 ? L" copy" : L" copies");
    if (v == 1 && model.versions[1].ready && !users_with_104_save().empty())
        row(l, a, {L"Copy my 01.04 save here", L"Your garage, credits and progress continue in 02.11", L"", L"Copy my 01.04 save here",
                   L"Your 01.04 save is not changed, and the save 02.11 has now is moved to the backups folder. After that the two versions progress separately. Do not copy a 02.11 save back to 01.04.", {L"Copy it"}}, {[] { copy_104_save_command(); }});
}

// ---- System ---------------------------------------------------------------------------------------
static void setup_for(const Target& t, bool again);
static bool update_known = false;
static void look_for_update() {
    update_check::collect(home);
    const auto info = update_check::load(home); const auto tag = crash_report::narrow(info.latest, CP_UTF8);
    update_known = update_check::newer(tag) && env(L"RL_SESSION").empty() && env(L"PT5_UPDATE_CHECK") != L"0";
    model.update = update_known && !info.off && info.skip != info.latest && !(info.remind > update_check::now() && info.remind - update_check::now() <= 3 * 86400)
        ? crash_report::widen(update_check::number(tag)) + L" is out" : L"";
}
static void move_storage(const fs::path& to) {
    const auto before = data; relocate(to, home);
    if (data != before) reopen_data_lock(*data_lock);
    link_storage(home); storage_new = false;
}
static void shortcut(const wchar_t* name, const wchar_t* arguments, const wchar_t* about) {
    PWSTR desktop = nullptr; fs::path file;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop)) && desktop) file = fs::path(desktop)/(std::wstring(name) + L".lnk");
    CoTaskMemFree(desktop);
    Com<IShellLinkW> link; Com<IPersistFile> store; const auto exe = install/L"tourline5.exe";
    if (file.empty() || FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))) || FAILED(link->SetPath(exe.c_str())) ||
        FAILED(link->SetArguments(arguments)) || FAILED(link->SetWorkingDirectory(install.c_str())) || FAILED(link->SetDescription(about)) ||
        FAILED(link->SetIconLocation(exe.c_str(), 0)) || FAILED(link->QueryInterface(IID_PPV_ARGS(store.put()))) || FAILED(store->Save(file.c_str(), TRUE)))
        fail(L"The shortcut could not be made on your desktop.");
    ui::say(L"The shortcut is on your desktop");
}
static void open_folder(const fs::path& p) {
    std::error_code e; fs::create_directories(p, e);
    if (!open_outside(p.wstring())) fail(L"Explorer could not open " + p.wstring());
}
static void manual_report(bool github) {
    crash_report::Analysis a; a.kind = crash_report::Kind::manual; a.what = "(a few words about it)"; a.milestone = "reported from the launcher";
    show_report(save_report(a), github);
}
static void build_system() {
    auto& l = model.system; auto& a = system_actions; l = {}; a.clear();
    l.head = L"This PC"; l.end = L"Version " + model.version;
    for (int i = 0; i < 2; ++i) {
        const auto& t = targets[i == 0 ? index_of(target) : !index_of(target)]; const int v = index_of(&t);
        if (!engine_here(t)) continue;
        const bool ok = model.versions[v].ready; const auto disc = saved_disc(t);
        ui::Row r{L"Game files " + std::wstring(t.version), ok || !disc.empty() ? disc.wstring() : v ? L"For mods such as GT5 Master Mod" : L"Everything it needs is on your disc", ok ? L"Ready" : disc.empty() ? L"Not set up" : L"Needs a look"};
        r.title = L"Game files " + std::wstring(t.version);
        r.text = ok ? L"Checking reads every file of your disc copy and compares it with the retail disc: about 20 GB. Damaged or missing files cause freezes and crashes. Nothing on it is changed."
                    : L"Each version keeps its own game data and saves. What you have now is not changed.";
        if (ok) { r.actions = {L"Check files", L"Set up again"};
            row(l, a, std::move(r), {[&t] { As as(t); validate_setup(); check_disc(game_folder(saved_disc(t)), DiscCheck::verify); }, [&t] { setup_for(t, true); }});
        } else { r.actions = {L"Set up"}; row(l, a, std::move(r), {[&t] { setup_for(t, false); }}); }
    }
    std::error_code e; const auto space = fs::space(data, e);
    ui::Row store{L"Storage", data.wstring(), e ? L"" : size_text(space.available) + L" free", L"Storage", L"Saves, settings, shaders, mods and the installed game data. Moving copies everything to the new folder and keeps the old one as a backup.", {L"Open"}};
    std::vector<Action> f{[] { open_folder(data); }};
    if (!fixed_storage) { store.actions.push_back(L"Move"); f.push_back([] { const auto to = pick(true, L"Choose an empty folder for Project Tourline 5 storage, on any drive"); if (to.empty()) return; move_storage(to); load_settings(); ui::settings(settings); ui::say(L"Storage is now " + data.wstring()); }); }
    row(l, a, std::move(store), std::move(f));
    const auto info = update_check::load(home); const auto latest = crash_report::widen(update_check::number(crash_report::narrow(info.latest, CP_UTF8)));
    if (env(L"RL_SESSION").empty() && env(L"PT5_UPDATE_CHECK") != L"0") {
        const bool can = self_update::obstacle().empty();
        ui::Row r{L"Updates", info.off ? L"Not checked by itself" : info.automatic && can ? L"Checked once a day. Installed by itself." : L"Checked once a day. Nothing is installed by itself.", update_known ? latest + L" is out" : L"", L"Updates",
                  update_known ? L"You have version " PT5_WIDE_VERSION L"." : L"Asks GitHub for the newest version number.", {update_known ? L"See what is new" : L"Check now"}};
        std::vector<Action> g{update_known ? Action([] { update_check::notice(home); }) : Action([] { update_check::command(home); })};
        r.actions.push_back(info.off ? L"Check every day" : L"Stop checking");
        g.push_back([off = info.off] { auto i = update_check::load(home); i.off = !off; update_check::save(home, i); });
        if (can && !info.off) {
            r.text += L" It can also update by itself: a new version is put in place at the next start of the launcher. Your saves, settings and game data are not touched.";
            r.actions.push_back(info.automatic ? L"Ask me first" : L"Update by itself");
            g.push_back([on = !info.automatic] { auto i = update_check::load(home); i.automatic = on; i.failed = 0; update_check::save(home, i); });
        }
        row(l, a, std::move(r), std::move(g));
    }
    row(l, a, {L"Shaders", settings.disc_shaders == 2 ? L"Built again at the next start" : L"Built once from your disc, before the first start", L"", L"Shaders", L"Building them again helps after a graphics driver problem. It takes a few minutes at the next start.", {settings.disc_shaders == 2 ? L"Leave them" : L"Build again"}},
        {[] { settings.disc_shaders = settings.disc_shaders == 2 ? 1 : 2; save_settings(); ui::settings(settings); }});
    if (!pt5_appimage_active())
        row(l, a, {L"Desktop shortcut", L"", L"", L"Desktop shortcut", L"One starts the game right away, the other always opens this window.", {L"Play the game", L"Open the launcher"}},
            {[] { shortcut(L"Gran Turismo 5", L"--play", L"Start Gran Turismo 5"); }, [] { shortcut(L"Project Tourline 5", L"--launcher", L"Open the Project Tourline 5 launcher"); }});
    if (crash_report::enabled())
        row(l, a, {L"Report a problem", L"", L"", L"Report a problem", report_privacy, {L"Report on GitHub", L"Save a report", L"Open the logs"}}, {[] { manual_report(true); }, [] { manual_report(false); }, [] { open_folder(data/L"logs"); }});
    else row(l, a, {L"Logs", L"", L"", L"Logs", L"What the game and the launcher wrote during the last start.", {L"Open the logs"}}, {[] { open_folder(data/L"logs"); }});
}

// ---- Setup: only the steps that are missing -----------------------------------------------------------
enum class Way { none, disc, own_rpcs3, packages, import };
static struct Setup { bool again = false; fs::path disc, folder; Way way = Way::none; fs::path storage; std::wstring damage; } setup;   // damage: what choose_disc found
static void setup_for(const Target& t, bool again) { target = &t; setup = {}; setup.again = again; go(ui::Page::setup); }
static size_t packages_wanted(const fs::path& disc, bool* own) {   // how many update packages the player gives; own: the disc's update is 02.11
    size_t first = 0; *own = false;
    try { const auto game = game_folder(disc); if (disc0400::is(game)) { first = disc0400::covered(disc0400::bundled(game, false)); *own = first == std::size(update_packages); } } catch (...) {}
    return std::size(update_packages) - first;
}
static bool setup_has_data() { return !setup.again && data_here(*target); }

// What can be seen in a second is looked at as soon as a folder is chosen, not after the whole disc was read.
// PT5_SETUP_CHECKS=0: only when "Set up" is pressed, as before 0.8.9.
static bool checks() { return env(L"PT5_SETUP_CHECKS") != L"0"; }
static Failure problem_of(const Action& f) {   // an empty message: none
    try { f(); return {}; }
    catch (const Failure& e) { return {e.message, true, e.label.empty() ? L"Has a problem" : e.label}; }
    catch (const std::exception&) { return {L"This folder could not be read.", true, L"Not readable"}; }
}
static void choose_disc(const fs::path& p) {
    setup.disc = p; setup.damage.clear();
    fs::path game;
    if (!checks() || !disc_check::enabled() || !problem_of([&] { game = game_folder(p); }).message.empty()) return;   // build_setup says what is wrong
    CopyState state;
    with_progress(L"Looking at your disc", L"Comparing file sizes and a few samples with the retail disc. Your files are only read.", state, [&] {
        const bool split = !fs::is_regular_file(game/L"USRDIR/GT.VOL"), image = !disc_iso::image_of(game).empty();   // in parts: setup joins and checks them
        if (disc0400::is(game)) {
            if (!split && !disc0400::volume_header_ok(game/L"USRDIR/GT.VOL")) setup.damage = L"USRDIR\\GT.VOL is damaged: it does not start like a Gran Turismo 5 volume.\n";
            return;
        }
        disc_check::volume_override() = fs::path{};
        auto found = disc_check::screen(game, data/L"disc-check.ini");
        if (split) std::erase_if(found.problems, [](const auto& f) { return f.path == L"USRDIR/GT.VOL"; });
        setup.damage = disc_check::describe(found, 4);
        if (disc_check::same_size_different_bytes(found) && !image) setup.damage += L"\nFiles taken from an encrypted disc image look like this. Extract them from a decrypted image, or dump the disc again.";
    });
}
// The folder or RPCS3 the player chose for the game data.
static Failure look_at_data(size_t packages) {
    const auto& p = setup.folder;
    if (!checks() || p.empty()) return {};
    if (setup.way == Way::import) return problem_of([&] { installed_folder(p); });
    if (setup.way == Way::own_rpcs3) return problem_of([&] { rpcs3_installation(p, false); });
    if (setup.way != Way::packages || env(L"PT5_UPDATE_SCAN") == L"0") return {};
    if (env(L"PT5_UPDATES_INSTALLED") != L"0" && !installation_in(p).empty()) return {};
    const size_t count = std::size(update_packages), first = count - packages;
    auto scan = scan_packages(p, first); std::wstring missing; size_t found = 0;
    for (size_t i = first; i < count; ++i) {
        const auto at = std::find_if(scan.files.begin(), scan.files.end(), [&](const fs::path& f) { std::error_code e; return fs::file_size(f, e) == update_packages[i].bytes; });
        if (at != scan.files.end()) { scan.files.erase(at); ++found; } else missing += (missing.empty() ? L"" : L", ") + std::wstring(update_packages[i].version);
    }
    if (missing.empty()) return {};
    std::wstring text = (found ? L"Not in this folder yet: " + missing + L"." : L"There are no update packages for the US disc (BCUS98114) in this folder.") +
        L"\n\nSetup needs all " + std::to_wstring(packages) + L", up to 02.11, together in one folder. It also looks up to three folders deeper, and the file names do not matter.";
    for (const auto& d : scan.damaged) text += L"\n\nWrong size, perhaps an unfinished download: " + d;
    return {text, true, std::to_wstring(found) + L" of " + std::to_wstring(packages)};
}
// The disc's own update is needed, unless a finished installation brings everything.
static bool needs_disc_package() {
    if (setup.way == Way::import || setup.way == Way::none) return false;
    if (setup.way == Way::packages) return installation_in(setup.folder).empty();
    fs::path there; if (setup.way == Way::own_rpcs3) problem_of([&] { there = rpcs3_installation(setup.folder, false); });
    return there.empty();
}
// The program that runs this version: there and complete. Read once; a damaged one is named before anything else.
static Failure engine_problem() {
    static std::wstring good[2]; const auto& t = *target;
    std::error_code e; const auto file = fs::is_regular_file(install/t.engine, e) ? install/t.engine : install/L"runtime"/t.engine;
    auto& known = good[index_of(target)]; const auto id = disc_check::identity(file);
    if (!id.empty() && id == known) return {};
    const auto problem = problem_of([] { validate_engine(); });
    if (problem.message.empty()) known = id;
    return problem;
}
// The first start builds the shaders from the disc (src/gt5p_disc_shaders.cpp keeps when it is done).
static bool shaders_to_build(const Target& t) {
    if (settings.disc_shaders == 0 || env(L"GT5P_DISC_SHADERS") == L"0") return false;
    const auto cache = env(L"RSX_SHADER_CACHE").empty() ? target_data(t)/L"shadercache" : fs::path(env(L"RSX_SHADER_CACHE"));
    for (const wchar_t* name : &t == &targets[0] ? std::vector<const wchar_t*>{L"disc-shaders-v1.txt"} : std::vector<const wchar_t*>{L"disc-shaders-211-v1.txt", L"disc-shaders-211-update-v1.txt"}) {
        std::ifstream f(cache/name); std::string l;
        while (std::getline(f, l)) if (l.rfind("done=1", 0) == 0) return false;
    }
    return true;
}
static void run_setup();
static void build_setup() {
    auto& l = model.setup; auto& a = setup_actions; l = {}; a.clear(); model.setup_button.clear(); model.setup_note.clear(); model.setup_text.clear();
    if (setup.disc.empty()) for (const Target* t : {target, &targets[0], &targets[1]}) if (const auto d = saved_disc(*t); setup.disc.empty() && !d.empty()) setup.disc = d;
    fs::path game; Failure problem = setup.disc.empty() ? Failure{} : problem_of([&] { game = game_folder(setup.disc); });
    const bool xl = !game.empty() && disc0400::is(game);
    if (xl && target == &targets[0] && engine_here(targets[1])) target = &targets[1];
    const int v = index_of(target); const std::wstring version = target->version; const bool has = setup_has_data(), look = checks() && (setup.again || !ready(*target)); bool own = false;
    const Target* other = &targets[!v];
    model.setup_back = model.versions[0].ready || model.versions[1].ready;
    l.head = has ? L"One step is missing" : L"Set up Gran Turismo 5"; l.end = L"Version " + model.version;
    if (const auto broken = look ? engine_problem() : Failure{}; !broken.message.empty()) {   // nothing below would work
        l.head = L"A file is missing"; if (broken.label == L"Damaged") l.head = L"A file is damaged";
        row(l, a, {target->engine, L"The program that runs GT5 " + version, broken.label, L"Extract the ZIP again", broken.message, {L"Open the folder", L"Open the download page"}},
            {[] { open_folder(install); }, [] { open_outside(PT5_RELEASES_URL); }});
        if (engine_here(*other) && !xl) row(l, a, {L"Version", L"The other version is here", version, L"Version " + version, L"", {L"Choose " + std::wstring(other->version)}}, {[other] { target = other; setup.way = Way::none; setup.folder.clear(); }});
        return;
    }
    if (xl && !v) problem = {L"This is the XL Edition (disc version 04.00). It has no 01.04 on it and is set up as 02.11, and that version is not in this folder.\n\nExtract the whole ZIP again, or choose a disc copy of version 02.00.", true, L"Wrong disc"};
    const size_t packages = v ? packages_wanted(setup.disc, &own) : 0;
    if (!has && setup.way == Way::none && (!v || own)) setup.way = Way::disc;
    if (!v && !managed_rpcs3_enabled() && setup.way == Way::disc) setup.way = Way::none;
    if (look && !has && !game.empty() && problem.message.empty() && needs_disc_package()) problem = problem_of([&] { if (xl) disc0400::bundled(game, false); else disc_package(game, false); });
    int missing = 0;
    const bool disc = !setup.disc.empty() && problem.message.empty();
    if (!disc) ++missing;
    row(l, a, {L"Your disc", setup.disc.empty() ? L"The folder of your own copy, or its decrypted .iso" : setup.disc.wstring(), setup.disc.empty() ? L"Choose" : !disc ? problem.label : setup.damage.empty() ? L"Ready" : L"Has a problem", L"Your disc",
               !problem.message.empty() ? problem.message : !setup.damage.empty() ? L"This copy does not match the retail disc:\n\n" + setup.damage + L"\nYou can go on with it, but the game may freeze or crash."
               : L"The US disc of Gran Turismo 5 (BCUS98114): a folder with its files, or a disc image (.iso) that is already decrypted. An encrypted image does not work.\n\nIt stays where it is and nothing in it is changed; keep it, the game reads from it.", {L"Choose the folder", disc_iso::enabled() ? L"Choose an ISO" : L""}},
        {[] { const auto p = pick(true, L"Select your extracted Gran Turismo 5 disc or PS3_GAME folder", L"", L"", disc_iso::named(setup.disc) ? setup.disc.parent_path() : setup.disc); if (!p.empty()) choose_disc(p); },
         [] { const auto p = pick(false, L"Select your decrypted Gran Turismo 5 disc image", L"Decrypted disc image", L"*.iso", disc_iso::named(setup.disc) ? setup.disc.parent_path() : setup.disc); if (!p.empty()) choose_disc(p); }});
    if (!has) {
        if (xl) row(l, a, {L"Version", L"The only one for your disc", version, L"Version " + version, L"Your disc is the XL Edition (disc version 04.00). It has no 01.04 on it, so it is set up as 02.11.", {}}, {});
        else if (engine_here(*other))
            row(l, a, {L"Version", v ? L"For mods such as GT5 Master Mod" : L"Everything it needs is on your disc", version, L"Version " + version, L"Each version keeps its own game data and saves, and you can set up the other one later.\n\n01.04 comes from your disc alone. 02.11 also needs its official update packages, or a finished installation.",
                       {L"Choose " + std::wstring(other->version)}}, {[other] { target = other; setup.way = Way::none; setup.folder.clear(); }});
        ui::Row r; std::vector<Action> f; r.label = L"Game data"; r.title = L"Game data";
        const Action import = [version] { const auto p = pick(true, (L"Select your installed GT5 " + version + L" data or its RPCS3 folder").c_str()); if (!p.empty()) { setup.folder = p; setup.way = Way::import; } };
        const Action disc_way = [] { setup.way = Way::disc; setup.folder.clear(); };
        if (!v) {
            r.text = L"The update is on your disc already. Setup downloads the official RPCS3 (37 MB) only to unpack it, and removes it afterwards. You can also use your own RPCS3, or a finished 01.04 installation.";
            r.actions = {L"Use an installation", L"Use my RPCS3"};
            f = {import, [] { const auto p = pick(false, L"Select your installed RPCS3", L"RPCS3 executable", L"rpcs3.exe"); if (!p.empty()) { setup.folder = p; setup.way = Way::own_rpcs3; } }};
        } else {
            r.text = own ? L"The update on your disc is 02.11 already. Setup downloads the official RPCS3 (37 MB) only to unpack it, and removes it afterwards."
                         : L"Put your " + std::to_wstring(packages) + L" official BCUS98114 update packages (up to 02.11) in one folder and choose it. The file names do not matter. No game files are downloaded.\n\nOr choose a finished 02.11 installation, for example from RPCS3.";
            r.actions = {own ? L"" : L"Choose the updates", L"Use an installation"};
            f = {[packages] { const auto p = pick(true, (L"Select the folder with your " + std::to_wstring(packages) + L" GT5 BCUS98114 update packages (any file names)").c_str()); if (!p.empty()) { setup.folder = p; setup.way = Way::packages; } }, import};
        }
        if (setup.way != Way::disc && (!v || own)) { r.actions.push_back(L"Use my disc"); f.push_back(disc_way); }
        const Failure data_problem = look_at_data(packages);
        r.note = setup.way == Way::disc ? L"Made from your disc" : setup.folder.empty() ? L"Update packages, or a finished installation" : setup.folder.wstring();
        r.value = setup.way == Way::none ? L"Choose" : data_problem.message.empty() ? L"Ready" : data_problem.label;
        if (!data_problem.message.empty()) r.text = data_problem.message;
        if (setup.way == Way::none || !data_problem.message.empty()) ++missing;
        row(l, a, std::move(r), std::move(f));
    }
    // Space: the unpacked update twice (setup's own copy and yours) and RPCS3.
    const auto store = setup.storage.empty() ? data : setup.storage; const uint64_t have = free_at(store);
    const uint64_t need = has || setup.way == Way::import ? 256ull << 20 : 2ull * (v ? update_packages[std::size(update_packages) - 1].installed_bytes : PT5_DISC_PKG_INSTALLED_BYTES) + (512ull << 20);
    const bool tight = look && have < need;
    if ((storage_new && !fixed_storage) || tight) {
        if (tight) ++missing;
        ui::Row r{L"Storage", store.wstring(), size_text(have) + L" free", L"Storage", tight ? L"Setup needs about " + size_text(need) + L" of free space here, and there are " + size_text(have) + L". Free some space, or choose a folder on another drive."
            : L"Saves, settings, shaders and the installed game data go here. An external SSD is fine.", {}};
        std::vector<Action> f;
        if (!fixed_storage) { r.actions = {L"Choose another folder"};
            f = {[] { const auto p = pick(true, L"Choose an empty folder for Project Tourline 5 storage, on any drive"); if (!p.empty()) setup.storage = checks() ? storage_target(p, home) : p; }}; }
        row(l, a, std::move(r), std::move(f));
    }
    if (!settings_exist) {
        const int n = ui::preset_of(settings, model.recommended, model.monitor_lines); const auto& p = ui::presets()[std::max(0, n)];
        row(l, a, {L"Picture", L"You can change it later", p.name, p.name, *p.text ? p.text : model.gpu.empty() ? std::wstring(L"Chosen for your PC.") : L"Chosen for your " + model.gpu + (model.monitor.empty() ? L"." : L" and " + model.monitor + L" monitor."), {L"Next choice"}},
            {[n] { ui::presets()[(n + 1) % ui::presets().size()].set(settings, model.recommended, model.monitor_lines); ui::settings(settings); }});
    }
    if (missing > 1) l.head = L"Set up Gran Turismo 5";
    if (missing) { l.end = missing == 1 ? L"1 step left" : std::to_wstring(missing) + L" steps left"; return; }
    const bool shaders = shaders_to_build(*target);
    model.setup_button = has ? L"Continue" : L"Set up";
    model.setup_note = has ? L"Your game data is in place already" : v ? L"Takes a while and needs about 8.3 GB of space" : L"Takes a few minutes, longer from a hard drive";
    if (!setup.damage.empty()) model.setup_note = L"Your disc copy has a problem: the game may freeze or crash";
    model.setup_text = std::wstring(has ? L"Your disc folder is only read." : L"Setup reads your whole disc copy once and unpacks the game's update. Your disc folder is only read, and you can stop at any time.") +
        (shaders ? L"\n\nThe first start then builds the game's shaders from your disc. That takes about 10 minutes, longer on an older processor or with ray tracing, and happens once. You can play before it is done, but the game stutters until then." : L"");
    a.push_back({run_setup});
}
// The steps of the setup that is about to run, for one bar over all of them (storage.h).
static void plan_steps() {
    steps = {};
    if (env(L"PT5_SETUP_STEPS") == L"0") return;
    const int v = index_of(target); const bool has = setup_has_data(), import = setup.way == Way::import;
    double read = 0; try { const auto game = game_folder(setup.disc); if (disc_check::enabled() && !disc0400::is(game)) read = disc_check::pending(game, data/L"disc-check.ini") / 400e6; } catch (...) {}
    steps.parts.push_back({Stage::check, L"Checking your disc", 1 + read + (setup.way == Way::packages ? 10 : 0)});
    if (!has) {
        bool elf = false; std::error_code e;
        if (import) problem_of([&] { const auto game = installed_folder(setup.folder); for (const wchar_t* n : {L"EBOOT.elf", L"EMAIN.ELF"}) elf = elf || fs::is_regular_file(game/L"USRDIR"/n, e); });
        const bool tools = setup.way != Way::own_rpcs3 && !elf;
        if (tools) steps.parts.push_back({Stage::tools, L"Getting the unpacking tool", 10});
        if (!import) steps.parts.push_back({Stage::install, L"Installing the game's update", v ? 150. : 10.});
        steps.parts.push_back({Stage::copy, L"Copying the game data", v || import ? 15. : 5.});
    }
    steps.parts.push_back({Stage::finish, L"Finishing", volmap::enabled() ? 20. : 1.});
}
static bool setup_done = false;
static void run_setup() {
    struct Shown { ~Shown() { working.clear(); steps = {}; ui::progress_end(); } } shown;
    setup_thread = GetCurrentThreadId(); plan_steps();
    working = L"Setting up Gran Turismo 5"; show_step("Checking your folders", true);
    if (!setup.storage.empty()) { move_storage(setup.storage); setup.storage.clear(); }   // refused: it stays chosen, and nothing goes elsewhere
    const Target* wanted_version = target;
    try {
        validate_engine();
        if (setup_has_data()) {   // for example the disc folder was moved: nothing to install
            const auto disc = game_folder(setup.disc);
            check_disc(disc, DiscCheck::setup);
            atomic_ini(target_data()/L"setup.ini", {{L"directory", disc_iso::stored(disc)}, {L"target", target->id}});
            try { validate_setup(); } catch (const Failure&) { setup.again = true; throw; }   // offer the whole setup next
        } else {
            struct Packages { ~Packages() { package_folder.clear(); } } packages;
            if (setup.way == Way::packages) package_folder = setup.folder;
            configure(setup.disc, setup.way == Way::import ? setup.folder : fs::path{}, setup.way == Way::own_rpcs3 ? setup.folder : fs::path{}, setup.way == Way::disc);
            validate_setup();
        }
    } catch (...) { target = wanted_version; throw; }
    atomic_ini(data/L"selection.ini", {{L"target", target->id}});
    steps.begin(Stage::finish); show_step("Finishing", false);
    link_installed_data(game_folder(saved_disc(*target)));   // once, about 20 s; the first Play would wait for it
    if (!settings_exist) save_settings();
    storage_new = false; setup = {}; setup_done = true;
    go(ui::Page::play); ui::say(L"Gran Turismo 5 is ready");
}

// A mod's ZIP, or the disc folder while it is being set up.
static void dropped(const fs::path& p, int v) {
    std::error_code e; auto kind = p.extension().wstring(); for (auto& c : kind) c = static_cast<wchar_t>(towlower(c));
    if (model.versions[v].ready && mods::enabled() && kind == L".zip") { go(ui::Page::mods); mod_errors([&] { add_mod(v, p); }); }
    else if ((fs::is_directory(p, e) || (kind == L".iso" && disc_iso::enabled())) && wanted == ui::Page::setup) choose_disc(p);
    else ui::say(kind == L".zip" ? L"Set up the game first, then add mods" : kind == L".iso" ? L"Your disc is set up already. System > Game files changes it" : L"Drop a mod's ZIP file here");
}

// ---- After a crash ----------------------------------------------------------------------------------
static Stop& stopped = last_stop;                          // what play() saw
static int start_choice = 0;                               // 1: start the game, 2: in safe mode
static void build_crash(DWORD code) {
    auto& l = model.crash; auto& a = crash_actions; l = {}; a.clear();
    if (!last_stop_known) { stopped = {}; stopped.heading = L"Gran Turismo 5 stopped"; stopped.body = L"The game exited with code " + std::to_wstring(code) + L"."; }
    const auto& s = stopped; l.head = L"What now?"; const bool rl = !env(L"RL_SESSION").empty();
    const std::wstring saves = L"\n\nYour save was copied before the game started.";
    row(l, a, {L"Start in safe mode", L"Without mods, ray tracing, upscaling or Frame Generation, this time only", L"", s.heading, s.body + (backed_up[index_of(target)] ? saves : L"") + L"\n\nIf safe mode works, turn things back on one at a time.", {L"Start"}}, {[] { start_choice = 2; }});
    row(l, a, {L"Start normally", L"Your settings and mods stay as they are", L"", s.heading, s.body + (backed_up[index_of(target)] ? saves : L""), {L"Start"}}, {[] { start_choice = 1; }});
    if (last_stop_known && s.reports) {
        row(l, a, {L"Report this on GitHub", L"Saves the report and opens a new GitHub issue (needs an account)", L"", s.heading, s.body + L"\n\n" + report_privacy, {L"Report on GitHub"}}, {[] { show_report(save_report(stopped.a), true); ui::say(L"Attach the report file to the issue"); }});
        row(l, a, {L"Save the report only", L"Shows it in Explorer, to share another way", L"", s.heading, s.body + L"\n\n" + report_privacy, {L"Save the report"}}, {[] { show_report(save_report(stopped.a), false); ui::say(L"The report is saved"); }});
        if (s.graphics) row(l, a, {L"Save the report and start again", L"Keeps the logs of this run, which the next one replaces", L"", s.heading, s.body, {L"Save and start"}}, {[] { save_report(stopped.a); start_choice = 1; }});
    } else row(l, a, {L"Open the logs", L"", L"", s.heading, s.body + L"\n\nThe game's logs are in " + (data/L"logs").wstring(), {L"Open the logs"}}, {[] { open_folder(data/L"logs"); }});
    row(l, a, {rl ? L"Close" : L"Back to the launcher", L"", L"", s.heading, s.body, {rl ? L"Close" : L"Go back"}}, {[rl] { if (rl) start_choice = -1; else go(ui::Page::play); }});
}

// ---- the window -------------------------------------------------------------------------------------
static bool after_crash = false;
static void build(DWORD crash_code = 0) {
    struct Words { Words() { for_window = true; } ~Words() { for_window = false; } } words;
    model.version = PT5_WIDE_VERSION; model.selected = index_of(target);
    for (int v = 0; v < 2; ++v) {
        auto& x = model.versions[v]; x.ready = ready(targets[v]);
        x.status = !x.ready ? (engine_here(targets[v]) ? L"Not set up yet" : L"This version is not in your download") : backed_up[v] ? L"Ready. Your save is backed up." : L"Ready";
        if (x.ready && !backed_up[v] && shaders_to_build(targets[v])) x.status = L"Ready. The first start builds the shaders: about 10 minutes, once.";
    }
    for (int v = 0; v < 2; ++v) { build_mods(v); build_saves(v); }
    look_for_update(); build_system(); build_setup(); model.selected = index_of(target);
    if (after_crash) build_crash(crash_code);
}
static std::wstring pictures_folder() {
    if (const auto p = env(L"GT5P_PICTURE_DIR"); !p.empty()) return p;
    PWSTR p = nullptr; std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &p)) && p) r = (fs::path(p)/L"Tourline 5").wstring();
    CoTaskMemFree(p); return r;
}
static std::wstring sdl_file() {
    if (env(L"PT5_LAUNCHER_SDL") == L"0") return {};
    for (const auto& p : {install/L"SDL2.dll", install/L"runtime/SDL2.dll"}) { std::error_code e; if (fs::is_regular_file(p, e)) return p.wstring(); }
    return {};
}
enum class End { play, quit, no_window };
// Opens the window if it is not open yet, and stays until the player starts the game or closes it.
// play_after_setup: started by a shortcut or RecompLauncher; setup is all that was in the way.
static End run(ui::Page page, DWORD crash_code, bool play_after_setup, bool* safe) {
    start_choice = 0; setup_done = false; *safe = false; model.crash = {}; after_crash = page == ui::Page::crash;
    if (!ui::is_open()) { look_at_pc(); load_settings(); }
    options = {(install/L"assets").wstring(), sdl_file(), pictures_folder()};
    if (!engine_here(*target) && engine_here(targets[!index_of(target)])) target = &targets[!index_of(target)];
    if (!ready(*target)) {   // the other version may be fine
        const Target& other = targets[!index_of(target)];
        if (page == ui::Page::play && ready(other)) target = &other; else if (page == ui::Page::play) page = ui::Page::setup;
    }
    build(crash_code);
    if (!ui::open(page, model, settings, options)) return End::no_window;
    ui::settings(settings); ui::starting(L"", L""); ui::show(page);
    if (page != ui::Page::crash) for (int v = 0; v < 2; ++v) if (model.versions[v].ready) { As as(targets[v]); backed_up[v] = save_backups::before_play(); }
    build(crash_code); ui::set(model);
    if (!self_update::news.empty()) ui::say(std::exchange(self_update::news, {}));
    for (;;) {
        const bool checking = update_check::pending != nullptr;
        auto c = ui::wait(checking ? 500 : INFINITE);
        turn = false;
        const auto guarded = [&](const Action& f) {
            try { f(); }
            catch (const Cancelled&) {} catch (const DiscRefused&) {}
            catch (const Failure& e) { report(e.message, e.mine); }
            catch (const std::exception&) { report(L"A file operation failed. Check free space and folder access. Your original game files are unchanged."); }
        };
        switch (c.what) {
        case ui::Do::none:
            if (!update_check::pending->done) continue;
            break;
        case ui::Do::quit: return End::quit;
        case ui::Do::play:
            if (ready(*target)) { if (!settings_exist) guarded([] { save_settings(); }); return End::play; }
            setup = {}; go(ui::Page::setup); break;
        case ui::Do::version:
            target = &targets[c.version]; setup = {};
            if (ready(*target)) guarded([] { atomic_ini(data/L"selection.ini", {{L"target", target->id}}); });
            break;
        case ui::Do::settings: settings = c.settings; guarded([] { save_settings(); }); continue;
        case ui::Do::drop: if (c.page == ui::Page::crash) break; wanted = c.page; guarded([&] { dropped(c.path, c.version); }); break;
        case ui::Do::update_page: guarded([] { update_check::notice(home); }); break;
        case ui::Do::act: {
            const Actions& all = c.page == ui::Page::mods ? mod_actions[c.version] : c.page == ui::Page::saves ? save_actions[c.version] : c.page == ui::Page::system ? system_actions
                               : c.page == ui::Page::setup ? setup_actions : crash_actions;
            if (c.row < static_cast<int>(all.size()) && c.action < static_cast<int>(all[c.row].size()) && all[c.row][c.action]) { const Action f = all[c.row][c.action]; guarded(f); }
            break;
        }
        }
        if (start_choice == -1) return End::quit;
        if (start_choice) { *safe = start_choice == 2; if (ready(*target)) return End::play; start_choice = 0; go(ui::Page::setup); }
        if (setup_done && play_after_setup) return End::play;
        setup_done = false;
        build(crash_code); ui::set(model);
        if (turn) ui::show(wanted);
    }
}
}
