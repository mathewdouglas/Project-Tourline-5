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
 * Not while the settings page is up, the window is in the background or a
 * race is loaded. The context list comes from a scan of guest memory on a
 * worker thread (GT5P_RC_RANGE, default menu_listbox_range or
 * 0x40000000-0x50000000).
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
#include <thread>
#include <vector>

#include "ppu_context.h"

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_mouse_fn_entry;
extern const gt5p_mouse_fn_entry function_table[];
extern const uint64_t function_table_count;
extern __declspec(thread) void (*g_trampoline_fn)(void*);
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern uint8_t* vm_base;
extern volatile int g_pad_input_blocked;        /* cellPad.c */
extern volatile uint32_t g_pad_menu_buttons;    /* cellPad.c: physical buttons */
extern volatile uint32_t g_pad_inject_buttons;  /* cellPad.c: pressed for the title on port 0 */
int rsx_d3d12_take_mouse_wheel(void);           /* rsx_d3d12_backend.c */
}

namespace {

constexpr uint32_t kUp = 1u << 4, kRight = 1u << 5, kDown = 1u << 6, kLeft = 1u << 7;
constexpr uint32_t kCircle = 1u << 13, kCross = 1u << 14;
constexpr uint32_t kOurs = kUp | kRight | kDown | kLeft | kCircle | kCross;

uint32_t be32(const uint8_t* p) { uint32_t w; memcpy(&w, p, 4); return _byteswap_ulong(w); }
void wbe32(uint8_t* p, uint32_t w) { w = _byteswap_ulong(w); memcpy(p, &w, 4); }
float bef(const uint8_t* p) { uint32_t w = be32(p); float f; memcpy(&f, &w, 4); return f; }
void wbef(uint8_t* p, float f) { uint32_t w; memcpy(&w, &f, 4); w = _byteswap_ulong(w); memcpy(p, &w, 4); }

bool readable(uint32_t a, uint32_t n)
{
    if (!vm_base || (unsigned long long)a + n > 0x100000000ull) return false;
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery(vm_base + a, &mi, sizeof mi)) return false;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    if (!(mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY))) return false;
    return (uint8_t*)mi.BaseAddress + mi.RegionSize >= vm_base + a + n;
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
    while (a < hi) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(vm_base + a, &mi, sizeof mi)) break;
        unsigned long long end = (unsigned long long)((uint8_t*)mi.BaseAddress + mi.RegionSize - vm_base);
        if (end > hi) end = hi;
        if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            const uint32_t* w = (const uint32_t*)(vm_base + a);
            const size_t n = (size_t)((end - a) / 4);
            for (size_t i = 0; i < n; i++)
                if (w[i] == want) out.push_back((uint32_t)(a + i * 4));
        }
        a = end;
    }
    return out;
}

/* Scans on a worker thread: a scan of the heap takes tens of ms and the
 * caller is the settings page's UI thread. */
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

Scanner s_scan;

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
    bool had_rc = false;        /* true once any menu context was active */
    ULONGLONG wake_tap_until = 0;
    ULONGLONG wake_cooldown = 0;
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
std::atomic<int>      s_nat_dbg{0};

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

void rc_render_hook(ppu_context* ctx)
{
    const uint32_t rc = (uint32_t)ctx->gpr[3];
    const uint64_t saved_toc = ctx->gpr[2];
    const uint64_t saved_sp  = ctx->gpr[1];

    /* Hand follow_cursor back to GT5 immediately on the UI thread if any
     * physical controller/keyboard button is pressed, eliminating the 16 ms
     * poll race where the first D-pad press was eaten while follow_cursor=0. */
    if (s_nat_active.load(std::memory_order_relaxed) && (g_pad_menu_buttons & 0xFFFFu)) {
        if (rc && is_rc(rc)) {
            vm_base[rc + O(0x328)] = 1;
            vm_base[rc + O(0x329)] = 1;
        }
        s_nat_active.store(false, std::memory_order_relaxed);
    }

    call_ppu_sync(s_lb.orig_render, ctx);

    if (!s_lb.ready || !s_nat_active.load(std::memory_order_relaxed)) return;
    const uint32_t hover_w = (rc && readable(rc + 0x1A8, 4)) ? be32(vm_base + rc + 0x1A8) : 0;
    uint32_t lb = 0;
    const ContainerHook* ch = nullptr;
    bool hit_was_container = false;
    uint32_t walk = hover_w;
    for (int depth = 0; depth < 6 && walk && readable(walk, s_lb.parent_off + 4); depth++) {
        if (const ContainerHook* c = find_container(be32(vm_base + walk))) {
            lb = walk;
            ch = c;
            hit_was_container = (depth == 0);
            break;
        }
        walk = be32(vm_base + walk + s_lb.parent_off);
    }
    if (!ch) {
        s_nat_lb_item.store(0, std::memory_order_relaxed);
        s_nat_lb_idx.store(-1, std::memory_order_relaxed);
        s_nat_click_snap.store(false, std::memory_order_relaxed);
        s_nat_wheel_notches.store(0, std::memory_order_relaxed);
        return;
    }

    const float ux = s_nat_ux.load(std::memory_order_relaxed);
    const float uy = s_nat_uy.load(std::memory_order_relaxed);

    /* Save caller-volatile PPU state before calling helper methods. */
    uint64_t sgpr[13];
    double sfpr[14];
    for (int i = 0; i < 13; i++) sgpr[i] = ctx->gpr[i];
    for (int i = 0; i < 14; i++) sfpr[i] = ctx->fpr[i];
    const uint64_t slr = ctx->lr, sctr = ctx->ctr;
    const uint32_t scr = ctx->cr;

    const uint32_t rect_ea = (uint32_t)(saved_sp - 0x40);
    const uint64_t work_sp = saved_sp - 0x80;

    ctx->gpr[1] = work_sp;
    ctx->gpr[2] = saved_toc;
    ctx->gpr[3] = lb;
    call_ppu_sync(ch->fn_count, ctx);
    int n = (int)(int32_t)ctx->gpr[3];
    if (n < 0) n = 0;
    if (n > 2048) n = 2048;

    uint32_t hit_item = 0;
    int hit_idx = -1;
    for (int i = 0; i < n; i++) {
        ctx->gpr[1] = work_sp;
        ctx->gpr[2] = saved_toc;
        ctx->gpr[3] = lb;
        ctx->gpr[4] = (uint64_t)(int64_t)i;
        call_ppu_sync(ch->fn_slot, ctx);
        const uint32_t slot = (uint32_t)ctx->gpr[3];
        const uint32_t item = (slot && readable(slot + 0x0C, 4)) ? be32(vm_base + slot + 0x0C) : 0;
        if (!item) continue;

        if (!hit_was_container && item == hover_w) {
            hit_item = item;
            hit_idx = i;
            break;
        }
        ctx->gpr[1] = work_sp;
        ctx->gpr[2] = saved_toc;
        ctx->gpr[3] = rect_ea;
        ctx->gpr[4] = item;
        call_ppu_sync(s_lb.fn_rect, ctx);
        const float x = bef(vm_base + rect_ea + 0);
        const float y = bef(vm_base + rect_ea + 4);
        const float w = bef(vm_base + rect_ea + 8);
        const float h = bef(vm_base + rect_ea + 12);
        if (w > 0.f && h > 0.f && ux >= x && ux < x + w && uy >= y && uy < y + h) {
            hit_item = item;
            hit_idx = i;
            break;
        }
    }

    s_nat_lb_item.store(hit_item, std::memory_order_relaxed);
    s_nat_lb_idx.store(hit_idx, std::memory_order_relaxed);
    static uint32_t last_move_gen = 0, last_box = 0;
    const uint32_t mgen = s_nat_move_gen.load(std::memory_order_relaxed);
    const int wnotches = s_nat_wheel_notches.exchange(0, std::memory_order_relaxed);
    const bool click_snap = s_nat_click_snap.exchange(false, std::memory_order_relaxed);
    const bool hover_scroll = s_nat_hover_scroll.load(std::memory_order_relaxed);
    if (wnotches != 0 && n > 0 && readable(lb + ch->idx_off, 4)) {
        last_move_gen = mgen;
        last_box = lb;
        const int cur = (int)be32(vm_base + lb + ch->idx_off);
        int target = cur - wnotches;
        if (target < 0) target = 0;
        if (target >= n) target = n - 1;
        if (target != cur) {
            if (s_nat_dbg.load(std::memory_order_relaxed))
                fprintf(stderr, "[mouse-ptr] box %08X(vt=%08X) wheel %+d: idx %d -> %d (n=%d)\n",
                        lb, ch->vtable, wnotches, cur, target, n);
            ctx->gpr[1] = work_sp;
            ctx->gpr[2] = saved_toc;
            ctx->gpr[3] = lb;
            ctx->gpr[4] = (uint64_t)(int64_t)target;
            call_ppu_sync(ch->fn_setidx, ctx);
        }
    } else if (click_snap && hit_idx >= 0 && readable(lb + ch->idx_off, 4)) {
        last_move_gen = mgen;
        last_box = lb;
        const int cur = (int)be32(vm_base + lb + ch->idx_off);
        if (hit_idx != cur) {
            if (s_nat_dbg.load(std::memory_order_relaxed))
                fprintf(stderr, "[mouse-ptr] box %08X(vt=%08X) click-snap idx %d -> %d (item %08X at %.0f,%.0f)\n",
                        lb, ch->vtable, cur, hit_idx, hit_item, ux, uy);
            ctx->gpr[1] = work_sp;
            ctx->gpr[2] = saved_toc;
            ctx->gpr[3] = lb;
            ctx->gpr[4] = (uint64_t)(int64_t)hit_idx;
            call_ppu_sync(ch->fn_setidx, ctx);
        }
    } else if (hover_scroll && hit_idx >= 0 && readable(lb + ch->idx_off, 4) && (mgen != last_move_gen || lb != last_box)) {
        last_move_gen = mgen;
        last_box = lb;
        const int cur = (int)be32(vm_base + lb + ch->idx_off);
        if (hit_idx != cur) {
            if (s_nat_dbg.load(std::memory_order_relaxed))
                fprintf(stderr, "[mouse-ptr] box %08X(vt=%08X) hover idx %d -> %d (item %08X at %.0f,%.0f)\n",
                        lb, ch->vtable, cur, hit_idx, hit_item, ux, uy);
            ctx->gpr[1] = work_sp;
            ctx->gpr[2] = saved_toc;
            ctx->gpr[3] = lb;
            ctx->gpr[4] = (uint64_t)(int64_t)hit_idx;
            call_ppu_sync(ch->fn_setidx, ctx);
        }
    }
    if (hit_was_container && s_lb.fn_set_hovered) {
        ctx->gpr[1] = work_sp;
        ctx->gpr[2] = saved_toc;
        ctx->gpr[3] = rc;
        ctx->gpr[4] = hit_item;
        call_ppu_sync(s_lb.fn_set_hovered, ctx);
    }

    for (int i = 0; i < 13; i++) ctx->gpr[i] = sgpr[i];
    for (int i = 0; i < 14; i++) ctx->fpr[i] = sfpr[i];
    ctx->lr = slr; ctx->ctr = sctr; ctx->cr = scr;
}

void set_inject(uint32_t bits)
{
    g_pad_inject_buttons = (g_pad_inject_buttons & ~kOurs) | bits;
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
    s_p.freed = 0;
    s_p.mouse = false;
    s_nat_active.store(false, std::memory_order_relaxed);
    s_nat_hover_w.store(0, std::memory_order_relaxed);
    s_nat_lb_item.store(0, std::memory_order_relaxed);
    s_nat_lb_idx.store(-1, std::memory_order_relaxed);
    s_nat_click_snap.store(false, std::memory_order_relaxed);
    s_nat_wheel_notches.store(0, std::memory_order_relaxed);
    s_p.post_click_hold = false;
    s_p.pending_lb_click = false;
    if (s_p.tap || s_p.wake_tap_until) set_inject(0);
    s_p.tap = 0;
    s_p.wake_tap_until = 0;
    s_p.returning = false;
    s_p.click_until = 0;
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

/* The Windows cursor is hidden over the game while the mouse owns the
 * title's arrow (a blank class cursor; GT5P_MOUSE_HIDE_CURSOR=0 keeps it). */
void cursor_hidden(HWND game, bool hide)
{
    static int on = -1;
    static bool hidden = false;
    static HCURSOR blank, arrow;
    if (on < 0) on = env_int("GT5P_MOUSE_HIDE_CURSOR", 1) != 0;
    if (!on || !game || hide == hidden) return;
    if (!blank) {
        BYTE andm[128], xorm[128];
        memset(andm, 0xFF, sizeof andm);
        memset(xorm, 0, sizeof xorm);
        blank = CreateCursor(GetModuleHandleW(nullptr), 0, 0, 32, 32, andm, xorm);
        arrow = LoadCursor(nullptr, IDC_ARROW);
        if (!blank) { on = 0; return; }
    }
    SetClassLongPtrW(game, GCLP_HCURSOR, (LONG_PTR)(hide ? blank : arrow));
    hidden = hide;
    /* Applied at the next WM_SETCURSOR; nudge one if the cursor is over it. */
    POINT pt;
    if (GetCursorPos(&pt) && WindowFromPoint(pt) == game) SetCursorPos(pt.x, pt.y);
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
    if (s_lb.num_containers > 0) {
        s_lb.ready = true;
        ppu_register_function(a_ren, rc_render_hook);
        fprintf(stderr, "[mouse-ptr] native hover hook installed on rc_render 0x%llX (%d container classes)\n",
                a_ren, s_lb.num_containers);
    }
}

/* The settings page (F1 > CONTROLLERS > Mouse pointer in menus). */
extern "C" void gt5p_mouse_set_enabled(int on) { InterlockedExchange(&s_on, on ? 1 : 0); }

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
        if (s_p.mouse) { give_back(true); cursor_hidden((HWND)game_hwnd, false); }
        return;
    }

    HWND game = (HWND)game_hwnd;
    struct CursorSync { HWND g; ~CursorSync() { if (s_test.empty()) cursor_hidden(g, s_p.mouse); } } cursor_sync{game};
    const bool testing = !s_test.empty();
    const bool fg = game && (testing || GetForegroundWindow() == game);
    if (!fg || in_race || page_up || g_pad_input_blocked) {
        (void)rsx_d3d12_take_mouse_wheel();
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
        if (!test_at(now, &ux, &uy, &lb, &rb)) return;
        inside = true;
        cp = {(LONG)ux, (LONG)uy};
    } else {
        RECT cr;
        POINT sp;
        if (!GetCursorPos(&sp)) return;
        cp = sp;
        if (!ScreenToClient(game, &cp) || !GetClientRect(game, &cr)) return;
        const int W = cr.right - cr.left, H = cr.bottom - cr.top;
        if (W <= 0 || H <= 0) return;
        inside = cp.x >= 0 && cp.y >= 0 && cp.x < W && cp.y < H;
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
        scale = 1080.f / (float)H;
        ux = 960.f + ((float)cp.x - W * 0.5f) * scale;
        uy = (float)cp.y * scale;
        const bool swap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
        lb = inside && (GetAsyncKeyState(swap ? VK_RBUTTON : VK_LBUTTON) & 0x8000);
        rb = inside && (GetAsyncKeyState(swap ? VK_LBUTTON : VK_RBUTTON) & 0x8000);
    }
    const int move_px = s_p.last_pos.x >= 0 ? (abs(cp.x - s_p.last_pos.x) + abs(cp.y - s_p.last_pos.y)) : 0;
    const bool moved = move_px >= 2;
    const float move_ui = (float)move_px * scale;
    if (!legacy && move_ui > 32.f) s_p.last_fast = now;
    s_p.last_pos = cp;
    const bool l_down = lb && !s_p.lb, r_down = rb && !s_p.rb;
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
    if (!rc_active(s_p.rc)) {
        uint32_t found = 0;
        unsigned g;
        for (uint32_t a : s_scan.get(&g))
            if (rc_active(a)) { found = a; break; }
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

    const int raw_wheel = rsx_d3d12_take_mouse_wheel();
    static int wheel_rem = 0;
    static int wheel_on = -1;
    if (wheel_on < 0) { const char* e = getenv("GT5P_MOUSE_WHEEL"); wheel_on = !(e && e[0] == '0'); }
    if (!inside && !legacy) {
        wheel_rem = 0;
        s_nat_wheel_notches.store(0, std::memory_order_relaxed);
    }
    const bool was_mouse = s_p.mouse;
    const bool pad_cool = (now < s_p.pad_until) && move_px < 16;
    if (((moved && !pad_cool) && inside) || ((l_down || r_down) && inside) || (wheel_on && raw_wheel != 0 && inside)) {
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
    if (!s_p.mouse) { wheel_rem = 0; return; }
    if (wheel_on && native_hover && raw_wheel != 0) {
        wheel_rem += raw_wheel;
        const int notches = wheel_rem / 120;
        if (notches != 0) {
            wheel_rem -= notches * 120;
            s_nat_wheel_notches.fetch_add(notches, std::memory_order_relaxed);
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
        const uint32_t hover_w_now = be32(p + 0x1A8);
        /* Restore follow_cursor_x/y to 1 when the mouse has been still for
         * >= 150 ms over a focused widget, or right after a click (until the
         * mouse moves >= 10 px). Keeping follow_cursor=1 when idle/clicked lets
         * GT5's popups (Pre-Race Tires), sliders (Tuning Downforce), and
         * switching back to the D-pad work 100% natively without needing to
         * exit the menu. GT5P_MOUSE_IDLE_FOLLOW=0 restores always-off. */
        const bool keep_follow = idle_follow &&
            (s_p.post_click_hold || (hover_w_now != 0 && s_p.last_move && now - s_p.last_move >= 150));
        p[O(0x328)] = keep_follow ? 1 : 0;
        p[O(0x329)] = keep_follow ? 1 : 0;
        /* Blocker 1 fix: when focus is NULL (hovering empty space), GT5's
         * func_0063EC64 falls through to loc_0063ED9C and overrides the arrow
         * (+0x2F4) with the wait/loading cursor (+0x2F8). Clearing +0x2F8
         * keeps the normal arrow while hovering empty space. */
        if (be32(p + 0x2F4) != 0 && be32(p + 0x2F8) != 0) wbe32(p + 0x2F8, 0);
        s_nat_ux.store(ux, std::memory_order_relaxed);
        s_nat_uy.store(uy, std::memory_order_relaxed);
        s_nat_hover_w.store(hover_w_now, std::memory_order_relaxed);
        if (moved) s_nat_move_gen.fetch_add(1, std::memory_order_relaxed);
        s_nat_active.store(true, std::memory_order_relaxed);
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
        if (r_down) {
            if (idle_follow) {
                p[O(0x328)] = 1; p[O(0x329)] = 1;
                s_p.post_click_hold = true;
                s_p.click_pos = cp;
            }
            s_p.tap = kCircle; s_p.tap_release = now + 100; s_p.tap_settle = now + 160; s_p.tap_from = r;
            set_inject(kCircle);
            if (dbg) fprintf(stderr, "[mouse-ptr] %llu right click: Circle\n", now);
            return;
        }
        if (l_down && was_mouse) {
            const uint32_t hover_w = be32(p + 0x1A8);
            const bool is_box = hover_w && s_lb.ready && readable(hover_w, 4) && find_container(be32(vm_base + hover_w)) != nullptr;
            const uint32_t lb_item = s_nat_lb_item.load(std::memory_order_relaxed);
            const bool ok_click = hover_w != 0 && (!is_box || lb_item != 0);
            if (ok_click) {
                if (lb_item != 0 && s_nat_lb_idx.load(std::memory_order_relaxed) >= 0 &&
                    !s_nat_hover_scroll.load(std::memory_order_relaxed)) {
                    /* Snap listbox focus index to the clicked visible item
                     * on the next UI frame, then press Cross. */
                    s_nat_click_snap.store(true, std::memory_order_relaxed);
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
