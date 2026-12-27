// Draws the launcher's pages into PNG files and presses its buttons, without a window (scripts/test/launcher_ui.py).
// It also plays SDL2.dll and XInput for the launcher's controller code: this program exports the SDL calls itself.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "../../launcher/ui/pads.h"
#include "../../launcher/ui/settings_list.h"
#include "../../launcher/ui/ui.h"

using namespace ui;
static int failed = 0, passed = 0;
#define CHECK(x) do { if (x) ++passed; else { ++failed; printf("FAIL line %d: %s   (state %ls)\n", __LINE__, #x, test_state().c_str()); } } while (0)

// ---- controllers that are not there ----------------------------------------------------------------
static std::atomic<unsigned> sdl_down{0}, x_buttons{0}; static std::atomic<bool> x_there{false};
static std::atomic<int> sdl_pulses{0}, sdl_low{0}, sdl_high{0}, sdl_ms{0}, x_sets{0}, x_low{0}, x_high{0}; static std::string sdl_hints;
#define SDL extern "C" __declspec(dllexport)
SDL int SDL_Init(unsigned) { return 0; }
SDL void SDL_Quit() {}
SDL int SDL_SetHint(const char* n, const char* v) { sdl_hints += std::string(n) + "=" + v + " "; return 1; }
SDL void SDL_GameControllerUpdate() {}
SDL int SDL_NumJoysticks() { return 1; }
SDL int SDL_IsGameController(int) { return 1; }
SDL void* SDL_GameControllerOpen(int) { return &sdl_down; }
SDL void SDL_GameControllerClose(void*) {}
SDL int SDL_GameControllerGetAttached(void*) { return 1; }
SDL int SDL_GameControllerGetType(void*) { return 7; }
SDL unsigned char SDL_GameControllerGetButton(void*, int b) { return sdl_down >> b & 1; }
SDL short SDL_GameControllerGetAxis(void*, int) { return 0; }
SDL const char* SDL_GameControllerPath(void*) { return "\\\\?\\HID#{00001124-0000-1000-8000-00805F9B34FB}_VID&0002054C_PID&0CE6#test"; }
static std::atomic<int> clicks{0}, click_kind{0}, click_level{0}; static std::atomic<bool> click_works{false};
static bool click_stand_in(const char* path, int kind, int level) { if (!click_works || !pt5::ds_on_bluetooth(path)) return false; ++clicks; click_kind = kind; click_level = level; return true; }
SDL int SDL_GameControllerRumble(void*, unsigned short low, unsigned short high, unsigned ms) { ++sdl_pulses; sdl_low = low; sdl_high = high; sdl_ms = ms; return 0; }
static DWORD WINAPI x_get(DWORD i, Pads::XState* s) { *s = {}; if (i || !x_there) return 1167; s->buttons = (WORD)x_buttons; return 0; }
static DWORD WINAPI x_set(DWORD i, WORD* v) { if (i) return 1167; ++x_sets; x_low = v[0]; x_high = v[1]; return 0; }

static void controllers() {
    wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
    Pads::test_xget = x_get; Pads::test_xset = x_set; Pads::play_click = click_stand_in;
    { int8_t a[32], b[32]; pt5::ds_click_wave(1, 1, a); pt5::ds_click_wave(1, 3, b); CHECK(!a[0] && !a[31] && !b[31] && b[4] > a[4] && a[4] > 40); pt5::ds_click_wave(2, 3, a); CHECK(!a[0] && !a[31] && a[6] > 90);
      uint8_t r[142]; pt5::ds_click_report(7, b, r); CHECK(r[0] == 0x32 && r[5] == 16 && r[9] == 16 && r[10] == 7 && r[21] == (uint8_t)b[4] && r[22] == r[21]);
      CHECK(!pt5::ds_on_bluetooth("\\\\?\\hid#vid_054c&pid_0ce6&mi_03#8") && !pt5::ds_on_bluetooth(nullptr) && !pt5::ds_click("", 1, 1)); }
    // A DualSense over Bluetooth clicks, every time, and gets no vibration; without the larger reports, or when it fails, it does.
    { click_works = true; Pads p; p.open(self, true); p.read(); for (int i = 1; i <= 6; ++i) { sdl_down = 1 << 10; p.read(); p.tick(1, 1); sdl_down = 0; p.read(); CHECK(clicks == i); }
      CHECK(!sdl_pulses && click_kind == 1 && click_level == 1); click_works = false; p.tick(2, 2); CHECK(sdl_pulses == 1 && clicks == 6); p.close();
      click_works = true; Pads q; q.open(self); q.read(); sdl_down = 1; q.read(); q.tick(1, 1); CHECK(sdl_pulses == 2 && clicks == 6); sdl_down = 0; q.read(); q.close(); sdl_pulses = 0; sdl_hints.clear(); }
    { Pads p; p.open(self); p.read(); p.tick(1, 1); CHECK(!sdl_pulses && !x_sets);                       // nobody pressed anything
      CHECK(sdl_hints.find("PS5_RUMBLE=0") != std::string::npos);
      sdl_down = 1 << 12; CHECK(p.read() == kPadDown); p.tick(1, 1); CHECK(sdl_pulses == 1 && !sdl_low && sdl_high == 0xC000 && sdl_ms == 22);
      p.tick(2, 3); CHECK(sdl_pulses == 2 && sdl_low == 0xC000 && sdl_high == 0xFFFF && sdl_ms == 40); p.tick(1, 0); p.tick(0, 1); p.tick(3, 1); CHECK(sdl_pulses == 2);
      sdl_down = 0; p.read(); p.close(); }
    { sdl_hints.clear(); Pads p; p.open(self, true); CHECK(sdl_hints.find("PS5_RUMBLE=1") != std::string::npos); p.close(); }
    x_there = true;
    { Pads p; p.open(self); p.read(); const int before = sdl_pulses;
      x_buttons = 2; sdl_down = 1 << 12; p.read(); p.tick(1, 2);                                          // one controller, seen by both
      CHECK(x_sets == 1 && !x_low && x_high == 0xFFFF && sdl_pulses == before);
      p.read(); CHECK(x_sets == 1); Sleep(40); p.read(); CHECK(x_sets == 2 && !x_low && !x_high);         // it ends by itself
      x_buttons = 0; sdl_down = 0; p.read(); sdl_down = 1; p.read(); p.tick(2, 1); CHECK(sdl_pulses == before + 1 && x_sets == 2);   // the other one pressed
      sdl_down = 0; x_buttons = 1; p.read(); p.tick(1, 1); CHECK(x_sets == 3); p.close(); CHECK(x_sets == 4 && !x_high);             // none goes on into the game
      x_buttons = 0; }
    // On its thread, as in the window.
    x_there = false; std::atomic<bool> front{true}; std::atomic<int> pressed{0}; const int before = sdl_pulses;
    PadThread t; t.start(self, false, [&] { return front.load(); }, [&](char k, int) { ++pressed; t.tick(k == 'a' ? 2 : 1, 1); }, [](int) {});
    Sleep(60); sdl_down = 1; for (int i = 0; i < 100 && sdl_pulses == before; ++i) Sleep(5); CHECK(pressed == 1 && sdl_pulses == before + 1 && sdl_ms == 30);
    sdl_down = 0; front = false; Sleep(100); t.tick(1, 1); Sleep(150); front = true; Sleep(150); CHECK(sdl_pulses == before + 1);    // another window was in front
    t.end();
}

static Row mod(const wchar_t* name, const wchar_t* note, int on) {
    return {name, note, L"", name, std::wstring(note) + L". Add-ons load on top of a mod. When two change the same thing, the upper one wins.", {on ? L"Turn off" : L"Turn on", L"Move up", L"Remove"}, on};
}
static Model model() {
    Model m; m.version = L"0.8.9"; m.update = L"0.9.0 is out"; m.selected = 1; m.gpu = L"GeForce RTX 4060"; m.monitor = L"3440 x 1440"; m.gpu_maker = 1; m.monitor_lines = 1440;
    m.versions[0] = {true, L"No mods", L"Ready. Your save is backed up."}; m.versions[1] = {true, L"GT5 Master Mod +1", L"Ready. Your save is backed up."};
    m.recommended.resolution = 1080; m.recommended.dlss_mode = 2;
    m.mods[1] = {L"Mods for 02.11", L"2 on", {{L"Add a mod", L"From a ZIP file or a folder", L"", L"Add a mod", L"Choose the ZIP file or folder you downloaded.", {L"Choose a file"}},
        mod(L"GT5 Master Mod 3.1", L"Full mod, 1.9 GB", 1), mod(L"HD HUD", L"Add-on, 120 MB", 1), mod(L"Old Physics", L"Add-on, 2 MB", 0)}};
    m.mods[0] = {L"Mods for 01.04", L"", {m.mods[1].rows[0]}};
    for (int i = 0; i < 14; ++i) m.saves[1].rows.push_back({L"Today, " + std::to_wstring(20 - i) + L":14", L"Before a start", L"4.1 MB", L"Today, 20:14", L"Going back to this copy keeps your current save as a copy too.", {L"Restore this save"}});
    m.saves[1].head = L"Saves of 02.11"; m.saves[1].end = L"14 copies"; m.saves[0] = m.saves[1]; m.saves[0].rows.resize(2);
    m.system = {L"This PC", L"Version 0.8.9", {{L"Game files", L"02.00 disc, version 02.11", L"Ready", L"Game files", L"Checks every file of your disc copy. Takes a few minutes.", {L"Check files", L"Change folder"}},
        {L"Storage", L"D:\\Games\\Tourline 5", L"212 GB free", L"Storage", L"Saves, installed data and mods are kept here.", {L"Open", L"Move"}},
        {L"Updates", L"", L"0.9.0 is out", L"Updates", L"Looks for a newer release once a day.", {L"See what is new"}}, {L"Report a problem", L"", L"", L"Report a problem", L"Makes a report to attach.", {L"Make a report"}}}};
    m.setup = {L"Set up", L"Step 1 of 2", {{L"Game disc", L"The folder of your own copy of the disc", L"Missing", L"Game disc", L"Choose the folder with PS3_GAME in it. Nothing in it is changed.", {L"Choose folder"}},
        {L"Game data", L"Made from the disc", L"Ready", L"Game data", L"Installed and updated from your disc.", {L"Make from the disc", L"Use what I have"}}}};
    m.crash = {L"What now?", L"", {{L"Start in safe mode", L"Without mods, ray tracing or upscaling, this time only", L"", L"The game stopped", L"Gran Turismo 5 closed by itself during a race. Your last save is safe.", {L"Start"}},
        {L"Start normally", L"", L"", L"The game stopped", L"Your settings stay as they are.", {L"Start"}}, {L"Create a report", L"Opens GitHub with the details filled in", L"", L"The game stopped", L"The report holds the log and your PC's parts. No personal files.", {L"Create"}},
        {L"Back to the launcher", L"", L"", L"The game stopped", L"", {L"Go back"}}}};
    return m;
}
int wmain(int argc, wchar_t** argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const std::wstring out = argc > 1 ? argv[1] : L"", assets = argc > 2 ? argv[2] : L"assets", pictures = argc > 3 ? argv[3] : L"";
    Options o; o.assets = assets; o.pictures = pictures;
    Gt5pSettings s; s.resolution = 1080; s.dlss_mode = 2;
    const auto png = [&](const wchar_t* name, float scale = 1) { CHECK(test_png(out.empty() ? L"" : out + L"\\" + name + L".png", scale)); };
    Command c;
    // Play
    test_begin(Page::play, model(), s, o, 1280, 760); test_glyphs(1); png(L"play");
    test_press('a'); CHECK(test_command(c) && c.what == Do::play && c.version == 1);
    test_press('d'); test_press('d'); CHECK(test_state() == L"play 2"); test_press('a'); CHECK(test_command(c) && c.what == Do::version && c.version == 0);
    test_press('d'); CHECK(test_state() == L"play 3"); png(L"play-skip"); test_press('a'); CHECK(test_command(c) && c.what == Do::settings && c.settings.launcher_skip);
    test_press('a'); CHECK(test_command(c) && !c.settings.launcher_skip);
    test_press('y'); CHECK(test_command(c) && c.what == Do::version && c.version == 1);
    test_starting(L"Starting", L"Checking your disc", 2); png(L"starting"); test_press('a'); CHECK(!test_command(c)); test_starting(L"", L"", 0);
    // Settings
    test_press('r'); CHECK(test_state() == L"settings 0 group 0"); png(L"settings");
    test_press('>'); CHECK(test_command(c) && c.what == Do::settings && c.settings.resolution == 720 && c.settings.auto_detail && preset_of(c.settings, model().recommended, 1440) == 1);
    test_press('<'); CHECK(test_command(c) && preset_of(c.settings, model().recommended, 1440) == 0);
    test_press('d'); test_press('>'); CHECK(test_command(c) && c.settings.resolution == 1440);
    test_press('d'); test_press('d'); test_press('d'); test_glyphs(4); png(L"settings-row");
    for (int i = 0; i < 6; ++i) test_press('d'); png(L"settings-low");
    test_press('R'); test_press('R'); CHECK(test_state() == L"settings 0 group 2"); test_glyphs(2); png(L"settings-controls");
    test_press('R'); for (int i = 0; i < 4; ++i) test_press('d'); test_press('a'); CHECK(test_command(c) && c.settings.launcher_skip); test_press('a'); test_command(c);
    // Mods
    test_press('r'); CHECK(test_state() == L"mods 0"); test_press('d'); test_glyphs(1); png(L"mods");
    test_press('y'); CHECK(!test_command(c)); png(L"mods-remove"); test_press('y'); CHECK(test_command(c) && c.what == Do::act && c.row == 1 && c.action == 2 && c.version == 1);
    test_press('y'); test_press('d'); test_press('y'); CHECK(!test_command(c));     // another row asks again
    test_press('a'); CHECK(test_command(c) && c.action == 0 && c.row == 2);
    test_press('L'); CHECK(test_command(c) && c.what == Do::version && c.version == 0 && test_state() == L"mods 0"); test_press('R'); test_command(c);
    // Saves, System
    test_press('r'); for (int i = 0; i < 12; ++i) test_press('d'); png(L"saves"); test_press('a'); CHECK(test_command(c) && c.page == Page::saves && c.row == 12);
    test_press('r'); test_glyphs(3); png(L"system"); test_press('x'); CHECK(test_command(c) && c.page == Page::system && c.action == 1);
    test_press('b'); CHECK(test_state() == L"play 0");
    // Setup
    { Model m = model(); m.versions[0].ready = m.versions[1].ready = false; test_begin(Page::setup, m, s, o, 1280, 760); test_glyphs(1); png(L"setup");
      test_press('l'); test_press('b'); CHECK(test_state() == L"setup 0"); test_press('a'); CHECK(test_command(c) && c.page == Page::setup && c.row == 0);
      m.setup_button = L"Set up"; m.setup_note = L"About 5 minutes, needs 12 GB"; m.setup.rows[0].value = L"Ready"; test_set(m); test_press('u'); CHECK(test_state() == L"setup 2"); png(L"setup-ready");
      test_press('a'); CHECK(test_command(c) && c.row == 2);
      m.setup.head = L"Set up Gran Turismo 5"; m.setup.end = L"Version 0.8.9"; m.setup_note = L"Takes a few minutes, longer from a hard drive. Then the first start builds the shaders.";
      m.setup_text = L"Setup reads your whole disc copy once and unpacks the game's update. Your disc folder is only read, and you can stop at any time.\n\nThe first start then builds the game's shaders from your disc. That takes about 10 minutes, longer on an older processor or with ray tracing, and happens once. You can play before it is done, but the game stutters until then.";
      m.setup.rows = {{L"Your disc", L"D:\\Games\\My GT5 disc", L"Has a problem", L"Your disc", L"This copy does not match the retail disc:\n\n\u2022 USRDIR\\MOVIE\\tv_263_951753387.pam is missing.\n\nYou can go on with it, but the game may freeze or crash.", {L"Choose the folder"}},
          {L"Version", L"Everything it needs is on your disc", L"01.04", L"", L"", {L"Choose 02.11"}}, {L"Game data", L"Made from your disc", L"Ready", L"", L"", {L"Use an installation"}}, {L"Storage", L"C:\\Users\\you\\AppData\\Local\\ProjectTourline5", L"212 GB free", L"", L"", {L"Choose another folder"}},
          {L"Picture", L"You can change it later", L"Recommended for this PC", L"", L"", {L"Next choice"}}};
      test_begin(Page::setup, m, s, o, 1280, 760); test_glyphs(1); png(L"setup-damaged"); test_press('u'); CHECK(test_state() == L"setup 5"); png(L"setup-go"); test_begin(Page::setup, m, s, o, 960, 620); test_press('u'); png(L"small-setup"); }
    // Crash
    test_begin(Page::crash, model(), s, o, 1280, 760); test_glyphs(1); png(L"crash"); test_press('b'); CHECK(test_command(c) && c.row == 3);
    // Questions and progress
    test_begin(Page::play, model(), s, o, 1280, 760); test_glyphs(2);
    { Question q; q.head = L"Your disc copy"; q.title = L"Some game files differ"; q.text = L"3 of 1,204 files are not the ones on the disc:\n\nPS3_GAME\\USRDIR\\GT.VOL\nPS3_GAME\\PARAM.SFO\n\nThe game may stop while loading. Copy the disc again, or play anyway.";
      q.choices = {{10, L"Play anyway", L"The question comes back at the next start"}, {11, L"Open the list of files"}, {2, L"Quit"}}; q.cancel = 2; q.chosen = 0;
      test_ask(q); png(L"ask"); test_press('d'); test_press('a'); CHECK(test_answer().id == 11); CHECK(test_state() == L"play 0");
      test_ask(q); test_press('b'); CHECK(test_answer().id == 2);
      for (int i = 0; i < 40; ++i) q.text += L"\nPS3_GAME\\USRDIR\\FILE" + std::to_wstring(i) + L".DAT"; test_ask(q); png(L"ask-long"); test_press('D'); test_press('D'); test_press('D'); test_press('D'); png(L"ask-long2"); test_press('b'); }
    test_progress(L"Checking your disc", L"File 412 of 1,204. This runs once.", .34, true); png(L"progress"); test_press('b'); test_progress(L"", L"", 0, false);
    test_progress(L"Checking your disc", L"Comparing your disc with the retail Gran Turismo 5 disc. Your files are only read; each is checked once.\n\nUSRDIR\\GT.VOL", .31, true, {L"Step 1 of 5", L"About 2 minutes left in this step", false}); png(L"progress-steps"); test_progress(L"", L"", 0, false);
    // Sizes
    test_begin(Page::play, model(), s, o, 960, 620); png(L"small-play", 1); test_press('r'); test_press('r'); test_press('d'); png(L"small-mods");
    test_begin(Page::play, model(), s, o, 1720, 1100); png(L"large-play"); test_press('r'); png(L"large-settings", 1.5f);
    // What a controller feels: nothing where nothing changes
    test_begin(Page::play, model(), s, o, 1280, 760);
    CHECK(test_felt('d') == 1); CHECK(test_felt('U') == 0); CHECK(test_felt('b') == 0); CHECK(test_felt('R') == 0); CHECK(test_felt('x') == 0); CHECK(test_felt('r') == 1);
    CHECK(test_felt('d') == 1); CHECK(test_felt('>') == 1); CHECK(test_felt('a') == 2); CHECK(test_felt('R') == 1); CHECK(test_felt('y') == 0); CHECK(test_felt('b') == 2); while (test_command(c));
    CHECK(test_felt('a') == 2); CHECK(test_felt('a') == 0); CHECK(test_command(c) && c.what == Do::play);          // pressed again while the first is carried out
    test_starting(L"Starting", L"", 1); CHECK(test_felt('d') == 0); test_starting(L"", L"", 0);
    { Question q; q.title = L"Sure?"; q.choices = {{1, L"Yes"}}; test_ask(q); CHECK(test_felt('d') == 0); CHECK(test_felt('b') == 0); CHECK(test_felt('a') == 2); }
    test_progress(L"Checking", L"", .5, false); CHECK(test_felt('b') == 0); test_progress(L"Checking", L"", .5, true); CHECK(test_felt('b') == 2); CHECK(test_felt('b') == 0); test_progress(L"", L"", 0, false);
    { Gt5pSettings v; CHECK(test_tick_level(v) == 1); v.menu_haptics = 3; CHECK(test_tick_level(v) == 3); _putenv("PAD_MENU_HAPTICS=0"); CHECK(test_tick_level(v) == 0); _putenv("PAD_MENU_HAPTICS="); }
    controllers();
    o.pictures.clear(); test_begin(Page::play, model(), s, o, 1280, 760); png(L"play-blue");
    // A click on Play, on a version and on a tab
    test_click(1100, 640); CHECK(test_command(c) && c.what == Do::play); test_click(60, 650); CHECK(!test_command(c) || c.what == Do::version);
    printf("%d passed, %d failed\n", passed, failed);
    return failed != 0;
}
