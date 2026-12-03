/* Fixed-size counter table for the spin-wait observer (src/gt5p_spinobs.cpp; private diagnostic builds only).
 *
 * One row per identity: host thread, row kind, host spin site, guest caller, guest job-list header, path.
 * Rows are created once under a lock (first sight of an identity) and never moved or freed; after that only
 * the owning thread writes its row's counters (the host thread id is part of the key), so updates are plain
 * stores. A reader on another thread sees each counter atomically (aligned 64-bit) but not a consistent row.
 * No allocation: the table is a static array; when it is full, new identities are counted in `overflow` only.
 * Kept free of runtime and Windows-API dependencies beyond Interlocked*, for scripts/test/spinobs.py. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <windows.h>

enum { SO_ROWS = 1024, SO_C = 10, SO_CACHE = 4 };
enum { SO_PAUSE = 1, SO_ENTRY = 2, SO_BUSY = 3 };

/* SO_PAUSE  (gt5p_spin_pause, every patched loop): c0 calls, c1 calls with i==0 (episodes that reached the loop's
 *           back edge), c2 pause-tier calls (i<32), c3 yield-tier calls (32<=i<64), c4 timer-tier steps (i>=64),
 *           c5 calls with i==32 (episodes reaching the yield tier), c6 calls with i==64 (episodes reaching the
 *           timer tier). With GT5P_SPIN_YIELD=0 every call is the pause tier whatever i is.
 * SO_ENTRY  (func_00C3503C entry): c0 entries. `path`: 0 exits at once (status word negative or no queue),
 *           1 flag clear -> C350C4/C350C0 (spin-patched), 2 flag set -> C3508C (unpatched copy of the loop),
 *           as computed from the same guest reads the entry makes.
 * SO_BUSY   (func_00C3508C): c0 entries, c1 episodes ended (its exit label), c2 back-edge iterations,
 *           c3..c6 episodes by iterations 0 / 1-31 / 32-63 / >=64, c7 summed TSC ticks entry->exit,
 *           c8 largest iteration count of one episode. */
struct SoKey { uint32_t tid; uint8_t kind, path, pad[2]; uint64_t site; uint32_t caller, hd; };
struct SoRow {
    volatile LONG used;          /* 0 free, 1 published (key/name/wid valid) */
    SoKey k;
    int32_t wid;                 /* SPURS workload whose registration names hd, -1 none/unknown */
    char name[32];               /* guest thread name at first sight */
    uint64_t c[SO_C];            /* written only by the owning thread (out-of-line hook calls); read with so_load */
};
struct SoTable {
    SoRow row[SO_ROWS];
    volatile LONG n;             /* published rows */
    volatile LONG lock;
    volatile LONG overflow;
};
static inline uint64_t so_load(const uint64_t* p) { return *(const volatile uint64_t*)p; }
static inline bool so_key_eq(const SoKey& a, const SoKey& b)
{
    return a.tid == b.tid && a.kind == b.kind && a.path == b.path && a.site == b.site && a.caller == b.caller && a.hd == b.hd;
}
struct SoCache { SoKey k[SO_CACHE]; SoRow* r[SO_CACHE]; unsigned next; };

/* Find or create the row for k. `fill` (called once, under the lock, on creation) sets wid and name.
 * Returns nullptr only when the table is full (counted). */
template <class Fill>
static inline SoRow* so_row(SoTable* t, SoCache* cache, const SoKey& k, Fill fill)
{
    for (unsigned i = 0; i < SO_CACHE; i++)
        if (cache->r[i] && so_key_eq(cache->k[i], k)) return cache->r[i];
    SoRow* found = nullptr;
    const LONG n = t->n;   /* rows below n are published (written before n was raised) */
    for (LONG i = 0; i < n && !found; i++)
        if (so_key_eq(t->row[i].k, k)) found = &t->row[i];
    if (!found) {
        while (InterlockedCompareExchange(&t->lock, 1, 0)) YieldProcessor();
        const LONG n2 = t->n;
        for (LONG i = n; i < n2 && !found; i++)
            if (so_key_eq(t->row[i].k, k)) found = &t->row[i];
        if (!found && n2 < SO_ROWS) {
            SoRow* r = &t->row[n2];
            r->k = k; r->wid = -1; r->name[0] = 0;
            fill(r);
            r->used = 1;
            MemoryBarrier();
            t->n = n2 + 1;
            found = r;
        } else if (!found) InterlockedIncrement(&t->overflow);
        InterlockedExchange(&t->lock, 0);
    }
    if (found) { const unsigned s = cache->next++ % SO_CACHE; cache->k[s] = k; cache->r[s] = found; }
    return found;
}

/* Tier bookkeeping of one gt5p_spin_pause call with loop counter value i (before the helper increments it). */
static inline void so_count_pause(SoRow* r, uint32_t i, bool yield_on)
{
    r->c[0]++;
    if (i == 0) r->c[1]++;
    if (!yield_on || i < 32) r->c[2]++;
    else if (i < 64) r->c[3]++;
    else r->c[4]++;
    if (yield_on && i == 32) r->c[5]++;
    if (yield_on && i == 64) r->c[6]++;
}

/* End of one func_00C3508C episode with `it` back-edge iterations and `ticks` TSC ticks. */
static inline void so_count_busy_end(SoRow* r, uint32_t it, uint64_t ticks)
{
    r->c[1]++;
    r->c[2] += it;
    r->c[it == 0 ? 3 : it < 32 ? 4 : it < 64 ? 5 : 6]++;
    r->c[7] += ticks;
    if (it > r->c[8]) r->c[8] = it;
}
