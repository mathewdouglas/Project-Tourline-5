/* The car geometry of a finished frame starts while the frame before it is still being drawn.
 *
 * GT5's frame thread builds frame N+1, waits until frame N is drawn, hands N+1 to the RSX and then
 * starts the SPU jobs that make N+1's car geometry (workloads 5 and 4). The drawing of N+1 meets
 * jobs that have only just begun and waits for them, while their lanes had nothing to do during the
 * last part of N. Here the jobs start before that wait. Nothing else moves: the hand-over, the change
 * of buffers and the wait itself stay where they are, so N+2 is still not built before N is drawn.
 *
 * The job list and its counters are kept twice by the game, one half per frame, but the four rings of
 * vertex data are not: each start set them back to the beginning, which is only right once the frame
 * before is drawn. With the early start a frame goes on in each ring where the frame before stopped.
 * The label the RSX writes behind each car says how far a ring is free again, and a job already waits
 * for it. The reset of those labels at the end of each frame's command list is left out for that.
 * Each half also has four labels of its own, while the rings are shared: a frame would not see what the
 * one before still needs. The second half gets the first one's labels.
 *
 * GT5P_EARLY_GEOMETRY=1 turns it on (the default with 10 or more logical CPUs). 0: they start after the wait, as on a PS3.
 * GT5P_EARLY_GEOMETRY_LOG=1: every 5 s how often and how much earlier.
 * GT5P_EARLY_GEOMETRY_CHECK=1: record what the jobs of both workloads write. Every 5 s: how much of
 *   what was written before the frame before was drawn lies where that frame's own jobs wrote (it
 *   must be job memory only, not RSX memory), and which megabytes were written at all.
 *
 * Two functions are hooked (ppu_native_hooks): the wait for the frame before, and the start of the
 * jobs. early_geometry in config/targets.json: the two return addresses of that wait in the frame
 * loop, the return address of the start in the hand-over, and the function that starts them. */
#include "ppu_context.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <vector>

#ifndef GT5P_EARLY_GEOMETRY_ADDRS
#define GT5P_EARLY_GEOMETRY_ADDRS 0
#endif

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_geo_fn_entry;
extern const gt5p_geo_fn_entry function_table[];
extern const uint64_t function_table_count;
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern uint8_t* vm_base;
int gt5p_patches_in_race(void);
int cellSpurs_cur_tid_wid(void);
int gt5p_car_gate_filling(void);       /* gt5p_car_gate.cpp: jobs of the frame started last may still come */
extern void (*g_spu_put_hook)(uint32_t ea, uint32_t size);   /* runtime/spu: every PUT, after the copy */
}

namespace {
enum { WAIT_LR1, WAIT_LR2, HANDOVER_LR, START, LABELS_LR, RINGS_LR, kAddrs };
const uint32_t kAddrList[] = { GT5P_EARLY_GEOMETRY_ADDRS };
const bool kHave = sizeof kAddrList / sizeof kAddrList[0] == kAddrs;
static_assert(kHave || sizeof kAddrList / sizeof kAddrList[0] == 1, "early_geometry: CMakeLists.txt passes another number of addresses");
uint32_t addr(int i) { return kHave ? kAddrList[i] : 0u; }

uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
int env_int(const char* name, int otherwise)
{
    const char* e = getenv(name);
    return e && *e ? atoi(e) : otherwise;
}

/* All of this belongs to the game's frame thread. */
bool s_started, s_inside;
bool s_skipped, s_skipped_before;         /* the label resets left out: of the frame being built, of the one started last */
bool s_one_label; uint32_t s_low;                           /* the lower half: +0x108 is the number of its first label */
uint32_t s_half;                          /* the half the last start set up */
unsigned s_rings, s_behind;
bool on_now(void)
{
    static const bool on = kHave && env_int("GT5P_EARLY_GEOMETRY", 0) != 0;
    return on;
}
LONGLONG s_at;
struct { unsigned frames, early, skipped; double ms; ULONGLONG t0; } s_stat;

void (*start_fn(void))(ppu_context*)
{
    static void (*fn)(ppu_context*);
    static bool looked;
    if (!looked) {
        looked = true;
        for (uint64_t i = 0; i < function_table_count; i++)
            if (function_table[i].addr == addr(START)) fn = function_table[i].func;
        if (!fn) fprintf(stderr, "[early-geometry] 0x%08X is not in the function table: off\n", addr(START));
    }
    return fn;
}
void log_line()
{
    static const bool on = env_int("GT5P_EARLY_GEOMETRY_LOG", 0) != 0;
    if (!on) return;
    const ULONGLONG now = GetTickCount64();
    if (!s_stat.t0) s_stat.t0 = now;
    if (now - s_stat.t0 < 5000) return;
    fprintf(stderr, "[early-geometry] 5 s: %u of %u frames, started %.2f ms earlier on average; %u rings carried on, %u labels behind\n",
            s_stat.early, s_stat.frames, s_stat.skipped ? s_stat.ms / s_stat.skipped : 0.0, s_rings, s_behind);
    s_rings = s_behind = 0;
    memset(&s_stat, 0, sizeof s_stat); s_stat.t0 = now;
}

/* ---- GT5P_EARLY_GEOMETRY_CHECK ---- */
struct Put { uint32_t a, b; };
struct Check {
    SRWLOCK lock = SRWLOCK_INIT;
    void (*next)(uint32_t, uint32_t) = nullptr;
    bool window = false;                  /* started early, the frame before not drawn yet */
    bool starting = false;                /* inside the start: jobs of either frame, counted apart */
    int samples = 0; unsigned long long unsure = 0;
    std::vector<Put> before, now, early;  /* the last frame's, this frame's, and those in the window */
    std::map<uint32_t, unsigned long long> mb;
    std::map<uint32_t, unsigned long long> clash;
    unsigned frames = 0; unsigned long long bytes_early = 0, puts = 0;
    ULONGLONG t0 = 0;
} s_ck;
bool check_on() { static const bool on = env_int("GT5P_EARLY_GEOMETRY_CHECK", 0) != 0; return on; }
void check_put(uint32_t ea, uint32_t size)
{
    if (s_ck.next) s_ck.next(ea, size);
    const int wid = cellSpurs_cur_tid_wid();
    if (!size || (wid != 4 && wid != 5)) return;
    AcquireSRWLockExclusive(&s_ck.lock);
    if (s_ck.starting) { s_ck.unsure++; ReleaseSRWLockExclusive(&s_ck.lock); return; }
    s_ck.now.push_back({ ea, ea + size }); s_ck.puts++;
    if (s_ck.window) { s_ck.early.push_back({ ea, ea + size }); s_ck.bytes_early += size; s_ck.mb[ea >> 20] += size; }
    ReleaseSRWLockExclusive(&s_ck.lock);
}
void check_start()    /* the start begins: it waits until the jobs of the frame before are done */
{
    if (!check_on()) return;
    AcquireSRWLockExclusive(&s_ck.lock);
    if (g_spu_put_hook != check_put) { s_ck.next = g_spu_put_hook; g_spu_put_hook = check_put; }
    s_ck.starting = true;
    ReleaseSRWLockExclusive(&s_ck.lock);
}
void check_started()  /* from here on only jobs of the new frame write */
{
    if (!check_on()) return;
    AcquireSRWLockExclusive(&s_ck.lock);
    s_ck.starting = false;
    s_ck.before.swap(s_ck.now); s_ck.now.clear(); s_ck.early.clear(); s_ck.window = true;
    ReleaseSRWLockExclusive(&s_ck.lock);
}
std::vector<Put> merged(std::vector<Put> v, uint32_t gap)
{
    std::sort(v.begin(), v.end(), [](const Put& x, const Put& y) { return x.a < y.a; });
    std::vector<Put> m;
    for (const Put& p : v) { if (!m.empty() && p.a <= m.back().b + gap) m.back().b = std::max(m.back().b, p.b); else m.push_back(p); }
    return m;
}
void ranges(const char* what, const std::vector<Put>& v)
{
    fprintf(stderr, "[early-geometry] check: sample %d %s:", s_ck.samples, what);
    for (const Put& p : merged(v, 0x8000)) fprintf(stderr, " %08X-%08X", p.a, p.b);
    fprintf(stderr, "\n");
}
void check_drawn()    /* the frame before is drawn */
{
    if (!check_on()) return;
    AcquireSRWLockExclusive(&s_ck.lock);
    s_ck.window = false; s_ck.frames++;
    if (s_ck.samples < 6 && s_ck.early.size() > 500) { ranges("frame before", s_ck.before); ranges("early", s_ck.early); s_ck.samples++; }
    const std::vector<Put> m = merged(s_ck.before, 0);
    for (const Put& p : s_ck.early) {
        auto it = std::upper_bound(m.begin(), m.end(), p.a, [](uint32_t v, const Put& x) { return v < x.b; });
        for (; it != m.end() && it->a < p.b; ++it) s_ck.clash[std::max(it->a, p.a) >> 12] += std::min(it->b, p.b) - std::max(it->a, p.a);
    }
    const ULONGLONG t = GetTickCount64();
    if (!s_ck.t0) s_ck.t0 = t;
    if (t - s_ck.t0 >= 5000) {
        fprintf(stderr, "[early-geometry] check: %u frames, %llu PUTs, %llu during the start, %.1f KB a frame written early; megabytes:", s_ck.frames, s_ck.puts, s_ck.unsure, s_ck.bytes_early / 1024.0 / s_ck.frames);
        for (auto& x : s_ck.mb) fprintf(stderr, " %03X:%lluK", x.first, x.second >> 10);
        fprintf(stderr, "\n[early-geometry] check: also written by the frame before (4 KB pages):");
        int n = 0;
        for (auto& x : s_ck.clash) { if (n++ == 40) { fprintf(stderr, " ... %zu pages", s_ck.clash.size()); break; } fprintf(stderr, " %05X:%llu", x.first, x.second); }
        fprintf(stderr, "\n");
        s_ck.mb.clear(); s_ck.clash.clear(); s_ck.frames = 0; s_ck.bytes_early = s_ck.puts = s_ck.unsure = 0; s_ck.t0 = t;
    }
    ReleaseSRWLockExclusive(&s_ck.lock);
}
} // namespace

/* Before the wait for the frame before. The frame loop keeps the application object in r30: its ring
 * of four frame records is at +0x348, 64 bytes each, the current one's number at +0x408. A record that
 * is ready has its command list at +4 and a flag at +8, the test the hand-over makes too. */
extern "C" int gt5p_geo_before_wait(void* vc)
{
    ppu_context* c = (ppu_context*)vc;
    if (!on_now() || s_started) return 0;
    const uint32_t lr = (uint32_t)c->lr;
    if ((lr != addr(WAIT_LR1) && lr != addr(WAIT_LR2)) || !gt5p_patches_in_race()) return 0;
    const uint32_t app = (uint32_t)c->gpr[30];
    if (app < 0x10000u || app >= 0xC0000000u || (app & 3u)) return 0;
    const uint32_t n = vm_base[app + 0x408u];
    if (n > 3u) return 0;
    const uint32_t rec = app + 0x348u + n * 64u;
    s_stat.frames++;
    if (!rd32(rec + 4u) || !vm_base[rec + 8u]) return 0;
    if (!s_one_label || !s_skipped_before || gt5p_car_gate_filling()) return 0;
    void (*fn)(ppu_context*) = start_fn();
    if (!fn) return 0;
    const ppu_context saved = *c;
    c->gpr[3] = rd32(rec + 0xCu);
    check_start();
    s_inside = true;
    fn(c);
    while (g_trampoline_fn) { void (*tf)(void*) = g_trampoline_fn; g_trampoline_fn = nullptr; tf(c); }
    s_inside = false;
    check_started();
    /* A call the lifted code does not know about: the caller finds its registers as they were. */
    memcpy(c->gpr, saved.gpr, sizeof c->gpr);
    c->lr = saved.lr; c->ctr = saved.ctr; c->cr = saved.cr;
    LARGE_INTEGER q; QueryPerformanceCounter(&q); s_at = q.QuadPart;
    s_started = true; s_stat.early++;
    return 0;
}

/* The start itself. In the hand-over it is left out once when the jobs run already. */
extern "C" int gt5p_geo_start(void* vc)
{
    if (s_inside || !s_started) return 0;
    ppu_context* c = (ppu_context*)vc;
    if ((uint32_t)c->lr != addr(HANDOVER_LR)) return 0;
    s_started = false;
    check_drawn();
    LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f);
    s_stat.ms += (double)(q.QuadPart - s_at) * 1000.0 / (double)f.QuadPart; s_stat.skipped++;
    log_line();
    return 1;
}

/* A label is about to be set back at the end of a frame's list (0x00D2EA50, for every label command). */
extern "C" int gt5p_geo_label(void* vc)
{
    if (!on_now() || (uint32_t)((ppu_context*)vc)->lr != addr(LABELS_LR) || !gt5p_patches_in_race()) return 0;
    s_skipped = true;
    return 1;
}

/* The start has set the rings of its half (0x00D15EA4, a small getter; r31 the half, r28 the lanes):
 * +0x80, 16 bytes a lane: first address, end, where to write next, address of the label. */
extern "C" int gt5p_geo_rings(void* vc)
{
    const ppu_context* c = (const ppu_context*)vc;
    if (!on_now() || (uint32_t)c->lr != addr(RINGS_LR)) return 0;
    const uint32_t half = (uint32_t)c->gpr[31], lanes = (uint32_t)c->gpr[28], last = s_half;
    const bool go_on = s_one_label && s_skipped_before && last && last != half;
    const bool drawn = !s_inside;
    s_half = half; s_skipped_before = s_skipped; s_skipped = false;
    if (!s_one_label || lanes > 8u) return 0;
    for (uint32_t i = 0; i < lanes; i++) {
        const uint32_t to = half + 0x80u + i * 16u, from = last + 0x80u + i * 16u, label = rd32(to + 12u);
        if (go_on) {
            memcpy(vm_base + to + 8u, vm_base + from + 8u, 4);
            s_rings++;
            if (drawn && memcmp(vm_base + label, vm_base + from + 8u, 4)) s_behind++;
        } else if (drawn) memcpy(vm_base + label, vm_base + to, 4);   /* all free */
    }
    return 0;
}

/* The start sets up a half (0x00D18894, called by gt5p_car_gate_half). */
extern "C" void gt5p_geo_half(uint32_t half)
{
    if (!on_now()) return;
    if (!s_low || half < s_low) s_low = half;
    if (!gt5p_patches_in_race() || half == s_low || half != s_low + 0x380u) return;
    if (rd32(half + 0x108u) != rd32(s_low + 0x108u)) {
        fprintf(stderr, "[early-geometry] one set of labels: %02X, was %02X\n", rd32(s_low + 0x108u), rd32(half + 0x108u));
        memcpy(vm_base + half + 0x108u, vm_base + s_low + 0x108u, 4);
        s_skipped_before = false;         /* this start begins at the start of the rings */
    }
    s_one_label = true;
}
