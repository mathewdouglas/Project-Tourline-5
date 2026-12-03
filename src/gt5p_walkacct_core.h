/* Exclusive time accounting for the FIFO walk (src/gt5p_walkacct.cpp; private diagnostic builds only).
 *
 * One owner thread (the walker). The walk is partitioned into nonoverlapping categories: at every switch the ticks
 * since the previous switch go to the category that was current, so the categories of one walk sum exactly to the
 * walk's own interval (begin .. end). Nested wrappers switch to their category and back to the caller's on return.
 * Counters are written only by the owner; another thread reads them racily (each 64-bit value atomic). No
 * allocation, no lock, no OS call: one TSC read per switch. */
#pragma once
#include <stdint.h>

enum {
    WA_OUTSIDE = 0,   /* not inside a walk (never accumulated) */
    WA_RESIDUAL,      /* the walk minus the wrapped backend calls: FIFO parsing, method handlers, direct calls */
    WA_DRAW_IX, WA_DRAW_ARR, WA_DRAW_IMM, WA_CLEAR, WA_STATE, WA_TEX, WA_FRAME,
    WA_N
};

struct WaAcct {
    uint64_t ticks[WA_N];      /* exclusive ticks per category */
    uint64_t calls[WA_N];      /* entries per category (WA_RESIDUAL: walks) */
    uint64_t walk_ticks;       /* sum of whole-walk intervals (begin .. end) */
    uint64_t other_thread;     /* wrapped calls made on a thread other than the owner, or outside a walk */
    uint64_t t_last, walk_t0;
    int cur;
    int depth;                 /* nesting depth inside the walk (0 = only the walk itself) */
};

static inline void wa_switch(WaAcct* a, int to, uint64_t now)
{
    a->ticks[a->cur] += now - a->t_last;
    a->t_last = now;
    a->cur = to;
}
static inline void wa_walk_begin(WaAcct* a, uint64_t now)
{
    a->t_last = now; a->cur = WA_RESIDUAL; a->depth = 0; a->calls[WA_RESIDUAL]++;
    a->walk_t0 = now;
}
static inline void wa_walk_end(WaAcct* a, uint64_t now)
{
    wa_switch(a, WA_OUTSIDE, now);
    a->ticks[WA_OUTSIDE] = 0;       /* outside time is not accounted */
    a->walk_ticks += now - a->walk_t0;
}
/* Enter a wrapped call: returns the category to restore on exit. */
static inline int wa_enter(WaAcct* a, int cat, uint64_t now)
{
    const int prev = a->cur;
    wa_switch(a, cat, now);
    a->calls[cat]++; a->depth++;
    return prev;
}
static inline void wa_leave(WaAcct* a, int prev, uint64_t now)
{
    wa_switch(a, prev, now);
    a->depth--;
}
