"""The game's clock follows the monitor (libs/video/rsx_display_lock.h), against a simulated screen.

    python scripts/test/display_lock.py [--runtime DIR]

A clock, a game that needs some time after each tick (with noise and hitches), a graphics card, a swap chain of three
and a monitor of its own rate. Ten minutes each, with the clock free and following.
"""
import argparse, os, pathlib, shutil, subprocess, sys, tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#include <stdio.h>
#include <stdlib.h>
#include "libs/video/rsx_display_lock.h"
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
static unsigned long long rs = 1; static double rnd(void) { rs = rs * 6364136223846793005ull + 1442695040888963407ull; return (double)(rs >> 33) / 2147483648.0; }
typedef struct { double repeats, wait, worst, fps, lo, hi; } Res;      /* repeats a minute, mean and 99 % wait, the clock's range */
static double done[60000], call[60000]; static unsigned need[60000]; static float waits[60000];
static int cmp(const void* a, const void* b) { const float x = *(const float*)a, y = *(const float*)b; return (x > y) - (x < y); }
/* work: ms from the tick to the present call; noise: its spread; hitch: frames between hitches of 60 ms, 0 none */
static Res run(double hz, int follow, double work, double noise, double gpu, int hitch, double heavy)
{
    static DisplayLock d; dl_reset(&d);
    const double P = 1000.0 / hz; double period = DL_BASE, tick = 0, free_at = 0, end = 600000, lo = 99, hi = 0;
    int n = 0, shown = 0, nw = 0; unsigned refresh = 100, last_ref = 0; double vs = 3.7; unsigned rep = 0; double warm = 60000; unsigned want_ref = 1;
    { const double m = DL_BASE / P; want_ref = (unsigned)(m + 0.5); if (!want_ref) want_ref = 1; }
    Res r = { 0 }; double sum = 0;
    while (tick < end) {
        /* the game's next frame: starts at the tick, one after the other */
        double start = tick > free_at ? tick : free_at, w = work + noise * (rnd() + rnd() + rnd() - 1.5) * 1.15;
        if (hitch && n && n % hitch == 0) w += 60;
        if (heavy > 0 && tick > 200000 && tick < 260000) w += heavy;
        double c = start + w;
        /* the swap chain: three pictures, the one on the screen included */
        for (;;) {
            while (vs <= c) {                              /* the screen's refreshes up to the call */
                if (shown < n && done[shown] <= vs && refresh - last_ref >= need[shown]) {
                    if (vs > warm) { waits[nw++] = (float)(vs - call[shown]); sum += vs - call[shown]; if (shown && last_ref && refresh - last_ref > want_ref) rep++; }
                    if (follow && last_ref) dl_late(&d, refresh - last_ref > want_ref);
                    last_ref = refresh; shown++;
                    if (follow) { const double p = dl_shown(&d, (unsigned)shown, refresh, refresh, vs, gpu); period = p > 0 ? p : DL_BASE; if (vs > warm) { if (period < lo) lo = period; if (period > hi) hi = period; } }
                }
                vs += P; refresh++;
            }
            if (n - shown < 3) break;
            c = vs + 0.01;                                 /* full: the call waits for a refresh */
        }
        need[n] = follow ? dl_sync(&d) : 1; call[n] = c; done[n] = (n && done[n - 1] > c ? done[n - 1] : c) + gpu * (0.9 + 0.2 * rnd());
        n++;
        if (follow) dl_present(&d, (unsigned)n, c);
        free_at = c - work > start ? c - work : start;     /* the stages overlap */
        tick += period;
        while (free_at - tick > 0.3 * period) tick += period;     /* recordings: the game loses the frames of a hitch */
    }
    qsort(waits, (size_t)nw, sizeof waits[0], cmp);
    r.repeats = rep * 60000.0 / (end - warm); r.wait = sum / nw; r.worst = waits[nw * 99 / 100]; r.fps = nw * 1000.0 / (end - warm); r.lo = lo; r.hi = hi;
    return r;
}
int main(void)
{
    static const double hz[] = { 59.88, 59.93, 59.94, 59.951, 59.973, 60.0, 60.02, 119.88, 119.98, 120.0, 143.86, 240.0 };
    static const struct { double work, noise, gpu; int hitch; const char* n; } load[] = {
        { 22, 1.7, 5, 0, "light" }, { 26, 1.7, 11, 3000, "a hitch every 50 s" }, { 26, 3.0, 14, 1200, "busy, a hitch every 20 s" } };
    printf("%-8s %-26s %-34s %s\n", "monitor", "load", "free: repeats/min, wait, 99 %", "following");
    for (unsigned l = 0; l < 3; l++) for (unsigned i = 0; i < sizeof hz / sizeof *hz; i++) {
        const Res a = run(hz[i], 0, load[l].work, load[l].noise, load[l].gpu, load[l].hitch, 0), b = run(hz[i], 1, load[l].work, load[l].noise, load[l].gpu, load[l].hitch, 0);
        printf("%-8.3f %-26s %5.2f %6.1f %6.1f %15s %5.2f %6.1f %6.1f\n", hz[i], load[l].n, a.repeats, a.wait, a.worst, "", b.repeats, b.wait, b.worst);
        const double hitches = load[l].hitch ? 3600.0 / load[l].hitch : 0;
        if (hz[i] > 140 && hz[i] < 150) { CHECK(b.lo == DL_BASE && b.hi == DL_BASE); continue; }     /* no multiple: untouched */
        if (hz[i] < 70) { CHECK(b.repeats <= hitches * 1.1 + 0.15); CHECK(b.wait < load[l].gpu + 16); CHECK(b.wait < a.wait + 3); }     /* 60 Hz starts with more room than this screen needs: see DL_SPARE_60 */
        else { CHECK(b.repeats <= a.repeats * 0.1); CHECK(b.wait < a.wait + 10); }      /* the price of evenness there */
        CHECK(b.lo > DL_BASE * 0.991 && b.hi < DL_BASE * 1.009);
        CHECK(b.repeats <= a.repeats + 0.25);
    }
    /* a minute too heavy for 60: the clock keeps the monitor's rate and comes back */
    { const Res b = run(60.0, 1, 26, 1.7, 8, 0, 6); CHECK(b.lo > DL_BASE * 0.991 && b.hi < DL_BASE * 1.009); CHECK(b.wait < 24); printf("a heavy minute: %.2f repeats/min, wait %.1f, 99 %% %.1f\n", b.repeats, b.wait, b.worst); }
    printf(bad ? "FAILED: %d\n" : "PASS\n", bad);
    return bad != 0;
}
"""

ap = argparse.ArgumentParser()
ap.add_argument('--runtime', default=os.environ.get('PS3RECOMP_DIR') or str(REPO / 'scratch' / 'runtime'))
a = ap.parse_args()
cl = shutil.which('clang') or r'C:\Program Files\LLVM\bin\clang.exe'
with tempfile.TemporaryDirectory() as d:
    src, exe = pathlib.Path(d, 't.c'), pathlib.Path(d, 't.exe')
    src.write_text(HARNESS)
    subprocess.run([cl, '-O2', '-Wall', '-Wno-unused-function', '-I', a.runtime, str(src), '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
