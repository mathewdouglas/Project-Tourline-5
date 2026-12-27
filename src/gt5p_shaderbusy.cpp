/* "Compiling shaders" and "Loading shaders" indicators over the game window.
 *
 * The D3D12 backend compiles a guest program's shaders, and builds its
 * pipeline, on the thread that replays frames, so the picture stops while it
 * does: about 9 s the first time the showroom is entered without a shader
 * cache, and short stalls whenever a new screen needs new pipelines. This
 * shows a small badge in the corner of the game window while that happens,
 * from a thread and window of its own (like the F3 profiler), so it keeps
 * animating while the game's own frame is frozen.
 *
 * Two badges, one place. "Compiling shaders" is demand work: a draw is
 * waiting for a shader or a pipeline. "Loading shaders" is the quieter badge
 * (smaller, dimmer) for preload work the player is not waiting on: the
 * background startup warmup, race loading preparation, and anything else made
 * for a recorded recipe rather than for a draw. The backend counts the two
 * apart (g_rsx_shader_busy / g_rsx_shader_demand_total and
 * g_rsx_shader_preload_busy / g_rsx_shader_preload_total, rsx_d3d12_backend.c).
 * If both would show, only "Compiling shaders" does.
 *
 * A third, wider badge, "Preparing shaders N / M", shows while the guest is
 * held for the preparation before start (Preload known shaders > Before
 * start, or once after a GPU driver change; g_rsx_startup_prep_done/total,
 * GT5 Phase 44). The player is waiting on it, so it follows the
 * "Compiling shaders" setting and shows without delay.
 *
 * A badge appears once its work has gone on for a moment, so a single quick
 * pipeline does not flash it, and stays until 0.7 s after the last item, so a
 * burst reads as one. It counts the shaders and pipelines of the burst.
 *
 * Messages ("Picture saved", "Ray tracing: on") and the game's speed are part of
 * the game's picture instead (gt5p_note.h, GT5P_NOTES_IN_PICTURE). The badges
 * above stay windows, because they show while no new picture comes.
 *
 * They are painted like the F1 page and the game's own popups (0.6.3): a
 * black edge, flat grey with the dark header gradient, red accents; the
 * preparation before start is a centred card with a progress bar.
 * GT5P_SHADER_BADGE_STYLE=0 paints the earlier blue pills.
 * GT5P_PREP_PAGE_TEST=<seconds> (test) shows the preparation page with
 * simulated progress for that long once the game window exists
 * ("<seconds>,disc": the disc shader pass's page, gt5p_disc_shaders.cpp).
 *
 * In the Modern style (GT5P_MENU_STYLE) that page looks like the launcher, at the
 * screen's real pixels (gt5p_menu_prep.h); GT5P_PREP_PAGE_STYLE=0 keeps the card.
 *
 * [video] shader_indicator in gt5p_settings.toml, the F1 page, or
 * GT5P_SHADER_INDICATOR=0 turn "Compiling shaders" off. [video]
 * preload_indicator, the F1 page, or GT5P_PRELOAD_INDICATOR=1 turn "Loading
 * shaders" on (off by default). RSX_SHADER_INDICATOR_LEGACY=1 makes the
 * backend count preload work as demand work again, as before the split.
 */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "gt5p_dpi.h"
#include "gt5p_note.h"
#include "gt5p_menu_sign.h"
#include "gt5p_ds_click.h"
#include "gt5p_glyphs.h"
#include "gt5p_settings.h"

extern "C" {
extern volatile LONG g_rsx_shader_busy;            /* rsx_d3d12_backend.c */
extern volatile LONG g_rsx_shader_demand_total;
extern volatile LONG g_rsx_shader_preload_busy;
extern volatile LONG g_rsx_shader_preload_total;
extern volatile LONG g_rsx_startup_prep_done;      /* preparation before start */
extern volatile LONG g_rsx_startup_prep_total;
extern volatile LONG g_rsx_startup_prep_menu;      /* the first items: the menu set */
/* gt5p_disc_shaders.cpp: the disc shader pass (stage 1 reading, 2 building, 3 finishing). */
extern volatile long g_disc_stage, g_disc_read_done, g_disc_read_total, g_disc_done, g_disc_total, g_disc_stop;
extern volatile long long g_disc_seeded;
extern volatile int g_pad_device_family;            /* cellPad.c */
int pad_host_menu_poll(void);
void pad_menu_tick(int kind);
}

namespace {

const int kMargin = 16;

/* One badge: a layered window of its own and the burst state that drives it. */
struct Badge {
    const wchar_t* cls;       /* window class */
    const wchar_t* label;
    const char* tag;          /* for the log line */
    int w, h, font, dot, ring;   /* size, font height, spinner dot radius, spinner ring radius */
    COLORREF fill, edge, text, hue;   /* hue: spinner colour at full strength */
    BYTE alpha;
    ULONGLONG delay_ms;       /* sustained activity before it shows */
    volatile LONG* enabled;
    HWND wnd;
    bool shown;
    LONG burst;               /* shaders + pipelines since the burst began */
    int phase;                /* spinner step */
    LONG last_total, burst_base;
    ULONGLONG act_start, last_act, shown_at, last_spin;
    POINT last_pos;
    HFONT hfont;
};

HWND s_game;
}  // namespace
extern "C" volatile LONG g_gt5p_game_speed;   /* gt5p_present.cpp */
namespace {
volatile LONG s_enabled = 1;           /* "Compiling shaders" */
volatile LONG s_preload_enabled = 0;   /* "Loading shaders" */

Badge s_main = { L"gt5p_shaderbusy", L"Compiling shaders", "shader-badge", 236, 38, -15, 2, 8,
                 RGB(20, 23, 30), RGB(52, 120, 220), RGB(230, 233, 240), RGB(52, 140, 255), 235, 200,
                 &s_enabled };
Badge s_pre  = { L"gt5p_shaderpreload", L"Loading shaders", "preload-badge", 196, 30, -13, 2, 7,
                 RGB(24, 26, 30), RGB(70, 78, 92), RGB(168, 174, 186), RGB(150, 175, 215), 170, 400,
                 &s_preload_enabled };
Badge s_boot = { L"gt5p_shaderprep", L"Preparing shaders", "prep-badge", 300, 38, -15, 2, 8,
                 RGB(20, 23, 30), RGB(52, 120, 220), RGB(230, 233, 240), RGB(52, 140, 255), 235, 0,
                 &s_enabled };

/* Game speed above 1x (issue #13): top right, no spinner. */
volatile LONG s_speed_enabled = 1;
Badge s_speed = { L"gt5p_gamespeed", L"Speed 2x", "speed-badge", 112, 30, -13, 2, 7,
                  RGB(20, 23, 30), RGB(220, 150, 40), RGB(240, 236, 228), RGB(220, 150, 40), 225, 0,
                  &s_speed_enabled };

/* Debug report export toast: top right, no spinner, auto-hides after 2.5 s. */
volatile LONG s_dbg_enabled = 1;
volatile ULONGLONG s_dbg_until = 0;
wchar_t s_dbg_buf[96] = L"Debug report saved";
SRWLOCK s_dbg_lk = SRWLOCK_INIT;
Badge s_dbg = { L"gt5p_debugtoast", s_dbg_buf, "debug-toast", 196, 30, -13, 2, 7,
                RGB(20, 23, 30), RGB(60, 190, 90), RGB(236, 242, 238), RGB(60, 190, 90), 230, 0,
                &s_dbg_enabled };

BOOL CALLBACK find_game(HWND h, LPARAM)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h) || GetWindow(h, GW_OWNER) != NULL)
        return TRUE;
    wchar_t cls[64] = L"";
    GetClassNameW(h, cls, 64);
    if (!wcscmp(cls, L"ConsoleWindowClass") || !wcscmp(cls, L"PseudoConsoleWindow") ||
        !wcsncmp(cls, L"gt5p_", 5))
        return TRUE;
    s_game = h;
    return FALSE;
}

/* The clear colour of the layered windows (keyed out). */
const COLORREF kClear = RGB(255, 0, 255);
int s_style = -1;
bool gt_style()
{
    if (s_style < 0) { const char* e = getenv("GT5P_SHADER_BADGE_STYLE"); s_style = !(e && e[0] == '0'); }
    return s_style != 0;
}
COLORREF grey(int v) { return RGB(v, v, v); }
int lerp(int a, int b, double t) { return (int)(a + (b - a) * (t < 0 ? 0 : t > 1 ? 1 : t)); }
void fill(HDC dc, int x0, int y0, int x1, int y1, COLORREF c)
{
    RECT r = { x0, y0, x1, y1 };
    static int dc_brush = -1;
    if (dc_brush < 0) { const char* e = getenv("GT5P_SHADER_BUSY_DCBRUSH"); dc_brush = !(e && e[0] == '0'); }
    if (dc_brush) {
        SetDCBrushColor(dc, c);
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    } else {
        HBRUSH br = CreateSolidBrush(c); FillRect(dc, &r, br); DeleteObject(br);
    }
}
template <class F> void vgrad(HDC dc, int x0, int y0, int x1, int y1, F colour)
{
    for (int y = y0; y < y1; y++) fill(dc, x0, y, x1, y + 1, colour((y + 0.5 - y0) / (y1 - y0)));
}
void text_in(HDC dc, HFONT f, int x0, int y0, int x1, int y1, COLORREF c, const std::wstring& s, UINT fmt)
{
    HGDIOBJ o = SelectObject(dc, f);
    SetTextColor(dc, c);
    RECT r = { x0, y0, x1, y1 };
    DrawTextW(dc, s.c_str(), -1, &r, fmt | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, o);
}
HFONT gt_font(int h, int weight)
{
    if (gt5p_menu_modern()) {   /* each weight is a family of its own */
        const wchar_t* face = gt5p_menu_gdi_font(weight > FW_NORMAL);
        if (wcscmp(face, L"Segoe UI")) return CreateFontW(-h, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, face);
    }
    return CreateFontW(-h, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
}
/* The game's popup frame (as the F1 page's panel): black edge, grey 28 and
 * the dark gradient of its header band. */
const COLORREF kPlate = RGB(11, 12, 14);   /* the F1 page's Modern style: the launcher's dark */
void gt_panel(HDC dc, int x0, int y0, int x1, int y1, int header)
{
    if (gt5p_menu_modern()) {
        fill(dc, x0, y0, x1, y1, RGB(36, 37, 39));
        fill(dc, x0 + 1, y0 + 1, x1 - 1, y1 - 1, kPlate);
        return;
    }
    fill(dc, x0, y0, x1, y1, grey(0));
    fill(dc, x0 + 1, y0 + 1, x1 - 1, y1 - 1, grey(28));
    vgrad(dc, x0 + 1, y0 + 1, x1 - 1, y0 + 1 + header, [](double t) {
        return t < 0.04 ? RGB(45, 45, 48) : t < 0.1 ? grey(27) : t < 0.3 ? grey(lerp(9, 4, (t - 0.1) / 0.2))
                                                                          : grey(lerp(4, 28, (t - 0.3) / 0.7)); });
}
/* A progress bar: a dark trough with a grey edge, filled with the red of the
 * game's selection rules, brighter at the top. */
void gt_bar(HDC dc, int x0, int y0, int x1, int y1, double frac)
{
    if (gt5p_menu_modern()) {
        const int c = (y0 + y1) / 2, xe = x0 + (int)((x1 - x0) * (frac < 0 ? 0 : frac > 1 ? 1 : frac));
        fill(dc, x0, c - 2, x1, c + 2, RGB(52, 53, 56));
        fill(dc, x0, c - 2, xe, c + 2, RGB(246, 246, 244));
        return;
    }
    fill(dc, x0, y0, x1, y1, grey(70));
    fill(dc, x0 + 1, y0 + 1, x1 - 1, y1 - 1, grey(6));
    const int xe = x0 + 2 + (int)((x1 - x0 - 4) * (frac < 0 ? 0 : frac > 1 ? 1 : frac));
    if (xe > x0 + 2)
        vgrad(dc, x0 + 2, y0 + 2, xe, y1 - 2, [](double t) {
            return t < 0.45 ? RGB(lerp(250, 214, t / 0.45), lerp(70, 10, t / 0.45), lerp(70, 10, t / 0.45))
                            : RGB(lerp(200, 120, (t - 0.45) / 0.55), 0, 0); });
}
/* The busy mark: four short red-and-grey ticks, the lit one moving. */
void gt_ticks(HDC dc, int x, int cy, int phase)
{
    for (int i = 0; i < 4; i++) {
        const int age = (phase / 2 - i + 4) % 4;
        const COLORREF c = gt5p_menu_modern() ? (age == 0 ? grey(246) : age == 1 ? grey(140) : grey(60))
                         : age == 0 ? RGB(237, 0, 0) : age == 1 ? RGB(130, 16, 16) : grey(60);
        fill(dc, x + i * 6, cy - 5, x + i * 6 + 3, cy + 6, c);
    }
}
/* One labelled progress row of the page: name, bar, "done / total". */
void page_row(HDC dc, HFONT f, int x0, int x1, int y, const wchar_t* name, LONG done, LONG total)
{
    const bool active = total > 0 && done < total;
    text_in(dc, f, x0, y, x0 + 110, y + 22, total > 0 ? grey(active ? 236 : 160) : grey(90), name, DT_LEFT);
    gt_bar(dc, x0 + 116, y + 4, x1 - 120, y + 18, total > 0 ? (double)done / total : 0);
    std::wstring c = total > 0 ? std::to_wstring(done) + L" / " + std::to_wstring(total) : L"none learned";
    text_in(dc, f, x1 - 112, y, x1, y + 22, total > 0 ? grey(204) : grey(90), c, DT_RIGHT);
}
std::wstring mmss(ULONGLONG ms)
{
    wchar_t s[32]; const unsigned sec = (unsigned)(ms / 1000);
    swprintf(s, 32, L"%u:%02u", sec / 60, sec % 60);
    return s;
}
/* Behind the page: dark like the game's loading screens, or like the launcher. */
void page_back(Badge& b, HDC dc)
{
    if (gt5p_menu_modern()) { fill(dc, 0, 0, b.w, b.h, kPlate); return; }
    vgrad(dc, 0, 0, b.w, b.h, [](double t) { return grey(lerp(2, 16, t < 0.7 ? t / 0.7 : 1)); });
    fill(dc, 0, b.h - 3, b.w, b.h - 2, RGB(120, 0, 0));
}
/* The preparation before start: the whole game window (nothing has been
 * presented yet, so it is otherwise blank), dark like the game's loading
 * screens, with a popup card holding a bar for the menu set, one for the
 * race set and the total with elapsed and remaining time. */
ULONGLONG s_page_began;
ULONGLONG s_test_from, s_test_ms;   /* GT5P_PREP_PAGE_TEST */
bool s_test_disc;                   /* GT5P_PREP_PAGE_TEST=<s>,disc */
/* The disc shader pass: reading the disc, then building; Enter or a controller's lower face button stops it. */
int s_prep_glyphs = GT5P_GLYPHS_KEYBOARD;   /* the button the page shows (prep_pad) */
ULONGLONG s_build_began;
struct DiscState { long stage, rd, rt, bd, bt; long long seeded; double frac; ULONGLONG elapsed, left; };   /* left: ms, 0 unknown */
DiscState disc_state()
{
    long stage = g_disc_stage, rd = g_disc_read_done, rt = g_disc_read_total, bd = g_disc_done, bt = g_disc_total;
    long long seeded = g_disc_seeded;
    const ULONGLONG now = GetTickCount64();
    if (s_test_ms && s_test_disc) {
        const double f = (double)(now - s_test_from) / (double)s_test_ms;
        rt = 36450; bt = 35650; stage = f < 0.2 ? 1 : 2;
        rd = (long)(rt * (f < 0.2 ? f / 0.2 : 1)); bd = f < 0.2 ? 0 : (long)(bt * (f - 0.2) / 0.8); seeded = bd * 2;
    }
    if (rd > rt) rd = rt; if (bd > bt) bd = bt;
    /* Reading is about a tenth of the time. */
    const double frac = stage >= 4 ? (bt > 0 ? (double)bd / bt : 0) : stage <= 1 ? (rt > 0 ? 0.1 * rd / rt : 0) : 0.1 + 0.9 * (bt > 0 ? (double)bd / bt : 1);
    if (!s_page_began) s_page_began = now;
    if (stage >= 2 && !s_build_began) s_build_began = now;
    static bool s_pairs; if (stage == 6 && !s_pairs) { s_pairs = true; s_build_began = now; }   /* a count of its own */
    ULONGLONG left = 0;
    if ((stage == 2 || stage == 6) && s_build_began && bd > bt / 50 && now - s_build_began > 5000 && bd < bt)
        left = (ULONGLONG)((double)(now - s_build_began) * (bt - bd) / (bd ? bd : 1));
    return { stage, rd, rt, bd, bt, seeded, frac, now - s_page_began, left };
}
void paint_disc_page(Badge& b, HDC dc)
{
    static HFONT fTitle = gt_font(19, FW_NORMAL), fMsg = gt_font(15, FW_NORMAL), fRow = gt_font(15, FW_NORMAL),
                 fBig = gt_font(15, FW_SEMIBOLD), fNote = gt_font(13, FW_NORMAL);
    SetBkMode(dc, TRANSPARENT);
    page_back(b, dc);
    const int cw = 640, ch = 268, x0 = (b.w - cw) / 2, y0 = (b.h - ch) / 2, x1 = x0 + cw, y1 = y0 + ch;
    gt_panel(dc, x0, y0, x1, y1, 30);
    text_in(dc, fTitle, x0, y0 + 3, x1, y0 + 31, grey(178), L"Preparing shaders", DT_CENTER);
    text_in(dc, fMsg, x0 + 24, y0 + 44, x1 - 24, y0 + 66, grey(236),
            g_disc_stage == 6 ? L"This graphics driver is slow at the last step, so it is done once for every car and track."
                              : L"Building the shaders of every car and track on your GT5 disc, so they do not stutter.", DT_CENTER);
    const DiscState d = disc_state();
    const long stage = d.stage, rd = d.rd, rt = d.rt, bd = d.bd, bt = d.bt;
    fill(dc, x0 + 1, y0 + 80, x1 - 1, y0 + 81, grey(76));
    page_row(dc, fRow, x0 + 28, x1 - 28, y0 + 92, L"Game disc", stage >= 2 ? rt : rd, rt);
    page_row(dc, fRow, x0 + 28, x1 - 28, y0 + 122, stage == 4 || stage == 6 ? L"Race pipelines" : stage == 5 ? L"Pipelines" : L"Shaders", bd, bt);
    fill(dc, x0 + 28, y0 + 156, x1 - 28, y0 + 157, grey(50));
    gt_bar(dc, x0 + 28, y0 + 166, x1 - 28, y0 + 184, d.frac);
    std::wstring left = L"Elapsed " + mmss(d.elapsed);
    if (d.left) left += L"   about " + mmss(d.left) + L" left";
    if (d.seeded > 0) left += L"   driver stages " + std::to_wstring(d.seeded);
    text_in(dc, fNote, x0 + 28, y0 + 188, x1 - 28, y0 + 208, grey(150), left, DT_LEFT);
    text_in(dc, fBig, x0 + 28, y0 + 188, x1 - 28, y0 + 208, grey(236), std::to_wstring((int)(100.0 * d.frac)) + L"%", DT_RIGHT);
    text_in(dc, fNote, x0 + 28, y0 + 214, x1 - 28, y0 + 232, grey(130),
            stage == 6 ? std::wstring(L"Once per graphics driver and picture setting.") :
            stage >= 4 ? std::wstring(L"Saving graphics pipelines for faster race loading.") :
            stage == 3 ? std::wstring(L"Finishing the shaders already started...")
                       : std::wstring(L"Reuses compatible shaders across updates."), DT_LEFT);
    fill(dc, x0 + 1, y1 - 34, x1 - 1, y1 - 33, grey(76));
    gt_ticks(dc, x0 + 28, y1 - 17, b.phase);
    text_in(dc, fNote, x0 + 60, y1 - 32, x1 - 28, y1 - 2, grey(190),
            std::wstring(L"Press ") + (s_prep_glyphs == GT5P_GLYPHS_PLAYSTATION ? L"Cross" : s_prep_glyphs == GT5P_GLYPHS_XBOX ? L"A" :
                s_prep_glyphs == GT5P_GLYPHS_NINTENDO ? L"B" : L"Enter") + L" to play now: the rest is built at the next start.", DT_LEFT);
}
void paint_page(Badge& b, HDC dc)
{
    if (g_disc_stage || (s_test_ms && s_test_disc)) { paint_disc_page(b, dc); return; }
    static HFONT fTitle = gt_font(19, FW_NORMAL), fMsg = gt_font(15, FW_NORMAL), fRow = gt_font(15, FW_NORMAL),
                 fBig = gt_font(15, FW_SEMIBOLD), fNote = gt_font(13, FW_NORMAL);
    SetBkMode(dc, TRANSPARENT);
    page_back(b, dc);
    const int cw = 600, ch = 250, x0 = (b.w - cw) / 2, y0 = (b.h - ch) / 2, x1 = x0 + cw, y1 = y0 + ch;
    gt_panel(dc, x0, y0, x1, y1, 30);
    text_in(dc, fTitle, x0, y0 + 3, x1, y0 + 31, grey(178), L"Preparing shaders", DT_CENTER);
    text_in(dc, fMsg, x0 + 24, y0 + 44, x1 - 24, y0 + 66, grey(236),
            L"Building the shaders this PC needs, so menus and races do not stutter.", DT_CENTER);
    LONG total = g_rsx_startup_prep_total, d0 = g_rsx_startup_prep_done, mn = g_rsx_startup_prep_menu;
    if (s_test_ms && !total) {
        total = 4096; mn = 1450;
        d0 = (LONG)(total * (double)(GetTickCount64() - s_test_from) / (double)s_test_ms);
    }
    const LONG done = d0 < total ? d0 : total, menu = mn < total ? mn : total, race = total - menu;
    const LONG mdone = done < menu ? done : menu, rdone = done - mdone;
    fill(dc, x0 + 1, y0 + 80, x1 - 1, y0 + 81, grey(76));
    page_row(dc, fRow, x0 + 28, x1 - 28, y0 + 92, L"Menus", mdone, menu);
    page_row(dc, fRow, x0 + 28, x1 - 28, y0 + 122, L"Races", rdone, race);
    fill(dc, x0 + 28, y0 + 156, x1 - 28, y0 + 157, grey(50));
    gt_bar(dc, x0 + 28, y0 + 166, x1 - 28, y0 + 184, total > 0 ? (double)done / total : 0);
    const ULONGLONG now = GetTickCount64();
    if (!s_page_began) s_page_began = now;
    const ULONGLONG el = now - s_page_began;
    std::wstring left = L"Elapsed " + mmss(el);
    if (done > total / 20 && done < total && el > 3000)
        left += L"   about " + mmss((ULONGLONG)((double)el * (total - done) / done)) + L" left";
    text_in(dc, fNote, x0 + 28, y0 + 188, x1 - 28, y0 + 208, grey(150), left, DT_LEFT);
    text_in(dc, fBig, x0 + 28, y0 + 188, x1 - 28, y0 + 208, grey(236),
            total > 0 ? std::to_wstring((int)(100.0 * done / total)) + L"%" : std::wstring(), DT_RIGHT);
    fill(dc, x0 + 1, y1 - 34, x1 - 1, y1 - 33, grey(76));
    gt_ticks(dc, x0 + 28, y1 - 17, b.phase);
    text_in(dc, fNote, x0 + 60, y1 - 32, x1 - 28, y1 - 2, grey(150),
            L"The game starts when this finishes. Only new shaders are built next time.", DT_LEFT);
}

/* The same page in the Modern style: the whole window at the screen's real pixels, painted when something changed. */
bool s_boot_modern;                 /* settled when the window is made */
std::vector<uint32_t> s_prep_px;
int s_prep_w, s_prep_h;
std::wstring thousands(LONG v)
{
    std::wstring s = std::to_wstring(v);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, 1, L',');
    return s;
}
PrepPage prep_state()
{
    const auto count = [](LONG done, LONG total) { return total > 0 ? thousands(done) + L" of " + thousands(total) : std::wstring(); };
    const auto left = [](ULONGLONG ms) {
        const unsigned m = (unsigned)((ms + 30000) / 60000);
        return !ms ? std::wstring() : ms < 60000 ? std::wstring(L"Less than a minute left") : m < 2 ? std::wstring(L"About a minute left") : L"About " + std::to_wstring(m) + L" minutes left"; };
    PrepPage p;
    if (g_disc_stage || (s_test_ms && s_test_disc)) {
        const DiscState d = disc_state();
        p.done = d.frac; p.left = left(d.left);
        p.count = d.stage == 1 ? count(d.rd, d.rt) : d.stage == 3 ? std::wstring() : count(d.bd, d.bt);
        p.step = d.stage == 1 ? L"Step 1 of 2: reading your game disc" : d.stage == 2 ? L"Step 2 of 2: building the shaders" :
                 d.stage == 3 ? L"Finishing the shaders already started" : d.stage == 4 ? L"Preparing the races" :
                 d.stage == 5 ? L"Preparing the menus and races" : L"The graphics driver's last step";
        p.text = d.stage == 6 ? L"This graphics driver is slow at its last step, so it is done here once for every car and track." :
                 d.stage >= 4 ? L"What the races need is saved now, so that they load faster." :
                 L"The shaders of every car and track are built from your disc, once. After that they no longer make the game stutter.";
        if (g_disc_stop) p.foot = L"Starting the game. The rest is built at the next start.";
        else { p.key = L"Play now"; p.glyphs = s_prep_glyphs; p.foot = L"The rest is built at the next start."; }
        return p;
    }
    LONG total = g_rsx_startup_prep_total, done = g_rsx_startup_prep_done, menu = g_rsx_startup_prep_menu;
    const ULONGLONG now = GetTickCount64();
    if (s_test_ms && !total) { total = 4096; menu = 1450; done = (LONG)(total * (double)(now - s_test_from) / (double)s_test_ms); }
    if (done > total) done = total;
    if (!s_page_began) s_page_began = now;
    const ULONGLONG el = now - s_page_began;
    p.done = total > 0 ? (double)done / total : 0; p.count = count(done, total);
    if (done > total / 20 && done < total && el > 3000) p.left = left((ULONGLONG)((double)el * (total - done) / done));
    p.step = done < menu ? L"Step 1 of 2: menus" : L"Step 2 of 2: races";
    p.text = L"The shaders this PC needs are built first. After that they no longer make menus and races stutter.";
    p.foot = L"The game starts when this is done. Next time only new shaders are built.";
    return p;
}
/* False: no Direct2D, the card is drawn instead. */
bool prep_refresh(Badge& b)
{
    int from = 0;
    const int r = gt5p_menu_prep(prep_state(), b.w, b.h, s_prep_px, from);
    if (r < 0) { s_boot_modern = false; InvalidateRect(b.wnd, NULL, FALSE); return false; }
    s_prep_w = b.w; s_prep_h = b.h;
    if (r) { const RECT c = { 0, from, b.w, b.h }; InvalidateRect(b.wnd, &c, FALSE); }
    return true;
}
/* Enter while the disc is read; the building itself looks for it too (gt5p_disc_shaders.cpp). A key still held from
 * the launcher does not count. GT5P_PREP_PAGE_KEY=<s>: as if it were pressed after so long (tests: it needs no focus). */
/* A controller on the page: the game does not look at it yet, so the page does, only while there is something to skip.
 * True: its lower face button or Start was pressed. One still held from the launcher does not count, and a controller
 * needs a moment before it says what it holds. GT5P_PREP_PAGE_PAD=0: only Enter, as before. */
bool prep_pad(bool focused)
{
    static const bool on = [] { const char* e = getenv("GT5P_PREP_PAGE_PAD"); return !e || strcmp(e, "0"); }();
    static ULONGLONG s_there, s_up;   /* since when it is connected, and lets go */
    if (!on) return false;
    const ULONGLONG now = GetTickCount64();
    const int held = pad_host_menu_poll();
    const int choice = gt5p_settings().button_prompts, family = g_pad_device_family;
    s_prep_glyphs = held < 0 || choice == GT5P_GLYPHS_KEYBOARD ? GT5P_GLYPHS_KEYBOARD : choice != GT5P_GLYPHS_AUTO ? choice :
                    family == 3 ? GT5P_GLYPHS_PLAYSTATION : family == 4 ? GT5P_GLYPHS_NINTENDO : GT5P_GLYPHS_XBOX;
    if (held < 0) { s_there = s_up = 0; return false; }
    if (!s_there) s_there = now;
    if (!(held & (1 << 14 | 1 << 3))) { if (!s_up) s_up = now; return false; }   /* CELL_PAD_CTRL_CROSS, _START */
    const bool pressed = focused && s_up && now - s_up >= 250 && now - s_there >= 700;
    s_up = 0;
    if (pressed) { pt5::menu_click_install(); pad_menu_tick(2); }
    return pressed;
}
void prep_key(bool shown)
{
    static bool s_up = false;
    static ULONGLONG s_since;
    static const ULONGLONG s_test_key = [] { const char* e = getenv("GT5P_PREP_PAGE_KEY"); return e ? (ULONGLONG)(atof(e) * 1000) : 0; }();
    if (shown && !s_since) s_since = GetTickCount64();
    if (shown && s_test_key && GetTickCount64() - s_since >= s_test_key) { if (g_disc_stage) g_disc_stop = 1; return; }
    HWND fg = GetForegroundWindow(); DWORD pid = 0;
    const bool focused = fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId();
    /* Once the page is up: starting the controllers takes a moment. */
    if (shown && s_boot.shown && ((g_disc_stage && !g_disc_stop) || (s_test_ms && s_test_disc)) && prep_pad(focused) && g_disc_stage) g_disc_stop = 1;
    const bool down = (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
    if (!shown) { s_up = false; return; }
    if (!down) { s_up = true; return; }
    if (s_up && g_disc_stage && focused) g_disc_stop = 1;
}

HFONT row_font() { static HFONT f = gt_font(15, FW_NORMAL); return f; }
/* A message is as wide as its text. */
std::wstring message_text()
{
    AcquireSRWLockShared(&s_dbg_lk);
    std::wstring s = s_dbg_buf;
    ReleaseSRWLockShared(&s_dbg_lk);
    return s;
}
int message_width(const std::wstring& s)
{
    HDC dc = CreateCompatibleDC(NULL);
    HGDIOBJ o = SelectObject(dc, row_font());
    SIZE z = {};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &z);
    SelectObject(dc, o);
    DeleteDC(dc);
    const int w = z.cx + 14 + 14;
    return w < 160 ? 160 : w > 900 ? 900 : w;
}

void paint_gt(Badge& b, HDC dc)
{
    HFONT fRow = row_font();
    SetBkMode(dc, TRANSPARENT);
    fill(dc, 0, 0, b.w, b.h, kClear);
    if (&b == &s_boot) { paint_page(b, dc); return; }
    gt_panel(dc, 0, 0, b.w, b.h, b.h / 2);
    const bool plain = (&b == &s_speed || &b == &s_dbg);
    if (!gt5p_menu_modern()) fill(dc, 1, 1, 4, b.h - 1, &b == &s_speed ? RGB(220, 150, 40) : &b == &s_dbg ? RGB(60, 190, 90) : &b == &s_pre ? grey(120) : RGB(200, 16, 16));
    std::wstring s = &b == &s_dbg ? message_text() : b.label;
    if (!plain && b.burst > 1) s += L"  (" + std::to_wstring(b.burst) + L")";
    const int tx = plain ? 14 : 38;
    if (!plain) gt_ticks(dc, 13, b.h / 2, b.phase);
    text_in(dc, fRow, tx, 0, b.w - 8, b.h - 1, &b == &s_pre ? grey(178) : grey(236), s, DT_LEFT);
}

void paint(Badge& b, HDC dc)
{
    if (gt_style()) { paint_gt(b, dc); return; }
    if (!b.hfont)
        b.hfont = CreateFontW(b.font, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, L"Segoe UI");
    RECT all = { 0, 0, b.w, b.h };
    HBRUSH bg = CreateSolidBrush(RGB(0, 0, 0)); FillRect(dc, &all, bg); DeleteObject(bg);
    /* The pill: everything black outside it is keyed out (LWA_COLORKEY). */
    HBRUSH pb = CreateSolidBrush(b.fill); HPEN pp = CreatePen(PS_SOLID, 1, b.edge);
    HGDIOBJ ob = SelectObject(dc, pb), op = SelectObject(dc, pp);
    RoundRect(dc, 0, 0, b.w, b.h, b.h, b.h);
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(pb); DeleteObject(pp);

    /* Spinner: eight dots round a circle, the lit one moving (not on the speed badge). */
    const int cx = b.h / 2 + 3, cy = b.h / 2, r = b.ring;
    const int hr = GetRValue(b.hue), hg = GetGValue(b.hue), hb = GetBValue(b.hue);
    for (int i = 0; i < ((&b == &s_speed || &b == &s_dbg) ? 0 : 8); i++) {
        const double a = i * 3.14159265 / 4;
        const int x = cx + (int)lround(r * cos(a)), y = cy + (int)lround(r * sin(a));
        const int age = (b.phase - i + 8) % 8;
        const int v = age == 0 ? 255 : age == 1 ? 170 : age == 2 ? 110 : 60;
        HBRUSH d = CreateSolidBrush(RGB(hr * v / 255 + 10, hg * v / 255 + 10, hb * v / 255 + 10));
        HPEN np = (HPEN)GetStockObject(NULL_PEN);
        HGDIOBJ o1 = SelectObject(dc, d), o2 = SelectObject(dc, np);
        Ellipse(dc, x - b.dot, y - b.dot, x + b.dot + 1, y + b.dot + 1);
        SelectObject(dc, o1); SelectObject(dc, o2); DeleteObject(d);
    }

    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ of = SelectObject(dc, b.hfont);
    SetTextColor(dc, b.text);
    std::wstring s = b.label;
    if (&b == &s_speed || &b == &s_dbg) {
        if (&b == &s_dbg) { AcquireSRWLockShared(&s_dbg_lk); s = s_dbg_buf; ReleaseSRWLockShared(&s_dbg_lk); }
        TextOutW(dc, 14, (b.h - (-b.font + 3)) / 2, s.c_str(), (int)s.size());
        SelectObject(dc, of);
        return;
    }
    if (&b == &s_boot) {
        const LONG total = g_rsx_startup_prep_total, done = g_rsx_startup_prep_done;
        if (total > 0) s += L"  " + std::to_wstring(done < total ? done : total) + L" / " + std::to_wstring(total);
    } else if (b.burst > 1) s += L"  (" + std::to_wstring(b.burst) + L")";
    TextOutW(dc, b.h + 4, (b.h - (-b.font + 3)) / 2, s.c_str(), (int)s.size());
    SelectObject(dc, of);
}

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_PAINT) {
        const LONG_PTR which = GetWindowLongPtrW(h, GWLP_USERDATA);
        Badge& b = which == (LONG_PTR)&s_pre ? s_pre : which == (LONG_PTR)&s_boot ? s_boot :
                   which == (LONG_PTR)&s_speed ? s_speed : which == (LONG_PTR)&s_dbg ? s_dbg : s_main;
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        if (&b == &s_boot && s_boot_modern) {
            if (s_prep_px.size() == (size_t)s_prep_w * s_prep_h && !s_prep_px.empty()) {
                BITMAPINFO bi = {};
                bi.bmiHeader = { sizeof bi.bmiHeader, s_prep_w, -s_prep_h, 1, 32, BI_RGB };
                SetDIBitsToDevice(dc, 0, 0, (DWORD)s_prep_w, (DWORD)s_prep_h, 0, 0, 0, (UINT)s_prep_h, s_prep_px.data(), &bi, DIB_RGB_COLORS);
            } else fill(dc, 0, 0, b.w, b.h, kPlate);
            EndPaint(h, &ps);
            return 0;
        }
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bm = CreateCompatibleBitmap(dc, b.w, b.h);
        HGDIOBJ o = SelectObject(mem, bm);
        paint(b, mem);
        BitBlt(dc, 0, 0, b.w, b.h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, o); DeleteObject(bm); DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcW(h, m, w, l);
}

/* Bottom-right of the game's client area. Asynchronous and only on a change:
 * the game window's thread is the very one that is busy compiling. */
void place(Badge& b, UINT show_flag)
{
    gt5p_dpi::AwareHere sharp(&b == &s_boot && s_boot_modern);
    RECT rc; GetClientRect(s_game, &rc);
    const int top_y = (&b == &s_dbg && s_speed.shown) ? (kMargin + s_speed.h + 8) : kMargin;
    POINT p = { rc.right - b.w - kMargin, (&b == &s_speed || &b == &s_dbg) ? top_y : rc.bottom - b.h - kMargin };
    if (&b == &s_boot && gt_style()) {   /* the whole client area */
        p = { 0, 0 };
        ClientToScreen(s_game, &p);
        const int w = rc.right > 64 ? rc.right : 64, h = rc.bottom > 64 ? rc.bottom : 64;
        if (!show_flag && p.x == b.last_pos.x && p.y == b.last_pos.y && w == b.w && h == b.h) return;
        b.last_pos = p; b.w = w; b.h = h;
        SetWindowPos(b.wnd, NULL, p.x, p.y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS | show_flag);
        return;
    }
    ClientToScreen(s_game, &p);
    if (!show_flag && p.x == b.last_pos.x && p.y == b.last_pos.y) return;
    b.last_pos = p;
    SetWindowPos(b.wnd, NULL, p.x, p.y, b.w, b.h,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS | show_flag);
}

void create(Badge& b, HINSTANCE inst)
{
    if (gt_style()) {
        if (&b == &s_boot) {
            const char* e = getenv("GT5P_PREP_PAGE_STYLE");
            s_boot_modern = gt5p_menu_modern() && !(e && e[0] == '0');
            b.w = 1280; b.h = 720; b.alpha = 255;
        }
        else if (&b == &s_main) { b.w = 236; b.h = 34; }
        else if (&b == &s_pre) { b.w = 210; b.h = 30; }
        else if (&b == &s_speed) { b.w = 104; b.h = 30; }
        else if (&b == &s_dbg) { b.w = 236; b.h = 30; }
    }
    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndproc; wc.hInstance = inst;
    wc.lpszClassName = b.cls; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassW(&wc);
    gt5p_dpi::AwareHere sharp(&b == &s_boot && s_boot_modern);
    b.wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                            b.cls, L"GT5P shaders", WS_POPUP, 0, 0, b.w, b.h, s_game, NULL, inst, NULL);
    SetWindowLongPtrW(b.wnd, GWLP_USERDATA, (LONG_PTR)&b);
    SetLayeredWindowAttributes(b.wnd, gt_style() ? kClear : RGB(0, 0, 0), b.alpha, LWA_COLORKEY | LWA_ALPHA);
    b.last_pos = { -100000, -100000 };
}

/* Is there work of this kind now, tracked as a burst. `total` counts what
 * the backend has finished, `busy` is > 0 while a piece is running. */
bool track(Badge& b, ULONGLONG now, LONG busy, LONG total, bool allowed)
{
    const bool act = busy > 0 || total != b.last_total;
    b.last_total = total;
    if (act) {
        if (!b.act_start) { b.act_start = now; b.burst_base = total - (busy > 0 ? 0 : 1); }
        b.last_act = now;
    } else if (b.act_start && now - b.last_act > 700) {
        b.act_start = 0;
    }
    b.burst = total - b.burst_base;
    return *b.enabled && allowed && b.act_start && now - b.act_start >= b.delay_ms;
}

/* The message and the speed as part of the game's picture (gt5p_note.h). Where a sign goes is settled when it
 * comes up: a window if no pictures are shown at that moment (a load, a hang). 1: nothing left to do here. */
gt5p_note::Alive s_alive;
struct InPicture { bool on; std::wstring text; int bw, bh, y; LONG page; } s_msg_pic, s_speed_pic;
bool in_picture(Badge& b, bool want)
{
    InPicture& p = &b == &s_dbg ? s_msg_pic : s_speed_pic;
    const int which = &b == &s_dbg ? gt5p_note::kMessage : gt5p_note::kSpeed;
    if (want && !p.on && !b.shown && s_alive.now() && gt5p_note::wanted()) p = { true, L"", 0, 0, -1, 0 };
    if (!p.on) return false;
    if (!want) { rsx_d3d12_overlay_note(which, nullptr, 0, 0, 0, 0); p.on = false; return true; }
    const std::wstring text = &b == &s_dbg ? message_text() : b.label;
    gt5p_note::Scale s = gt5p_note::scale();
    s.x *= 1.25; s.y *= 1.25;               /* read from a sofa, too */
    const int top = &b == &s_dbg && (s_speed_pic.on || s_speed.shown) ? kMargin + s_speed.h + 8 : kMargin;
    const int y = (int)(top * s.y + 0.5);
    const LONG page = g_gt5p_menu_shown;
    if (s.bw <= 0 || (text == p.text && s.bw == p.bw && s.bh == p.bh && y == p.y && page == p.page)) return true;
    p.text = text; p.bw = s.bw; p.bh = s.bh; p.y = y; p.page = page;
    /* In the F1 page's Modern style: a plate 44 of 720 high, 26 from the corner; over the page in its top bar. */
    static std::vector<uint32_t> px;
    int w = 0, h = 0;
    if (gt5p_menu_sign(text.c_str(), &b == &s_dbg, s.bh, s.x / s.y, px, w, h)) {
        const double u = s.bh / 720.0;
        const bool second = &b == &s_dbg && (s_speed_pic.on || s_speed.shown);
        rsx_d3d12_overlay_note(which, px.data(), w, h, s.bw - w - (int)(26 * u * s.x / s.y + 0.5), (int)(((page ? 11 : 26) + (second ? 52 : 0)) * u + 0.5));
        return true;
    }
    if (&b == &s_dbg) b.w = message_width(text);
    gt5p_note::Canvas c(b.w, b.h, s);
    if (!c.px) return true;
    paint_gt(b, c.dc);
    c.solid(b.alpha);
    rsx_d3d12_overlay_note(which, c.px, c.w, c.h, s.bw - c.w - (int)(kMargin * s.x + 0.5), y);
    return true;
}

void update(Badge& b, bool want, ULONGLONG now)
{
    if ((&b == &s_dbg || &b == &s_speed) && gt_style() && in_picture(b, want)) return;
    if (want != b.shown) {
        b.shown = want;
        if (&b == &s_dbg && want && gt_style()) b.w = message_width(message_text());
        place(b, want ? SWP_SHOWWINDOW : SWP_HIDEWINDOW);
        if (want) b.shown_at = now;
        if (&b == &s_boot) {
            s_page_began = s_build_began = 0;
            if (!want && s_boot_modern) { gt5p_menu_prep_end(); std::vector<uint32_t>().swap(s_prep_px); s_prep_w = s_prep_h = 0; }
        }
        else if (&b != &s_dbg) fprintf(stderr, "[%s] shown %.1f s: %ld shaders and pipelines\n", b.tag,
                     (now - b.shown_at) / 1000.0, (long)b.burst);
    }
    if (b.shown) {
        if (&b == &s_dbg && gt_style()) {   /* another message while one is up */
            const int w = message_width(message_text());
            if (w != b.w) { b.w = w; b.last_pos = { -100000, -100000 }; }
        }
        place(b, 0);
        if (&b == &s_boot && s_boot_modern) {
            const bool between = !g_disc_stage && g_rsx_startup_prep_total <= 0 && !s_test_ms;   /* two parts: the last picture stays */
            if ((now - b.last_spin >= 200 && !between) || s_prep_w != b.w || s_prep_h != b.h) { b.last_spin = now; prep_refresh(b); }
            return;
        }
        if (now - b.last_spin >= 90) { b.last_spin = now; b.phase = (b.phase + 1) % 8; }
        InvalidateRect(b.wnd, NULL, FALSE);
    }
}

DWORD WINAPI badge_thread(LPVOID)
{
    gt5p_dpi::make_thread_unaware();   /* fixed-pixel badges, scaled by Windows */
    while (!s_game) { Sleep(500); EnumWindows(find_game, 0); }
    HINSTANCE inst = GetModuleHandleW(NULL);
    create(s_main, inst);
    create(s_pre, inst);
    create(s_boot, inst);
    create(s_speed, inst);
    create(s_dbg, inst);

    s_main.last_total = s_main.burst_base = g_rsx_shader_demand_total;
    s_pre.last_total = s_pre.burst_base = g_rsx_shader_preload_total;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (!IsWindow(s_game)) return 0;

        const ULONGLONG now = GetTickCount64();
        const bool want_main = track(s_main, now, g_rsx_shader_busy, g_rsx_shader_demand_total, true);
        /* "Compiling shaders" wins when both would show. */
        const bool want_pre = track(s_pre, now, g_rsx_shader_preload_busy, g_rsx_shader_preload_total, !want_main);
        /* Before start: the guest is held, nothing else shows meanwhile. */
        bool want_boot = (s_enabled && g_rsx_startup_prep_total > 0) || g_disc_stage != 0;
        if (s_test_ms) {
            if (!s_test_from) s_test_from = now;
            if (now - s_test_from < s_test_ms) want_boot = true; else s_test_ms = 0;
        }
        /* Its parts follow each other with a moment between them: one page all the way. */
        static ULONGLONG s_boot_seen;
        if (want_boot) s_boot_seen = now;
        else if (s_boot_modern && s_boot.shown && now - s_boot_seen < 400) want_boot = true;
        prep_key(want_boot);
        update(s_boot, want_boot, now);
        update(s_main, want_main && !want_boot, now);
        update(s_pre, want_pre && !want_boot, now);
        s_alive.now();
        const LONG speed = g_gt5p_game_speed;
        s_speed.label = speed >= 3 ? L"Speed 3x" : L"Speed 2x";
        update(s_speed, s_speed_enabled && speed > 1, now);
        update(s_dbg, s_dbg_enabled && s_dbg_until > now, now);
        Sleep(30);
    }
}

}  // namespace

static void toast(const char* msg)
{
    AcquireSRWLockExclusive(&s_dbg_lk);
    if (msg && *msg) MultiByteToWideChar(CP_UTF8, 0, msg, -1, s_dbg_buf, 95);
    else wcscpy(s_dbg_buf, L"Debug report saved");
    s_dbg_buf[95] = 0;
    ReleaseSRWLockExclusive(&s_dbg_lk);
    s_dbg_until = GetTickCount64() + 2600;
}

/* Show a short top-right toast when a debug report is exported (GT5P_DEBUG_TOAST=0 disables). */
extern "C" void gt5p_debug_toast(const char* msg)
{
    const char* e = getenv("GT5P_DEBUG_TOAST");
    if (e && e[0] == '0') return;
    toast(msg);
}

/* What a hotkey just did (F2 speed, F7 AI driver), in the same toast. GT5P_KEY_TOAST=0 disables. */
extern "C" void gt5p_key_toast(const char* msg)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_KEY_TOAST"); on = !(e && e[0] == '0'); }
    if (on) toast(msg);
}

/* The settings page switches them while running. */
extern "C" void gt5p_shader_indicator_enable(int on) { s_enabled = on ? 1 : 0; }
extern "C" void gt5p_preload_indicator_enable(int on) { s_preload_enabled = on ? 1 : 0; }

/* Start the badges' thread (they stay hidden until there is work), unless
 * there is no window. GT5P_SHADER_INDICATOR=0 starts "Compiling shaders"
 * disabled; GT5P_PRELOAD_INDICATOR=1 starts "Loading shaders" enabled. */
extern "C" void gt5p_start_shader_indicator(void)
{
    if (getenv("PS3_HEADLESS")) return;
    const char* e = getenv("GT5P_SHADER_INDICATOR");
    s_enabled = !(e && e[0] == '0');
    const char* p = getenv("GT5P_PRELOAD_INDICATOR");
    s_preload_enabled = p && p[0] == '1';
    const char* tt = getenv("GT5P_PREP_PAGE_TEST");
    if (tt && atoi(tt) > 0) { s_test_ms = (ULONGLONG)atoi(tt) * 1000; s_test_disc = strstr(tt, "disc") != nullptr; }
    HANDLE h = CreateThread(NULL, 1024 * 1024, badge_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (h) CloseHandle(h);
}
