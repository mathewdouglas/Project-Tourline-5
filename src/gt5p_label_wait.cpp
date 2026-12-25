/* A car geometry job (workload 4) that finds its vertex ring full waits until the RSX has read further.
 * It fetches the label that says how far the RSX is, then reads its clock 2,400 times, and starts again.
 * Here that took 60 us of a CPU each time, and after 300 us the lane slept blindly for 500 us
 * (SPU_DEC_WAIT_US). Now the lane looks at the label itself for a few microseconds and then sleeps until the
 * walker or the preparation thread writes it (rsx_commands.c, rsx_d3d12_backend.c).
 *
 * Off by default: no gain in a crowded race, neither with 8 CPUs nor with all (docs/progress-gt5.md).
 * SPU_LABEL_WAIT=0 (default)  reads the clock, as the game does;  1: as above
 *               =2            also logs every 5 s how often and how long
 *               =3            follows GT5P_AB (gt5p_ab.cpp)
 *
 * The hook sits at the head of the delay loop (spu_native_hooks in config/targets.json) and leaves the registers
 * as the loop does. A label that nobody announces costs one timeout of a millisecond or two, never a hang. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <intrin.h>

#include "../spu/spu_context.h"

#pragma comment(lib, "synchronization.lib")

extern "C" uint8_t* vm_base;
extern "C" volatile int g_ps3_ab;                                   /* spu_coherency.c */
extern "C" volatile long g_ps3_label_waiters;                       /* rsx_commands.c: lanes asleep on a label */
extern "C" void (*g_ps3_label_wake)(uint32_t ea);                   /* rsx_commands.c: called after a label is written */
extern "C" u128 spu_rdch(spu_context* ctx, uint32_t channel);

namespace {
int s_mode = -1;
volatile long long s_n, s_slept, s_late, s_wakes, s_ticks;

void wake(uint32_t ea)
{
    if (s_mode == 2) _InterlockedIncrement64(&s_wakes);
    WakeByAddressAll(vm_base + ea);
}

void say()
{
    static volatile long long at; static double hz;
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    if (hz == 0) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); hz = (double)f.QuadPart; }
    const long long t = at;
    if (!t) { _InterlockedCompareExchange64(&at, q.QuadPart, 0); return; }
    if ((double)(q.QuadPart - t) < 5 * hz || _InterlockedCompareExchange64(&at, q.QuadPart, t) != t) return;
    fprintf(stderr, "[label-wait] %lld waits, %lld slept, %lld timed out, %lld wakes, %.1f ms in %.1f s\n",
            _InterlockedExchange64(&s_n, 0), _InterlockedExchange64(&s_slept, 0), _InterlockedExchange64(&s_late, 0),
            _InterlockedExchange64(&s_wakes, 0), (double)_InterlockedExchange64(&s_ticks, 0) * 1000 / hz, (double)(q.QuadPart - t) / hz);
}
}

/* 1: waited, go on behind the loop. 0: run the loop. */
extern "C" int gt5p_label_wait(spu_context* ctx, int)
{
    if (s_mode < 0) {
        const char* e = getenv("SPU_LABEL_WAIT");
        const int m = e && *e ? atoi(e) : 0;
        if (m) g_ps3_label_wake = wake;
        s_mode = m;
    }
    if (!s_mode || (s_mode == 3 && g_ps3_ab == 0)) return 0;
    const uint32_t ea = ctx->mfc_eal, lsa = ctx->mfc_lsa & 0x3FFFFu;    /* the fetch just before the loop */
    if (ctx->mfc_eah || (ea & 3) || ea < 0x10000u || ea > 0xFFFFFFF0u || ctx->mfc_size < 4 || lsa > 0x3FFFCu) return 0;
    volatile uint32_t* p = (volatile uint32_t*)(vm_base + ea);
    uint32_t was; memcpy(&was, ctx->ls + lsa, 4);

    LARGE_INTEGER a{}, b;
    if (s_mode == 2) QueryPerformanceCounter(&a);
    const unsigned long long t0 = __rdtsc();
    while (*p == was && __rdtsc() - t0 < 12000) _mm_pause();            /* about 4 us */
    if (*p == was) {
        _InterlockedIncrement(&g_ps3_label_waiters);
        const BOOL ok = WaitOnAddress(p, &was, 4, 1);
        _InterlockedDecrement(&g_ps3_label_waiters);
        if (s_mode == 2) { _InterlockedIncrement64(&s_slept); if (!ok) _InterlockedIncrement64(&s_late); }
    }
    if (s_mode == 2) {
        QueryPerformanceCounter(&b);
        _InterlockedIncrement64(&s_n); _InterlockedExchangeAdd64(&s_ticks, b.QuadPart - a.QuadPart);
        say();
    }
    ctx->gpr[4] = ctx->gpr[5];
    ctx->gpr[3] = spu_rdch(ctx, SPU_RdDec);
    memset(&ctx->gpr[58], 0xFF, sizeof ctx->gpr[58]);      /* the count is reached */
    return 1;
}
