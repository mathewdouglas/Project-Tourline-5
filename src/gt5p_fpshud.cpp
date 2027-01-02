/* In-game FPS & telemetry indicator over the game window, styled like a PS3
 * system overlay: a slightly see-through black panel with rounded corners
 * and plain white text.
 *
 * Three modes (F1 > VIDEO > FPS indicator, [video] fps_indicator in
 * gt5p_settings.toml, or GT5P_FPS_INDICATOR=off|fps|full / 0|1|2):
 *   0 (off)   hidden, zero per-frame work on the present thread
 *   1 (fps)   game FPS
 *   2 (full)  game FPS, frame time (ms), Frame Generation, and total
 *             process CPU usage (cores used and % of logical CPUs)
 *
 * Frame Generation reads "Off" (not requested), "2x 146.8" (running),
 * "Paused" with the display rate (the backend's refresh guard: generated
 * frames would hold the game under 60 FPS on this display), or "Standby"
 * (requested, but the last frame had nothing to generate from, e.g. menus).
 *
 * Drawn into the game's picture by the renderer (gt5p_note.h), painted at 4 Hz
 * on a thread of its own. GT5P_NOTES_IN_PICTURE=0, or no renderer yet: a
 * per-pixel-alpha layered popup owned by the game window (UpdateLayeredWindow),
 * click-through and non-activating. GT5P_FPS_INDICATOR_ALPHA=<0-255> sets the panel's
 * opacity (default 166).
 */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gt5p_dpi.h"
#include "gt5p_note.h"
#include "gt5p_menu_sign.h"

extern "C" {
int rsx_d3d12_fg_paused(void);
int rsx_vr_active(void);
double rsx_vr_display_hz(void);
int rsx_vr_in_quad_mode(void);
extern volatile LONG g_rsx_fg_active_gen;   /* rsx_d3d12_backend.c: 0 off, 1=2x, 2=3x, 3=4x */
}

namespace {

const int    kMarginX = 16;
const int    kMarginY = 14;
const int    kBarH    = 34;
const double kRadius  = 9.0;
const int    kPadX    = 14;     /* panel edge to first/last text */
const int    kCellGap = 22;     /* between cells, divider in the middle */

/* Lock-free single-producer frame timestamp ring (written by present_thread). */
const int kRing = 512;
LONGLONG      s_ts[kRing];
volatile LONG s_wr   = 0;
volatile LONG s_mode = 0;      /* 0 = off, 1 = FPS only, 2 = FPS + stats */
volatile LONG s_fg_req = 0;    /* requested FG: 0 off, 1 2x, 2 3x, 3 4x */
double        s_qf   = 0.0;
int           s_panel_alpha = 166;

HWND  s_game = NULL;
HWND  s_wnd  = NULL;
bool  s_shown = false;
int   s_cur_mode = 0;
int   s_w = 120;
int   s_h = kBarH;
POINT s_last_pos = { -100000, -100000 };

struct Fonts {
    bool  made;
    HFONT val;     /* numbers */
    HFONT lbl;     /* labels and units */
};
Fonts s_f = {};

/* Fixed cell widths (worst-case text) so nothing jitters as digits change. */
struct Layout {
    int cell_fps, cell_ft, cell_fg, cell_cpu;
    int w_mode1, w_mode2;
};
Layout s_lay = {};

enum FgState { FG_OFF, FG_ON, FG_PAUSED, FG_STANDBY };

struct Metrics {
    double  fps;
    double  frame_ms;
    double  fg_fps;
    int     fg_mult;
    FgState fg_state;
    unsigned refresh_hz;
    double  cpu_cores;
    double  cpu_pct;
    bool    have_fps;
    bool    have_cpu;
    bool    vr_on;
    bool    vr_quad;
    double  vr_hz;
};
Metrics s_met = {};

const COLORREF kWhite = RGB(244, 244, 244);
const COLORREF kGrey  = RGB(160, 160, 160);
const COLORREF kDim   = RGB(118, 118, 118);

unsigned long long ft64(FILETIME f)
{
    return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

DWORD logical_cpus()
{
    DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (n == 0) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        n = si.dwNumberOfProcessors;
    }
    return n > 0 ? n : 1;
}

int parse_mode(const char* e)
{
    if (!e || !*e) return 0;
    if (!_stricmp(e, "off") || !strcmp(e, "0") || !_stricmp(e, "false")) return 0;
    if (!_stricmp(e, "fps") || !strcmp(e, "1") || !_stricmp(e, "simple")) return 1;
    if (!_stricmp(e, "full") || !_stricmp(e, "stats") || !_stricmp(e, "all") || !strcmp(e, "2")) return 2;
    return 0;
}

/* Same spelling as the backend's RSX_FG reader (fg_want_mode). */
int parse_fg(const char* e)
{
    if (!e || !*e) return 0;
    if (!_stricmp(e, "2x") || !strcmp(e, "1") || !strcmp(e, "2")) return 1;
    if (!_stricmp(e, "3x") || !strcmp(e, "3")) return 2;
    if (!_stricmp(e, "4x") || !strcmp(e, "4")) return 3;
    return 0;
}

unsigned monitor_hz()
{
    HMONITOR mon = MonitorFromWindow(s_game, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW mi = {};
    mi.cbSize = sizeof mi;
    if (!mon || !GetMonitorInfoW(mon, (MONITORINFO*)&mi)) return 0;
    DEVMODEW dm = {};
    dm.dmSize = sizeof dm;
    if (!EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) || dm.dmDisplayFrequency <= 1) return 0;
    return dm.dmDisplayFrequency;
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
        !wcsncmp(cls, L"gt5p_", 5))
        return TRUE;
    s_game = h;
    return FALSE;
}

int text_w(HDC dc, HFONT f, const wchar_t* s)
{
    HGDIOBJ old = SelectObject(dc, f);
    SIZE sz = {};
    GetTextExtentPoint32W(dc, s, (int)wcslen(s), &sz);
    SelectObject(dc, old);
    return sz.cx;
}

int max_w(HDC dc, HFONT f, const wchar_t* const* list, int n)
{
    int w = 0;
    for (int i = 0; i < n; i++) { const int t = text_w(dc, f, list[i]); if (t > w) w = t; }
    return w;
}

/* Grayscale (not ClearType) antialiasing: the coverage becomes the alpha. */
void ensure_layout(HDC dc)
{
    if (s_f.made) return;
    s_f.val = CreateFontW(-17, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                          ANTIALIASED_QUALITY, 0, L"Segoe UI");
    s_f.lbl = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                          ANTIALIASED_QUALITY, 0, L"Segoe UI");
    const int sp = 5;   /* value-to-label space */

    s_lay.cell_fps = text_w(dc, s_f.val, L"199.9") + sp + text_w(dc, s_f.lbl, L"FPS");
    s_lay.cell_ft  = text_w(dc, s_f.val, L"99.9") + sp + text_w(dc, s_f.lbl, L"ms");
    {
        const wchar_t* vals[] = { L"Off", L"Paused", L"Standby", L"4x 239.9" };
        const int head = text_w(dc, s_f.lbl, L"Frame Gen") + sp;
        int w = max_w(dc, s_f.val, vals, 4);
        const int paused = text_w(dc, s_f.val, L"Paused") + sp + text_w(dc, s_f.lbl, L"240 Hz");
        if (paused > w) w = paused;
        s_lay.cell_fg = head + w;
    }
    s_lay.cell_cpu = text_w(dc, s_f.lbl, L"CPU") + sp + text_w(dc, s_f.val, L"16.0") + sp +
                     text_w(dc, s_f.lbl, L"cores  100%");

    s_lay.w_mode1 = 2 * kPadX + s_lay.cell_fps;
    s_lay.w_mode2 = 2 * kPadX + s_lay.cell_fps + s_lay.cell_ft + s_lay.cell_fg + s_lay.cell_cpu + 3 * kCellGap;
    s_f.made = true;
}

/* A run of text pieces drawn left to right on one baseline. */
struct Piece { HFONT f; COLORREF c; const wchar_t* s; };

int draw_run(HDC dc, int x, int base, const Piece* p, int n, int sp)
{
    for (int i = 0; i < n; i++) {
        if (!p[i].s || !*p[i].s) continue;
        SelectObject(dc, p[i].f);
        SetTextColor(dc, p[i].c);
        SetTextAlign(dc, TA_LEFT | TA_BASELINE);
        TextOutW(dc, x, base, p[i].s, (int)wcslen(p[i].s));
        x += text_w(dc, p[i].f, p[i].s) + (i + 1 < n ? sp : 0);
    }
    return x;
}

/* Text onto black (no alpha yet); the composite turns it into alpha. */
void draw_text(HDC dc)
{
    SetBkMode(dc, TRANSPARENT);
    const int base = s_h / 2 + 6;
    const int sp = 5;
    wchar_t a[32], b[32];
    int x = kPadX;

    /* FPS */
    if (s_met.have_fps) swprintf(a, 32, L"%.1f", s_met.fps); else wcscpy(a, L"--");
    {
        Piece p[] = { { s_f.val, s_met.have_fps ? kWhite : kDim, a }, { s_f.lbl, kGrey, L"FPS" } };
        draw_run(dc, x, base, p, 2, sp);
    }
    x += s_lay.cell_fps;
    if (s_cur_mode < 2) return;

    /* Frame time */
    x += kCellGap;
    if (s_met.have_fps) swprintf(a, 32, L"%.1f", s_met.frame_ms); else wcscpy(a, L"--");
    {
        Piece p[] = { { s_f.val, s_met.have_fps ? kWhite : kDim, a }, { s_f.lbl, kGrey, L"ms" } };
        draw_run(dc, x, base, p, 2, sp);
    }
    x += s_lay.cell_ft;

    /* Frame Generation (or OpenXR VR status when VR is active) */
    x += kCellGap;
    if (s_met.vr_on) {
        Piece p[3] = { { s_f.lbl, kGrey, L"VR" } };
        int n = 2;
        if (s_met.vr_hz >= 20.0) swprintf(a, 32, L"%.0f Hz", s_met.vr_hz);
        else wcscpy(a, L"On");
        p[1] = { s_f.val, kWhite, a };
        if (s_met.vr_quad) {
            p[2] = { s_f.lbl, kGrey, L"Quad" };
            n = 3;
        }
        draw_run(dc, x, base, p, n, sp);
    } else {
        Piece p[3] = { { s_f.lbl, kGrey, L"Frame Gen" } };
        int n = 2;
        switch (s_met.fg_state) {
        case FG_ON:
            if (s_met.have_fps) swprintf(a, 32, L"%dx %.1f", s_met.fg_mult, s_met.fg_fps);
            else swprintf(a, 32, L"%dx", s_met.fg_mult);
            p[1] = { s_f.val, kWhite, a };
            break;
        case FG_PAUSED:
            p[1] = { s_f.val, kWhite, L"Paused" };
            if (s_met.refresh_hz) {
                swprintf(b, 32, L"%u Hz", s_met.refresh_hz);
                p[2] = { s_f.lbl, kGrey, b };
                n = 3;
            }
            break;
        case FG_STANDBY: p[1] = { s_f.val, kGrey, L"Standby" }; break;
        default:         p[1] = { s_f.val, kDim, L"Off" }; break;
        }
        draw_run(dc, x, base, p, n, sp);
    }
    x += s_lay.cell_fg;

    /* CPU */
    x += kCellGap;
    if (s_met.have_cpu) {
        swprintf(a, 32, L"%.1f", s_met.cpu_cores);
        swprintf(b, 32, L"cores  %.0f%%", s_met.cpu_pct);
        Piece p[] = { { s_f.lbl, kGrey, L"CPU" }, { s_f.val, kWhite, a }, { s_f.lbl, kGrey, b } };
        draw_run(dc, x, base, p, 3, sp);
    } else {
        Piece p[] = { { s_f.lbl, kGrey, L"CPU" }, { s_f.val, kDim, L"--" } };
        draw_run(dc, x, base, p, 2, sp);
    }
}

double clamp01(double v) { return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v; }

/* Signed distance from a pixel centre to the rounded-rectangle edge (<0 inside). */
double rrect_dist(double px, double py, double w, double h, double r)
{
    const double qx = fabs(px - w * 0.5) - (w * 0.5 - r);
    const double qy = fabs(py - h * 0.5) - (h * 0.5 - r);
    const double ox = qx > 0.0 ? qx : 0.0, oy = qy > 0.0 ? qy : 0.0;
    const double inside = (qx > qy ? qx : qy);
    return sqrt(ox * ox + oy * oy) + (inside < 0.0 ? inside : 0.0) - r;
}

void paint_bitmap(HDC mem, void* bits, int dw, int dh, double sx, double sy);
bool s_in_pic = false;     /* it is part of the game's picture now */

void render_note()
{
    const gt5p_note::Scale s = gt5p_note::scale();
    if (s.bw <= 0) return;
    gt5p_note::Canvas c(s_w, s_h, s);
    if (!c.px) return;
    paint_bitmap(c.dc, c.px, c.w, c.h, s.x, s.y);
    rsx_d3d12_overlay_note(gt5p_note::kFps, c.px, c.w, c.h, (int)(kMarginX * s.x + 0.5), (int)(kMarginY * s.y + 0.5));
}

/* Builds the premultiplied BGRA picture and hands it to the layered window. */
void render()
{
    if (!s_wnd) return;
    const int w = s_w, h = s_h;
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HBITMAP bm = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bm || !bits) {
        if (bm) DeleteObject(bm);
        DeleteDC(mem);
        ReleaseDC(NULL, screen);
        return;
    }
    HGDIOBJ old = SelectObject(mem, bm);
    paint_bitmap(mem, bits, w, h, 1.0, 1.0);

    POINT src = { 0, 0 };
    SIZE sz = { w, h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(s_wnd, screen, NULL, &sz, mem, &src, 0, &bf, ULW_ALPHA);

    SelectObject(mem, old);
    DeleteObject(bm);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
}

/* Draws the indicator (s_w x s_h units) into a top-down dw x dh 32-bit DIB
 * selected into `mem`, sx and sy pixels to the unit, leaving premultiplied
 * BGRA in `bits`. `mem` has that scale as its world transform. */
void paint_bitmap(HDC mem, void* bits, int dw, int dh, double sx, double sy)
{
    const int w = s_w, h = s_h;
    ensure_layout(mem);
    memset(bits, 0, (size_t)dw * dh * 4);
    HGDIOBJ oldf = SelectObject(mem, s_f.lbl);
    draw_text(mem);
    SelectObject(mem, oldf);

    /* Dividers between cells: positions only, drawn in the composite. */
    int div[3] = { -1, -1, -1 };
    if (s_cur_mode >= 2) {
        int x = kPadX + s_lay.cell_fps + kCellGap / 2;
        div[0] = x; x += kCellGap / 2 + s_lay.cell_ft + kCellGap / 2;
        div[1] = x; x += kCellGap / 2 + s_lay.cell_fg + kCellGap / 2;
        div[2] = x;
    }
    GdiFlush();

    const double pa = s_panel_alpha / 255.0;
    unsigned char* px = (unsigned char*)bits;
    for (int py = 0; py < dh; py++) {
        for (int qx = 0; qx < dw; qx++) {
            unsigned char* p = px + ((size_t)py * dw + qx) * 4;
            const double ux = (qx + 0.5) / sx, uy = (py + 0.5) / sy;
            const int x = (int)ux, y = (int)uy;
            const double d = rrect_dist(ux, uy, w, h, kRadius);
            const double cover = clamp01(0.5 - d * sy);      /* panel shape, antialiased */
            if (cover <= 0.0) { p[0] = p[1] = p[2] = p[3] = 0; continue; }
            double a = pa * cover;
            /* Faint top highlight and hairline rim, as on the PS3's own popups. */
            double rim = clamp01(1.0 - fabs(d + 0.5)) * 0.16;
            double lift = (y == 1 && cover >= 1.0) ? 0.06 : 0.0;
            double add = rim + lift;
            const bool on_div = (x == div[0] || x == div[1] || x == div[2]) && y >= 9 && y < h - 9;
            if (on_div) add += 0.14;
            /* Text: GDI drew grey levels on black; the brightest channel is coverage. */
            const unsigned char b0 = p[0], g0 = p[1], r0 = p[2];
            const unsigned char m = r0 > g0 ? (r0 > b0 ? r0 : b0) : (g0 > b0 ? g0 : b0);
            const double tc = m / 255.0;
            /* Composite: text (premultiplied by its own coverage) over a white add over black panel. */
            double out_a = a + add * (1.0 - a);
            double cr = add * (1.0 - a) * 255.0, cg = cr, cb = cr;
            out_a = tc + out_a * (1.0 - tc);
            cr = r0 + cr * (1.0 - tc);
            cg = g0 + cg * (1.0 - tc);
            cb = b0 + cb * (1.0 - tc);
            const double amax = out_a * 255.0;
            p[3] = (unsigned char)(amax + 0.5);
            p[2] = (unsigned char)((cr > amax ? amax : cr) + 0.5);
            p[1] = (unsigned char)((cg > amax ? amax : cg) + 0.5);
            p[0] = (unsigned char)((cb > amax ? amax : cb) + 0.5);
        }
    }
}

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcW(h, m, w, l);
}

void place(UINT flags, bool force_size)
{
    POINT p = { kMarginX, kMarginY };
    ClientToScreen(s_game, &p);
    if (!flags && !force_size && p.x == s_last_pos.x && p.y == s_last_pos.y) return;
    s_last_pos = p;
    UINT swp = SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS | flags;
    if (!force_size) swp |= SWP_NOSIZE;
    SetWindowPos(s_wnd, NULL, p.x, p.y, s_w, s_h, swp);
}

void sample_fg(unsigned hz)
{
    s_met.vr_on = rsx_vr_active() != 0;
    s_met.vr_quad = s_met.vr_on && rsx_vr_in_quad_mode() != 0;
    s_met.vr_hz = s_met.vr_on ? rsx_vr_display_hz() : 0.0;
    const LONG gen = g_rsx_fg_active_gen;
    const int req = (int)s_fg_req;
    s_met.refresh_hz = hz;
    s_met.fg_mult = 0;
    s_met.fg_fps = 0.0;
    if (gen > 0 && gen <= 8) {
        s_met.fg_state = FG_ON;
        s_met.fg_mult = (int)(1 + gen);
        s_met.fg_fps = s_met.fps * (double)s_met.fg_mult;
    } else if (req <= 0) {
        s_met.fg_state = FG_OFF;
    } else if (rsx_d3d12_fg_paused()) {      /* the display has no room for more (RSX_FG_REFRESH_GUARD) */
        s_met.fg_state = FG_PAUSED;
    } else {
        s_met.fg_state = FG_STANDBY;
    }
}

void sample_metrics(bool need_cpu, DWORD n_cpus, unsigned hz,
                    unsigned long long& prev_proc, unsigned long long& prev_wall)
{
    /* Game FPS and average frame time over the last 0.5 s window. */
    const LONG wr = InterlockedCompareExchange(&s_wr, 0, 0);
    LARGE_INTEGER now_li;
    QueryPerformanceCounter(&now_li);
    const LONGLONG now_q = now_li.QuadPart;

    s_met.have_fps = false;
    s_met.fps = 0.0;
    s_met.frame_ms = 0.0;
    if (wr >= 2 && s_qf > 0.0) {
        const LONGLONG newest = s_ts[(wr - 1) & (kRing - 1)];
        const double age = (double)(now_q - newest) / s_qf;
        if (age >= -0.1 && age <= 1.5) {
            const int max_steps = wr - 1 < kRing - 16 ? (int)(wr - 1) : kRing - 16;
            double sum = 0.0;
            int cnt = 0;
            for (int i = 1; i <= max_steps; i++) {
                const LONGLONG ta = s_ts[(wr - i) & (kRing - 1)];
                const LONGLONG tb = s_ts[(wr - i - 1) & (kRing - 1)];
                if (cnt > 0 && (double)(newest - ta) / s_qf > 0.50) break;
                const double dt = (double)(ta - tb) / s_qf;
                if (dt <= 0.0 || dt > 2.0) break;
                sum += dt;
                cnt++;
            }
            if (cnt > 0 && sum > 0.0) {
                const double avg = sum / (double)cnt;
                s_met.fps = 1.0 / avg;
                s_met.frame_ms = avg * 1000.0;
                s_met.have_fps = true;
            }
        }
    }

    sample_fg(hz);

    /* Total process CPU usage in cores and % of logical CPUs (~400 ms window). */
    if (!need_cpu) {
        prev_wall = 0;
        s_met.have_cpu = false;
        return;
    }
    FILETIME fc, fe, fk, fu, fw;
    GetSystemTimeAsFileTime(&fw);
    if (!GetProcessTimes(GetCurrentProcess(), &fc, &fe, &fk, &fu)) return;
    const unsigned long long proc = ft64(fk) + ft64(fu);
    const unsigned long long wall = ft64(fw);
    if (prev_wall == 0) {
        prev_proc = proc;
        prev_wall = wall;
        return;
    }
    if (wall > prev_wall && (wall - prev_wall) >= 3500000ULL) {
        double cores = (double)(proc - prev_proc) / (double)(wall - prev_wall);
        if (cores < 0.0) cores = 0.0;
        if (cores > (double)n_cpus) cores = (double)n_cpus;
        double pct = 100.0 * cores / (double)n_cpus;
        if (pct < 0.0) pct = 0.0;
        if (pct > 100.0) pct = 100.0;
        s_met.cpu_cores = cores;
        s_met.cpu_pct   = pct;
        s_met.have_cpu  = true;
        prev_proc = proc;
        prev_wall = wall;
    }
}

DWORD WINAPI hud_thread(LPVOID)
{
    gt5p_dpi::make_thread_unaware();
    while (!s_game) {
        Sleep(400);
        EnumWindows(find_game, 0);
    }

    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {};
    wc.lpfnWndProc   = wndproc;
    wc.hInstance     = inst;
    wc.lpszClassName = L"gt5p_fpshud";
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    RegisterClassW(&wc);

    {
        HDC sdc = GetDC(NULL);
        if (sdc) { ensure_layout(sdc); ReleaseDC(NULL, sdc); }
    }
    s_w = s_f.made ? s_lay.w_mode1 : 120;
    s_h = kBarH;

    s_wnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        L"gt5p_fpshud", L"GT5 FPS", WS_POPUP, 0, 0, s_w, s_h, s_game, NULL, inst, NULL);

    const DWORD n_cpus = logical_cpus();
    unsigned long long prev_proc = 0, prev_wall = 0;
    ULONGLONG last_repaint = 0, last_hz = 0;
    unsigned hz = 0;

    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(s_game)) return 0;

        const int mode = (int)InterlockedCompareExchange(&s_mode, 0, 0);
        const bool want = mode > 0 && !g_gt5p_menu_shown && IsWindowVisible(s_game) && !IsIconic(s_game);

        /* The way it is shown: decided anew when the renderer comes up. */
        const bool pic = want && gt5p_note::wanted();
        if (s_in_pic && !pic) { rsx_d3d12_overlay_note(gt5p_note::kFps, nullptr, 0, 0, 0, 0); s_in_pic = false; s_shown = false; }
        if (pic && !s_in_pic) {
            if (s_shown) place(SWP_HIDEWINDOW, false);
            s_in_pic = true; s_shown = false;
        }

        if (!want) {
            if (s_shown) {
                s_shown = false;
                place(SWP_HIDEWINDOW, false);
            }
            prev_wall = 0;
            s_met.have_cpu = false;
            Sleep(150);
            continue;
        }

        const bool mode_changed = (mode != s_cur_mode);
        if (mode_changed) {
            s_cur_mode = mode;
            if (s_f.made) s_w = (mode >= 2) ? s_lay.w_mode2 : s_lay.w_mode1;
        }

        const ULONGLONG now = GetTickCount64();
        if (!hz || now - last_hz >= 2000) {   /* the backend rereads it every 2 s too */
            hz = monitor_hz();
            last_hz = now;
        }
        const bool need_sample = !s_shown || mode_changed || (now - last_repaint >= 250);
        if (need_sample) {
            sample_metrics(mode >= 2, n_cpus, hz, prev_proc, prev_wall);
            last_repaint = now;
            if (s_in_pic) render_note(); else render();
        }
        if (s_in_pic) { s_shown = true; Sleep(40); continue; }

        if (!s_shown) {
            s_shown = true;
            place(SWP_SHOWWINDOW, true);
        } else {
            place(0, mode_changed);
        }

        Sleep(40);
    }
}

}  // namespace

extern "C" void gt5p_fpshud_frame(void)
{
    if (!s_mode) return;
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    const LONG idx = s_wr;
    s_ts[idx & (kRing - 1)] = c.QuadPart;
    InterlockedExchange(&s_wr, idx + 1);
}

extern "C" void gt5p_fpshud_set_mode(int mode)
{
    if (mode < 0) mode = 0;
    if (mode > 2) mode = 2;
    InterlockedExchange(&s_mode, mode);
}

/* F1 changes Frame Generation live; the backend keeps its own copy. */
extern "C" void gt5p_fpshud_set_fg_request(int mode)
{
    if (mode < 0 || mode > 3) mode = 0;
    InterlockedExchange(&s_fg_req, mode);
}

extern "C" void gt5p_start_fpshud(void)
{
    if (getenv("PS3_HEADLESS")) return;
    LARGE_INTEGER qf;
    QueryPerformanceFrequency(&qf);
    s_qf = (double)qf.QuadPart;
    const int initial = parse_mode(getenv("GT5P_FPS_INDICATOR"));
    InterlockedExchange(&s_mode, initial);
    InterlockedExchange(&s_fg_req, parse_fg(getenv("RSX_FG")));
    if (const char* e = getenv("GT5P_FPS_INDICATOR_ALPHA")) {
        const int a = atoi(e);
        if (a >= 0 && a <= 255) s_panel_alpha = a;
    }
    HANDLE h = CreateThread(NULL, 128 * 1024, hud_thread, NULL, 0, NULL);
    if (h) CloseHandle(h);
}
