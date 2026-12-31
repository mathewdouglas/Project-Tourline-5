/* GT5P_AB=<seconds>[,1]: compare a setting inside one race (tests only, off by default).
 *
 * From the start of a race g_ps3_ab changes between 0 and 1 every <seconds>, beginning with 0, or with 1 for
 * ",1". A second run the other way round then has both states at the same place of the race, which matters: the
 * scene changes far more from one stretch to the next than most settings do. Each stretch is logged without its
 * first 0.4 s:
 *   [ab] k=<stretch> s=<state> fps=.. mcyc=<million CPU cycles a picture> ms=<CPU ms a picture> n=<pictures>
 * scripts/diag/ab_pairs.py compares two such logs.
 *
 * GT5P_AB=<pictures>f[,<left out>]: the answer from one run, for settings that act at once (gt5p_ab_live.h). "8f" changes
 * the state every 8 pictures in random order and leaves the first 3 of each block out. Every 5 s, all races so far:
 *   [ab] live: on against off: fps +1.32% +- 0.71, cycles -1.95% +- 0.52, 412 pairs, 3 left out for a stutter (off 1, on 2)
 * The limits are for 95%. Below about 60 pairs do not trust them. Run without vsync or a frame limit. A setting that
 * is slower than 3 pictures, such as GT5P_RT_SAVE, needs the first form.
 * GT5P_AB_ARMS=<n>: n settings in one race, each against "off", pair by pair in turn (g_ps3_ab_arm = 1..n while the
 * state is 1); RSX_STAGE_DELAY=ab: uses it. One more line per setting, "[ab] arm <k>: ..".
 *
 * Settings that follow g_ps3_ab: GT5P_RT_SAVE=3,
 * SPU_COH_ACK_STRIPES=3, GT5P_SPU_PM_CHAIN=3, GT5P_SPU_MERGE=3, GT5P_MIRROR_DETAIL=40,3, SPU_SMC_RUNS=3,
 * SPU_IRQ_LJ=3, GT5P_W4_CULL_P3=3, RSX_PREP_ZPASS=3, GT5P_REPORT_VIDEO=3, PS3_PPU_PRIO_REST=3 (off: idle, on: below normal).
 *
 * GT5P_SPU_MERGE=1 (default) the merged blocks of scripts/spu_w6_merge.py's TARGETS_SWITCHED;  0: one by one, as before
 */
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>

#include "gt5p_ab_live.h"

extern "C" volatile int g_ps3_ab;                   /* spu_coherency.c; -1: no test */
extern "C" volatile int g_ps3_ab_arm;               /* rsx_commands.c */
extern "C" int gt5p_patches_in_race(void);          /* gt5p_patches.cpp */

static const int s_merge = [] { const char* e = getenv("GT5P_SPU_MERGE"); return e && *e ? atoi(e) : 1; }();
extern "C" { volatile int g_gt5p_spu_merge = s_merge != 0; }

extern "C" void ppu_thread_set_prio_rest(int level);   /* sys_ppu_thread.c */
static const bool s_prio_rest_ab = [] { const char* e = getenv("PS3_PPU_PRIO_REST"); return e && !strcmp(e, "3"); }();
static void followers(int v)
{
    if (s_merge == 3) g_gt5p_spu_merge = v;
    if (s_prio_rest_ab) ppu_thread_set_prio_rest(v ? THREAD_PRIORITY_BELOW_NORMAL : THREAD_PRIORITY_IDLE);
}
static void set_state(int v) { g_ps3_ab = v; followers(v); }

static void live_frame(int len, int skip)
{
    static ab_live a; static bool in; static double said;
    LARGE_INTEGER q, f; ULONG64 cy = 0;
    QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f);
    const double t = (double)q.QuadPart * 1000.0 / (double)f.QuadPart;
    if (!a.len) a.init(len, skip, (unsigned)q.QuadPart);
    static const int arms = [] { const char* e = getenv("GT5P_AB_ARMS"); const int n = e ? atoi(e) : 0; return n > 8 ? 8 : n; }();
    static ab_sum at[8], ac[8];
    const bool race = gt5p_patches_in_race() != 0;
    if (!race && !in) return;
    if (race && !in) { a.restart(); said = t; }
    if (race) { QueryProcessCycleTime(GetCurrentProcess(), &cy); 
        const int n = a.time.n, k = g_ps3_ab_arm - 1, s = a.picture(t, (double)cy * 1e-6);
        if (arms > 0) { if (a.time.n > n && k < arms) { at[k].add(a.lt); ac[k].add(a.lc); } g_ps3_ab_arm = a.pairs % arms + 1; }
        set_state(s); }
    else { g_ps3_ab = -1; followers(1); }
    if (a.time.n && (t - said > 5000 || !race)) {
        said = t;
        fprintf(stderr, "[ab] live: on against off: fps %+.2f%% +- %.2f, cycles %+.2f%% +- %.2f, %d pairs, %d left out for a stutter (off %d, on %d)\n",
                a.fps(), 100 * a.time.range(), a.cycles(), 100 * a.cyc.range(), a.time.n, a.hitch[0] + a.hitch[1], a.hitch[0], a.hitch[1]);
        for (int k = 0; k < arms; k++)
            fprintf(stderr, "[ab] arm %d: picture time %+.2f%% +- %.2f, cycles %+.2f%% +- %.2f, %d pairs\n", k + 1,
                    ab_live::pct(at[k].m), 100 * at[k].range(), ab_live::pct(ac[k].m), 100 * ac[k].range(), at[k].n);
    }
    in = race;
}

/* Once per picture shown, on the present thread. */
extern "C" void gt5p_ab_frame(void)
{
    static double len = -1; static int inv, live, skip = 3;
    if (len < 0) {
        const char* e = getenv("GT5P_AB"); len = e ? atof(e) : 0;
        const char* c = e ? strchr(e, ',') : nullptr; inv = c && c[1] == '1';
        const char* p = e ? strchr(e, 'f') : nullptr;
        if (p && len >= 1) { live = (int)len; if (c) skip = atoi(c + 1) > 0 ? atoi(c + 1) : 1; }
        else if (len > 0 && len < 1) len = 1;
    }
    if (len == 0) return;
    if (live) { live_frame(live, skip); return; }
    static double start = -1, t0, c0, m0; static int k = -1, n;
    if (!gt5p_patches_in_race()) { start = -1; k = -1; g_ps3_ab = -1; followers(1); return; }
    const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (start < 0) { start = t; k = -1; }
    auto cost = [&](double& ms, double& mc) {
        FILETIME a, b, x, u; ULONG64 cy = 0;
        auto v = [](const FILETIME& f) { return (double)(((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime) * 1e-4; };
        ms = GetProcessTimes(GetCurrentProcess(), &a, &b, &x, &u) ? v(x) + v(u) : 0;
        mc = QueryProcessCycleTime(GetCurrentProcess(), &cy) ? (double)cy * 1e-6 : 0;
    };
    const int now = (int)((t - start) / len);
    if (now != k) {
        if (k >= 0 && n > 10) {
            double c, m; cost(c, m); const int p = n - 1;
            fprintf(stderr, "[ab] k=%d s=%d fps=%.2f mcyc=%.2f ms=%.2f n=%d\n", k, g_ps3_ab, p / (t - t0), (m - m0) / p, (c - c0) / p, p);
        }
        k = now; n = 0; g_ps3_ab = (k & 1) ^ inv;
        followers(g_ps3_ab);
    }
    if (t - start - k * len < 0.4) return;
    if (!n++) { t0 = t; cost(c0, m0); }
}
