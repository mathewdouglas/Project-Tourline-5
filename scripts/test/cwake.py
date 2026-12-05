r"""Checks of the completion-wake prototype before any live activation.

  cwake.py <private build dir, e.g. D:\pt5-cwake132>

A. Protocol core (src/gt5p_cwake_core.h compiled here) with real Windows events, waitable timers and threads,
   synthetic guest memory, a critical section standing in for the lock-line lock:
   - every ordering of a commit against the waiter: before arming, between arm and re-read (hook), between re-read
     and blocking (hook), while blocked, after the timeout, after disarm;
   - no commit, unrelated lines, commits below the target, status and generation exits by writers the watch does
     not see (the timer still ends the step), a stale signal arriving after a reset (one spurious early return,
     never a missed one), row reset and reuse with a guest loop that exits only on its own predicate;
   - failures: no timer, a handle that is not a timer, an invalid event handle (bounded by the timer);
   - a timer left signalled by an earlier step does not end the next step early;
   - stress: a producer and a guest-loop waiter for 20,000 one-job waits, every wait ends, none before its job;
   - passivity (guest memory checksum) and the cost of the watch and of a step that needs no wait.
B. The private build's objects (gt5p_spin.cpp.obj with GT5P_CWAKE_BUILD, gt5p_cwake.cpp.obj) with the clean
   candidate's REAL runtime object spu_coherency.c.obj (lock-line lock, spu_coh_watch_line, spu_coh_notify_write):
   a C++ func_00C350C0 runs the guest loop and calls gt5p_spin_pause, a producer thread commits under the real lock
   and notifies through the real path. Queue, list and stack pages are read-only.
   - off (unset), invalid switches, on in scope (bound once, events delivered), each scope mismatch (thread name,
     caller, workload, header) falls back with its reason and every wait still completes, two matching threads
     (ambiguous: all fall back);
   - wait latency commit -> guest loop exit, off vs on (synthetic, not a game measurement).
C. Regressions: the production spin helper's pause/yield/timer tiers built with GT5P_CWAKE_BUILD and the wake off;
   the off path's machine code against the previous source; scripts/test/lockline_inversion.py (the Phase 42
   protection, on the runtime source).
"""
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'
OBJDUMP = r'C:\Program Files\LLVM\bin\llvm-objdump.exe'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
RT = os.path.join(ROOT, 'scratch', 'runtime')

CORE = r'''
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "gt5p_cwake_core.h"
static int fails = 0;
static void check(const char* n, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fflush(stdout); if (!ok) fails++; }
static uint8_t mem[0x40000];
static CRITICAL_SECTION cs;
static CwSlot S;
enum { OBJ = 0x2000, Q = 0x3000, HD = 0x14000, HD2 = 0x14080 };
static void w16(uint32_t a, uint16_t v) { mem[a] = v >> 8; mem[a + 1] = (uint8_t)v; }
static void w32(uint32_t a, uint32_t v) { for (int i = 0; i < 4; i++) mem[a + i] = (uint8_t)(v >> (24 - 8 * i)); }
static void w64(uint32_t a, uint64_t v) { w32(a, (uint32_t)(v >> 32)); w32(a + 4, (uint32_t)v); }
static double now_ms(void) { LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f); return q.QuadPart * 1000.0 / f.QuadPart; }
/* d = 0, ring 1 -> q = 1 */
static void reset(uint32_t target)
{
    w32(OBJ + 0x10, target); w32(OBJ + 0x14, 7); w64(OBJ + 0x18, 0); w32(OBJ + 0x2C, Q);
    w32(Q + 0x80, HD); w32(Q + 0xDC, 7); w16(Q + 0xE0, 1);
    for (int k = 0; k < 8; k++) { w16(HD + 0x40 + 16 + 2 * k, k ? 0xFFFF : 0); w16(HD2 + 0x40 + 16 + 2 * k, k ? 0xFFFF : 0); }
    w16(HD + 0x40 + 16 + 2, 4);   /* claim cursor 4: min 4 < target */
}
static void commit(uint32_t line, uint16_t cursor)   /* the runtime's order: store, then the watch, under the lock */
{
    EnterCriticalSection(&cs);
    w16(line + 0x40 + 16 + 2, cursor);
    cw_watch(&S, line, mem);
    LeaveCriticalSection(&cs);
}
static void hook_commit(void* a) { commit(HD, (uint16_t)(uintptr_t)a); }
static void hook_stale(void*) { SetEvent(S.evt); }
static HANDLE T;
static const LONGLONG STEP = 200 * 10000;   /* 200 ms steps make every path distinguishable */
struct Res { int r; double ms; };
static Res step(const CwHooks* h, LONGLONG st = STEP)
{
    const double t0 = now_ms();
    const int r = cw_wait(&S, mem, OBJ, Q, HD, T, st, h);
    return { r, now_ms() - t0 };
}
static uint64_t sum(void) { uint64_t h = 1469598103934665603ull; for (size_t i = 0; i < sizeof mem; i++) h = (h ^ mem[i]) * 1099511628211ull; return h; }
static volatile LONG g_delay_ms, g_delay_line = HD, g_delay_val, g_delay_kind;
static DWORD WINAPI delayed(void*)
{
    Sleep(g_delay_ms);
    if (g_delay_kind == 1) w64(OBJ + 0x18, 0x8000000000000000ull);       /* status by an unseen writer */
    else if (g_delay_kind == 2) w32(Q + 0xDC, 10);                        /* generation leaves the window */
    else commit((uint32_t)g_delay_line, (uint16_t)g_delay_val);
    return 0;
}
static Res step_with(int delay, int kind, uint32_t line, int val)
{
    g_delay_ms = delay; g_delay_kind = kind; g_delay_line = (LONG)line; g_delay_val = val;
    HANDLE th = CreateThread(NULL, 0, delayed, NULL, 0, NULL);
    Res r = step(nullptr);
    WaitForSingleObject(th, INFINITE); CloseHandle(th);
    return r;
}
/* ---- stress: producer + guest-loop waiter ---- */
static volatile LONG g_stop;
static volatile LONG g_cursor;           /* jobs committed */
static double g_commit_ms[20001];
static DWORD WINAPI producer(void*)
{
    for (LONG j = 1; j <= 20000 && !g_stop; j++) {
        LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
        const LONG us = 20 + (LONG)(rand() % 300);
        do { QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart < us);
        g_commit_ms[j] = now_ms();
        InterlockedExchange(&g_cursor, j);   /* published before the commit: a waiter can never see the row first */
        commit(HD, (uint16_t)j);
        if ((j & 7) == 0) Sleep(0);
    }
    return 0;
}
int main()
{
    InitializeCriticalSection(&cs);
    T = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    check("init: event created once, timer", cw_init(&S) && T);
    HANDLE e0 = S.evt; cw_init(&S);
    check("init: idempotent (one process-lifetime event)", S.evt == e0);
    S.line = HD;
    reset(5);
    const uint64_t c0 = sum();
    /* 1. commit before arming */
    commit(HD, 5); Res r = step(nullptr);
    check("commit before arming: no wait", r.r == CW_DONE_BEFORE_WAIT && r.ms < 20 && S.armed == 0);
    /* 2. commit between arm and re-read */
    reset(5); CwHooks h1 = { hook_commit, nullptr, (void*)(uintptr_t)5, nullptr }; r = step(&h1);
    check("commit between arm and re-read: the re-read sees it, no wait", r.r == CW_DONE_BEFORE_WAIT && r.ms < 20 && S.armed == 0);
    reset(5); r = step(nullptr);
    check("  ...and its signal does not end the next step (reset at arm): full timer", r.r == CW_TIMER && r.ms > 150);
    /* 3. commit between re-read and blocking */
    reset(5); CwHooks h2 = { nullptr, hook_commit, (void*)(uintptr_t)5, nullptr }; const uint64_t sg = S.cb_signal; r = step(&h2);
    check("commit between re-read and blocking: the watch signals, the block returns at once", r.r == CW_EVENT && r.ms < 20 && S.cb_signal == sg + 1 && S.armed == 0);
    /* 4. commit while blocked */
    reset(5); r = step_with(30, 0, HD, 5);
    check("commit while blocked: woken by the event well before the timer", r.r == CW_EVENT && r.ms > 20 && r.ms < 120);
    /* 5. no commit */
    reset(5); r = step(nullptr);
    check("no commit: the original timeout ends the step", r.r == CW_TIMER && r.ms > 150 && r.ms < 400);
    /* 6. unrelated line, below target */
    reset(5); uint64_t ol = S.cb_other_line, bl = S.cb_below; r = step_with(30, 0, HD2, 9);
    check("commit to another line: no signal, timer", r.r == CW_TIMER && S.cb_other_line == ol + 1);
    reset(6); r = step_with(30, 0, HD, 5);
    check("commit below the target: no signal, timer", r.r == CW_TIMER && S.cb_below == bl + 1);
    /* 7. status and generation exits the watch does not see */
    reset(5); r = step_with(30, 1, HD, 0);
    uint32_t q, hd; uint16_t row[8];
    check("status set by an unseen writer: timer ends the step, then the guest predicate exits",
          r.r == CW_TIMER && jw_eval(mem, OBJ, Q, &q, &hd, row) == JW_STATUS);
    reset(5); r = step_with(30, 2, HD, 0);
    check("generation leaves the window (unseen): timer, then the guest predicate exits", r.r == CW_TIMER && jw_eval(mem, OBJ, Q, &q, &hd, row) == JW_GEN);
    /* 8. stale signal racing the reset: one spurious early return, counted by the caller */
    reset(5); CwHooks h3 = { hook_stale, nullptr, nullptr, nullptr }; r = step(&h3);
    check("a signal landing after the reset: one early return with the row still open (spurious, bounded)",
          r.r == CW_EVENT && r.ms < 20 && jw_eval(mem, OBJ, Q, &q, &hd, row) == JW_OPEN);
    r = step(nullptr);
    check("  ...the next step waits normally", r.r == CW_TIMER && r.ms > 150);
    /* 9. after the timeout, after disarm */
    reset(5); r = step(nullptr); const uint64_t un = S.cb_unarmed, s0 = S.cb_signal; commit(HD, 5);
    check("commit after the timeout/disarm: counted unarmed, no signal", S.cb_unarmed == un + 1 && S.cb_signal == s0 && S.armed == 0);
    /* 10. row reset and reuse: wake on another generation's fill, guest loop decides */
    reset(5); w16(HD + 0x40 + 16 + 2, 9);              /* row already past target... */
    w32(Q + 0xDC, 6);                                   /* ...but d = +1: generation check exits first */
    check("predicate order: a generation exit wins over a full row (guest order)", jw_eval(mem, OBJ, Q, &q, &hd, row) == JW_GEN);
    reset(5); w32(OBJ + 0x14, 8); w32(Q + 0xDC, 9);     /* d = -1, still in the window; row q moves */
    r = step_with(30, 0, HD, 5);                        /* commit fills the row the waiter armed on */
    check("row reuse: wake allowed, completion still decided by the guest predicate",
          (r.r == CW_EVENT || r.r == CW_TIMER || r.r == CW_DONE_BEFORE_WAIT));
    /* 11. failures */
    reset(5); double t0 = now_ms(); int rr = cw_wait(&S, mem, OBJ, Q, HD, nullptr, STEP, nullptr);
    check("no timer: fallback before blocking", rr == CW_FALLBACK && now_ms() - t0 < 20 && S.armed == 0);
    HANDLE notimer = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    t0 = now_ms(); rr = cw_wait(&S, mem, OBJ, Q, HD, notimer, STEP, nullptr);
    check("a handle that is not a timer: arm failure yields and counts failure, no legacy fallback", rr == CW_TIMER_AFTER_FAIL && now_ms() - t0 < 20 && S.armed == 0);
    CwHooks hb = { nullptr, nullptr, nullptr, (HANDLE)(intptr_t)0x7FFFFFF0 };
    r = step(&hb);
    check("invalid event handle: wait fails, bounded by the timer", r.r == CW_TIMER_AFTER_FAIL && r.ms > 150 && r.ms < 400 && S.armed == 0);
    rr = cw_wait(&S, mem, OBJ, Q, HD + 0x80, T, STEP, nullptr);
    check("a guest header other than the registered line: fallback", rr == CW_FALLBACK);
    /* 12. a timer left signalled */
    LARGE_INTEGER due; due.QuadPart = -10000; SetWaitableTimer(T, &due, 0, nullptr, nullptr, FALSE); Sleep(30);
    reset(5); r = step(nullptr);
    check("a timer left signalled by an earlier step: re-arming it resets it, full step", r.r == CW_TIMER && r.ms > 150);
    reset(5); r = step_with(30, 0, HD, 5);
    LARGE_INTEGER d2; d2.QuadPart = -10000; SetWaitableTimer(T, &d2, 0, nullptr, nullptr, FALSE);   /* the event path cancelled it */
    check("  ...after an event wake the cancelled timer is reusable", WaitForSingleObject(T, 200) == WAIT_OBJECT_0);
    check("passivity: guest memory changed only by the test's own writes",
          [&] { reset(5); w16(HD + 0x40 + 16 + 2, 4); const uint64_t a = sum(); r = step(nullptr); return sum() == a; }());
    (void)c0;
    /* 13. stress */
    reset(1); w16(HD + 0x40 + 16 + 2, 0);
    g_stop = 0; g_cursor = 0;
    HANDLE pt = CreateThread(NULL, 0, producer, NULL, 0, NULL);
    int early = 0, hang = 0; uint64_t res[5] = {0}; double worst = 0; int spurious = 0;
    double lat[20001]; int nl = 0;
    for (uint32_t tgt = 1; tgt <= 20000; tgt++) {
        w32(OBJ + 0x10, tgt);
        const double t0w = now_ms();
        uint32_t spin = 0;
        for (;;) {   /* the guest loop: its own predicate, then the step */
            if (jw_eval(mem, OBJ, Q, &q, &hd, row) != JW_OPEN) break;
            if (now_ms() - t0w > 5000) { hang++; break; }
            if (spin++ < 64) { SwitchToThread(); continue; }
            const int x = cw_wait(&S, mem, OBJ, Q, HD, T, 1000 /* 100 us */, nullptr);
            res[x]++;
            if (x == CW_EVENT && jw_eval(mem, OBJ, Q, &q, &hd, row) == JW_OPEN) spurious++;
        }
        if ((LONG)tgt > g_cursor) early++;
        const double l = now_ms() - g_commit_ms[tgt];
        if (g_commit_ms[tgt] > 0) { lat[nl++] = l; if (l > worst) worst = l; }
    }
    g_stop = 1; WaitForSingleObject(pt, INFINITE);
    qsort(lat, nl, sizeof lat[0], [](const void* a, const void* b) { double x = *(const double*)a, y = *(const double*)b; return x < y ? -1 : x > y; });
    printf("STRESS steps: done-before-wait %llu event %llu timer %llu after-fail %llu fallback %llu; spurious %d; commit->exit p50 %.3f p99 %.3f max %.3f ms\n",
           res[1], res[2], res[3], res[4], res[0], spurious, lat[nl / 2], lat[nl * 99 / 100], worst);
    printf("STRESS hang %d early %d latencies %d\n", hang, early, nl);
    check("stress: 20,000 waits, none hung, none ended before its job's commit", hang == 0 && early == 0 && nl == 20000);
    check("stress: no fallback and no wait failure", res[0] == 0 && res[4] == 0);
    /* 14. cost */
    reset(5); S.armed = 0;
    LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a); for (int i = 0; i < 1000000; i++) cw_watch(&S, HD, mem); QueryPerformanceCounter(&b);
    printf("COST watch unarmed %.1f ns\n", (b.QuadPart - a.QuadPart) * 1e9 / f.QuadPart / 1e6);
    S.armed = 1; S.line = HD; S.q = 1; S.target = 99;
    QueryPerformanceCounter(&a); for (int i = 0; i < 1000000; i++) cw_watch(&S, HD, mem); QueryPerformanceCounter(&b);
    printf("COST watch armed, row below target %.1f ns\n", (b.QuadPart - a.QuadPart) * 1e9 / f.QuadPart / 1e6);
    S.armed = 0;
    w16(HD + 0x40 + 16 + 2, 200); S.target = 5;
    QueryPerformanceCounter(&a);
    for (int i = 0; i < 100000; i++) { S.armed = 1; cw_watch(&S, HD, mem); }   /* CAS + SetEvent */
    QueryPerformanceCounter(&b);
    printf("COST watch signalling (CAS + SetEvent, under the lock in production) %.1f ns\n", (b.QuadPart - a.QuadPart) * 1e9 / f.QuadPart / 1e5);
    WaitForSingleObject(S.evt, 0);
    reset(5); w16(HD + 0x40 + 16 + 2, 5);
    QueryPerformanceCounter(&a); for (int i = 0; i < 100000; i++) cw_wait(&S, mem, OBJ, Q, HD, T, STEP, nullptr); QueryPerformanceCounter(&b);
    printf("COST step already done (no wait) %.1f ns\n", (b.QuadPart - a.QuadPart) * 1e9 / f.QuadPart / 1e5);
    return fails ? 1 : 0;
}
'''

HARN = r'''
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <initializer_list>
#include "sys_ppu_thread.h"
extern "C" {
uint8_t* vm_base = nullptr;
__declspec(thread) ppu_context* g_active_ctx = nullptr;
volatile int g_tl_on = 0;
void ps3_tl_rec(char, uint32_t, uint32_t) {}
uint64_t ps3_tl_us(void) { return 0; }
void gt5p_spin_pause(uint32_t* n);
int gt5p_cwake_sleep(HANDLE timer, LONGLONG step_100ns, void* ret);
void spu_lockline_lock(void);
void spu_lockline_unlock(void);
void spu_coh_notify_write(uint32_t ea);
/* referenced by the real spu_coherency object; never reached here (no SPU holds a reservation, no row log) */
__declspec(thread) uint32_t g_spu_pch[8];
__declspec(thread) unsigned g_spu_pch_n;
static volatile long g_ch_wake_calls;
void spu_ch_wake(void* ctx) { (void)ctx; g_ch_wake_calls++; }
}
ppu_thread_info g_ppu_threads[PPU_THREAD_MAX];
static volatile LONG g_hd_override = -1;
extern "C" uint32_t cellSpurs_wkl_hd_ea(uint32_t wid) { if (g_hd_override >= 0) return (uint32_t)g_hd_override; return wid == 2 ? 0x40000u : 0u; }
enum { OBJ = 0x2000, OBJB = 0x2100, Q = 0x3000, HD = 0x40000, STK = 0x30000, STKB = 0x31000 };
static uint8_t* M;
static void w16(uint32_t a, uint16_t v) { M[a] = v >> 8; M[a + 1] = (uint8_t)v; }
static void w32(uint32_t a, uint32_t v) { for (int i = 0; i < 4; i++) M[a + i] = (uint8_t)(v >> (24 - 8 * i)); }
static void w64(uint32_t a, uint64_t v) { w32(a, (uint32_t)(v >> 32)); w32(a + 4, (uint32_t)v); }
static uint16_t r16(uint32_t a) { return (uint16_t)((M[a] << 8) | M[a + 1]); }
static uint32_t r32(uint32_t a) { return ((uint32_t)M[a] << 24) | (M[a + 1] << 16) | (M[a + 2] << 8) | M[a + 3]; }
static uint64_t r64(uint32_t a) { return ((uint64_t)r32(a) << 32) | r32(a + 4); }
static double now_ms(void) { LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f); return q.QuadPart * 1000.0 / f.QuadPart; }
static volatile LONG g_stop;
/* The guest loop of 0x00C350C0 (independent code), C++ linkage like the lifted function. */
__declspec(noinline) void func_00C350C0(ppu_context* ctx)
{
    uint32_t spin = 0;
    for (;;) {
        const uint32_t obj = (uint32_t)ctx->gpr[31], q = (uint32_t)ctx->gpr[30];
        if ((int64_t)r64(obj + 0x18) < 0) break;
        const uint32_t d = r32(obj + 0x14) - r32(q + 0xDC);
        if (d + 2u > 2u) break;
        const int32_t x = (int32_t)(d + 3u) + r16(q + 0xE0);
        const uint32_t row = r32(q + 0x80) + 0x40 + 16 * (uint32_t)(x % 3);
        uint32_t m = 0xFFFF; for (int kk = 1; kk < 8; kk++) { const uint16_t v = r16(row + 2 * kk); if (v < m) m = v; }
        if (m >= r32(obj + 0x10)) break;
        if (g_stop) break;
        gt5p_spin_pause(&spin);
    }
}
static volatile LONG g_jobs;
static double g_commit_ms[100000];
static DWORD WINAPI producer(void*)
{
    for (LONG j = 1; j < 100000 && !g_stop; j++) {
        LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
        const LONG us = 150 + (LONG)(rand() % 600);   /* the job runs */
        do { QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart < us);
        g_commit_ms[j] = now_ms();
        InterlockedExchange(&g_jobs, j);             /* published first: a waiter can never see the row before it */
        spu_lockline_lock();                         /* the real lock and the real notify path */
        w16(HD + 0x40 + 16 + 2, (uint16_t)j);
        spu_coh_notify_write(HD + 0x40 + 16);
        spu_lockline_unlock();
        Sleep(0);
    }
    return 0;
}
struct G { int slot; uint32_t obj, stk; const char* name; uint32_t caller; double lat_sum; int n, early; double lat[4000]; };
static DWORD WINAPI guest(void* p)
{
    G* g = (G*)p;
    g_ppu_threads[g->slot].state = PPU_THREAD_STATE_RUNNING; g_ppu_threads[g->slot].host_tid = GetCurrentThreadId();
    strcpy(g_ppu_threads[g->slot].name, g->name);
    ppu_context* ctx = (ppu_context*)calloc(1, sizeof(ppu_context));
    ctx->gpr[1] = g->stk; ctx->gpr[30] = Q; ctx->gpr[31] = g->obj;
    g_active_ctx = ctx;
    while (!g_stop && g->n < 4000) {
        const LONG j = g_jobs;
        w64(g->obj + 0x18, 0); w32(g->obj + 0x10, (uint32_t)(j + 1));
        func_00C350C0(ctx);
        if (g_stop) break;
        if ((LONG)g_jobs < j + 1) g->early++;
        const double l = now_ms() - g_commit_ms[j + 1];
        g->lat[g->n++] = l;
    }
    return 0;
}
int main(int argc, char** argv)
{
    const char* sc = argv[1];
    M = (uint8_t*)VirtualAlloc(NULL, 16u << 20, MEM_RESERVE, PAGE_NOACCESS);
    VirtualAlloc(M, 1u << 20, MEM_COMMIT, PAGE_READWRITE);
    vm_base = M;
    for (uint32_t o : { (uint32_t)OBJ, (uint32_t)OBJB }) { w32(o + 0x14, 7); w32(o + 0x2C, Q); }
    w32(Q + 0x80, HD); w32(Q + 0xDC, 7); w16(Q + 0xE0, 1);
    for (int q = 0; q < 4; q++) for (int k = 0; k < 8; k++) w16(HD + 0x40 + 16 * q + 2 * k, k ? 0xFFFF : 0);
    w16(HD + 0x40 + 16 + 2, 0);   /* queue row 1: claim cursor 0 */
    for (uint32_t s : { (uint32_t)STK, (uint32_t)STKB }) {
        w64(s + 0xA0, s == STK ? 0x003E7458ull : 0x00ABCDE0ull); w64(s + 0x90, s + 0x200); w64(s + 0x210, 0x003E89F4ull);
        w64(s + 0x200, s + 0x300); w64(s + 0x310, 0x00291C70ull);
    }
    DWORD old;
    VirtualProtect(M + Q, 0x1000, PAGE_READONLY, &old);
    VirtualProtect(M + STK, 0x2000, PAGE_READONLY, &old);
    if (!strcmp(sc, "badhd")) g_hd_override = 0x40080;
    if (!strcmp(sc, "badtimer")) {
        ppu_context ctx = {}; ctx.gpr[1] = STK; ctx.gpr[30] = Q; ctx.gpr[31] = OBJ;
        g_active_ctx = &ctx;
        g_ppu_threads[1].state = PPU_THREAD_STATE_RUNNING;
        g_ppu_threads[1].host_tid = GetCurrentThreadId(); strcpy(g_ppu_threads[1].name, "9qstY");
        w32(OBJ + 0x10, 1);
        HANDLE not_timer = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        const double before = now_ms();
        const int taken = gt5p_cwake_sleep(not_timer, 1000, (void*)&func_00C350C0);
        const double elapsed = now_ms() - before;
        CloseHandle(not_timer);
        printf("HARN bad-timer taken=%d elapsed=%.3f ms\n", taken, elapsed);
        return taken == 1 && elapsed < 100 ? 0 : 1;
    }
    G a = { 1, OBJ, STK, "9qstY" }, b = { 2, OBJB, STK, "9qstY" };
    if (!strcmp(sc, "badname")) a.name = "gFKsE";
    if (!strcmp(sc, "badcaller")) a.stk = STKB;
    HANDLE p = CreateThread(NULL, 0, producer, NULL, 0, NULL);
    HANDLE ga = CreateThread(NULL, 0, guest, &a, 0, NULL), gb = NULL;
    if (!strcmp(sc, "two")) { Sleep(300); gb = CreateThread(NULL, 0, guest, &b, 0, NULL); }
    Sleep(2500);
    g_stop = 1;
    WaitForSingleObject(ga, 10000); if (gb) WaitForSingleObject(gb, 10000); WaitForSingleObject(p, 10000);
    qsort(a.lat, a.n, sizeof(double), [](const void* x, const void* y) { double u = *(const double*)x, v = *(const double*)y; return u < v ? -1 : u > v; });
    printf("HARN waits=%d early=%d commit->exit p50 %.3f p90 %.3f ms%s\n", a.n, a.early, a.n ? a.lat[a.n / 2] : -1, a.n ? a.lat[a.n * 9 / 10] : -1,
           gb ? (b.n > 0 ? " second-thread-waits" : "") : "");
    fflush(stdout);
    return 0;
}
'''

STUB = r'''
#include <windows.h>
extern "C" volatile int g_cw_on = 0;
extern "C" int gt5p_cwake_sleep(HANDLE, LONGLONG, void*) { return 0; }
'''


def vcenv():
    r = subprocess.run(f'call "{VCVARS}" >nul && set', shell=True, capture_output=True, text=True)
    e = os.environ.copy()
    for line in r.stdout.splitlines():
        k, _, v = line.partition('=')
        if k:
            e[k] = v
    return e


def main():
    pdir = sys.argv[1]
    d = tempfile.mkdtemp(prefix='cwake-', dir=os.path.join(ROOT, 'scratch'))
    env = vcenv()
    for k in list(env):
        if k.startswith(('SPU_', 'GT5P_', 'RSX_')):
            del env[k]
    env['SPU_LOCKLINE_WARN_MS'] = '0'
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok

    inc = [f'-I{os.path.join(ROOT, "src")}', f'-I{RT}\\include', f'-I{RT}\\runtime\\ppu', f'-I{RT}\\runtime\\memory', f'-I{RT}\\runtime\\syscalls']

    def build(name, srcs, extra=(), force=False):
        exe = os.path.join(d, name + '.exe')
        link = ['/link', '/INCREMENTAL:NO'] + (['/FORCE:UNRESOLVED'] if force else [])
        r = subprocess.run([CLANG, '/nologo', '/O2', '-MD', '/EHsc', '/D_CRT_SECURE_NO_WARNINGS', *inc, *extra, *srcs,
                            f'/Fe{exe}', f'/Fo{d}\\', *link], env=env, capture_output=True, text=True)
        if not os.path.exists(exe):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit(f'{name} harness did not build')
        return exe
    try:
        # ---- A
        src = os.path.join(d, 'core.cpp'); open(src, 'w').write(CORE)
        p = subprocess.run([build('core', [src])], env=env, capture_output=True, text=True, timeout=600)
        print(p.stdout.strip())
        if p.returncode:
            print(f'core harness exit {p.returncode:#x}', p.stderr[-2000:]); fails += 1
        # ---- B
        hsrc = os.path.join(d, 'harn.cpp'); open(hsrc, 'w').write(HARN)
        coh = re.search(r'"runtime_spu_coherency_obj": "([^"]+)"', open(os.path.join(pdir, 'build.json')).read()).group(1).replace('\\\\', '\\')
        hexe = build('harn', [hsrc, os.path.join(pdir, 'gt5p_spin.cpp.obj'), os.path.join(pdir, 'gt5p_cwake.cpp.obj'), coh], force=True)

        def run(sc, envs):
            e = dict(env); e.update(envs)
            q = subprocess.run([hexe, sc], env=e, capture_output=True, text=True, timeout=120)
            out = q.stdout + q.stderr
            if q.returncode:
                print(f'{sc}: exit {q.returncode:#x}', out[-1500:])
            m = re.search(r'HARN waits=(\d+) early=(\d+) commit->exit p50 ([\d.-]+) p90 ([\d.-]+)', out)
            return q.returncode, out, (int(m.group(1)), int(m.group(2)), float(m.group(3)), float(m.group(4))) if m else None

        def last_counters(out):
            ls = [l for l in out.splitlines() if l.startswith('[cwake] state=')]
            return ls[-1] if ls else ''
        on = {'GT5P_CWAKE': '1', 'GT5P_CWAKE_THREAD': '9qstY', 'GT5P_CWAKE_CALLER': '003E7458', 'GT5P_CWAKE_WID': '2', 'GT5P_CWAKE_LOG_S': '1'}
        rc, out, off = run('normal', {})
        check(f'off (unset): no [cwake] line, waits complete {off}', rc == 0 and '[cwake]' not in out and off and off[0] > 100 and off[1] == 0)
        for bad, why in (({**on, 'GT5P_CWAKE': '2'}, 'must be 0 or 1'), ({'GT5P_CWAKE': '1'}, 'are required'),
                         ({**on, 'GT5P_CWAKE_CALLER': '3E7459'}, 'bad _CALLER')):
            rc, out, w = run('normal', bad)
            check(f'invalid ({why}): off, waits complete', 'invalid, off' in out and why in out and w and w[0] > 100 and w[1] == 0)
        rc, out, _ = run('badtimer', on)
        check('actual linked wrapper: persistent invalid timer returns a failed step, never legacy fallback',
              rc == 0 and 'HARN bad-timer taken=1' in out and 'timer-after-fail 1' in last_counters(out))
        rc, out, onw = run('normal', on)
        c = last_counters(out)
        ev = int(re.search(r'event (\d+)', c).group(1)) if c else 0
        sig = int(re.search(r'signals (\d+)', c).group(1)) if c else 0
        print('  on counters:', c)
        check(f'on, in scope: bound once on the registered header, events delivered through the real notify path {onw}',
              rc == 0 and out.count('[cwake] bound') == 1 and 'header 00040000' in out and ev > 50 and sig >= ev and onw and onw[1] == 0)
        check(f'on vs off (synthetic, not a game number): commit->exit p50 {off[2]:.3f} -> {onw[2]:.3f} ms', onw[2] < off[2])
        for sc, reason in (('badname', 'thread'), ('badcaller', 'caller'), ('badhd', 'wid')):
            rc, out, w = run(sc, on)
            c = last_counters(out)
            n = int(re.search(rf' {reason}=(\d+)', c).group(1)) if c else 0
            check(f'scope mismatch ({reason}): never bound, falls back with that reason, waits complete {w}',
                  rc == 0 and '[cwake] bound' not in out and n > 0 and w and w[0] > 100 and w[1] == 0)
        rc, out, w = run('two', on)
        c = last_counters(out)
        check(f'two matching threads: ambiguous, everything falls back, waits complete {w}',
              rc == 0 and 'state=2' in c and w and w[1] == 0 and 'second-thread-waits' in out)
        # ---- C
        sp = os.path.join(d, 'stub.cpp'); open(sp, 'w').write(STUB)
        tiers = build('tiers', [os.path.join(ROOT, 'scripts', 'test', 'spin_pause.cpp'), sp], extra=['-DGT5P_CWAKE_BUILD'])
        for mode in ('0', '1'):
            e = dict(env)
            if mode == '0':
                e['GT5P_SPIN_YIELD'] = '0'
            q = subprocess.run([tiers, mode], env=e, capture_output=True, text=True, timeout=30)
            check(f'spin helper tiers with GT5P_CWAKE_BUILD and the wake off (yield {mode})', q.returncode == 0 and 'passed' in q.stdout)
        prev = os.path.join(d, 'spin_prev.cpp')
        open(prev, 'wb').write(subprocess.run(['git', '-C', ROOT, 'show', 'b92ee10:src/gt5p_spin.cpp'], capture_output=True).stdout)
        secs = []
        for name, s in (('prev', prev), ('now', os.path.join(ROOT, 'src', 'gt5p_spin.cpp'))):
            obj = os.path.join(d, name + '.obj')
            subprocess.run([CLANG, '/nologo', '/O2', '-MD', '/EHsc', *inc, '/c', s, f'/Fo{obj}'], env=env, check=True, capture_output=True)
            dis = subprocess.run([OBJDUMP, '-d', obj], check=True, capture_output=True, text=True).stdout
            secs.append([l for l in dis.splitlines()[2:] if l.strip()])
        n_ins = sum(1 for l in secs[0] if re.match(r'^\s+[0-9a-f]+: ', l))
        check(f'off path: gt5p_spin.cpp without the macro disassembles identically to the previous source ({n_ins} instructions)',
              secs[0] == secs[1] and n_ins > 50)
        inv = subprocess.run([sys.executable, os.path.join(HERE, 'lockline_inversion.py')], env=env, capture_output=True, text=True, timeout=600)
        print('\n'.join('  ' + l for l in inv.stdout.strip().splitlines()[-4:]))
        check('lockline_inversion.py (Phase 42 protection) passes', inv.returncode == 0)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('cwake: all PASS')


if __name__ == '__main__':
    main()
