/* Lock-line probe: per-thread accounting (diagnostic, default off, private builds only).
 *
 * Shared by the runtime's instrumented lock (patches/experiments/lockline-prof/runtime.patch, compiled into
 * runtime/spu/spu_coherency.c) and the window controller (src/gt5p_llprof.cpp, not in CMake). Plain C.
 *
 * Every thread that takes g_lockline while the probe is armed gets one slot of g_llp_threads (assigned before
 * it tries the lock, never freed, LLP_THREADS at most; later threads count in g_llp_unslotted). Only that
 * thread writes its slot. Nothing here prints, allocates or takes another lock; all accounting into the table
 * runs after the lock is released. Units are TSC ticks (rdtsc) and, for CPU, QueryThreadCycleTime cycles.
 *
 * Per acquisition, keyed by (call site = return address into the caller of spu_lockline_lock, workload id the
 * thread was running + 1, 0 = not a SPURS lane or idle):
 *   wait   = TSC from the first exchange to the successful one (0 when the first exchange wins);
 *   hold   = TSC from acquisition to just before the releasing exchange;
 *   spins  = pause iterations, yields = SwitchToThread calls, sleeps = Sleep(1) calls of the production loop;
 *   wait CPU, contended acquisitions only: QueryThreadCycleTime from just after the first failed exchange to
 *   just after release, so it is wait + hold CPU (+ the two calls). Reported as bounds: upper = that,
 *   lower = that - hold TSC (hold wall time bounds hold CPU from above).
 * A contended acquisition also records the first holder it saw (owner tid + owner site, read racily and
 * re-checked; a changed or zero owner is counted as a transition, not attributed).
 */
#ifndef GT5P_LLPROF_CORE_H
#define GT5P_LLPROF_CORE_H
#include <stdint.h>

#define LLP_THREADS 192
#define LLP_SITES 256      /* per thread, open addressing */
#define LLP_PROBE 16
#define LLP_PAIRS 128
#define LLP_HB 28          /* log2 TSC buckets: [2^b, 2^(b+1)), last open */
#define LLP_BT 64          /* sparse backtrace ring per thread */
#define LLP_BTD 4

typedef struct {
    uint64_t site;         /* return address; 0 = empty */
    uint32_t wid1, pad;
    uint64_t n, n_cont, spins, yields, sleeps;
    uint64_t hold, hold_max, wait, wait_max;
    uint64_t cyc_upper, cyc_lower;   /* contended only, see above */
    uint32_t hh[LLP_HB], wh[LLP_HB];
} LlpSite;

typedef struct {
    uint64_t site, blk_site;   /* waiter's site, first holder's site (0 = unknown) */
    uint64_t n, wait;
} LlpPair;

typedef struct {
    uint64_t site, tsc;
    uint32_t wid1, contended;
    uint64_t frame[LLP_BTD];   /* frame[0] = site's function, then its callers */
} LlpBt;

typedef struct {
    volatile long busy;        /* 1 while this thread folds (the controller waits for 0) */
    uint32_t tid;
    uint64_t entered;          /* armed acquisitions started (entered - n = in flight) */
    uint64_t n, n_cont, transitions, site_overflow, pair_overflow;
    uint64_t bt_n;
    LlpSite s[LLP_SITES];
    LlpSite over;              /* sites past the table */
    LlpPair p[LLP_PAIRS];
    LlpBt bt[LLP_BT];
} LlpThread;

typedef struct {               /* per-thread pending state (TLS), only between lock and unlock */
    LlpThread* slot;
    int noslot;
    int active, contended;
    uint32_t wid1;
    uint64_t site, blk_site, acq;
    uint64_t t0, t_acq;
    uint64_t spins, yields, sleeps;
    uint64_t c0;
} LlpTls;

static inline int llp_bucket(uint64_t v)
{
    int b = 0;
    while (v > 1 && b < LLP_HB - 1) { v >>= 1; b++; }
    return b;
}

static inline LlpSite* llp_site(LlpThread* th, uint64_t site, uint32_t wid1)
{
    const uint64_t key = site ^ ((uint64_t)wid1 << 56);
    uint32_t h = (uint32_t)((key >> 3) ^ (key >> 13) ^ (key >> 56)) & (LLP_SITES - 1);
    for (int i = 0; i < LLP_PROBE; i++, h = (h + 1) & (LLP_SITES - 1)) {
        LlpSite* s = &th->s[h];
        if (s->site == site && s->wid1 == wid1) return s;
        if (!s->site) { s->site = site; s->wid1 = wid1; return s; }
    }
    th->site_overflow++;
    return &th->over;
}

static inline void llp_pair(LlpThread* th, uint64_t site, uint64_t blk, uint64_t wait)
{
    uint32_t h = (uint32_t)((site >> 3) ^ (blk >> 5)) & (LLP_PAIRS - 1);
    for (int i = 0; i < 8; i++, h = (h + 1) & (LLP_PAIRS - 1)) {
        LlpPair* p = &th->p[h];
        if (!p->n) { p->site = site; p->blk_site = blk; }
        if (p->site == site && p->blk_site == blk) { p->n++; p->wait += wait; return; }
    }
    th->pair_overflow++;
}

/* Fold one finished acquisition (t_rel = TSC before release, c1 = thread cycles after release, contended only). */
static inline void llp_fold(LlpThread* th, const LlpTls* t, uint64_t t_rel, uint64_t c1)
{
    th->busy = 1;
    th->n++;
    LlpSite* s = llp_site(th, t->site, t->wid1);
    const uint64_t hold = t_rel - t->t_acq;
    s->n++; s->hold += hold; if (hold > s->hold_max) s->hold_max = hold; s->hh[llp_bucket(hold)]++;
    if (t->contended) {
        const uint64_t wait = t->t_acq - t->t0;
        th->n_cont++;
        s->n_cont++; s->wait += wait; if (wait > s->wait_max) s->wait_max = wait; s->wh[llp_bucket(wait)]++;
        s->spins += t->spins; s->yields += t->yields; s->sleeps += t->sleeps;
        const uint64_t cyc = c1 > t->c0 ? c1 - t->c0 : 0;
        s->cyc_upper += cyc; s->cyc_lower += cyc > hold ? cyc - hold : 0;
        if (!t->blk_site) th->transitions++;
        llp_pair(th, t->site, t->blk_site, wait);
    } else {
        s->wh[0]++;
    }
    th->busy = 0;
}
#endif
