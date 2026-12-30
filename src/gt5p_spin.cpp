/* Back-edge hook for guest spin waits (scripts/spin_patch.py).
 *
 * Guest PPU threads share two host CPUs (PS3_PPU_PRIO_SCHED=2). A guest loop
 * that waits for an SPU job list by re-reading memory, with no syscall, holds
 * one of them for the whole wait at its host priority; the main thread, at
 * guest priority 2048 (host IDLE), then got no time on it. Here a wait pauses
 * for a few iterations, yields, and then sleeps in short high-resolution
 * steps, so other guest threads run while the SPUs finish. Waking costs at
 * most about one step (GT5P_SPIN_SLEEP_US, default 100, 10..2000).
 * GT5P_SPIN_YIELD=0: pause only, close to the original spin.
 * GT5P_SPIN_KEEP_US=<us> (0, test): goes on yielding for that long before the
 * first sleep; GT5P_SPIN_KEEP_AB=1: only in the second state of GT5P_AB.
 *
 * GT5P_SPIN_PROF=1 (measurement): per host thread, every 5 s, the calls and
 * the thread's own CPU cycles (QueryThreadCycleTime) spent here in each phase
 * (pause, yield, sleep step), and the wall time of the sleep steps
 * ([spin-prof]). The calls themselves stay in the lifted loop, so a loop's
 * whole cost is these plus its re-reads between calls. */
#include <windows.h>
#include <immintrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "ps3emu/timeline.h"   /* PS3_TIMELINE: each sleeping step (kind Q) */

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

static int spin_prof_on(void)
{
    static int v = -1;
    if (v < 0) { const char* e = getenv("GT5P_SPIN_PROF"); v = e && e[0] == '1'; }
    return v;
}
struct SpinProf { unsigned long long n[3], cyc[3], wall_us, last_ms, thr_cyc0; };
static thread_local SpinProf t_sp;
static void spin_prof_add(int phase, unsigned long long c0, unsigned long long w0)
{
    ULONG64 c1 = 0; QueryThreadCycleTime(GetCurrentThread(), &c1);
    t_sp.n[phase]++; t_sp.cyc[phase] += c1 - c0;
    if (phase == 2) t_sp.wall_us += ps3_tl_us() - w0;
    const unsigned long long now = GetTickCount64();
    if (!t_sp.last_ms) { t_sp.last_ms = now; t_sp.thr_cyc0 = c1; return; }
    if (now - t_sp.last_ms < 5000) return;
    const double s = (double)(now - t_sp.last_ms) / 1000.0;
    fprintf(stderr, "[spin-prof] host %lu: pause %llu calls %.0f Mcyc/s, yield %llu calls %.0f Mcyc/s, "
            "sleep %llu steps %.0f Mcyc/s %.0f ms/s wall; thread %.0f Mcyc/s in all\n",
            (unsigned long)GetCurrentThreadId(),
            t_sp.n[0], t_sp.cyc[0] / 1e6 / s, t_sp.n[1], t_sp.cyc[1] / 1e6 / s,
            t_sp.n[2], t_sp.cyc[2] / 1e6 / s, t_sp.wall_us / 1e3 / s, (c1 - t_sp.thr_cyc0) / 1e6 / s);
    t_sp = SpinProf{}; t_sp.last_ms = now; t_sp.thr_cyc0 = c1;
}

extern "C" volatile int g_ps3_ab;   /* spu_coherency.c */
extern "C" void gt5p_spin_pause(uint32_t* n)
{
    static int yield = -1, keep_ab = 0;
    static unsigned long long keep_us;
    static LONGLONG step_100ns;
    if (yield < 0) {
        const char* s = getenv("GT5P_SPIN_SLEEP_US");
        long us = s ? atol(s) : 100;
        step_100ns = (us < 10 ? 10 : us > 2000 ? 2000 : us) * 10;
        const char* e = getenv("GT5P_SPIN_YIELD");
        const char* k = getenv("GT5P_SPIN_KEEP_US");
        keep_us = k ? strtoull(k, nullptr, 10) : 0;
        if (keep_us > 20000) keep_us = 20000;
        const char* a = getenv("GT5P_SPIN_KEEP_AB");
        keep_ab = a && *a == '1';
        yield = !(e && *e == '0');
    }
    const int prof = spin_prof_on();
    ULONG64 c0 = 0; unsigned long long w0 = 0;
    if (prof) { QueryThreadCycleTime(GetCurrentThread(), &c0); w0 = ps3_tl_us(); }
    const uint32_t i = (*n)++;
    if (!yield || i < 32) { _mm_pause(); if (prof) spin_prof_add(0, c0, w0); return; }
    if (i < 64) { SwitchToThread(); if (prof) spin_prof_add(1, c0, w0); return; }
    if (keep_us && (!keep_ab || g_ps3_ab > 0)) {
        static thread_local unsigned long long since;
        const unsigned long long now = ps3_tl_us();
        if (i == 64) since = now;
        if (now - since < keep_us) { SwitchToThread(); if (prof) spin_prof_add(1, c0, w0); return; }
    }
    static thread_local HANDLE timer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) { Sleep(0); return; }
    LARGE_INTEGER due; due.QuadPart = -step_100ns;
    const uint64_t t0 = g_tl_on ? ps3_tl_us() : 0;
    SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
    WaitForSingleObject(timer, INFINITE);
    if (t0) ps3_tl_rec('Q', i, (uint32_t)(ps3_tl_us() - t0));
    if (prof) spin_prof_add(2, c0, w0);
}
