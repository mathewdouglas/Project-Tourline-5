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

#if defined(GT5P_JOBWAIT_HOOK) + defined(GT5P_CWAKE_BUILD) + defined(GT5P_SPINOBS_BUILD) > 1
#error "GT5P_JOBWAIT_HOOK, GT5P_CWAKE_BUILD and GT5P_SPINOBS_BUILD are separate private builds"
#endif
#ifdef GT5P_JOBWAIT_HOOK
/* Private diagnostic builds only (scripts/diag/jobwait_build.py): the job-list wait recorder, src/gt5p_jobwait.cpp. */
#include <intrin.h>
extern "C" volatile int g_jw_armed;
extern "C" int gt5p_jobwait_pre(void* ret, uint32_t i);
extern "C" void gt5p_jobwait_post(int k, uint32_t i);
static void spin_pause_body(uint32_t* n);
extern "C" __declspec(noinline) void gt5p_spin_pause(uint32_t* n)
{
    if (!g_jw_armed) { spin_pause_body(n); return; }
    const uint32_t i = *n;
    const int k = gt5p_jobwait_pre(_ReturnAddress(), i);
    spin_pause_body(n);
    gt5p_jobwait_post(k, i);
}
static void spin_pause_body(uint32_t* n)
#elif defined(GT5P_CWAKE_BUILD)
/* Private prototype builds only (scripts/diag/cwake_build.py): completion wake, src/gt5p_cwake.cpp. With
 * GT5P_CWAKE unset the timer step below runs exactly as without this macro. */
#include <intrin.h>
extern "C" volatile int g_cw_on;
extern "C" int gt5p_cwake_sleep(HANDLE timer, LONGLONG step_100ns, void* ret);
static thread_local void* t_cw_ret;
static void spin_pause_body(uint32_t* n);
extern "C" __declspec(noinline) void gt5p_spin_pause(uint32_t* n)
{
    t_cw_ret = _ReturnAddress();
    spin_pause_body(n);
}
static void spin_pause_body(uint32_t* n)
#elif defined(GT5P_SPINOBS_BUILD)
/* Private diagnostic builds only (scripts/diag/spinobs_build.py): the spin-wait observer, src/gt5p_spinobs.cpp.
 * It counts this call by site, thread and tier before the unchanged step runs; with GT5P_SPINOBS unset it returns
 * at once. */
#include <intrin.h>
extern "C" void gt5p_spinobs_pause(void* ret, uint32_t i);
static void spin_pause_body(uint32_t* n);
extern "C" __declspec(noinline) void gt5p_spin_pause(uint32_t* n)
{
    gt5p_spinobs_pause(_ReturnAddress(), *n);
    spin_pause_body(n);
}
static void spin_pause_body(uint32_t* n)
#else
extern "C" void gt5p_spin_pause(uint32_t* n)
#endif
{
    static int yield = -1;
    static LONGLONG step_100ns;
    if (yield < 0) {
        const char* s = getenv("GT5P_SPIN_SLEEP_US");
        long us = s ? atol(s) : 100;
        step_100ns = (us < 10 ? 10 : us > 2000 ? 2000 : us) * 10;
        const char* e = getenv("GT5P_SPIN_YIELD");
        yield = !(e && *e == '0');
    }
    const int prof = spin_prof_on();
    ULONG64 c0 = 0; unsigned long long w0 = 0;
    if (prof) { QueryThreadCycleTime(GetCurrentThread(), &c0); w0 = ps3_tl_us(); }
    const uint32_t i = (*n)++;
    if (!yield || i < 32) { _mm_pause(); if (prof) spin_prof_add(0, c0, w0); return; }
    if (i < 64) { SwitchToThread(); if (prof) spin_prof_add(1, c0, w0); return; }
    static thread_local HANDLE timer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) { Sleep(0); return; }
    LARGE_INTEGER due; due.QuadPart = -step_100ns;
    const uint64_t t0 = g_tl_on ? ps3_tl_us() : 0;
#ifdef GT5P_CWAKE_BUILD
    if (!(g_cw_on && gt5p_cwake_sleep(timer, step_100ns, t_cw_ret)))   /* 0: nothing blocked, original step */
#endif
    {
    SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
    WaitForSingleObject(timer, INFINITE);
    }
    if (t0) ps3_tl_rec('Q', i, (uint32_t)(ps3_tl_us() - t0));
    if (prof) spin_prof_add(2, c0, w0);
}
