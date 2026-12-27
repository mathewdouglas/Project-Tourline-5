// Draws the launcher's pages into PNG files and presses its buttons, without a window (scripts/test/launcher_ui.py).
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "../../launcher/ui/settings_list.h"
#include "../../launcher/ui/ui.h"

using namespace ui;
static int failed = 0, passed = 0;
#define CHECK(x) do { if (x) ++passed; else { ++failed; printf("FAIL line %d: %s   (state %ls)\n", __LINE__, #x, test_state().c_str()); } } while (0)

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
      test_press('a'); CHECK(test_command(c) && c.row == 2); }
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
    // Sizes
    test_begin(Page::play, model(), s, o, 960, 620); png(L"small-play", 1); test_press('r'); test_press('r'); test_press('d'); png(L"small-mods");
    test_begin(Page::play, model(), s, o, 1720, 1100); png(L"large-play"); test_press('r'); png(L"large-settings", 1.5f);
    o.pictures.clear(); test_begin(Page::play, model(), s, o, 1280, 760); png(L"play-blue");
    // A click on Play, on a version and on a tab
    test_click(1100, 640); CHECK(test_command(c) && c.what == Do::play); test_click(60, 650); CHECK(!test_command(c) || c.what == Do::version);
    printf("%d passed, %d failed\n", passed, failed);
    return failed != 0;
}
