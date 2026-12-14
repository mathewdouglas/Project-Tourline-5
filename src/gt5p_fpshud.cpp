/* GT5-styled in-game FPS & telemetry indicator over the game window.
 *
 * Three modes (F1 > VIDEO > FPS indicator, [video] fps_indicator in
 * gt5p_settings.toml, or GT5P_FPS_INDICATOR=off|fps|full / 0|1|2):
 *   0 (off)   hidden, zero per-frame work on the present thread
 *   1 (fps)   compact GT5-styled telemetry badge with game FPS
 *   2 (full)  game FPS, frame time (ms), Frame Generation FPS, and total
 *             process CPU usage (cores used and % of logical CPUs)
 *
 * Runs on its own lightweight layered popup window owned by the game window
 * (like gt5p_shaderbusy.cpp), click-through, non-activating, and repainted at
 * 4 Hz off the render thread so it never stalls presentation or collides with
 * the F1 D3D12 overlay.
 */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gt5p_dpi.h"

extern "C" {
extern volatile LONG g_rsx_fg_active_gen;   /* rsx_d3d12_backend.c: 0 off, 1=2x, 2=3x, 3=4x */
}

namespace {

const int kMarginX = 16;
const int kMarginY = 14;
const int kBarH    = 30;
const int kCornerR = 8;
const BYTE kAlpha  = 228;

/* Lock-free single-producer frame timestamp ring (written by present_thread). */
const int kRing = 512;
LONGLONG      s_ts[kRing];
volatile LONG s_wr   = 0;
volatile LONG s_mode = 0;   /* 0 = off, 1 = FPS only, 2 = FPS + stats */
double        s_qf   = 0.0;

HWND  s_game = NULL;
HWND  s_wnd  = NULL;
bool  s_shown = false;
int   s_cur_mode = 0;
int   s_w = 104;
int   s_h = kBarH;
POINT s_last_pos = { -100000, -100000 };

/* Pre-measured stable widths so cells never jitter as digits change. */
struct Layout {
    bool measured;
    int  w_mode1;
    int  w_mode2;
    int  cell_fps;
    int  cell_ft;
    int  cell_fg;
    int  cell_cpu;
    int  lbl_fps;
    int  lbl_ft;
    int  lbl_fg;
    int  lbl_cpu;
    int  unit_ms;
    HFONT f_lbl;    /* micro uppercase label (FPS, FT, FG, CPU) */
    HFONT f_val;    /* bold crisp primary number */
    HFONT f_sub;    /* units / secondary readout (ms, 2x, (35%)) */
};
Layout s_lay = {};

struct Metrics {
    double fps;
    double frame_ms;
    double fg_fps;
    int    fg_mult;       /* 0 when FG inactive, else 2/3/4 */
    double cpu_cores;
    double cpu_pct;
    bool   have_fps;
    bool   have_cpu;
};
Metrics s_met = {};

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

void ensure_layout(HDC dc)
{
    if (s_lay.measured) return;
    s_lay.f_lbl = CreateFontW(-10, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s_lay.f_val = CreateFontW(-15, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, L"Segoe UI");
    s_lay.f_sub = CreateFontW(-12, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, L"Segoe UI");

    s_lay.lbl_fps = text_w(dc, s_lay.f_lbl, L"FPS");
    s_lay.lbl_ft  = text_w(dc, s_lay.f_lbl, L"FT");
    s_lay.lbl_fg  = text_w(dc, s_lay.f_lbl, L"FG");
    s_lay.lbl_cpu = text_w(dc, s_lay.f_lbl, L"CPU");
    s_lay.unit_ms = text_w(dc, s_lay.f_sub, L"ms");

    const int w_fps_num = text_w(dc, s_lay.f_val, L"199.9");
    const int w_ft_num  = text_w(dc, s_lay.f_val, L"99.9");
    const int w_fg_num  = text_w(dc, s_lay.f_val, L"240.0");
    const int w_fg_tag  = text_w(dc, s_lay.f_sub, L"4x");
    const int w_cpu_c   = text_w(dc, s_lay.f_val, L"16.0c");
    const int w_cpu_pct = text_w(dc, s_lay.f_sub, L"(100%)");

    const int pad = 16;   /* horizontal padding per cell */
    const int gap = 5;    /* label-to-value gap */
    s_lay.cell_fps = s_lay.lbl_fps + gap + w_fps_num + pad;
    s_lay.cell_ft  = s_lay.lbl_ft  + gap + w_ft_num + 2 + s_lay.unit_ms + pad;
    s_lay.cell_fg  = s_lay.lbl_fg  + gap + w_fg_num + 4 + w_fg_tag + pad;
    s_lay.cell_cpu = s_lay.lbl_cpu + gap + w_cpu_c + 4 + w_cpu_pct + pad;

    const int left_chrome = 10;   /* left accent stripe + breathing room */
    const int right_pad   = 2;
    s_lay.w_mode1 = left_chrome + s_lay.cell_fps + right_pad;
    s_lay.w_mode2 = left_chrome + s_lay.cell_fps + s_lay.cell_ft + s_lay.cell_fg + s_lay.cell_cpu + right_pad;
    s_lay.measured = true;
}

COLORREF accent_color(const Metrics& m)
{
    if (!m.have_fps || m.fps < 0.1) return RGB(105, 118, 138);
    if (m.fps >= 58.0) return RGB(56, 156, 255);   /* GT5 racing blue */
    if (m.fps >= 40.0) return RGB(238, 174, 52);   /* telemetry amber */
    return RGB(224, 64, 68);                       /* GT5 crimson */
}

void draw_divider(HDC dc, int x, int h)
{
    HPEN p = CreatePen(PS_SOLID, 1, RGB(50, 58, 74));
    HGDIOBJ op = SelectObject(dc, p);
    MoveToEx(dc, x, 6, NULL);
    LineTo(dc, x, h - 6);
    SelectObject(dc, op);
    DeleteObject(p);
}

void paint(HDC dc)
{
    ensure_layout(dc);
    const int w = s_w;
    const int h = s_h;

    /* Keyed-out black exterior outside rounded corners (LWA_COLORKEY). */
    RECT all = { 0, 0, w, h };
    HBRUSH kbg = CreateSolidBrush(RGB(0, 0, 0));
    FillRect(dc, &all, kbg);
    DeleteObject(kbg);

    /* Dark brushed-glass panel base inside rounded shape. */
    HBRUSH base = CreateSolidBrush(RGB(16, 19, 25));
    HPEN np = (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(dc, base), op = SelectObject(dc, np);
    RoundRect(dc, 0, 0, w, h, kCornerR, kCornerR);
    SelectObject(dc, ob); SelectObject(dc, op);
    DeleteObject(base);

    /* Subtle GT5 vertical dark-metal glass gradient clipped to the interior. */
    HRGN clip = CreateRoundRectRgn(1, 1, w - 1, h - 1, kCornerR - 2, kCornerR - 2);
    SelectClipRgn(dc, clip);
    {
        HPEN dp = (HPEN)GetStockObject(DC_PEN);
        HGDIOBJ oldp = SelectObject(dc, dp);
        const int span = h > 3 ? h - 3 : 1;
        for (int y = 1; y < h - 1; y++) {
            const int t = y - 1;
            const int r = 27 - (14 * t) / span;   /* 27 -> 13 */
            const int g = 31 - (15 * t) / span;   /* 31 -> 16 */
            const int b = 40 - (18 * t) / span;   /* 40 -> 22 */
            SetDCPenColor(dc, RGB(r, g, b));
            MoveToEx(dc, 1, y, NULL);
            LineTo(dc, w - 1, y);
        }
        /* Thin specular sheen across the upper inner bezel (GT5 HUD highlight). */
        SetDCPenColor(dc, RGB(58, 67, 84));
        MoveToEx(dc, 3, 1, NULL);
        LineTo(dc, w - 3, 1);
        SelectObject(dc, oldp);
    }
    SelectClipRgn(dc, NULL);
    DeleteObject(clip);

    /* Crisp metallic outer border. */
    HPEN border = CreatePen(PS_SOLID, 1, RGB(74, 85, 104));
    HGDIOBJ nb = SelectObject(dc, GetStockObject(NULL_BRUSH));
    HGDIOBJ obp = SelectObject(dc, border);
    RoundRect(dc, 0, 0, w, h, kCornerR, kCornerR);
    SelectObject(dc, nb); SelectObject(dc, obp);
    DeleteObject(border);

    /* Left GT5 status accent stripe (3 px wide, inset vertically). */
    const COLORREF acc = accent_color(s_met);
    RECT stripe = { 4, 5, 7, h - 5 };
    HBRUSH ab = CreateSolidBrush(acc);
    FillRect(dc, &stripe, ab);
    DeleteObject(ab);

    /* Typography & metric cells. */
    SetBkMode(dc, TRANSPARENT);
    const COLORREF kColLbl = RGB(138, 150, 170);
    const COLORREF kColVal = RGB(242, 245, 250);
    const COLORREF kColSub = RGB(172, 182, 198);
    const COLORREF kColDim = RGB(115, 126, 144);
    const COLORREF kColFg  = RGB(98, 196, 255);

    const int y_lbl = (h - 10) / 2 + 1;
    const int y_val = (h - 16) / 2 - 1;
    const int y_sub = (h - 12) / 2;

    wchar_t buf[32];
    int x = 10;

    /* Cell 1: Game FPS */
    {
        const int cell_x = x;
        const int cell_w = s_lay.cell_fps;
        HGDIOBJ of = SelectObject(dc, s_lay.f_lbl);
        SetTextColor(dc, kColLbl);
        TextOutW(dc, cell_x + 6, y_lbl, L"FPS", 3);

        SelectObject(dc, s_lay.f_val);
        SetTextColor(dc, s_met.have_fps ? kColVal : kColDim);
        if (s_met.have_fps) swprintf(buf, 32, L"%.1f", s_met.fps);
        else wcscpy(buf, L"--");
        RECT vr = { cell_x + 6 + s_lay.lbl_fps + 4, y_val, cell_x + cell_w - 8, h };
        DrawTextW(dc, buf, -1, &vr, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
        x += cell_w;
    }

    if (s_cur_mode < 2) return;

    /* Cell 2: Frame time (ms) */
    draw_divider(dc, x, h);
    {
        const int cell_x = x;
        const int cell_w = s_lay.cell_ft;
        HGDIOBJ of = SelectObject(dc, s_lay.f_lbl);
        SetTextColor(dc, kColLbl);
        TextOutW(dc, cell_x + 8, y_lbl, L"FT", 2);

        const int unit_x = cell_x + cell_w - 8 - s_lay.unit_ms;
        SelectObject(dc, s_lay.f_val);
        SetTextColor(dc, s_met.have_fps ? kColVal : kColDim);
        if (s_met.have_fps) swprintf(buf, 32, L"%.1f", s_met.frame_ms);
        else wcscpy(buf, L"--");
        RECT vr = { cell_x + 8 + s_lay.lbl_ft + 4, y_val, unit_x - 2, h };
        DrawTextW(dc, buf, -1, &vr, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

        SelectObject(dc, s_lay.f_sub);
        SetTextColor(dc, kColSub);
        TextOutW(dc, unit_x, y_sub, L"ms", 2);
        SelectObject(dc, of);
        x += cell_w;
    }

    /* Cell 3: Frame Generation FPS */
    draw_divider(dc, x, h);
    {
        const int cell_x = x;
        const int cell_w = s_lay.cell_fg;
        HGDIOBJ of = SelectObject(dc, s_lay.f_lbl);
        SetTextColor(dc, kColLbl);
        TextOutW(dc, cell_x + 8, y_lbl, L"FG", 2);

        if (s_met.fg_mult > 1 && s_met.have_fps) {
            wchar_t tag[8];
            swprintf(tag, 8, L"%dx", s_met.fg_mult);
            SelectObject(dc, s_lay.f_sub);
            SIZE tsz = {};
            GetTextExtentPoint32W(dc, tag, (int)wcslen(tag), &tsz);
            const int tag_x = cell_x + cell_w - 8 - tsz.cx;
            SetTextColor(dc, kColFg);
            TextOutW(dc, tag_x, y_sub, tag, (int)wcslen(tag));

            SelectObject(dc, s_lay.f_val);
            SetTextColor(dc, kColFg);
            swprintf(buf, 32, L"%.1f", s_met.fg_fps);
            RECT vr = { cell_x + 8 + s_lay.lbl_fg + 4, y_val, tag_x - 4, h };
            DrawTextW(dc, buf, -1, &vr, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        } else {
            SelectObject(dc, s_lay.f_sub);
            SetTextColor(dc, kColDim);
            RECT vr = { cell_x + 8 + s_lay.lbl_fg + 4, y_sub, cell_x + cell_w - 8, h };
            DrawTextW(dc, L"OFF", -1, &vr, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(dc, of);
        x += cell_w;
    }

    /* Cell 4: Total CPU usage (cores and %) */
    draw_divider(dc, x, h);
    {
        const int cell_x = x;
        const int cell_w = s_lay.cell_cpu;
        HGDIOBJ of = SelectObject(dc, s_lay.f_lbl);
        SetTextColor(dc, kColLbl);
        TextOutW(dc, cell_x + 8, y_lbl, L"CPU", 3);

        if (s_met.have_cpu) {
            wchar_t pct[16];
            swprintf(pct, 16, L"(%.0f%%)", s_met.cpu_pct);
            SelectObject(dc, s_lay.f_sub);
            SIZE psz = {};
            GetTextExtentPoint32W(dc, pct, (int)wcslen(pct), &psz);
            const int pct_x = cell_x + cell_w - 8 - psz.cx;
            SetTextColor(dc, kColSub);
            TextOutW(dc, pct_x, y_sub, pct, (int)wcslen(pct));

            SelectObject(dc, s_lay.f_val);
            SetTextColor(dc, kColVal);
            swprintf(buf, 32, L"%.1fc", s_met.cpu_cores);
            RECT vr = { cell_x + 8 + s_lay.lbl_cpu + 4, y_val, pct_x - 4, h };
            DrawTextW(dc, buf, -1, &vr, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        } else {
            SelectObject(dc, s_lay.f_sub);
            SetTextColor(dc, kColDim);
            RECT vr = { cell_x + 8 + s_lay.lbl_cpu + 4, y_sub, cell_x + cell_w - 8, h };
            DrawTextW(dc, L"--", -1, &vr, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(dc, of);
    }
}

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bm = CreateCompatibleBitmap(dc, s_w, s_h);
        HGDIOBJ old = SelectObject(mem, bm);
        paint(mem);
        BitBlt(dc, 0, 0, s_w, s_h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bm);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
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

void sample_metrics(bool need_cpu, DWORD n_cpus, unsigned long long& prev_proc, unsigned long long& prev_wall)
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

    /* Frame Generation FPS from backend's live active extra-frame count. */
    const LONG fg_gen = g_rsx_fg_active_gen;
    if (fg_gen > 0 && fg_gen <= 8) {
        s_met.fg_mult = (int)(1 + fg_gen);
        s_met.fg_fps  = s_met.fps * (double)s_met.fg_mult;
    } else {
        s_met.fg_mult = 0;
        s_met.fg_fps  = 0.0;
    }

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

    /* Measure fonts once up front so the initial window width is exact. */
    {
        HDC sdc = GetDC(NULL);
        if (sdc) { ensure_layout(sdc); ReleaseDC(NULL, sdc); }
    }
    s_w = s_lay.measured ? s_lay.w_mode1 : 104;
    s_h = kBarH;

    s_wnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        L"gt5p_fpshud", L"GT5 FPS", WS_POPUP, 0, 0, s_w, s_h, s_game, NULL, inst, NULL);
    SetLayeredWindowAttributes(s_wnd, RGB(0, 0, 0), kAlpha, LWA_COLORKEY | LWA_ALPHA);

    const DWORD n_cpus = logical_cpus();
    unsigned long long prev_proc = 0, prev_wall = 0;
    ULONGLONG last_repaint = 0;

    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(s_game)) return 0;

        const int mode = (int)InterlockedCompareExchange(&s_mode, 0, 0);
        const bool want = mode > 0 && IsWindowVisible(s_game) && !IsIconic(s_game);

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
            if (s_lay.measured) s_w = (mode >= 2) ? s_lay.w_mode2 : s_lay.w_mode1;
        }

        const ULONGLONG now = GetTickCount64();
        const bool need_sample = !s_shown || mode_changed || (now - last_repaint >= 250);
        if (need_sample) {
            sample_metrics(mode >= 2, n_cpus, prev_proc, prev_wall);
            last_repaint = now;
        }

        if (!s_shown) {
            s_shown = true;
            place(SWP_SHOWWINDOW, true);
            InvalidateRect(s_wnd, NULL, FALSE);
        } else if (mode_changed) {
            place(0, true);
            InvalidateRect(s_wnd, NULL, FALSE);
        } else {
            place(0, false);
            if (need_sample) InvalidateRect(s_wnd, NULL, FALSE);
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

extern "C" void gt5p_start_fpshud(void)
{
    if (getenv("PS3_HEADLESS")) return;
    LARGE_INTEGER qf;
    QueryPerformanceFrequency(&qf);
    s_qf = (double)qf.QuadPart;
    const int initial = parse_mode(getenv("GT5P_FPS_INDICATOR"));
    InterlockedExchange(&s_mode, initial);
    HANDLE h = CreateThread(NULL, 128 * 1024, hud_thread, NULL, 0, NULL);
    if (h) CloseHandle(h);
}
