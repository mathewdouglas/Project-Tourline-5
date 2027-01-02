/* PC mouse as GT5's menu pointer (01.04 and 2.11).
 *
 * GT5's menus draw an arrow that sits on the focused item: the D-pad (or the
 * stick, which on the menus is also focus navigation) moves the focus one
 * item at a time and the arrow springs after it. The title's own mouse
 * device is polled but nothing in the menus reads it (01.04 read-guard run,
 * docs/progress-gt5.md 2026-12-16), so the PC mouse is fed in here instead.
 *
 * The pointer state lives in the menu render context (mRenderContextPS3,
 * vtable render_context_vtable in config/targets.json, on the guest heap),
 * measured on 01.04:
 *   +0x31C/+0x320  pointer target x/y, UI pixels (1920x1080);
 *                  setMousePosition (func_0063BDC8) writes it
 *   +0x1DC/+0x1E8  drawn position (each axis is a spring, +0x1D4/+0x1E0,
 *                  stepped by func_0063CB80 while +0x32A is set)
 *   +0x328/+0x329  follow_cursor_x/y: the focus snap (func_0063BF08) moves
 *                  the target to the focused item only while these are 1
 *   +0x32B/+0x32C  both nonzero on the context whose pointer is shown
 *   +0x300..+0x30C focused item's rect x0, y0, x1, y1 (UI pixels); the
 *                  target is the point at ratios +0x310/+0x314 inside it
 * 2.11 (vtable 0x016F34B0) has the +0x300..+0x33F block 4 bytes later and
 * the drawn position in place (render_context_shift "4,0": its accessor
 * stubs at 0x00DF8BE8 read follow_cursor at +0x32C/+0x32D, and a live dump
 * put the focus rect at +0x304 and the target at +0x320).
 * GT5P_MOUSE_PTR_DUMP=1 adds the raw words to GT5P_MOUSE_PTR_LOG.
 *
 * With GT5P_MOUSE_POINTER on (default 1 where the vtable is known; =0 off):
 *   - moving the PC mouse over the game puts the arrow under the cursor
 *     (target and drawn position; follow_cursor stays on, since with it off
 *     the D-pad no longer moves the focus);
 *   - if the cursor is outside the focused item, D-pad taps are injected
 *     (g_pad_inject_buttons) toward it until it is inside, or a tap changes
 *     nothing (then the other axis is tried), or the focus passes it (a gap
 *     between items);
 *   - left click presses Cross on the focused item (after the focus reaches
 *     the cursor, within 1 s), right click presses Circle;
 *   - any controller or keyboard button gives the arrow back to the focus:
 *     the target goes back on the focused item.
 * Not while the settings page is up or the window is in the background, nor in a
 * race while the title shows no menu (GT5P_MOUSE_RACE_MENUS below). The context list comes from a scan of guest memory on a
 * worker thread (GT5P_RC_RANGE, default menu_listbox_range or
 * 0x40000000-0x50000000).
 *
 * Since 0.8.5 (each with its own switch below, in the code it belongs to):
 *   GT5P_MOUSE_HW_CURSOR=1     Windows draws the arrow, so it moves with the
 *                              mouse at the monitor's rate; the menus run at
 *                              60 FPS at most. The title's arrow is left out.
 *   GT5P_MOUSE_HOVER_SELECT=1  the item under the cursor becomes the chosen one
 *                              in lists that do not scroll when it does.
 *   GT5P_MOUSE_SLIDERS=1       sliders: hold on the bar, or turn the wheel.
 *   GT5P_MOUSE_PAGE_SCROLL=0   pages stay put under the mouse; the wheel moves them.
 * Since 0.8.6:
 *   GT5P_MOUSE_KEEP_FOCUS=1    the last item stays chosen while the cursor is over nothing.
 *                              The title then had no item in focus at all, which cannot
 *                              happen with a controller: Circle on a used car's page closed
 *                              the whole dealer instead of the page, and My Home took no
 *                              input any more. The same switch leaves a page that is
 *                              closing alone, and waits for the next page's first item.
 *   GT5P_MOUSE_LIST_VIEW=1     lists and grids that scroll: the item under the cursor is
 *                              the chosen one and the list stays put, the wheel moves the
 *                              list. 0: the wheel goes through the items, as in 0.8.5.
 *
 * Since 0.8.8:
 *   GT5P_MOUSE_RACE_MENUS=1    the menus of a race and of a replay take the mouse too: the pause
 *                              bar, the starting grid, the replay's bar. A replay shows no menu, so
 *                              there moving the mouse presses Cross. A replay opened from a menu
 *                              then shows its bar. The one the title plays by itself after a race
 *                              has none and takes no button but Start, which ends it: a click
 *                              presses that, and a message says so. While the game itself drives
 *                              the player's car (the results after a race) a click is Cross. 0: no mouse from the race's
 *                              start until the next screen outside it, as before.
 *
 * Since 0.8.13:
 *   GT5P_MOUSE_PHOTO=1         Photo Travel and Photo Mode take the mouse and W A S D (gt5p_mouse_photo.inc).
 *
 * GT5P_MOUSE_PTR_LOG=<ms> prints the contexts' fields every <ms> ms;
 * GT5P_MOUSE_POINTER_DBG=1 logs taps and hand-overs. GT5P_MOUSE_TEST=
 * "<ms>:<x>,<y>[,L|R];..." replaces the cursor for tests: UI pixels from
 * <ms> after a pointer is first shown, L/R a 100 ms click, the window
 * treated as foreground. */
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ppu_context.h"
#include "gt5p_vm_check.h"
#include "gt5p_vr.h"

extern "C" {
int gt5p_player_drives(void);   /* gt5p_ai_driver.cpp */
void gt5p_key_toast(const char* msg);   /* gt5p_shaderbusy.cpp */
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_mouse_fn_entry;
extern const gt5p_mouse_fn_entry function_table[];
extern const uint64_t function_table_count;
extern __declspec(thread) void (*g_trampoline_fn)(void*);
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern uint8_t* vm_base;
extern volatile int g_pad_input_blocked;        /* cellPad.c */
extern volatile uint32_t g_pad_menu_buttons;    /* cellPad.c: physical buttons */
extern volatile uint32_t g_pad_inject_buttons;  /* cellPad.c: pressed for the title on port 0 */
extern volatile uint32_t g_pad_keyboard_hide[8];   /* cellPad.c: keys that press nothing of their own now, a bit a key */
extern int (*volatile g_pad_stick_hook)(unsigned char st[4], unsigned* buttons);   /* cellPad.c: port 0's sticks from here */
int pad_keyboard_enabled(void);                 /* cellPad.c */
int rsx_d3d12_take_mouse_wheel(void);           /* rsx_d3d12_backend.c */
int rsx_d3d12_take_mouse_hwheel(void);          /* rsx_d3d12_backend.c */
}

namespace {

constexpr uint32_t kStart = 1u << 3, kUp = 1u << 4, kRight = 1u << 5, kDown = 1u << 6, kLeft = 1u << 7;
constexpr uint32_t kCircle = 1u << 13, kCross = 1u << 14;

uint32_t be32(const uint8_t* p) { uint32_t w; memcpy(&w, p, 4); return _byteswap_ulong(w); }
void wbe32(uint8_t* p, uint32_t w) { w = _byteswap_ulong(w); memcpy(p, &w, 4); }
float bef(const uint8_t* p) { uint32_t w = be32(p); float f; memcpy(&f, &w, 4); return f; }
void wbef(uint8_t* p, float f) { uint32_t w; memcpy(&w, &f, 4); w = _byteswap_ulong(w); memcpy(p, &w, 4); }

bool readable(uint32_t a, uint32_t n)
{
    /* The game's heap: never write-protected, so there is no need to ask Windows on every look. */
    return gt5p_vm::readable(vm_base, a, n, false, 0x10000u, 0xF0000000u);
}

int env_int(const char* name, int def)
{
    const char* e = getenv(name);
    return e && *e ? atoi(e) : def;
}

uint32_t rc_vtable()
{
    static uint32_t vt = 1;
    if (vt == 1) { const char* e = getenv("GT5P_RC_VTABLE"); vt = e && *e ? (uint32_t)strtoul(e, nullptr, 16) : 0; }
    return vt;
}

/* Field offsets are 01.04's; other executables shift them (GT5P_RC_SHIFT =
 * "<pointer block>,<drawn position>", bytes added to the +0x300..+0x33F and
 * +0x1D4..+0x1EF fields; render_context_shift in config/targets.json). */
int rc_shift(int which)
{
    static int sh[2] = {-1000, 0};
    if (sh[0] == -1000) {
        sh[0] = 0;
        if (const char* e = getenv("GT5P_RC_SHIFT")) sscanf(e, "%d,%d", &sh[0], &sh[1]);
    }
    return sh[which];
}
inline uint32_t O(uint32_t o104)
{
    if (o104 >= 0x300 && o104 < 0x340) return o104 + rc_shift(0);
    if (o104 >= 0x1D4 && o104 < 0x1F0) return o104 + rc_shift(1);
    return o104;
}

void scan_range(unsigned long long* lo, unsigned long long* hi)
{
    *lo = 0x40000000ull; *hi = 0x50000000ull;
    const char* e = getenv("GT5P_RC_RANGE");
    if (!e || !*e) e = getenv("GT5P_LISTBOX_RANGE");
    if (e && *e) {
        char* end = nullptr;
        unsigned long long a = strtoull(e, &end, 16);
        if (end && *end == '-') { unsigned long long b = strtoull(end + 1, nullptr, 16); if (b > a) { *lo = a; *hi = b; } }
    }
    if (*lo < 0x10000ull) *lo = 0x10000ull;
    if (*hi > 0xF0000000ull) *hi = 0xF0000000ull;
}

/* Every word equal to the vtable in committed guest memory of the range. */
std::vector<uint32_t> scan_contexts(uint32_t vt)
{
    std::vector<uint32_t> out;
    unsigned long long a, hi;
    scan_range(&a, &hi);
    const uint32_t want = _byteswap_ulong(vt);
    gt5p_vm::scan_range_be32(vm_base, a, hi, want, [&](uint32_t hit) {
        out.push_back(hit);
        return true;
    });
    return out;
}

/* Scans on a worker thread: a scan of the heap takes tens of ms and the
 * caller is the settings page's UI thread. Process-lifetime singleton so a
 * detached worker never races C++ static destructors at process exit. */
struct Scanner {
    std::mutex mu;
    std::vector<uint32_t> list;
    std::atomic<bool> busy{false};
    ULONGLONG last = 0;
    unsigned gen = 0;

    void request(ULONGLONG now, ULONGLONG min_gap)
    {
        if (busy.load() || (last && now - last < min_gap)) return;
        last = now;
        busy = true;
        std::thread([this] {
            std::vector<uint32_t> v = scan_contexts(rc_vtable());
            { std::lock_guard<std::mutex> g(mu); list.swap(v); gen++; }
            busy = false;
        }).detach();
    }
    std::vector<uint32_t> get(unsigned* g_out)
    {
        std::lock_guard<std::mutex> g(mu);
        *g_out = gen;
        return list;
    }
};

Scanner& s_scan_ref() { static Scanner* p = new Scanner; return *p; }
#define s_scan (s_scan_ref())

bool is_rc(uint32_t a) { return a && readable(a, 0x380) && be32(vm_base + a) == rc_vtable(); }
bool rc_active(uint32_t a) { return is_rc(a) && vm_base[a + O(0x32B)] && vm_base[a + O(0x32C)]; }

struct Rect { float x0, y0, x1, y1; };
Rect rc_rect(uint32_t a)
{
    const uint8_t* p = vm_base + a;
    return {bef(p + O(0x300)), bef(p + O(0x304)), bef(p + O(0x308)), bef(p + O(0x30C))};
}
bool rect_valid(const Rect& r) { return r.x1 > r.x0 && r.y1 > r.y0 && r.x1 - r.x0 < 4000.f && r.y1 - r.y0 < 4000.f; }
bool rect_same(const Rect& a, const Rect& b)
{
    return fabsf(a.x0 - b.x0) < 0.5f && fabsf(a.y0 - b.y0) < 0.5f && fabsf(a.x1 - b.x1) < 0.5f && fabsf(a.y1 - b.y1) < 0.5f;
}

/* The pointer state of this feature. */
struct Ptr {
    uint32_t rc = 0;            /* context we are steering */
    uint32_t freed = 0;         /* context we turned follow off on */
    bool mouse = false;         /* the mouse owns the arrow */
    POINT last_pos{-1, -1};
    float ux = 0, uy = 0;       /* cursor in UI pixels */
    ULONGLONG last_move = 0;
    ULONGLONG last_fast = 0;    /* last poll with fast cursor sweep */

    /* D-pad tap in flight */
    uint32_t tap = 0;
    ULONGLONG tap_release = 0, tap_settle = 0;
    Rect tap_from{};
    int last_dir = 0;           /* +-1 x, +-2 y */
    int taps = 0;               /* taps since the cursor last moved */
    bool returning = false;     /* stepping back after passing the cursor */
    unsigned blocked = 0;       /* directions that went nowhere (bit per dir) or
                                   all (passed the cursor) until it moves on */
    float settle_x = 0, settle_y = 0;

    bool lb = false, rb = false;
    ULONGLONG click_until = 0;  /* a left click waits for the focus */
    ULONGLONG pad_until = 0;    /* pad-priority cooldown after physical input */
    bool post_click_hold = false; /* wait for >=10px move after click before clearing follow_cursor */
    POINT click_pos{-1, -1};
    bool pending_lb_click = false;
    ULONGLONG pending_lb_at = 0;
    ULONGLONG click_at = 0;     /* a left click right after a move: taken once the row under it is known */
    ULONGLONG back_at = 0;      /* a right click: pressed then, once the title has its item in focus back */
    ULONGLONG back_until = 0;   /* a right click between two pages: pressed once the next is there */
    bool had_rc = false;        /* true once any menu context was active */
    ULONGLONG wake_tap_until = 0;
    ULONGLONG wake_cooldown = 0;
    ULONGLONG bar_at = 0;       /* when the replay's bar was asked for */
    ULONGLONG end_at = 0;       /* a click in a replay without a menu: Start, unless its bar comes up until then */
    bool told = false;          /* the message, once each time */
};

Ptr s_p;

/* ---- mRenderContextPS3::render hook for native hover in all container menus ----
 * Configured via GT5P_MOUSE_LB_HOOKS (mouse_lb_hooks in config/targets.json):
 *   "rc_render,widget_rect,rc_set_hovered,parent_off;vt,count,slot,setidx,idx_off;..."
 * (all hex). Supports mListBox, mListBox3D, and mIconBox (all share slot+0x0C
 * as the instantiated child MWidget*). Piggybacks on mRenderContextPS3::render
 * via ppu_register_function so no re-lifting is needed. */
using PpuFn = void (*)(ppu_context*);
struct ContainerHook {
    uint32_t vtable = 0;
    PpuFn fn_count = nullptr;
    PpuFn fn_slot = nullptr;
    PpuFn fn_setidx = nullptr;
    uint32_t idx_off = 0;
};
struct HoverHooks {
    PpuFn orig_render = nullptr;
    PpuFn fn_rect = nullptr;
    PpuFn fn_set_hovered = nullptr;
    uint32_t parent_off = 0;
    ContainerHook containers[8];
    int num_containers = 0;
    bool ready = false;
};
HoverHooks s_lb;
std::atomic<bool>     s_nat_active{false};
std::atomic<uint32_t> s_nat_hover_w{0};
std::atomic<float>    s_nat_ux{0.f}, s_nat_uy{0.f};
std::atomic<uint32_t> s_nat_lb_item{0};
std::atomic<int>      s_nat_lb_idx{-1};
std::atomic<bool>     s_nat_click_snap{false};
std::atomic<bool>     s_nat_hover_scroll{false};
std::atomic<uint32_t> s_nat_move_gen{0};
std::atomic<int>      s_nat_wheel_notches{0};
std::atomic<int>      s_nat_hwheel_notches{0};  /* horizontal wheel / Shift+wheel (positive = left, negative = right) */
std::atomic<uint32_t> s_nat_wheel_dpad{0};      /* fallback D-pad tap when wheel hits a non-container menu */
std::atomic<int>      s_nat_dbg{0};
std::atomic<uint32_t> s_nat_rc{0};         /* the context the mouse owns */
std::atomic<bool>     s_nat_live{false};   /* follow_cursor is off: the arrow is the mouse's place */
std::atomic<bool>     s_nat_script{false}; /* a test script moves the cursor */
std::atomic<HWND>     s_nat_game{nullptr};
std::atomic<bool>     s_nat_hot{false};    /* something to click under the cursor */
std::atomic<uint32_t> s_nat_over{0};       /* the widget there (+0x1A8 may be the one kept in focus) */
std::atomic<bool>     s_nat_list{false};   /* GT5P_MOUSE_FILE "?" */
std::atomic<bool>     s_nat_busy{false};   /* one page is closing, the next has no item in focus yet */
std::atomic<ULONGLONG> s_nat_free_until{0}; /* follow_cursor stays off until then (the wheel, a click) */
std::atomic<bool>     s_nat_open_only{false}; /* a click there opens a section of the page: no Cross */
std::atomic<ULONGLONG> s_nat_pressed{0};   /* the last Cross or Circle from a click */
std::atomic<bool>     s_view_drop{false};  /* give the lists back, on the render thread */

const ContainerHook* find_container(uint32_t vt)
{
    for (int i = 0; i < s_lb.num_containers; i++)
        if (s_lb.containers[i].vtable == vt) return &s_lb.containers[i];
    return nullptr;
}

PpuFn find_ppu_fn(uint64_t addr)
{
    if (!addr) return nullptr;
    for (uint64_t i = 0; i < function_table_count; i++)
        if (function_table[i].addr == addr) return function_table[i].func;
    return nullptr;
}

void call_ppu_sync(PpuFn fn, ppu_context* ctx)
{
    g_trampoline_fn = nullptr;
    fn(ctx);
    while (g_trampoline_fn) {
        void (*tf)(void*) = g_trampoline_fn;
        g_trampoline_fn = nullptr;
        tf(ctx);
    }
}

bool hw_cursor();
bool slider_up(uint32_t rc);
bool scroll_v2();

/* A context the mouse can steer: it shows a pointer, or a slider's popup is up (the title
 * hides its pointer then). */
bool rc_usable(uint32_t a) { return rc_active(a) || (is_rc(a) && slider_up(a)); }

/* The menu contexts drawn in one picture, in order: a popup (a slider, an open list)
 * is a context of its own over the page's. The last one that shows a pointer is the one
 * the mouse belongs to. */
struct Drawn { uint32_t rc[12]; int n = 0; };
Drawn s_drawn;                              /* the render thread's */
std::atomic<uint32_t> s_top_rc{0};
std::atomic<ULONGLONG> s_top_t{0};
std::atomic<bool> s_top_list{false};
void note_drawn(uint32_t rc)
{
    if (!is_rc(rc)) return;
    bool again = s_drawn.n >= 12;
    for (int i = 0; i < s_drawn.n && !again; i++) again = s_drawn.rc[i] == rc;
    if (again) {
        uint32_t top = 0;
        const bool say = s_top_list.exchange(false, std::memory_order_relaxed);
        for (int i = 0; i < s_drawn.n; i++) {
            const uint32_t a = s_drawn.rc[i];
            if (!is_rc(a)) continue;
            const uint8_t* p = vm_base + a;
            if (say) fprintf(stderr, "[mouse-ptr] drawn %d: rc %08X flags %02X%02X%02X%02X%02X hover %08X focus %08X at %.0f,%.0f\n", i, a,
                             p[O(0x328)], p[O(0x329)], p[O(0x32A)], p[O(0x32B)], p[O(0x32C)], be32(p + 0x1A8), be32(p + 0x1B4), bef(p + O(0x31C)), bef(p + O(0x320)));
            if (rc_usable(a)) top = a;
        }
        s_top_rc.store(top, std::memory_order_relaxed);
        s_top_t.store(GetTickCount64(), std::memory_order_relaxed);
        s_drawn.n = 0;
    }
    s_drawn.rc[s_drawn.n++] = rc;
}
uint32_t top_rc(ULONGLONG now)
{
    const uint32_t a = s_top_rc.load(std::memory_order_relaxed);
    return a && now - s_top_t.load(std::memory_order_relaxed) < 250 && rc_usable(a) ? a : 0;
}

/* The Windows cursor in the UI's 1920x1080: mapped by height and centred (the
 * menus stay 16:9 in the middle of a wider picture). */
bool ui_cursor(HWND game, POINT sp, float* ux, float* uy, float* scale, POINT* client, bool* inside)
{
    RECT cr;
    POINT cp = sp;
    if (!ScreenToClient(game, &cp) || !GetClientRect(game, &cr)) return false;
    const int W = cr.right - cr.left, H = cr.bottom - cr.top;
    if (W <= 0 || H <= 0) return false;
    *inside = cp.x >= 0 && cp.y >= 0 && cp.x < W && cp.y < H;
    *scale = 1080.f / (float)H;
    *ux = 960.f + ((float)cp.x - (float)W * 0.5f) * *scale;
    *uy = (float)cp.y * *scale;
    *client = cp;
    return true;
}

/* Calls of the title's own functions from the render hook, below its stack. */
struct GuestCalls {
    ppu_context* c;
    uint64_t toc, sp;
    uint64_t gpr[13], lr, ctr;
    double fpr[14];
    uint32_t cr;
    GuestCalls(ppu_context* ctx, uint64_t toc_, uint64_t sp_) : c(ctx), toc(toc_), sp(sp_)
    {
        for (int i = 0; i < 13; i++) gpr[i] = c->gpr[i];
        for (int i = 0; i < 14; i++) fpr[i] = c->fpr[i];
        lr = c->lr; ctr = c->ctr; cr = c->cr;
    }
    ~GuestCalls()
    {
        for (int i = 0; i < 13; i++) c->gpr[i] = gpr[i];
        for (int i = 0; i < 14; i++) c->fpr[i] = fpr[i];
        c->lr = lr; c->ctr = ctr; c->cr = cr;
    }
    uint32_t call(PpuFn fn, uint64_t a, uint64_t b = 0, uint64_t d = 0)
    {
        c->gpr[1] = sp - 0x100; c->gpr[2] = toc;
        c->gpr[3] = a; c->gpr[4] = b; c->gpr[5] = d;
        call_ppu_sync(fn, c);
        return (uint32_t)c->gpr[3];
    }
    uint32_t callf(PpuFn fn, uint64_t a, double f)
    {
        c->fpr[1] = f;
        return call(fn, a);
    }
    /* A widget's place in UI pixels. */
    Rect rect(uint32_t w)
    {
        const uint32_t ea = (uint32_t)(sp - 0x40);
        call(s_lb.fn_rect, ea, w);
        const uint8_t* p = vm_base + ea;
        const float x = bef(p), y = bef(p + 4);
        return {x, y, x + bef(p + 8), y + bef(p + 12)};
    }
};
bool in_rect(const Rect& r, float x, float y, float m = 0.f) { return rect_valid(r) && x >= r.x0 - m && x < r.x1 + m && y >= r.y0 - m && y < r.y1 + m; }

/* GT5P_MOUSE_FILE "?": the widgets in focus and under the cursor, up to the root. */
void list_widgets(GuestCalls& g, uint32_t rc)
{
    static const uint32_t starts[] = {0x1A0, 0x1A4, 0x1A8, 0x1B4, 0x1B8};
    for (uint32_t o : starts) {
        uint32_t w = be32(vm_base + rc + o);
        fprintf(stderr, "[mouse-ptr] rc+%03X:\n", o);
        for (int d = 0; d < 14 && w && readable(w, 0x210); d++) {
            const uint32_t vt = be32(vm_base + w);
            const uint32_t ti = vt > 0x10000 && vt < 0x2000000 ? be32(vm_base + vt - 4) : 0;
            const uint32_t nm = ti > 0x10000 && ti < 0x2000000 ? be32(vm_base + ti + 4) : 0;
            const Rect r = g.rect(w);
            fprintf(stderr, "[mouse-ptr]   %08X vt %08X %.40s  %.0f,%.0f-%.0f,%.0f |", w, vt,
                    nm > 0x10000 && nm < 0x2000000 ? (const char*)(vm_base + nm) : "?", r.x0, r.y0, r.x1, r.y1);
            for (uint32_t k = 0x1A8; k < 0x1F0; k += 4) fprintf(stderr, " %X", be32(vm_base + w + k));
            fprintf(stderr, "\n");
            w = be32(vm_base + w + s_lb.parent_off);
        }
    }
}

/* Sliders (mSliderBar: the tuning and driving-aid popups). GT5P_MOUSE_SLIDER =
 * "vtable,add,changed,bar,value,first,last,step,upright,popup" (hex; two of the
 * title's methods, then field offsets; mouse_slider in config/targets.json).
 * With the slider's popup up, or the cursor over a slider in a page, holding the
 * left button on the bar puts the value there and the wheel moves it by steps.
 * GT5P_MOUSE_SLIDERS=0: left and right on the d-pad only, as before. */
struct SliderHook { uint32_t vt = 0; PpuFn add = nullptr, changed = nullptr; uint32_t bar = 0, value = 0, first = 0, last = 0, step = 0, upright = 0, popup = 0; };
SliderHook s_sl;
/* The other slider (mScaleBar: Driving Options and the tuning pages): its value is a float
 * and it has one method, "more by so much". GT5P_MOUSE_SCALE =
 * "vtable,more,value,first,last,step,flags,bar" (hex; mouse_scale in config/targets.json). */
struct ScaleHook { uint32_t vt = 0; PpuFn more = nullptr; uint32_t value = 0, first = 0, last = 0, step = 0, flags = 0, bar = 0; };
ScaleHook s_sc;
constexpr uint32_t kScaleOpen = 0x10000000u, kScaleLevel = 0x80000000u;
/* An open list of choices (mOptionMenu: "On / Off"). Its rows hang outside the menu's own
 * box, where the title's search for the widget under the arrow never looks. GT5P_MOUSE_OPTIONS =
 * "vtable,move,changed,first,next,rows,row,open" (hex; two of the title's methods, the first
 * child and the next one, then field offsets; mouse_options in config/targets.json).
 * GT5P_MOUSE_SLIDERS=0 leaves it to the d-pad as well. */
struct OptionHook { uint32_t vt = 0; PpuFn move = nullptr, changed = nullptr, first = nullptr, next = nullptr; uint32_t rows = 0, row = 0, open = 0; };
OptionHook s_op;
std::atomic<bool> s_op_up{false};      /* a list of choices is open */
std::atomic<bool> s_op_over{false};    /* the cursor is on one of its rows */
std::atomic<bool> s_sl_popup{false};   /* a slider's popup, or such a list, is up */
std::atomic<bool> s_sl_over{false};    /* the cursor is on a slider's bar */
std::atomic<bool> s_sl_drag{false};    /* the left button is held on it */

/* The slider in focus with its popup up, else the one under the cursor. */
uint32_t find_slider(uint32_t rc, bool* popup)
{
    *popup = false;
    if (!s_sl.vt && !s_sc.vt && !s_op.vt) return 0;
    for (uint32_t o : {0x1B4u, 0x1A4u, 0x1A8u}) {
        uint32_t w = be32(vm_base + rc + o);
        for (int d = 0; d < 8 && w && readable(w, 0x210); d++) {
            const uint32_t vt = be32(vm_base + w);
            if (s_op.vt && vt == s_op.vt) {
                if (vm_base[w + s_op.open]) { *popup = true; return w; }
                return 0;
            }
            if (s_sc.vt && vt == s_sc.vt) {
                if (be32(vm_base + w + s_sc.flags) & kScaleOpen) { *popup = true; return w; }
                return 0;                       /* closed: a line of the page like any other */
            }
            if (s_sl.vt && vt == s_sl.vt) {
                if (vm_base[w + s_sl.popup]) { *popup = true; return w; }
                if (o == 0x1A8) return w;
            }
            w = be32(vm_base + w + s_lb.parent_off);
        }
    }
    return 0;
}

bool slider_up(uint32_t rc) { bool up; return find_slider(rc, &up) != 0 && up; }

/* An open mScaleBar: the button held on the bar, or the wheel. */
void drive_scale(GuestCalls& g, uint32_t w)
{
    const uint8_t* p = vm_base + w;
    const uint32_t inner = be32(p + s_sc.bar);
    const Rect bar = inner && readable(inner, 0x200) ? g.rect(inner) : Rect{};
    const float ux = s_nat_ux.load(std::memory_order_relaxed), uy = s_nat_uy.load(std::memory_order_relaxed);
    const bool over = in_rect(bar, ux, uy, 14.f);
    s_sl_over.store(over, std::memory_order_relaxed);
    const float lo = bef(p + s_sc.first), hi = bef(p + s_sc.last), cur = bef(p + s_sc.value), step = bef(p + s_sc.step);
    if (!(hi > lo) || !(step > 0.f)) return;
    float want = cur;
    const int notches = s_nat_wheel_notches.exchange(0, std::memory_order_relaxed);
    const bool level = (be32(p + s_sc.flags) & kScaleLevel) != 0;
    const int hnotches = (scroll_v2() && level) ? s_nat_hwheel_notches.exchange(0, std::memory_order_relaxed) : 0;
    const int eff = notches ? notches : -hnotches;
    if (eff) want = cur + (float)eff * step;
    else if (s_sl_drag.load(std::memory_order_relaxed) && rect_valid(bar)) {
        const float f = level ? (ux - bar.x0) / (bar.x1 - bar.x0) : (uy - bar.y0) / (bar.y1 - bar.y0);
        want = lo + fminf(fmaxf(f, 0.f), 1.f) * (hi - lo);
    }
    want = fminf(fmaxf(roundf(want / step) * step, lo), hi);
    if (fabsf(want - cur) < step * 0.5f) return;
    g.callf(s_sc.more, w, want - cur);
    if (s_nat_dbg.load(std::memory_order_relaxed))
        fprintf(stderr, "[mouse-ptr] scale %08X: %g -> %g (now %g, %g to %g by %g)\n", w, cur, want, bef(p + s_sc.value), lo, hi, step);
}

/* An open list of choices: the row the cursor moves over becomes the chosen one, the wheel
 * goes through them. */
void drive_options(GuestCalls& g, uint32_t rc, uint32_t w)
{
    const uint32_t rows = be32(vm_base + w + s_op.rows);
    const float ux = s_nat_ux.load(std::memory_order_relaxed), uy = s_nat_uy.load(std::memory_order_relaxed);
    const int cur = (int)be32(vm_base + w + s_op.row);
    int hit = -1, n = 0;
    uint32_t c = rows && readable(rows, 0x200) ? g.call(s_op.first, rows) : 0;
    for (; c && n < 256 && readable(c, 0x200); n++) {
        if (hit < 0 && in_rect(g.rect(c), ux, uy)) hit = n;
        c = g.call(s_op.next, c);
    }
    s_op_over.store(hit >= 0, std::memory_order_relaxed);
    s_sl_over.store(false, std::memory_order_relaxed);
    static uint32_t seen_gen = 0, seen_w = 0;
    const uint32_t gen = s_nat_move_gen.load(std::memory_order_relaxed);
    int by = -s_nat_wheel_notches.exchange(0, std::memory_order_relaxed);
    if (!by && hit >= 0 && (gen != seen_gen || w != seen_w)) by = hit - cur;
    seen_gen = gen; seen_w = w;
    if (!by || n < 2) return;
    if (cur + by < 0 || cur + by >= n) by = by < 0 ? -cur : n - 1 - cur;
    if (!by) return;
    g.call(s_op.move, w, (uint64_t)(int64_t)by);
    const int now = (int)be32(vm_base + w + s_op.row);
    if (now != cur) g.call(s_op.changed, w, rc);
    if (s_nat_dbg.load(std::memory_order_relaxed))
        fprintf(stderr, "[mouse-ptr] options %08X: row %d -> %d of %d (at %.0f,%.0f)\n", w, cur, now, n, ux, uy);
}

/* True: the mouse is on a slider, the lists get nothing this time. */
bool drive_slider(GuestCalls& g, uint32_t rc)
{
    bool popup;
    const uint32_t w = find_slider(rc, &popup);
    s_sl_popup.store(popup, std::memory_order_relaxed);
    const bool options = w && s_op.vt && be32(vm_base + w) == s_op.vt;
    s_op_up.store(options, std::memory_order_relaxed);
    if (!w) { s_sl_over.store(false, std::memory_order_relaxed); return false; }
    if (options) { drive_options(g, rc, w); return popup; }
    const uint8_t* p = vm_base + w;
    if (s_sc.vt && be32(p) == s_sc.vt) { drive_scale(g, w); return popup; }
    const uint32_t inner = popup ? be32(p + s_sl.bar) : 0;
    const Rect bar = g.rect(inner && readable(inner, 0x200) ? inner : w);
    const float ux = s_nat_ux.load(std::memory_order_relaxed), uy = s_nat_uy.load(std::memory_order_relaxed);
    const bool upright = be32(p + s_sl.upright) != 0;
    const bool over = in_rect(bar, ux, uy, 14.f);
    s_sl_over.store(over, std::memory_order_relaxed);
    const int lo = (int)be32(p + s_sl.first), hi = (int)be32(p + s_sl.last), cur = (int)be32(p + s_sl.value);
    int step = (int)be32(p + s_sl.step);
    if (step < 1) step = 1;
    int want = cur;
    const int notches = popup || over ? s_nat_wheel_notches.exchange(0, std::memory_order_relaxed) : 0;
    const int hnotches = (scroll_v2() && !upright && (popup || over))
                             ? s_nat_hwheel_notches.exchange(0, std::memory_order_relaxed) : 0;
    const int eff = notches ? notches : -hnotches;
    if (eff) want = cur + eff * step;
    else if (s_sl_drag.load(std::memory_order_relaxed) && rect_valid(bar) && hi > lo) {
        const float f = upright ? (uy - bar.y0) / (bar.y1 - bar.y0) : (ux - bar.x0) / (bar.x1 - bar.x0);
        const float v = fminf(fmaxf(f, 0.f), 1.f) * (float)(hi - lo) / (float)step;
        want = lo + (int)(v + 0.5f) * step;
    }
    want = want < lo ? lo : want > hi ? hi : want;
    if (want != cur && hi > lo) {
        g.call(s_sl.add, w, (uint64_t)(int64_t)(want - cur));
        g.call(s_sl.changed, w, rc, 1);
        if (s_nat_dbg.load(std::memory_order_relaxed))
            fprintf(stderr, "[mouse-ptr] slider %08X: %d -> %d (now %d, %d to %d by %d)\n", w, cur, want, (int)be32(p + s_sl.value), lo, hi, step);
    }
    return popup;
}

/* Pages that scroll (mScrollClip: Driving Options). They follow the item in focus, or the
 * arrow near an edge, so with the mouse the page ran away under the cursor. While the mouse
 * has the pointer a page that has settled stays where it is (the title's own "manual" mode,
 * which goes to a place it is given) and the wheel moves it; a controller button gives the
 * page back. GT5P_MOUSE_CLIP = "vtable,mode,child,x,y" (hex; mouse_clip in
 * config/targets.json). GT5P_MOUSE_PAGE_SCROLL=1: the page follows, as before. */
struct ClipHook { uint32_t vt = 0, mode = 0, child = 0, x = 0, y = 0; };
ClipHook s_cl;
constexpr uint32_t kClipManual = 2;
struct Clip { std::atomic<uint32_t> w{0}; uint32_t mode = 0; };
Clip s_clip[4];

bool clip_held(const Clip& c)
{
    const uint32_t w = c.w.load(std::memory_order_acquire);
    return w && readable(w, 0x200) && be32(vm_base + w) == s_cl.vt && be32(vm_base + w + s_cl.mode) == kClipManual;
}

void clips_give_back()
{
    for (Clip& c : s_clip) {
        if (clip_held(c)) wbe32(vm_base + c.w.load(std::memory_order_relaxed) + s_cl.mode, c.mode);
        c.w.store(0, std::memory_order_release);
    }
}

/* GT5P_MOUSE_SCROLL_V2 (1, default; =0 restores 0.8.7 wheel handling):
 * - Horizontal scrolling via WM_MOUSEHWHEEL or Shift+Wheel on clips, 2D grids,
 *   horizontal lists, and non-container menus.
 * - Focus-container fallback when cursor is over a non-list widget/header.
 * - Wrapping carousel wheel support (flags & 0x20000000).
 * - Brief D-pad tap fallback when no clip/slider/container owns the wheel. */
bool scroll_v2()
{
    static int on = -1;
    if (on < 0) on = env_int("GT5P_MOUSE_SCROLL_V2", 1) != 0;
    return on != 0;
}

/* True: the wheel moved a page. */
bool drive_clips(GuestCalls& g, uint32_t rc, bool live)
{
    if (!s_cl.vt) return false;
    bool used = false;
    auto wheel = [&](uint32_t w, float room_x, float room_y) {
        if (used) return;
        if (scroll_v2() && room_x >= 2.f) {
            const int hnotches = s_nat_hwheel_notches.exchange(0, std::memory_order_relaxed);
            if (hnotches) {
                const uint32_t at = w + s_cl.x;
                const float v = bef(vm_base + at) + (float)hnotches * 120.f;
                wbef(vm_base + at, fminf(fmaxf(v, -room_x), 0.f));
                s_nat_move_gen.fetch_add(1, std::memory_order_relaxed);
                used = true;
                return;
            }
        }
        const int notches = s_nat_wheel_notches.exchange(0, std::memory_order_relaxed);
        if (!notches) return;
        const bool down = room_y >= 2.f;
        const uint32_t at = w + (down ? s_cl.y : s_cl.x);
        const float v = bef(vm_base + at) + (float)notches * 120.f, room = down ? room_y : room_x;
        wbef(vm_base + at, fminf(fmaxf(v, -room), 0.f));
        s_nat_move_gen.fetch_add(1, std::memory_order_relaxed);
        used = true;
    };
    for (uint32_t o : {0x1A8u, 0x1B4u}) {
        uint32_t w = be32(vm_base + rc + o);
        for (int d = 0; d < 14 && w && readable(w, 0x210); d++, w = be32(vm_base + w + s_lb.parent_off)) {
            if (be32(vm_base + w) != s_cl.vt) continue;
            const uint32_t child = be32(vm_base + w + s_cl.child), mode = be32(vm_base + w + s_cl.mode);
            if (!child || !readable(child, 0x200)) continue;
            const Rect box = g.rect(w), in = g.rect(child);
            const float room_x = (in.x1 - in.x0) - (box.x1 - box.x0), room_y = (in.y1 - in.y0) - (box.y1 - box.y0);
            if (!rect_valid(box) || !rect_valid(in) || (room_x < 2.f && room_y < 2.f)) continue;
            Clip* c = nullptr;
            for (Clip& k : s_clip) if (k.w.load(std::memory_order_relaxed) == w) c = &k;
            if (c && !clip_held(*c)) { c->w.store(0, std::memory_order_release); c = nullptr; }
            if (!c) {
                if (!live || mode >= kClipManual) continue;
                for (Clip& k : s_clip) if (!clip_held(k)) c = &k;
                if (!c) continue;
                c->mode = mode;
                wbef(vm_base + w + s_cl.x, in.x0 - box.x0);
                wbef(vm_base + w + s_cl.y, in.y0 - box.y0);
                wbe32(vm_base + w + s_cl.mode, kClipManual);
                c->w.store(w, std::memory_order_release);
                if (s_nat_dbg.load(std::memory_order_relaxed))
                    fprintf(stderr, "[mouse-ptr] page %08X (mode %u) held at %.0f,%.0f, room %.0f,%.0f\n", w, mode, in.x0 - box.x0, in.y0 - box.y0, room_x, room_y);
            }
            if (o == 0x1A8) wheel(w, room_x, room_y);
        }
    }
    /* Between the fields (over a label) nothing is under the cursor: the held page it is on. */
    const float ux = s_nat_ux.load(std::memory_order_relaxed), uy = s_nat_uy.load(std::memory_order_relaxed);
    for (Clip& k : s_clip) {
        const uint32_t w = k.w.load(std::memory_order_relaxed);
        const bool any_w = s_nat_wheel_notches.load(std::memory_order_relaxed) != 0 ||
                           (scroll_v2() && s_nat_hwheel_notches.load(std::memory_order_relaxed) != 0);
        if (used || !w || !clip_held(k) || !any_w) continue;
        const uint32_t child = be32(vm_base + w + s_cl.child);
        if (!child || !readable(child, 0x200)) continue;
        const Rect box = g.rect(w), in = g.rect(child);
        if (!rect_valid(in) || !in_rect(box, ux, uy)) continue;
        const float room_x = (in.x1 - in.x0) - (box.x1 - box.x0), room_y = (in.y1 - in.y0) - (box.y1 - box.y0);
        if (room_x >= 2.f || room_y >= 2.f) wheel(w, room_x, room_y);
    }
    return used;
}

/* Lists that stay put when another item is chosen take the item under the
 * cursor (GT5P_MOUSE_HOVER_SELECT, 1; 0 = only a click chooses). Whether a list
 * scrolls is seen from the item just chosen: if it moves inside its list, the
 * list is left to the wheel and to clicks. So is one whose first or last item
 * is off the screen, which spares its first step. */
struct Strip { uint32_t lb = 0; bool scrolls = false, looked = false; int idx = -1; float x = 0, y = 0; int frames = 0; };
bool keep_focus()
{
    static int on = -1;
    if (on < 0) on = env_int("GT5P_MOUSE_KEEP_FOCUS", 1) != 0;
    return on != 0;
}

bool alive(uint32_t w) { return w && readable(w, 0x210) && be32(vm_base + w + 4) != 0; }

/* GT5P_MOUSE_VIEW = "gate,closing/grid's vtable,place,padding,spacing,scale,align,columns,
 * item,flags/list's vtable,place,upright,padding,spacing,scale,scale of the others,align,
 * flags,item" (hex field offsets; mouse_view in config/targets.json). */
struct ViewHook {
    uint32_t gate = 0, closing = 0;
    struct { uint32_t vt = 0, pos, pad, gap, scale, align, cols, item, flags; } grid;
    struct { uint32_t vt = 0, pos, upright, pad, gap, scale, rest, align, flags, item; } list;
    bool scroll = false;
};
ViewHook s_vw;

/* A page that is closing keeps drawing for a moment and still took the arrow: the focus went
 * back into it, and the next page never got its own (a dealer's car without its data). */
bool closing(uint32_t w)
{
    if (!s_vw.closing || !keep_focus()) return false;
    for (int d = 0; d < 24 && w && readable(w, 0x210); d++, w = be32(vm_base + w + s_lb.parent_off))
        if (be32(vm_base + w + s_vw.gate) & s_vw.closing) return true;
    return false;
}

/* The top of a widget's tree: a dialog has one of its own, apart from the page behind it. */
uint32_t top_of(uint32_t w)
{
    for (int d = 0; d < 24 && w && readable(w, 0x210); d++) {
        const uint32_t up = be32(vm_base + w + s_lb.parent_off);
        if (!up) return w;
        w = up;
    }
    return 0;
}

/* The widget in focus (+0x1B4), if it still lives. The title takes the hovered widget as
 * the focus at its next update, also when that is none. */
uint32_t focus_kept(uint32_t rc)
{
    const uint32_t w = keep_focus() ? be32(vm_base + rc + 0x1B4) : 0;
    return alive(w) && !closing(w) ? w : 0;
}

Strip s_strip[8];
int s_strip_next;
Strip& strip_of(uint32_t lb)
{
    for (Strip& t : s_strip) if (t.lb == lb) return t;
    Strip& t = s_strip[s_strip_next];
    s_strip_next = (s_strip_next + 1) & 7;
    t = Strip();
    t.lb = lb;
    return t;
}

/* Where a list or a grid stands (GT5P_MOUSE_LIST_VIEW). The title works that out from the
 * chosen item and from where in the window it should be (align: 0 at the start, 1 at the
 * end, 0.5 in the middle), so choosing another item moved the list under the cursor. While
 * the mouse has the pointer the align is set to whatever keeps the list where it is, or
 * where the wheel put it:
 *   place = window * align - (step * index + item * align), kept within its ends.
 * A list is only taken when that sum gives the place it is seen at. */
struct Axis {
    bool ok = false;
    float window = 0, item = 0, step = 0, lo = 0, hi = 0;
    int idx = 0;
    uint32_t align = 0, pos = 0;
    float at(float a, int i) const { return window * a - (step * (float)i + item * a); }
    float clamp(float v) const { return fminf(fmaxf(v, lo), hi); }
};
struct View {
    uint32_t w = 0, vt = 0;
    bool held[2] = {}, refused[2] = {};
    float v[2] = {}, orig[2] = {}, put[2] = {}, seen[2] = {};
    int still = 0;
    bool wheeled = false;
};
View s_view[8];
int s_view_next;

int be16s(const uint8_t* p) { return (int16_t)((p[0] << 8) | p[1]); }

void grid_cell(uint32_t w, int idx, int cell[2])
{
    const uint8_t* p = vm_base + w;
    const int cols = (int)be32(p + s_vw.grid.cols), rows = (int)be32(p + s_vw.grid.cols + 4), order = p[s_vw.grid.flags] & 7;
    const int by = order < 4 ? rows : cols;
    const int a = by > 0 ? idx / by : 0, b = by > 0 ? idx % by : 0;
    cell[0] = order < 4 ? a : b;
    cell[1] = order < 4 ? b : a;
    if (order < 4 ? (order & 1) : (order & 2)) cell[0] = cols - 1 - cell[0];
    if (order < 4 ? (order & 2) : (order & 1)) cell[1] = rows - 1 - cell[1];
}

Axis axis_of(GuestCalls& g, uint32_t w, int n, int idx, int axis, float align)
{
    Axis x;
    const uint8_t* p = vm_base + w;
    const Rect r = g.rect(w);
    if (!rect_valid(r) || idx < 0 || n < 1) return x;
    const float size = axis ? r.y1 - r.y0 : r.x1 - r.x0;
    bool clamped;
    float content;
    int last;
    if (be32(p) == s_vw.grid.vt) {
        int cell[2];
        grid_cell(w, idx, cell);
        const int count[2] = {(int)be32(p + s_vw.grid.cols), (int)be32(p + s_vw.grid.cols + 4)};
        if (count[0] < 1 || count[1] < 1 || count[0] > 4096 || count[1] > 4096) return x;
        const float len = bef(p + s_vw.grid.item + 4 * axis), gap = (float)be16s(p + s_vw.grid.gap + 2 * axis);
        x.window = size - (float)(be16s(p + s_vw.grid.pad + 4 * axis) + be16s(p + s_vw.grid.pad + 4 * axis + 2));
        x.item = count[1 - axis] == 1 ? len * bef(p + s_vw.grid.scale + 4 * axis) : len;
        x.step = len + gap;
        x.idx = cell[axis];
        last = count[axis] - 1;
        x.align = w + s_vw.grid.align + 4 * axis;
        x.pos = w + s_vw.grid.pos + 4 * axis;
        clamped = !(be32(p + s_vw.grid.flags) & 0x20000000u);
    } else if (be32(p) == s_vw.list.vt) {
        if (axis != (be32(p + s_vw.list.upright) ? 1 : 0)) return x;
        const uint32_t flags = be32(p + s_vw.list.flags + 4);
        const float len = bef(p + s_vw.list.item + 4 * axis);
        if (flags & 0x20000000u) return x;      /* goes round and round */
        x.window = size - 2.f * bef(p + s_vw.list.pad);
        x.item = len * bef(p + s_vw.list.scale + 4 * axis);
        x.step = len * bef(p + s_vw.list.rest + 4 * axis) + bef(p + s_vw.list.gap);
        x.idx = idx;
        last = n - 1;
        x.align = w + s_vw.list.align;
        x.pos = w + s_vw.list.pos;
        clamped = !(flags & 0x10000000u);
    } else return x;
    if (!(x.window > 1.f) || !(x.step > 1.f) || !(x.item > 0.f) || fabsf(x.window - x.item) < 4.f) return x;
    content = x.item + x.step * (float)last;
    if (clamped && content <= x.window + 1.f) return x;       /* all of it fits: it never moves */
    x.lo = x.at(align, last); x.hi = x.at(align, 0);
    if (clamped) { x.lo = fmaxf(x.lo, x.window - content); x.hi = fminf(x.hi, 0.f); }
    x.ok = x.hi - x.lo > 1.f;
    return x;
}

bool view_mine(const View& k, int axis, uint32_t align_ea) { return k.held[axis] && fabsf(bef(vm_base + align_ea) - k.put[axis]) < 1e-5f; }

uint32_t align_ea(uint32_t w, uint32_t vt, int axis) { return w + (vt == s_vw.grid.vt ? s_vw.grid.align + 4 * axis : s_vw.list.align); }

void view_restore(View& k)
{
    for (int a = 0; a < 2; a++)
        if (k.held[a] && alive(k.w) && be32(vm_base + k.w) == k.vt && view_mine(k, a, align_ea(k.w, k.vt, a))) wbef(vm_base + align_ea(k.w, k.vt, a), k.orig[a]);
    k = View();
}
void views_restore() { for (View& k : s_view) if (k.w) view_restore(k); }

/* An opened section among closed ones (Options): much larger than the others. */
bool accordion(uint32_t w)
{
    const uint8_t* p = vm_base + w;
    if (!s_vw.scroll || be32(p) != s_vw.list.vt) return false;
    const int a = be32(p + s_vw.list.upright) ? 4 : 0;
    const float open = bef(p + s_vw.list.scale + a), shut = bef(p + s_vw.list.rest + a);
    return shut > 0.f && open / shut > 1.6f;
}

View* view_of(uint32_t w)
{
    const uint32_t vt = be32(vm_base + w);
    if (!s_vw.scroll || !vt || (vt != s_vw.grid.vt && vt != s_vw.list.vt) || accordion(w)) return nullptr;   /* a section must come into view as it opens */
    for (View& k : s_view) if (k.w == w && k.vt == vt) return &k;
    View& k = s_view[s_view_next];
    s_view_next = (s_view_next + 1) & 7;
    if (k.w) view_restore(k);
    k.w = w; k.vt = vt;
    return &k;
}

/* Keeps the list where it is for the item now chosen; notches move it. True: it can scroll. */
bool view_keep(GuestCalls& g, View& k, int n, int idx, int* notches, int* hnotches, bool dbg)
{
    bool can = false, moving = false;
    Axis ax[2];
    for (int a = 0; a < 2; a++) {
        const uint32_t ea = align_ea(k.w, k.vt, a);
        if (k.held[a] && !view_mine(k, a, ea)) k.held[a] = false;
        ax[a] = axis_of(g, k.w, n, idx, a, k.held[a] ? k.orig[a] : bef(vm_base + ea));
        if (!ax[a].ok) continue;
        const float pos = bef(vm_base + ax[a].pos);
        if (fabsf(pos - k.seen[a]) > 0.25f) moving = true;
        k.seen[a] = pos;
    }
    k.still = moving ? 0 : k.still + 1;
    /* The vertical wheel goes the way the list has more to show; horizontal wheel drives axis 0. */
    const int way = !ax[0].ok || (ax[1].ok && ax[1].hi - ax[1].lo >= ax[0].hi - ax[0].lo) ? 1 : 0;
    for (int a = 1; a >= 0; a--) {
        Axis& x = ax[a];
        if (!x.ok) continue;
        if (!k.held[a]) {
            if (k.still < 4 || k.refused[a]) continue;
            const float al = bef(vm_base + x.align), v = x.clamp(x.at(al, x.idx)), pos = bef(vm_base + x.pos);
            if (fabsf(v - pos) > 2.f) {
                k.refused[a] = true;
                if (dbg) fprintf(stderr, "[mouse-ptr] list %08X axis %d stands at %.1f, expected %.1f (window %.0f item %.0f step %.0f index %d align %.2f): left alone\n", k.w, a, pos, v, x.window, x.item, x.step, x.idx, al);
                continue;
            }
            k.held[a] = true; k.orig[a] = al; k.put[a] = al; k.v[a] = pos;
            if (dbg) fprintf(stderr, "[mouse-ptr] list %08X axis %d held at %.1f of %.0f to %.0f (window %.0f item %.0f step %.0f)\n", k.w, a, pos, x.lo, x.hi, x.window, x.item, x.step);
        }
        can = true;
        if (hnotches && *hnotches && a == 0 && scroll_v2()) {
            const float v = x.clamp(k.v[0] + (float)*hnotches * x.step);
            if (fabsf(v - k.v[0]) > 0.5f) {
                k.v[0] = v; k.wheeled = true; k.still = 0; *hnotches = 0;
                if (dbg) fprintf(stderr, "[mouse-ptr] list %08X axis 0 hwheel: to %.0f\n", k.w, v);
            }
        }
        if (*notches && a == way) {
            const float v = x.clamp(k.v[a] + (float)*notches * x.step);
            if (fabsf(v - k.v[a]) > 0.5f) {
                k.v[a] = v; k.wheeled = true; k.still = 0; *notches = 0;
                if (dbg) fprintf(stderr, "[mouse-ptr] list %08X axis %d wheel: to %.0f\n", k.w, a, v);
            }
        }
        const float al = (k.v[a] + x.step * (float)x.idx) / (x.window - x.item);
        if (al != k.put[a]) { k.put[a] = al; wbef(vm_base + x.align, al); }
    }
    return can;
}

void photo_look(ppu_context* ctx, uint64_t toc, uint64_t sp, uint32_t rc);   /* gt5p_mouse_photo.inc */

void rc_render_hook(ppu_context* ctx)
{
    const uint32_t rc = (uint32_t)ctx->gpr[3];
    const uint64_t saved_toc = ctx->gpr[2];
    const uint64_t saved_sp  = ctx->gpr[1];

    note_drawn(rc);
    if (s_view_drop.exchange(false, std::memory_order_relaxed)) views_restore();

    /* Hand follow_cursor back to GT5 immediately on the UI thread if any
     * physical controller/keyboard button is pressed, eliminating the 16 ms
     * poll race where the first D-pad press was eaten while follow_cursor=0. */
    if (s_nat_active.load(std::memory_order_relaxed) && (g_pad_menu_buttons & 0xFFFFu)) {
        if (rc && is_rc(rc)) {
            vm_base[rc + O(0x328)] = 1;
            vm_base[rc + O(0x329)] = 1;
        }
        s_nat_active.store(false, std::memory_order_relaxed);
        views_restore();
    }

    /* The mouse's place as of now, and the title's own arrow left out while the
     * Windows cursor is the arrow. */
    static const uint32_t kArrows[3] = {0x2F0, 0x2F4, 0x2F8};   /* a widget's own, the usual, the waiting one */
    uint32_t arrow[3] = {};
    bool hid = false;
    if (s_nat_active.load(std::memory_order_relaxed) && rc && rc == s_nat_rc.load(std::memory_order_relaxed) && is_rc(rc)) {
        uint8_t* p = vm_base + rc;
        POINT sp, cp;
        float x, y, sc;
        bool in;
        HWND game = s_nat_game.load(std::memory_order_relaxed);
        if (hw_cursor() && s_nat_live.load(std::memory_order_relaxed) && !s_nat_script.load(std::memory_order_relaxed) && game &&
            GetCursorPos(&sp) && ui_cursor(game, sp, &x, &y, &sc, &cp, &in) && in) {
            wbef(p + O(0x31C), x); wbef(p + O(0x320), y);
            wbef(p + O(0x1DC), x); wbef(p + O(0x1E8), y);
            s_nat_ux.store(x, std::memory_order_relaxed);
            s_nat_uy.store(y, std::memory_order_relaxed);
        }
        if (hw_cursor()) {
            for (int i = 0; i < 3; i++) { arrow[i] = be32(p + kArrows[i]); wbe32(p + kArrows[i], 0); }
            hid = true;
        }
    }

    const int vr_hud_marked = gt5p_vr_hud_begin();
    call_ppu_sync(s_lb.orig_render, ctx);
    if (vr_hud_marked) gt5p_vr_hud_end();

    if (hid) {
        uint8_t* p = vm_base + rc;
        for (int i = 0; i < 3; i++) if (arrow[i] && !be32(p + kArrows[i])) wbe32(p + kArrows[i], arrow[i]);
    }
    if (rc && is_rc(rc)) photo_look(ctx, saved_toc, saved_sp, rc);
    if (rc != s_nat_rc.load(std::memory_order_relaxed)) return;
    if (!s_lb.ready || !s_nat_active.load(std::memory_order_relaxed)) return;
    GuestCalls g(ctx, saved_toc, saved_sp);
    const int dbg = s_nat_dbg.load(std::memory_order_relaxed);
    uint32_t hover_w = readable(rc + 0x1A8, 4) ? be32(vm_base + rc + 0x1A8) : 0;
    const uint32_t focus_w = be32(vm_base + rc + 0x1B4);
    if (keep_focus() && s_vw.closing) {
        /* Between two pages: as with a controller until the next one has chosen its item. */
        static ULONGLONG since = 0;
        static uint32_t last = 0;
        static bool bare = false, lost = false;
        const bool none = !alive(focus_w) || closing(focus_w), live = s_nat_live.load(std::memory_order_relaxed);
        const ULONGLONG now = GetTickCount64();
        if (!none) { since = 0; last = focus_w; bare = live && !hover_w; }
        else if (!since) { since = now; lost = bare; }
        /* The title works its pages on another thread. It can look just as this picture ends
         * with nothing under the cursor, before the item in focus is put back below. */
        if (none && !focus_w && lost && alive(last) && !closing(last) &&
            now - s_nat_pressed.load(std::memory_order_relaxed) > (now - since < 2500 ? 1000u : 0u)) {
            if (dbg) fprintf(stderr, "[mouse-ptr] %llu the focus went to nothing: back to %08X\n", now, last);
            g.call(s_lb.fn_set_hovered, rc, last);
            s_nat_free_until.store(now + 200, std::memory_order_relaxed);
            vm_base[rc + O(0x328)] = 0;
            vm_base[rc + O(0x329)] = 0;
            s_nat_wheel_notches.store(0, std::memory_order_relaxed);
            s_nat_hwheel_notches.store(0, std::memory_order_relaxed);
            return;
        }
        const bool busy = none && now - since < 2500;
        if (busy != s_nat_busy.exchange(busy, std::memory_order_relaxed) && dbg)
            fprintf(stderr, "[mouse-ptr] %llu %s (focus %08X)\n", now, busy ? "waiting for the next page" : "the page is ready", focus_w);
        if (busy) {
            vm_base[rc + O(0x328)] = 1;
            vm_base[rc + O(0x329)] = 1;
            if (hover_w && hover_w != focus_w) g.call(s_lb.fn_set_hovered, rc, focus_w);
            s_nat_over.store(0, std::memory_order_relaxed);
            s_nat_hot.store(false, std::memory_order_relaxed);
            s_nat_lb_item.store(0, std::memory_order_relaxed);
            s_nat_lb_idx.store(-1, std::memory_order_relaxed);
            s_nat_click_snap.store(false, std::memory_order_relaxed);
            s_nat_wheel_notches.store(0, std::memory_order_relaxed);
            s_nat_hwheel_notches.store(0, std::memory_order_relaxed);
            return;
        }
        /* The closing page, or the page behind a dialog. */
        if (hover_w && !none && hover_w != focus_w && (closing(hover_w) || top_of(hover_w) != top_of(focus_w))) {
            if (dbg) {
                static uint32_t said = 0;
                if (said != hover_w) fprintf(stderr, "[mouse-ptr] %08X is on a page that is closing or behind this one\n", hover_w);
                said = hover_w;
            }
            g.call(s_lb.fn_set_hovered, rc, focus_w);
            hover_w = 0;
        }
    }
    const uint32_t over_w = hover_w;
    const bool any_wheel_now = s_nat_wheel_notches.load(std::memory_order_relaxed) != 0 ||
                               (scroll_v2() && s_nat_hwheel_notches.load(std::memory_order_relaxed) != 0);
    if (!hover_w && s_vw.scroll && any_wheel_now) hover_w = focus_kept(rc);
    uint32_t lb = 0, outer = 0, chain[8] = {};
    int depth_n = 0;
    const ContainerHook *ch = nullptr, *outer_ch = nullptr;
    bool hit_was_container = false;
    bool ch_from_focus = false;
    auto find_containers_from = [&](uint32_t start, bool fill_chain) {
        uint32_t walk = start;
        for (int depth = 0; depth < 14 && walk && readable(walk, 0x210); depth++) {
            if (const ContainerHook* c = find_container(be32(vm_base + walk))) {
                if (!ch) {
                    if (depth >= 6 && !s_vw.scroll) break;
                    lb = walk;
                    ch = c;
                    hit_was_container = fill_chain && (depth == 0);
                } else {
                    outer = walk;
                    outer_ch = c;
                    break;
                }
            } else if (fill_chain && !ch && depth_n < 8) chain[depth_n++] = walk;
            walk = be32(vm_base + walk + s_lb.parent_off);
        }
    };
    find_containers_from(hover_w, true);
    s_nat_open_only.store(false, std::memory_order_relaxed);
    /* With follow_cursor on the title does not look what is under the arrow. */
    const bool looked = s_nat_live.load(std::memory_order_relaxed) || !s_vw.scroll;
    if (looked) s_nat_over.store(hit_was_container ? 0 : over_w, std::memory_order_relaxed);
    if (!over_w) if (const uint32_t w = focus_kept(rc)) g.call(s_lb.fn_set_hovered, rc, w);
    if (s_nat_list.exchange(false, std::memory_order_relaxed)) list_widgets(g, rc);
    const bool on_slider = drive_slider(g, rc);
    const bool clip_used = !on_slider && drive_clips(g, rc, s_nat_live.load(std::memory_order_relaxed));
    if (on_slider) {
        s_nat_hot.store(s_op_up.load(std::memory_order_relaxed) ? s_op_over.load(std::memory_order_relaxed)
                                                                : s_sl_over.load(std::memory_order_relaxed), std::memory_order_relaxed);
        s_nat_lb_item.store(0, std::memory_order_relaxed);
        s_nat_lb_idx.store(-1, std::memory_order_relaxed);
        s_nat_click_snap.store(false, std::memory_order_relaxed);
        s_nat_hwheel_notches.store(0, std::memory_order_relaxed);
        return;
    }
    /* GT5P_MOUSE_SCROLL_V2: if the cursor is over a label/panel outside any hooked
     * container, try routing wheel events to the focused widget's container before
     * falling back to a brief D-pad tap. */
    if (!ch && !clip_used && scroll_v2() &&
        (s_nat_wheel_notches.load(std::memory_order_relaxed) != 0 ||
         s_nat_hwheel_notches.load(std::memory_order_relaxed) != 0)) {
        const uint32_t fw = focus_kept(rc);
        if (fw && fw != hover_w) {
            find_containers_from(fw, false);
            if (ch) ch_from_focus = true;
        }
    }
    if (!ch) {
        if (looked) s_nat_hot.store(over_w != 0, std::memory_order_relaxed);
        s_nat_lb_item.store(0, std::memory_order_relaxed);
        s_nat_lb_idx.store(-1, std::memory_order_relaxed);
        s_nat_click_snap.store(false, std::memory_order_relaxed);
        const int vwn = s_nat_wheel_notches.exchange(0, std::memory_order_relaxed);
        const int hwn = s_nat_hwheel_notches.exchange(0, std::memory_order_relaxed);
        if (!clip_used && scroll_v2() && (hwn != 0 || vwn != 0)) {
            const uint32_t dpad = hwn != 0 ? (hwn > 0 ? kLeft : kRight) : (vwn > 0 ? kUp : kDown);
            s_nat_wheel_dpad.store(dpad, std::memory_order_relaxed);
            if (dbg) fprintf(stderr, "[mouse-ptr] non-container wheel fallback -> dpad 0x%X (v=%d h=%d)\n", dpad, vwn, hwn);
        }
        return;
    }

    const float ux = s_nat_ux.load(std::memory_order_relaxed);
    const float uy = s_nat_uy.load(std::memory_order_relaxed);
    auto count_of = [&](const ContainerHook* c, uint32_t w) {
        const int k = (int)(int32_t)g.call(c->fn_count, w);
        return k < 0 ? 0 : k > 2048 ? 2048 : k;
    };
    const int n = count_of(ch, lb);
    auto item_at = [&](int i) -> uint32_t {
        const uint32_t slot = g.call(ch->fn_slot, lb, (uint64_t)(int64_t)i);
        return slot && readable(slot + 0x0C, 4) ? be32(vm_base + slot + 0x0C) : 0;
    };

    uint32_t hit_item = 0;
    int hit_idx = -1;
    Rect hit_rect{};
    /* The item the title found under the arrow, else (a list whose items take no focus) by
     * place. A grid's gaps hold nothing, and rows out of sight keep their old places. */
    const bool by_place = !s_vw.scroll || (hit_was_container && ch->vtable != s_vw.grid.vt);
    for (int i = 0; !ch_from_focus && over_w && i < n; i++) {
        const uint32_t item = item_at(i);
        if (!item) continue;
        bool hit = false;
        for (int k = 0; k < depth_n && !hit; k++) hit = chain[k] == item;
        const Rect r = hit || by_place ? g.rect(item) : Rect{};
        if (hit || (by_place && in_rect(r, ux, uy))) {
            hit_item = item;
            hit_idx = i;
            hit_rect = r;
            break;
        }
    }

    if (ch_from_focus) {
        if (looked) s_nat_hot.store(over_w != 0, std::memory_order_relaxed);
        s_nat_lb_item.store(0, std::memory_order_relaxed);
        s_nat_lb_idx.store(-1, std::memory_order_relaxed);
    } else {
        if (looked) s_nat_hot.store(over_w && (!hit_was_container || hit_item != 0), std::memory_order_relaxed);
        s_nat_lb_item.store(hit_item, std::memory_order_relaxed);
        s_nat_lb_idx.store(hit_idx, std::memory_order_relaxed);
    }
    static uint32_t last_move_gen = 0, last_box = 0;
    static int hover_select = -1;
    if (hover_select < 0) hover_select = env_int("GT5P_MOUSE_HOVER_SELECT", 1) != 0;
    const uint32_t mgen = s_nat_move_gen.load(std::memory_order_relaxed);
    int wnotches = s_nat_wheel_notches.exchange(0, std::memory_order_relaxed);
    int hwnotches = s_nat_hwheel_notches.exchange(0, std::memory_order_relaxed);
    const bool click_snap = !ch_from_focus && s_nat_click_snap.exchange(false, std::memory_order_relaxed);
    const bool hover_scroll = s_nat_hover_scroll.load(std::memory_order_relaxed);
    if (readable(lb + ch->idx_off, 4) && n > 0) {
        const int cur = (int)be32(vm_base + lb + ch->idx_off);
        View* view = view_of(lb);
        const bool sections = accordion(lb);
        const bool scrolls = view && view_keep(g, *view, n, cur, &wnotches, &hwnotches, dbg != 0);
        const bool moving = view && view->still < 4;
        if (outer && (wnotches || hwnotches) && s_vw.scroll) {
            /* This list has no further to go: the one around it. */
            const int on = count_of(outer_ch, outer), oc = (int)be32(vm_base + outer + outer_ch->idx_off);
            View* ov = view_of(outer);
            if (ov) view_keep(g, *ov, on, oc, &wnotches, &hwnotches, dbg != 0);
            const int eff_outer = wnotches ? wnotches : hwnotches;
            const int to = accordion(outer) ? oc - (eff_outer > 0 ? 1 : -1) : oc - eff_outer;
            if (eff_outer && (accordion(outer) || (!scrolls && (n < 2 || (eff_outer > 0 ? cur == 0 : cur == n - 1)))) && to >= 0 && to < on) {
                if (dbg) fprintf(stderr, "[mouse-ptr] box %08X wheel: idx %d -> %d of %d (around %08X)\n", outer, oc, to, on, lb);
                g.call(outer_ch->fn_setidx, outer, (uint64_t)(int64_t)to);
                wnotches = 0; hwnotches = 0;
            }
        }
        if (scrolls) { wnotches = 0; hwnotches = 0; }              /* at its end */
        Strip& strip = strip_of(lb);
        if (!ch_from_focus && hover_select && strip.frames > 0) {   /* did the item just chosen stay where it was? */
            strip.frames--;
            const uint32_t item = strip.idx < n ? item_at(strip.idx) : 0;
            const Rect box = g.rect(lb), r = item ? g.rect(item) : Rect{};
            if (item && rect_valid(r) && !strip.scrolls && fabsf(r.x0 - box.x0 - strip.x) + fabsf(r.y0 - box.y0 - strip.y) > 8.f) {
                strip.scrolls = true;
                if (dbg) fprintf(stderr, "[mouse-ptr] box %08X scrolls: left to the wheel\n", lb);
            }
        }
        if (scrolls) { strip.scrolls = false; strip.looked = true; strip.frames = 0; }
        if (!ch_from_focus && hover_select && !strip.looked && hit_idx >= 0) {
            strip.looked = true;
            for (int i : {0, n - 1}) {
                const uint32_t item = item_at(i);
                const Rect r = item ? g.rect(item) : Rect{};
                if (!item || (rect_valid(r) && (r.x1 < 8.f || r.y1 < 8.f || r.x0 > 1912.f || r.y0 > 1072.f))) strip.scrolls = true;
            }
            if (dbg && strip.scrolls) fprintf(stderr, "[mouse-ptr] box %08X goes on beside the screen: left to the wheel\n", lb);
        }
        int target = cur;
        const char* why = nullptr;
        const int step_notches = wnotches != 0 ? wnotches : (scroll_v2() ? hwnotches : 0);
        if (step_notches != 0) {
            const bool wraps = scroll_v2() && ch->vtable == s_vw.list.vt &&
                               (be32(vm_base + lb + s_vw.list.flags + 4) & 0x20000000u) != 0;
            if (wraps && n > 0) {
                target = ((cur - step_notches) % n + n) % n;
            } else {
                target = cur - step_notches;
                target = target < 0 ? 0 : target >= n ? n - 1 : target;
            }
            why = hwnotches && !wnotches ? "hwheel" : "wheel";
        } else if (click_snap && hit_idx >= 0) {
            target = hit_idx;
            why = "click";
        } else if (sections || moving || ch_from_focus) {
            /* a section opens with a click; a list on the move waits */
        } else if (hit_idx >= 0 && (mgen != last_move_gen || lb != last_box || (view && view->wheeled)) && (hover_scroll || (hover_select && !strip.scrolls))) {
            target = hit_idx;
            why = "hover";
            if (target != cur && !hover_scroll) {
                const Rect box = g.rect(lb);
                strip.idx = hit_idx; strip.x = hit_rect.x0 - box.x0; strip.y = hit_rect.y0 - box.y0; strip.frames = 20;
            }
        }
        if (why) { last_move_gen = mgen; last_box = lb; }
        if (why && target != cur) {
            if (dbg) fprintf(stderr, "[mouse-ptr] box %08X(vt=%08X) %s: idx %d -> %d of %d (at %.0f,%.0f)\n", lb, ch->vtable, why, cur, target, n, ux, uy);
            g.call(ch->fn_setidx, lb, (uint64_t)(int64_t)target);
            if (scrolls) { int none = 0, hnone = 0; view_keep(g, *view, n, (int)be32(vm_base + lb + ch->idx_off), &none, &hnone, false); }
        }
        if (view && !moving) view->wheeled = false;
        if (!ch_from_focus && sections && hit_idx >= 0 && hit_idx != target) {
            /* the open section keeps the focus */
            s_nat_open_only.store(true, std::memory_order_relaxed);
            if (looked) s_nat_over.store(hit_item, std::memory_order_relaxed);
            if (const uint32_t w = focus_kept(rc)) { g.call(s_lb.fn_set_hovered, rc, w); return; }
        }
    }
    if (!ch_from_focus && hit_was_container) {
        if (looked) s_nat_over.store(hit_item, std::memory_order_relaxed);
        const uint32_t w = hit_item ? hit_item : focus_kept(rc);
        g.call(s_lb.fn_set_hovered, rc, w);
    }
}

uint32_t s_mouse_inject = 0;

void set_inject(uint32_t bits)
{
    if (bits & (kCross | kCircle)) s_nat_pressed.store(GetTickCount64(), std::memory_order_relaxed);
    /* Only clear bits this module injected, never F1's race-pause Start pulse. */
    g_pad_inject_buttons = (g_pad_inject_buttons & ~s_mouse_inject) | bits;
    s_mouse_inject = bits;
}

void give_back(bool snap)
{
    if (s_p.freed && is_rc(s_p.freed)) {
        uint8_t* p = vm_base + s_p.freed;
        p[O(0x328)] = 1;
        p[O(0x329)] = 1;
        if (snap) {
            const Rect r = rc_rect(s_p.freed);
            if (rect_valid(r)) {
                const float rx = bef(p + O(0x310)), ry = bef(p + O(0x314));
                wbef(p + O(0x31C), r.x0 + (r.x1 - r.x0) * (rx >= 0.f && rx <= 1.f ? rx : 0.5f));
                wbef(p + O(0x320), r.y0 + (r.y1 - r.y0) * (ry >= 0.f && ry <= 1.f ? ry : 0.5f));
                p[O(0x32A)] = 1;
            }
        }
    }
    clips_give_back();
    s_view_drop.store(true, std::memory_order_relaxed);
    s_nat_busy.store(false, std::memory_order_relaxed);
    s_nat_free_until.store(0, std::memory_order_relaxed);
    s_p.freed = 0;
    s_p.mouse = false;
    s_nat_active.store(false, std::memory_order_relaxed);
    s_nat_hover_w.store(0, std::memory_order_relaxed);
    s_nat_lb_item.store(0, std::memory_order_relaxed);
    s_nat_lb_idx.store(-1, std::memory_order_relaxed);
    s_nat_click_snap.store(false, std::memory_order_relaxed);
    s_nat_wheel_notches.store(0, std::memory_order_relaxed);
    s_nat_hwheel_notches.store(0, std::memory_order_relaxed);
    s_nat_wheel_dpad.store(0, std::memory_order_relaxed);
    s_sl_popup.store(false, std::memory_order_relaxed);
    s_op_up.store(false, std::memory_order_relaxed);
    s_sl_over.store(false, std::memory_order_relaxed);
    s_sl_drag.store(false, std::memory_order_relaxed);
    s_p.post_click_hold = false;
    s_p.pending_lb_click = false;
    if (s_p.tap || s_p.wake_tap_until) set_inject(0);
    s_p.tap = 0;
    s_p.wake_tap_until = 0;
    s_p.returning = false;
    s_p.click_until = 0;
    /* GT5P_MOUSE_CLEAR_PENDING (1, default; =0 old): discard delayed click/back
     * timers on hand-back (race start, F1 open, focus loss, pad takeover) so a
     * stale timer cannot fire a phantom Cross/Circle when returning to menus. */
    static int clear_pending = -1;
    if (clear_pending < 0) clear_pending = env_int("GT5P_MOUSE_CLEAR_PENDING", 1) != 0;
    if (clear_pending) {
        s_p.click_at = 0;
        s_p.back_at = 0;
        s_p.back_until = 0;
    }
}

/* Which way the focus should move for the cursor: 0 inside (or within the
 * hysteresis band), else the axis the cursor is furthest out on. */
int want_dir(const Rect& r, float x, float y, float band)
{
    const float dx = x < r.x0 - band ? x - r.x0 : x > r.x1 + band ? x - r.x1 : 0.f;
    const float dy = y < r.y0 - band ? y - r.y0 : y > r.y1 + band ? y - r.y1 : 0.f;
    if (dx == 0.f && dy == 0.f) return 0;
    if (fabsf(dx) >= fabsf(dy)) return dx > 0 ? 1 : -1;
    return dy > 0 ? 2 : -2;
}

float rect_dist(const Rect& r, float x, float y)
{
    const float dx = x < r.x0 ? r.x0 - x : x > r.x1 ? x - r.x1 : 0.f;
    const float dy = y < r.y0 ? r.y0 - y : y > r.y1 ? y - r.y1 : 0.f;
    return sqrtf(dx * dx + dy * dy);
}

/* The direction on one axis (1 x, 2 y), 0 if inside the band on it. */
int want_dir_axis(const Rect& r, float x, float y, float band, int axis)
{
    if (axis == 1) return x < r.x0 - band ? -1 : x > r.x1 + band ? 1 : 0;
    return y < r.y0 - band ? -2 : y > r.y1 + band ? 2 : 0;
}

unsigned dir_bit(int d) { return d == 1 ? 1u : d == -1 ? 2u : d == 2 ? 4u : 8u; }

uint32_t dir_button(int d)
{
    return d == 1 ? kRight : d == -1 ? kLeft : d == 2 ? kDown : kUp;
}

/* The cursor over the game. While the mouse owns the title's arrow either the
 * Windows cursor is blank and the title draws its arrow, as fast as the menu
 * runs (GT5P_MOUSE_HW_CURSOR=0), or (1, default) the title's arrow is left out
 * and the Windows cursor is an arrow in the same style, drawn here: Windows
 * moves it with the screen's refresh rate and without the picture's delay.
 * GT5P_MOUSE_HIDE_CURSOR=0 keeps the plain Windows arrow. */
enum CursorKind { CUR_WINDOWS, CUR_BLANK, CUR_ARROW, CUR_GLOW };

struct P2 { float x, y; };
float seg_dist(P2 p, P2 a, P2 b)
{
    const float vx = b.x - a.x, vy = b.y - a.y, wx = p.x - a.x, wy = p.y - a.y;
    const float l = vx * vx + vy * vy;
    float t = l > 0.f ? (wx * vx + wy * vy) / l : 0.f;
    t = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
    const float dx = wx - t * vx, dy = wy - t * vy;
    return sqrtf(dx * dx + dy * dy);
}
bool in_poly(P2 p, const P2* v, int n)
{
    bool in = false;
    for (int i = 0, j = n - 1; i < n; j = i++)
        if ((v[i].y > p.y) != (v[j].y > p.y) && p.x < (v[j].x - v[i].x) * (p.y - v[i].y) / (v[j].y - v[i].y) + v[i].x) in = !in;
    return in;
}

/* A metal arrowhead leaning left, its tip the hot spot; scale 1 = 1080 lines. */
HCURSOR make_arrow(float scale, bool glow)
{
    const float lean = -0.40f, c = cosf(lean), sn = sinf(lean);
    auto at = [&](float x, float y) { return P2{x * c - y * sn, x * sn + y * c}; };
    const P2 tip = at(0, 0), left = at(-13.5f, 38.5f), right = at(13.5f, 38.5f), ridge = at(0, 27.5f), notch = at(0, 32.5f);
    const P2 outline[4] = {tip, right, notch, left};
    const P2 fl[3] = {tip, left, ridge}, fr[3] = {tip, ridge, right}, bl[3] = {ridge, left, notch}, br[3] = {ridge, notch, right};
    const float ox = 10.f, oy = 10.f;     /* room for the glow around the tip */
    const int W = (int)ceilf(52.f * scale), H = (int)ceilf(62.f * scale);
    BITMAPV5HEADER bh{};
    bh.bV5Size = sizeof bh; bh.bV5Width = W; bh.bV5Height = -H; bh.bV5Planes = 1; bh.bV5BitCount = 32;
    bh.bV5Compression = BI_BITFIELDS; bh.bV5RedMask = 0xFF0000; bh.bV5GreenMask = 0xFF00; bh.bV5BlueMask = 0xFF; bh.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    HDC dc = GetDC(nullptr);
    HBITMAP col = CreateDIBSection(dc, (BITMAPINFO*)&bh, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!col || !bits) return nullptr;
    uint32_t* px = (uint32_t*)bits;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float R = 0, G = 0, B = 0, A = 0;     /* premultiplied sums */
            for (int k = 0; k < 16; k++) {
                const P2 q{((float)x + ((float)(k & 3) + 0.5f) / 4.f) / scale - ox, ((float)y + ((float)(k >> 2) + 0.5f) / 4.f) / scale - oy};
                float d = 1e9f;
                for (int e = 0; e < 4; e++) d = fminf(d, seg_dist(q, outline[e], outline[(e + 1) & 3]));
                const bool in = in_poly(q, outline, 4);
                float r = 0, g = 0, b = 0, a = 0;
                const float down = (q.x * -sn + q.y * c) / 38.5f;      /* 0 tip .. 1 tail */
                if (in) {
                    a = 1.f;
                    float v = 0.2f;
                    if (in_poly(q, fr, 3)) v = 1.0f - 0.35f * down;
                    else if (in_poly(q, fl, 3)) v = 0.05f + 0.14f * down;
                    else if (in_poly(q, bl, 3)) v = 0.60f;
                    else if (in_poly(q, br, 3)) v = 0.10f;
                    if (d < 1.0f) v = 0.55f;                           /* the rim */
                    r = g = v; b = fminf(1.f, v * 1.03f);
                } else if (d < 1.1f) {
                    a = 0.85f;                                         /* a dark edge for light backgrounds */
                } else if (glow) {
                    a = 0.95f * expf(-(d - 1.1f) * (d - 1.1f) / 11.f);
                    r = 0.10f; g = 0.72f; b = 0.95f;
                } else {
                    a = 0.45f * expf(-(d - 1.1f) / 1.6f);
                }
                R += r * a; G += g * a; B += b * a; A += a;
            }
            if (A < 0.05f) { px[y * W + x] = 0; continue; }
            auto u8 = [](float v) { return (uint32_t)(v < 0.f ? 0.f : v > 255.f ? 255.f : v + 0.5f); };
            px[y * W + x] = u8(A / 16.f * 255.f) << 24 | u8(R / A * 255.f) << 16 | u8(G / A * 255.f) << 8 | u8(B / A * 255.f);
        }
    ICONINFO ii{};
    ii.fIcon = FALSE; ii.xHotspot = (DWORD)(ox * scale + 0.5f); ii.yHotspot = (DWORD)(oy * scale + 0.5f);
    ii.hbmMask = CreateBitmap(W, H, 1, 1, nullptr); ii.hbmColor = col;
    HCURSOR cur = (HCURSOR)CreateIconIndirect(&ii);
    DeleteObject(ii.hbmMask);
    DeleteObject(col);
    return cur;
}

bool hw_cursor()
{
    static int on = -1;
    if (on < 0) on = env_int("GT5P_MOUSE_HW_CURSOR", 1) != 0 && env_int("GT5P_MOUSE_HIDE_CURSOR", 1) != 0;
    return on != 0;
}

void cursor_set(HWND game, CursorKind kind)
{
    static int hide = -1;
    static CursorKind shown = CUR_WINDOWS;
    static HCURSOR blank, arrow, ours[2];
    static int ours_h;
    if (hide < 0) hide = env_int("GT5P_MOUSE_HIDE_CURSOR", 1) != 0;
    if (!hide || !game) return;
    if (!blank) {
        BYTE andm[128], xorm[128];
        memset(andm, 0xFF, sizeof andm);
        memset(xorm, 0, sizeof xorm);
        blank = CreateCursor(GetModuleHandleW(nullptr), 0, 0, 32, 32, andm, xorm);
        arrow = LoadCursor(nullptr, IDC_ARROW);
        if (!blank) { hide = 0; return; }
    }
    HCURSOR old[2] = {nullptr, nullptr};
    bool fresh = false;
    if (kind == CUR_ARROW || kind == CUR_GLOW) {
        RECT cr{};
        GetClientRect(game, &cr);
        const int h = cr.bottom - cr.top;
        if (h > 0 && abs(h - ours_h) > ours_h / 50) {
            old[0] = ours[0]; old[1] = ours[1];
            const float scale = fminf(fmaxf((float)h / 1080.f, 0.5f), 4.f);
            ours[0] = make_arrow(scale, false);
            ours[1] = make_arrow(scale, true);
            ours_h = h;
            fresh = true;
        }
        if (!ours[kind == CUR_GLOW]) kind = CUR_BLANK;
    }
    if (kind == shown && !fresh) return;
    SetClassLongPtrW(game, GCLP_HCURSOR, (LONG_PTR)(kind == CUR_WINDOWS ? arrow : kind == CUR_BLANK ? blank : ours[kind == CUR_GLOW]));
    shown = kind;
    /* Windows takes the class cursor at the next WM_SETCURSOR; send one if the
     * cursor is over the game. */
    POINT pt;
    if (GetCursorPos(&pt) && WindowFromPoint(pt) == game)
        SendNotifyMessageW(game, WM_SETCURSOR, (WPARAM)game, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
    for (HCURSOR c : old) if (c) DestroyCursor(c);
}

/* GT5P_MOUSE_TEST: scripted cursor. */
struct TestStep { ULONGLONG t; float x, y; char b; };
std::vector<TestStep> s_test;
ULONGLONG s_test_t0;

void test_parse()
{
    const char* e = getenv("GT5P_MOUSE_TEST");
    if (!e || !*e) return;
    while (*e) {
        TestStep st{};
        char* q;
        st.t = strtoull(e, &q, 10);
        if (*q != ':') break;
        st.x = strtof(q + 1, &q);
        if (*q != ',') break;
        st.y = strtof(q + 1, &q);
        if (*q == ',') { st.b = q[1]; q += 2; }
        s_test.push_back(st);
        while (*q == ';' || *q == ' ') q++;
        e = q;
    }
    fprintf(stderr, "[mouse-ptr] test script: %zu steps\n", s_test.size());
}

/* GT5P_MOUSE_FILE=<path>: the scripted cursor, live. A line written to the file
 * is taken and the file emptied: "x,y" moves (UI pixels), ",L" / ",R" also
 * clicks, ",D" holds the left button and ",U" lets go, ",W<n>" turns the wheel
 * n notches, ",?" lists the widgets under the cursor and in focus, ",K<n>" and ",J<n>"
 * hold and let go of a key in the photo screens (its virtual key code), ",S<n>" and ",T<n>" hold
 * the right stick there at n/127 of its way (0: let go), ",O1" with R1. */
struct Live { bool known = false; float x = 0, y = 0; bool held = false; ULONGLONG l_until = 0, r_until = 0; int wheel = 0; bool keys[256] = {}; int raw_x = 0, raw_y = 0, raw_r1 = 0; };
Live s_live;
const char* live_path() { static const char* p = getenv("GT5P_MOUSE_FILE"); return p && *p ? p : nullptr; }
bool live_on() { return live_path() != nullptr; }
void live_poll(ULONGLONG now)
{
    FILE* f = fopen(live_path(), "rb");
    if (!f) return;
    char b[96];
    const size_t n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    if (!n || !memchr(b, '\n', n)) return;
    b[n] = 0;
    if (FILE* w = fopen(live_path(), "wb")) fclose(w);
    char op = 0; int arg = 0; float x, y;
    const int got = sscanf(b, "%f,%f,%c%d", &x, &y, &op, &arg);
    if (got < 2) return;
    s_live.known = true; s_live.x = x; s_live.y = y;
    if (op == 'L') s_live.l_until = now + 100;
    if (op == 'R') s_live.r_until = now + 100;
    if (op == 'D') s_live.held = true;
    if (op == 'U') s_live.held = false;
    if (op == 'W') s_live.wheel += arg * 120;
    if (op == 'K' || op == 'J') s_live.keys[arg & 255] = op == 'K';
    if (op == 'S') s_live.raw_x = arg;
    if (op == 'T') s_live.raw_y = arg;
    if (op == 'O') s_live.raw_r1 = arg;
    if (op == '?') { s_nat_list.store(true, std::memory_order_relaxed); s_top_list.store(true, std::memory_order_relaxed); }
    fprintf(stderr, "[mouse-ptr] %llu live %s", now, b);
}

/* The scripted cursor at time now; false before the script starts. */
bool test_at(ULONGLONG now, float* x, float* y, bool* lb, bool* rb)
{
    if (!s_test_t0) return false;
    const ULONGLONG t = now - s_test_t0;
    const TestStep* cur = nullptr;
    for (const TestStep& st : s_test) if (st.t <= t) cur = &st;
    if (!cur) return false;
    *x = cur->x; *y = cur->y;
    const bool click = t - cur->t < 100;
    *lb = click && cur->b == 'L';
    *rb = click && cur->b == 'R';
    return true;
}

void log_contexts(ULONGLONG now)
{
    static int log_ms = -1;
    if (log_ms < 0) log_ms = env_int("GT5P_MOUSE_PTR_LOG", 0);
    if (log_ms <= 0) return;
    static ULONGLONG next;
    if (now < next) return;
    next = now + (ULONGLONG)log_ms;
    s_scan.request(now, 2000);
    unsigned g;
    for (uint32_t a : s_scan.get(&g)) {
        if (!is_rc(a)) continue;
        const uint8_t* p = vm_base + a;
        uint32_t hw = be32(p + 0x1A8);
        uint32_t hvt = (hw && readable(hw, 0x144)) ? be32(vm_base + hw) : 0;
        uint32_t hfl = (hw && readable(hw, 0x144)) ? be32(vm_base + hw + 0x140) : 0;
        fprintf(stderr, "[mouse-ptr] %llu rc %08X tgt %.1f,%.1f drawn %.1f,%.1f fol %u%u flags %02X%02X%02X%02X mode %u rect %.1f %.1f %.1f %.1f hover %08X(vt=%08X fl=%08X) cur=%08X/%08X/%08X c2=%u%s\n",
                now, a, bef(p + O(0x31C)), bef(p + O(0x320)), bef(p + O(0x1DC)), bef(p + O(0x1E8)),
                p[O(0x328)], p[O(0x329)], p[O(0x32A)], p[O(0x32B)], p[O(0x32C)], p[O(0x32D)], be32(p + O(0x330)),
                bef(p + O(0x300)), bef(p + O(0x304)), bef(p + O(0x308)), bef(p + O(0x30C)),
                hw, hvt, hfl, be32(p + 0x2F0), be32(p + 0x2F4), be32(p + 0x2F8), p[0xC2],
                a == s_p.rc ? (s_p.mouse ? " <mouse" : " <active") : "");
        static int dump = -1;  /* GT5P_MOUSE_PTR_DUMP=1: raw words for layout work */
        if (dump < 0) dump = env_int("GT5P_MOUSE_PTR_DUMP", 0);
        if (dump) {
            for (uint32_t o = 0x1C0; o < 0x360; o += 0x20) {
                if (o == 0x200) o = 0x2E0;
                fprintf(stderr, "[mouse-ptr]   %08X+%03X", a, o);
                for (uint32_t k = 0; k < 0x20; k += 4) fprintf(stderr, " %08X", be32(p + o + k));
                fprintf(stderr, "\n");
            }
        }
    }
}

#include "gt5p_mouse_photo.inc"

}  // namespace

static volatile LONG s_on = -1;  /* GT5P_MOUSE_POINTER; the settings page switches it live */

/* Called at startup right after ppu_recomp_register() in src/main.cpp. */
void gt5p_mouse_install()
{
    const char* e = getenv("GT5P_MOUSE_LB_HOOKS");
    if (!e || !*e) return;
    unsigned long long a_ren = 0, a_rect = 0, a_sh = 0, p_off = 0;
    const char* semi = strpbrk(e, "/;");
    if (!semi || sscanf(e, "%llx,%llx,%llx,%llx", &a_ren, &a_rect, &a_sh, &p_off) != 4)
        return;
    s_lb.orig_render    = find_ppu_fn(a_ren);
    s_lb.fn_rect        = find_ppu_fn(a_rect);
    s_lb.fn_set_hovered = find_ppu_fn(a_sh);
    s_lb.parent_off     = (uint32_t)p_off;
    if (!s_lb.orig_render || !s_lb.fn_rect || !s_lb.fn_set_hovered || !s_lb.parent_off) return;

    const char* p = semi + 1;
    while (*p && s_lb.num_containers < 8) {
        unsigned long long vt = 0, cnt = 0, slot = 0, seti = 0, off = 0;
        if (sscanf(p, "%llx,%llx,%llx,%llx,%llx", &vt, &cnt, &slot, &seti, &off) == 5) {
            ContainerHook ch;
            ch.vtable    = (uint32_t)vt;
            ch.fn_count  = find_ppu_fn(cnt);
            ch.fn_slot   = find_ppu_fn(slot);
            ch.fn_setidx = find_ppu_fn(seti);
            ch.idx_off   = (uint32_t)off;
            if (ch.vtable && ch.fn_count && ch.fn_slot && ch.fn_setidx && ch.idx_off)
                s_lb.containers[s_lb.num_containers++] = ch;
        }
        const char* next = strpbrk(p, "/;");
        if (!next) break;
        p = next + 1;
    }
    if (const char* sl = getenv("GT5P_MOUSE_SLIDER"); sl && *sl && env_int("GT5P_MOUSE_SLIDERS", 1)) {
        unsigned v[10];
        if (sscanf(sl, "%x,%x,%x,%x,%x,%x,%x,%x,%x,%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]) == 10) {
            s_sl = {v[0], find_ppu_fn(v[1]), find_ppu_fn(v[2]), v[3], v[4], v[5], v[6], v[7], v[8], v[9]};
            if (!s_sl.add || !s_sl.changed) s_sl.vt = 0;
        }
    }
    if (const char* sc = getenv("GT5P_MOUSE_SCALE"); sc && *sc && env_int("GT5P_MOUSE_SLIDERS", 1)) {
        unsigned v[8];
        if (sscanf(sc, "%x,%x,%x,%x,%x,%x,%x,%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 8) {
            s_sc = {v[0], find_ppu_fn(v[1]), v[2], v[3], v[4], v[5], v[6], v[7]};
            if (!s_sc.more) s_sc.vt = 0;
        }
    }
    if (const char* op = getenv("GT5P_MOUSE_OPTIONS"); op && *op && env_int("GT5P_MOUSE_SLIDERS", 1)) {
        unsigned v[8];
        if (sscanf(op, "%x,%x,%x,%x,%x,%x,%x,%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 8) {
            s_op = {v[0], find_ppu_fn(v[1]), find_ppu_fn(v[2]), find_ppu_fn(v[3]), find_ppu_fn(v[4]), v[5], v[6], v[7]};
            if (!s_op.move || !s_op.changed || !s_op.first || !s_op.next) s_op.vt = 0;
        }
    }
    if (const char* cl = getenv("GT5P_MOUSE_CLIP"); cl && *cl && !env_int("GT5P_MOUSE_PAGE_SCROLL", 0)) {
        unsigned v[5];
        if (sscanf(cl, "%x,%x,%x,%x,%x", &v[0], &v[1], &v[2], &v[3], &v[4]) == 5) s_cl = {v[0], v[1], v[2], v[3], v[4]};
    }
    if (const char* vw = getenv("GT5P_MOUSE_VIEW"); vw && *vw) {
        auto &q = s_vw.grid; auto &l = s_vw.list;
        const int got = sscanf(vw, "%x,%x/%x,%x,%x,%x,%x,%x,%x,%x,%x/%x,%x,%x,%x,%x,%x,%x,%x,%x,%x", &s_vw.gate, &s_vw.closing,
                               &q.vt, &q.pos, &q.pad, &q.gap, &q.scale, &q.align, &q.cols, &q.item, &q.flags,
                               &l.vt, &l.pos, &l.upright, &l.pad, &l.gap, &l.scale, &l.rest, &l.align, &l.flags, &l.item);
        if (got < 2) s_vw.closing = 0;
        s_vw.scroll = got == 21 && env_int("GT5P_MOUSE_LIST_VIEW", 1) != 0;
    }
    if (s_lb.num_containers > 0) {
        s_lb.ready = true;
        photo_install();
        ppu_register_function(a_ren, rc_render_hook);
        fprintf(stderr, "[mouse-ptr] native hover hook installed on rc_render 0x%llX (%d container classes)\n",
                a_ren, s_lb.num_containers);
    }
}

/* The settings page (F1 > CONTROLLERS > Mouse pointer in menus). */
extern "C" void gt5p_mouse_set_enabled(int on) { InterlockedExchange(&s_on, on ? 1 : 0); }

/* Live menu visibility from mRenderContextPS3::render: 1 when an interactive UI context
 * (pause bar, starting grid, popup, menu) was drawn within the last 250 ms, 0 when none is up,
 * -1 when the render hook is not installed. */
extern "C" int gt5p_mouse_menu_up(void)
{
    if (!s_lb.ready) return -1;
    return top_rc(GetTickCount64()) != 0 ? 1 : 0;
}

/* What the mouse may do while a race is loaded (GT5P_MOUSE_RACE_MENUS). */
enum RaceMouse { kRaceNone, kRaceMenu, kRaceReplay, kRaceGame };
static RaceMouse race_mouse(ULONGLONG now, int dbg)
{
    const bool menu = top_rc(now) != 0;
    const int drives = gt5p_player_drives();
    static ULONGLONG quiet;             /* no menu and nobody driving since then */
    if (menu || drives != 0) quiet = 0;
    else if (!quiet) quiet = now;
    const RaceMouse m = menu ? kRaceMenu : quiet && now - quiet >= 1500 ? kRaceReplay : drives == 2 ? kRaceGame : kRaceNone;
    static int was = -1;
    if (dbg && was != (int)m) fprintf(stderr, "[mouse-ptr] %llu race: %s (player drives %d)\n", now, m == kRaceMenu ? "a menu" : m == kRaceReplay ? "a replay" : m == kRaceGame ? "the game drives" : "no menu", drives);
    was = m;
    return m;
}

/* Called by the settings page's UI thread about every 16 ms. */
extern "C" void gt5p_mouse_poll(void* game_hwnd, int in_race, int page_up)
{
    if (!vm_base || !rc_vtable()) return;
    const ULONGLONG now = GetTickCount64();
    log_contexts(now);

    static int dbg = -1, legacy = -1, native_hover = -1, idle_follow = -1;
    LONG on = InterlockedCompareExchange(&s_on, -1, -1);
    if (on < 0) {
        on = env_int("GT5P_MOUSE_POINTER", 1) != 0 ? 1 : 0;
        InterlockedCompareExchange(&s_on, on, -1);
    }
    if (dbg < 0) {
        dbg = env_int("GT5P_MOUSE_POINTER_DBG", 0);
        s_nat_dbg.store(dbg, std::memory_order_relaxed);
        s_nat_hover_scroll.store(env_int("GT5P_MOUSE_HOVER_SCROLL", 0) != 0, std::memory_order_relaxed);
        test_parse();
    }
    if (legacy < 0) legacy = env_int("GT5P_MOUSE_LEGACY", 0);
    if (native_hover < 0) native_hover = legacy ? 0 : (env_int("GT5P_MOUSE_NATIVE", s_lb.ready ? 1 : 0) != 0);
    if (idle_follow < 0) idle_follow = env_int("GT5P_MOUSE_IDLE_FOLLOW", 1) != 0;
    if (!on) {
        (void)rsx_d3d12_take_mouse_wheel();
        (void)rsx_d3d12_take_mouse_hwheel();
        if (s_p.mouse) give_back(true);
        photo_leave();
        cursor_set((HWND)game_hwnd, CUR_WINDOWS);
        return;
    }

    HWND game = (HWND)game_hwnd;
    const bool testing = !s_test.empty() || live_on();
    struct CursorSync {
        HWND g; bool ours, skip;
        ~CursorSync()
        {
            if (skip) return;
            cursor_set(g, !s_p.mouse ? CUR_WINDOWS : !ours ? CUR_BLANK : s_nat_hot.load(std::memory_order_relaxed) ? CUR_GLOW : CUR_ARROW);
        }
    } cursor_sync{game, native_hover && hw_cursor(), testing && !env_int("GT5P_MOUSE_TEST_CURSOR", 0)};
    const bool fg = game && (testing || GetForegroundWindow() == game);
    if (CursorKind kind; photo_poll(now, game, fg, testing, page_up || g_pad_input_blocked, dbg, &kind)) {
        if (!cursor_sync.skip) cursor_set(game, kind);
        cursor_sync.skip = true;
        return;
    }
    /* The title's own word for its top menu can end "a race is loaded" while the replay after a race still plays. Until
     * a menu has been on the screen since, it is the race's. */
    static bool loaded;
    if (in_race) loaded = s_lb.ready && env_int("GT5P_MOUSE_RACE_MENUS", 1) != 0;
    else if (loaded && top_rc(now)) loaded = false;
    const RaceMouse race = loaded ? race_mouse(now, dbg) : kRaceNone;
    if (race != kRaceReplay) { s_p.bar_at = s_p.end_at = 0; s_p.told = false; }
    if (!fg || ((in_race || loaded) && race == kRaceNone) || page_up || g_pad_input_blocked) {
        (void)rsx_d3d12_take_mouse_wheel();
        (void)rsx_d3d12_take_mouse_hwheel();
        if (s_p.mouse || s_p.wake_tap_until) give_back(false);
        s_p.last_pos = {-1, -1};
        s_p.lb = s_p.rb = false;
        return;
    }

    /* Cursor in the client area, mapped to the UI's 1920x1080 by height and
     * centred (the menus stay 16:9 in the middle of a 21:9 picture). */
    POINT cp;
    bool inside, lb, rb;
    float ux, uy, scale = 1.f;
    if (testing) {
        if (!s_test_t0) {
            unsigned g;
            for (uint32_t a : s_scan.get(&g)) if (rc_active(a)) { s_test_t0 = now; break; }
            if (!s_test_t0) { s_scan.request(now, 1000); return; }
        }
        if (live_on()) {
            live_poll(now);
            if (!s_live.known) return;
            ux = s_live.x; uy = s_live.y; lb = s_live.held || now < s_live.l_until; rb = now < s_live.r_until;
        } else if (!test_at(now, &ux, &uy, &lb, &rb)) return;
        inside = true;
        cp = {(LONG)ux, (LONG)uy};
    } else {
        POINT sp;
        if (!GetCursorPos(&sp) || !ui_cursor(game, sp, &ux, &uy, &scale, &cp, &inside)) return;
        if (inside && !legacy) {
            HWND under = WindowFromPoint(sp);
            if (under && under != game && !IsChild(game, under)) inside = false;
        }
        if (!inside && !legacy) {
            /* Cursor left the game window: immediately stop steering menus and
             * release any in-flight tap so out-of-window movement never moves
             * the menu highlight. */
            if (s_p.mouse) give_back(false);
            s_p.last_pos = {-1, -1};
            s_p.lb = s_p.rb = false;
            return;
        }
        const bool swap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
        lb = inside && (GetAsyncKeyState(swap ? VK_RBUTTON : VK_LBUTTON) & 0x8000);
        rb = inside && (GetAsyncKeyState(swap ? VK_LBUTTON : VK_RBUTTON) & 0x8000);
    }
    const int move_px = s_p.last_pos.x >= 0 ? (abs(cp.x - s_p.last_pos.x) + abs(cp.y - s_p.last_pos.y)) : 0;
    const bool moved = move_px >= 2;
    const float move_ui = (float)move_px * scale;
    if (!legacy && move_ui > 32.f) s_p.last_fast = now;
    s_p.last_pos = cp;
    const bool l_press = lb && !s_p.lb, r_down = rb && !s_p.rb;
    if (l_press && !legacy && s_vw.scroll && s_p.mouse && !s_nat_live.load(std::memory_order_relaxed) &&
        !s_sl_popup.load(std::memory_order_relaxed) && !s_nat_busy.load(std::memory_order_relaxed)) {
        /* The cursor has been still, or as good as, and the page may be another by now: look first. */
        s_nat_free_until.store(now + 250, std::memory_order_relaxed);
        s_p.post_click_hold = false;
        s_p.click_at = now + 70;
    }
    else if (l_press && !legacy && (moved || now - s_p.last_move < 34)) s_p.click_at = now + 70;
    const bool l_late = s_p.click_at && now >= s_p.click_at;
    const bool l_down = l_late || (l_press && !s_p.click_at);
    if (l_late || r_down) s_p.click_at = 0;
    s_p.lb = lb; s_p.rb = rb;

    /* A controller or keyboard button hands the arrow back to the focus and
     * arms a short pad-priority cooldown so small mouse sensor jitter does not
     * steal focus back while navigating with the D-pad or adjusting sliders. */
    if (g_pad_menu_buttons & 0xFFFFu) {
        s_p.pad_until = now + 400;
        if (s_p.mouse) {
            if (dbg) fprintf(stderr, "[mouse-ptr] %llu pad %05X: back to focus\n", now, g_pad_menu_buttons);
            give_back(true);
        }
        return;
    }

    /* Release any screensaver wake tap once its hold window expires. */
    if (s_p.wake_tap_until && now >= s_p.wake_tap_until) {
        set_inject(0);
        s_p.wake_tap_until = 0;
    }

    /* The context whose pointer is shown. */
    if (const uint32_t top = s_lb.ready ? top_rc(now) : 0) {
        if (top != s_p.rc) {
            if (dbg) fprintf(stderr, "[mouse-ptr] %llu the top context is %08X (was %08X)\n", now, top, s_p.rc);
            const bool had = s_p.mouse;
            if (s_p.freed && s_p.freed != top) give_back(false);
            s_p.mouse = had;
            s_p.rc = top;
        }
    } else if (race != kRaceNone) {    /* only what is drawn now counts here */
        if (s_p.mouse) give_back(false);
        s_p.rc = 0;
    } else if (!rc_usable(s_p.rc)) {   /* usable: the title hides its arrow under a slider's popup */
        uint32_t found = 0;
        unsigned g;
        for (uint32_t a : s_scan.get(&g))
            if (rc_usable(a)) { found = a; break; }
        if (s_p.freed && s_p.freed != found) give_back(false);
        s_p.rc = found;
        if (!found && (inside || s_p.mouse)) s_scan.request(now, 1000);
    } else if (s_p.mouse && moved) {
        s_scan.request(now, 5000);  /* a new screen's context may be shown over this one */
    }
    if (!s_p.rc) {
        /* Top Menu idle screensaver hides the icons and pointer (!rc_active)
         * and only wakes on pad input. Send a harmless brief D-pad Up tap on
         * intentional mouse movement/click to bring the icons back.
         * GT5P_MOUSE_WAKE=0 disables. */
        static int wake_on = -1;
        if (wake_on < 0) wake_on = env_int("GT5P_MOUSE_WAKE", 1) != 0;
        if (race == kRaceGame) {           /* the results and what comes before the start: a click is Cross */
            if (inside && l_down && !s_p.wake_tap_until && now >= s_p.wake_cooldown) {
                set_inject(kCross);
                s_p.wake_tap_until = now + 100;
                s_p.wake_cooldown = now + 500;
                if (dbg) fprintf(stderr, "[mouse-ptr] %llu click while the game drives: Cross\n", now);
            }
            return;
        }
        if (race == kRaceReplay) {
            if (!inside || s_p.wake_tap_until) return;
            if (s_p.end_at && now >= s_p.end_at) {
                s_p.end_at = 0;
                set_inject(kStart);
                s_p.wake_tap_until = now + 100;
                s_p.wake_cooldown = now + 3000;
                if (dbg) fprintf(stderr, "[mouse-ptr] %llu click in a replay without a menu: Start\n", now);
            } else if (now < s_p.wake_cooldown) {
            } else if (l_down || r_down) {
                s_p.end_at = s_p.bar_at && now - s_p.bar_at < 700 ? s_p.bar_at + 700 : now;
            } else if (move_px >= 6 && !s_p.bar_at && now >= s_p.pad_until) {
                s_p.bar_at = now;
                set_inject(kCross);
                s_p.wake_tap_until = now + 100;
                if (dbg) fprintf(stderr, "[mouse-ptr] %llu ask for the replay's bar: Cross\n", now);
            } else if (s_p.bar_at && now - s_p.bar_at > 700 && !s_p.told) {
                s_p.told = true;
                gt5p_key_toast("Click to end the replay");
            } else if (s_p.bar_at && now - s_p.bar_at > 5000) { s_p.bar_at = 0; s_p.told = false; }
            return;
        }
        if (wake_on && s_p.had_rc && inside && !s_p.wake_tap_until && now >= s_p.wake_cooldown &&
            ((move_px >= 6 && now >= s_p.pad_until) || l_down || r_down)) {
            set_inject(kUp);
            s_p.wake_tap_until = now + 50;
            s_p.wake_cooldown = now + 1500;
            if (dbg) fprintf(stderr, "[mouse-ptr] %llu wake screensaver (D-pad Up)\n", now);
        }
        return;
    }
    s_p.had_rc = true;
    uint8_t* p = vm_base + s_p.rc;

    int raw_wheel = rsx_d3d12_take_mouse_wheel() + s_live.wheel;
    int raw_hwheel = rsx_d3d12_take_mouse_hwheel();
    s_live.wheel = 0;
    if (scroll_v2() && raw_wheel != 0 && (GetAsyncKeyState(VK_SHIFT) & 0x8000)) {
        raw_hwheel += raw_wheel;
        raw_wheel = 0;
    }
    static int wheel_rem = 0, hwheel_rem = 0;
    static int wheel_on = -1;
    if (wheel_on < 0) { const char* e = getenv("GT5P_MOUSE_WHEEL"); wheel_on = !(e && e[0] == '0'); }
    if (!inside && !legacy) {
        wheel_rem = 0; hwheel_rem = 0;
        s_nat_wheel_notches.store(0, std::memory_order_relaxed);
        s_nat_hwheel_notches.store(0, std::memory_order_relaxed);
        s_nat_wheel_dpad.store(0, std::memory_order_relaxed);
    }
    const bool was_mouse = s_p.mouse;
    const bool pad_cool = (now < s_p.pad_until) && move_px < 16;
    if (((moved && !pad_cool) && inside) || ((l_down || r_down) && inside) || (wheel_on && (raw_wheel != 0 || raw_hwheel != 0) && inside)) {
        if (!s_p.mouse && dbg) fprintf(stderr, "[mouse-ptr] %llu mouse takes rc %08X\n", now, s_p.rc);
        s_p.mouse = true;
        if (moved && !pad_cool) {
            s_p.last_move = now;
            s_p.taps = 0;
            if (s_p.post_click_hold &&
                (abs(cp.x - s_p.click_pos.x) + abs(cp.y - s_p.click_pos.y)) >= 10) {
                s_p.post_click_hold = false;
            }
            if (s_p.blocked && fabsf(ux - s_p.settle_x) + fabsf(uy - s_p.settle_y) > 24.f) s_p.blocked = 0;
        }
    }
    if (!s_p.mouse) { wheel_rem = 0; hwheel_rem = 0; return; }
    if (wheel_on && native_hover && (raw_wheel != 0 || raw_hwheel != 0)) {
        bool nudged = false;
        if (raw_wheel != 0) {
            wheel_rem += raw_wheel;
            const int notches = wheel_rem / 120;
            if (notches != 0) {
                wheel_rem -= notches * 120;
                s_nat_wheel_notches.fetch_add(notches, std::memory_order_relaxed);
                nudged = true;
            }
        }
        if (raw_hwheel != 0 && scroll_v2()) {
            hwheel_rem += raw_hwheel;
            const int hnotches = hwheel_rem / 120;
            if (hnotches != 0) {
                hwheel_rem -= hnotches * 120;
                s_nat_hwheel_notches.fetch_add(hnotches, std::memory_order_relaxed);
                nudged = true;
            }
        }
        if (nudged && s_vw.scroll) {      /* what comes under the cursor counts */
            s_nat_free_until.store(now + 900, std::memory_order_relaxed);
            s_p.post_click_hold = false;
        }
    }

    /* Native hover mode (GT5P_MOUSE_NATIVE=1, default): clear follow_cursor_x/y
     * (+0x328/+0x329 on 01.04, +0x32C/+0x32D on 02.11) so GT5's own UI render
     * pass hit-tests every widget against (+0x31C/+0x320) and its update pass
     * calls MRootWindow::setFocus(root, hovered_widget) directly with zero
     * D-pad button presses. Controller/keyboard input restores follow_cursor. */
    s_p.freed = s_p.rc;
    s_p.ux = ux; s_p.uy = uy;
    if (native_hover) {
        const uint32_t hover_w_now = s_p.rc == s_nat_rc.load(std::memory_order_relaxed) ? s_nat_over.load(std::memory_order_relaxed) : 0;
        /* Restore follow_cursor_x/y to 1 when the mouse has been still for
         * >= 150 ms over a focused widget, or right after a click (until the
         * mouse moves >= 10 px). Keeping follow_cursor=1 when idle/clicked lets
         * GT5's popups (Pre-Race Tires), sliders (Tuning Downforce), and
         * switching back to the D-pad work 100% natively without needing to
         * exit the menu. GT5P_MOUSE_IDLE_FOLLOW=0 restores always-off. */
        const bool busy = s_nat_busy.load(std::memory_order_relaxed);
        const bool pressing = (s_p.back_at || s_p.tap) &&
                              ((s_vw.closing && keep_focus()) || (scroll_v2() && (s_p.tap & (kUp | kDown | kLeft | kRight))));   /* also while the mouse moves on */
        const bool keep_follow = busy || pressing || s_sl_popup.load(std::memory_order_relaxed) || (idle_follow && now >= s_nat_free_until.load(std::memory_order_relaxed) &&
            (s_p.post_click_hold || ((hover_w_now != 0 || (s_vw.scroll && focus_kept(s_p.rc))) && s_p.last_move && now - s_p.last_move >= 150)));
        /* Blocker 1 fix: when focus is NULL (hovering empty space), GT5's
         * func_0063EC64 falls through to loc_0063ED9C and overrides the arrow
         * (+0x2F4) with the wait/loading cursor (+0x2F8). Clearing +0x2F8
         * keeps the normal arrow while hovering empty space. With the focus
         * kept there is nothing to clear, and the wait cursor stays usable. */
        if (!focus_kept(s_p.rc) && be32(p + 0x2F4) != 0 && be32(p + 0x2F8) != 0) wbe32(p + 0x2F8, 0);
        s_nat_ux.store(ux, std::memory_order_relaxed);
        s_nat_uy.store(uy, std::memory_order_relaxed);
        s_nat_hover_w.store(hover_w_now, std::memory_order_relaxed);
        s_nat_rc.store(s_p.rc, std::memory_order_relaxed);
        s_nat_game.store(game, std::memory_order_relaxed);
        s_nat_script.store(testing, std::memory_order_relaxed);
        s_nat_live.store(!keep_follow, std::memory_order_relaxed);
        if (moved) s_nat_move_gen.fetch_add(1, std::memory_order_relaxed);
        s_nat_active.store(true, std::memory_order_relaxed);
        /* After the hook knows whose context this is: it keeps the focus from now on. */
        p[O(0x328)] = keep_follow ? 1 : 0;
        p[O(0x329)] = keep_follow ? 1 : 0;
        if (!keep_follow && (fabsf(bef(p + O(0x31C)) - ux) > 0.25f || fabsf(bef(p + O(0x320)) - uy) > 0.25f)) {
            wbef(p + O(0x31C), ux); wbef(p + O(0x320), uy);
            wbef(p + O(0x1DC), ux); wbef(p + O(0x1E8), uy);
            p[O(0x32A)] = 1;
        }
    } else if (fabsf(bef(p + O(0x31C)) - ux) > 0.25f || fabsf(bef(p + O(0x320)) - uy) > 0.25f) {
        wbef(p + O(0x31C), ux); wbef(p + O(0x320), uy);
        wbef(p + O(0x1DC), ux); wbef(p + O(0x1E8), uy);
        p[O(0x32A)] = 1;
    }

    Rect r = rc_rect(s_p.rc);
    if (native_hover) {
        if (s_p.pending_lb_click) {
            if (now >= s_p.pending_lb_at) {
                s_p.pending_lb_click = false;
                if (idle_follow) {
                    p[O(0x328)] = 1; p[O(0x329)] = 1;
                    s_p.post_click_hold = true;
                    s_p.click_pos = cp;
                }
                s_p.tap = kCross; s_p.tap_release = now + 100; s_p.tap_settle = now + 160; s_p.tap_from = r;
                set_inject(kCross);
            }
            return;
        }
        if (s_p.tap) {
            if (now < s_p.tap_release) return;
            set_inject(0);
            if (now < s_p.tap_settle) return;
            s_p.tap = 0;
            return;
        }
        if (scroll_v2() && !s_nat_busy.load(std::memory_order_relaxed)) {
            const uint32_t wbtn = s_nat_wheel_dpad.exchange(0, std::memory_order_relaxed);
            if (wbtn) {
                p[O(0x328)] = 1; p[O(0x329)] = 1;
                s_nat_free_until.store(0, std::memory_order_relaxed);
                s_p.tap = wbtn; s_p.tap_release = now + 45; s_p.tap_settle = now + 85; s_p.tap_from = r;
                set_inject(wbtn);
                return;
            }
        }
        /* A click beside an open list closes it, as a right click does. */
        const bool beside = l_down && s_op_up.load(std::memory_order_relaxed) && !s_op_over.load(std::memory_order_relaxed);
        if (s_nat_busy.load(std::memory_order_relaxed)) {      /* nothing to press on yet: a click is lost, back waits */
            if (r_down || s_p.back_at) s_p.back_until = now + 1200;
            s_p.back_at = 0;
            return;
        }
        if (r_down && s_vw.closing && keep_focus() && s_nat_live.load(std::memory_order_relaxed)) {
            /* The title may have looked while nothing was under the cursor. Back pressed with
             * no item in focus goes to the page itself, which has other uses for it. */
            s_nat_free_until.store(0, std::memory_order_relaxed);
            s_p.post_click_hold = true;
            s_p.click_pos = cp;
            s_p.back_at = now + 70;
            return;
        }
        if (s_p.back_at && now < s_p.back_at) return;
        const bool r_late = now < s_p.back_until || s_p.back_at;
        s_p.back_at = 0;
        s_p.back_until = 0;
        if (r_down || r_late || beside) {
            if (idle_follow) {
                p[O(0x328)] = 1; p[O(0x329)] = 1;
                s_p.post_click_hold = true;
                s_p.click_pos = cp;
            }
            s_p.tap = kCircle; s_p.tap_release = now + 100; s_p.tap_settle = now + 160; s_p.tap_from = r;
            set_inject(kCircle);
            if (dbg) fprintf(stderr, "[mouse-ptr] %llu %s: Circle\n", now, beside ? "click beside the list" : "right click");
            return;
        }
        if (l_down && s_sl_over.load(std::memory_order_relaxed)) s_sl_drag.store(true, std::memory_order_relaxed);
        else if (!lb) s_sl_drag.store(false, std::memory_order_relaxed);
        if (s_sl_drag.load(std::memory_order_relaxed)) return;
        if (l_down && !was_mouse && keep_focus()) {   /* the click that takes the pointer: once the item under it is known */
            s_p.click_at = now + 70;
            return;
        }
        if (l_down && was_mouse) {
            const uint32_t hover_w = s_nat_over.load(std::memory_order_relaxed);
            const bool is_box = hover_w && s_lb.ready && readable(hover_w, 4) && find_container(be32(vm_base + hover_w)) != nullptr;
            const uint32_t lb_item = s_nat_lb_item.load(std::memory_order_relaxed);
            const bool ok_click = s_sl_popup.load(std::memory_order_relaxed) || (hover_w != 0 && (!is_box || lb_item != 0));
            if (ok_click) {
                if (lb_item != 0 && s_nat_lb_idx.load(std::memory_order_relaxed) >= 0 &&
                    !s_nat_hover_scroll.load(std::memory_order_relaxed)) {
                    /* Snap listbox focus index to the clicked visible item
                     * on the next UI frame, then press Cross. */
                    s_nat_click_snap.store(true, std::memory_order_relaxed);
                    if (s_nat_open_only.load(std::memory_order_relaxed)) {
                        if (dbg) fprintf(stderr, "[mouse-ptr] %llu opens section %d\n", now, s_nat_lb_idx.load(std::memory_order_relaxed));
                        return;
                    }
                    s_p.pending_lb_click = true;
                    s_p.pending_lb_at = now + 20;
                    if (dbg) fprintf(stderr, "[mouse-ptr] %llu native box click-snap widget %08X (item %08X idx %d)\n",
                                     now, hover_w, lb_item, s_nat_lb_idx.load(std::memory_order_relaxed));
                    return;
                }
                if (idle_follow) {
                    p[O(0x328)] = 1; p[O(0x329)] = 1;
                    s_p.post_click_hold = true;
                    s_p.click_pos = cp;
                }
                s_p.tap = kCross; s_p.tap_release = now + 100; s_p.tap_settle = now + 160; s_p.tap_from = r;
                set_inject(kCross);
                if (dbg) fprintf(stderr, "[mouse-ptr] %llu native click on widget %08X (item %08X) at %.0f,%.0f\n",
                                 now, hover_w, lb_item, ux, uy);
            } else if (dbg) {
                fprintf(stderr, "[mouse-ptr] %llu native click ignored (hover %08X, item %08X at %.0f,%.0f)\n",
                        now, hover_w, lb_item, ux, uy);
            }
        }
        return;
    }

    const ULONGLONG hold_ms = legacy ? 50 : 24;
    const ULONGLONG settle_ms = legacy ? 130 : 90;
    if (r_down) {
        s_p.click_until = 0;
        if (!s_p.tap) {
            s_p.tap = kCircle; s_p.tap_release = now + 60; s_p.tap_settle = now + 140; s_p.tap_from = r; set_inject(kCircle);
            if (dbg) fprintf(stderr, "[mouse-ptr] %llu right click: Circle\n", now);
        }
        return;
    }
    if (l_down) { s_p.click_until = now + 1000; s_p.last_fast = 0; }

    /* A tap in flight: hold, release, then let the focus settle.
     * In fast mode (default), finish a D-pad tap as soon as the focus rect
     * changes after release rather than waiting out the full settle window,
     * and fall through to start the next step in the same poll. */
    if (s_p.tap) {
        if (now < s_p.tap_release) return;
        set_inject(0);
        const bool is_click = (s_p.tap == kCross || s_p.tap == kCircle);
        const Rect r2 = rc_rect(s_p.rc);
        const bool moved_rect = !rect_same(r2, s_p.tap_from);
        if (now < s_p.tap_settle && (legacy || is_click || !moved_rect)) return;
        const uint32_t was = s_p.tap;
        s_p.tap = 0;
        if (was == kCross || was == kCircle) {
            /* The click's own effect stands (Circle often moves the focus to
             * the screen's Exit first): no navigation until the mouse moves on. */
            s_p.blocked = 0xF; s_p.settle_x = ux; s_p.settle_y = uy;
            return;
        }
        if (!moved_rect) {
            s_p.blocked |= s_p.returning ? 0xFu : dir_bit(s_p.last_dir);  /* nothing further that way */
            s_p.returning = false;
            s_p.settle_x = ux; s_p.settle_y = uy;
            if (dbg) fprintf(stderr, "[mouse-ptr] %llu dir %d: no change, settled\n", now, s_p.last_dir);
            return;
        }
        if (s_p.returning) {  /* the step back after passing it: stay */
            s_p.returning = false;
            s_p.blocked = 0xF; s_p.settle_x = ux; s_p.settle_y = uy;
            return;
        }
        /* Passed the cursor on the axis just moved: it is between items, or
         * the item that way lies off its line. Stay on whichever of the two
         * items is nearer it (skip step-back while the cursor is still moving). */
        if (want_dir_axis(r2, ux, uy, 0.f, abs(s_p.last_dir)) == -s_p.last_dir) {
            if (!legacy && now - s_p.last_move < 60) {
                r = r2;
            } else {
                s_p.blocked = 0xF; s_p.settle_x = ux; s_p.settle_y = uy;
                if (rect_dist(s_p.tap_from, ux, uy) < rect_dist(r2, ux, uy)) {
                    s_p.returning = true;
                    s_p.tap = dir_button(-s_p.last_dir);
                    s_p.tap_from = r2;
                    s_p.tap_release = now + hold_ms;
                    s_p.tap_settle = now + settle_ms;
                    set_inject(s_p.tap);
                }
                if (dbg) fprintf(stderr, "[mouse-ptr] %llu dir %d: passed%s, settled\n", now, s_p.last_dir, s_p.returning ? ", back" : "");
                return;
            }
        } else {
            r = r2;
        }
        if (legacy) return;
    }

    if (!rect_valid(r)) {  /* no focus rect known: click is Cross as is */
        if (s_p.click_until) { s_p.click_until = 0; s_p.tap = kCross; s_p.tap_release = now + 60; s_p.tap_settle = now + 140; set_inject(kCross); }
        return;
    }
    const int d = want_dir(r, ux, uy, 24.f);
    if (s_p.click_until) {
        if (now >= s_p.click_until) s_p.click_until = 0;
        else if (d == 0 || s_p.blocked == 0xF || (s_p.blocked & dir_bit(d))) {
            s_p.click_until = 0;
            if (want_dir(r, ux, uy, 48.f) == 0) {
                s_p.tap = kCross; s_p.tap_release = now + 60; s_p.tap_settle = now + 140; s_p.tap_from = r;
                set_inject(kCross);
                if (dbg) fprintf(stderr, "[mouse-ptr] %llu click on %.0f,%.0f-%.0f,%.0f\n", now, r.x0, r.y0, r.x1, r.y1);
            }
            return;
        }
    }
    if (d == 0 || s_p.taps >= 24) return;
    /* While sweeping fast across the screen, let the arrow glide without
     * queuing D-pad steps through intermediate items; begin stepping as soon
     * as the cursor slows down (or the user clicks). */
    if (!legacy && !s_p.click_until && s_p.last_fast && now - s_p.last_fast < 40) return;
    int go = d;
    if (s_p.blocked & dir_bit(go)) {  /* that way is shut: try the other axis */
        go = want_dir_axis(r, ux, uy, 24.f, abs(d) == 1 ? 2 : 1);
        if (!go || (s_p.blocked & dir_bit(go))) return;
    }
    if (now - s_p.last_move > 1500 && !s_p.click_until) return;
    s_p.tap = dir_button(go);
    s_p.last_dir = go;
    s_p.taps++;
    s_p.tap_from = r;
    s_p.tap_release = now + hold_ms;
    s_p.tap_settle = now + settle_ms;
    set_inject(s_p.tap);
    if (dbg) fprintf(stderr, "[mouse-ptr] %llu tap %d for %.0f,%.0f rect %.0f,%.0f-%.0f,%.0f\n", now, go, ux, uy, r.x0, r.y0, r.x1, r.y1);
}
