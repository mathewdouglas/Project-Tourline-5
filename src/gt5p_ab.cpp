/* GT5P_AB=<seconds>[,1]: compare a setting inside one race (tests only, off by default).
 *
 * From the start of a race g_ps3_ab changes between 0 and 1 every <seconds>, beginning with 0, or with 1 for
 * ",1". A second run the other way round then has both states at the same place of the race, which matters: the
 * scene changes far more from one stretch to the next than most settings do. Each stretch is logged without its
 * first 0.4 s:
 *   [ab] k=<stretch> s=<state> fps=.. mcyc=<million CPU cycles a picture> ms=<CPU ms a picture> n=<pictures>
 * scripts/diag/ab_pairs.py compares two such logs. Settings that follow g_ps3_ab: GT5P_RT_SAVE=3,
 * SPU_COH_ACK_STRIPES=3, GT5P_SPU_PM_CHAIN=3, GT5P_SPU_MERGE=3, GT5P_MIRROR_DETAIL=40,3.
 *
 * GT5P_SPU_MERGE=1 (default) the merged blocks of scripts/spu_w6_merge.py's TARGETS_SWITCHED;  0: one by one, as before
 */
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>

extern "C" volatile int g_ps3_ab;                   /* spu_coherency.c; -1: no test */
extern "C" int gt5p_patches_in_race(void);          /* gt5p_patches.cpp */

static const int s_merge = [] { const char* e = getenv("GT5P_SPU_MERGE"); return e && *e ? atoi(e) : 1; }();
extern "C" { volatile int g_gt5p_spu_merge = s_merge != 0; }

/* Once per picture shown, on the present thread. */
extern "C" void gt5p_ab_frame(void)
{
    static double len = -1; static int inv;
    if (len < 0) {
        const char* e = getenv("GT5P_AB"); len = e ? atof(e) : 0;
        if (len > 0 && len < 1) len = 1;
        const char* c = e ? strchr(e, ',') : nullptr; inv = c && c[1] == '1';
    }
    if (len == 0) return;
    static double start = -1, t0, c0, m0; static int k = -1, n;
    if (!gt5p_patches_in_race()) { start = -1; k = -1; g_ps3_ab = -1; if (s_merge == 3) g_gt5p_spu_merge = 1; return; }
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
        if (s_merge == 3) g_gt5p_spu_merge = g_ps3_ab;
    }
    if (t - start - k * len < 0.4) return;
    if (!n++) { t0 = t; cost(c0, m0); }
}
