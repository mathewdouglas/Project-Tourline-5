/* Waits and limits the game sized for a PS3, set for a PC instead.
 *
 * The ideas and most of the rules come from gt5-recomp (MIT, MormonFTP-hub;
 * third_party_notices/gt5-recomp-LICENSE.txt): gt5_carworkers.cpp,
 * gt5_framerate.cpp, gt5_loadwait.cpp, gt5_purecall.cpp and gt5_cmdpool.cpp.
 *
 * GT5P_CAR_WORKERS=4|5|6: SPU lanes for the car render jobs. The game asks its
 *   SPU manager once, at start, and sizes the job list and the output rings by
 *   the answer, 4. The rings share the same 4 MB whatever their number.
 * GT5P_GAME_30FPS=1: keep the game's own 30 fps screens (dealers, the page
 *   before a race, Photo Mode). By default they run at 60: the application's
 *   "refreshes per frame" is put back to 1 where the game sets it (the script's
 *   native, and the race's draw step, which sets it in every picture) and at
 *   every vblank. Automatic detail tells the page before a race from the race
 *   by the number the game asked for (gt5p_timing_asked).
 * GT5P_30FPS_AT_SET=0: only at the vblank, and not between the first race
 *   screen and the next menu while automatic detail is on (0.8.3).
 * GT5P_PAGE_SPEED=<1..4>: how fast one menu page fades into the next (2; 1 = the
 *   game's own). Above 1 the vblanks also come 4 times as fast while the old
 *   page is gone and the next one has not begun.
 * GT5P_FAST_LOAD=<n>: vblanks per vblank while a loading screen waits for the
 *   next stage (1 = as on a PS3). The load takes one step a vblank and its
 *   script looks every 100 ms. Unset: 4, and up to 8 while the game draws a
 *   picture for nearly every one (gt5p_load_rate.h); 4 where the driver builds
 *   pipelines slowly, because the load is the time to build them in.
 * GT5P_LOGOS=1: play the start-up logos to their end, also when the game's
 *   files are ready.
 * GT5P_PURE_CALL=0: let "pure virtual method called" end the game. By default
 *   such a call on a half-destroyed object does nothing and is logged.
 *
 * GT5P_CMD_POOL_MB=<10..48>: room for the drawing commands of a picture, in two
 *   pools; 0 or unset = the game's own 8.9 MB. A model job that finds no room
 *   stops for good, and the picture with it (gt5_cmdpool.cpp).
 * GT5P_CMD_POOL_LOG=1: how much of it a picture used at most.
 *
 * Per-target addresses: guest_timing in config/targets.json. */
#include "ppu_context.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gt5p_autodetail.h"
#include "gt5p_load_rate.h"

#ifndef GT5P_GUEST_TIMING_ADDRS
#define GT5P_GUEST_TIMING_ADDRS 0
#endif

extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } gt5p_timing_fn_entry;
extern const gt5p_timing_fn_entry function_table[];
extern const uint64_t function_table_count;
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
void ppu_register_function(uint64_t, void (*)(ppu_context*));
extern uint8_t* vm_base;
int gt5p_patches_in_race(void);
int rsx_d3d12_backend_slow_pipelines(void);
extern volatile LONG g_gt5p_frames;                  /* the pictures so far (gt5p_present.cpp) */
extern uint64_t (*ps3_usleep_len_hook)(void* ctx, uint64_t usec);   /* runtime/syscalls/syncwait.h */
}

namespace {
typedef void (*Fn)(ppu_context*);

enum { APP, PURE, LOGO_STEP, LOGO_WAIT, NATIVES, kPolls = 7, CHECKIN = NATIVES + kPolls, COURSE, EXIT, kFns, CMD_POOL = kFns,
       SET_INTERVAL, RACE_DRAW, STEPS, kSteps = 6, PAGE_DT = STEPS + kSteps, TRANSITION, kAddrs };
const uint32_t kAddrList[] = { GT5P_GUEST_TIMING_ADDRS };
const bool kHave = sizeof kAddrList / sizeof kAddrList[0] == kAddrs;
/* A list of another length would turn everything here off without a word. */
static_assert(kHave || sizeof kAddrList / sizeof kAddrList[0] == 1, "guest_timing: CMakeLists.txt passes another number of addresses");
uint32_t addr(int i) { return kHave ? kAddrList[i] : 0u; }

int env_int(const char* name, int otherwise)
{
    const char* e = getenv(name);
    return e && *e ? atoi(e) : otherwise;
}
uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
void wr32(uint32_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + a, &v, 4); }
uint32_t rd16(uint32_t a) { return (uint32_t)vm_base[a] << 8 | vm_base[a + 1]; }
float rdf(uint32_t a) { const uint32_t v = rd32(a); float f; memcpy(&f, &v, 4); return f; }
void wrf(uint32_t a, float f) { uint32_t v; memcpy(&v, &f, 4); wr32(a, v); }
/* A guest object in main memory. */
bool object(uint32_t a) { return a >= 0x10000u && a < 0xC0000000u && !(a & 3u); }
/* The same or a place on a thread's stack, which is above main memory. */
bool slot(uint32_t a) { return a >= 0x10000u && a < 0xE0000000u && !(a & 3u); }

Fn find(uint32_t a)
{
    if (!a) return nullptr;
    for (uint64_t i = 0; i < function_table_count; i++)
        if (function_table[i].addr == a) return function_table[i].func;
    return nullptr;
}
void call(Fn f, ppu_context* c)
{
    f(c);
    while (g_trampoline_fn) {
        void (*tf)(void*) = g_trampoline_fn;
        g_trampoline_fn = nullptr;
        tf(c);
    }
}

/* ---- loading ---- */
int s_fast = 4;                                     /* the lowest rate, 1 = off */
bool s_fast_auto = false;                           /* may go up to 8 */
std::atomic<int> s_rate_hi{4};
std::atomic<unsigned> s_load_no{0}, s_load_most{0}, s_load_vblanks{0}, s_load_pictures{0};
std::atomic<unsigned long long> s_fast_until{0};   /* GetTickCount64 until when the vblanks come faster */
std::atomic<bool> s_loading{false}, s_behind{false};
std::atomic<unsigned long long> s_load_t0{0};
thread_local int t_poll = -1;                       /* the "ready?" that just said no on this thread */
thread_local bool t_checkin = false;
Fn s_native[kAddrs];
unsigned s_looks;
std::atomic<unsigned> s_asks{0};                     /* answers "not yet" while a race loads */

void faster(unsigned hold_ms) { s_fast_until.store(GetTickCount64() + hold_ms); }
void normal() { s_fast_until.store(0); }

/* GT5P_LOAD_LOG=1: the first call of each hooked native, each change of an answer, and the first sleeps after a no. */
bool load_log() { static const bool on = env_int("GT5P_LOAD_LOG", 0) != 0; return on; }
thread_local int t_said = -1, t_sleeps = 0;
void called(int i)
{
    const bool on = load_log();
    static bool seen[kAddrs];
    if (on && !seen[i]) { seen[i] = true; fprintf(stderr, "[load] native %d (0x%08X) called\n", i, addr(i)); }
}

void load_begin()
{
    if (s_loading.load() && GetTickCount64() - s_load_t0.load() < 120000) return;
    s_load_t0.store(GetTickCount64());
    s_behind.store(false); s_looks = 0; s_asks.store(0);
    s_rate_hi.store(s_fast_auto && !rsx_d3d12_backend_slow_pipelines() ? 8 : s_fast);
    s_load_no.fetch_add(1);                         /* the vblank thread starts a new count */
    s_loading.store(true);
}

/* Each script native returns an object through r3; +0x14 is its yes or no. */
template <int K> void poll_hook(ppu_context* c)
{
    const uint32_t out = (uint32_t)c->gpr[3];
    called(NATIVES + K);
    call(s_native[NATIVES + K], c);
    t_poll = -1;
    const uint32_t o = slot(out) ? rd32(out) : 0;
    if (load_log()) {
        static int last[kPolls] = { -2, -2, -2, -2, -2, -2, -2 };
        const int a = object(o) ? vm_base[o + 0x14] : -1;
        if (a != last[K]) {
            last[K] = a;
            fprintf(stderr, "[load] %llu native %d answers %d (out %08X object %08X) loading %d tid %u\n", GetTickCount64(),
                    NATIVES + K, a, out, o, (int)s_loading.load(), (unsigned)c->thread_id);
        }
        t_said = NATIVES + K; t_sleeps = 3;
    }
    if (!object(o)) return;
    if (!vm_base[o + 0x14]) {
        t_poll = K;
        /* 02.11 asks for the stages of the load without a sleep in between, so the
         * vblanks are hurried here too. Not for the last one: by itself it is a
         * scene behind a page. */
        if (K != kPolls - 1 && s_fast > 1 && s_loading.load(std::memory_order_relaxed) && GetTickCount64() - s_load_t0.load() < 120000) {
            s_behind.store(true, std::memory_order_relaxed);
            s_asks.fetch_add(1, std::memory_order_relaxed);
            faster(150);
        }
        return;
    }
    if (!s_loading.load(std::memory_order_relaxed)) return;
    if (K >= 4) normal();          /* in the session the race's own clock counts */
    if (K == kPolls - 1) {
        s_loading.store(false);
        fprintf(stderr, "[load] %s: %.1f s, %u looks, %u times not yet\n", s_behind.load() ? "race" : "scene behind a page",
                (double)(GetTickCount64() - s_load_t0.load()) / 1000.0, s_looks, s_asks.load());
        fprintf(stderr, "[load] hurried vblanks %u, pictures %u, at most x%u\n", s_load_vblanks.load(), s_load_pictures.load(), s_load_most.load());
    }
}
void checkin_hook(ppu_context* c)
{
    t_poll = -1;
    load_begin();
    t_checkin = true;
    called(CHECKIN); call(s_native[CHECKIN], c);
    t_checkin = false;
}
void course_hook(ppu_context* c) { t_poll = -1; load_begin(); called(COURSE); call(s_native[COURSE], c); }
void exit_hook(ppu_context* c)
{
    t_poll = -1;
    if (s_fast > 1) faster(1000);
    called(EXIT); call(s_native[EXIT], c);
    if (s_fast > 1) normal();
}

/* ---- logos: a list of {what, hundredths of a second}; 0 end, 4 fade out ---- */
std::atomic<uint32_t> s_logo_ready{0};
void logo_step_hook(ppu_context* c)
{
    const uint32_t self = (uint32_t)c->gpr[3];
    static uint32_t cut = 0;
    if (self && self != cut && s_logo_ready.load() == self) {
        cut = self;
        const uint32_t at = rd32(self + 0x340);
        uint32_t last = 0; float left = 0.0f, last_len = 0.0f; bool known = object(at) && rd16(at);
        for (uint32_t p = at, i = 0; known; p += 4, i++) {
            const uint32_t op = rd16(p); const float len = (float)rd16(p + 2) / 100.0f;
            if (!op) break;
            if (i >= 64 || op > 5) { known = false; break; }
            left += len;
            if (op == 4) { last = p; last_len = len; }
        }
        const float alpha = rdf(self + 0x348), time = rdf(self + 0x34C);
        if (known && last && last != at && alpha >= 0.0f && alpha <= 1.0f && time >= 0.0f && time < 60.0f) {
            const float done = (1.0f - alpha) * last_len;   /* fade from the brightness on screen */
            wr32(self + 0x340, last); wrf(self + 0x34C, done);
            fprintf(stderr, "[load] start: the files are ready, %.1f s of logos left out (GT5P_LOGOS=1 shows them)\n",
                    left - time - (last_len - done));
        }
    }
    call(s_native[LOGO_STEP], c);
}
void logo_wait_hook(ppu_context* c)
{
    s_logo_ready.store((uint32_t)c->gpr[3]);
    call(s_native[LOGO_WAIT], c);
}

uint64_t sleep_len(void* vc, uint64_t usec)
{
    if (t_sleeps > 0) {
        static int lines = 0;
        t_sleeps--;
        if (lines < 200) { lines++; fprintf(stderr, "[load] %llu sleep %llu us after native %d, lr %08X\n", GetTickCount64(),
                (unsigned long long)usec, t_said, (unsigned)((ppu_context*)vc)->lr); }
    }
    if (usec < 1000) return usec;
    if (t_poll >= 0) {
        const int k = t_poll;
        t_poll = -1;
        if (usec != 100000 || s_fast <= 1) return usec;
        if (s_loading.load(std::memory_order_relaxed) && GetTickCount64() - s_load_t0.load() < 120000) {
            s_looks++;
            if (k != kPolls - 1) s_behind.store(true, std::memory_order_relaxed);
            if (s_behind.load(std::memory_order_relaxed)) { faster(150); return 10000; }
        }
        return 16000;
    }
    if (t_checkin && usec == 300000 && s_fast > 1) { faster(150); return usec / (unsigned)s_fast; }
    return usec;
}

/* ---- pure virtual calls ---- */
Fn s_pure;
void pure_hook(ppu_context* c)
{
    static std::atomic<unsigned> total{0}, second{0}; static std::atomic<unsigned long long> at{0};
    const unsigned long long s = GetTickCount64() / 1000;
    if (at.exchange(s) != s) second = 0;
    const bool loop = ++second > 10000;            /* a loop that waits for an answer */
    const unsigned n = ++total;
    if (n <= 8 || n % 1000 == 0 || loop)
        fprintf(stderr, "[pure-call] #%u object %08X (methods %08X) from %08X: %s\n", n, (uint32_t)c->gpr[3],
                object((uint32_t)c->gpr[3]) ? rd32((uint32_t)c->gpr[3]) : 0u, (uint32_t)c->lr, loop ? "again and again, the game ends" : "left out");
    if (loop) { fflush(stderr); call(s_pure, c); return; }
    c->gpr[3] = 0;
}

/* ---- the drawing commands' memory ----
 * A pool's first line: {low end, high end, the pool, its offset, size}; what is
 * between the ends is free. */
const uint32_t kPoolOwn = 0x008E0000u;
uint32_t s_pool_size = kPoolOwn;
DWORD WINAPI cmd_pool_log(void*)
{
    uint32_t pool[2] = {}; int n = 0; uint32_t most = 0, second = 0; unsigned tick = 0, full = 0;
    for (;; tick++) {
        if (n < 2 && tick % 2000 == 0) {
            for (uint64_t a = 0x10000; a < 0xC0000000ull && n < 2;) {
                MEMORY_BASIC_INFORMATION m;
                if (!VirtualQuery(vm_base + a, &m, sizeof m)) break;
                const uint64_t end = (uint64_t)((uint8_t*)m.BaseAddress - vm_base) + m.RegionSize;
                if (m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                    for (uint64_t p = (a + 0xFFF) & ~0xFFFull; p + 0x1000 <= end && n < 2; p += 0x1000)
                        if (rd32((uint32_t)p + 8) == (uint32_t)p && rd32((uint32_t)p + 16) == s_pool_size && (!n || pool[0] != (uint32_t)p)) {
                            pool[n++] = (uint32_t)p;
                            fprintf(stderr, "[cmd-pool] pool %d at 0x%08X\n", n, (uint32_t)p);
                        }
                a = end;
            }
        }
        for (int i = 0; i < n; i++) {
            const uint32_t p = pool[i], lo = rd32(p), hi = rd32(p + 4);
            if (lo < p || hi < lo || hi > p + s_pool_size) continue;      /* being set up */
            const uint32_t used = lo - p + (p + s_pool_size - hi);
            if (used > second) second = used;
            if (hi - lo < 0x4000u) full++;
        }
        if (tick % 5000 == 4999) {
            if (second > most) most = second;
            if (n) fprintf(stderr, "[cmd-pool] 5 s: at most %.2f of %.2f MB; so far %.2f; full in %u looks\n",
                           second / 1048576.0, s_pool_size / 1048576.0, most / 1048576.0, full);
            second = 0;
        }
        Sleep(1);
    }
}
void cmd_pool_install()
{
    const uint32_t at = addr(CMD_POOL);
    if (!at || !vm_base || rd32(at) != kPoolOwn || rd32(at - 4) != 1u) return;
    const int mb = env_int("GT5P_CMD_POOL_MB", 0);
    if (mb > 0) {
        s_pool_size = (uint32_t)(mb < 10 ? 10 : mb > 48 ? 48 : mb) << 20;
        wr32(at, s_pool_size);
        fprintf(stderr, "[cmd-pool] %u MB for a picture's drawing commands\n", s_pool_size >> 20);
    }
    if (env_int("GT5P_CMD_POOL_LOG", 0)) CloseHandle(CreateThread(nullptr, 0, cmd_pool_log, nullptr, 0, nullptr));
}

/* ---- 60 fps screens ---- */
bool s_screens60 = true, s_at_set = false;
std::atomic<uint32_t> s_asked{0};                    /* what the game itself set last */
std::atomic<unsigned long long> s_asked_at{0};       /* the race's last draw step */
std::atomic<bool> s_in_draw{false};

/* The application's refreshes per frame: 2 to 4 become 1, and what the game wanted is kept. */
void to_60(uint32_t app)
{
    const uint32_t v = rd32(app + 0x1C);
    s_asked.store(v, std::memory_order_relaxed);
    if (v >= 2 && v <= 4) wr32(app + 0x1C, 1);
}
uint32_t the_app() { const uint32_t a = rd32(addr(APP)); return object(a) ? a : 0; }
void set_interval_hook(ppu_context* c)
{
    call(s_native[SET_INTERVAL], c);
    if (const uint32_t app = the_app()) to_60(app);
}
/* The draw step does not set the number in every picture, so it finds the game's own: a 1 afterwards is then
 * the game's and not ours. The vblank leaves the number alone meanwhile. */
void race_draw_hook(ppu_context* c)
{
    const uint32_t app = the_app(), was = s_asked.load(std::memory_order_relaxed);
    s_in_draw.store(true);
    if (app && was >= 2 && was <= 4 && rd32(app + 0x1C) == 1) wr32(app + 0x1C, was);
    call(s_native[RACE_DRAW], c);
    if (const uint32_t now = the_app()) { to_60(now); s_asked_at.store(GetTickCount64(), std::memory_order_relaxed); }
    s_in_draw.store(false);
}

/* ---- menu pages (gt5_loadwait.cpp) ----
 * What moves on a page is an actor its window steps once a picture: r3 the actor,
 * r4 the page's context, whose object at +0x14 holds the seconds since the last
 * picture; the page change (mRootTransition) hangs in it or one step further. That has two actors of its own,
 * out (+0x20) and in (+0x24), and a state (+0x18: 2 the next page comes, 3 over).
 * Around the step of one of the two the seconds are more. */
float s_page_speed = 2.0f;
std::atomic<unsigned long long> s_page_until{0};     /* the old page is gone: hurry until then at the latest */
std::atomic<uint32_t> s_page_at{0}, s_page_tr{0};
struct { uint32_t out; unsigned long long t0, seen, gone; bool told; } s_change;   /* the thread that steps the menus */

bool transition(uint32_t p) { return object(p) && rd32(p) == addr(TRANSITION); }
bool readable(uint32_t a)
{
    MEMORY_BASIC_INFORMATION m;
    return VirtualQuery(vm_base + a, &m, sizeof m) && m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD));
}
/* The same for every actor of every picture: a page once seen is remembered. */
bool known(uint32_t a)
{
    static std::atomic<uint32_t> seen[256];
    std::atomic<uint32_t>& e = seen[(a >> 12) & 255];
    if (e.load(std::memory_order_relaxed) == (a >> 12)) return true;
    if (!readable(a)) return false;
    e.store(a >> 12, std::memory_order_relaxed);
    return true;
}
/* Where the page changes hang: in the object itself, or in one of the drawing contexts it points at (01.04:
 * three of them, each with its own). Looked for now and then by class until found; then the places are known. */
struct Place { uint32_t o, p; };                     /* the object's field; the drawing context's, or 0 */
Place s_place[8]; std::atomic<int> s_places{0};
uint32_t place_of(uint32_t n, const Place& w)        /* the address that holds the pointer */
{
    if (!w.p) return n + w.o;
    const uint32_t d = rd32(n + w.o);
    return object(d) && known(d + w.p) ? d + w.p : 0;
}
void look_for_transitions(uint32_t n)
{
    static std::atomic<unsigned long long> next{0};
    static std::atomic<int> tries{0};
    const unsigned long long now = GetTickCount64();
    unsigned long long at = next.load(std::memory_order_relaxed);
    if (now < at || tries.load(std::memory_order_relaxed) >= 2000 || !next.compare_exchange_strong(at, now + 100)) return;
    tries.fetch_add(1);
    int k = 0;
    for (uint32_t o = 0x180; o < 0x240 && k < 8; o += 4) {
        const uint32_t t = rd32(n + o);
        if (!object(t) || !readable(t)) continue;
        if (transition(t)) { s_place[k++] = { o, 0 }; continue; }
        if (!readable(t + 0x240)) continue;
        for (uint32_t p = 0x180; p < 0x240 && k < 8; p += 4) {
            const uint32_t u = rd32(t + p);
            if (object(u) && readable(u) && transition(u)) s_place[k++] = { o, p };
        }
    }
    if (!k) return;
    for (int i = 0; i < k; i++) fprintf(stderr, "[load] page change found at +0x%X, +0x%X of the page's context\n", s_place[i].o, s_place[i].p);
    s_places.store(k, std::memory_order_release);
}
void page_gone(uint32_t at, uint32_t tr)
{
    s_page_at.store(at); s_page_tr.store(tr);
    if (!s_loading.load()) { s_rate_hi.store(s_fast); s_load_no.fetch_add(1); }    /* a race's load has its own rate */
    s_page_until.store(GetTickCount64() + 5000);
}
template <int I> void step_hook(ppu_context* c)
{
    const uint32_t self = (uint32_t)c->gpr[3], context = (uint32_t)c->gpr[4];
    const uint32_t n = object(context) ? rd32(context + 0x14) : 0;      /* the step reads it too */
    uint32_t tr = 0, held = 0; bool out = false, in = false;
    if (object(n) && object(self)) {
        const int places = s_places.load(std::memory_order_acquire);
        if (!places) look_for_transitions(n);
        for (int i = 0; i < places && !out && !in; i++) {
            held = place_of(n, s_place[i]); tr = held ? rd32(held) : 0;
            if (!object(tr) || !known(tr) || !transition(tr)) continue;
            out = rd32(tr + 0x20) == self; in = !out && rd32(tr + 0x24) == self;
        }
    }
    if (!out && !in) { call(s_native[STEPS + I], c); return; }
    const unsigned long long t = GetTickCount64();
    if (in) {
        s_page_until.store(0);
        if (!s_change.told && s_change.gone) {
            s_change.told = true;
            static int lines = 0;
            if (lines < 40) { lines++; fprintf(stderr, "[load] page change: fade out %.2f s, then %.2f s until the next page\n",
                                               (double)(s_change.gone - s_change.t0) / 1000.0, (double)(t - s_change.gone) / 1000.0); }
        }
    } else {
        if (s_change.out != self || t - s_change.seen > 500) s_change = { self, t, t, 0, false };
        s_change.seen = t;
    }
    const uint32_t at = n + addr(PAGE_DT);
    const float dt = rdf(at);
    const bool more = dt > 0.0f && dt < 0.25f;
    if (more) wrf(at, dt * s_page_speed);
    call(s_native[STEPS + I], c);
    if (more) wrf(at, dt);
    if (out && (c->gpr[3] & 0xFF) && !s_change.gone) {      /* faded out */
        s_change.gone = GetTickCount64();
        if (s_fast > 1) page_gone(held, tr);
    }
}
/* Vblank thread: the old page is gone. A page may come without a fade of its own; then only the state says so. */
void page_wait()
{
    const unsigned long long until = s_page_until.load(std::memory_order_relaxed);
    if (!until) return;
    const uint32_t tr = s_page_tr.load(std::memory_order_relaxed), at = s_page_at.load(std::memory_order_relaxed);
    if (GetTickCount64() > until || gt5p_patches_in_race() || !readable(at) || rd32(at) != tr || !readable(tr) || !transition(tr) || rd32(tr + 0x18) >= 2) s_page_until.store(0);
    else faster(60);
}
} // namespace

/* Hook on the two functions that set up the car jobs' list and rings (ppu_native_hooks):
 * the workers are r4. Each has one caller. */
extern "C" int gt5p_car_workers(void* vc)
{
    static const int n = [] {
        const int v = env_int("GT5P_CAR_WORKERS", 4);
        return v < 4 ? 4 : v > 6 ? 6 : v;
    }();
    ppu_context* c = (ppu_context*)vc;
    if (n > 4 && (uint32_t)c->gpr[4] == 4u) {
        c->gpr[4] = (uint64_t)n;
        fprintf(stderr, "[car-workers] %d lanes for the car jobs instead of 4 (r5 0x%X)\n", n, (uint32_t)c->gpr[5]);
    }
    return 0;
}

/* Every vblank, on its thread. */
extern "C" void gt5p_timing_vblank(void)
{
    if (!addr(APP) || !vm_base) return;
    page_wait();
    if (!s_screens60) return;
    const uint32_t app = rd32(addr(APP));
    if (!object(app)) return;
    const uint32_t v = rd32(app + 0x1C);           /* refreshes per frame */
    const int race = gt5p_patches_in_race();
    if (load_log()) {
        static uint32_t was_v = 0; static int was_race = -1;
        if (v != was_v || race != was_race) fprintf(stderr, "[load] %llu refreshes per frame %u, in a race %d\n", GetTickCount64(), v, race);
        was_v = v; was_race = race;
    }
    if (v < 2 || v > 4 || s_in_draw.load() || (race && !s_at_set && gt5p_autodetail_on())) return;
    to_60(app);
    static int said = 0;
    if (said < 3) { said++; fprintf(stderr, "[screens60] the game asked for %u fps: stays at 60\n", 60 / v); }
}
/* Refreshes per frame the game itself wants for this picture of the race, whatever it gets; 0: not known. */
extern "C" int gt5p_timing_asked(void)
{
    if (!s_at_set || GetTickCount64() - s_asked_at.load(std::memory_order_relaxed) > 500) return 0;
    return (int)s_asked.load(std::memory_order_relaxed);
}
/* How many vblanks to fire in the time of one. Asked once after each, by their thread. */
extern "C" int gt5p_timing_speed(void)
{
    const unsigned long long until = s_fast_until.load(std::memory_order_relaxed);
    static LoadRate rate; static unsigned load_no = ~0u;
    const unsigned no = s_load_no.load(std::memory_order_relaxed);
    if (no != load_no) { load_no = no; rate.begin(s_fast, s_rate_hi.load(std::memory_order_relaxed)); }
    if (!until || GetTickCount64() >= until) { rate.pause(); return 1; }
    rate.tick((unsigned)g_gt5p_frames);
    s_load_most.store((unsigned)rate.most, std::memory_order_relaxed);
    s_load_vblanks.store(rate.vblanks, std::memory_order_relaxed);
    s_load_pictures.store(rate.pictures, std::memory_order_relaxed);
    return rate.rate;
}

void gt5p_guest_timing_install()
{
    if (!kHave) return;
    s_screens60 = env_int("GT5P_GAME_30FPS", 0) == 0;
    s_fast = env_int("GT5P_FAST_LOAD", -1);
    if (s_fast < 0) { s_fast = 4; s_fast_auto = true; }
    s_fast = s_fast < 1 ? 1 : s_fast > 8 ? 8 : s_fast;
    cmd_pool_install();
    for (int i = LOGO_STEP; i < kFns; i++) s_native[i] = find(addr(i));
    bool all = true;
    for (int i = NATIVES; i < kFns; i++) all = all && s_native[i];
    if (all && s_fast > 1) {
        static const Fn hooks[kPolls] = { poll_hook<0>, poll_hook<1>, poll_hook<2>, poll_hook<3>, poll_hook<4>, poll_hook<5>, poll_hook<6> };
        for (int k = 0; k < kPolls; k++) ppu_register_function(addr(NATIVES + k), hooks[k]);
        ppu_register_function(addr(CHECKIN), checkin_hook);
        ppu_register_function(addr(COURSE), course_hook);
        ppu_register_function(addr(EXIT), exit_hook);
    } else { s_fast = 1; s_fast_auto = false; }
    s_rate_hi.store(s_fast_auto ? 8 : s_fast);
    const bool logos = env_int("GT5P_LOGOS", 0) == 0 && s_native[LOGO_STEP] && s_native[LOGO_WAIT];
    if (logos) {
        ppu_register_function(addr(LOGO_STEP), logo_step_hook);
        ppu_register_function(addr(LOGO_WAIT), logo_wait_hook);
    }
    s_native[SET_INTERVAL] = find(addr(SET_INTERVAL)); s_native[RACE_DRAW] = find(addr(RACE_DRAW));
    s_at_set = s_screens60 && env_int("GT5P_30FPS_AT_SET", 1) && s_native[SET_INTERVAL] && s_native[RACE_DRAW];
    if (s_at_set) {
        ppu_register_function(addr(SET_INTERVAL), set_interval_hook);
        ppu_register_function(addr(RACE_DRAW), race_draw_hook);
    }
    if (const char* e = getenv("GT5P_PAGE_SPEED")) s_page_speed = (float)atof(e);
    s_page_speed = s_page_speed > 4.0f ? 4.0f : s_page_speed;
    int steps = 0;
    if (s_page_speed > 1.0f) {
        static const Fn hooks[kSteps] = { step_hook<0>, step_hook<1>, step_hook<2>, step_hook<3>, step_hook<4>, step_hook<5> };
        for (int k = 0; k < kSteps; k++)
            if ((s_native[STEPS + k] = find(addr(STEPS + k))) != nullptr) { ppu_register_function(addr(STEPS + k), hooks[k]); steps++; }
    }
    s_pure = find(addr(PURE));
    if (s_pure && env_int("GT5P_PURE_CALL", 1)) ppu_register_function(addr(PURE), pure_hook);
    if (s_fast > 1) ps3_usleep_len_hook = sleep_len;
    fprintf(stderr, "[guest-timing] 60 fps screens %d (where set %d), page fades x%.1f (%d functions), loading x%d%s, short logos %d, pure-call guard %d\n",
            s_screens60, s_at_set, (double)(steps ? s_page_speed : 1.0f), steps, s_fast, s_fast_auto ? " to 8" : "", logos, s_pure != nullptr);
}
