/* Completion wake for one guest job-list wait (prototype, default off, private builds only): the protocol core.
 * Shared verbatim by src/gt5p_cwake.cpp and scripts/test/cwake.py, which drives it with real Windows events,
 * timers and threads. Read-only on guest memory.
 *
 * The guest loop (0x00C350C0, src/gt5p_jobwait_core.h's jw_eval is its predicate) calls gt5p_spin_pause after
 * every failed check. In the sleep phase the helper normally blocks on a 100 us high-resolution timer. Here it
 * blocks on {that same timer, one event}; the event is set by the header line's commit watch when the waited row
 * reaches the target. Successful arms retain the configured timer as the missed-notification fallback; OS
 * scheduling can delay return beyond its nominal expiry. The guest re-checks its predicate after every return.
 *
 * Lost-wake protocol (Dekker between the waiter's arm and the committer's store):
 *   waiter:    ResetEvent; store line/q/target; armed = 1 (Interlocked: full fence); re-read the predicate;
 *              done -> disarm, return (no wait); else set timer, wait {timer, event}; disarm (Interlocked).
 *   committer: (runtime) store the row, then call the watch under the lock-line lock;
 *              watch: full fence; if armed and line matches and min(row) >= target and CAS armed 1 -> 0: SetEvent.
 * Either the waiter's re-read sees the commit, or the watch sees armed == 1 and signals: a commit can never fall
 * between the check and the block unseen. The CAS makes at most one SetEvent per arm. A signal that lands after
 * the waiter already returned (by timer) survives as a stale event: the next arm resets it first, and a SetEvent
 * racing that reset costs one spurious early return (counted), never a missed one.
 * Lifetime: one process-lifetime slot; its event is created once and never closed, so the watch can never touch
 * a closed handle. The watch reads only the slot and the 16-byte row; it allocates nothing, logs nothing, takes no
 * lock and calls no guest code. Its SetEvent is a kernel call made while the lock-line lock is held (once per arm
 * at most): a cost the prototype has, stated, not hidden. */
#pragma once
#include <windows.h>
#include <stdint.h>
#include "gt5p_jobwait_core.h"

struct CwSlot {
    volatile LONG armed;            /* 1 while a waiter may be blocked on evt */
    volatile uint32_t line, q, target;
    HANDLE evt;                     /* auto-reset; created once, never closed */
    /* Watch-side counters: written only under the caller's lock (the lock-line lock in production). */
    uint64_t cb_calls, cb_unarmed, cb_other_line, cb_below, cb_signal;
};

enum { CW_FALLBACK = 0, CW_DONE_BEFORE_WAIT = 1, CW_EVENT = 2, CW_TIMER = 3, CW_TIMER_AFTER_FAIL = 4 };

/* Test-only interleaving points (production passes nullptr). */
struct CwHooks { void (*after_arm)(void*); void (*after_recheck)(void*); void* arg; HANDLE force_bad_evt; };

static inline bool cw_init(CwSlot* s)
{
    if (s->evt) return true;
    s->evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);   /* auto-reset */
    return s->evt != nullptr;
}

static inline uint32_t cw_row_min(const uint8_t* mem, uint32_t line, uint32_t q)
{
    const uint8_t* row = mem + line + 0x40 + 16u * q;
    uint32_t m = 0xFFFFFFFFu;
    for (int k = 1; k < 8; k++) { const uint32_t v = jw_be16(row + 2 * k); if (v < m) m = v; }
    return m;
}

/* The commit watch. Call after the store is visible, under the committer's lock. */
static inline void cw_watch(CwSlot* s, uint32_t line, const uint8_t* mem)
{
    MemoryBarrier();                        /* order the committed store before the armed load */
    s->cb_calls++;
    if (!s->armed) { s->cb_unarmed++; return; }
    if (line != s->line) { s->cb_other_line++; return; }
    if (cw_row_min(mem, line, s->q) < s->target) { s->cb_below++; return; }
    if (InterlockedCompareExchange(&s->armed, 0, 1) == 1) { SetEvent(s->evt); s->cb_signal++; }
}

/* One sleep step for a waiter in scope. obj/queue: the guest wait's r31/r30. line: the header line the watch is
 * registered on (from the process's workload registration). Returns CW_FALLBACK only before anything blocked
 * (the caller then runs its original timer step); every other result means the step is done. */
static inline int cw_wait(CwSlot* s, const uint8_t* mem, uint32_t obj, uint32_t queue, uint32_t line,
                          HANDLE timer, LONGLONG step_100ns, const CwHooks* h)
{
    uint32_t q = 0, hd = 0; uint16_t row[8];
    int r = jw_eval(mem, obj, queue, &q, &hd, row);
    if (r != JW_OPEN) return CW_DONE_BEFORE_WAIT;   /* the guest's next check exits */
    if (hd != line || !s->evt || !timer) return CW_FALLBACK;
    ResetEvent(s->evt);                              /* drop a stale signal from an earlier arm */
    s->q = q; s->target = jw_be32(mem + obj + 0x10); s->line = line;
    InterlockedExchange(&s->armed, 1);               /* full fence: publish before the re-read */
    if (h && h->after_arm) h->after_arm(h->arg);
    r = jw_eval(mem, obj, queue, &q, &hd, row);
    if (r != JW_OPEN) { InterlockedExchange(&s->armed, 0); return CW_DONE_BEFORE_WAIT; }
    if (h && h->after_recheck) h->after_recheck(h->arg);
    LARGE_INTEGER due; due.QuadPart = -step_100ns;
    if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
        InterlockedExchange(&s->armed, 0);
        /* Do not fall through to the legacy timer path: it ignores a repeated arm failure and could
         * wait forever on an unarmed timer. This prototype-only fault returns one bounded yield and
         * counts as a failed step, making a live screen invalid. No coarse sleep is introduced. */
        SwitchToThread();
        return CW_TIMER_AFTER_FAIL;
    }
    HANDLE hs[2] = { timer, (h && h->force_bad_evt) ? h->force_bad_evt : s->evt };
    const DWORD w = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
    int out;
    if (w == WAIT_OBJECT_0) out = CW_TIMER;
    else if (w == WAIT_OBJECT_0 + 1) { CancelWaitableTimer(timer); out = CW_EVENT; }
    else { WaitForSingleObject(timer, INFINITE); out = CW_TIMER_AFTER_FAIL; }   /* bounded by the timer */
    InterlockedExchange(&s->armed, 0);
    return out;
}
