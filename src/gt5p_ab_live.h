/* The arithmetic of GT5P_AB=<n>f (gt5p_ab.cpp): one setting, both ways, inside one race.
 *
 * The scene a second later costs more or less than any setting does, the one a tenth of a second later hardly.
 * So the setting changes every few pictures: two blocks make a pair, one of each state in random order, and only
 * the two halves of a pair are compared. In races recorded without any switch, 20 s of 8-picture blocks were off
 * by 1.9% (95%), 60-picture blocks by 5.7%. The first pictures of a block are left out: the pipeline still holds
 * work begun in the other state. A setting that needs longer than that to act cannot be measured this way.
 */
#ifndef GT5P_AB_LIVE_H
#define GT5P_AB_LIVE_H
#include <math.h>

struct ab_sum {
    int n; double m, q;
    void add(double v) { n++; const double d = v - m; m += d / n; q += d * (v - m); }
    double range() const { return n > 1 ? 2 * sqrt(q / (n - 1) / n) : 0; }      /* 95% */
};

struct ab_live {
    int len, skip;                      /* pictures in a block; left out at its start */
    unsigned rnd;
    int  i, half, first;                /* picture in the block, half of the pair, state of the first half */
    double t0, c0, tp, worst, dt[2], dc[2];     /* dt, dc, hit: by state */
    bool hit[2];
    ab_sum time, cyc;                   /* log(on / off) of a picture's time and cycles */
    double lt, lc;                      /* the newest pair's two values */
    int  pairs;                         /* pairs begun */
    int  hitch[2];                      /* pairs left out for a stutter, by the state it was in */

    void init(int n, int drop, unsigned seed) {
        *this = ab_live(); len = n < drop + 2 ? drop + 2 : n; skip = drop;   /* drop >= 1 */ rnd = seed | 1; restart();
    }
    void restart() { i = half = 0; flip(); }                    /* the totals stay: several races add up */
    void flip() { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; first = rnd >> 16 & 1; pairs++; }
    int  state() const { return first ^ half; }

    /* A picture was shown at t (ms), with c cycles used so far. Returns the state from here on. */
    int picture(double t, double c) {
        if (i == skip) { t0 = tp = t; c0 = c; worst = 0; }
        else if (i > skip) { if (t - tp > worst) worst = t - tp; tp = t; }
        if (i++ < len) return state();
        const int s = state(), n = len - skip;                  /* the last picture of a block starts the next one */
        dt[s] = (t - t0) / n; dc[s] = (c - c0) / n;
        hit[s] = worst > 25 && worst > 3 * (t - t0 - worst) / (n - 1);   /* a stutter: against the rest of the block */
        i = 1;
        if (!half) { half = 1; return state(); }
        half = 0;
        if (hit[0] || hit[1]) { hitch[0] += hit[0]; hitch[1] += hit[1]; }
        else if (dt[0] > 0 && dt[1] > 0) { time.add(lt = log(dt[1] / dt[0])); lc = 0; if (dc[0] > 0 && dc[1] > 0) cyc.add(lc = log(dc[1] / dc[0])); }
        flip(); return state();
    }
    static double pct(double l) { return 100 * (exp(l) - 1); }
    double fps() const { return pct(-time.m); }
    double cycles() const { return pct(cyc.m); }
};
#endif
