/* In-game settings page: F1 (or the PS button on a controller) over the game.
 *
 * Shows every setting of gt5p_settings.toml, changes it, and saves the file
 * at once. Settings the runtime can change while running (vsync, the keyboard
 * as a controller) take effect immediately; the rest say "after restart", and
 * a "Restart now" row relaunches the game with the new file.
 *
 * The page is drawn into the game's own picture: it is painted with GDI into
 * a bitmap at the backbuffer's scale (layout units are 1280 x 720 pixels),
 * and the D3D12 backend blends that over each frame before present
 * (rsx_d3d12_overlay_set). So it shows in fullscreen and in captures, and
 * keyboard and mouse are read while the game window has the focus.
 * It is styled after the game's own screens (Options, its Confirmation
 * popup). Escape in the game window asks "Quit Gran Turismo 5?" in
 * a copy of that popup instead of closing at once (GT5P_ESC_CONFIRM=0: close
 * at once; GT5P_QUIT_UI=1 asks at start, for tests).
 * Two styles (SYSTEM > Menu style, GT5P_MENU_STYLE=modern|original): the above
 * is Original. Modern, the default since 0.8.9, looks like the launcher:
 * gt5p_menu_modern.h draws it, gt5p_menu_map.h says where each setting is,
 * gt5p_menu_host.h joins them to this file. docs/plan-f1-menu.md.
 * GT5P_SETTINGS_UI_LEGACY=1 (or RSX_OVERLAY=0) keeps the older form: a GDI
 * window of its own over the game window, like the F3 profiler.
 * While it is open the game sees every controller at rest
 * (g_pad_input_blocked, cellPad.c), and the page reads the controllers itself.
 *
 *   keyboard    Up/Down select, Left/Right change, Enter/Space change or
 *               press, Esc/F1/Backspace close (Escape does not close the
 *               game while the page is up)
 *   controller  D-pad, Cross change or press, Circle close, PS opens/closes
 *   mouse       click a row to select it, click its value to change it
 *
 * GT5P_SETTINGS_UI=0: no page; =1: open it as soon as the window is up (for
 * testing). Under GT5P_NO_SETTINGS the page opens but
 * cannot save.
 *
 * To add a setting: a field in Gt5pSettings, its key in gt5p_settings.cpp
 * (read, known_key, save), a row in items() below, and its place in
 * gt5p_menu_map.h (scripts/test/menu_modern.py tells when one is missing).
 */
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00       /* the Modern style's text (Direct2D, DirectWrite) */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "gt5p_vm_check.h"
#include <windowsx.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <wctype.h>

#include <string>
#include <vector>

#include "gt5p_settings.h"
#include "gt5p_patches.h"
#include "gt5p_controls.h"
#include "pad_chords.h"
#include "gt5p_ds_click.h"
#include "gt5p_cockpit_fov.h"
bool gt5p_free_look_available();  /* gt5p_free_look.cpp */
void gt5p_free_look_set(int mode);
int  gt5p_ra_show(void);              /* gt5p_ra.cpp: open or close the game's adjustments menu */
bool gt5p_seat_available();       /* the driver's seat, same file: 0 height, 1 forward, 2 side, 3 tilt */
void gt5p_seat_set(int part, int value);
bool gt5p_spray_available();          /* gt5p_spray.cpp */
void gt5p_spray_set(int percent);
bool gt5p_wheel_offset_available();   /* gt5p_wheels.cpp: 0 front, 1 rear (mm), 2 every car */
void gt5p_wheel_offset_set(int part, int value);
#include "gt5p_debug_export.h"
#include "gt5p_detail_preset.h"
extern "C" { int gt5p_ai_driver_available(void); int gt5p_ai_driver_on(void); void gt5p_ai_driver_set(int on);  /* gt5p_ai_driver.cpp */
int gt5p_ai_driver_ready(void);
unsigned gt5p_pit_gain(void); void gt5p_pit_go(void);   /* gt5p_pit.cpp */
void gt5p_key_toast(const char* msg);  /* gt5p_shaderbusy.cpp */
    void gt5p_picture_take(void);  /* gt5p_picture.cpp */ }
#include "gt5p_glyphs.h"
#include "gt5p_keymap.h"
#include "gt5p_hud.h"
#include "gt5p_vr.h"
#include "gt5p_hud_text.h"
#include "gt5p_garage_repair.h"
#include "gt5p_lod.h"
#include "gt5p_reflect.h"
#include "gt5p_autodetail.h"
#include "pt5_restart.h"
#include "gt5p_menu_modern.h"
#include "gt5p_menu_map.h"

#pragma comment(lib, "msimg32.lib")   /* AlphaBlend */
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")

extern "C" {
extern volatile int g_pad_input_blocked;        /* cellPad.c */
extern volatile uint32_t g_pad_menu_buttons;    /* cellPad.c: bit 16 = PS button */
extern volatile unsigned g_pad_chords[];         /* cellPad.c: combinations hidden from the title (pad_chords.h) */
extern volatile uint32_t g_pad_inject_buttons;  /* cellPad.c: pressed for the title on port 0 */
void pad_set_keyboard_enabled(int on);          /* cellPad.c */
void pad_set_trigger_deadzone(int pct);         /* cellPad.c */
void pad_set_trigger_curve(int curve);          /* cellPad.c */
void pad_set_adaptive_triggers(int mode);       /* cellPad.c */
void pad_set_ds_haptics(int level);             /* cellPad.c */
void pad_set_ds_lights(int on);                 /* cellPad.c */
void pad_set_menu_haptics(int level);           /* cellPad.c */
void pad_menu_tick(int kind);                   /* cellPad.c: 1 a step, 2 a choice */
int pad_haptics_demo(void);                     /* pad_haptics.c */
void pad_set_adaptive_strength(int level);      /* cellPad.c */
void pad_set_trigger_rumble(int on);            /* cellPad.c */
void pad_set_sdl_rumble(int on);                /* cellPad.c */
void cellPad_set_rs_dpad(int mode);             /* cellPad.c (#90) */
void cellPad_set_in_race(int in_race);          /* cellPad.c (#90) */
void cellPad_set_race_menu(int shown);          /* cellPad.c */
int  cellPad_keyboard_arrows(void);
void gt5p_set_flip_interval(int interval);      /* gt5p_present.cpp */
void gt5p_mouse_poll(void* game, int in_race, int page_up); /* gt5p_mouse.cpp */
void gt5p_mouse_set_enabled(int on);            /* gt5p_mouse.cpp */
int  gt5p_mouse_menu_up(void);                  /* gt5p_mouse.cpp: 1 menu drawn, 0 none, -1 hook off */
extern volatile long g_rsx_in_replay;           /* rsx_d3d12_backend.c: glass of far cars */
int  gt5p_player_drives(void);                  /* gt5p_ai_driver.cpp: 1 player/AI, 2 game, 0 none, -1 off */
int  gt5p_ra_active(void);                      /* gt5p_ra.cpp: 1 RaceInput ticking, 0 quiet, -1 off */
struct WheelRawUi {
    int connected;
    char name[128];
    uint16_t vid, pid;
    int ffb;
    float axis[8];
    uint32_t buttons;
    int pov;
    char hint[128];
    uint32_t buttons_ext[7];
    int aux_count;
    char aux_name[64];
};
int  wheel_host_raw(WheelRawUi* out);           /* wheel_host_win.c */
int  wheel_host_pose(float out[4]);             /* wheel_host_win.c: steering, throttle, brake, clutch */
unsigned long long rsx_d3d12_backend_present_count(void);
extern volatile LONG g_gt5p_menu_shown;         /* gt5p_menu_sign.cpp: the Modern page covers the FPS counter */
extern volatile LONG g_gt5p_menu_style;         /* and the style of messages over the game */
void wheel_host_set_ffb(int gain, int invert, int spring, int min_force);   /* wheel_host_win.c */
void wheel_host_set_ffb_mute(int on);           /* wheel_host_win.c */
void wheel_host_set_map(const char* steer, const char* pedals, const char* buttons); /* wheel_host_win.c */
void rsx_d3d12_set_present_sync(int interval);  /* rsx_d3d12_backend.c */
void rsx_d3d12_set_dlss_mode(int mode);         /* rsx_d3d12_backend.c */
void rsx_d3d12_set_hdr_levels(int paper_white, int peak);   /* rsx_d3d12_backend.c: nits; -1 keeps, peak 0 = the monitor's */
int  rsx_d3d12_hdr_display(void);               /* rsx_d3d12_backend.c: 1 the window is on a monitor in HDR mode, 0 not, -1 unknown */
void rsx_d3d12_set_upscaler(int which);         /* rsx_d3d12_backend.c */
void rsx_d3d12_set_vram_budget(int on);         /* rsx_d3d12_backend.c */
void rsx_d3d12_set_reflection_scale(int v);     /* 0 automatic, 1, 2, 4 */
void rsx_d3d12_set_shadow_scale(int v);         /* 0 automatic, 1, 2, 4 */
void rsx_d3d12_set_smoke_scale(int v);          /* 0 automatic, 1 to 4 */
void rsx_d3d12_set_smaa(int on);                /* rsx_d3d12_backend.c */
void rsx_d3d12_set_rt(int mode);                /* rsx_d3d12_backend.c */
void rsx_d3d12_set_rt_quality(int quality);     /* rsx_d3d12_backend.c */
void rsx_d3d12_set_rt_light(int own);
int  rsx_d3d12_rt_status(char* buf, size_t n);  /* rsx_rt_dxr.h */
void rsx_d3d12_set_fg_mode(int mode);           /* rsx_d3d12_backend.c */
void rsx_d3d12_set_fg_backend(int which);
void rsx_d3d12_set_fg_over(int on);
void rsx_d3d12_set_resolution(int res_p);       /* rsx_d3d12_backend.c */
void gt5p_shader_indicator_enable(int on);      /* gt5p_shaderbusy.cpp */
void gt5p_preload_indicator_enable(int on);
void gt5p_fpshud_set_mode(int mode);            /* gt5p_fpshud.cpp */
void gt5p_fpshud_set_fg_request(int mode);      /* gt5p_fpshud.cpp */
extern void (*g_pad_screen_hook)(const char*);  /* cellPad.c: every file the title opens */
int  rsx_d3d12_overlay_available(void);         /* rsx_d3d12_backend.c */
void rsx_d3d12_backbuffer_size(int* w, int* h);
void rsx_d3d12_output_rect(int* x, int* y, int* w, int* h);
int rsx_d3d12_take_overlay_wheel(void);
void rsx_d3d12_overlay_set(const void* bgra, int w, int h, int x, int y);
extern int (*rsx_d3d12_on_escape)(void);      /* Escape in the game window */
}

namespace {

/* Live speed-toggle bindings (#90), initialized from gt5p_settings(). */
volatile LONG s_speed_pad = -1;
volatile LONG s_speed_key = -1;
volatile LONG s_ai_key = -1;
volatile LONG s_ai_pad = -1;
volatile LONG s_pit_pad = -1;
volatile LONG s_rt_key = -1;
volatile LONG s_rt_pad = -1;
volatile LONG s_ra_key = -1;
volatile LONG s_ra_pad = -1;
volatile LONG s_pic_key = -1;
volatile LONG s_pic_pad = -1;
volatile LONG s_vr_recenter_key = -1;
volatile LONG s_vr_recenter_pad = -1;

/* CELL_PAD_CTRL_* (cellPad.h) */
const uint32_t kSelect = 1u << 0, kStart = 1u << 3, kUp = 1u << 4, kRight = 1u << 5, kDown = 1u << 6, kLeft = 1u << 7,
               kCircle = 1u << 13, kCross = 1u << 14, kPs = 1u << 16,
               kL1 = 1u << 10, kR1 = 1u << 11;

struct Choice { int value; const wchar_t* label; };

// Version selection is UI state; it never enters the PC-settings TOML or
// changes the runtime settings layout used by other translation units.
struct UiSettings : Gt5pSettings {
    int launcher_version = 104;
    int launcher_mod = 0;      /* index into GT5P_MOD_CHOICES, 0 = Off */
    int hud_part = 0;          /* RACE DISPLAY: the part its rows are about */
    UiSettings& operator=(const Gt5pSettings& value) { Gt5pSettings::operator=(value); return *this; }
};
struct Item {
    const wchar_t* section;
    const wchar_t* label;
    const wchar_t* help;
    const char* env;                         /* variable that overrides it */
    std::vector<Choice> choices;
    int  (*get)(const UiSettings&);
    void (*set)(UiSettings&, int);
    void (*apply)(int);                      /* live; nullptr: after a restart */
    int key = -1;                            /* a keyboard binding: its button (gt5p_keymap.h) */
    int wmap = -1;                           /* a wheel mapping slot (0..3 axes, 4..26 buttons) */
    bool text = false;                       /* typed text (the player name), not a list */
};

/* Whether an item is overridden by variable `name`. Some items have no
 * variable (env is nullptr): never pass it to strcmp (issue #17, the DEBUG
 * page crashed on open in 0.1.6). */
bool many_choices(const Item& it) { return (int)it.choices.size() > Gt5pFineStep::kMany; }
bool env_is(const Item& it, const char* name) { return it.env && !strcmp(it.env, name); }

/* Items the launcher owns: the game version and the mod. Never in the TOML;
 * a change restarts through the launcher (pt5_restart.h). */
bool launcher_item(const Item& it) { return env_is(it, "GT5P_GAME_VERSION") || env_is(it, "GT5P_MOD"); }

/* F1 > Game > Mod: the launcher's choices (GT5P_MOD_CHOICES, '|' between
 * them, Off first; launcher/mods.h). Empty when not started by the launcher
 * or with PT5_MODS=0. */
const std::vector<Choice>& mod_choices()
{
    static std::vector<std::wstring> labels;
    static std::vector<Choice> v;
    static bool done = false;
    if (!done) {
        done = true;
        const char* e = getenv("GT5P_MOD_CHOICES");
        std::string all = e ? e : "";
        for (size_t at = 0; !all.empty() && at <= all.size();) {
            size_t bar = all.find('|', at);
            if (bar == std::string::npos) bar = all.size();
            const std::string one = all.substr(at, bar - at);
            int n = MultiByteToWideChar(CP_ACP, 0, one.c_str(), (int)one.size(), nullptr, 0);
            std::wstring w(n, L'\0');
            if (n) MultiByteToWideChar(CP_ACP, 0, one.c_str(), (int)one.size(), &w[0], n);
            labels.push_back(w);
            at = bar + 1;
        }
        for (size_t i = 0; i < labels.size(); i++) v.push_back({ (int)i, labels[i].c_str() });
    }
    return v;
}
bool mods_available() { return pt5_restart::managed() && !mod_choices().empty(); }

/* Controller buttons for a hotkey: two together (kept from the game), or one. */
const std::vector<Choice> kPadHotkeys = {
    {0, L"Off"}, {1 << 1 | 1 << 2, L"L3 + R3"},
    {1 << 0 | 1 << 1, L"Select + L3"}, {1 << 0 | 1 << 2, L"Select + R3"},
    {1 << 0 | 1 << 10, L"Select + L1"}, {1 << 0 | 1 << 11, L"Select + R1"},
    {1 << 0 | 1 << 12, L"Select + Triangle"}, {1 << 0 | 1 << 15, L"Select + Square"},
    {1 << 0 | 1 << 13, L"Select + Circle"}, {1 << 0 | 1 << 4, L"Select + Up"}, {1 << 0 | 1 << 6, L"Select + Down"},
    {1 << 1, L"L3"}, {1 << 2, L"R3"}, {1 << 0, L"Select"}, {1 << 10, L"L1"}, {1 << 11, L"R1"},
    {1 << 8, L"L2"}, {1 << 9, L"R2"}, {1 << 12, L"Triangle"}, {1 << 13, L"Circle"},
    {1 << 14, L"Cross"}, {1 << 15, L"Square"} };
const wchar_t* const kLauncherRow = L"Launcher window at start";
const std::vector<Choice> kOnOff = { {1, L"On"}, {0, L"Off"} };

/* Keyboard bindings: one item per button, the value a virtual-key code. */
template <int N> int key_get(const UiSettings& s) { return s.keys[N]; }
template <int N> void key_set(UiSettings& s, int v) { s.keys[N] = v; }
template <int N> void key_apply(int v) { gt5p_keymap_apply_one(N, v); }
const wchar_t* const kKeyHelp =
    L"Cross or Enter, then press the key for this button. Escape cancels. A key another "
    L"button has moves to it. Used when no controller is connected.";
#define KEY_ITEM(n, label) { L"KEYBOARD", label, kKeyHelp, "PAD_KEYMAP", {}, key_get<n>, key_set<n>, key_apply<n>, n }

/* The wheel's force-feedback rows apply live: each sends all four values, the
 * others as last sent (from the settings in effect at first). */
enum { kFfbGain, kFfbInvert, kFfbSpring, kFfbMin };
void wheel_ffb_apply(int which, int v)
{
    static int cur[4] = { -1 };
    if (cur[0] < 0) {
        const Gt5pSettings& s = gt5p_settings();
        cur[kFfbGain] = s.ffb_strength; cur[kFfbInvert] = s.ffb_invert ? 1 : 0;
        cur[kFfbSpring] = s.ffb_springs; cur[kFfbMin] = s.ffb_min_force;
    }
    cur[which] = v;
    wheel_host_set_ffb(cur[kFfbGain], cur[kFfbInvert], cur[kFfbSpring], cur[kFfbMin]);
}

/* Wheel presets and interactive axis/button mapping (F1 > WHEEL & WHEEL MAP). */
enum { kPresetAuto = 0, kPresetG29, kPresetG920, kPresetG27, kPresetThrustmaster, kPresetCustom };
static const char* const kWheelAxisNames[8] = { "X", "Y", "Z", "RX", "RY", "RZ", "S0", "S1" };
static const char* const kWheelPedalKeys[3] = { "throttle", "brake", "clutch" };
/* 23 G27 buttons (including button-based D-pad for wheels without a POV hat,
 * and the H-shifter's gears for a shifter on its own USB adapter, #82)
 * exposed on the 2-column WHEEL MAP page (slots 4..26). */
struct WheelBtnSlot { const char* key; const wchar_t* label; };
enum { kWheelBtnN = 23, kWheelBtnEnd = 4 + kWheelBtnN };
static const WheelBtnSlot kWheelBtnSlots[kWheelBtnN] = {
    { "r1",       L"Shift Up (R1)" },
    { "l1",       L"Shift Down (L1)" },
    { "cross",    L"Cross" },
    { "circle",   L"Circle" },
    { "square",   L"Square" },
    { "triangle", L"Triangle" },
    { "l2",       L"L2" },
    { "r2",       L"R2" },
    { "l3",       L"L3" },
    { "r3",       L"R3" },
    { "start",    L"Start" },
    { "select",   L"Select" },
    { "up",       L"D-Pad Up" },
    { "down",     L"D-Pad Down" },
    { "left",     L"D-Pad Left" },
    { "right",    L"D-Pad Right" },
    { "gear1",    L"Gear 1" },
    { "gear2",    L"Gear 2" },
    { "gear3",    L"Gear 3" },
    { "gear4",    L"Gear 4" },
    { "gear5",    L"Gear 5" },
    { "gear6",    L"Gear 6" },
    { "gearr",    L"Reverse" },
};

int wheel_preset_id(const std::string& p)
{
    if (p == "g29") return kPresetG29;
    if (p == "g920") return kPresetG920;
    if (p == "g27") return kPresetG27;
    if (p == "thrustmaster") return kPresetThrustmaster;
    if (p == "custom") return kPresetCustom;
    return kPresetAuto;
}

void wheel_apply_preset_values(UiSettings& s, int p)
{
    switch (p) {
    case kPresetG29:
        s.wheel_preset = "g29";
        s.wheel_steer = "X";
        s.wheel_pedals = "throttle=Y,brake=RZ,clutch=S0";
        s.wheel_buttons = "cross=1,square=2,circle=3,triangle=4,r1=5,l1=6,r2=7,l2=8,select=9,start=10,r3=11,l3=12";
        break;
    case kPresetG920:
        s.wheel_preset = "g920";
        s.wheel_steer = "X";
        s.wheel_pedals = "throttle=Y,brake=Z,clutch=RZ";
        s.wheel_buttons = "cross=1,circle=2,square=3,triangle=4,r1=5,l1=6,start=7,select=8,r3=9,l3=10,r2=0,l2=0";
        break;
    case kPresetG27:
        s.wheel_preset = "g27";
        s.wheel_steer = "X";
        s.wheel_pedals = "throttle=Y,brake=Z,clutch=RZ";
        s.wheel_buttons = "cross=1,square=2,circle=3,triangle=4,r1=5,l1=6,r2=7,l2=8,select=9,start=10,r3=11,l3=12";
        break;
    case kPresetThrustmaster:
        s.wheel_preset = "thrustmaster";
        s.wheel_steer = "X";
        s.wheel_pedals = "throttle=RZ,brake=Y,clutch=S0";
        s.wheel_buttons = "";
        break;
    case kPresetCustom:
        s.wheel_preset = "custom";
        break;
    default:
        s.wheel_preset = "auto";
        s.wheel_steer = "";
        s.wheel_pedals = "";
        s.wheel_buttons = "";
        break;
    }
}

/* Parse/format key=val pairs in a comma-separated string (case-insensitive key). */
std::string wheel_kv_get(const std::string& csv, const char* key)
{
    const size_t klen = strlen(key);
    for (size_t i = 0; i < csv.size();) {
        size_t j = csv.find(',', i);
        if (j == std::string::npos) j = csv.size();
        const std::string tok = csv.substr(i, j - i);
        const size_t eq = tok.find('=');
        if (eq == klen && _strnicmp(tok.c_str(), key, klen) == 0)
            return tok.substr(eq + 1);
        i = j + 1;
    }
    return "";
}

std::string wheel_kv_set(const std::string& csv, const char* key, const std::string& val)
{
    const size_t klen = strlen(key);
    std::string out;
    bool replaced = false;
    for (size_t i = 0; i < csv.size();) {
        size_t j = csv.find(',', i);
        if (j == std::string::npos) j = csv.size();
        const std::string tok = csv.substr(i, j - i);
        const size_t eq = tok.find('=');
        if (eq == klen && _strnicmp(tok.c_str(), key, klen) == 0) {
            if (!val.empty()) {
                if (!out.empty()) out += ',';
                out += std::string(key) + "=" + val;
            }
            replaced = true;
        } else if (!tok.empty()) {
            if (!out.empty()) out += ',';
            out += tok;
        }
        i = j + 1;
    }
    if (!replaced && !val.empty()) {
        if (!out.empty()) out += ',';
        out += std::string(key) + "=" + val;
    }
    return out;
}

const wchar_t* const kWheelAxisHelp =
    L"Enter / Click: turn wheel or press pedal to bind.  I: invert pedal axis.  Delete: clear / auto.";
const wchar_t* const kWheelBtnHelp =
    L"Enter / Click: press a button on your wheel to bind it (applies live).  Delete: clear.";
#define WMAP_AXIS(slot, label) { L"WHEEL MAP", label, kWheelAxisHelp, (slot) == 0 ? "PS3_WHEEL_STEER" : "PS3_WHEEL_PEDALS", {}, \
    [](const UiSettings&) { return 0; }, [](UiSettings&, int) {}, [](int) {}, -1, slot }
#define WMAP_BTN(slot, label) { L"WHEEL MAP", label, kWheelBtnHelp, "PS3_WHEEL_BUTTONS", {}, \
    [](const UiSettings&) { return 0; }, [](UiSettings&, int) {}, [](int) {}, -1, slot }

/* A text item's value for the page's int comparisons ("after restart"):
 * equal names give equal values. */
int name_value(const std::string& s)
{
    unsigned h = 2166136261u;
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    return (int)(h & 0x7FFFFFFF);
}

extern bool s_style_changed;   /* gt5p_menu_host.h */

/* RACE DISPLAY: the settings of the chosen part, kept as text (gt5p_hud_text.h). */
GT5PHudPart hud_of(const UiSettings& s) { GT5PHud h; h.read(s.race_display.c_str()); return h.part[s.hud_part]; }
template <class F> void hud_set(UiSettings& s, F change) {
    GT5PHud h;
    h.read(s.race_display.c_str());
    change(h.part[s.hud_part]);
    if (s.hud_part == GT5P_HUD_NAMES) { const int show = h.part[s.hud_part].show; h.part[s.hud_part] = GT5PHud::usual(s.hud_part); h.part[s.hud_part].show = show; }
    s.race_display = h.text();
    s.race_display_own = true;
}
std::vector<Choice> hud_part_choices() {
    std::vector<Choice> c;
    for (int i = 0; i < GT5P_HUD_PARTS; i++) c.push_back({ i, kGt5pHudNames[i].label });
    return c;
}
/* GT5P_HUD_FINE=0: steps of 20 pixels and about 10%, as in 0.9.0. Else every pixel and percent (gt5p_fine_step.h). */
bool hud_fine() { static const bool on = [] { const char* e = getenv("GT5P_HUD_FINE"); return !e || e[0] != '0'; }(); return on; }
std::vector<Choice> hud_size_choices() {
    static std::vector<std::wstring*> words;
    std::vector<Choice> c;
    for (int v = 25; v <= 300; v++) {
        if (!hud_fine() && v != 25 && (v > 150 ? v % 50 && v != 175 : v % 10 || v == 30)) continue;
        words.push_back(new std::wstring(v == 100 ? L"The game's" : std::to_wstring(v) + L"%"));
        c.push_back({ v, words.back()->c_str() });
    }
    return c;
}
std::vector<Choice> hud_move_choices(int most, const wchar_t* less, const wchar_t* more) {
    static std::vector<std::wstring*> words;             /* the choices point into these */
    std::vector<Choice> c;
    const int by = hud_fine() ? 1 : 20;
    for (int v = -most; v <= most; v += by) {
        words.push_back(new std::wstring(v ? std::to_wstring(v < 0 ? -v : v) + L" " + (v < 0 ? less : more) : L"The game's"));
        c.push_back({ v, words.back()->c_str() });
    }
    return c;
}
void hud_apply();

const std::vector<Item>& items()
{
    static const std::vector<Item> v = {
        { L"VIDEO", L"Resolution",
          L"Render resolution and window size. The game renders natively at it; at 21:9, "
          L"1440p is 3440 x 1440 and 4K 5120 x 2160. The view is the same at every "
          L"resolution, only sharper. Applies live.",
          "GT5P_RESOLUTION", { {720, L"1280 x 720"}, {1080, L"1920 x 1080"}, {1440, L"2560 x 1440"}, {2160, L"3840 x 2160 (4K)"} },
          [](const UiSettings& s) { return s.resolution; },
          [](UiSettings& s, int v) { s.resolution = v; },
          [](int v) { rsx_d3d12_set_resolution(v); } },
        { L"VIDEO", L"Aspect ratio",
          L"21:9 makes the window ultrawide (2560x1080 at 1080p, 3440x1440 at 1440p): races and the dealer show a "
          L"wider view, menus stay centred at 16:9. Best with 1080p. Takes effect after a restart.",
          "GT5P_ULTRAWIDE", { {0, L"16:9"}, {1, L"21:9 ultrawide"} },
          [](const UiSettings& s) { return s.ultrawide ? 1 : 0; },
          [](UiSettings& s, int v) { s.ultrawide = v != 0; }, nullptr },
        { L"VIDEO", L"Window",
          L"Borderless fullscreen covers the whole monitor with a borderless window; the "
          L"picture is scaled to fit, with black bars if its shape differs. Takes effect after "
          L"a restart.",
          "RSX_WINDOW_MODE", { {0, L"Windowed"}, {1, L"Borderless fullscreen"} },
          [](const UiSettings& s) { return s.borderless ? 1 : 0; },
          [](UiSettings& s, int v) { s.borderless = v != 0; }, nullptr },
        { L"VIDEO", L"Antialiasing",
          L"Multisampling for what the game antialiases. The console used 2x; 4x is smoother "
          L"and costs a little speed.",
          "RSX_MSAA", { {1, L"Off"}, {2, L"2x"}, {4, L"4x"}, {8, L"8x"} },
          [](const UiSettings& s) { return s.msaa; },
          [](UiSettings& s, int v) { s.msaa = v; }, nullptr },
        { L"VIDEO", L"Upscaler",
          L"Automatic uses NVIDIA DLSS on an RTX GPU, Intel XeSS on an Intel Arc card, and AMD FSR 3.1 "
          L"otherwise (or when the preferred plug-in cannot start). "
          L"NVIDIA DLSS needs an RTX GPU (pt5_upscale_dlss.dll, nvngx_dlss.dll). AMD FSR 3.1 runs "
          L"on any DirectX 12 GPU (pt5_upscale_fsr.dll, amd_fidelityfx_dx12.dll). Intel XeSS runs "
          L"on most newer GPUs of any maker, best on Intel Arc (pt5_upscale_xess.dll, libxess.dll). "
          L"All three use the same shaders, so switching builds nothing new. Applies live.",
          "RSX_UPSCALER", { {0, L"Automatic"}, {1, L"NVIDIA DLSS"}, {2, L"AMD FSR 3.1"}, {3, L"Intel XeSS"} },
          [](const UiSettings& s) { return s.upscaler; },
          [](UiSettings& s, int v) { s.upscaler = v; },
          [](int v) { rsx_d3d12_set_upscaler(v); } },
        { L"VIDEO", L"Upscaling / AA",
          L"Native anti-aliasing (DLAA, or FSR Native AA) or upscaling from a lower render size "
          L"with the upscaler above (falls back cleanly when it is unavailable). Replaces MSAA "
          L"on the 3D scene while keeping the HUD at full resolution. SMAA is a light edge "
          L"smoother for any GPU, without an upscaler. Applies live.",
          "RSX_AA", { {0, L"Off"}, {1, L"Native AA (DLAA)"}, {2, L"Quality"}, {3, L"Balanced"}, {4, L"Performance"}, {5, L"Ultra Performance"}, {6, L"SMAA"} },
          [](const UiSettings& s) { return s.dlss_mode; },
          [](UiSettings& s, int v) { s.dlss_mode = v; },
          [](int v) { rsx_d3d12_set_smaa(v == 6); rsx_d3d12_set_dlss_mode(v == 6 ? 0 : v); } },
        { L"VIDEO", L"Frame Generation",
          L"Shows extra, made-up frames between the game's own for smoother motion. 2x works on any "
          L"DirectX 12 GPU; 3x and 4x need an RTX 50 GPU with NVIDIA's. Always on from about 120 Hz "
          L"(3x 175 Hz, 4x 240 Hz). On a slower display it comes on while the game is too slow to fill it, "
          L"and pauses at the limit (100 Hz: 50 FPS). Adds a little input delay. Applies live.",
          "RSX_FG", { {0, L"Off"}, {1, L"2x"}, {2, L"3x"}, {3, L"4x"} },
          [](const UiSettings& s) { return s.frame_gen; },
          [](UiSettings& s, int v) { s.frame_gen = v; },
          [](int v) { rsx_d3d12_set_fg_mode(v); gt5p_fpshud_set_fg_request(v); } },
        { L"VIDEO", L"Frame Generation type",
          L"Who makes the extra frames. Automatic follows the upscaler, and uses AMD FSR 3.1 where "
          L"NVIDIA's cannot run. NVIDIA DLSS needs an RTX 40 or 50 GPU and Windows Hardware-Accelerated "
          L"GPU Scheduling. AMD FSR 3.1 runs on any DirectX 12 GPU, with any upscaler. Applies live.",
          "RSX_FG_BACKEND", { {0, L"Automatic"}, {1, L"NVIDIA DLSS"}, {2, L"AMD FSR 3.1"} },
          [](const UiSettings& s) { return s.frame_gen_maker; },
          [](UiSettings& s, int v) { s.frame_gen_maker = v; },
          [](int v) { rsx_d3d12_set_fg_backend(v); } },
        { L"VIDEO", L"Frame Generation above the refresh rate",
          L"On: extra frames are always made, also when that is more than the display can show (70 FPS become "
          L"140 on a 100 Hz display). It shows the newest one, the game is not held back, and Vsync does not "
          L"wait. Off: Frame Generation pauses once the display is full. Applies live.",
          "RSX_FG_OVER", kOnOff,
          [](const UiSettings& s) { return s.frame_gen_over ? 1 : 0; },
          [](UiSettings& s, int v) { s.frame_gen_over = v != 0; },
          [](int v) { rsx_d3d12_set_fg_over(v); } },
        { L"VIDEO", L"Ray tracing (Experimental)",
          L"Experimental ray tracing on the 3D scene before the HUD (works with DLSS, FSR, XeSS, multisampling or SMAA). "
          L"Contact AO and AO + Reflections run on any DirectX 12 GPU. RT Shadows (sun shadows + AO), "
          L"RT Standard (+ car reflections), and RT Full (+ bounce light, night lights & light beams) "
          L"use hardware ray tracing (RTX / RX 6000+). Off by default. Applies live.",
          "RSX_RT", { {0, L"Off"}, {1, L"Contact AO"}, {2, L"AO + Reflections"},
                      {3, L"RT Shadows"}, {4, L"RT Standard"}, {5, L"RT Full"} },
          [](const UiSettings& s) { return s.ray_tracing; },
          [](UiSettings& s, int v) { s.ray_tracing = v; },
          [](int v) { rsx_d3d12_set_rt(v); } },
        { L"VIDEO", L"Ray tracing quality",
          L"Trace resolution for ray tracing: Performance (0.5x) is fastest, Balanced (0.75x) "
          L"sharpens shadows and reflections, and Ultra (1.0x) traces at full native resolution "
          L"(recommended for RTX 40/50 GPUs). Applies live.",
          "RSX_RT_QUALITY", { {0, L"Performance (0.5x)"}, {1, L"Balanced (0.75x)"}, {2, L"Ultra (1.0x)"} },
          [](const UiSettings& s) { return s.rt_quality; },
          [](UiSettings& s, int v) { s.rt_quality = v; },
          [](int v) { rsx_d3d12_set_rt_quality(v); } },
        { L"VIDEO", L"Ray tracing shadows and light",
          L"Game and rays: the shade Gran Turismo 5 has painted on its tracks and cars stays, and the rays add to it. "
          L"Rays only: that shade is left out, and every shadow and the light of the sky come from the rays, on the "
          L"track only. Needs RT Shadows, RT Standard or RT Full. Shaders are built once more for it. Applies live.",
          "RSX_RT_OWN_LIGHT", { {0, L"Game and rays"}, {1, L"Rays only"} },
          [](const UiSettings& s) { return s.rt_light; },
          [](UiSettings& s, int v) { s.rt_light = v; },
          [](int v) { rsx_d3d12_set_rt_light(v); } },
        { L"VIDEO", L"Vsync",
          L"Synchronize presentation with the monitor's refresh. Off requests unsynchronized "
          L"presentation; other frame limits still apply.",
          "RSX_PRESENT_SYNC", kOnOff,
          [](const UiSettings& s) { return s.vsync ? 1 : 0; },
          [](UiSettings& s, int v) { s.vsync = v != 0; },
          [](int v) { rsx_d3d12_set_present_sync(v ? 1 : 0); } },
        { L"VIDEO", L"Variable refresh / allow tearing",
          L"For a variable refresh monitor (G-SYNC Compatible, FreeSync) set up in its menu and driver: "
          L"shows each frame when ready. Without one it can tear. Replaces Vsync while in use; pauses while "
          L"generated frames show. Can't confirm the monitor. Restart to apply.",
          "RSX_VRR", kOnOff,
          [](const UiSettings& s) { return s.vrr ? 1 : 0; },
          [](UiSettings& s, int v) { s.vrr = v != 0; }, nullptr },
        { L"VIDEO", L"Video memory budget",
          L"Keeps video memory under the budget Windows gives the game: when it is nearly full, textures "
          L"unused for a while are released early instead of paging to system RAM. Auto-enabled on GPUs "
          L"with 6 GB or less VRAM (RSX_VRAM_BUDGET=0 disables). The F8 report shows use and budget. Applies live.",
          "RSX_VRAM_BUDGET", kOnOff,
          [](const UiSettings& s) { return s.vram_budget ? 1 : 0; },
          [](UiSettings& s, int v) { s.vram_budget = v != 0; },
          [](int v) { rsx_d3d12_set_vram_budget(v); } },
        { L"VIDEO", L"FPS indicator",
          L"Show a small see-through panel in the top-left corner. FPS only shows the game frame rate; "
          L"FPS + stats adds frame time (ms), Frame Generation (its rate, or Paused when the display is too "
          L"slow for it, or Standby when there is nothing to generate) and total CPU usage. Applies live.",
          "GT5P_FPS_INDICATOR", { {0, L"Off"}, {1, L"FPS only"}, {2, L"FPS + stats"} },
          [](const UiSettings& s) { return s.fps_indicator; },
          [](UiSettings& s, int v) { s.fps_indicator = v; },
          [](int v) { gt5p_fpshud_set_mode(v); } },
        { L"HDR", L"HDR output",
          L"Highlights such as the sun, lamps and reflections on paint shine brighter than white. Needs an HDR monitor with HDR turned on in Windows' display settings; otherwise the picture stays as it is. Takes effect after a restart.",
          "RSX_HDR", kOnOff,
          [](const UiSettings& s) { return s.hdr ? 1 : 0; },
          [](UiSettings& s, int v) { s.hdr = v != 0; }, nullptr },
        { L"HDR", L"Paper white",
          L"How bright the game's white is: menus, the race display, a white wall in daylight. Raise it in a bright room. Applies live.",
          "RSX_HDR_PAPER_WHITE", { {80, L"80 nits"}, {100, L"100 nits"}, {120, L"120 nits"}, {150, L"150 nits"}, {175, L"175 nits"}, {200, L"200 nits"}, {250, L"250 nits"}, {300, L"300 nits"}, {400, L"400 nits"}, {500, L"500 nits"} },
          [](const UiSettings& s) { return s.hdr_paper_white; },
          [](UiSettings& s, int v) { s.hdr_paper_white = v; },
          [](int v) { rsx_d3d12_set_hdr_levels(v, -1); } },
        { L"HDR", L"Peak brightness",
          L"How bright the brightest highlights get. Monitor uses what the monitor tells Windows; set it by hand if highlights look flat or lose their colour. Applies live.",
          "RSX_HDR_PEAK", { {0, L"Monitor"}, {400, L"400 nits"}, {500, L"500 nits"}, {600, L"600 nits"}, {800, L"800 nits"}, {1000, L"1000 nits"}, {1200, L"1200 nits"}, {1500, L"1500 nits"}, {2000, L"2000 nits"}, {4000, L"4000 nits"} },
          [](const UiSettings& s) { return s.hdr_peak; },
          [](UiSettings& s, int v) { s.hdr_peak = v; },
          [](int v) { rsx_d3d12_set_hdr_levels(-1, v); } },
        { L"VR", L"VR mode (OpenXR)",
          L"Play in stereoscopic 6DoF VR using your OpenXR headset (SteamVR, Quest Link, PSVR2, Virtual Desktop). GT5 02.11 first. Takes effect after a restart.",
          "GT5P_VR", kOnOff,
          [](const UiSettings& s) { return s.vr ? 1 : 0; },
          [](UiSettings& s, int v) { s.vr = v != 0; }, nullptr },
        { L"VR", L"VR resolution scale",
          L"Per-eye render resolution as a percentage of your headset's recommended size. Lower helps frame rate; higher sharpens the cockpit. Takes effect after a restart.",
          "GT5P_VR_SCALE", { {60, L"60%"}, {75, L"75%"}, {85, L"85%"}, {100, L"100%"}, {115, L"115%"}, {130, L"130%"} },
          [](const UiSettings& s) { return s.vr_scale; },
          [](UiSettings& s, int v) { s.vr_scale = v; }, nullptr },
        { L"VR", L"VR menus",
          L"Floating screen displays menus and the F1 page on a comfortable virtual cinema screen in front of you and switches to full 3D VR in races. Applies live.",
          "GT5P_VR_MENU_QUAD", { {1, L"Floating screen"}, {2, L"Floating (2D only)"}, {0, L"Stereo 3D"} },
          [](const UiSettings& s) { return s.vr_menu_mode; },
          [](UiSettings& s, int v) { s.vr_menu_mode = v; },
          [](int v) { gt5p_vr_set_menu_mode(v); } },
        { L"VR", L"VR desktop mirror",
          L"What the PC window shows while you are in VR. Off saves a little GPU work. Applies live.",
          "GT5P_VR_MIRROR", { {0, L"Left eye"}, {1, L"Right eye"}, {2, L"Top and bottom"}, {3, L"Off"} },
          [](const UiSettings& s) { return s.vr_mirror; },
          [](UiSettings& s, int v) { s.vr_mirror = v; },
          [](int v) { gt5p_vr_set_mirror_mode(v); } },
        { L"VR", L"VR horizon lock",
          L"Levels the cockpit view against car roll and softens bumpy pitch for VR comfort on banked or rough tracks. Applies live.",
          "GT5P_VR_LOCK_HORIZON", { {0, L"Off"}, {25, L"25%"}, {50, L"50%"}, {75, L"75%"}, {100, L"100%"} },
          [](const UiSettings& s) { return s.vr_horizon_lock; },
          [](UiSettings& s, int v) { s.vr_horizon_lock = v; },
          [](int v) { gt5p_vr_set_horizon_lock(v); } },
        { L"VR", L"VR world scale",
          L"Adjusts the apparent size of the cockpit and car around you. 100% uses real-world 1:1 metres. Applies live.",
          "GT5P_VR_WORLD_SCALE", { {80, L"80%"}, {90, L"90%"}, {95, L"95%"}, {100, L"100%"}, {105, L"105%"}, {110, L"110%"}, {120, L"120%"} },
          [](const UiSettings& s) { return s.vr_world_scale; },
          [](UiSettings& s, int v) { s.vr_world_scale = v; },
          [](int v) { gt5p_vr_set_world_scale(v); } },
        { L"VR", L"VR cockpit driver",
          L"Controls your own driver body in cockpit view in VR. Hide driver removes the torso and helmet so leaning forward never clips into them; Hide helmet keeps the hands and wheel. AI drivers and replays are unchanged. Applies live.",
          "GT5P_VR_COCKPIT_DRIVER", { {0, L"As the game"}, {1, L"Hide driver"}, {2, L"Hide helmet"} },
          [](const UiSettings& s) { return s.vr_cockpit_driver; },
          [](UiSettings& s, int v) { s.vr_cockpit_driver = v; },
          [](int v) { gt5p_vr_set_cockpit_driver(v); } },
        { L"VR", L"VR sharpening",
          L"Contrast-adaptive sharpening applied inside the headset eye blit before lens warp. Crispens cockpit gauges and distant braking markers at nearly zero GPU cost. Applies live.",
          "GT5P_VR_SHARPEN", { {0, L"Off"}, {25, L"25%"}, {50, L"50%"}, {75, L"75%"}, {100, L"100%"} },
          [](const UiSettings& s) { return s.vr_sharpen; },
          [](UiSettings& s, int v) { s.vr_sharpen = v; },
          [](int v) { gt5p_vr_set_sharpen(v); } },
        { L"SHADERS", L"Shader cache",
          L"Keep compiled shaders in the shadercache folder, so a screen seen before does not "
          L"stutter while they are rebuilt.",
          "RSX_SHADER_CACHE", kOnOff,
          [](const UiSettings& s) { return s.shader_cache ? 1 : 0; },
          [](UiSettings& s, int v) { s.shader_cache = v != 0; }, nullptr },
        { L"SHADERS", L"Background shader compilation",
          L"Build new shaders on background threads, all at once, instead of stopping the "
          L"picture to build them one by one. A new screen shows at once, its last details a "
          L"moment later. Needs the shader cache.",
          "RSX_SHADER_ASYNC", kOnOff,
          [](const UiSettings& s) { return s.shader_precompile ? 1 : 0; },
          [](UiSettings& s, int v) { s.shader_precompile = v != 0; }, nullptr },
        { L"SHADERS", L"Preload known shaders",
          L"In background (default): prepare learned menu, then race pipelines while the game "
          L"starts. Before start: prepare them all first, on every CPU core but one; startup "
          L"waits, with a progress badge. Needs shader cache; uses more memory; after a restart.",
          "RSX_SHADER_WARMUP", { {1, L"In background"}, {2, L"Before start"}, {0, L"Off"} },
          [](const UiSettings& s) { return !s.shader_warmup ? 0 : s.shader_warmup_startup ? 2 : 1; },
          [](UiSettings& s, int v) { s.shader_warmup = v != 0; s.shader_warmup_startup = v == 2; }, nullptr },
        { L"SHADERS", L"Precompile game shaders",
          L"Build the shaders of every car and track on your GT5 disc before the game starts, so "
          L"first visits do not stutter. When needed: at the first start of a new version, "
          L"renderer setup or graphics driver (an unfinished pass continues). At next start: once "
          L"more. Takes several minutes; Enter on its page stops it and the rest waits for the next start.",
          "GT5P_DISC_SHADERS", { {1, L"When needed"}, {2, L"At next start"}, {0, L"Off"} },
          [](const UiSettings& s) { return s.disc_shaders; },
          [](UiSettings& s, int v) { s.disc_shaders = v; }, nullptr },
        { L"SHADERS", L"Background pipeline creation",
          L"Build driver pipelines on a background worker to reduce render stalls. "
          L"First-seen details can appear a moment later while preparation finishes.",
          "RSX_PSO_ASYNC", kOnOff,
          [](const UiSettings& s) { return s.pipeline_async ? 1 : 0; },
          [](UiSettings& s, int v) { s.pipeline_async = v != 0; }, nullptr },
        { L"SHADERS", L"Prepare race pipelines",
          L"Prepare the race pipelines learned on earlier visits during loading. "
          L"First visits can still compile new states. Needs background pipeline creation "
          L"and shader cache; may extend loading and use more memory.",
          "RSX_RACE_PREWARM", kOnOff,
          [](const UiSettings& s) { return s.race_preload ? 1 : 0; },
          [](UiSettings& s, int v) { s.race_preload = v != 0; }, nullptr },
        { L"SHADERS", L"Draw while compiling",
          L"While a shader compiles, draw with a general interpreter shader instead of leaving "
          L"the detail out or stopping the picture. Fewer missing details and hitches on first "
          L"visits; the stand-in costs some GPU time. Takes effect after a restart.",
          "RSX_SHADER_INTERP", kOnOff,
          [](const UiSettings& s) { return s.shader_interp ? 1 : 0; },
          [](UiSettings& s, int v) { s.shader_interp = v != 0; }, nullptr },
        { L"SHADERS", L"Shader compiler",
          L"DXC builds guest shaders for modern graphics cards. FXC restores the older compiler. "
          L"Each keeps its own cache; switching requires a restart and new shaders must be prepared.",
          "RSX_SHADER_COMPILER", { {0, L"FXC"}, {1, L"DXC"} },
          [](const UiSettings& s) { return s.shader_dxc ? 1 : 0; },
          [](UiSettings& s, int v) { s.shader_dxc = v != 0; }, nullptr },
        { L"CONTROLLERS", L"PlayStation / other controllers",
          L"Read DualSense, DualShock, Switch and other controllers through SDL2.dll. Xbox "
          L"controllers work either way.",
          "PAD_NO_SDL", kOnOff,
          [](const UiSettings& s) { return s.sdl_controllers ? 1 : 0; },
          [](UiSettings& s, int v) { s.sdl_controllers = v != 0; }, nullptr },
        { L"CONTROLLERS", L"Keyboard as controller",
          L"Play with the keyboard when no controller is connected. The keys are on the "
          L"Keyboard page (Z Cross, X Circle, Enter Start, arrows ... unless changed there).",
          "PAD_NO_KEYBOARD", kOnOff,
          [](const UiSettings& s) { return s.keyboard ? 1 : 0; },
          [](UiSettings& s, int v) { s.keyboard = v != 0; },
          [](int v) { pad_set_keyboard_enabled(v); } },
        { L"CONTROLLERS", L"Mouse pointer in menus",
          L"Move the menus' arrow with the mouse: the highlight follows it, left click selects "
          L"and right click goes back. Any controller or keyboard button puts the arrow back on "
          L"the highlighted item. Menus only. Applies live.",
          "GT5P_MOUSE_POINTER", kOnOff,
          [](const UiSettings& s) { return s.mouse_pointer ? 1 : 0; },
          [](UiSettings& s, int v) { s.mouse_pointer = v != 0; },
          [](int v) { gt5p_mouse_set_enabled(v); } },
        { L"CONTROLLERS", L"Button prompts",
          L"The button symbols the game shows. Auto follows the controller in use: Xbox and "
          L"other pads, Switch pads and the keyboard get their own (Kenney's art); a "
          L"PlayStation pad keeps the game's.",
          "GT5P_GLYPHS", { {0, L"Auto"}, {1, L"PlayStation"}, {2, L"Xbox"}, {3, L"Nintendo"}, {4, L"Keyboard"} },
          [](const UiSettings& s) { return s.button_prompts; },
          [](UiSettings& s, int v) { s.button_prompts = v; },
          [](int v) { gt5p_glyphs_set_style(v); } },
        { L"CONTROLLERS", L"Modern controls",
          L"Changes the game's player-one assignments: R2/RT accelerate, L2/LT brake, Cross/A gear up and Square/X gear down. No restores these four defaults. Other assignments stay. Applies live; use the game's normal Save to keep it.",
          "PAD_MODERN_CONTROLS", { {0, L"No"}, {1, L"Yes"} },
          [](const UiSettings& s) { int v=gt5p_modern_controls_state(); return v<0?(int)s.modern_controls:v; },
          [](UiSettings& s, int v) { s.modern_controls = v != 0; },
          [](int v) { gt5p_modern_controls_request(v); } },
        { L"CONTROLLERS", L"Trigger dead zone",
          L"Removes the start of both triggers and rescales the remaining travel. Default 0% preserves existing input. Applies live.",
          "PAD_TRIGGER_DEADZONE", { {0, L"0%"}, {2, L"2%"}, {5, L"5%"}, {10, L"10%"}, {15, L"15%"}, {20, L"20%"} },
          [](const UiSettings& s) { return (int)s.trigger_deadzone; },
          [](UiSettings& s, int v) { s.trigger_deadzone = v; },
          [](int v) { pad_set_trigger_deadzone(v); } },
        { L"CONTROLLERS", L"Trigger response",
          L"Linear preserves existing response. Gentle gives finer control near rest; Quick reaches high pressure sooner. Both keep full travel. Applies live.",
          "PAD_TRIGGER_CURVE", { {0, L"Linear"}, {1, L"Gentle"}, {2, L"Quick"} },
          [](const UiSettings& s) { return (int)s.trigger_curve; },
          [](UiSettings& s, int v) { s.trigger_curve = v; },
          [](int v) { pad_set_trigger_curve(v); } },
        { L"CONTROLLERS", L"Look around (right stick)",
          L"The right stick turns the view while you drive: around the car in the chase view, like turning your head in the others. Let go and the view goes back. All around: pull back to look behind; the game no longer gets the right stick in races, so use another control if you accelerate or brake with it. With the next setting on, the stick works the RA menu while that is open, and the view waits. Applies live. From gt5-recomp.",
          "GT5P_FREE_LOOK", { {0, L"Off"}, {1, L"All around"}, {2, L"Left and right only"} },
          [](const UiSettings& s) { return s.free_look; },
          [](UiSettings& s, int v) { s.free_look = v; },
          [](int v) { gt5p_free_look_set(v); } },
        { L"CONTROLLERS", L"Right stick for RA",
          L"The right stick works the game's real-time adjustments (TCS, torque split, brake balance and so on) while their menu is open in a race: up and down choose, left and right change. Open the menu with the button set on the HOTKEYS page or in the game's own controller options. While it is closed the stick looks around, or is the D-Pad if Look around is off. Always: the D-Pad in menus too. Applies live.",
          "PAD_RS_DPAD", { {0, L"Off"}, {1, L"In race (RA)"}, {2, L"Always"} },
          [](const UiSettings& s) { return s.right_stick_dpad; },
          [](UiSettings& s, int v) { s.right_stick_dpad = v; },
          [](int v) { cellPad_set_rs_dpad(v); } },
        { L"FEEDBACK", L"DualSense triggers",
          L"Fixed gives both triggers steady resistance. Responsive follows the car in races: the brake firms up and pulses when ABS works or a wheel locks; the throttle flutters with wheelspin, kicks on a gear change and stutters on the limiter. If your triggers change gears, they click. Applies live.",
          "PAD_ADAPTIVE_TRIGGERS", { {0, L"Off"}, {1, L"Fixed"}, {2, L"Responsive"} },
          [](const UiSettings& s) { return (int)s.adaptive_triggers; },
          [](UiSettings& s, int v) { s.adaptive_triggers = v; },
          [](int v) { pad_set_adaptive_triggers(v); } },
        { L"FEEDBACK", L"DualSense trigger strength",
          L"Strength of DualSense adaptive trigger resistance and vibration pulses (Low, Medium, or Strong). Applies live.",
          "PAD_ADAPTIVE_STRENGTH", { {1, L"Low"}, {2, L"Medium"}, {3, L"Strong"} },
          [](const UiSettings& s) { return (int)s.adaptive_trigger_strength; },
          [](UiSettings& s, int v) { s.adaptive_trigger_strength = v; },
          [](int v) { pad_set_adaptive_strength(v); } },
        { L"FEEDBACK", L"DualSense haptics",
          L"In races, feel each wheel instead of plain vibration: kerbs and bumps on their own side, front tyres as a high buzz, rear tyres as a low rumble, grip going away, gear changes, landings and hits. USB or Bluetooth. Applies live.",
          "PAD_DS_HAPTICS", { {0, L"Off"}, {1, L"Light"}, {2, L"Medium"}, {3, L"Strong"} },
          [](const UiSettings& s) { return (int)s.dualsense_haptics; },
          [](UiSettings& s, int v) { s.dualsense_haptics = v; },
          [](int v) { pad_set_ds_haptics(v); if (v) pad_haptics_demo(); } },
        { L"FEEDBACK", L"DualSense lights",
          L"Rev counter turns the light bar from green to red with the engine and fills the five small lights, which blink when it is time to shift. Races only. Applies live.",
          "PAD_DS_LIGHTS", { {0, L"Normal"}, {1, L"Rev counter"} },
          [](const UiSettings& s) { return s.dualsense_lights ? 1 : 0; },
          [](UiSettings& s, int v) { s.dualsense_lights = v != 0; },
          [](int v) { pad_set_ds_lights(v); } },
        { L"FEEDBACK", L"Xbox trigger rumble",
          L"Experimental: sends the game's large/small motor commands to supported left/right Xbox trigger motors through SDL2. No ABS or wheel-slip telemetry. Applies live.",
          "PAD_TRIGGER_RUMBLE", kOnOff,
          [](const UiSettings& s) { return (int)s.trigger_rumble; },
          [](UiSettings& s, int v) { s.trigger_rumble = v; },
          [](int v) { pad_set_trigger_rumble(v); } },
        { L"FEEDBACK", L"SDL controller vibration",
          L"Game: the game's own vibration; also turn it on in the game's controller options. From the car: in races, the small motor plays the front tyres and the large one the rear, with kerbs, gear changes and hits. Bluetooth DualSense uses enhanced reports; power cycle it before using DirectInput in another app if needed. Applies live.",
          "PAD_SDL_RUMBLE", { {0, L"Off"}, {1, L"Game"}, {2, L"From the car"} },
          [](const UiSettings& s) { return (int)s.sdl_rumble; },
          [](UiSettings& s, int v) { s.sdl_rumble = v; },
          [](int v) { pad_set_sdl_rumble(v); } },
        { L"FEEDBACK", L"Menu vibration",
          L"A short pulse in the controller at each step in this page, and a firmer one when something is chosen. Works with the game's vibration switched off. A PlayStation controller over Bluetooth needs DualSense triggers, haptics, lights or vibration switched on as well. Applies live.",
          "PAD_MENU_HAPTICS", { {0, L"Off"}, {1, L"Light"}, {2, L"Medium"}, {3, L"Strong"} },
          [](const UiSettings& s) { return s.menu_haptics; },
          [](UiSettings& s, int v) { s.menu_haptics = v; },
          [](int v) { pad_set_menu_haptics(v); } },
        { L"HOTKEYS", L"Speed toggle (keyboard)",
          L"Keyboard key that cycles game speed (1x / 2x / 3x) in the game window. Default F2; any key name can also be set in gt5p_settings.toml (speed_hotkey_key). Applies live.",
          "GT5P_SPEED_KEY", { {VK_F2, L"F2"}, {VK_F4, L"F4"}, {VK_F5, L"F5"}, {VK_F6, L"F6"},
                              {VK_F7, L"F7"}, {VK_TAB, L"Tab"}, {VK_OEM_3, L"Backquote"}, {0, L"Off"} },
          [](const UiSettings& s) { return s.speed_hotkey_key; },
          [](UiSettings& s, int v) { s.speed_hotkey_key = v; },
          [](int v) { InterlockedExchange(&s_speed_key, v); } },
        { L"HOTKEYS", L"Speed toggle (controller)",
          L"Controller button that cycles game speed (1x / 2x / 3x) while playing, like F2 on the keyboard. A single button still does its job in the game too; of two pressed together, the game never sees the second. Applies live.",
          "GT5P_SPEED_PAD", kPadHotkeys,
          [](const UiSettings& s) { return s.speed_hotkey_pad; },
          [](UiSettings& s, int v) { s.speed_hotkey_pad = v; },
          [](int v) { InterlockedExchange(&s_speed_pad, v); } },
        { L"HOTKEYS", L"Leave the pit (controller)",
          L"Ends the refuelling in a pit stop: the car leaves at once with the fuel it has by then. Does nothing outside a pit stop. Applies live.",
          "GT5P_PIT_GO_PAD", kPadHotkeys,
          [](const UiSettings& s) { return s.pit_go_pad; },
          [](UiSettings& s, int v) { s.pit_go_pad = v; },
          [](int v) { InterlockedExchange(&s_pit_pad, v); } },
        { L"HOTKEYS", L"AI driver (keyboard)",
          L"Keyboard key that lets the game's own racing AI drive your car, and gives it back when pressed again. Works at any point in a race. Default F7. Applies live.",
          "GT5P_AI_DRIVER_KEY", { {VK_F7, L"F7"}, {VK_F5, L"F5"}, {VK_F6, L"F6"}, {0, L"Off"} },
          [](const UiSettings& s) { return s.ai_driver_key; },
          [](UiSettings& s, int v) { s.ai_driver_key = v; },
          [](int v) { InterlockedExchange(&s_ai_key, v); } },
        { L"HOTKEYS", L"AI driver (controller)",
          L"Controller buttons that hand your car to the game's own racing AI and take it back, like F7 on the keyboard. Applies live.",
          "GT5P_AI_DRIVER_PAD", kPadHotkeys,
          [](const UiSettings& s) { return s.ai_driver_pad; },
          [](UiSettings& s, int v) { s.ai_driver_pad = v; },
          [](int v) { InterlockedExchange(&s_ai_pad, v); } },
        { L"HOTKEYS", L"RA menu (controller)",
          L"Controller buttons that open and close the game's real-time adjustments in a race: TCS, torque split, brake balance and what else the car has. It closes by itself after ten seconds without a press. To adjust with the right stick, turn on Right stick for RA on the CONTROLLERS page. Applies live.",
          "GT5P_RA_PAD", kPadHotkeys,
          [](const UiSettings& s) { return s.ra_menu_pad; },
          [](UiSettings& s, int v) { s.ra_menu_pad = v; },
          [](int v) { InterlockedExchange(&s_ra_pad, v); } },
        { L"HOTKEYS", L"RA menu (keyboard)",
          L"Keyboard key that opens and closes the game's real-time adjustments in a race. Applies live.",
          "GT5P_RA_KEY", { {0, L"Off"}, {VK_F5, L"F5"}, {VK_F6, L"F6"}, {VK_TAB, L"Tab"}, {'R', L"R"} },
          [](const UiSettings& s) { return s.ra_menu_key; },
          [](UiSettings& s, int v) { s.ra_menu_key = v; },
          [](int v) { InterlockedExchange(&s_ra_key, v); } },
        { L"HOTKEYS", L"Ray tracing (keyboard)",
          L"Keyboard key that turns ray tracing off and on again while playing. Default F4. Applies live.",
          "GT5P_RT_KEY", { {VK_F4, L"F4"}, {VK_F5, L"F5"}, {VK_F6, L"F6"}, {VK_F7, L"F7"}, {0, L"Off"} },
          [](const UiSettings& s) { return s.ray_tracing_key; },
          [](UiSettings& s, int v) { s.ray_tracing_key = v; },
          [](int v) { InterlockedExchange(&s_rt_key, v); } },
        { L"HOTKEYS", L"Ray tracing (controller)",
          L"Controller buttons that turn ray tracing off and on again while playing. Applies live.",
          "GT5P_RT_PAD", kPadHotkeys,
          [](const UiSettings& s) { return s.ray_tracing_pad; },
          [](UiSettings& s, int v) { s.ray_tracing_pad = v; },
          [](int v) { InterlockedExchange(&s_rt_pad, v); } },
        { L"HOTKEYS", L"Save picture (keyboard)",
          L"Saves the game's picture as a PNG in Pictures\\Tourline 5, at the resolution the game is drawn at and without this page or other messages. Works in races, replays, Photo Mode and menus. Default F12. Applies live.",
          "GT5P_PICTURE_KEY", { {VK_F12, L"F12"}, {VK_F5, L"F5"}, {VK_F6, L"F6"}, {VK_F11, L"F11"}, {0, L"Off"} },
          [](const UiSettings& s) { return s.picture_key; },
          [](UiSettings& s, int v) { s.picture_key = v; },
          [](int v) { InterlockedExchange(&s_pic_key, v); } },
        { L"HOTKEYS", L"Save picture (controller)",
          L"Controller buttons that save the game's picture, like F12 on the keyboard. Applies live.",
          "GT5P_PICTURE_PAD", kPadHotkeys,
          [](const UiSettings& s) { return s.picture_pad; },
          [](UiSettings& s, int v) { s.picture_pad = v; },
          [](int v) { InterlockedExchange(&s_pic_pad, v); } },
        { L"HOTKEYS", L"VR recenter (keyboard)",
          L"Keyboard key that recenters your seated VR view straight ahead in the cockpit and menus. Default F6. Applies live.",
          "GT5P_VR_RECENTER_KEY", { {VK_F6, L"F6"}, {VK_F5, L"F5"}, {VK_F8, L"F8"}, {VK_HOME, L"Home"}, {0, L"Off"} },
          [](const UiSettings& s) { return s.vr_recenter_key; },
          [](UiSettings& s, int v) { s.vr_recenter_key = v; },
          [](int v) { InterlockedExchange(&s_vr_recenter_key, v); } },
        { L"HOTKEYS", L"VR recenter (controller)",
          L"Controller buttons that recenter your seated VR view while driving or in menus. Applies live.",
          "GT5P_VR_RECENTER_PAD", kPadHotkeys,
          [](const UiSettings& s) { return s.vr_recenter_pad; },
          [](UiSettings& s, int v) { s.vr_recenter_pad = v; },
          [](int v) { InterlockedExchange(&s_vr_recenter_pad, v); } },
        { L"WHEEL", L"Steering wheel",
          L"A steering wheel (Logitech, Thrustmaster, Fanatec and others) is shown to the game as a "
          L"Logitech G27, with force feedback. Plug it in before starting; a controller or the keyboard "
          L"still works alongside. Restart to apply.",
          "PS3_WHEEL", kOnOff,
          [](const UiSettings& s) { return s.wheel ? 1 : 0; },
          [](UiSettings& s, int v) { s.wheel = v != 0; }, nullptr },
        { L"WHEEL", L"Wheel preset",
          L"Quick axis and button layout for common wheels. Auto detects Logitech G29/G920/G27 and "
          L"Thrustmaster by USB ID; fine-tune individual axes and buttons on the Wheel map tab. Applies live.",
          nullptr, { {kPresetAuto, L"Auto (by model)"}, {kPresetG29, L"Logitech G29 / G923 PS"},
                     {kPresetG920, L"Logitech G920 / G923 Xbox"}, {kPresetG27, L"Logitech G25 / G27 / DFGT"},
                     {kPresetThrustmaster, L"Thrustmaster (separate)"}, {kPresetCustom, L"Custom"} },
          [](const UiSettings& s) { return wheel_preset_id(s.wheel_preset); },
          [](UiSettings& s, int v) { wheel_apply_preset_values(s, v); },
          [](int) { /* pushed in set_value via wheel_host_set_map */ } },
        { L"WHEEL", L"Wheel rotation",
          L"Degrees your wheel turns lock to lock, as set in its own software (Logitech G HUB: 900). "
          L"The game sets each car's own rotation from this. Restart to apply.",
          "PS3_WHEEL_RANGE", { {270, L"270"}, {360, L"360"}, {540, L"540"}, {720, L"720"}, {900, L"900"}, {1080, L"1080"} },
          [](const UiSettings& s) { return s.wheel_range; },
          [](UiSettings& s, int v) { s.wheel_range = v; }, nullptr },
        { L"WHEEL", L"Force feedback strength",
          L"How hard the game's forces push, from Off to 100%. The game's own Options also has a "
          L"force feedback setting; both apply. Applies live.",
          "PS3_WHEEL_FFB", { {0, L"Off"}, {10, L"10%"}, {20, L"20%"}, {30, L"30%"}, {40, L"40%"}, {50, L"50%"},
                             {60, L"60%"}, {70, L"70%"}, {80, L"80%"}, {90, L"90%"}, {100, L"100%"} },
          [](const UiSettings& s) { return s.ffb_strength; },
          [](UiSettings& s, int v) { s.ffb_strength = v; },
          [](int v) { wheel_ffb_apply(kFfbGain, v); } },
        { L"WHEEL", L"Force direction",
          L"Inverted if the wheel pulls away from the centre in a corner instead of towards it. Applies live.",
          "PS3_WHEEL_FFB_INVERT", { {0, L"Normal"}, {1, L"Inverted"} },
          [](const UiSettings& s) { return s.ffb_invert ? 1 : 0; },
          [](UiSettings& s, int v) { s.ffb_invert = v != 0; },
          [](int v) { wheel_ffb_apply(kFfbInvert, v); } },
        { L"WHEEL", L"Centring and damping",
          L"The game's centring spring, damping and friction, as a share of what it asks for. Lower "
          L"makes the wheel lighter at low speed and in the menus. Applies live.",
          "PS3_WHEEL_FFB_SPRING", { {0, L"Off"}, {25, L"25%"}, {50, L"50%"}, {75, L"75%"}, {100, L"100%"},
                                    {125, L"125%"}, {150, L"150%"}, {200, L"200%"} },
          [](const UiSettings& s) { return s.ffb_springs; },
          [](UiSettings& s, int v) { s.ffb_springs = v; },
          [](int v) { wheel_ffb_apply(kFfbSpring, v); } },
        { L"WHEEL", L"Minimum force",
          L"Lifts small steering forces to at least this much, so gear and belt wheels (G29, G920, T300) "
          L"don't hide them in their own friction. Off for direct-drive wheels. Applies live.",
          "PS3_WHEEL_FFB_MIN", { {0, L"Off"}, {5, L"5%"}, {10, L"10%"}, {15, L"15%"}, {20, L"20%"}, {30, L"30%"} },
          [](const UiSettings& s) { return s.ffb_min_force; },
          [](UiSettings& s, int v) { s.ffb_min_force = v; },
          [](int v) { wheel_ffb_apply(kFfbMin, v); } },
        { L"WHEEL", L"Pause forces in background",
          L"No forces while this page is open or the game window is not in front, so the wheel never "
          L"pulls while you are elsewhere. Applies live.",
          "PS3_WHEEL_FFB_MUTE", kOnOff,
          [](const UiSettings& s) { return s.ffb_pause ? 1 : 0; },
          [](UiSettings& s, int v) { s.ffb_pause = v != 0; },
          [](int v) { wheel_host_set_ffb_mute(v); } },
        WMAP_AXIS(0, L"Steer axis"), WMAP_AXIS(1, L"Throttle"), WMAP_AXIS(2, L"Brake"), WMAP_AXIS(3, L"Clutch"),
        WMAP_BTN(4, L"Shift Up (R1)"), WMAP_BTN(5, L"Shift Down (L1)"), WMAP_BTN(6, L"Cross"), WMAP_BTN(7, L"Circle"),
        WMAP_BTN(8, L"Square"), WMAP_BTN(9, L"Triangle"), WMAP_BTN(10, L"L2"), WMAP_BTN(11, L"R2"),
        WMAP_BTN(12, L"L3"), WMAP_BTN(13, L"R3"), WMAP_BTN(14, L"Start"), WMAP_BTN(15, L"Select"),
        WMAP_BTN(16, L"D-Pad Up"), WMAP_BTN(17, L"D-Pad Down"), WMAP_BTN(18, L"D-Pad Left"), WMAP_BTN(19, L"D-Pad Right"),
        WMAP_BTN(20, L"Gear 1"), WMAP_BTN(21, L"Gear 2"), WMAP_BTN(22, L"Gear 3"), WMAP_BTN(23, L"Gear 4"),
        WMAP_BTN(24, L"Gear 5"), WMAP_BTN(25, L"Gear 6"), WMAP_BTN(26, L"Reverse"),
        KEY_ITEM(0, L"Cross"),  KEY_ITEM(1, L"Circle"), KEY_ITEM(2, L"Square"), KEY_ITEM(3, L"Triangle"),
        KEY_ITEM(4, L"L1"),     KEY_ITEM(5, L"R1"),     KEY_ITEM(6, L"L2"),     KEY_ITEM(7, L"R2"),
        KEY_ITEM(8, L"L3"), KEY_ITEM(9, L"R3"), KEY_ITEM(10, L"Start"), KEY_ITEM(11, L"Select"),
        KEY_ITEM(12, L"Up"),    KEY_ITEM(13, L"Down"),  KEY_ITEM(14, L"Left"),  KEY_ITEM(15, L"Right"),
        { L"GAME", L"Game version",
          L"Restart into an installed version. Each keeps separate game data, saves and shaders. Set 2.11 up through the launcher before switching.",
          "GT5P_GAME_VERSION", {{104,L"GT5 01.04"},{211,L"GT5 2.11"}},
          [](const UiSettings& s) { return s.launcher_version; },
          [](UiSettings& s,int v) { s.launcher_version=v; }, nullptr },
        { L"GAME", L"Language",
          L"PS3 system language for GT5 menus and text (US disc: English, Japanese, French, Spanish, Portuguese). Restart to apply.",
          "PS3_SYSTEM_LANG", {{1, L"English"}, {0, L"Japanese"}, {2, L"French"}, {3, L"Spanish"}, {7, L"Portuguese"}, {17, L"Portuguese (BR)"}},
          [](const UiSettings& s) { return s.language; },
          [](UiSettings& s, int v) { s.language = v; }, nullptr },
        { L"GAME", L"Mod",
          L"A data mod loaded over this version's game data, such as GT5 Master Mod on 2.11. "
          L"Off is the unmodded game; your installed data is never changed. Mods installs or "
          L"removes them. Turning one on keeps a copy of your save first. Restart to apply.",
          "GT5P_MOD", mod_choices(),
          [](const UiSettings& s) { return s.launcher_mod; },
          [](UiSettings& s, int v) { s.launcher_mod = v; }, nullptr },

        { L"GAME", L"Player name",
          L"The PS3 user name the game shows (GT Life, profile). Cross or Enter, then type: 1 to 16 "
          L"letters, digits, spaces or . - _ '. Enter keeps it, Escape cancels. Empty is \"User\". "
          L"Takes effect after a restart.",
          "PS3_USER_NAME", {},
          [](const UiSettings& s) { return name_value(s.player_name); },
          [](UiSettings&, int) {}, nullptr, -1, -1, true },
        { L"GAME", L"Skip opening movie",
          L"Press through the opening movie as soon as it starts. It only plays when the TV "
          L"content is installed.",
          "PAD_SKIP_MOVIE", kOnOff,
          [](const UiSettings& s) { return s.skip_movie ? 1 : 0; },
          [](UiSettings& s, int v) { s.skip_movie = v != 0; }, nullptr },
        { L"GAME", L"Smooth colour",
          L"Render at 16 bits per channel and drop the game's dither noise: dark areas are "
          L"clean, without banding. Off is the game's own 8-bit picture with its noise. Takes "
          L"effect after a restart.",
          "RSX_HIGH_PRECISION", kOnOff,
          [](const UiSettings& s) { return s.smooth_colour ? 1 : 0; },
          [](UiSettings& s, int v) { s.smooth_colour = v != 0; }, nullptr },
        { L"GAME", L"Texture filtering",
          L"Anisotropic filtering keeps the road, kerbs and boards sharp into the distance; the "
          L"game's own is trilinear, which blurs surfaces seen at a slant. Takes effect after a "
          L"restart.",
          "RSX_ANISO", { {1, L"Trilinear"}, {4, L"4x anisotropic"}, {8, L"8x anisotropic"}, {16, L"16x anisotropic"} },
          [](const UiSettings& s) { return s.anisotropy; },
          [](UiSettings& s, int v) { s.anisotropy = v; }, nullptr },
        { L"GAME", L"Replay motion blur",
          L"GT5's replay motion blur pass. Turn off to remove replay smear and ghosting, especially with DLSS/FSR or Frame Generation. Applies live.",
          "GT5P_MOTION_BLUR", kOnOff,
          [](const UiSettings& s) { return s.motion_blur ? 1 : 0; },
          [](UiSettings& s, int v) { s.motion_blur = v != 0; },
          [](int v) { gt5p_patches_set_motion_blur(v != 0); } },
        { L"GAME", L"Depth of field",
          L"GT5's defocus blur pass in replays and cameras. Turn off to remove out-of-focus blur. Applies live.",
          "GT5P_DEPTH_OF_FIELD", kOnOff,
          [](const UiSettings& s) { return s.depth_of_field ? 1 : 0; },
          [](UiSettings& s, int v) { s.depth_of_field = v != 0; },
          [](int v) { gt5p_patches_set_depth_of_field(v != 0); } },
        { L"DETAIL", L"Automatic detail",
          L"While a race cannot hold its frame rate, lowers the least visible detail step by step "
          L"(far cars, shadows, reflections, crowd) and gives it back when there is room. With DLSS, FSR "
          L"or XeSS on and a graphics card that is too slow, it also draws the 3D picture smaller, down to "
          L"Performance. Never raises what you set lower below. Applies live.",
          "GT5P_AUTO_DETAIL", kOnOff,
          [](const UiSettings& s) { return s.auto_detail ? 1 : 0; },
          [](UiSettings& s, int v) { s.auto_detail = v != 0; },
          [](int v) { gt5p_autodetail_enable(v != 0); } },
        { L"DETAIL", L"Detail preset",
          L"Sets the rows below together. Handheld is for a Steam Deck, ROG Ally or a four-core PC. "
          L"Applies live.",
          "GT5P_DETAIL_PRESET", { {0, L"Game"}, {1, L"Balanced"}, {2, L"Light"}, {3, L"Handheld"}, {-1, L"Custom"} },
          [](const UiSettings& s) { return gt5p_detail_preset_of(s); },
          [](UiSettings& s, int v) { gt5p_detail_preset_set(s, v); },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Car detail",
          L"Distance at which cars switch to simpler models (100% = game default). Lower values "
          L"(50%, 25%) cut CPU work in full-field races; higher values (200%, 400%) reduce pop-in. "
          L"Applies live.",
          "GT5P_CAR_DETAIL", { {10, L"10%"}, {25, L"25%"}, {50, L"50%"}, {75, L"75%"},
                               {100, L"100% (Default)"}, {150, L"150%"}, {200, L"200%"}, {300, L"300%"}, {400, L"400%"} },
          [](const UiSettings& s) { return s.car_detail; },
          [](UiSettings& s, int v) { s.car_detail = v; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Track detail",
          L"Distance at which track objects switch to simpler models (100% = game default). "
          L"Independent of Car detail. Applies live.",
          "GT5P_TRACK_DETAIL", { {10, L"10%"}, {25, L"25%"}, {50, L"50%"}, {75, L"75%"},
                                 {100, L"100% (Default)"}, {150, L"150%"}, {200, L"200%"}, {300, L"300%"}, {400, L"400%"} },
          [](const UiSettings& s) { return s.track_detail; },
          [](UiSettings& s, int v) { s.track_detail = v; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Simplest models",
          L"Forces every car and track model to its lowest-detail LOD (GT5 forceRoughestLOD) "
          L"for maximum CPU savings on slow PCs. Applies live.",
          "GT5P_SIMPLEST_MODELS", kOnOff,
          [](const UiSettings& s) { return s.simplest_models ? 1 : 0; },
          [](UiSettings& s, int v) { s.simplest_models = v != 0; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Cars in shadows",
          L"Draw cars into the sun shadow map. Turning this off skips car shadow passes while "
          L"keeping track shadows. Applies live.",
          "GT5P_CAR_SHADOWS", kOnOff,
          [](const UiSettings& s) { return s.car_shadows ? 1 : 0; },
          [](UiSettings& s, int v) { s.car_shadows = v != 0; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Cars in reflections",
          L"Draw other cars into the dynamic environment-map reflection pass (track reflections "
          L"stay on). Turning this off cuts CPU work in multi-car races. Applies live.",
          "GT5P_CAR_REFLECTIONS", kOnOff,
          [](const UiSettings& s) { return s.car_reflections ? 1 : 0; },
          [](UiSettings& s, int v) { s.car_reflections = v != 0; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Shadow distance",
          L"Percent of the sun shadow's far distance on tracks (100% = game default). Lowering "
          L"it reduces shadow-pass draw work. Applies live.",
          "GT5P_SHADOW_DIST", { {10, L"10%"}, {25, L"25%"}, {50, L"50%"}, {75, L"75%"}, {100, L"100% (Default)"} },
          [](const UiSettings& s) { return s.shadow_dist; },
          [](UiSettings& s, int v) { s.shadow_dist = v; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Shadow cascades",
          L"Maximum sun shadow map cascades (Auto = game default; 0 = single map). Fewer "
          L"cascades cut shadow-pass CPU cost. Applies live.",
          "GT5P_SHADOW_CASCADES", { {-1, L"Auto"}, {0, L"0 (Single)"}, {1, L"1"}, {2, L"2"}, {3, L"3"}, {4, L"4"} },
          [](const UiSettings& s) { return s.shadow_cascades; },
          [](UiSettings& s, int v) { s.shadow_cascades = v; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Simple cars in shadows",
          L"Draws the cars' simplest models into the sun shadow map only; the cars themselves stay as "
          L"they are. Hard to see, and saves work in full fields. Applies live.",
          "GT5P_CAR_SHADOW_SIMPLE", kOnOff,
          [](const UiSettings& s) { return s.car_shadow_simple ? 1 : 0; },
          [](UiSettings& s, int v) { s.car_shadow_simple = v != 0; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Reflection refresh",
          L"The cars' reflections are a cube of six pictures of the track. All six are redrawn every "
          L"frame in the game; fewer a frame saves a lot of work and only lags a little. Applies live.",
          "GT5P_REFLECT_FACES", { {6, L"6 a frame (Default)"}, {3, L"3 a frame"}, {2, L"2 a frame"}, {1, L"1 a frame"} },
          [](const UiSettings& s) { return s.reflect_faces; },
          [](UiSettings& s, int v) { s.reflect_faces = v; },
          [](int) { /* pushed in set_value */ } },
        { L"DETAIL", L"Reflection sharpness",
          L"The size of the pictures the cars reflect. Auto = twice the game's on graphics cards with 6 GB "
          L"or more, the game's on others and with ray tracing. 4x costs graphics power and about 140 MB. Applies live.",
          "RSX_REFLECTION_SCALE", { {0, L"Auto (Default)"}, {1, L"As the game"}, {2, L"2x"}, {4, L"4x"} },
          [](const UiSettings& s) { return s.reflection_scale; },
          [](UiSettings& s, int v) { s.reflection_scale = v; },
          [](int v) { rsx_d3d12_set_reflection_scale(v); } },
        { L"DETAIL", L"Shadow sharpness",
          L"The size of the pictures the game draws its shadows into. Auto = twice the game's on graphics "
          L"cards with 6 GB or more, the game's on others. 4x costs graphics power and about 130 MB. Applies live.",
          "RSX_SHADOW_SCALE", { {0, L"Auto (Default)"}, {1, L"As the game"}, {2, L"2x"}, {4, L"4x"} },
          [](const UiSettings& s) { return s.shadow_scale; },
          [](UiSettings& s, int v) { s.shadow_scale = v; },
          [](int v) { rsx_d3d12_set_shadow_scale(v); } },
        { L"DETAIL", L"Smoke and dust",
          L"Thick tyre smoke, dust and spray are drawn small and stretched over the screen in the game. "
          L"Auto = about as sharp as the 3D picture, a little less on built-in graphics. Applies live.",
          "RSX_SMOKE_SCALE", { {0, L"Auto (Default)"}, {1, L"As the game"}, {2, L"Up to 2x"}, {4, L"Full"} },
          [](const UiSettings& s) { return s.smoke_scale; },
          [](UiSettings& s, int v) { s.smoke_scale = v; },
          [](int v) { rsx_d3d12_set_smoke_scale(v); } },
        { L"DETAIL", L"Spray and dust distance",
          L"How far away cars still throw up spray, dust and tyre smoke. In the game most of it is gone "
          L"at 130 m, which shows in replays and in the rain. Applies live.",
          "GT5P_SPRAY_DISTANCE", { {100, L"As the game"}, {150, L"1.5x"}, {200, L"2x"}, {300, L"3x"}, {400, L"4x"} },
          [](const UiSettings& s) { return s.spray_distance; },
          [](UiSettings& s, int v) { s.spray_distance = v; },
          [](int v) { gt5p_spray_set(v); } },
        { L"DETAIL", L"Light shadows",
          L"How many of a track's extra lights (floodlights, headlights at night) cast shadows. "
          L"Auto = game default. Applies live.",
          "GT5P_LIGHT_SHADOWS", { {-1, L"Auto"}, {0, L"0"}, {1, L"1"}, {2, L"2"}, {4, L"4"} },
          [](const UiSettings& s) { return s.light_shadows; },
          [](UiSettings& s, int v) { s.light_shadows = v; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Crowd",
          L"The spectators beside the track. Applies live.",
          "GT5P_CROWD", kOnOff,
          [](const UiSettings& s) { return s.crowd ? 1 : 0; },
          [](UiSettings& s, int v) { s.crowd = v != 0; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Cockpit glass effects",
          L"Rain drops and dirt running over the windows in the cockpit view. Applies live.",
          "GT5P_WINDOW_FX", kOnOff,
          [](const UiSettings& s) { return s.window_fx ? 1 : 0; },
          [](UiSettings& s, int v) { s.window_fx = v != 0; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"DETAIL", L"Mirror in bumper view",
          L"The rear-view mirror at the top of the bumper view. It draws the cars and track behind "
          L"you again every frame. Applies live.",
          "GT5P_MIRROR", kOnOff,
          [](const UiSettings& s) { return s.mirror ? 1 : 0; },
          [](UiSettings& s, int v) { s.mirror = v != 0; },
          [](int) { /* pushed in set_value via gt5p_lod_apply */ } },
        { L"COCKPIT", L"Cockpit FOV mode",
          L"Absolute sets the cockpit view's field of view itself, the same for every car (the "
          L"number FOV calculators give). Relative adds degrees to the game's own, which keeps the "
          L"game's differences between cars. Only the cockpit view changes. Applies live. From "
          L"gt5-recomp.",
          "GT5P_COCKPIT_FOV_MODE", { {0, L"Absolute"}, {1, L"Relative"} },
          [](const UiSettings& s) { return s.cockpit_fov_relative ? 1 : 0; },
          [](UiSettings& s, int v) { s.cockpit_fov_relative = v != 0; },
          [](int v) { gt5p_cockpit_fov_set_relative(v != 0); } },
        { L"COCKPIT", L"Cockpit field of view",
          L"The view from the driver's seat, in degrees top to bottom (vertical); the side-to-side "
          L"angle at 16:9 is in brackets, and is wider at 21:9. Game default keeps the game's own, "
          L"which varies by car. Only the cockpit view changes; bumper, roof and chase views stay "
          L"as they are. Applies live.",
          "GT5P_COCKPIT_FOV_DEG", { {0, L"Game default"},
                                    {35, L"35\u00B0 (59\u00B0 at 16:9)"}, {40, L"40\u00B0 (66\u00B0 at 16:9)"},
                                    {45, L"45\u00B0 (73\u00B0 at 16:9)"}, {50, L"50\u00B0 (79\u00B0 at 16:9)"},
                                    {55, L"55\u00B0 (86\u00B0 at 16:9)"}, {60, L"60\u00B0 (91\u00B0 at 16:9)"},
                                    {65, L"65\u00B0 (97\u00B0 at 16:9)"}, {70, L"70\u00B0 (102\u00B0 at 16:9)"},
                                    {80, L"80\u00B0 (112\u00B0 at 16:9)"}, {90, L"90\u00B0 (121\u00B0 at 16:9)"} },
          [](const UiSettings& s) { return s.cockpit_fov_deg; },
          [](UiSettings& s, int v) { s.cockpit_fov_deg = v; },
          [](int v) { gt5p_cockpit_fov_set_deg(v); } },
        { L"COCKPIT", L"Cockpit field of view",
          L"Degrees added to the game's own cockpit field of view, top to bottom (negative is "
          L"narrower). The game's own varies by car, and stays different between cars. Only the "
          L"cockpit view changes; bumper, roof and chase views stay as they are. Applies live.",
          "GT5P_COCKPIT_FOV_ADD", { {-10, L"10\u00B0 narrower"}, {-5, L"5\u00B0 narrower"}, {0, L"Game default"},
                                    {5, L"5\u00B0 wider"}, {10, L"10\u00B0 wider"}, {15, L"15\u00B0 wider"},
                                    {20, L"20\u00B0 wider"}, {25, L"25\u00B0 wider"}, {30, L"30\u00B0 wider"},
                                    {40, L"40\u00B0 wider"} },
          [](const UiSettings& s) { return s.cockpit_fov_add; },
          [](UiSettings& s, int v) { s.cockpit_fov_add = v; },
          [](int v) { gt5p_cockpit_fov_set_add(v); } },
        { L"COCKPIT", L"Seat height",
          L"Moves the driver's eyes up or down in the cockpit view, for every car. Applies live.",
          "GT5P_SEAT_HEIGHT", { {-15, L"15 cm lower"}, {-12, L"12 cm lower"}, {-10, L"10 cm lower"}, {-8, L"8 cm lower"}, {-6, L"6 cm lower"}, {-4, L"4 cm lower"}, {-2, L"2 cm lower"}, {0, L"The game's"}, {2, L"2 cm higher"}, {4, L"4 cm higher"}, {6, L"6 cm higher"}, {8, L"8 cm higher"}, {10, L"10 cm higher"}, {12, L"12 cm higher"}, {15, L"15 cm higher"}, {20, L"20 cm higher"}, {25, L"25 cm higher"} },
          [](const UiSettings& s) { return s.seat_height; },
          [](UiSettings& s, int v) { s.seat_height = v; },
          [](int v) { gt5p_seat_set(0, v); } },
        { L"COCKPIT", L"Seat position",
          L"Moves the driver's eyes toward the windscreen or back. Far forward, parts of the dashboard can disappear at the edge of the picture. Applies live.",
          "GT5P_SEAT_FORWARD", { {-25, L"25 cm back"}, {-20, L"20 cm back"}, {-15, L"15 cm back"}, {-12, L"12 cm back"}, {-9, L"9 cm back"}, {-6, L"6 cm back"}, {-3, L"3 cm back"}, {0, L"The game's"}, {3, L"3 cm forward"}, {6, L"6 cm forward"}, {9, L"9 cm forward"}, {12, L"12 cm forward"}, {15, L"15 cm forward"}, {20, L"20 cm forward"}, {25, L"25 cm forward"} },
          [](const UiSettings& s) { return s.seat_forward; },
          [](UiSettings& s, int v) { s.seat_forward = v; },
          [](int v) { gt5p_seat_set(1, v); } },
        { L"COCKPIT", L"Seat side",
          L"Moves the driver's eyes left or right. Applies live.",
          "GT5P_SEAT_SIDE", { {-20, L"20 cm left"}, {-15, L"15 cm left"}, {-10, L"10 cm left"}, {-8, L"8 cm left"}, {-6, L"6 cm left"}, {-4, L"4 cm left"}, {-2, L"2 cm left"}, {0, L"The game's"}, {2, L"2 cm right"}, {4, L"4 cm right"}, {6, L"6 cm right"}, {8, L"8 cm right"}, {10, L"10 cm right"}, {15, L"15 cm right"}, {20, L"20 cm right"} },
          [](const UiSettings& s) { return s.seat_side; },
          [](UiSettings& s, int v) { s.seat_side = v; },
          [](int v) { gt5p_seat_set(2, v); } },
        { L"COCKPIT", L"View tilt",
          L"Tilts the cockpit view up or down, to see more road or more of the dials. Applies live.",
          "GT5P_SEAT_TILT", { {-15, L"15\u00B0 down"}, {-12, L"12\u00B0 down"}, {-10, L"10\u00B0 down"}, {-8, L"8\u00B0 down"}, {-6, L"6\u00B0 down"}, {-4, L"4\u00B0 down"}, {-2, L"2\u00B0 down"}, {0, L"The game's"}, {2, L"2\u00B0 up"}, {4, L"4\u00B0 up"}, {6, L"6\u00B0 up"}, {8, L"8\u00B0 up"}, {10, L"10\u00B0 up"}, {12, L"12\u00B0 up"}, {15, L"15\u00B0 up"} },
          [](const UiSettings& s) { return s.seat_tilt; },
          [](UiSettings& s, int v) { s.seat_tilt = v; },
          [](int v) { gt5p_seat_set(3, v); } },
        { L"RACE DISPLAY", L"Layout",
          L"The game's own race display, or yours: every part below can be moved, made larger or smaller, or left out. Applies live, best seen in a race.",
          "GT5P_HUD", { {0, L"The game's"}, {1, L"Your own"} },
          [](const UiSettings& s) { return s.race_display_own ? 1 : 0; },
          [](UiSettings& s, int v) { s.race_display_own = v != 0; },
          [](int) { hud_apply(); } },
        { L"RACE DISPLAY", L"Part",
          L"The part of the race display that the settings below are for. The dials can be moved all together and one by one. The map of the whole track is a second map: turn it on before a race.",
          "GT5P_HUD", hud_part_choices(),
          [](const UiSettings& s) { return s.hud_part; },
          [](UiSettings& s, int v) { s.hud_part = v; },
          [](int) { hud_apply(); } },
        { L"RACE DISPLAY", L"Show part",
          L"Off leaves the chosen part out.",
          "GT5P_HUD", kOnOff,
          [](const UiSettings& s) { return hud_of(s).show; },
          [](UiSettings& s, int v) { hud_set(s, [&](GT5PHudPart& p) { p.show = v; }); },
          [](int) { hud_apply(); } },
        { L"RACE DISPLAY", L"Left or right",
          L"Moves the chosen part. The numbers are for a picture 1920 wide, whatever yours is.",
          "GT5P_HUD", hud_move_choices(1920, L"left", L"right"),
          [](const UiSettings& s) { return hud_of(s).x; },
          [](UiSettings& s, int v) { hud_set(s, [&](GT5PHudPart& p) { p.x = v; }); },
          [](int) { hud_apply(); } },
        { L"RACE DISPLAY", L"Up or down",
          L"Moves the chosen part. The numbers are for a picture 1080 high, whatever yours is.",
          "GT5P_HUD", hud_move_choices(1080, L"up", L"down"),
          [](const UiSettings& s) { return hud_of(s).y; },
          [](UiSettings& s, int v) { hud_set(s, [&](GT5PHudPart& p) { p.y = v; }); },
          [](int) { hud_apply(); } },
        { L"RACE DISPLAY", L"Size",
          L"Makes the chosen part larger or smaller. It grows from the edge of the picture it sits at, a single dial from its middle.",
          "GT5P_HUD", hud_size_choices(),
          [](const UiSettings& s) { return hud_of(s).size; },
          [](UiSettings& s, int v) { hud_set(s, [&](GT5PHudPart& p) { p.size = v; }); },
          [](int) { hud_apply(); } },
        { L"PATCHES", L"Looser chase camera",
          L"RPCS3 Looser Chase Camera patch: lets the chase camera sway freely with steering "
          L"and drift instead of locking rigidly behind the car. Applies live.",
          "GT5_PATCH_LOOSER_CHASE_CAMERA", kOnOff,
          [](const UiSettings& s) { return s.looser_chase_camera ? 1 : 0; },
          [](UiSettings& s, int v) { s.looser_chase_camera = v != 0; },
          [](int) { /* pushed in set_value via gt5p_patches_apply_chase_cam */ } },
        { L"PATCHES", L"Chase cam damper",
          L"Spring damper for Looser chase camera. Lower values let the camera swing further "
          L"(90 default, 300 vanilla). Applies live when Looser chase camera is On.",
          "GT5_CHASE_CAM_DAMPER", { {30, L"30 (Very loose)"}, {60, L"60 (Loose)"}, {90, L"90 (Default)"},
                                    {120, L"120"}, {150, L"150 (Medium)"}, {200, L"200 (Firm)"}, {300, L"300 (Vanilla)"} },
          [](const UiSettings& s) { return s.chase_cam_damper; },
          [](UiSettings& s, int v) { s.chase_cam_damper = v; },
          [](int) { /* pushed in set_value via gt5p_patches_apply_chase_cam */ } },
        { L"PATCHES", L"Chase cam max angle",
          L"Maximum rotation angle for Looser chase camera (35 default, 30 vanilla). "
          L"Applies live when Looser chase camera is On.",
          "GT5_CHASE_CAM_MAX_ANGLE", { {15, L"15"}, {25, L"25"}, {30, L"30 (Vanilla)"},
                                       {35, L"35 (Default)"}, {45, L"45"}, {60, L"60"}, {80, L"80"} },
          [](const UiSettings& s) { return s.chase_cam_max_angle; },
          [](UiSettings& s, int v) { s.chase_cam_max_angle = v; },
          [](int) { /* pushed in set_value via gt5p_patches_apply_chase_cam */ } },
        { L"PATCHES", L"Accurate throttle linearity",
          L"RPCS3 Accurate Throttle Linearity patch: corrects controller throttle linearity to 1:1 "
          L"with your input without altering brake, steering, or wheel pedals. Applies live.",
          "GT5_PATCH_ACCURATE_THROTTLE_LINEARITY", kOnOff,
          [](const UiSettings& s) { return s.throttle_linearity ? 1 : 0; },
          [](UiSettings& s, int v) { s.throttle_linearity = v != 0; },
          [](int v) { gt5p_patches_apply_throttle_linearity(v != 0); } },
        { L"PATCHES", L"Bloom in every view",
          L"The game draws the glow around bright things and lens flares only in some views. On: in every view. RPCS3 patch. Applies live.",
          "GT5_PATCH_ENABLE_BLOOM_AND_LENS_FLARES_IN_ALL_CAMERAS", kOnOff,
          [](const UiSettings& s) { return s.bloom_all_views ? 1 : 0; },
          [](UiSettings& s, int v) { s.bloom_all_views = v != 0; },
          [](int v) { g_gt5_patch_enable_bloom_and_lens_flares_in_all_cameras = v != 0; } },
        { L"PATCHES", L"Dials in every view",
          L"The game shows the round speedometer and rev counter in some views and digital ones in others. Choose one of them for every view that has the race display. Applies live.",
          "GT5_PATCH_ANALOGUE_DIALS_IN_ALL_CAMERAS", { {0, L"The game's"}, {1, L"Round"}, {2, L"Digital"} },
          [](const UiSettings& s) { return s.digital_dials ? 2 : s.analogue_dials ? 1 : 0; },
          [](UiSettings& s, int v) { s.analogue_dials = v == 1; s.digital_dials = v == 2; },
          [](int v) { g_gt5_patch_analogue_dials_in_all_cameras = v == 1; g_gt5_patch_digital_dials_in_all_cameras = v == 2; } },
        { L"PATCHES", L"Chase view of CAR5",
          L"Gives the chase view the field of view and tilt of the game's CAR5 preset: lower and closer to the road. RPCS3 patch. Applies from the next race.",
          "GT5_PATCH_CHASE_CAMERA_CAR5_FOV_AND_PITCH", kOnOff,
          [](const UiSettings& s) { return s.chase_cam_car5 ? 1 : 0; },
          [](UiSettings& s, int v) { s.chase_cam_car5 = v != 0; },
          [](int v) { g_gt5_patch_chase_camera_car5_fov_and_pitch = v != 0; } },
        { L"PATCHES", L"Unlock FPS",
          L"Unlocks the render frame rate during races while keeping the 60 Hz race clock and "
          L"menu speeds unchanged (both GT5 01.04 and 02.11). Menus remain at native cadence "
          L"so animations stay normal. Pair with Vsync Off or VRR. Off by default. Applies live.",
          "GT5_PATCH_UNLOCK_FPS", kOnOff,
          [](const UiSettings& s) { return s.unlock_fps ? 1 : 0; },
          [](UiSettings& s, int v) { s.unlock_fps = v != 0; },
          [](int v) { gt5p_patches_apply_unlock_fps(v != 0); } },
        { L"PATCHES", L"Unlock event rules",
          L"Lets you change driving options an event forces (the NASCAR special events force ASM on). "
          L"Assists frees ABS, TCS, ASM, active steering, driving line and transmission; All also frees "
          L"tyre limits. Applies to events you open afterwards.",
          "GT5_PATCH_UNLOCK_EVENT_RULES", { {0, L"Off"}, {1, L"Assists"}, {2, L"All"} },
          [](const UiSettings& s) { return s.unlock_event_rules; },
          [](UiSettings& s, int v) { s.unlock_event_rules = v; },
          [](int v) { gt5p_patches_apply_event_rules(v); } },
        { L"GAME", L"Front wheel offset",
          L"How far the front wheels of your car stand out of their arches, as with wheel spacers. For looks only: the car drives the same. On the track and in replays, not in the menus. Applies live.",
          "GT5P_WHEEL_FRONT", { {-40, L"40 mm in"}, {-30, L"30 mm in"}, {-20, L"20 mm in"}, {-15, L"15 mm in"}, {-10, L"10 mm in"}, {-5, L"5 mm in"}, {0, L"The game's"}, {5, L"5 mm out"}, {10, L"10 mm out"}, {15, L"15 mm out"}, {20, L"20 mm out"}, {25, L"25 mm out"}, {30, L"30 mm out"}, {40, L"40 mm out"}, {50, L"50 mm out"}, {60, L"60 mm out"}, {80, L"80 mm out"}, {100, L"100 mm out"} },
          [](const UiSettings& s) { return s.wheel_front; },
          [](UiSettings& s, int v) { s.wheel_front = v; },
          [](int v) { gt5p_wheel_offset_set(0, v); } },
        { L"GAME", L"Rear wheel offset",
          L"How far the rear wheels of your car stand out of their arches, as with wheel spacers. For looks only: the car drives the same. On the track and in replays, not in the menus. Applies live.",
          "GT5P_WHEEL_REAR", { {-40, L"40 mm in"}, {-30, L"30 mm in"}, {-20, L"20 mm in"}, {-15, L"15 mm in"}, {-10, L"10 mm in"}, {-5, L"5 mm in"}, {0, L"The game's"}, {5, L"5 mm out"}, {10, L"10 mm out"}, {15, L"15 mm out"}, {20, L"20 mm out"}, {25, L"25 mm out"}, {30, L"30 mm out"}, {40, L"40 mm out"}, {50, L"50 mm out"}, {60, L"60 mm out"}, {80, L"80 mm out"}, {100, L"100 mm out"} },
          [](const UiSettings& s) { return s.wheel_rear; },
          [](UiSettings& s, int v) { s.wheel_rear = v; },
          [](int v) { gt5p_wheel_offset_set(1, v); } },
        { L"GAME", L"Wheel offset for",
          L"Whether the other cars get the wheel offset too. Applies live.",
          "GT5P_WHEEL_CARS", { {0, L"Your car"}, {1, L"Every car"} },
          [](const UiSettings& s) { return s.wheel_every_car ? 1 : 0; },
          [](UiSettings& s, int v) { s.wheel_every_car = v != 0; },
          [](int v) { gt5p_wheel_offset_set(2, v); } },
        { L"GAME", L"Sound output",
          L"GT5 mixes 5.1 surround. Stereo folds it down. 5.1 or 7.1 sends it to surround "
          L"speakers (7.1's side pair stays silent); Auto follows the Windows speaker setup. Restart to apply.",
          "AUDIO_OUTPUT_CHANNELS", { {2, L"Stereo"}, {6, L"5.1 surround"}, {8, L"7.1 surround"}, {0, L"Auto"} },
          [](const UiSettings& s) { return s.audio_channels; },
          [](UiSettings& s, int v) { s.audio_channels = v; }, nullptr },
        { L"GAME", L"Shader compile indicator",
          L"Show \"Compiling shaders\" in the corner while a draw is waiting on a shader or "
          L"pipeline. Background preloading is not counted here.",
          "GT5P_SHADER_INDICATOR", kOnOff,
          [](const UiSettings& s) { return s.shader_indicator ? 1 : 0; },
          [](UiSettings& s, int v) { s.shader_indicator = v != 0; },
          [](int v) { gt5p_shader_indicator_enable(v); } },
        { L"GAME", L"Shader preload indicator",
          L"Show a smaller, quieter \"Loading shaders\" in the corner while the game prepares "
          L"known shaders in the background. Off by default; \"Compiling shaders\" takes its place "
          L"when both would show.",
          "GT5P_PRELOAD_INDICATOR", kOnOff,
          [](const UiSettings& s) { return s.preload_indicator ? 1 : 0; },
          [](UiSettings& s, int v) { s.preload_indicator = v != 0; },
          [](int v) { gt5p_preload_indicator_enable(v); } },
        { L"SYSTEM", L"Frame clock",
          L"The vblank the game paces its frames to. 59.94 Hz is the console's (30 fps at "
          L"most). 62.5 Hz allows 31 fps, but a frame that just misses two vblanks drops to 20.",
          "GT5P_VBLANK_HZ", { {5994, L"59.94 Hz"}, {6250, L"62.5 Hz"} },
          [](const UiSettings& s) { return s.vblank_hz100; },
          [](UiSettings& s, int v) { s.vblank_hz100 = v; }, nullptr },
        { L"SYSTEM", L"SPU lanes on own cores",
          L"Keep each SPU render lane on a CPU core of its own. Strict (the default) is about "
          L"14% faster; Hint gains nothing; Off leaves them to Windows.",
          "SPURS_LANE_PIN", { {0, L"Off"}, {1, L"Hint"}, {2, L"Strict"} },
          [](const UiSettings& s) { return s.lane_cores; },
          [](UiSettings& s, int v) { s.lane_cores = v; }, nullptr },
        { L"SYSTEM", L"Frame rate cap",
          L"60, or 30 for an even 30 fps on a PC that cannot hold 60: each frame is held to "
          L"every second vblank, as a console would, and races keep real time. "
          L"Applies live.",
          "GT5P_FLIP_INTERVAL", { {60, L"60 fps"}, {30, L"30 fps"} },
          [](const UiSettings& s) { return s.frame_cap; },
          [](UiSettings& s, int v) { s.frame_cap = v; },
          [](int v) { gt5p_set_flip_interval(v == 30 ? 2 : 1); } },
        { L"SYSTEM", L"Low-end PC",
          L"Fewer shader helper threads and the console's plain shadow filter. Turning it on "
          L"also sets 1280 x 720, no MSAA, 4x filtering, Smooth colour off and no frame "
          L"generation; change them after if you like. Set by itself once on a PC with built-in "
          L"graphics. Takes effect after a restart.",
          "GT5P_LOW_END", kOnOff,
          [](const UiSettings& s) { return s.low_end ? 1 : 0; },
          [](UiSettings& s, int v) {
              if (v && !s.low_end) gt5p_settings_low_end(s);
              s.low_end = v != 0;
          }, nullptr },
        /* "Fifth SPU lane" (fifth_spu_lane, SPURS_JL_SPU3) is left off the page:
         * it cannot work, as SPU 3's own bookkeeping row is the render lists'
         * progress row (Phase 64). The file key stays, for testing. */
        { L"SYSTEM", kLauncherRow,
          L"What tourline5.exe does. With Off it starts the game right away; hold Shift, or Start "
          L"on a controller, while it starts to get its window back.",
          nullptr, { {1, L"On"}, {0, L"Off"} },
          [](const UiSettings& s) { return s.launcher_skip ? 0 : 1; },
          [](UiSettings& s, int v) { s.launcher_skip = !v; }, [](int) {} },
        { L"SYSTEM", L"Menu style",
          L"This page as it is now, or in the launcher's style: fewer pages, and the picture stays in view beside the "
          L"settings. Both styles have every setting. Applies live.",
          "GT5P_MENU_STYLE", { {1, L"Modern"}, {0, L"Original"} },
          [](const UiSettings& s) { return s.menu_style; },
          [](UiSettings& s, int v) { s.menu_style = v; },
          [](int v) { s_style_changed = true; g_gt5p_menu_style = v; } },
        { L"SYSTEM", L"Runtime log",
          L"The full runtime log. Auto keeps it off for all launch methods. On makes "
          L"the game stutter.",
          "PS3_VERBOSE", { {-1, L"Auto"}, {0, L"Off"}, {1, L"On"} },
          [](const UiSettings& s) { return s.verbose_log; },
          [](UiSettings& s, int v) { s.verbose_log = v; }, nullptr },
        { L"SYSTEM", L"Debug export",
          L"Keeps recent logs and 10 seconds of video. After the problem shows, press F8 to save a report. "
          L"The ZIP goes to logs/debug: attach it to your bug report. F3 has an Export button too.",
          nullptr, kOnOff,
          [](const UiSettings& s) { return s.debug_export ? 1 : 0; },
          [](UiSettings& s, int v) { s.debug_export = v != 0; },
          [](int v) { gt5p_debug_enable(v);
                       if (v && gt5p_debug_enabled()) gt5p_key_toast("Recording for a report: press F8 to save it"); } },
    };
    return v;
}

/* ---- layout ----
 *
 * The page is one of the game's settings popups (its "Steering Settings"
 * dialog), and the quit question its "Confirmation" popup: a flat grey-28
 * panel over the dimmed scene, a centred title, rows of a right-aligned label,
 * a black value box with a grey underline and a square drop-down button (red
 * ring on the selected row), dotted rules between rows, and pill buttons
 * between two grey-76 rules. Sections are pages, switched with L1/R1 (Q/W,
 * Page Up/Down) or on the bar under the title. Units are 1280 x 720 (the
 * backbuffer's pixels over 1.5 at 1080p); sizes and greys were measured from
 * the game's screens (Phases 115-116). */
const int kW = 1280, kH = 720;
const int kPx0 = 160, kPx1 = 1120, kPy0 = 56, kPy1 = 668;     /* the panel */
const int kBarY = 92, kBarH = 26, kRule1 = 126;               /* section bar, rule under it */
const int kRowY = 138, kRowH = 38;                            /* first row, pitch */
const int kFieldX = 660, kFieldW = 260, kFieldH = 25, kDropW = 26;
const int kHelpY = 532, kRule2 = 588;
const int kBtnW = 136, kBtnH = 31, kBtnY = 602, kBtnGap = 14;

HWND s_game, s_wnd;
bool s_open;
bool s_overlay;                 /* drawn into the game's picture (this open) */
double s_scale = 1;             /* overlay: backbuffer pixels per layout unit */
double s_scale_x = 1;           /* the same across (s_scale x paint_ax()) */
int s_ox, s_oy;                 /* overlay: its top left in the backbuffer */
int s_sel;                      /* row: 0 the section bar, then items, then buttons */
int s_section;                  /* the page shown */
bool s_drop;                    /* the selected item's list is open */
int s_drop_sel;                 /* the highlighted choice in it */
UiSettings s_edit;   /* what the page shows and saves */
void hud_apply() { gt5p_hud_read(s_edit.race_display_own ? s_edit.race_display.c_str() : ""); }
UiSettings s_boot;   /* the file as this run started with it */
std::wstring s_status;
bool s_quit;                    /* the quit question is up */
int s_quit_sel;                 /* 0 Cancel, 1 OK */
volatile LONG s_quit_req;       /* Escape pressed in the game window */
int s_capture = -1;             /* a key item waiting for its new key */
uint8_t s_cap_was[256];         /* keys held when the wait began */
int s_wcap = -1;                /* a wheel-map item waiting for an axis or button */
int s_text = -1;                /* a text item being typed into */
bool ui_dbg() { static int d = -1; if (d < 0) { const char* e = getenv("GT5P_SETTINGS_UI_DBG"); d = e && e[0] == '1'; } return d != 0; }
std::string s_text_buf;         /* what has been typed */
WheelRawUi s_wcap_base = {};    /* wheel axes/buttons when wheel capture began */

enum { kRowRestart = -1, kRowClose = -2, kRowHead = -3, kRowDefaults = -4, kRowSetup211 = -5, kRowMods = -6, kRowRepairGarage = -7 };
bool is_button(int id) { return id == kRowRestart || id == kRowClose || id == kRowDefaults || id == kRowSetup211 || id == kRowMods || id == kRowRepairGarage; }

/* The Keyboard & Wheel Map pages: bindings in two columns. */
const int kKeyY = 144, kKeyH = 36, kKeyFieldW = 130;
/* Wheel map: 27 slots (4 axes, 23 buttons), 14 to a column, ending above the help line. */
const int kWmapY = 140, kWmapPitch = 27, kWmapH = 24, kWmapRows = 14;
bool keyboard_page();
bool wheel_page();
bool wheel_map_page();

bool legacy_ui_flag()
{
    static int legacy = -1;
    if (legacy < 0) { const char* e = getenv("GT5P_SETTINGS_UI_LEGACY"); legacy = e && e[0] == '1'; }
    return legacy != 0;
}

bool restart_pending()
{
    for (const Item& it : items())
        if (!it.apply && (launcher_item(it) || !gt5p_settings_overridden(it.env)) && it.get(s_edit) != it.get(s_boot))
            return true;
    return false;
}

/* The sections, in the order they first appear in items(). */
const std::vector<const wchar_t*>& sections()
{
    static std::vector<const wchar_t*> v;
    if (v.empty())
        for (const Item& it : items()) {
            if (!wcscmp(it.section, L"PATCHES") && !gt5p_patches_has_chase_cam() &&
                !gt5p_patches_has_unlock_fps() && !gt5p_patches_has_throttle_linearity())
                continue;
            bool seen = false;
            for (const wchar_t* s : v) seen |= !wcscmp(s, it.section);
            if (!seen) v.push_back(it.section);
        }
    return v;
}

/* Whether a setting can be used here: some need the launcher, a mod, or code this version of the game has. */
bool item_shown(int i)
{
    return (!launcher_item(items()[i]) || pt5_restart::managed()) &&
        (items()[i].label != kLauncherRow || (pt5_restart::managed() && !getenv("RL_SESSION"))) &&
        (!env_is(items()[i], "GT5P_MOD") || mods_available()) &&
        ((!env_is(items()[i], "GT5P_COCKPIT_FOV_MODE") && !env_is(items()[i], "GT5P_COCKPIT_FOV_DEG") &&
          !env_is(items()[i], "GT5P_COCKPIT_FOV_ADD")) || gt5p_cockpit_fov_available()) &&
        (!env_is(items()[i], "GT5P_FREE_LOOK") || gt5p_free_look_available()) &&
        (!env_is(items()[i], "GT5P_HUD") || gt5p_hud_available()) &&
        (!env_is(items()[i], "GT5P_SPRAY_DISTANCE") || gt5p_spray_available()) &&
        (!items()[i].env || strncmp(items()[i].env, "GT5P_SEAT_", 10) || gt5p_seat_available()) &&
        (!items()[i].env || strncmp(items()[i].env, "GT5P_WHEEL_", 11) || gt5p_wheel_offset_available()) &&
        (!env_is(items()[i], "GT5P_COCKPIT_FOV_DEG") || !s_edit.cockpit_fov_relative) &&
        (!env_is(items()[i], "GT5P_COCKPIT_FOV_ADD") || s_edit.cockpit_fov_relative) &&
        (gt5p_patches_has_chase_cam() || !(env_is(items()[i], "GT5_PATCH_LOOSER_CHASE_CAMERA") ||
            env_is(items()[i], "GT5_CHASE_CAM_DAMPER") || env_is(items()[i], "GT5_CHASE_CAM_MAX_ANGLE"))) &&
        (gt5p_patches_has_throttle_linearity() || !env_is(items()[i], "GT5_PATCH_ACCURATE_THROTTLE_LINEARITY")) &&
        (gt5p_patches_has_unlock_fps() || !env_is(items()[i], "GT5_PATCH_UNLOCK_FPS")) &&
        (gt5p_patches_has_event_rules() || !env_is(items()[i], "GT5_PATCH_UNLOCK_EVENT_RULES"));
}
bool setup211_offered()
{
    const char* ready211=getenv("GT5P_VERSION_211_READY");
    const char* supported211=getenv("GT5P_VERSION_211_SUPPORTED");
    return pt5_restart::managed() && supported211 && !strcmp(supported211,"1") && (!ready211 || strcmp(ready211,"1"));
}

/* Rows in order: the section bar, this page's items, then the buttons
 * ("Restart" when needed, "Close"). */
std::vector<int> rows()
{
    std::vector<int> r = { kRowHead };
    const wchar_t* sec = sections()[s_section];
    for (int i = 0; i < (int)items().size(); i++) if (!wcscmp(items()[i].section, sec) && item_shown(i)) r.push_back(i);
    if (!wcscmp(sec,L"GAME") && setup211_offered()) r.push_back(kRowSetup211);
    if (!wcscmp(sec, L"GAME") && mods_available()) r.push_back(kRowMods);
    if (!wcscmp(sec, L"SYSTEM")) r.push_back(kRowRepairGarage);
    if (restart_pending()) r.push_back(kRowRestart);
    if (keyboard_page() || wheel_map_page()) r.push_back(kRowDefaults);
    r.push_back(kRowClose);
    return r;
}

bool keyboard_page() { return !wcscmp(sections()[s_section], L"KEYBOARD"); }
bool wheel_page() { return !wcscmp(sections()[s_section], L"WHEEL"); }
bool wheel_map_page() { return !wcscmp(sections()[s_section], L"WHEEL MAP"); }

/* A page with more rows than fit shows kScrollRows of them, from row s_top on, and scrolls: with the
 * selection, the mouse wheel, or a click on the bar at the side. Until 0.8.7 the rows were squeezed
 * into each other (GT5P_SETTINGS_SCROLL=0: as then). */
const int kScrollRows = 13, kScrollPitch = 29, kScrollX = kPx1 - 26;
int s_top;                      /* the first item shown */
int s_scroll_n;                 /* items on a page that scrolls, else 0 */
bool scroll_on()
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_SETTINGS_SCROLL"); on = !(e && e[0] == '0'); }
    return on != 0;
}
/* From the first item `top` on, the selection moved along to stay in the part shown. */
void scroll_to(int top)
{
    if (!s_scroll_n) return;
    s_top = top < 0 ? 0 : top > s_scroll_n - kScrollRows ? s_scroll_n - kScrollRows : top;
    if (s_sel < 1 || s_sel > s_scroll_n) return;   /* on the bar or a button */
    if (s_sel - 1 < s_top) s_sel = s_top + 1;
    if (s_sel - 1 >= s_top + kScrollRows) s_sel = s_top + kScrollRows;
    if (ui_dbg()) fprintf(stderr, "[settings-ui] scrolled to %d of %d, row %d\n", s_top, s_scroll_n - kScrollRows, s_sel);
}

/* Where each row sits: items down the panel, buttons side by side, centred. A row that is scrolled
 * away has y < 0. */
struct Slot { int x0, x1, y; };
std::vector<Slot> layout(const std::vector<int>& r)
{
    std::vector<Slot> out;
    int nbtn = 0, nitems = 0, y = kRowY;
    for (int id : r) {
        nbtn += is_button(id);
        nitems += id >= 0 && items()[id].key < 0 && items()[id].wmap < 0;
    }
    /* Six shader rows must leave space for the selected row's help. Keyboard
     * and wheel bindings retain their separate two-column layout. */
    const int available_pitch = nitems > 1 ? (kHelpY - 10 - kFieldH - kRowY) / (nitems - 1) : kRowH;
    const bool scroll = scroll_on() && available_pitch < kFieldH + 2;
    const int pitch = scroll ? kScrollPitch : available_pitch < kRowH ? available_pitch : kRowH;
    static int page = -1;
    if (page != s_section) { page = s_section; s_top = 0; }
    s_scroll_n = scroll ? nitems : 0;
    if (scroll) {
        if (s_sel >= 1 && s_sel <= nitems) {   /* the selected row is always shown */
            if (s_sel - 1 < s_top) s_top = s_sel - 1;
            if (s_sel - 1 >= s_top + kScrollRows) s_top = s_sel - kScrollRows;
        }
        if (s_top > nitems - kScrollRows) s_top = nitems - kScrollRows;
        if (s_top < 0) s_top = 0;
    }
    int item = 0;
    int bx = kW / 2 - (nbtn * kBtnW + (nbtn - 1) * kBtnGap) / 2;
    for (int id : r) {
        if (id == kRowHead) out.push_back({ kPx0 + 28, kPx1 - 28, kBarY });
        else if (id >= 0 && items()[id].key >= 0) {
            const int k = items()[id].key, col = k / 8;
            const int x0 = col ? kW / 2 + 12 : kPx0 + 30;
            out.push_back({ x0, x0 + (kPx1 - kPx0) / 2 - 42, kKeyY + (k % 8) * kKeyH });
        }
        else if (id >= 0 && items()[id].wmap >= 0) {
            const int k = items()[id].wmap, col = k / kWmapRows;
            const int x0 = col ? kW / 2 + 12 : kPx0 + 30;
            out.push_back({ x0, x0 + (kPx1 - kPx0) / 2 - 42, kWmapY + (k % kWmapRows) * kWmapPitch });
        }
        else if (id >= 0) {
            const bool shown = !scroll || (item >= s_top && item < s_top + kScrollRows);
            out.push_back({ kPx0 + 28, kPx1 - 28, shown ? y : -1000 });
            if (shown) y += pitch;
            item++;
        }
        else { out.push_back({ bx, bx + kBtnW, kBtnY }); bx += kBtnW + kBtnGap; }
    }
    return out;
}

int choice_index(const Item& it)
{
    const int v = it.get(s_edit);
    for (int i = 0; i < (int)it.choices.size(); i++) if (it.choices[i].value == v) return i;
    return 0;
}

int usual_index(const Item& it)
{
    static const UiSettings def;
    const int v = it.get(def);
    for (int i = 0; i < (int)it.choices.size(); i++) if (it.choices[i].value == v) return i;
    return 0;
}

std::wstring widen(const std::string& s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

void relaunch()
{
    if (pt5_restart::managed()) {
        fflush(stdout); fflush(stderr);
        /* Launcher waits, then restarts under its existing storage lease. A
         * version change wins over a mod change (mods belong to a version). */
        ExitProcess(s_edit.launcher_version != s_boot.launcher_version ? (s_edit.launcher_version == 211 ? pt5_restart::version_211 : pt5_restart::version_104)
                    : s_edit.launcher_mod != s_boot.launcher_mod ? pt5_restart::mod_select | (unsigned long)(s_edit.launcher_mod & 0xFF)
                    : pt5_restart::exit_code);
    }
    /* The environment holds the variables loading the old file set; the new
     * process must read the new file instead. Clear the ones it set. */
    for (const Item& it : items())
        if (it.env && !gt5p_settings_overridden(it.env)) _putenv_s(it.env, "");
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    std::wstring cmd = GetCommandLineW();
    STARTUPINFOW si = {}; si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    if (CreateProcessW(exe, &cmd[0], NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        fflush(stdout); fflush(stderr);
        TerminateProcess(GetCurrentProcess(), 0);
    }
    s_status = L"Could not start the game again; restart it by hand.";
}

void set_open(bool open);
void set_value(int id, int v);
bool modern_active();

/* A question before something that ends the game, and what follows a yes. In the picture with the Modern style, else
 * a message box. `yes` empty: only something to read, and f follows it. */
void ask_player(const wchar_t* title, const std::wstring& text, const wchar_t* yes, const wchar_t* no, UINT icon, std::function<void()> f);

void reset_keys();
void reset_wheel_map();
void wheel_map_push();

void repair_garage(const std::wstring& game_dir, const std::wstring& bkup_dir, const std::wstring& hdd1_dir, int main_glitched, int bkup_glitched);
void run_repair_garage()
{
    const char* vfs = getenv("PS3_VFS_ROOT");
    if (!vfs || !*vfs) vfs = getenv("GT5P_ROOT");
    const std::wstring root = (vfs && *vfs) ? widen(vfs) : L".";
#ifdef GT5P_TITLE_ID
    const std::wstring title_id = widen(GT5P_TITLE_ID);
#else
    const std::wstring title_id = L"BCUS98114";
#endif
    const std::wstring save_base = root + L"\\gamedata\\dev_hdd0\\home\\00000001\\savedata\\";
    const std::wstring game_dir = save_base + title_id + L"-GAME";
    const std::wstring bkup_dir = save_base + title_id + L"-BKUP";
    const std::wstring hdd1_dir = root + L"\\gamedata\\dev_hdd1";

    const Gt5pGarageScanResult scan = gt5p_garage_scan(game_dir);
    if (!scan.ok) {
        s_status = L"Garage scan failed: " + widen(scan.error);
        ask_player(L"Repair garage", s_status, L"", L"Close", MB_ICONWARNING, nullptr);
        return;
    }

    const Gt5pGarageScanResult bkup_scan = gt5p_garage_scan(bkup_dir);
    const int bkup_glitched = bkup_scan.ok ? (bkup_scan.repairable_count + bkup_scan.unrecoverable_count) : 0;
    const int main_glitched = scan.repairable_count + scan.unrecoverable_count;

    if (main_glitched == 0 && bkup_glitched == 0) {
        s_status = L"Garage save is healthy (" + std::to_wstring(scan.total_cars) + L" cars, 0 glitched).";
        ask_player(L"Repair garage", L"No glitched garage cars were found in your save (" + std::to_wstring(scan.total_cars) + L" cars checked).",
                   L"", L"Close", MB_ICONINFORMATION, nullptr);
        return;
    }

    std::wstring msg;
    if (main_glitched > 0) {
        msg += L"Found " + std::to_wstring(main_glitched) + L" glitched car(s) in your garage save:\n";
        if (scan.repairable_count > 0)
            msg += L"  - " + std::to_wstring(scan.repairable_count) + L" can be repaired without losing the car (missing 2.00+ fields)\n";
        if (scan.unrecoverable_count > 0)
            msg += L"  - " + std::to_wstring(scan.unrecoverable_count) + L" have blank car data and will be removed\n";
        const size_t show = std::min(scan.cars.size(), (size_t)(modern_active() ? 4 : 10));
        if (show > 0) {
            msg += L"\nAffected cars:\n";
            for (size_t i = 0; i < show; ++i) {
                const auto& c = scan.cars[i];
                msg += L"  #" + std::to_wstring(c.garage_id) + L" " +
                       (c.name.empty() ? L"(unnamed)" : widen(c.name)) +
                       (c.repairable ? L" [repair]\n" : L" [remove]\n");
            }
            if (scan.cars.size() > show)
                msg += L"  ... and " + std::to_wstring(scan.cars.size() - show) + L" more\n";
        }
    }
    if (bkup_glitched > 0) {
        msg += L"\nThe backup save (" + title_id + L"-BKUP) also has " +
               std::to_wstring(bkup_glitched) + L" glitched car(s) and will be repaired too.\n";
    }
    msg += L"\nA backup copy of your save will be created first.\n"
           L"The game will restart immediately after repairing so it loads the fixed save cleanly.\n\n"
           L"Proceed?";

    s_status = L"Garage repair cancelled.";   /* unless the answer is yes */
    ask_player(L"Repair garage", msg, L"Repair and restart", L"Cancel", MB_ICONQUESTION,
               [=] { repair_garage(game_dir, bkup_dir, hdd1_dir, main_glitched, bkup_glitched); });
}

void repair_garage(const std::wstring& game_dir, const std::wstring& bkup_dir, const std::wstring& hdd1_dir, int main_glitched, int bkup_glitched)
{
    int total_repaired = 0, total_removed = 0;
    std::wstring backup_note;
    if (main_glitched > 0) {
        const Gt5pGarageRepairResult rr = gt5p_garage_repair(game_dir, hdd1_dir);
        if (!rr.ok) {
            s_status = L"Garage repair failed: " + widen(rr.error);
            ask_player(L"Repair garage", s_status, L"", L"Close", MB_ICONERROR, nullptr);
            return;
        }
        total_repaired += rr.repaired_count;
        total_removed += rr.removed_count;
        backup_note = rr.backup_dir;
    }
    if (bkup_glitched > 0) {
        const Gt5pGarageRepairResult br = gt5p_garage_repair(bkup_dir, L"");
        if (br.ok) {
            if (main_glitched == 0) {
                total_repaired += br.repaired_count;
                total_removed += br.removed_count;
                backup_note = br.backup_dir;
            }
        }
    }

    std::wstring done = L"Garage save repaired.\n";
    if (total_repaired > 0) done += L"  Repaired: " + std::to_wstring(total_repaired) + L" car(s)\n";
    if (total_removed > 0) done += L"  Removed:  " + std::to_wstring(total_removed) + L" unrecoverable car(s)\n";
    if (!backup_note.empty()) done += L"\nBackup saved to:\n" + backup_note + L"\n";
    done += modern_active() ? L"\nThe game restarts now." : L"\nClick OK to restart the game now.";
    ask_player(L"Repair garage", done, L"", L"Restart now", MB_ICONINFORMATION, relaunch);
}

void change(int id, int dir)
{
    if (id == kRowClose) { set_open(false); return; }
    if (id == kRowRestart) { relaunch(); return; }
    if (id == kRowRepairGarage) { run_repair_garage(); return; }
    if (id == kRowSetup211) {
        ask_player(L"Set up GT5 2.11", L"Close the game and open GT5 2.11 setup? Your 01.04 installation and saves will be kept. Finish or save your current session before continuing.",
                   L"Close and set up", L"Cancel", MB_ICONQUESTION, [] { fflush(stdout); fflush(stderr); ExitProcess(pt5_restart::setup_211); });
        return;
    }
    if (id == kRowMods) {
        ask_player(L"Game mods", L"Close the game and open the mod manager? It installs a mod from a ZIP file or removes one, then starts the game again. Finish or save your current session before continuing.",
                   L"Close and open", L"Cancel", MB_ICONQUESTION, [] { fflush(stdout); fflush(stderr); ExitProcess(pt5_restart::mods_manage); });
        return;
    }
    if (id == kRowDefaults) { if (wheel_map_page()) reset_wheel_map(); else reset_keys(); return; }
    const Item& it = items()[id];
    if (it.key >= 0 || it.wmap >= 0 || it.text || it.choices.empty()) return;
    const int n = (int)it.choices.size(), now = choice_index(it);
    if (many_choices(it)) {
        static Gt5pFineStep fine;
        const int to = fine.go(id, now, usual_index(it), n, dir, GetTickCount64());
        if (to != now) set_value(id, it.choices[to].value);
        return;
    }
    set_value(id, it.choices[(now + dir + n) % n].value);
}

/* Store an item's new value, apply it when it can be live, and say so. */
void set_value(int id, int v)
{
    const Item& it = items()[id];
    if (env_is(it,"GT5P_GAME_VERSION")) {
        const char* ready=getenv(v == 211 ? "GT5P_VERSION_211_READY" : "GT5P_VERSION_104_READY");
        if (!pt5_restart::managed() || !ready || strcmp(ready,"1")) { 
            const char* has104=getenv("GT5P_VERSION_104_SUPPORTED");   /* a 04.00 disc carries no 01.04 */
            s_status=v != 211 && has104 && !strcmp(has104,"0") ? L"Your disc (04.00) is set up as 2.11 only." : L"Set up this game version in the launcher first.";
            return; }
        it.set(s_edit,v); s_status=L"Select Restart to change game version. Saves stay separate.";return;
    }
    if (env_is(it,"GT5P_MOD")) {
        if (!mods_available()) { s_status=L"Start the game from tourline5.exe to use mods.";return; }
        it.set(s_edit,v);
        s_status = v == s_boot.launcher_mod ? L"No change." : !v ? L"Select Restart to play without mods."
                 : s_boot.launcher_mod ? L"Select Restart to load this mod." : L"Select Restart to load this mod. A copy of your save is kept first.";
        return;
    }
    if (it.env && !strcmp(it.env,"PAD_MODERN_CONTROLS") && gt5p_modern_controls_state()<0) {
        s_status=gt5p_modern_controls_state()==-2 ? L"Native controls link is unavailable for this build." : L"Wait for the game to load its controller profile.";
        return;
    }
    it.set(s_edit, v);
    const bool over = !launcher_item(it) && gt5p_settings_overridden(it.env);
    if (!gt5p_settings_enabled()) s_status = L"GT5P_NO_SETTINGS is set: changes are not saved.";
    else if (!gt5p_settings_store(s_edit)) s_status = L"Could not write " + widen(gt5p_settings_path());
    else s_status = L"Saved.";
    if (env_is(it, "RSX_HDR") && v && rsx_d3d12_hdr_display() == 0)
        s_status += L"  Also turn on HDR in Windows: Settings > System > Display.";
    if (over) s_status += L"  " + widen(it.env) + L" is set in the environment and wins over this.";
    else if (it.apply) {
        if (!wcscmp(it.label, L"Wheel preset")) wheel_map_push();
        else if (it.env && (!strcmp(it.env, "GT5_PATCH_LOOSER_CHASE_CAMERA") ||
                            !strcmp(it.env, "GT5_CHASE_CAM_DAMPER") ||
                            !strcmp(it.env, "GT5_CHASE_CAM_MAX_ANGLE")))
            gt5p_patches_apply_chase_cam(s_edit.looser_chase_camera, s_edit.chase_cam_damper, s_edit.chase_cam_max_angle);
        else if (it.env && (!strcmp(it.env, "GT5P_CAR_DETAIL") || !strcmp(it.env, "GT5P_TRACK_DETAIL") ||
                            !strcmp(it.env, "GT5P_SIMPLEST_MODELS") || !strcmp(it.env, "GT5P_CAR_SHADOWS") ||
                            !strcmp(it.env, "GT5P_CAR_REFLECTIONS") || !strcmp(it.env, "GT5P_SHADOW_DIST") ||
                            !strcmp(it.env, "GT5P_SHADOW_CASCADES") || !strcmp(it.env, "GT5P_DETAIL_PRESET") ||
                            !strcmp(it.env, "GT5P_CAR_SHADOW_SIMPLE") || !strcmp(it.env, "GT5P_REFLECT_FACES") ||
                            !strcmp(it.env, "GT5P_LIGHT_SHADOWS") || !strcmp(it.env, "GT5P_CROWD") ||
                            !strcmp(it.env, "GT5P_WINDOW_FX"))) {
            Gt5pLodConfig lc;
            lc.car_detail      = s_edit.car_detail;
            lc.track_detail    = s_edit.track_detail;
            lc.simplest_models = s_edit.simplest_models;
            lc.car_shadows     = s_edit.car_shadows;
            lc.car_reflections = s_edit.car_reflections;
            lc.shadow_dist     = s_edit.shadow_dist;
            lc.shadow_cascades = s_edit.shadow_cascades;
            lc.car_shadow_simple = s_edit.car_shadow_simple;
            lc.light_shadows   = s_edit.light_shadows;
            lc.crowd           = s_edit.crowd;
            lc.window_fx       = s_edit.window_fx;
            lc.mirror          = s_edit.mirror;
            gt5p_reflect_set_faces(s_edit.reflect_faces);
            gt5p_lod_apply(lc);
        }
        else it.apply(v);
        s_status += it.env && !strcmp(it.env,"PAD_MODERN_CONTROLS") ?
            L"  Mapping requested. Use the game's normal Save to keep it." : L"  Applied.";
    }
    else if (it.get(s_edit) != it.get(s_boot)) s_status += L"  Takes effect after a restart.";
}

/* The item for button `k`'s binding. */
int key_item(int k)
{
    for (int i = 0; i < (int)items().size(); i++) if (items()[i].key == k) return i;
    return -1;
}

/* Bind button k to vk; a button that had vk gets k's old key. */
void assign_key(int k, int vk)
{
    const int old = s_edit.keys[k];
    std::wstring moved;
    for (int j = 0; j < GT5P_KEY_BUTTONS; j++)
        if (j != k && vk && gt5p_key_normalize(s_edit.keys[j]) == gt5p_key_normalize(vk)) {
            set_value(key_item(j), old);
            moved = widen(gt5p_key_name(vk)) + L" moved from " + gt5p_key_button(j).label + L"; " +
                    gt5p_key_button(j).label + L" is now " + widen(gt5p_key_name(old) ? gt5p_key_name(old) : "None") + L".  ";
        }
    set_value(key_item(k), vk);
    if (!moved.empty()) s_status = moved + s_status;
}

void reset_keys()
{
    for (int k = 0; k < GT5P_KEY_BUTTONS; k++) set_value(key_item(k), gt5p_key_button(k).default_vk);
    s_status = L"Default keys.  " + s_status;
}

/* The key-wait's result: a key, Escape to cancel, or a key the port keeps. */
void capture_key(int vk)
{
    if (s_capture < 0) return;
    if (vk == VK_ESCAPE) { s_capture = -1; s_status = L"Not changed."; return; }
    vk = gt5p_key_normalize(vk);
    if (!gt5p_key_name(vk)) { s_status = L"That key cannot be bound (Escape and F1-F12 belong to the port)."; return; }
    const int k = items()[s_capture].key;
    s_capture = -1;
    assign_key(k, vk);
}

void begin_capture(int id)
{
    s_capture = id;
    for (int vk = 0; vk < 256; vk++) s_cap_was[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    s_status = L"";
}

/* ---- typed text (F1 > GAME > Player name, game.player_name) ---- */

void begin_text(int id)
{
    if (ui_dbg()) fprintf(stderr, "[settings-ui] typing %ls\n", items()[id].label);
    s_text = id;
    s_text_buf = s_edit.player_name;
    for (int vk = 0; vk < 256; vk++) s_cap_was[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    s_status = L"";
}

/* The character key `vk` types on the player's keyboard layout, or 0. The
 * page's thread does not own the keyboard, so Shift and Caps Lock are read
 * directly and the layout is the game window's. */
char text_char(int vk)
{
    BYTE ks[256] = {};
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) ks[VK_SHIFT] = 0x80;
    if (GetKeyState(VK_CAPITAL) & 1) ks[VK_CAPITAL] = 0x01;
    const HKL layout = GetKeyboardLayout(s_game ? GetWindowThreadProcessId(s_game, nullptr) : 0);
    wchar_t out[4] = {};
    const UINT scan = MapVirtualKeyExW((UINT)vk, MAPVK_VK_TO_VSC, layout);
    /* Flag 4: leave the keyboard's dead-key state alone (Windows 10 1607+). */
    const int n = ToUnicodeEx((UINT)vk, scan, ks, out, 4, 4, layout);
    if (n != 1 || out[0] > 0x7F) return 0;
    const char c = (char)out[0];
    return isalnum((unsigned char)c) || c == ' ' || c == '.' || c == '-' || c == '_' || c == 0x27 ? c : 0;
}

void text_commit()
{
    std::string v = s_text_buf;
    while (!v.empty() && v.back() == ' ') v.pop_back();
    while (!v.empty() && v.front() == ' ') v.erase(v.begin());
    if (!v.empty() && !gt5p_player_name_valid(v)) { s_status = L"That name cannot be used."; return; }
    const int id = s_text;
    s_text = -1;
    if (v == s_edit.player_name) { s_status = L"No change."; return; }
    s_edit.player_name = v;
    set_value(id, 0);   /* saves, and says whether a restart is needed */
    fprintf(stderr, "[settings-ui] player name \"%s\"\n", v.empty() ? "User" : v.c_str());
}

void text_key(int vk)
{
    if (s_text < 0) return;
    if (vk == VK_ESCAPE) { s_text = -1; s_status = L"Not changed."; return; }
    if (vk == VK_RETURN) { text_commit(); return; }
    if (vk == VK_BACK) { if (!s_text_buf.empty()) s_text_buf.pop_back(); return; }
    if (vk == VK_DELETE) { s_text_buf.clear(); return; }
    const char c = text_char(vk);
    if (!c) return;
    if (s_text_buf.size() >= 16) { s_status = L"16 characters at most."; return; }
    if (c == ' ' && s_text_buf.empty()) return;
    s_text_buf += c;
    s_status = L"";
}

/* ---- interactive wheel mapping (WHEEL MAP tab) ---- */

int wmap_item(int slot)
{
    for (int i = 0; i < (int)items().size(); i++) if (items()[i].wmap == slot) return i;
    return -1;
}

void wheel_map_push()
{
    wheel_host_set_map(s_edit.wheel_steer.c_str(), s_edit.wheel_pedals.c_str(), s_edit.wheel_buttons.c_str());
}

void wheel_map_save_and_apply(const std::wstring& msg)
{
    if (!gt5p_settings_enabled()) s_status = msg + L"  (GT5P_NO_SETTINGS: not saved)";
    else if (!gt5p_settings_store(s_edit)) s_status = L"Could not write " + widen(gt5p_settings_path());
    else s_status = msg + L"  Saved and applied.";
    wheel_map_push();
}

void reset_wheel_map()
{
    wheel_apply_preset_values(s_edit, kPresetAuto);
    wheel_map_save_and_apply(L"Wheel map reset to Auto.");
}

std::wstring wheel_slot_display(const UiSettings& s, int slot)
{
    if (slot == 0) {
        if (s.wheel_steer.empty()) return L"Auto (X)";
        return widen(s.wheel_steer);
    }
    if (slot >= 1 && slot <= 3) {
        std::string v = wheel_kv_get(s.wheel_pedals, kWheelPedalKeys[slot - 1]);
        if (v.empty()) return L"Auto";
        std::string up = v;
        for (char& c : up) c = (char)toupper((unsigned char)c);
        if (up == "NONE") return L"None";
        size_t inv = up.find("INV");
        if (inv != std::string::npos) return widen(up.substr(0, inv)) + L" (inv)";
        return widen(up);
    }
    if (slot >= 4 && slot < kWheelBtnEnd) {
        std::string v = wheel_kv_get(s.wheel_buttons, kWheelBtnSlots[slot - 4].key);
        if (v.empty()) return L"Auto";
        int b = atoi(v.c_str());
        if (b <= 0) return L"None";
        if (b > 128) {
            const int aux_i = (b - 129) / 32 + 1;
            const int aux_b = (b - 129) % 32 + 1;
            return L"Aux" + std::to_wstring(aux_i) + L" Btn " + std::to_wstring(aux_b);
        }
        return L"Btn " + std::to_wstring(b);
    }
    return L"?";
}

void begin_wheel_capture(int id)
{
    WheelRawUi raw = {};
    if (!wheel_host_raw(&raw) || !raw.connected) {
        s_status = L"No wheel detected — plug in your wheel, or pick a preset on the Wheel tab.";
        return;
    }
    s_wcap = id;
    s_wcap_base = raw;
    s_status = L"";
}

void wheel_clear_slot(int id)
{
    const int slot = items()[id].wmap;
    if (slot < 0) return;
    s_edit.wheel_preset = "custom";
    if (slot == 0) {
        s_edit.wheel_steer.clear();
        wheel_map_save_and_apply(L"Steer axis set to Auto.");
    } else if (slot >= 1 && slot <= 3) {
        const char* pk = kWheelPedalKeys[slot - 1];
        std::string cur = wheel_kv_get(s_edit.wheel_pedals, pk);
        /* Toggle between None (for clutch/unused) and Auto on repeated Delete. */
        std::string next = (_stricmp(cur.c_str(), "NONE") == 0) ? "" : "NONE";
        s_edit.wheel_pedals = wheel_kv_set(s_edit.wheel_pedals, pk, next);
        wheel_map_save_and_apply(std::wstring(items()[id].label) + (next.empty() ? L" set to Auto." : L" cleared."));
    } else if (slot >= 4 && slot < kWheelBtnEnd) {
        s_edit.wheel_buttons = wheel_kv_set(s_edit.wheel_buttons, kWheelBtnSlots[slot - 4].key, "0");
        wheel_map_save_and_apply(std::wstring(items()[id].label) + L" cleared.");
    }
}

void wheel_invert_pedal_slot(int id)
{
    const int slot = items()[id].wmap;
    if (slot < 1 || slot > 3) return;
    const char* pk = kWheelPedalKeys[slot - 1];
    std::string cur = wheel_kv_get(s_edit.wheel_pedals, pk);
    if (cur.empty() || _stricmp(cur.c_str(), "NONE") == 0) {
        /* Start from default G29 axis if unset, then invert. */
        static const char* const def_ax[3] = { "Y", "RZ", "S0" };
        cur = def_ax[slot - 1];
    }
    std::string up = cur;
    for (char& c : up) c = (char)toupper((unsigned char)c);
    size_t inv = up.find("INV");
    std::string next = (inv != std::string::npos) ? up.substr(0, inv) : (up + "inv");
    s_edit.wheel_preset = "custom";
    s_edit.wheel_pedals = wheel_kv_set(s_edit.wheel_pedals, pk, next);
    wheel_map_save_and_apply(std::wstring(items()[id].label) + L" -> " + wheel_slot_display(s_edit, slot) + L".");
}

/* Called each UI tick while waiting for a wheel axis or button. Returns true when captured. */
bool poll_wheel_capture()
{
    if (s_wcap < 0) return false;
    WheelRawUi now = {};
    if (!wheel_host_raw(&now) || !now.connected) {
        s_wcap = -1;
        s_status = L"Wheel disconnected.";
        return true;
    }
    const int slot = items()[s_wcap].wmap;
    if (slot >= 0 && slot <= 3) {
        int best = -1;
        float best_d = 0.22f;
        for (int a = 0; a < 8; a++) {
            const float d = fabsf(now.axis[a] - s_wcap_base.axis[a]);
            if (d > best_d) { best_d = d; best = a; }
        }
        if (best >= 0) {
            const int id = s_wcap;
            s_wcap = -1;
            s_edit.wheel_preset = "custom";
            if (slot == 0) {
                s_edit.wheel_steer = kWheelAxisNames[best];
            } else {
                s_edit.wheel_pedals = wheel_kv_set(s_edit.wheel_pedals, kWheelPedalKeys[slot - 1], kWheelAxisNames[best]);
            }
            wheel_map_save_and_apply(std::wstring(items()[id].label) + L" -> " + widen(kWheelAxisNames[best]) + L".");
            return true;
        }
    } else if (slot >= 4 && slot < kWheelBtnEnd) {
        int btn1 = 0;
        const uint32_t newly0 = now.buttons & ~s_wcap_base.buttons;
        if (newly0) {
            for (int b = 0; b < 32; b++) if (newly0 & (1u << b)) { btn1 = b + 1; break; }
        }
        for (int w = 0; !btn1 && w < 7; w++) {
            const uint32_t newly = now.buttons_ext[w] & ~s_wcap_base.buttons_ext[w];
            if (!newly) continue;
            for (int b = 0; b < 32; b++) if (newly & (1u << b)) { btn1 = 32 * (w + 1) + b + 1; break; }
        }
        if (btn1 > 0) {
            const int id = s_wcap;
            s_wcap = -1;
            s_edit.wheel_preset = "custom";
            const std::string num = std::to_string(btn1);
            /* Clear any other slot in WHEEL MAP that already used this button. */
            for (int j = 0; j < kWheelBtnN; j++) {
                if (j + 4 == slot) continue;
                std::string ex = wheel_kv_get(s_edit.wheel_buttons, kWheelBtnSlots[j].key);
                if (!ex.empty() && atoi(ex.c_str()) == btn1)
                    s_edit.wheel_buttons = wheel_kv_set(s_edit.wheel_buttons, kWheelBtnSlots[j].key, "0");
            }
            s_edit.wheel_buttons = wheel_kv_set(s_edit.wheel_buttons, kWheelBtnSlots[slot - 4].key, num);
            wheel_map_save_and_apply(std::wstring(items()[id].label) + L" -> " + wheel_slot_display(s_edit, slot) + L".");
            return true;
        }
    }
    return false;
}

/* ---- drawing ---- */

/* The clear parts of a popup or tag; push_image paints them black, then white. */
COLORREF kKey = RGB(255, 0, 255);
double s_paint_scale = 1;       /* device pixels per unit while painting */
double s_paint_ax = 1;          /* horizontal factor on top of it (paint_ax) */
double s_paint_ox = 0;          /* device x of the layout's left edge (a centred page) */

/* Ultrawide, anamorphic (RSX_ULTRAWIDE=1): the 16:9 backbuffer is stretched
 * over a 21:9 window, so overlays are painted 3/4 as wide to come out
 * undistorted. Native (=2) has a 21:9 backbuffer: no squeeze. */
double paint_ax()
{
    static double ax = 0;
    if (ax == 0) { const char* e = getenv("RSX_ULTRAWIDE"); ax = (e && e[0] == '1' && !e[1]) ? 0.75 : 1.0; }
    return ax;
}

COLORREF grey(int v) { return RGB(v, v, v); }

void fill(HDC dc, int x0, int y0, int x1, int y1, COLORREF c)
{
    RECT r = { x0, y0, x1, y1 };
    HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b);
}

void text(HDC dc, HFONT f, int x, int y, COLORREF c, const std::wstring& s, UINT align = TA_LEFT)
{
    HGDIOBJ o = SelectObject(dc, f);
    SetTextColor(dc, c); SetTextAlign(dc, align | TA_TOP);
    TextOutW(dc, x, y, s.c_str(), (int)s.size());
    SelectObject(dc, o);
}

HFONT font(int h, int weight)
{
    return CreateFontW(-h, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0,
                       L"Segoe UI");
}

/* Draw in device pixels for the duration of a shape: gradients and round
 * caps are filled row by row at full resolution. */
struct DeviceSpace {
    HDC dc; XFORM saved;
    explicit DeviceSpace(HDC d) : dc(d) {
        GetWorldTransform(dc, &saved);
        XFORM id = { 1, 0, 0, 1, 0, 0 }; SetWorldTransform(dc, &id);
    }
    ~DeviceSpace() { SetWorldTransform(dc, &saved); }
};

/* A vertical gradient over a rectangle, one device row at a time. */
template <class F> void vgrad(HDC dc, double x0, double y0, double x1, double y1, F colour)
{
    DeviceSpace ds(dc);
    const double s = s_paint_scale, sx = s * s_paint_ax;
    const int X0 = (int)(x0 * sx + s_paint_ox + 0.5), X1 = (int)(x1 * sx + s_paint_ox + 0.5);
    const int Y0 = (int)(y0 * s + 0.5), Y1 = (int)(y1 * s + 0.5);
    for (int y = Y0; y < Y1; y++) fill(dc, X0, y, X1, y + 1, colour((y + 0.5 - Y0) / (Y1 - Y0)));
}

/* A stadium (rectangle with half-circle ends), filled row by row, its
 * colour a function of the height through it. */
template <class F> void stadium(HDC dc, double x0, double y0, double x1, double y1, F colour)
{
    DeviceSpace ds(dc);
    const double s = s_paint_scale, ax = s_paint_ax;
    const double X0 = x0 * s * ax + s_paint_ox, X1 = x1 * s * ax + s_paint_ox, Y0 = y0 * s, Y1 = y1 * s, r = (Y1 - Y0) / 2, cy = Y0 + r;
    for (int y = (int)Y0; y < (int)(Y1 + 0.999); y++) {
        const double yc = y + 0.5, dy = yc - cy;
        if (dy * dy > r * r) continue;
        const double half = sqrt(r * r - dy * dy), rx = r * ax;   /* the ends are ellipses when squeezed */
        fill(dc, (int)(X0 + rx - half * ax + 0.5), y, (int)(X1 - rx + half * ax + 0.5), y + 1,
             colour((yc - Y0) / (Y1 - Y0)));
    }
}

int lerp(int a, int b, double t) { return (int)(a + (b - a) * (t < 0 ? 0 : t > 1 ? 1 : t)); }

/* The game's pill button: a grey edge, a black (or, focused, red) ring, and a
 * glass face: light grey-blue fading down to the middle, then near-black
 * rising again at the bottom edge. */
void pill(HDC dc, double x0, double y0, double x1, double y1, bool focused)
{
    stadium(dc, x0, y0, x1, y1, [](double) { return grey(46); });
    stadium(dc, x0 + 1, y0 + 1, x1 - 1, y1 - 1, [&](double) { return focused ? RGB(237, 0, 0) : grey(0); });
    stadium(dc, x0 + 3, y0 + 3, x1 - 3, y1 - 3, [](double t) {
        if (t < 0.5) { const double u = t / 0.5;
            return RGB(lerp(123, 57, u), lerp(125, 56, u), lerp(140, 57, u)); }
        const double u = (t - 0.5) / 0.5;
        const int v = u < 0.6 ? lerp(19, 3, u / 0.6) : lerp(3, 60, (u - 0.6) / 0.4);
        return grey(v);
    });
}

/* A triangle shaded between grey values at its corners, rasterised in device
 * pixels with 4x4 coverage at its edges, blended over what is there. */
void shaded_tri(HDC dc, const double (&p)[3][2], const int (&g)[3])
{
    DeviceSpace ds(dc);
    const double s = s_paint_scale;
    double X[3], Y[3];
    for (int k = 0; k < 3; k++) { X[k] = p[k][0] * s * s_paint_ax + s_paint_ox; Y[k] = p[k][1] * s; }
    const double area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
    if (fabs(area) < 1e-6) return;
    auto bary = [&](double x, double y, double* w) {
        w[0] = ((X[1] - x) * (Y[2] - y) - (X[2] - x) * (Y[1] - y)) / area;
        w[1] = ((X[2] - x) * (Y[0] - y) - (X[0] - x) * (Y[2] - y)) / area;
        w[2] = 1 - w[0] - w[1];
    };
    const int x0 = (int)floor(fmin(X[0], fmin(X[1], X[2]))), x1 = (int)ceil(fmax(X[0], fmax(X[1], X[2])));
    const int y0 = (int)floor(fmin(Y[0], fmin(Y[1], Y[2]))), y1 = (int)ceil(fmax(Y[0], fmax(Y[1], Y[2])));
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            int in = 0;
            double w[3];
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    bary(x + (sx + 0.5) / 4, y + (sy + 0.5) / 4, w);
                    in += w[0] >= 0 && w[1] >= 0 && w[2] >= 0;
                }
            if (!in) continue;
            bary(x + 0.5, y + 0.5, w);
            for (double& v : w) v = v < 0 ? 0 : v;
            const double sum = w[0] + w[1] + w[2];
            const int v = (int)((w[0] * g[0] + w[1] * g[1] + w[2] * g[2]) / sum + 0.5);
            const double a = in / 16.0;
            const COLORREF old = GetPixel(dc, x, y);
            auto mix = [&](int o) { return (int)(o * (1 - a) + v * a + 0.5); };
            SetPixelV(dc, x, y, RGB(mix(GetRValue(old)), mix(GetGValue(old)), mix(GetBValue(old))));
        }
}

/* The game's arrow cursor (from the user's screenshot of it, ~28 x 42 pixels
 * at 1080p): a bevelled arrowhead with a tail on its left, tip at (x, y). Its
 * left face is dark with a lighter rim, its right face bright at the tip and
 * greying towards the notch, all inside a thin grey outline. */
void cursor(HDC dc, int x, int y)
{
    /* Tip, end of the left tail, the notch, the right wing. */
    const double T[2] = { x + 0.0, y + 0.0 }, A[2] = { x + 1.3, y + 28.0 },
                 N[2] = { x + 6.2, y + 20.4 }, R[2] = { x + 18.7, y + 20.6 };
    /* The outline: the same shape grown about its middle. */
    const double cx = x + 6.5, cy = y + 17.0;
    auto grow = [&](const double (&q)[2], double k, double* o) { o[0] = cx + (q[0] - cx) * k; o[1] = cy + (q[1] - cy) * k; };
    double t[2], a[2], n[2], r[2];
    /* A black edge outside the outline, so it reads over light lists. */
    grow(T, 1.17, t); grow(A, 1.17, a); grow(N, 1.17, n); grow(R, 1.17, r);
    t[1] -= 1.2;
    shaded_tri(dc, { { t[0], t[1] }, { a[0], a[1] }, { n[0], n[1] } }, { 0, 0, 0 });
    shaded_tri(dc, { { t[0], t[1] }, { n[0], n[1] }, { r[0], r[1] } }, { 0, 0, 0 });
    grow(T, 1.09, t); grow(A, 1.09, a); grow(N, 1.09, n); grow(R, 1.09, r);
    t[1] -= 0.6;
    shaded_tri(dc, { { t[0], t[1] }, { a[0], a[1] }, { n[0], n[1] } }, { 140, 140, 120 });
    shaded_tri(dc, { { t[0], t[1] }, { n[0], n[1] }, { r[0], r[1] } }, { 160, 120, 150 });
    shaded_tri(dc, { { T[0], T[1] }, { A[0], A[1] }, { N[0], N[1] } }, { 70, 115, 4 });       /* left face */
    shaded_tri(dc, { { T[0], T[1] }, { N[0], N[1] }, { R[0], R[1] } }, { 252, 90, 205 });     /* right face */
}

/* Text centred in a box, both ways (the button labels). */
void text_in(HDC dc, HFONT f, int x0, int y0, int x1, int y1, COLORREF c, const wchar_t* s, UINT fmt = DT_CENTER)
{
    HGDIOBJ o = SelectObject(dc, f);
    SetTextColor(dc, c); SetTextAlign(dc, TA_LEFT | TA_TOP);
    RECT r = { x0, y0, x1, y1 };
    DrawTextW(dc, s, -1, &r, fmt | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, o);
}

/* A pill button with its label. */
void button(HDC dc, int x0, int y, const wchar_t* label, bool focused)
{
    static HFONT f = font(17, FW_NORMAL);
    pill(dc, x0, y, x0 + kBtnW, y + kBtnH, focused);
    text_in(dc, f, x0, y, x0 + kBtnW, y + kBtnH - 2, grey(232), label);
}

/* The popup's frame: the scene dimmed around it (key colour), a black edge,
 * flat grey 28, and the dark header gradient at its top. */
void panel(HDC dc, int x0, int y0, int x1, int y1)
{
    fill(dc, 0, 0, kW, kH, kKey);
    fill(dc, x0 - 1, y0 - 1, x1 + 1, y1 + 1, grey(0));
    fill(dc, x0, y0, x1, y1, grey(28));
    vgrad(dc, x0, y0, x1, y0 + 26, [](double t) {
        return t < 0.04 ? RGB(45, 45, 48) : t < 0.1 ? grey(27) : t < 0.3 ? grey(lerp(9, 4, (t - 0.1) / 0.2))
                                                                          : grey(lerp(4, 28, (t - 0.3) / 0.7)); });
}

/* Where each page's name sits on the section bar (layout units), for clicks. */
struct SectionTab { int x0, x1; };
std::vector<SectionTab> s_tabs;

/* A section bar like the Options screen's "General", with the L1 and R1
 * knobs that switch pages; red rules when it is the selected row. Every
 * page is named on it, so the pages either side are visible: the current
 * one bright with a red underline, the others dimmed. A click on a name
 * opens that page. GT5P_SETTINGS_TABS=0: only the current page's name. */
void section_bar(HDC dc, int x0, int x1, int y, bool sel)
{
    static HFONT f = font(16, FW_SEMIBOLD), fk = font(8, FW_BOLD);
    static int tabs_on = -1;
    if (tabs_on < 0) { const char* e = getenv("GT5P_SETTINGS_TABS"); tabs_on = !(e && e[0] == '0'); }
    fill(dc, x0, y, x1, y + 1, sel ? RGB(168, 0, 0) : grey(70));
    vgrad(dc, x0, y + 1, x1, y + kBarH - 1, [](double t) { return grey(lerp(3, 34, t)); });
    fill(dc, x0, y + kBarH - 1, x1, y + kBarH, sel ? RGB(168, 0, 0) : grey(70));
    for (int k = 0; k < 2; k++) {
        const int cx = k ? x1 - 18 : x0 + 18, cy = y + kBarH / 2;
        stadium(dc, cx - 8.5, cy - 8.5, cx + 8.5, cy + 8.5, [](double t) { return grey(lerp(80, 18, t)); });
        stadium(dc, cx - 7.0, cy - 7.0, cx + 7.0, cy + 7.0, [](double t) { return grey(lerp(14, 44, t)); });
        text_in(dc, fk, cx - 9, cy - 9, cx + 9, cy + 9, grey(170), k ? L"R1" : L"L1");
    }
    const auto& secs = sections();
    std::vector<std::wstring> names;
    for (const wchar_t* t : secs) {
        std::wstring s = t;
        if (s != L"HDR") for (size_t i = 1; i < s.size(); i++) s[i] = (wchar_t)towlower(s[i]);   /* VIDEO -> Video */
        names.push_back(s);
    }
    s_tabs.assign(secs.size(), SectionTab{ 0, 0 });
    if (!tabs_on) {
        text_in(dc, f, x0, y, x1, y + kBarH - 1, grey(180), names[s_section].c_str());
        return;
    }
    /* The names share the room between the knobs, evenly spaced; the font
     * steps down if they would not fit. */
    const int a0 = x0 + 36, a1 = x1 - 36;
    static HFONT fonts[4][2];
    static const int sizes[4] = { 14, 13, 12, 11 };
    int pick = 3, total = 0;
    std::vector<int> widths(names.size());
    for (int k = 0; k < 4; k++) {
        if (!fonts[k][0]) { fonts[k][0] = font(sizes[k], FW_NORMAL); fonts[k][1] = font(sizes[k], FW_BOLD); }
        HGDIOBJ o = SelectObject(dc, fonts[k][1]);
        total = 0;
        for (size_t i = 0; i < names.size(); i++) {
            SIZE sz{}; GetTextExtentPoint32W(dc, names[i].c_str(), (int)names[i].size(), &sz);
            widths[i] = sz.cx; total += sz.cx;
        }
        SelectObject(dc, o);
        if (total + 8 * (int)names.size() <= a1 - a0) { pick = k; break; }
    }
    const double gap = names.empty() ? 0 : (double)(a1 - a0 - total) / (double)names.size();
    double x = a0 + gap / 2;
    for (size_t i = 0; i < names.size(); i++) {
        const int tx0 = (int)x, tx1 = (int)(x + widths[i]);
        const bool cur = (int)i == s_section;
        text_in(dc, fonts[pick][cur ? 1 : 0], tx0 - 4, y, tx1 + 4, y + kBarH - 2,
                cur ? grey(245) : grey(120), names[i].c_str());
        if (cur) fill(dc, tx0, y + kBarH - 5, tx1, y + kBarH - 3, RGB(200, 16, 16));
        s_tabs[i] = { (int)(x - gap / 2), (int)(x + widths[i] + gap / 2) };
        x += widths[i] + gap;
    }
}

/* The square drop-down button: black edge (red ring, selected), glass face,
 * white triangle. */
void drop_button(HDC dc, int x, int y, bool sel)
{
    const int s = kDropW;
    fill(dc, x, y, x + s, y + s, sel ? grey(66) : grey(5));
    fill(dc, x + 1, y + 1, x + s - 1, y + s - 1, sel ? RGB(168, 0, 0) : grey(0));
    vgrad(dc, x + 3, y + 3, x + s - 3, y + s - 3, [](double t) {
        if (t < 0.5) { const double u = t / 0.5; return RGB(lerp(123, 74, u), lerp(121, 73, u), lerp(132, 74, u)); }
        const double u = (t - 0.5) / 0.5;
        return grey(u < 0.6 ? lerp(10, 3, u / 0.6) : lerp(3, 38, (u - 0.6) / 0.4)); });
    POINT tri[] = { {x + s / 2 - 5, y + s / 2 - 2}, {x + s / 2 + 5, y + s / 2 - 2}, {x + s / 2, y + s / 2 + 4} };
    HBRUSH b = CreateSolidBrush(grey(231)); HPEN p = CreatePen(PS_SOLID, 1, grey(231));
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    Polygon(dc, tri, 3);
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); DeleteObject(p);
}

/* The open list, over the rows: light grey entries, the highlighted one a
 * pale blue gradient, a dash before the current value. Placed so the
 * current value sits on the value box. */
const int kDropItemH = 29;
/* A list with more entries than fit shows those around the highlighted one: `n` becomes how many, returned is the first. */
int drop_window(int& n)
{
    const int all = n, fit = (kRule2 - kRule1) / kDropItemH;
    if (all <= fit) return 0;
    n = fit;
    const int first = s_drop_sel - fit / 2;
    return first < 0 ? 0 : first > all - fit ? all - fit : first;
}
int drop_top(int row_y, int cur, int n)
{
    int y = row_y - 2 - cur * kDropItemH;
    if (y + n * kDropItemH > kRule2) y = kRule2 - n * kDropItemH;
    if (y < kRule1) y = kRule1;
    return y;
}
void drop_list(HDC dc, const Item& it, int row_y)
{
    static HFONT f = font(16, FW_NORMAL);
    const int cur = choice_index(it);
    int n = (int)it.choices.size();
    const int first = drop_window(n), y0 = drop_top(row_y, cur - first, n);
    const int x0 = kFieldX, x1 = kFieldX + kFieldW;
    fill(dc, x0 + 3, y0 + 3, x1 + 3, y0 + n * kDropItemH + 3, grey(14));   /* shadow */
    for (int i = 0; i < n; i++) {
        const int y = y0 + i * kDropItemH;
        if (first + i == s_drop_sel)
            vgrad(dc, x0, y, x1, y + kDropItemH, [](double t) {
                return RGB(lerp(154, 222, t), lerp(181, 244, t), lerp(206, 250, t)); });
        else fill(dc, x0, y, x1, y + kDropItemH, grey(204));
        fill(dc, x0, y + kDropItemH - 1, x1, y + kDropItemH, grey(127));
        if (first + i == cur) fill(dc, x0 + 11, y + kDropItemH / 2, x0 + 18, y + kDropItemH / 2 + 2, grey(115));
        text_in(dc, f, x0 + 26, y, x1 - 8, y + kDropItemH - 2, grey(51), it.choices[first + i].label, DT_LEFT);
    }
}

/* The bar at the side of a page that scrolls; its arrows are bright where there is more. */
const int kScrollY0 = kRowY, kScrollY1 = kRowY + (kScrollRows - 1) * kScrollPitch + kFieldH;
void scroll_bar(HDC dc)
{
    const int x = kScrollX, y0 = kScrollY0 + 14, y1 = kScrollY1 - 14, n = s_scroll_n;
    fill(dc, x, y0, x + 6, y1, grey(8));
    const int h = (y1 - y0) * kScrollRows / n, y = y0 + (y1 - y0 - h) * s_top / (n - kScrollRows);
    fill(dc, x, y, x + 6, y + h, grey(150));
    for (int k = 0; k < 2; k++) {
        const COLORREF c = grey((k ? s_top < n - kScrollRows : s_top > 0) ? 231 : 62);
        const int ty = k ? kScrollY1 - 2 : kScrollY0 + 2, d = k ? -7 : 7;
        POINT tri[] = { { x + 3, ty }, { x - 4, ty + d }, { x + 10, ty + d } };
        HBRUSH b = CreateSolidBrush(c); HPEN p = CreatePen(PS_SOLID, 1, c);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
        Polygon(dc, tri, 3);
        SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); DeleteObject(p);
    }
}

/* The page: one of the game's settings popups. */
void paint(HDC dc)
{
    static HFONT fTitle = font(19, FW_NORMAL), fRow = font(16, FW_NORMAL), fTag = font(11, FW_SEMIBOLD),
                 fHelp = font(13, FW_NORMAL), fStatus = font(12, FW_NORMAL);
    SetBkMode(dc, TRANSPARENT);
    panel(dc, kPx0, kPy0, kPx1, kPy1);
    text_in(dc, fTitle, kPx0, kPy0 + 3, kPx1, kPy0 + 29, grey(178), L"PC Settings");

    const std::vector<int> r = rows();
    const std::vector<Slot> sl = layout(r);
    if (s_sel >= (int)r.size()) s_sel = (int)r.size() - 1;
    fill(dc, kPx0, kRule1, kPx1, kRule1 + 1, grey(76));
    fill(dc, kPx0, kRule2, kPx1, kRule2 + 1, grey(76));
    int drop_row = -1;
    if (s_scroll_n) scroll_bar(dc);
    for (size_t i = 0; i < r.size(); i++) {
        const int id = r[i], y = sl[i].y;
        const bool sel = (int)i == s_sel;
        if (y < 0) continue;   /* scrolled away */
        if (id == kRowHead) { section_bar(dc, sl[i].x0, sl[i].x1, y, sel); continue; }
        if (id < 0) {
            button(dc, sl[i].x0, y, id == kRowRestart ? L"Restart" : id == kRowDefaults ? L"Defaults" : id == kRowSetup211 ? L"Set up 2.11" : id == kRowMods ? L"Mods" : id == kRowRepairGarage ? L"Repair garage" : L"Close", sel);
            if (sel) cursor(dc, sl[i].x0 + kBtnW / 2 + 2, y + kBtnH / 2);
            continue;
        }
        const Item& it = items()[id];
        const bool over = !launcher_item(it) && gt5p_settings_overridden(it.env);
        if (it.key >= 0 || it.wmap >= 0) {
            /* A binding: the button's name, then its key or wheel axis/button in a box. */
            const int x0 = sl[i].x0, fx = x0 + 185;
            const int rh = it.wmap >= 0 ? kWmapH : kKeyH;
            const bool cap = (it.key >= 0 && s_capture == id) || (it.wmap >= 0 && s_wcap == id);
            text_in(dc, fRow, x0, y, fx - 14, y + rh - 4, over ? grey(100) : grey(190), it.label, DT_RIGHT);
            fill(dc, fx - 1, y - 1, fx + kKeyFieldW + 1, y + rh - 3, sel ? RGB(168, 0, 0) : grey(5));
            fill(dc, fx, y, fx + kKeyFieldW, y + rh - 4, RGB(0, 4, 0));
            std::wstring v;
            if (it.key >= 0) {
                const char* kn = gt5p_key_name(it.get(s_edit));
                v = cap ? L"Press a key" : kn ? widen(kn) : L"?";
            } else {
                v = cap ? (it.wmap == 0 ? L"Turn wheel" : it.wmap <= 3 ? L"Press pedal" : L"Press button")
                        : wheel_slot_display(s_edit, it.wmap);
            }
            text_in(dc, fRow, fx + 10, y, fx + kKeyFieldW - 6, y + rh - 5,
                    cap ? RGB(237, 60, 60) : over ? grey(100) : grey(204), v.c_str(), DT_LEFT | DT_END_ELLIPSIS);
            if (sel && !cap) cursor(dc, fx + kKeyFieldW - 18, y + (rh > 30 ? 8 : 5));
            continue;
        }
        if (it.text) {
            /* Typed text: the value in the field, red with a caret while typing. */
            const bool typing = s_text == id;
            const bool later_t = !over && it.get(s_edit) != it.get(s_boot);
            if (i + 1 < r.size() && r[i + 1] >= 0 && sl[i + 1].y >= 0) {
                const int rule_y = (y + kFieldH + sl[i + 1].y) / 2;
                for (int x = kPx0 + 26; x < kPx1 - 26; x += 7)
                    fill(dc, x, rule_y, x + 2, rule_y + 1, grey(96));
            }
            text_in(dc, fRow, kPx0 + 20, y, kFieldX - 20, y + kFieldH - 2, over ? grey(100) : grey(190), it.label, DT_RIGHT);
            fill(dc, kFieldX - 1, y - 1, kFieldX + kFieldW + 1, y + kFieldH + 1, typing || sel ? RGB(168, 0, 0) : RGB(0, 4, 0));
            fill(dc, kFieldX, y, kFieldX + kFieldW, y + kFieldH, RGB(0, 4, 0));
            fill(dc, kFieldX, y + kFieldH - 1, kFieldX + kFieldW, y + kFieldH, RGB(99, 101, 107));
            const std::string& shown = typing ? s_text_buf : s_edit.player_name;
            const std::wstring v = typing ? widen(shown) + L"_" : shown.empty() ? std::wstring(L"User") : widen(shown);
            text_in(dc, fRow, kFieldX + 12, y, kFieldX + kFieldW - 8, y + kFieldH - 2,
                    typing ? RGB(237, 60, 60) : over ? grey(100) : shown.empty() ? grey(130) : grey(204),
                    v.c_str(), DT_LEFT | DT_END_ELLIPSIS);
            if (later_t)
                text_in(dc, fTag, kPx0 + 28, y, kFieldX, y + kFieldH - 2, RGB(237, 60, 60), L"after restart", DT_LEFT);
            else if (over)
                text_in(dc, fTag, kPx0 + 28, y, kFieldX, y + kFieldH - 2, grey(110),
                        (L"set by " + widen(it.env)).c_str(), DT_LEFT);
            if (sel && !typing) cursor(dc, kFieldX + kFieldW - 18, y + 5);
            continue;
        }
        const bool later = !it.apply && !over && it.get(s_edit) != it.get(s_boot);
        /* A dotted rule centred between every row and the next. */
        if (i + 1 < r.size() && r[i + 1] >= 0 && sl[i + 1].y >= 0) {
            const int rule_y = (y + kFieldH + sl[i + 1].y) / 2;
            for (int x = kPx0 + 26; x < kPx1 - 26; x += 7)
                fill(dc, x, rule_y, x + 2, rule_y + 1, grey(96));
        }
        text_in(dc, fRow, kPx0 + 20, y, kFieldX - 20, y + kFieldH - 2, over ? grey(100) : grey(190), it.label, DT_RIGHT);
        fill(dc, kFieldX, y, kFieldX + kFieldW, y + kFieldH, RGB(0, 4, 0));
        fill(dc, kFieldX, y + kFieldH - 1, kFieldX + kFieldW, y + kFieldH, RGB(99, 101, 107));
        text_in(dc, fRow, kFieldX + 12, y, kFieldX + kFieldW - 8, y + kFieldH - 2, over ? grey(100) : grey(204),
                (it.env && !strcmp(it.env,"PAD_MODERN_CONTROLS") && gt5p_modern_controls_state()<0) ?
                    (gt5p_modern_controls_state()==-2 ? L"Unavailable" : L"Waiting for game") : it.choices[choice_index(it)].label, DT_LEFT | DT_END_ELLIPSIS);
        /* Notes sit in the row's empty left side. */
        if (later)
            text_in(dc, fTag, kPx0 + 28, y, kFieldX, y + kFieldH - 2, RGB(237, 60, 60), L"after restart", DT_LEFT);
        else if (over)
            text_in(dc, fTag, kPx0 + 28, y, kFieldX, y + kFieldH - 2, grey(110),
                    (L"set by " + widen(it.env)).c_str(), DT_LEFT);
        drop_button(dc, kFieldX + kFieldW + 10, y, sel);
        if (sel && !s_drop) cursor(dc, kFieldX + kFieldW + 10 + kDropW / 2 + 1, y + kDropW / 2 + 1);
        if (sel && s_drop) drop_row = (int)i;
    }

    /* The selected item's help, plus live wheel telemetry on WHEEL / WHEEL MAP. */
    std::wstring wheel_line;
    if (wheel_page() || wheel_map_page()) {
        WheelRawUi raw = {};
        if (wheel_host_raw(&raw) && raw.connected) {
            char buf[320];
            int held_btn = 0;
            for (int b = 0; b < 32; b++) if (raw.buttons & (1u << b)) { held_btn = b + 1; break; }
            if (raw.hint[0])
                snprintf(buf, sizeof buf, "Wheel: %s (%04X:%04X) -- %s", raw.name, raw.vid, raw.pid, raw.hint);
            else if (held_btn)
                snprintf(buf, sizeof buf, "Wheel: %s (%04X:%04X%s)  X:%.2f Y:%.2f RZ:%.2f S0:%.2f  Btn %d",
                         raw.name, raw.vid, raw.pid, raw.ffb ? " FFB" : "",
                         raw.axis[0], raw.axis[1], raw.axis[5], raw.axis[6], held_btn);
            else
                snprintf(buf, sizeof buf, "Wheel: %s (%04X:%04X%s)  X:%.2f Y:%.2f RZ:%.2f S0:%.2f",
                         raw.name, raw.vid, raw.pid, raw.ffb ? " FFB" : "",
                         raw.axis[0], raw.axis[1], raw.axis[5], raw.axis[6]);
            wheel_line = widen(buf);
            /* Extra button devices (a USB shifter adapter, #82) and the first held button 129+. */
            if (raw.aux_count > 0) {
                int held_aux = 0;
                for (int b = 96; b < 224 && !held_aux; b++)
                    if (raw.buttons_ext[b / 32] & (1u << (b & 31))) held_aux = b + 33;
                snprintf(buf, sizeof buf, "   + %s%s", raw.aux_name, raw.aux_count > 1 ? " and more" : "");
                wheel_line += widen(buf);
                if (held_aux) wheel_line += L"  Btn " + std::to_wstring(held_aux);
            }
        } else if (raw.hint[0]) {
            wheel_line = L"Wheel: " + widen(raw.hint);
        } else {
            wheel_line = L"Wheel: none detected -- plug in your wheel and ensure its PC software (e.g. Logitech G HUB) is running.";
        }
    }
    if (s_sel >= 0 && s_sel < (int)r.size() && r[s_sel] >= 0) {
        RECT rc = { kPx0 + 40, kHelpY, kPx1 - 40, kRule2 - 6 };
        HGDIOBJ o = SelectObject(dc, fHelp);
        SetTextColor(dc, grey(150)); SetTextAlign(dc, TA_LEFT | TA_TOP);
        std::wstring help = items()[r[s_sel]].help;
        if (env_is(items()[r[s_sel]], "RSX_RT")) {   /* what runs, or why it does not */
            char rt[256];
            if (rsx_d3d12_rt_status(rt, sizeof rt)) help = L"Now: " + widen(rt) + L"\n" + help;
        }
        if (s_capture >= 0)
            help = std::wstring(L"Press the key for ") + items()[s_capture].label +
                   L". Escape (or Circle) cancels.";
        else if (s_text >= 0)
            help = L"Type the name: letters, digits, spaces or . - _ ' (up to 16). Backspace deletes. "
                   L"Enter (or Cross) keeps it, Escape (or Circle) cancels. Empty is \"User\".";
        else if (s_wcap >= 0) {
            const int ws = items()[s_wcap].wmap;
            help = (ws == 0 ? L"Turn your steering wheel to bind " : ws <= 3 ? L"Press the pedal to bind " : L"Press a wheel button to bind ")
                 + std::wstring(items()[s_wcap].label) + L". Escape (or Circle) cancels.";
        }
        if (!wheel_line.empty() && s_capture < 0)
            help = wheel_line + L"\n" + help;
        DrawTextW(dc, help.c_str(), -1, &rc, DT_WORDBREAK | DT_NOPREFIX | DT_CENTER);
        SelectObject(dc, o);
    } else if (s_sel == 0) {
        text_in(dc, fHelp, kPx0, kHelpY, kPx1, kHelpY + 24, grey(150), L"L1 / R1, or Left / Right here: the other settings pages");
    } else if (s_sel >= 0 && s_sel < (int)r.size() && r[s_sel] == kRowRepairGarage) {
        RECT rc = { kPx0 + 40, kHelpY, kPx1 - 40, kRule2 - 6 };
        HGDIOBJ o = SelectObject(dc, fHelp);
        SetTextColor(dc, grey(150)); SetTextAlign(dc, TA_LEFT | TA_TOP);
        DrawTextW(dc, L"Scan your GT5 save for glitched garage cars (missing 2.00+ fields or blank data), back up the save, repair or remove them, and restart.", -1, &rc, DT_WORDBREAK | DT_NOPREFIX | DT_CENTER);
        SelectObject(dc, o);
    } else if (!wheel_line.empty()) {
        text_in(dc, fHelp, kPx0 + 40, kHelpY, kPx1 - 40, kRule2 - 6, grey(150), wheel_line.c_str());
    }
    if (!s_status.empty()) text_in(dc, fStatus, kPx0, kBtnY + kBtnH + 4, kPx1, kPy1 - 2, grey(130), s_status.c_str());
    if (drop_row >= 0) {
        const Item& it = items()[r[drop_row]];
        drop_list(dc, it, sl[drop_row].y);
        int n = (int)it.choices.size();
        const int first = drop_window(n), y0 = drop_top(sl[drop_row].y, choice_index(it) - first, n);
        cursor(dc, kFieldX + kFieldW - 64, y0 + (s_drop_sel - first) * kDropItemH + kDropItemH / 2);
    }
}

/* The quit question, a copy of the game's "Confirmation" popup. */
const int kQx0 = 360, kQx1 = 920, kQy0 = 175, kQy1 = 547, kQbtnY = 480;
const int kQbtnX[2] = { kW / 2 - kBtnW - 10, kW / 2 + 10 };
void paint_quit(HDC dc)
{
    static HFONT fTitle = font(22, FW_NORMAL), fMsg = font(22, FW_NORMAL);
    SetBkMode(dc, TRANSPARENT);
    panel(dc, kQx0, kQy0, kQx1, kQy1);
    text_in(dc, fTitle, kQx0, kQy0 + 4, kQx1, kQy0 + 34, grey(178), L"Confirmation");
    text_in(dc, fMsg, kQx0, 300, kQx1, 342, grey(236), L"Quit Gran Turismo 5?");
    fill(dc, kQx0, 448, kQx1, 449, grey(76));
    button(dc, kQbtnX[0], kQbtnY, L"Cancel", s_quit_sel == 0);
    button(dc, kQbtnX[1], kQbtnY, L"OK", s_quit_sel == 1);
    cursor(dc, kQbtnX[s_quit_sel] + kBtnW / 2 + 2, kQbtnY + kBtnH / 2);
}

void activate(int dir);
void press();
void switch_section(int dir);
void drop_pick();

/* A click at layout position (mx, my). With the list open: pick the entry
 * under it, or close the list. Otherwise: the section bar's knobs switch
 * pages, a value box or drop-down button opens its list, a button presses. */
void click(int mx, int my)
{
    const std::vector<int> r = rows();
    const std::vector<Slot> sl = layout(r);
    if (s_drop) {
        if (s_sel >= 0 && s_sel < (int)r.size() && r[s_sel] >= 0) {
            const Item& it = items()[r[s_sel]];
            int n = (int)it.choices.size();
            const int first = drop_window(n), y0 = drop_top(sl[s_sel].y, choice_index(it) - first, n);
            if (mx >= kFieldX && mx < kFieldX + kFieldW && my >= y0 && my < y0 + n * kDropItemH) {
                s_drop_sel = first + (my - y0) / kDropItemH;
                drop_pick();
                return;
            }
        }
        s_drop = false;
        return;
    }
    if (s_scroll_n && mx >= kScrollX - 10 && mx < kScrollX + 16 && my >= kScrollY0 && my < kScrollY1) {
        if (my < kScrollY0 + 14) scroll_to(s_top - 1);
        else if (my >= kScrollY1 - 14) scroll_to(s_top + 1);
        else scroll_to((my - kScrollY0 - 14) * s_scroll_n / (kScrollY1 - kScrollY0 - 28) - kScrollRows / 2);
        return;
    }
    for (size_t i = 0; i < r.size(); i++) {
        const int id = r[i], y = sl[i].y;
        if (y < 0) continue;   /* scrolled away */
        if (id == kRowHead) {
            if (my >= y && my < y + kBarH && mx >= sl[i].x0 && mx < sl[i].x1) {
                s_sel = 0;
                if (mx < sl[i].x0 + 36) switch_section(-1);
                else if (mx >= sl[i].x1 - 36) switch_section(+1);
                else for (size_t t = 0; t < s_tabs.size(); t++)
                    if (mx >= s_tabs[t].x0 && mx < s_tabs[t].x1 && (int)t != s_section) {
                        switch_section((int)t - s_section);   /* straight to that page */
                        break;
                    }
                return;
            }
        } else if (id < 0) {
            if (my >= y && my < y + kBtnH && mx >= sl[i].x0 && mx < sl[i].x1) { s_sel = (int)i; press(); return; }
        } else if (items()[id].key >= 0 || items()[id].wmap >= 0) {
            const int rh = items()[id].wmap >= 0 ? kWmapH : kKeyH;
            if (my >= y && my < y + rh - 3 && mx >= sl[i].x0 && mx < sl[i].x1) { s_sel = (int)i; press(); return; }
        } else if (my >= y && my < y + kFieldH && mx >= kPx0 && mx < kFieldX + kFieldW + 10 + kDropW) {
            s_sel = (int)i;
            if (mx >= kFieldX) press();
            return;
        }
    }
}

/* Overlay: paint at the backbuffer's scale and hand the backend premultiplied
 * BGRA: full screen, or a tag in the corner. Painted twice, its clear parts
 * (kKey) black and then white: the black pass is the premultiplied colour,
 * and the difference between the passes is how much shows through, exact at
 * antialiased text edges. The clear parts then get black at `dim` alpha. */
void push_image(int lw, int lh, void (*painter)(HDC), bool corner, int dim)
{
    int bw = 0, bh = 0;
    rsx_d3d12_backbuffer_size(&bw, &bh);
    if (bw <= 0 || bh <= 0) return;
    double sc = bh / 720.0;
    const double ax = paint_ax();
    if (lw * sc * ax > bw) sc = bw / (double)lw / ax;
    /* A full-screen page in ultrawide spans the whole backbuffer, its layout
     * centred, so the dimmed scene around it reaches the window's sides. */
    const double ox = (!corner && lw * sc * ax < bw - 1) ? (bw - lw * sc * ax) * 0.5 : 0.0;
    const int w = ox > 0 ? bw : (int)(lw * sc * ax + 0.5), h = (int)(lh * sc + 0.5);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* pass[2] = { nullptr, nullptr };
    HBITMAP bm[2] = { NULL, NULL };
    HDC dc = CreateCompatibleDC(NULL);
    for (int k = 0; k < 2 && dc; k++) bm[k] = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &pass[k], NULL, 0);
    if (!bm[0] || !bm[1]) {
        for (HBITMAP b : bm) if (b) DeleteObject(b);
        if (dc) DeleteDC(dc);
        return;
    }
    HGDIOBJ o = SelectObject(dc, bm[0]);
    SetGraphicsMode(dc, GM_ADVANCED);
    XFORM x = { (FLOAT)(sc * ax), 0, 0, (FLOAT)sc, (FLOAT)ox, 0 };
    SetWorldTransform(dc, &x);
    s_paint_scale = sc; s_paint_ax = ax; s_paint_ox = ox;
    for (int k = 0; k < 2; k++) {
        SelectObject(dc, bm[k]);
        kKey = k ? RGB(255, 255, 255) : RGB(0, 0, 0);
        if (ox > 0) { DeviceSpace ds(dc); fill(dc, 0, 0, w, h, kKey); }
        painter(dc);
    }
    kKey = RGB(255, 0, 255);
    s_paint_scale = 1; s_paint_ax = 1; s_paint_ox = 0;
    GdiFlush();
    uint32_t* p = (uint32_t*)pass[0];
    const uint32_t* q = (const uint32_t*)pass[1];
    for (int i = 0, n = w * h; i < n; i++) {
        const uint32_t c = p[i] & 0xFFFFFFu;
        const int through = (int)((q[i] >> 8) & 255) - (int)((c >> 8) & 255);   /* green channel */
        const uint32_t a = (uint32_t)(255 - (through < 0 ? 0 : through));
        /* over black at `dim`: colour stays, alpha a + (1 - a) * dim */
        const uint32_t out_a = a + (255 - a) * (uint32_t)dim / 255;
        p[i] = (out_a << 24) | c;
    }
    SelectObject(dc, o);
    DeleteObject(bm[1]);
    void* bits = pass[0];
    if (corner) {   /* bottom right, in the game's own margin */
        /* In ultrawide, the corner of the title's centred 16:9 area. */
        const double area = bh * 16.0 / 9.0 * ax;
        const int right = area < bw ? (int)((bw + area) * 0.5) : bw;
        rsx_d3d12_overlay_set(bits, w, h, right - w - (int)(40 * sc * ax), bh - h - (int)(34 * sc));
    } else {
        s_scale = sc; s_scale_x = sc * ax; s_oy = (bh - h) / 2;
        rsx_d3d12_overlay_set(bits, w, h, (bw - w) / 2, s_oy);
        s_ox = (bw - w) / 2 + (int)ox;   /* the layout's left edge, for the mouse */
    }
    DeleteObject(bm[0]); DeleteDC(dc);
}

/* GT5P_SETTINGS_UI_ALPHA: how far the scene around the popups is dimmed,
 * 0-255 (default 186: the game's own popups leave it at about 27%). */
bool modern_active();
void modern_dirty();
int dim_alpha()
{
    static int a = -1;
    if (a < 0) { const char* e = getenv("GT5P_SETTINGS_UI_ALPHA"); a = e ? atoi(e) & 255 : 186; }
    return a;
}

void render_overlay()
{
    if (modern_active()) { modern_dirty(); return; }
    if (s_quit) push_image(kW, kH, paint_quit, false, dim_alpha());
    else if (s_open && s_overlay) push_image(kW, kH, paint, false, dim_alpha());
}

/* The game's Options screen: a tag in its bottom right saying the port's
 * settings are a button away. GT5P_OPTIONS_HINT=0: no tag, and Select does
 * not open the page. */
const int kHintW = 200, kHintH = 37;
void paint_hint(HDC dc)
{
    static HFONT fBtn = font(16, FW_SEMIBOLD), fLbl = font(18, FW_NORMAL);
    SetBkMode(dc, TRANSPARENT);
    fill(dc, 0, 0, kHintW, kHintH, kKey);
    text(dc, fLbl, 92, 8, grey(212), L"PC settings");
    /* The Select button of the device in use (gt5p_glyphs.h): Create, Share,
     * View, minus or the bound key; a PS3 pad keeps the "SELECT" pill. */
    const double sc = s_paint_scale;
    const int hp = (int)(29 * sc + 0.5);
    std::vector<unsigned char> px;
    const int iw = gt5p_glyphs_select_icon(hp, (int)(82 * sc), px);
    if (!iw) {
        pill(dc, 0, 4, 82, kHintH - 4, false);
        text(dc, fBtn, 41, 9, grey(232), L"SELECT", TA_CENTER);
        return;
    }
    DeviceSpace ds(dc);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = iw; bi.bmiHeader.biHeight = -hp;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC mdc = CreateCompatibleDC(dc);
    HBITMAP bm = mdc ? CreateDIBSection(mdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    if (bm) {
        memcpy(bits, px.data(), px.size());
        HGDIOBJ o = SelectObject(mdc, bm);
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        const int dw = (int)(iw * s_paint_ax + 0.5);   /* squeezed with the rest in ultrawide */
        AlphaBlend(dc, (int)((92 - 10) * sc * s_paint_ax + 0.5) - dw, (int)(4 * sc + 0.5), dw, hp, mdc, 0, 0, iw, hp, bf);
        SelectObject(mdc, o);
        DeleteObject(bm);
    }
    if (mdc) DeleteDC(mdc);
}

bool hint_enabled()
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_OPTIONS_HINT"); on = !(e && e[0] == '0'); }
    return on != 0;
}

volatile int s_in_options;     /* the title's Options screen is up (screen files, words) */
volatile int s_opt_project = -1;   /* the same from the title's UI projects: 1, 0, -1 unknown */
/* Options is up: the UI projects decide when they are known (options_project_state). */
bool in_options() { const int p = s_opt_project; return p >= 0 ? p != 0 : s_in_options != 0; }
volatile int s_in_race;        /* a race is loaded (RaceRoot until another screen) */
int s_race_lb_seen;            /* race pause mListBox observed at least once since s_in_race=1 */
bool s_hint_shown;

/* Which screen the title is on, from the screen scripts (.gpb) it reads.
 * GT5P_SETTINGS_UI_DBG=1 prints each one. */
volatile int s_dbg_screens = -1;
int s_opt_word_seen = 0;
/* A title without screen scripts (Gran Turismo 5) names its screens by
 * measured files instead: cellPad passes their labels (PAD_MILESTONE_FILES
 * "<label>=<path tail>") here too. GT5P_SCREEN_ROLES gives each label a role:
 * "<label>:race" starts a race (the page pauses it), "<label>:options" is the
 * Options screen (the hint), "<label>:screen" is any other screen, which ends
 * both. Set per executable from config/targets.json (screen_roles). Returns 1
 * when the label was listed. */
int screen_role_seen(const char* b)
{
    static char list[512]; static int init;
    if (!init) { init = 1; const char* e = getenv("GT5P_SCREEN_ROLES"); if (e) snprintf(list, sizeof list, "%s", e); }
    const size_t n = strlen(b);
    for (const char* p = list; *p; ) {
        const char* c = strchr(p, ',');
        const size_t len = c ? (size_t)(c - p) : strlen(p);
        if (len > n + 1 && p[n] == ':' && !strncmp(p, b, n)) {
            const char* role = p + n + 1; const size_t rl = len - n - 1;
            const int race = rl == 4 && !strncmp(role, "race", 4);
            const int options = rl == 7 && !strncmp(role, "options", 7);
            if (race && !s_in_race) {
                s_race_lb_seen = 0;
                fprintf(stderr, "[settings-ui] screen %s -> in_race=1\n", b);
            }
            s_in_race = race; s_in_options = options;
            gt5p_patches_set_in_race(race);
            if (!race) s_race_lb_seen = 0;
            if (options) s_opt_word_seen = 0;
            if (s_dbg_screens > 0) fprintf(stderr, "[settings-ui] %llu ms screen label %s (%.*s)%c",
                                           GetTickCount64(), b, (int)rl, role, 10);
            return 1;
        }
        if (!c) break;
        p = c + 1;
    }
    return 0;
}
/* GT5P_TOP_MENU_WORD=<addr>=<value> (hex): a guest word that holds that
 * value while the title's top menu is up. Gran Turismo 5 reads no file when
 * it returns to the top menu (from Options or a race's exit), so no label
 * can end those screens; this word does (top_menu_word in targets.json,
 * found by GT5P_MEMSNAP and confirmed with GT5P_WATCH). Checked each UI tick. */
enum { kRaceUnknown = -1, kRaceRunning = 0, kRaceInMenu = 1 };
int race_menu_state();
extern "C" uint8_t* vm_base;

/* Guest reads that may meet an unmapped page (pointers followed from the
 * guest heap). */
bool guest_read(uint32_t a, void* out, size_t n)
{
    if (!vm_base || (unsigned long long)a + n > 0x100000000ull) return false;
    __try { memcpy(out, vm_base + a, n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guest_u32(uint32_t a, uint32_t* v)
{
    uint32_t w;
    if (!guest_read(a, &w, 4)) return false;
    *v = _byteswap_ulong(w);
    return true;
}

/* Gran Turismo 5 2.11 runs each menu as a UI project (OptionProject,
 * GTModeProject, GTTopProject, ...), each held by a container object whose
 * vtable is options_project_vtable in targets.json (GT5P_PROJECT_VTABLE=<hex>
 * [:<project offset>:<name offset>], default offsets 0x18 and 4: container
 * +0x18 -> project, project +4 -> its name). Options is up exactly while a
 * container holds OptionProject (GT5P_OPTIONS_PROJECT names another). This
 * does not depend on the files the screens read, which GT5 Master Mod
 * replaces: with it the hint stayed after Options, also at the top menu, and
 * Select opened this page instead of the mod's debug menu (#102 report).
 * Measured 2026-12-12 from 18 memory snapshots, with Master Mod 2.0.0: GT
 * Mode, its gear popup, the top menu, the Manual, a demo and Options from GT
 * Mode and the top menu (OptionProject in all 6 Options snapshots, none of
 * the other 12). Containers are found in GT5P_PROJECT_RANGE (default the
 * listbox range), re-read every 250 ms and searched again every 2 s or when
 * one goes. Not in races. GT5P_PROJECT_VTABLE=0: screen files only.
 * Returns 1 / 0, or -1 when not configured or no container is found. */
int options_project_state()
{
    static int on = -1;
    static uint32_t vt, off_proj = 0x18, off_name = 4;
    static char want[48] = "OptionProject";
    static unsigned long long lo = 0x40000000ull, hi = 0x50000000ull;
    if (on < 0) {
        on = 0;
        const char* e = getenv("GT5P_PROJECT_VTABLE");
        unsigned v = 0, p = 0x18, n = 4;
        if (e && vm_base && sscanf(e, "%x:%x:%x", &v, &p, &n) >= 1 && v && p < 0x1000 && n < 0x1000) {
            vt = v; off_proj = p; off_name = n; on = 1;
        }
        const char* c = getenv("GT5P_OPTIONS_PROJECT");
        if (c && *c && strlen(c) < sizeof want) snprintf(want, sizeof want, "%s", c);
        const char* r = getenv("GT5P_PROJECT_RANGE");
        if (!r || !*r) r = getenv("GT5P_LISTBOX_RANGE");
        unsigned long long l = 0, h = 0;
        if (r && sscanf(r, "%llx-%llx", &l, &h) == 2 && l < h && h <= 0x100000000ull) { lo = l; hi = h; }
        if (on) fprintf(stderr, "[settings-ui] options from UI projects: vtable %08X (+%X, +%X), %s\n", vt, off_proj, off_name, want);
    }
    if (!on) return -1;
    static std::vector<uint32_t> found;
    static ULONGLONG next_read, next_scan;
    static int last = -1;
    const ULONGLONG now = GetTickCount64();
    if (now < next_read) return last;
    next_read = now + 250;
    if (now >= next_scan || found.empty()) {
        next_scan = now + 2000;
        found.clear();
        const uint32_t be = _byteswap_ulong(vt);
        gt5p_vm::scan_range_be32(vm_base, lo, hi, be, [&](uint32_t hit) {
            found.push_back(hit);
            return found.size() < 256;
        });
    }
    int state = found.empty() ? -1 : 0;
    const size_t wl = strlen(want) + 1;   /* with its terminator: no longer names */
    for (uint32_t o : found) {
        uint32_t w, p, s; char name[sizeof want];
        if (!guest_u32(o, &w) || w != vt) { next_scan = 0; continue; }   /* gone: search again next time */
        if (!guest_u32(o + off_proj, &p) || !p || !guest_u32(p + off_name, &s) || !s || !guest_read(s, name, wl)) continue;
        if (!memcmp(name, want, wl)) { state = 1; break; }
    }
    if (state != last && (state >= 0 || s_dbg_screens > 0))
        fprintf(stderr, "[settings-ui] %llu ms options project %s (%zu containers)\n", now,
                state > 0 ? "loaded" : state == 0 ? "not loaded" : "unknown", found.size());
    last = state;
    return state;
}

void top_menu_poll()
{
    s_opt_project = s_in_race ? -1 : options_project_state();
    static int on = -1; static uint32_t addr, value;
    if (on < 0) {
        const char* e = getenv("GT5P_TOP_MENU_WORD");
        unsigned a = 0, v = 0;
        on = e && vm_base && sscanf(e, "%x=%x", &a, &v) == 2 && a;
        addr = a; value = v;
    }
    if (on && (s_in_options || s_in_race)) {
        uint32_t w; memcpy(&w, vm_base + addr, 4);
        if (_byteswap_ulong(w) == value) {
            if (s_in_options) {
                if (s_dbg_screens > 0) fprintf(stderr, "[settings-ui] %llu ms top menu (word %08X)%c", GetTickCount64(), addr, 10);
                s_in_options = 0; s_opt_word_seen = 0;
            }
            if (s_in_race) {
                static ULONGLONG next_race_check = 0;
                const ULONGLONG now = GetTickCount64();
                if (now >= next_race_check) {
                    next_race_check = now + 1000;
                    const int st = race_menu_state();
                    if (st != kRaceUnknown) {
                        s_race_lb_seen = 1;
                    } else if (s_race_lb_seen) {
                        fprintf(stderr, "[settings-ui] top menu ended race (word %08X=%X)\n", addr, value);
                        s_in_race = 0;
                        s_race_lb_seen = 0;
                    }
                }
            }
        }
    }
    /* GT5P_OPTIONS_WORD=<addr>=<value> (hex): a guest word that holds <value>
     * while Options is open and changes away on leaving Options to ANY menu
     * (including GT Mode, where GT5P_TOP_MENU_WORD does not fire; issue #79).
     * Never clears s_in_race. */
    static int opt_on = -1; static uint32_t opt_addr, opt_val;
    if (opt_on < 0) {
        const char* e = getenv("GT5P_OPTIONS_WORD");
        unsigned a = 0, v = 0;
        opt_on = e && vm_base && sscanf(e, "%x=%x", &a, &v) == 2 && a;
        opt_addr = a; opt_val = v;
    }
    if (opt_on && s_in_options) {
        uint32_t w; memcpy(&w, vm_base + opt_addr, 4);
        if (_byteswap_ulong(w) == opt_val) {
            s_opt_word_seen = 1;
        } else if (s_opt_word_seen) {
            if (s_dbg_screens > 0) fprintf(stderr, "[settings-ui] %llu ms left options (word %08X=%X)%c", GetTickCount64(), opt_addr, _byteswap_ulong(w), 10);
            s_in_options = 0; s_opt_word_seen = 0;
        }
    }
}
void screen_seen(const char* b)
{
    const size_t n = strlen(b);
    if (s_dbg_screens < 0) { const char* e = getenv("GT5P_SETTINGS_UI_DBG"); s_dbg_screens = e && e[0] == '1'; }
    if (screen_role_seen(b)) return;
    if (n < 5 || strcmp(b + n - 4, ".gpb")) return;
    if (s_dbg_screens) fprintf(stderr, "[settings-ui] %llu ms screen %s\n", GetTickCount64(), b);
    /* Entering Options reads OptionRoot (then the gadget layer, DLSGadgetRoot);
     * leaving it reads the top menu's scripts again (TopRoot,
     * TopMenuTemplate); any other screen root also means it has gone. */
    if (!strcmp(b, "OptionRoot.gpb")) s_in_options = 1;
    else if (strcmp(b, "DLSGadgetRoot.gpb") &&
             (strstr(b, "Root.gpb") || strstr(b, "Template.gpb"))) s_in_options = 0;
    /* A race reads RaceRoot with its layers (OnboardMeterRoot, the mode's
     * QuickArcadeRoot, DLSGadgetRoot); any other screen root ends it. A mode
     * whose race root is not listed just never counts as racing. */
    if (!strcmp(b, "RaceRoot.gpb")) s_in_race = 1;
    else if (strcmp(b, "DLSGadgetRoot.gpb") && strcmp(b, "OnboardMeterRoot.gpb") &&
             strcmp(b, "QuickArcadeRoot.gpb") &&
             (strstr(b, "Root.gpb") || strstr(b, "Template.gpb"))) s_in_race = 0;
}

/* Escape in the game window (rsx_d3d12_backend.c calls this on its window
 * thread): ask first, unless GT5P_ESC_CONFIRM=0 or the page cannot be drawn
 * into the picture. Returns 1 when it will ask (the window then stays open). */
int esc_pressed(void)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_ESC_CONFIRM"); on = !(e && e[0] == '0'); }
    if (!on || legacy_ui_flag() || !rsx_d3d12_overlay_available()) return 0;
    InterlockedExchange(&s_quit_req, 1);
    return 1;
}

/* Redraw whichever form is open. */
void redraw()
{
    if (s_quit) { render_overlay(); return; }
    if (!s_open) return;
    if (s_overlay) render_overlay();
    else InvalidateRect(s_wnd, NULL, FALSE);
}

/* ---- memory snapshots (a diagnostic) ----
 *
 * GT5P_MEMSNAP=<milestone>+<ms>[,...]: save every committed page of guest
 * memory once at each of those times, and on F9 over the game, to
 * scratch/memsnap/snapNN.bin as records of [u32 guest address, u32 length,
 * bytes]. Comparing snapshots taken in two states (paused and running, say)
 * finds the variable that tells them apart (scripts/diag/memsnap_diff.py).
 * The files hold game memory: they stay in the gitignored scratch folder. */
// vm_base is declared above top_menu_poll().
extern "C" long long pad_milestone_age_ms(const char* name);

void memsnap_write()
{
    static int n = 0;
    CreateDirectoryA("scratch", NULL);
    CreateDirectoryA("scratch\\memsnap", NULL);
    char path[96];
    snprintf(path, sizeof path, "scratch\\memsnap\\snap%02d.bin", n++);
    FILE* f = fopen(path, "wb");
    if (!f || !vm_base) { if (f) fclose(f); return; }
    unsigned long long total = 0;
    for (unsigned long long a = 0; a < 0x100000000ull;) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(vm_base + a, &mi, sizeof mi)) break;
        const unsigned long long end = (unsigned long long)((uint8_t*)mi.BaseAddress + mi.RegionSize - vm_base);
        if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            for (unsigned long long p = a; p < end && p < 0x100000000ull; p += 0x1000000) {
                const uint32_t len = (uint32_t)((end - p) < 0x1000000 ? (end - p) : 0x1000000);
                const uint32_t ga = (uint32_t)p;
                fwrite(&ga, 4, 1, f); fwrite(&len, 4, 1, f); fwrite(vm_base + p, 1, len, f);
                total += len;
            }
        }
        a = end;
    }
    fclose(f);
    fprintf(stderr, "[memsnap] %s: %llu MB at %llu ms\n", path, total >> 20, GetTickCount64());
}

void memsnap_poll()
{
    static int on = -1;
    static std::vector<std::pair<std::string, long long>> at;
    static std::vector<bool> done;
    static bool f9_was;
    if (on < 0) {
        const char* e = getenv("GT5P_MEMSNAP");
        on = e && *e;
        if (on) {
            std::string s = e;
            size_t i = 0;
            while (i < s.size()) {
                size_t j = s.find(',', i); if (j == std::string::npos) j = s.size();
                std::string tok = s.substr(i, j - i);
                size_t plus = tok.find('+');
                if (plus != std::string::npos) at.push_back({ tok.substr(0, plus), atoll(tok.c_str() + plus + 1) });
                i = j + 1;
            }
            done.assign(at.size(), false);
        }
    }
    if (!on) return;
    for (size_t k = 0; k < at.size(); k++)
        if (!done[k] && pad_milestone_age_ms(at[k].first.c_str()) >= at[k].second) { done[k] = true; memsnap_write(); }
    const bool f9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    if (f9 && !f9_was && GetForegroundWindow() == s_game) memsnap_write();
    f9_was = f9;
}

/* GT5P_SETTINGS_TOGGLE_AT=<milestone>+<ms>[,...]: open or close the page at
 * those times, for scripted runs (F1 and the PS button cannot be scripted). */
void set_open(bool open);
void toggle_poll()
{
    static int on = -1;
    static std::vector<std::pair<std::string, long long>> at;
    static std::vector<bool> done;
    if (on < 0) {
        const char* e = getenv("GT5P_SETTINGS_TOGGLE_AT");
        on = e && *e;
        for (std::string sv = on ? e : ""; !sv.empty();) {
            size_t j = sv.find(','); std::string tok = sv.substr(0, j);
            size_t plus = tok.find('+');
            if (plus != std::string::npos) at.push_back({ tok.substr(0, plus), atoll(tok.c_str() + plus + 1) });
            sv = j == std::string::npos ? "" : sv.substr(j + 1);
        }
        done.assign(at.size(), false);
    }
    if (!on) return;
    for (size_t k = 0; k < at.size(); k++)
        if (!done[k] && pad_milestone_age_ms(at[k].first.c_str()) >= at[k].second) { done[k] = true; set_open(!s_open); }
}

/* Game speed (issue #13, gt5p_present.cpp): F2 in the game window cycles
 * 1x, 2x, 3x, the vblank rate times that. GT5P_GAME_SPEED=0 turns the key
 * off. GT5P_GAME_SPEED_AT=<milestone>+<ms>:<factor>[,...] sets it at those
 * times, for scripted runs (menus must stay at 1x for timed presses). */
extern "C" volatile LONG g_gt5p_game_speed;
static void set_game_speed(LONG speed)
{
    if (speed < 1 || speed > 3 || speed == g_gt5p_game_speed) return;
    InterlockedExchange(&g_gt5p_game_speed, speed);
    fprintf(stderr, "[game-speed] %ldx\n", (long)speed);
}
void game_speed_poll(bool game_fg, uint32_t pad, uint32_t pad_down)
{
    static int on = -1, key_was = 0;
    struct At { std::string ms; long long after; LONG speed; bool done; };
    static std::vector<At> at;
    if (on < 0) {
        const char* e = getenv("GT5P_GAME_SPEED");
        on = !(e && e[0] == '0');
        if (s_speed_pad < 0) InterlockedExchange(&s_speed_pad, gt5p_settings().speed_hotkey_pad);
        if (s_speed_key < 0) InterlockedExchange(&s_speed_key, gt5p_settings().speed_hotkey_key);
        const char* a = getenv("GT5P_GAME_SPEED_AT");
        for (std::string sv = a ? a : ""; !sv.empty();) {
            size_t j = sv.find(','); std::string tok = sv.substr(0, j);
            size_t plus = tok.find('+'), colon = tok.find(':');
            if (plus != std::string::npos && colon != std::string::npos && colon > plus)
                at.push_back({ tok.substr(0, plus), atoll(tok.substr(plus + 1, colon - plus - 1).c_str()),
                               (LONG)atoi(tok.c_str() + colon + 1), false });
            sv = j == std::string::npos ? "" : sv.substr(j + 1);
        }
    }
    for (auto& t : at)
        if (!t.done && pad_milestone_age_ms(t.ms.c_str()) >= t.after) { t.done = true; set_game_speed(t.speed); }
    if (!on) return;
    const int vk = (int)s_speed_key;
    const int key_now = (vk > 0) ? ((GetAsyncKeyState(vk) & 0x8000) != 0) : 0;
    const uint32_t pad_mask = (uint32_t)(s_speed_pad > 0 ? s_speed_pad : 0);
    const bool hit_key = key_now && !key_was;
    const bool hit_pad = pad_chord_hit(pad, pad_down, pad_mask) != 0;
    if ((hit_key || hit_pad) && game_fg && !s_open && !s_quit) {
        set_game_speed(g_gt5p_game_speed % 3 + 1);
        const LONG now_x = g_gt5p_game_speed;
        gt5p_key_toast(now_x == 1 ? "Game speed: 1x (normal)" : now_x == 2 ? "Game speed: 2x" : "Game speed: 3x");
    }
    key_was = key_now;
}

/* The other hotkeys over the game: a key, or one or two controller buttons (#90). Left out if the player
 * bound the game-speed key to the same key. */
bool hotkey_pressed(volatile LONG* key, volatile LONG* pad_set, int* was, bool ok, uint32_t pad, uint32_t pad_down)
{
    const int vk = (int)*key;
    const int now = vk > 0 && (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool hit = (now && !*was && s_speed_key != vk) ||
                     pad_chord_hit(pad, pad_down, (uint32_t)(*pad_set > 0 ? *pad_set : 0));
    *was = now;
    return hit && ok;
}
void hotkeys_poll(bool game_fg, uint32_t pad, uint32_t pad_down)
{
    if (s_ai_key < 0) InterlockedExchange(&s_ai_key, gt5p_settings().ai_driver_key);
    if (s_ai_pad < 0) InterlockedExchange(&s_ai_pad, gt5p_settings().ai_driver_pad);
    if (s_rt_key < 0) InterlockedExchange(&s_rt_key, gt5p_settings().ray_tracing_key);
    if (s_rt_pad < 0) InterlockedExchange(&s_rt_pad, gt5p_settings().ray_tracing_pad);
    if (s_ra_key < 0) InterlockedExchange(&s_ra_key, gt5p_settings().ra_menu_key);
    if (s_ra_pad < 0) InterlockedExchange(&s_ra_pad, gt5p_settings().ra_menu_pad);
    if (s_pic_key < 0) InterlockedExchange(&s_pic_key, gt5p_settings().picture_key);
    if (s_pic_pad < 0) InterlockedExchange(&s_pic_pad, gt5p_settings().picture_pad);
    if (s_vr_recenter_key < 0) InterlockedExchange(&s_vr_recenter_key, gt5p_settings().vr_recenter_key);
    if (s_vr_recenter_pad < 0) InterlockedExchange(&s_vr_recenter_pad, gt5p_settings().vr_recenter_pad);
    g_pad_chords[0] = (unsigned)(s_speed_pad > 0 ? s_speed_pad : 0);
    g_pad_chords[1] = (unsigned)(s_ai_pad > 0 ? s_ai_pad : 0);
    g_pad_chords[2] = (unsigned)(s_rt_pad > 0 ? s_rt_pad : 0);
    g_pad_chords[3] = (unsigned)(s_pic_pad > 0 ? s_pic_pad : 0);
    g_pad_chords[4] = (unsigned)(s_ra_pad > 0 ? s_ra_pad : 0);
    g_pad_chords[5] = (unsigned)(s_vr_recenter_pad > 0 ? s_vr_recenter_pad : 0);
    /* GT5P_PAD_HOTKEYS_ANYWHERE=1 (tests): the controller's work without the focus, as its presses do. */
    static int anywhere = -1;
    if (anywhere < 0) { const char* e = getenv("GT5P_PAD_HOTKEYS_ANYWHERE"); anywhere = e && e[0] == '1'; }
    if (!game_fg && !anywhere) pad_down = 0;
    const bool ok = (game_fg || (anywhere && pad_down)) && !s_open && !s_quit;

    static int pic_was = 0;
    if (hotkey_pressed(&s_pic_key, &s_pic_pad, &pic_was, ok, pad, pad_down)) gt5p_picture_take();

    /* VR seated view recenter (gt5p_vr.cpp). Works in races, menus, and F1 page. */
    static int vr_rec_was = 0;
    if (gt5p_vr_enabled() && hotkey_pressed(&s_vr_recenter_key, &s_vr_recenter_pad, &vr_rec_was, !s_quit, pad, pad_down)) {
        gt5p_vr_recenter();
        gt5p_key_toast("VR view recentered");
    }

    /* The game's adjustments menu (gt5p_ra.cpp). */
    static int ra_was = 0;
    if (hotkey_pressed(&s_ra_key, &s_ra_pad, &ra_was, ok, pad, pad_down)) gt5p_ra_show();

    /* Ray tracing off, or back to the last mode. GT5P_RT_HOTKEY=0 disables both. */
    static int rt_on = -1, rt_was = 0, rt_last = 3;
    if (rt_on < 0) { const char* e = getenv("GT5P_RT_HOTKEY"); rt_on = !(e && e[0] == '0'); }
    if (s_edit.ray_tracing > 0) rt_last = s_edit.ray_tracing;
    if (hotkey_pressed(&s_rt_key, &s_rt_pad, &rt_was, ok && rt_on, pad, pad_down)) {
        const int next = s_edit.ray_tracing ? 0 : rt_last;
        s_edit.ray_tracing = next;
        rsx_d3d12_set_rt(next);
        fprintf(stderr, "[rt] hotkey -> %d\n", next);
        gt5p_key_toast(next ? "Ray tracing: on" : "Ray tracing: off");
    }

    /* A pit stop's refuelling ends early (gt5p_pit.cpp). The message comes once for each stop where it saves a second or more. */
    static bool pit_told = false;
    if (s_pit_pad < 0) InterlockedExchange(&s_pit_pad, gt5p_settings().pit_go_pad);
    const int pit_pad = s_pit_pad;
    const unsigned pit_gain = pit_pad ? gt5p_pit_gain() : 0;
    if (!pit_gain) pit_told = false;
    else if (!pit_told && pit_gain > 1000) {
        pit_told = true;
        gt5p_key_toast(pit_pad == 1 << 12 ? "Triangle (Y): leave the pits now" : "Leave the pits now: your pit button");
    }
    if (pit_gain && ok && pad_chord_hit(pad, pad_down, (uint32_t)pit_pad)) gt5p_pit_go();

    /* The game's own AI drives the player's car, or gives it back. */
    static int ai_was = 0;
    if (hotkey_pressed(&s_ai_key, &s_ai_pad, &ai_was, ok && gt5p_ai_driver_available(), pad, pad_down)) {
        const int on = !gt5p_ai_driver_on();
        gt5p_ai_driver_set(on);
        gt5p_key_toast(!on ? (s_in_race ? "AI driver: off, you drive" : "AI driver: off") :
                       !s_in_race ? "AI driver: on when you race" :
                       gt5p_ai_driver_ready() ? "AI driver: on" : "AI driver: not in this race");
    }
}

/* GT5P_WATCH=addr[,addr...]: print each guest word there whenever it
 * changes (checked every UI tick, ~16 ms), to confirm a candidate found by
 * memsnap_diff.py. addr>off follows a pointer: the word at (word at addr)+off. */
uint32_t guest_word(uint32_t a)
{
    uint32_t w;
    memcpy(&w, vm_base + a, 4);
    return _byteswap_ulong(w);
}

/* "addr>off>off...": the numbers, and the address they lead to (0: not there yet). */
std::vector<uint32_t> guest_path(const char* p)
{
    std::vector<uint32_t> r;
    for (char* q = nullptr;; p = q + 1) {
        r.push_back((uint32_t)strtoul(p, &q, 16));
        if (!q || *q != '>') return r;
    }
}
uint32_t guest_follow(const std::vector<uint32_t>& p)
{
    uint32_t a = p[0];
    for (size_t i = 1; i < p.size(); i++) {
        const uint32_t b = guest_word(a);
        if (b < 0x10000u || b >= 0xF0000000u || (b & 3u)) return 0;
        a = b + p[i];
    }
    return a;
}

/* GT5P_POKE=<milestone>+<ms>:addr=value[,addr=value...]: write guest words
 * (hex, big-endian as the guest reads them) once that long after the screen
 * opened; "!addr" rewrites that one on every poll after; "addr>off" is the
 * word at (the word at addr) + off, and so on for more offsets, as in
 * GT5P_WATCH. A diagnostic, for testing what a variable does (Phase 121's
 * aspect ratio). */
void poke_poll()
{
    static int on = -1;
    static std::string ms_name; static long long ms_at;
    static std::vector<uint32_t> val;
    static std::vector<std::vector<uint32_t>> path;
    static std::vector<bool> keep;
    static bool done;
    if (on < 0) {
        const char* e = getenv("GT5P_POKE");
        on = e && *e && vm_base;
        if (on) {
            std::string s = e;
            const size_t plus = s.find('+'), colon = s.find(':');
            if (plus == std::string::npos || colon == std::string::npos) { on = 0; return; }
            ms_name = s.substr(0, plus); ms_at = atoll(s.c_str() + plus + 1);
            for (size_t i = colon + 1; i < s.size();) {
                size_t j = s.find(',', i); if (j == std::string::npos) j = s.size();
                std::string tok = s.substr(i, j - i);
                const bool k = !tok.empty() && tok[0] == '!';
                if (k) tok.erase(0, 1);
                const size_t eq = tok.find('=');
                if (eq != std::string::npos) {
                    path.push_back(guest_path(tok.c_str()));
                    val.push_back((uint32_t)strtoul(tok.c_str() + eq + 1, nullptr, 16));
                    keep.push_back(k);
                }
                i = j + 1;
            }
        }
    }
    if (!on || pad_milestone_age_ms(ms_name.c_str()) < ms_at) return;
    for (size_t k = 0; k < path.size(); k++) {
        if (done && !keep[k]) continue;
        const uint32_t be = _byteswap_ulong(val[k]);
        const uint32_t a = guest_follow(path[k]);
        if (!a) continue;
        memcpy(vm_base + a, &be, 4);
        if (!done) fprintf(stderr, "[poke] %llu ms %08X = %08X\n", GetTickCount64(), a, val[k]);
    }
    done = true;
}

void watch_poll()
{
    static int on = -1;
    static std::vector<uint32_t> last;
    static std::vector<std::vector<uint32_t>> path;
    if (on < 0) {
        const char* e = getenv("GT5P_WATCH");
        on = e && *e && vm_base;
        for (const char* p = e; on && p && *p;) {
            path.push_back(guest_path(p));
            last.push_back(0xDEADBEEF);
            p = strchr(p, ','); if (p) p++;
        }
    }
    if (!on) return;
    for (size_t k = 0; k < path.size(); k++) {
        const uint32_t a = guest_follow(path[k]);
        if (!a) continue;
        const uint32_t v = guest_word(a);
        if (v != last[k]) {
            if (path[k].size() > 1) fprintf(stderr, "[watch] %llu ms %08X>%X (%08X) = %08X\n", GetTickCount64(), path[k][0], path[k].back(), a, v);
            else fprintf(stderr, "[watch] %llu ms %08X = %08X\n", GetTickCount64(), a, v);
            last[k] = v;
        }
    }
}


/* ---- the Modern style ---- */

void set_quit(bool q);
bool mouse_units(int* lx, int* ly);
gt5p_menu::Question quit_question()
{
    return { L"Quit Gran Turismo 5?", L"Anything since your last save is lost.", L"Quit to Windows", L"Keep playing",
             [] { PostMessageW(s_game, WM_CLOSE, 0, 0); } };
}
#include "gt5p_menu_host.h"

/* What a controller's press can change on the page, in either style: where it is and what the chosen row says.
 * A press that changed something is felt (pad_menu_tick), one that did nothing is not. */
struct MenuPlace {
    int open, view, page, group, row, quit, value, waits;
    bool operator!=(const MenuPlace& o) const { return memcmp(this, &o, sizeof o) != 0; }
};
MenuPlace menu_place()
{
    MenuPlace p{};
    p.open = s_open || s_quit;
    if (!p.open) return p;
    p.waits = (s_capture >= 0) | (s_wcap >= 0) << 1 | (s_text >= 0) << 2;
    int id = -1;
    if (modern_active()) {
        auto& m = s_modern->menu;
        p.view = (int)m.view + 1; p.page = m.page; p.group = m.group_now(); p.row = m.at(); p.quit = m.qsel;
        id = modern_id(p.row);
    } else {
        p.view = s_drop ? 1 + s_drop_sel : 0; p.page = s_section; p.row = s_sel; p.quit = s_quit ? s_quit_sel : 0;
        const std::vector<int> r = rows();
        if (s_sel >= 0 && s_sel < (int)r.size()) id = r[s_sel];
    }
    if (id >= 0 && id < (int)items().size() && items()[id].get) p.value = items()[id].get(s_edit);
    return p;
}
/* 1: a step to another row, group, page or value; 2: something was chosen, opened or closed. */
void menu_felt(const MenuPlace& was, uint32_t act)
{
    if (!was.open || !act || (act & kPs) || !(was != menu_place())) return;
    const int kind = act & (kUp | kDown | kLeft | kRight | kL1 | kR1 | 1u << 8 | 1u << 9) ? 1 : 2;
    if (ui_dbg()) fprintf(stderr, "[settings-ui] felt %d\n", kind);
    pt5::menu_click_install();
    pad_menu_tick(kind);
}
bool modern_active() { return s_modern && s_modern_open; }
void modern_dirty() { s_modern->menu.dirty = true; }

void ask_player(const wchar_t* title, const std::wstring& text, const wchar_t* yes, const wchar_t* no, UINT icon, std::function<void()> f)
{
    if (modern_active()) {
        std::wstring t = text;
        while (!t.empty() && t.back() == L'\n') t.pop_back();
        swap_text(t, L"\n\nProceed?", L"");
        s_modern->menu.ask({ title, t, yes, no, std::move(f) });
        modern_told();
        return;
    }
    const int k = MessageBoxW(nullptr, text.c_str(), title, (*yes ? MB_OKCANCEL : MB_OK) | icon);
    if (f && (k == IDOK || !*yes)) f();
}

/* ---- window ---- */

/* Centre the page over the game. Only when it moved, and asynchronously:
 * the game window belonged to the present thread (with RSX_WINDOW_THREAD=0
 * it still does), and a synchronous
 * SetWindowPos every tick waited on it whenever the game was busy (a shader
 * compile), freezing the page for seconds. An owned window stays above its
 * owner, so the z-order is left alone. */
void place(bool force = false)
{
    static POINT last = { -100000, -100000 };
    RECT rc; GetClientRect(s_game, &rc);
    POINT p = { (rc.right - kW) / 2, (rc.bottom - kH) / 2 };
    if (p.x < 0) p.x = 0;
    if (p.y < 0) p.y = 0;
    ClientToScreen(s_game, &p);
    if (!force && p.x == last.x && p.y == last.y) return;
    last = p;
    SetWindowPos(s_wnd, NULL, p.x, p.y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

bool s_release_wait;     /* closed; the title's input waits for all buttons up */

/* ---- pausing a race (Phase 117) ----
 *
 * Opening the page during a race first presses Start for the title, which
 * pauses it and shows its pause bar. Start toggles, so not when the title is
 * already in a menu: the pause bar and the starting grid's menu are mListBox
 * widgets whose word at +4 (past the vtable) is 3, and whose word at +8 is 7
 * while shown, 3 while hidden (measured with GT5P_MEMSNAP and
 * scripts/diag/memsnap_diff.py; the vtable is menu_listbox_vtable in
 * config/targets.json). They live on the heap, so the page scans guest
 * memory for them when it opens (tens of milliseconds). The heap's range is
 * GT5P_LISTBOX_RANGE=<lo>-<hi> (hex; menu_listbox_range in targets.json),
 * 20000000-40000000 when unset. Gran Turismo 5's objects have the same
 * layout and sit near 0x4F000000 (measured with GT5P_MEMSNAP).
 * GT5P_SETTINGS_PAUSE=0: never press Start. */
std::vector<uint32_t> s_race_boxes;     /* where the last scan found them */
int race_menu_state()
{
    static uint32_t vt = 1;
    if (vt == 1) { const char* e = getenv("GT5P_LISTBOX_VTABLE"); vt = e ? (uint32_t)strtoul(e, nullptr, 16) : 0; }
    if (!vt || !vm_base) return kRaceUnknown;
    static unsigned long long lo = 0x20000000ull, hi = 0x40000000ull; static int range_read;
    if (!range_read) {
        range_read = 1;
        const char* e = getenv("GT5P_LISTBOX_RANGE");
        unsigned long long l = 0, h = 0;
        if (e && sscanf(e, "%llx-%llx", &l, &h) == 2 && l < h && h <= 0x100000000ull) { lo = l; hi = h; }
    }
    int hidden = 0, shown = 0;
    s_race_boxes.clear();
    const uint32_t want = _byteswap_ulong(vt);
    gt5p_vm::scan_range_be32(vm_base, lo, hi, want, [&](uint32_t hit) {
        if ((uint64_t)hit + 12ull <= hi && gt5p_vm::readable(vm_base, hit, 12, false, 0x10000u, 0xF0000000u)) {
            uint32_t w1, w2;
            memcpy(&w1, vm_base + hit + 4, 4);
            memcpy(&w2, vm_base + hit + 8, 4);
            if (_byteswap_ulong(w1) == 3) {
                const uint32_t st = _byteswap_ulong(w2);
                shown += st == 7; hidden += st == 3;
                if ((st == 7 || st == 3) && s_race_boxes.size() < 64) s_race_boxes.push_back(hit);
            }
        }
        return true;
    });
    if (s_dbg_screens > 0) fprintf(stderr, "[settings-ui] race menus: %d shown, %d hidden%c", shown, hidden, 10);
    return shown ? kRaceInMenu : hidden ? kRaceRunning : kRaceUnknown;
}

/* A menu of a race (pause bar, starting grid) is on the screen: a look at the boxes the last scan found. The heap is
 * scanned again only while none of them is one any more, and then rarely. */
int race_menu_shown()
{
    if (!s_in_race) { s_race_boxes.clear(); return 0; }
    const char* e = getenv("GT5P_LISTBOX_VTABLE");
    static const uint32_t want = _byteswap_ulong(e ? (uint32_t)strtoul(e, nullptr, 16) : 0u);
    if (!want || !vm_base) return 0;
    int known = 0, shown = 0;
    for (uint32_t a : s_race_boxes) {
        uint32_t w[3];
        if (!gt5p_vm::readable(vm_base, a, 12)) continue;
        memcpy(w, vm_base + a, 12);
        if (w[0] != want || _byteswap_ulong(w[1]) != 3) continue;
        known++; shown += _byteswap_ulong(w[2]) == 7;
    }
    static ULONGLONG next = 0;
    const ULONGLONG now = GetTickCount64();
    if (!known && now >= next) { next = now + 3000; return race_menu_state() == kRaceInMenu; }
    return shown != 0;
}

ULONGLONG s_inject_until;      /* press Start for the title until then */

bool pause_live_on()
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_SETTINGS_PAUSE_LIVE"); on = !(e && e[0] == '0'); }
    return on != 0;
}

/* [f1-pause] (scripts/test/f1_pause.py) Decide whether opening F1 should send Start to pause a race.
 * With GT5P_SETTINGS_PAUSE_LIVE=1 (default), prefer live hooks (gt5p_player_drives, gt5p_ra_active,
 * gt5p_mouse_menu_up) over the PDIPFS RaceStart file marker and mListBox heap scan so modded or
 * non-standard races still pause and already-open pause/grid menus never toggle off.
 * GT5P_SETTINGS_PAUSE_LIVE=0 restores the file-marker + mListBox path only. */
enum PauseAction { kPauseNo = 0, kPauseYes = 1, kPauseNeedScan = 2 };
PauseAction decide_pause_live(int in_race, int drives, int ra, int menu_up, bool live_on)
{
    if (!live_on) return in_race ? kPauseNeedScan : kPauseNo;
    if (menu_up > 0) return kPauseNo;                    /* pause bar, grid or popup is already drawn */
    /* gt5p_ra_active() also ticks during the top-menu demo and while paused, so only consult it when
     * gt5p_player_drives() is unavailable (GT5P_AI_DRIVER=0) and s_in_race is already set. */
    const bool live_race = drives > 0 || (drives < 0 && in_race && ra > 0);
    if (live_race) return menu_up == 0 ? kPauseYes : kPauseNeedScan;
    return in_race ? kPauseNeedScan : kPauseNo;
}
/* [/f1-pause] */

bool pause_race_if_running()
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_SETTINGS_PAUSE"); on = !(e && e[0] == '0'); }
    if (!on) return false;
    const bool live = pause_live_on();
    const int drives = live ? gt5p_player_drives() : -1;
    const int ra = live ? gt5p_ra_active() : -1;
    const int menu_up = live ? gt5p_mouse_menu_up() : -1;
    const PauseAction act = decide_pause_live(s_in_race, drives, ra, menu_up, live);
    if (act == kPauseNo) {
        fprintf(stderr, "[settings-ui] F1 open: skip pause (in_race=%d drives=%d ra=%d menu_up=%d live=%d)\n",
                (int)s_in_race, drives, ra, menu_up, (int)live);
        return false;
    }
    if (act == kPauseNeedScan) {
        const int st = race_menu_state();
        fprintf(stderr, "[settings-ui] F1 open: in_race=%d drives=%d ra=%d menu_up=%d menu_state=%d (0=running 1=in_menu -1=unknown)\n",
                (int)s_in_race, drives, ra, menu_up, st);
        if (st != kRaceRunning) return false;
    } else {
        fprintf(stderr, "[settings-ui] F1 open: live pause (in_race=%d drives=%d ra=%d menu_up=%d)\n",
                (int)s_in_race, drives, ra, menu_up);
    }
    s_inject_until = GetTickCount64() + 250;
    g_pad_inject_buttons |= kStart;
    return true;
}

void set_open(bool open)
{
    if (open == s_open) return;
    s_open = open;
    s_hint_shown = false;   /* the page's image replaces the tag, and closing clears both */
    /* Closing keeps the title's pads at rest until every button is let go
     * (the loop below): the Circle or Cross that closed the page must not
     * reach the game as a new press. */
    const bool paused_race = open ? pause_race_if_running() : false;
    if (open) g_pad_input_blocked = 1;
    else s_release_wait = true;
    if (open) {
        s_edit = gt5p_settings_file();
        s_edit.launcher_version=s_boot.launcher_version;
        s_edit.launcher_mod=s_boot.launcher_mod;
        s_sel = 1;          /* the page's first item */
        s_drop = false;
        s_status = gt5p_settings_enabled() ? L"" : L"GT5P_NO_SETTINGS is set: changes are not saved.";
        s_overlay = !legacy_ui_flag() && rsx_d3d12_overlay_available();
        if (s_overlay && modern_wanted()) {
            modern_open(gt5p_menu::View::menu);
            if (paused_race) s_inject_until = GetTickCount64() + 250;
            return;
        }
        if (s_overlay) {
            render_overlay();
            if (paused_race) s_inject_until = GetTickCount64() + 250;
            return;
        }
        place(true);
        ShowWindow(s_wnd, SW_SHOW);
        SetForegroundWindow(s_wnd);
        SetFocus(s_wnd);
        InvalidateRect(s_wnd, NULL, FALSE);
    } else if (modern_active()) {
        s_capture = s_wcap = s_text = -1;
        modern_close();
    } else if (s_overlay) {
        rsx_d3d12_overlay_set(nullptr, 0, 0, 0, 0);
    } else {
        ShowWindow(s_wnd, SW_HIDE);
        SetForegroundWindow(s_game);
    }
}

void set_quit(bool q)
{
    if (q == s_quit) return;
    s_quit = q;
    s_hint_shown = false;
    if (q && !s_open) s_edit = gt5p_settings_file();
    if (q && modern_wanted()) { g_pad_input_blocked = 1; modern_open(gt5p_menu::View::ask); }
    else if (q) { g_pad_input_blocked = 1; s_quit_sel = 0; render_overlay(); }
    else if (modern_active()) { s_release_wait = true; modern_close(); }
    else { s_release_wait = true; rsx_d3d12_overlay_set(nullptr, 0, 0, 0, 0); }
}

void quit_choose(int k)
{
    if (k == 1) { set_quit(false); PostMessageW(s_game, WM_CLOSE, 0, 0); }
    else set_quit(false);
}

/* The first button's row (the buttons are last). */
int first_button(const std::vector<int>& r)
{
    int nb = 0;
    for (int id : r) nb += is_button(id);
    return (int)r.size() - nb;
}

/* Up/Down through the rows: the section bar, the items, the buttons as one
 * stop. From a button Down wraps to the bar and Up returns to the last item.
 * With the list open, through its entries. */
void move_sel(int d)
{
    if (s_drop) {
        const std::vector<int> r = rows();
        const int n = (int)items()[r[s_sel]].choices.size();
        static Gt5pFineStep fine;
        const Item& it = items()[r[s_sel]];
        s_drop_sel = many_choices(it) ? fine.go(r[s_sel], s_drop_sel, usual_index(it), n, d, GetTickCount64()) : (s_drop_sel + d + n) % n;
        return;
    }
    const std::vector<int> r = rows();
    const int n = (int)r.size(), fb = first_button(r);
    if (s_sel >= fb) s_sel = d > 0 ? 0 : fb - 1;
    else s_sel = (s_sel + d + n) % n;
    if (s_sel > fb) s_sel = fb;
}

/* The mouse wheel, in Windows' units (120 a notch, positive = up): through the open list, or a page
 * that scrolls. False when nothing moved. */
bool wheel_scroll(int delta)
{
    static int rest;
    rest += delta;
    const int notches = rest / 120;
    if (!notches || s_capture >= 0 || s_text >= 0 || s_wcap >= 0) return false;
    rest -= notches * 120;
    const std::vector<int> r = rows();
    layout(r);
    if (s_drop) {
        const int n = s_sel >= 0 && s_sel < (int)r.size() && r[s_sel] >= 0 ? (int)items()[r[s_sel]].choices.size() : 0;
        const int to = s_drop_sel - notches, was = s_drop_sel;
        if (n) s_drop_sel = to < 0 ? 0 : to >= n ? n - 1 : to;
        return s_drop_sel != was;
    }
    const int was = s_top;
    scroll_to(s_top - 2 * notches);
    return s_top != was;
}

/* L1/R1: the previous or next page. */
void switch_section(int dir)
{
    const int n = (int)sections().size();
    s_section = (s_section + dir + n) % n;
    s_drop = false;
    s_capture = -1;
    s_wcap = -1;
    s_text = -1;
    if (s_sel != 0) s_sel = 1;
    if (ui_dbg()) fprintf(stderr, "[settings-ui] page %ls\n", sections()[s_section]);
}

/* Left/Right: on the bar, switch pages; on an item, step its value; between
 * the buttons, move. Nothing while the list is open. */
void activate(int dir)
{
    if (s_drop) return;
    const std::vector<int> r = rows();
    if (s_sel < 0 || s_sel >= (int)r.size()) return;
    if (r[s_sel] == kRowHead) { switch_section(dir); return; }
    if (r[s_sel] >= 0 && items()[r[s_sel]].key >= 0) {   /* the other column, same line */
        const int other = key_item((items()[r[s_sel]].key + 8) % 16);
        for (int i = 0; i < (int)r.size(); i++) if (r[i] == other) s_sel = i;
        return;
    }
    if (r[s_sel] >= 0 && items()[r[s_sel]].wmap >= 0) {  /* the other column, same line */
        const int other = wmap_item((items()[r[s_sel]].wmap + kWmapRows) % (2 * kWmapRows));
        for (int i = 0; other >= 0 && i < (int)r.size(); i++) if (r[i] == other) s_sel = i;
        return;
    }
    if (r[s_sel] >= 0) { change(r[s_sel], dir); return; }
    const int fb = first_button(r), nb = (int)r.size() - fb;
    s_sel = fb + ((s_sel - fb + dir + nb) % nb);
}

/* The highlighted list entry becomes the value. */
void drop_pick()
{
    const std::vector<int> r = rows();
    s_drop = false;
    if (s_sel < 0 || s_sel >= (int)r.size() || r[s_sel] < 0) return;
    const Item& it = items()[r[s_sel]];
    if (s_drop_sel >= 0 && s_drop_sel < (int)it.choices.size() && (s_drop_sel != choice_index(it) || (it.env && !strcmp(it.env,"PAD_MODERN_CONTROLS"))))
        set_value(r[s_sel], it.choices[s_drop_sel].value);
}

/* Cross/Enter: on an item, open its list (or, open, pick); on the bar, the
 * next page; on a button, press it. */
void press()
{
    if (s_drop) { drop_pick(); return; }
    const std::vector<int> r = rows();
    if (s_sel < 0 || s_sel >= (int)r.size()) return;
    if (r[s_sel] == kRowHead) { switch_section(+1); return; }
    if (r[s_sel] >= 0 && items()[r[s_sel]].key >= 0) { begin_capture(r[s_sel]); return; }
    if (r[s_sel] >= 0 && items()[r[s_sel]].wmap >= 0) { begin_wheel_capture(r[s_sel]); return; }
    if (r[s_sel] >= 0 && items()[r[s_sel]].text) { begin_text(r[s_sel]); return; }
    if (r[s_sel] >= 0) { s_drop = true; s_drop_sel = choice_index(items()[r[s_sel]]); return; }
    change(r[s_sel], +1);
}

/* Circle/Escape: close the list if it is open, else the page. */
void back()
{
    if (s_capture >= 0) { s_capture = -1; s_status = L"Not changed."; }
    else if (s_text >= 0) { s_text = -1; s_status = L"Not changed."; }
    else if (s_wcap >= 0) { s_wcap = -1; s_status = L"Not changed."; }
    else if (s_drop) s_drop = false;
    else set_open(false);
}

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bm = CreateCompatibleBitmap(dc, kW, kH);
        HGDIOBJ o = SelectObject(mem, bm);
        SetGraphicsMode(mem, GM_ADVANCED);
        kKey = RGB(0, 0, 0);   /* the window has no scene behind it */
        paint(mem);
        kKey = RGB(255, 0, 255);
        BitBlt(dc, 0, 0, kW, kH, mem, 0, 0, SRCCOPY);
        SelectObject(mem, o); DeleteObject(bm); DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_KEYDOWN:
        /* Keys posted to this window drive the overlay and the quit question
         * too (tests). */
        if (modern_active() && s_capture < 0 && s_text < 0 && s_wcap < 0) {
            if (w == VK_F1) set_open(!s_open); else modern_key((int)w);
            return 0;
        }
        if (s_quit) {
            switch (w) {
            case VK_LEFT: case VK_RIGHT: s_quit_sel ^= 1; break;
            case VK_RETURN: case VK_SPACE: quit_choose(s_quit_sel); return 0;
            case VK_ESCAPE: case VK_BACK: set_quit(false); return 0;
            default: return 0;
            }
            redraw();
            return 0;
        }
        if (s_capture >= 0) { capture_key((int)w); redraw(); return 0; }
        if (s_text >= 0) { text_key((int)w); redraw(); return 0; }
        if (s_wcap >= 0) {
            if (w == VK_ESCAPE || w == VK_BACK) { s_wcap = -1; s_status = L"Not changed."; redraw(); }
            return 0;
        }
        switch (w) {
        case VK_UP:    move_sel(-1); break;
        case VK_DOWN:  move_sel(+1); break;
        case VK_LEFT:  activate(-1); break;
        case VK_RIGHT: activate(+1); break;
        case VK_RETURN: case VK_SPACE: press(); break;
        case VK_DELETE: {
            const std::vector<int> r = rows();
            if (s_sel >= 0 && s_sel < (int)r.size() && r[s_sel] >= 0 && items()[r[s_sel]].wmap >= 0)
                wheel_clear_slot(r[s_sel]);
            else return 0;
            break;
        }
        case 'I': {
            const std::vector<int> r = rows();
            if (s_sel >= 0 && s_sel < (int)r.size() && r[s_sel] >= 0 && items()[r[s_sel]].wmap >= 1 && items()[r[s_sel]].wmap <= 3)
                wheel_invert_pedal_slot(r[s_sel]);
            else return 0;
            break;
        }
        case VK_PRIOR: switch_section(-1); break;
        case VK_NEXT:  switch_section(+1); break;
        case VK_ESCAPE: case VK_BACK: back(); break;
        case VK_F1: set_open(!s_open); break;
        default: return 0;
        }
        redraw();
        return 0;
    case WM_MOUSEWHEEL:
        if (modern_active()) s_modern->menu.wheel((short)HIWORD(w) / 120.f);
        else if (s_open && wheel_scroll((short)HIWORD(w))) redraw();
        return 0;
    case WM_LBUTTONDOWN:
        if (modern_active()) {
            s_modern->menu.mouse((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l));
            s_modern->menu.click(); s_modern->menu.release(); modern_sync();
            return 0;
        }
        click(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_ACTIVATE:
        /* Clicking the game behind the page closes it. */
        if (LOWORD(w) == WA_INACTIVE && s_open && (HWND)l == s_game) set_open(false);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

BOOL CALLBACK find_game(HWND h, LPARAM)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h) || GetWindow(h, GW_OWNER) != NULL)
        return TRUE;
    wchar_t cls[64] = L"";
    GetClassNameW(h, cls, 64);
    if (!wcscmp(cls, L"ConsoleWindowClass") || !wcscmp(cls, L"PseudoConsoleWindow") ||
        !wcscmp(cls, L"gt5p_settings") || !wcscmp(cls, L"gt5p_profview"))
        return TRUE;
    s_game = h;
    return FALSE;
}

/* The game window's mouse position in layout units, or false when outside. */
bool mouse_units(int* lx, int* ly)
{
    POINT c; GetCursorPos(&c); ScreenToClient(s_game, &c);
    /* The picture's rectangle in the client: all of it, or letterboxed by
     * the backend's output pass (borderless, 1440p). */
    int px = 0, py = 0, pw = 0, ph = 0; rsx_d3d12_output_rect(&px, &py, &pw, &ph);
    int bw = 0, bh = 0; rsx_d3d12_backbuffer_size(&bw, &bh);
    c.x -= px; c.y -= py;
    if (pw <= 0 || ph <= 0 || bw <= 0 ||
        c.x < 0 || c.y < 0 || c.x >= pw || c.y >= ph) return false;
    /* Picture pixels to backbuffer pixels, then to layout units. */
    const double bx = c.x * (double)bw / pw, by = c.y * (double)bh / ph;
    *lx = (int)((bx - s_ox) / s_scale_x); *ly = (int)((by - s_oy) / s_scale);
    return true;
}

DWORD WINAPI ui_thread(LPVOID)
{
    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndproc; wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"gt5p_settings"; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassW(&wc);
    while (!s_game) { Sleep(500); EnumWindows(find_game, 0); }
    s_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, wc.lpszClassName, L"GT5P settings",
                            WS_POPUP, 0, 0, kW, kH, s_game, NULL, wc.hInstance, NULL);
    SetLayeredWindowAttributes(s_wnd, 0, 242, LWA_ALPHA);
    fprintf(stderr, "[settings-ui] page ready over window %p (%s): F1 or the PS button\n",
            (void*)s_game, s_wnd ? "ok" : "CreateWindow failed");
    s_boot = gt5p_settings_file();
    s_boot.launcher_version=getenv("GT5P_GAME_VERSION") && !strcmp(getenv("GT5P_GAME_VERSION"),"02.11") ? 211 : 104;
    { const char* m = getenv("GT5P_MOD_ACTIVE"); s_boot.launcher_mod = m ? atoi(m) : 0; }
    g_pad_screen_hook = screen_seen;
    rsx_d3d12_on_escape = esc_pressed;
    { const char* e = getenv("GT5P_SETTINGS_UI"); if (e && e[0] == '1') set_open(true); }
    { const char* e = getenv("GT5P_QUIT_UI"); if (e && e[0] == '1') InterlockedExchange(&s_quit_req, 1); }

    int f1_was = 0;
    uint32_t pad_was = 0;
    ULONGLONG repeat_at = 0;
    bool modal_was = false;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (!IsWindow(s_game)) return 0;

        // Repaint the overlay when a live resolution switch changes the backbuffer size.
        static int ov_bw_was = 0, ov_bh_was = 0;
        int ov_bw = 0, ov_bh = 0;
        rsx_d3d12_backbuffer_size(&ov_bw, &ov_bh);
        if (ov_bw != ov_bw_was || ov_bh != ov_bh_was) {
            ov_bw_was = ov_bw; ov_bh_was = ov_bh;
            if (s_open || s_quit) render_overlay();
        }
        // Poll results arrive after the UI request; refresh the displayed game value.
        static int modern_was=-2;
        const int modern_now=gt5p_modern_controls_state();
        if(modern_now!=modern_was && (modern_now<0 || !gt5p_modern_controls_pending())) {
            modern_was=modern_now;
            if(modern_now>=0)s_edit.modern_controls=modern_now!=0;
            if(s_open)redraw();
        }
        /* Escape from the game window asks to quit; over the page it closes it. */
        if (InterlockedExchange(&s_quit_req, 0) && !s_open) set_quit(true);

        /* F1 over the game opens the page (inside the legacy window,
         * WM_KEYDOWN closes it; the overlay reads its keys below). */
        const bool game_fg = GetForegroundWindow() == s_game;
        const int f1 = (GetAsyncKeyState(VK_F1) & 0x8000) != 0;
        if (f1 && !f1_was && game_fg && !s_quit) {
            if (!s_open) set_open(true);
            else if (s_overlay) set_open(false);
        }
        f1_was = f1;

        /* GT5P_LIVE_TEST=<s> (a test): every s seconds, the next live renderer change, as from
         * this page but without touching the saved settings. */
        {
            static int every = -1, step = 0;
            static ULONGLONG next = 0;
            if (every < 0) { const char* e = getenv("GT5P_LIVE_TEST"); every = e ? atoi(e) : 0; }
            const ULONGLONG t = every > 0 ? GetTickCount64() : 0;
            if (every > 0 && !next) next = t + (ULONGLONG)every * 1000;
            if (every > 0 && !s_quit && t >= next) {
                static const struct { const char* what; void (*set)(int); int v; } seq[] = {
                    { "resolution", rsx_d3d12_set_resolution, 1440 }, { "upscaling", rsx_d3d12_set_dlss_mode, 2 },
                    { "upscaler", rsx_d3d12_set_upscaler, 3 },        { "upscaler", rsx_d3d12_set_upscaler, 2 },
                    { "upscaler", rsx_d3d12_set_upscaler, 3 },        { "ray tracing", rsx_d3d12_set_rt, 5 },
                    { "resolution", rsx_d3d12_set_resolution, 1080 }, { "upscaler", rsx_d3d12_set_upscaler, 1 },
                    { "upscaling", rsx_d3d12_set_dlss_mode, 4 },      { "RT quality", rsx_d3d12_set_rt_quality, 2 },
                    { "frame generation", rsx_d3d12_set_fg_mode, 1 }, { "frame generation type", rsx_d3d12_set_fg_backend, 2 },
                    { "upscaler", rsx_d3d12_set_upscaler, 2 },        { "frame generation type", rsx_d3d12_set_fg_backend, 1 },
                    { "frame generation type", rsx_d3d12_set_fg_backend, 0 }, { "upscaler", rsx_d3d12_set_upscaler, 1 },
                    { "frame generation", rsx_d3d12_set_fg_mode, 0 },
                    { "ray tracing", rsx_d3d12_set_rt, 3 },           { "upscaling", rsx_d3d12_set_dlss_mode, 0 },
                    { "ray tracing", rsx_d3d12_set_rt, 0 },           { "resolution", rsx_d3d12_set_resolution, 720 } };
                /* GT5P_LIVE_TEST_AA=<mode>: only this, once: the upscaler's mode (0..6). */
                const char* aa = getenv("GT5P_LIVE_TEST_AA");
                const auto c = aa && *aa ? std::remove_cv_t<std::remove_reference_t<decltype(seq[0])>>{
                                               "upscaling", rsx_d3d12_set_dlss_mode, atoi(aa) }
                                         : seq[step % (sizeof seq / sizeof seq[0])];
                step++;
                fprintf(stderr, "[live-test] %d: %s -> %d\n", step, c.what, c.v);
                c.set(c.v);
                if (aa && *aa) every = 0;
                next = t + (ULONGLONG)every * 1000;
            }
        }

        /* Overlay and quit question: the keyboard and mouse while the game
         * window has the focus, a held arrow repeating. A key already held
         * when either opens (the Escape that asked) is not a press. */
        static const int keys[] = { VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_SPACE,
                                    VK_ESCAPE, VK_BACK, VK_LBUTTON, VK_PRIOR, VK_NEXT, 'Q', 'W', VK_DELETE, 'I' };
        static uint8_t key_was[256];
        static ULONGLONG key_repeat_at;
        const bool modal = s_quit || (s_open && s_overlay);
        const bool modern_new = modal && !modal_was, waiting = s_capture >= 0 || s_text >= 0;
        if (modal && !modal_was)
            for (int vk : keys) key_was[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
        const int wheel = rsx_d3d12_take_overlay_wheel();
        /* No focus needed: Windows sends the wheel to the window under the pointer. */
        if (modern_active()) {
            if (modal) modern_mouse(modern_new, game_fg, wheel);
        } else if (wheel && modal_was && s_open && s_overlay && !s_quit && wheel_scroll(wheel)) redraw();
        modal_was = modal;
        /* Waiting for a binding's key: every key, its first new press. */
        if ((s_capture >= 0 || s_text >= 0) && s_open && s_overlay && game_fg) {
            for (int vk = 8; vk < 256; vk++) {
                const bool held = (GetAsyncKeyState(vk) & 0x8000) != 0;
                const bool hit = held && !s_cap_was[vk];
                s_cap_was[vk] = held;
                if (hit && s_capture >= 0) { capture_key(vk); redraw(); }
                else if (hit && s_text >= 0) { text_key(vk); redraw(); }
            }
            if (s_capture < 0 && s_text < 0)   /* the key that ended the wait is not a page press */
                for (int vk : keys) key_was[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
        } else if (modern_active()) {
        } else if (modal && game_fg) {
            const ULONGLONG t = GetTickCount64();
            bool changed = false;
            for (int vk : keys) {
                const bool held = (GetAsyncKeyState(vk) & 0x8000) != 0;
                const bool arrow = vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT;
                bool hit = held && !key_was[vk];
                if (hit && arrow) key_repeat_at = t + 380;
                else if (held && key_was[vk] && arrow && t >= key_repeat_at) { hit = true; key_repeat_at = t + 110; }
                key_was[vk] = held;
                if (!hit) continue;
                if (s_quit) {
                    changed = true;
                    switch (vk) {
                    case VK_LEFT: case VK_RIGHT: s_quit_sel ^= 1; break;
                    case VK_RETURN: case VK_SPACE: quit_choose(s_quit_sel); break;
                    case VK_ESCAPE: case VK_BACK: set_quit(false); break;
                    case VK_LBUTTON: {
                        int lx, ly;
                        if (!mouse_units(&lx, &ly)) break;
                        for (int k = 0; k < 2; k++)
                            if (lx >= kQbtnX[k] && lx < kQbtnX[k] + kBtnW && ly >= kQbtnY && ly < kQbtnY + kBtnH)
                                quit_choose(k);
                        break;
                    }
                    default: changed = false;
                    }
                    continue;
                }
                if (!s_open) continue;
                if (s_wcap >= 0) {
                    if (vk == VK_ESCAPE || vk == VK_BACK) { back(); changed = true; }
                    continue;
                }
                changed = true;
                switch (vk) {
                case VK_UP:    move_sel(-1); break;
                case VK_DOWN:  move_sel(+1); break;
                case VK_LEFT:  activate(-1); break;
                case VK_RIGHT: activate(+1); break;
                case VK_RETURN: case VK_SPACE: press(); break;
                case VK_ESCAPE: case VK_BACK: back(); break;
                case VK_DELETE: {
                    const std::vector<int> r = rows();
                    if (s_sel >= 0 && s_sel < (int)r.size() && r[s_sel] >= 0 && items()[r[s_sel]].wmap >= 0)
                        wheel_clear_slot(r[s_sel]);
                    else changed = false;
                    break;
                }
                case 'I': {
                    const std::vector<int> r = rows();
                    if (s_sel >= 0 && s_sel < (int)r.size() && r[s_sel] >= 0 && items()[r[s_sel]].wmap >= 1 && items()[r[s_sel]].wmap <= 3)
                        wheel_invert_pedal_slot(r[s_sel]);
                    else changed = false;
                    break;
                }
                case VK_PRIOR: case 'Q': switch_section(-1); break;   /* Q/W: the game's L1/R1 keys */
                case VK_NEXT:  case 'W': switch_section(+1); break;
                case VK_LBUTTON: {
                    int lx, ly;
                    if (mouse_units(&lx, &ly)) click(lx, ly);
                    break;
                }
                }
            }
            if (changed) redraw();
        }

        /* The key that ended a wait is not a press on the page either. */
        if (modern_active()) modern_keys(modern_new || waiting, game_fg);

        /* Controllers: PS toggles the page; while the page or the question is
         * up, the d-pad and face buttons drive it, a held direction
         * repeating. The buttons come from the game's own pad polls (every
         * frame); polling here as well would run SDL's controller update on
         * two threads at once. */
        const uint32_t pad = g_pad_menu_buttons, down = pad & ~pad_was;
        const ULONGLONG now = GetTickCount64();
        { static int dbg = -1;   /* GT5P_SETTINGS_UI_DBG=1: the buttons the page sees */
          if (dbg < 0) { const char* e = getenv("GT5P_SETTINGS_UI_DBG"); dbg = e && e[0] == '1'; }
          if (dbg && pad != pad_was) fprintf(stderr, "[settings-ui] %llu ms pad %05X\n", now, pad); }
        const uint32_t dirs = kUp | kDown | kLeft | kRight;
        uint32_t act = down;
        if (pad & dirs & pad_was) { if (now >= repeat_at) { act |= pad & dirs; repeat_at = now + 110; } }
        else if (down & dirs) repeat_at = now + 380;
        const MenuPlace pressed_at = act ? menu_place() : MenuPlace{};
        if (modern_active() && (s_quit || s_open) && !(down & kPs) && s_capture < 0 && s_wcap < 0 && s_text < 0) modern_pad(act);
        else if (s_quit && modern_active()) {}
        else if (s_quit) {
            if (act & (kLeft | kRight)) { s_quit_sel ^= 1; redraw(); }
            if (act & kCross) quit_choose(s_quit_sel);
            else if (act & kCircle) set_quit(false);
        } else if ((down & kSelect) && !s_open && in_options() && hint_enabled() && game_fg) set_open(true);
        else if ((down & kPs) && (s_open || game_fg)) set_open(!s_open);
        else if (s_open && (s_capture >= 0 || s_wcap >= 0 || s_text >= 0)) {
            if (act & kCircle) { back(); redraw(); }
            else if ((act & kCross) && s_text >= 0) { text_key(VK_RETURN); redraw(); }
        }
        else if (s_open) {
            if (act & kUp) move_sel(-1);
            if (act & kDown) move_sel(+1);
            if (act & kLeft) activate(-1);
            if (act & kRight) activate(+1);
            if (act & kCross) press();
            if (act & kL1) switch_section(-1);
            if (act & kR1) switch_section(+1);
            if (act & kCircle) back();
            if (act && s_open) redraw();
        }
        menu_felt(pressed_at, act);
        pad_was = pad;
        if (s_release_wait && !s_open && !s_quit && !(pad & 0xFFFFu)) { g_pad_input_blocked = 0; s_release_wait = false; }
        else if (s_open || s_quit) s_release_wait = false;

        /* The title's Options screen: show the tag while nothing else is up. */
        const bool want_hint = in_options() && !s_open && !s_quit && !modern_active() && hint_enabled() && !legacy_ui_flag() &&
                               rsx_d3d12_overlay_available();
        static int hint_id;
        if (want_hint && s_hint_shown && gt5p_glyphs_select_id() != hint_id) s_hint_shown = false;   /* new device or key */
        if (want_hint != s_hint_shown) {
            if (want_hint) { hint_id = gt5p_glyphs_select_id(); push_image(kHintW, kHintH, paint_hint, true, 0); }
            else if (!s_open && !s_quit) rsx_d3d12_overlay_set(nullptr, 0, 0, 0, 0);
            s_hint_shown = want_hint;
        }

        /* Live wheel capture and telemetry refresh on WHEEL / WHEEL MAP. */
        if (s_open) {
            if (s_wcap >= 0) {
                if (poll_wheel_capture()) redraw();
            }
            if (wheel_page() || wheel_map_page()) {
                static ULONGLONG w_next = 0;
                static WheelRawUi w_last = {};
                if (now >= w_next) {
                    w_next = now + 66;   /* ~15 Hz telemetry refresh */
                    WheelRawUi wr = {};
                    wheel_host_raw(&wr);
                    bool diff = wr.connected != w_last.connected || wr.buttons != w_last.buttons
                             || strcmp(wr.hint, w_last.hint) != 0;
                    if (!diff && wr.connected)
                        for (int a = 0; a < 8; a++)
                            if (fabsf(wr.axis[a] - w_last.axis[a]) >= 0.02f) { diff = true; break; }
                    if (diff) { w_last = wr; redraw(); }
                }
            }
        } else {
            s_wcap = -1;
        }

        if (s_style_changed) modern_switch();
        modern_tick();

        if (s_inject_until && GetTickCount64() >= s_inject_until) { g_pad_inject_buttons &= ~kStart; s_inject_until = 0; }
        if (pause_live_on() && !s_in_race && gt5p_mouse_menu_up() <= 0) {
            const int drives = gt5p_player_drives();
            if (drives > 0) {
                s_in_race = 1;
                s_race_lb_seen = 0;
                gt5p_patches_set_in_race(1);
                fprintf(stderr, "[settings-ui] live race detected (drives=%d) -> in_race=1\n", drives);
            }
        }
        memsnap_poll();
        watch_poll();
        poke_poll();
        gt5p_mouse_poll(s_game, s_in_race, s_open || s_quit);
        toggle_poll();
        cellPad_set_in_race(s_in_race);
        cellPad_set_race_menu(cellPad_keyboard_arrows() ? race_menu_shown() : 0);
        gt5p_patches_set_in_race(s_in_race);
        g_rsx_in_replay = s_in_race && gt5p_player_drives() == 0;
        game_speed_poll(GetForegroundWindow() == s_game, pad, down);
        hotkeys_poll(GetForegroundWindow() == s_game, pad, down);
        top_menu_poll();
        if (s_open && !s_overlay) place();
        Sleep(16);
    }
}

}  // namespace

/* For the stall dump (GT5P_STALL_MEMSNAP=1, gt5p_present.cpp). */
extern "C" void gt5p_memsnap_write(void) { memsnap_write(); }

/* Start the page unless GT5P_SETTINGS_UI=0. Needs a window, so not headless. */
extern "C" void gt5p_start_settings_ui(void)
{
    const char* e = getenv("GT5P_SETTINGS_UI");
    if ((e && e[0] == '0') || getenv("PS3_HEADLESS")) return;
    HANDLE h = CreateThread(NULL, 1024 * 1024, ui_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    fprintf(stderr, "[settings-ui] thread %s\n", h ? "started" : "FAILED");
    if (h) CloseHandle(h);
}
