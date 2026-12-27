// The launcher's window (docs/plan-launcher-ui.md): drawn with Direct2D on a thread of its own, moved with a
// controller, the keyboard or the mouse. It knows nothing about setup, saves or mods. The launcher's code
// (launcher/hub.h) hands it a Model to show and waits for a Command; its questions, warnings and progress
// go through ask(), progress() and working(), and are shown in the same window.
#pragma once
#include <functional>
#include <string>
#include <vector>
#include "../../src/gt5p_settings.h"

namespace ui {

enum class Page { play, settings, mods, saves, system, setup, crash };

// One line of a list, and what the left side says while it is chosen.
struct Row {
    std::wstring label, note, value;
    std::wstring title, text;
    std::vector<std::wstring> actions;   // [0] A / Enter, [1] X, [2] Y; may be empty; "Remove" asks once more
    int on = -1;                         // -1 no switch, 0 off, 1 on
};
struct List { std::wstring head, end; std::vector<Row> rows; };
struct Version { bool ready = false; std::wstring mods, status; };

struct Model {
    std::wstring version;                // this launcher's, "0.8.9"
    std::wstring update;                 // "0.9.0 is out", or empty
    int selected = 0;                    // 0: 01.04, 1: 02.11
    Version versions[2];
    List mods[2], saves[2], system, setup, crash;
    std::wstring setup_button, setup_note;   // the block under the setup steps; empty: a step is missing
    std::wstring setup_text;             // what the left side says while that block is chosen
    std::wstring gpu, monitor;           // "GeForce RTX 4060", "3440 x 1440"
    int gpu_maker = 0;                   // 0 other, 1 NVIDIA, 2 AMD, 3 Intel
    Gt5pSettings recommended;            // the "Recommended for this PC" preset
    int monitor_lines = 1080;            // the resolution setting that fits the monitor
    bool setup_back = false;             // the setup page can be left: something is playable already
};

enum class Do { none, quit, play, version, act, settings, update_page, drop };
struct Command {
    Do what = Do::none;
    Page page = Page::play;
    int row = 0, action = 0;             // act
    int version = 0;                     // version: the one to select; mods and saves: whose list
    Gt5pSettings settings;               // settings: the values to save
    std::wstring path;                   // drop: a file or folder dropped on the window
};

struct Options {
    std::wstring assets;                 // the folder with glyphs/kenney
    std::wstring sdl;                    // SDL2.dll, or empty: XInput only
    std::wstring pictures;               // the player's own pictures
};

// Opens the window. False when it cannot be made: the caller goes on with plain dialogs.
bool open(Page page, const Model& model, const Gt5pSettings& settings, const Options& options);
void close();                            // returns once the window is gone and controllers are released
bool is_open();
bool close_wanted();                     // the player closed the window while something was going on
void* window();                          // HWND, the owner of Windows' own file dialogs
void show(Page page);
void set(const Model& model);            // also ends the wait of the last command
void say(const std::wstring& text);      // one line at the bottom, for some seconds
// The next thing the player does; quit when the window is closed, none after `ms` without anything.
Command wait(unsigned ms = 0xFFFFFFFF);
void settings(const Gt5pSettings& s);    // values the launcher's code changed itself
bool controller_in_use();                // the last input came from a controller
void give_foreground(void* game_window); // before close(): the game's window comes to the front

// Play was pressed: what the start is doing, on the Play button. Empty: ready again.
void starting(const std::wstring& title, const std::wstring& detail);

struct Choice { int id; std::wstring label, note, value; };
struct Question {
    std::wstring head, title, text;
    std::vector<Choice> choices;
    int chosen = 0;                      // the row that starts out chosen
    int cancel = 0;                      // the id Escape, B and a closed window give; 0: they do nothing
    int x = 0; std::wstring x_label;     // a second button for the chosen row, or 0
};
struct Answer { int id = 0; bool x = false; int row = 0; };
Answer ask(const Question& question);    // blocks

// A long task. done 0..1, or below 0: not known. Returns true once the player asked to stop it, or closed
// the window. step: "Step 2 of 5"; the bar is then the whole task's, and `moving` shows that a part without
// a known end is running. left: "About 2 minutes left".
struct Step { std::wstring step, left; bool moving = false; };
bool progress(const std::wstring& title, const std::wstring& text, double done, bool can_stop, const Step& step = {});
void progress_end();

// Shift, or a controller's Start button, held while the launcher starts.
bool open_held(const std::wstring& sdl);

#ifdef PT5_UI_TEST
// Without a window: scripts/test/launcher_ui.cpp presses buttons and draws pages into PNG files.
void test_begin(Page, const Model&, const Gt5pSettings&, const Options&, float width, float height);
void test_press(char key);
int test_felt(char key);                  // as a controller's: 0 nothing changed, 1 a step, 2 a choice
int test_tick_level(const Gt5pSettings& settings);
void test_click(float x, float y);
bool test_png(const std::wstring& file, float scale);
bool test_command(Command& out);
Answer test_answer();
std::wstring test_state();                // "settings 3 group 1", "play 0 asking"
void test_glyphs(int kind);              // 1 PlayStation, 2 Xbox, 3 Nintendo, 4 keyboard
void test_set(const Model&);
void test_starting(const std::wstring& title, const std::wstring& detail, int steps);
void test_ask(const Question& q);
void test_progress(const std::wstring& title, const std::wstring& text, double done, bool can_stop, const Step& step = {});
#endif
}
