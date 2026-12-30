/* What the log says about long pictures.
 *
 * "It stutters" used to reach us without a word about why. While a race runs
 * this keeps the time between pictures, and once a minute (and when the race
 * ends) writes one [pace] line: how even they came, how busy the PC was, and
 * the three longest with what went on meanwhile. The words name what the
 * numbers point to; the numbers are there to judge it by.
 *
 * A picture costs three questions to Windows, a few microseconds.
 *
 *   GT5P_PACE_LOG  1 (default); 0 off; 2 also writes every long picture at once
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <intrin.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "gt5p_pacelog.h"

extern "C" int gt5p_patches_in_race(void);                  /* gt5p_patches.cpp */
extern "C" volatile double g_rsx_gpu_ms_last;               /* d3d12/scene.inc */
extern "C" void rsx_d3d12_pace_counters(uint64_t out[4]);   /* d3d12/draw_keys.inc */
extern "C" unsigned long long cellAudio_dry_count(void);    /* cellAudio.c */

namespace {

gt5p_pace s_pace;
int s_mode = -1;

struct Clock { uint64_t idle, own; };
DWORD_PTR s_cpus;   /* the processors this game may use: only they say whether it is short of any */
Clock clock_now()
{
    Clock c = {};
    ULONG64 v[64]; ULONG n = sizeof v;
    if (QueryIdleProcessorCycleTime(&n, v)) for (ULONG i = 0; i < n / sizeof(ULONG64); i++) if (s_cpus >> i & 1) c.idle += v[i];
    ULONG64 own = 0;
    if (QueryProcessCycleTime(GetCurrentProcess(), &own)) c.own = own;
    return c;
}

void write_minute()
{
    char line[1200];
    if (!s_pace.report(line, sizeof line)) return;
    SYSTEM_POWER_STATUS p; MEMORYSTATUSEX m; m.dwLength = sizeof m;
    const char* power = GetSystemPowerStatus(&p) && p.ACLineStatus == 0 ? "on battery, " : "";
    GlobalMemoryStatusEx(&m);
    fprintf(stderr, "[pace] %s; %s%.1f GB of memory left\n", line, power, (double)m.ullAvailPageFile / 1073741824.0);
}

} // namespace

extern "C" void gt5p_pacelog_frame(void)
{
    if (s_mode < 0) { const char* e = getenv("GT5P_PACE_LOG"); s_mode = e ? atoi(e) : 1; }
    if (s_mode <= 0) return;
    static LARGE_INTEGER f, q0; static uint64_t c0, k0[4]; static unsigned long long a0; static Clock w0; static bool running;
    static int ncpu;
    if (!gt5p_patches_in_race()) {
        if (running) { write_minute(); running = false; }
        return;
    }
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    const uint64_t c = __rdtsc();
    if (!ncpu) {
        QueryPerformanceFrequency(&f);
        DWORD_PTR all = 0;
        if (!GetProcessAffinityMask(GetCurrentProcess(), &s_cpus, &all) || !s_cpus) s_cpus = ~(DWORD_PTR)0;
        const int have = (int)GetActiveProcessorCount(0);
        for (int i = 0; i < 64 && i < have; i++) ncpu += (int)(s_cpus >> i & 1);
        if (ncpu < 1) ncpu = 1;
    }
    const Clock w = clock_now();
    uint64_t k[4]; rsx_d3d12_pace_counters(k);
    const unsigned long long a = cellAudio_dry_count();
    if (running) {
        const double cyc = (double)(c - c0) * ncpu;
        gt5p_pace::Picture x;
        x.ms = (double)(q.QuadPart - q0.QuadPart) * 1000.0 / (double)f.QuadPart;
        x.free = cyc > 0 ? (double)(w.idle - w0.idle) / cyc : 0;
        x.own = cyc > 0 ? (double)(w.own - w0.own) / cyc : 0;
        x.gpu = g_rsx_gpu_ms_last;
        x.wait = (double)(k[0] - k0[0]) / 1000.0;
        x.built = (unsigned)(k[1] - k0[1]);
        x.mb = (double)(k[2] - k0[2]) / 1048576.0;
        x.dry = (unsigned)(a - a0);
        const bool longer = s_pace.add(x);
        if (longer && s_mode >= 2) { char t[300]; gt5p_pace::describe(x, t, sizeof t); fprintf(stderr, "[pace] long picture: %s\n", t); }
        if (s_pace.seconds() >= 60.0) write_minute();
    } else s_pace.start();
    running = true;
    q0 = q; c0 = c; w0 = w; memcpy(k0, k, sizeof k0); a0 = a;
}
