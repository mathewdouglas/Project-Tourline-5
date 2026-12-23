/* Waits and limits the game sized for a PS3, set for a PC instead.
 *
 * The ideas and most of the rules come from gt5-recomp (MIT, MormonFTP-hub;
 * third_party_notices/gt5-recomp-LICENSE.txt): gt5_carworkers.cpp,
 * gt5_framerate.cpp, gt5_loadwait.cpp, gt5_padtime.cpp and gt5_purecall.cpp.
 *
 * GT5P_CAR_WORKERS=4|5|6: SPU lanes for the car render jobs. The game asks its
 *   SPU manager once, at start, and sizes the job list and the output rings by
 *   the answer, 4. The rings share the same 4 MB whatever their number.
 * GT5P_GAME_30FPS=1: keep the game's own 30 fps screens (dealers, the page
 *   before a race, Photo Mode). By default they run at 60: the application's
 *   "refreshes per frame" is put back to 1 at every vblank.
 * GT5P_FAST_LOAD=<n>: vblanks per vblank while a loading screen waits for the
 *   next stage (4; 1 = as on a PS3). The load takes one step a vblank and its
 *   script looks every 100 ms.
 * GT5P_LOGOS=1: play the start-up logos to their end, also when the game's
 *   files are ready.
 * GT5P_PAD_LATE=0: read the controller where the game does, 12.5 ms after a
 *   vblank. By default the read moves closer to the vblank that uses it.
 * GT5P_PURE_CALL=0: let "pure virtual method called" end the game. By default
 *   such a call on a half-destroyed object does nothing and is logged.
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
extern uint64_t (*ps3_usleep_len_hook)(void* ctx, uint64_t usec);   /* runtime/syscalls/syncwait.h */
extern volatile unsigned long long g_pad_last_read_us;               /* libs/input/cellPad.c */
unsigned long long ps3_qpc_us(void);
}

namespace {
typedef void (*Fn)(ppu_context*);

enum { APP, PAD_LR, PURE, LOGO_STEP, LOGO_WAIT, NATIVES, kPolls = 7, CHECKIN = NATIVES + kPolls, COURSE, EXIT, kAddrs };
const uint32_t kAddrList[] = { GT5P_GUEST_TIMING_ADDRS };
const bool kHave = sizeof kAddrList / sizeof kAddrList[0] == kAddrs;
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
int s_fast = 4;
std::atomic<unsigned long long> s_fast_until{0};   /* GetTickCount64 until when the vblanks come faster */
std::atomic<bool> s_loading{false}, s_behind{false};
std::atomic<unsigned long long> s_load_t0{0};
thread_local int t_poll = -1;                       /* the "ready?" that just said no on this thread */
thread_local bool t_checkin = false;
Fn s_native[kAddrs];
unsigned s_looks;

void faster(unsigned hold_ms) { s_fast_until.store(GetTickCount64() + hold_ms); }
void normal() { s_fast_until.store(0); }

void load_begin()
{
    if (s_loading.load() && GetTickCount64() - s_load_t0.load() < 120000) return;
    s_load_t0.store(GetTickCount64());
    s_behind.store(false); s_looks = 0;
    s_loading.store(true);
}

/* Each script native returns an object through r3; +0x14 is its yes or no. */
template <int K> void poll_hook(ppu_context* c)
{
    const uint32_t out = (uint32_t)c->gpr[3];
    call(s_native[NATIVES + K], c);
    t_poll = -1;
    const uint32_t o = object(out) ? rd32(out) : 0;
    if (!object(o)) return;
    if (!vm_base[o + 0x14]) { t_poll = K; return; }
    if (!s_loading.load(std::memory_order_relaxed)) return;
    if (K >= 4) normal();          /* in the session the race's own clock counts */
    if (K == kPolls - 1) {
        s_loading.store(false);
        fprintf(stderr, "[load] %s: %.1f s, %u looks\n", s_behind.load() ? "race" : "scene behind a page",
                (double)(GetTickCount64() - s_load_t0.load()) / 1000.0, s_looks);
    }
}
void checkin_hook(ppu_context* c)
{
    t_poll = -1;
    load_begin();
    t_checkin = true;
    call(s_native[CHECKIN], c);
    t_checkin = false;
}
void course_hook(ppu_context* c) { t_poll = -1; load_begin(); call(s_native[COURSE], c); }
void exit_hook(ppu_context* c)
{
    t_poll = -1;
    if (s_fast > 1) faster(1000);
    call(s_native[EXIT], c);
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

/* ---- the controller's read time ---- */
bool s_pad_late = true;
std::atomic<unsigned long long> s_next_beat{0};    /* ps3_qpc_us of the next vblank */

uint64_t pad_sleep(uint64_t own)
{
    static unsigned long long planned = 0; static float late = 3000.0f; static unsigned n = 0; static int said = 0;
    const unsigned long long now = ps3_qpc_us(), beat = s_next_beat.load(std::memory_order_relaxed), read_at = g_pad_last_read_us;
    late *= 0.9990f;                               /* half after 12 seconds */
    if (planned && read_at > planned && read_at - planned < 100000 && (float)(read_at - planned) > late)
        late = (float)(read_at - planned);
    planned = 0;
    if (beat <= now || beat - now > 25000 || beat - now <= own) return own;
    const uint64_t to_beat = beat - now;
    float gap = 1000.0f + late * 1.5f;             /* the worst read of the last seconds decides */
    if (gap < 1500.0f) gap = 1500.0f;
    uint64_t us = (float)to_beat > gap ? to_beat - (uint64_t)gap : 0;
    if (us < own) us = own;                        /* never earlier than the game */
    planned = now + us;
    if (++n >= 3600 && said < 3) {
        n = 0; said++;
        fprintf(stderr, "[pad-late] the controller is read %.1f ms before the vblank that uses it (the game's own: %.1f)\n",
                (double)(to_beat - us) / 1000.0, (double)(to_beat - own) / 1000.0);
    }
    return us;
}

uint64_t sleep_len(void* vc, uint64_t usec)
{
    if (usec < 1000) return usec;
    if (s_pad_late && (uint32_t)((ppu_context*)vc)->lr == addr(PAD_LR) && addr(PAD_LR)) return pad_sleep(usec);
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

bool s_screens60 = true;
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

/* Every vblank, on its thread; next_us: when the next one is due. */
extern "C" void gt5p_timing_vblank(unsigned long long next_us)
{
    s_next_beat.store(next_us, std::memory_order_relaxed);
    if (!s_screens60 || !addr(APP) || !vm_base) return;
    const uint32_t app = rd32(addr(APP));
    if (!object(app)) return;
    const uint32_t v = rd32(app + 0x1C);           /* refreshes per frame */
    if (v < 2 || v > 4) return;
    wr32(app + 0x1C, 1);
    static int said = 0;
    if (said < 20) { said++; fprintf(stderr, "[screens60] the game asked for %u fps: stays at 60\n", 60 / v); }
}
/* How many vblanks to fire in the time of one. */
extern "C" int gt5p_timing_speed(void)
{
    const unsigned long long until = s_fast_until.load(std::memory_order_relaxed);
    return until && GetTickCount64() < until ? s_fast : 1;
}

void gt5p_guest_timing_install()
{
    if (!kHave) return;
    s_screens60 = env_int("GT5P_GAME_30FPS", 0) == 0;
    s_fast = env_int("GT5P_FAST_LOAD", 4);
    s_fast = s_fast < 1 ? 1 : s_fast > 8 ? 8 : s_fast;
    s_pad_late = env_int("GT5P_PAD_LATE", 1) != 0;
    for (int i = LOGO_STEP; i < kAddrs; i++) s_native[i] = find(addr(i));
    bool all = true;
    for (int i = NATIVES; i < kAddrs; i++) all = all && s_native[i];
    if (all && s_fast > 1) {
        static const Fn hooks[kPolls] = { poll_hook<0>, poll_hook<1>, poll_hook<2>, poll_hook<3>, poll_hook<4>, poll_hook<5>, poll_hook<6> };
        for (int k = 0; k < kPolls; k++) ppu_register_function(addr(NATIVES + k), hooks[k]);
        ppu_register_function(addr(CHECKIN), checkin_hook);
        ppu_register_function(addr(COURSE), course_hook);
        ppu_register_function(addr(EXIT), exit_hook);
    } else s_fast = 1;
    const bool logos = env_int("GT5P_LOGOS", 0) == 0 && s_native[LOGO_STEP] && s_native[LOGO_WAIT];
    if (logos) {
        ppu_register_function(addr(LOGO_STEP), logo_step_hook);
        ppu_register_function(addr(LOGO_WAIT), logo_wait_hook);
    }
    s_pure = find(addr(PURE));
    if (s_pure && env_int("GT5P_PURE_CALL", 1)) ppu_register_function(addr(PURE), pure_hook);
    if (s_fast > 1 || s_pad_late) ps3_usleep_len_hook = sleep_len;
    fprintf(stderr, "[guest-timing] 60 fps screens %d, loading x%d, short logos %d, late controller read %d, pure-call guard %d\n",
            s_screens60, s_fast, logos, s_pad_late, s_pure != nullptr);
}
