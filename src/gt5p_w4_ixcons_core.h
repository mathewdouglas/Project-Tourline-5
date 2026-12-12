/* Core of GT5P_W4_IX: guarded native index preparation for W4 (b0196FF40)
 * func_0001036C draws, consumed by the renderer's GPU-fetch u16 index decode.
 *
 * Producer (W4 lane threads, at the existing publication hooks):
 *   begin()     0x1036C: open the invocation.
 *   geom_put()  every non-command 0x40A0 PUT: copy the final LS source bytes into the
 *               thread's scratch (split 16 KiB chunks merge into one extent).
 *   cmd_put()   the command-block PUT: build a storage-free w4drawrec::Rec from the
 *               exact bytes being published.
 *   publish()   0x41A0 after that PUT: for every backend draw the renderer will make
 *               from the block (batch runs coalesced exactly as rsx_process_draw_index_run
 *               does, within one method packet, up to 1024 indices), prepare the run from
 *               this invocation's own PUT bytes (prepare_span, supplied by
 *               gt5p_w4_upload.h), self-check it against a plain decode of
 *               the same bytes, and publish it into an exclusively held slot keyed by the guest EA
 *               of the run's first index.
 *
 * Consumer (the FIFO walker, inside the renderer's index decode):
 *   lookup()    given the renderer's actual index base EA, first, count and the exact
 *               guest bytes the decode would read, supply the prepared indices only if
 *               the slot holds that (idx_ea, first, count), its bytes equal the live
 *               bytes (memcmp), and hold the slot exclusively during the copy.
 *
 * Correctness rests only on: live bytes == prepared bytes (compared at the read) and
 * prepared indices == decode(prepared bytes) (self-checked before publication). No
 * hash, generation or ownership assumption. Any failure declines and the renderer
 * decodes as before. Guest memory, commands, DMA and synchronization are untouched. */
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include "gt5p_w4_upload.h"

namespace w4ix {

namespace dr = w4drawrec;

static constexpr uint32_t kMaxRun   = 1024u;
static constexpr uint32_t kSlotBits = 12u;
static constexpr uint32_t kSlots    = 1u << kSlotBits;
static constexpr uint32_t kNone     = 0xFFFFFFFFu;

/* Independent scalar implementation for the consumer test harness. */
struct RefPrepared {
    uint32_t first, count, vmin, vmax, idx_ea;
    uint8_t be[2 * kMaxRun];
    uint32_t indices[kMaxRun];
};
inline bool ref_prepare_span(RefPrepared& o, uint32_t first, uint32_t count, uint32_t idx_ea, const uint8_t* be) {
    if (!be || count == 0 || count > kMaxRun) return false;
    o.first = first; o.count = count; o.idx_ea = idx_ea;
    std::memcpy(o.be, be, 2u * count);
    uint32_t lo = 0xFFFFFFFFu, hi = 0u;
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t v = ((uint32_t)be[2 * k] << 8) | be[2 * k + 1];
        o.indices[k] = v;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    o.vmin = lo; o.vmax = hi;
    return true;
}

struct Run { uint32_t first, count; };

/* The backend draws one block makes: from each batch, extend over following batches of
 * the same method packet while contiguous and total <= 1024 (rsx_process_draw_index_run;
 * a lone batch is drawn by itself). */
inline uint32_t runs_of(const dr::Rec& r, Run* out) {
    uint32_t n = 0, k = 0;
    const uint32_t nb = r.nb < dr::kMaxBatches ? r.nb : dr::kMaxBatches;
    while (k < nb) {
        const uint32_t first = r.b[k].first;
        uint32_t total = r.b[k].count, j = k + 1;
        while (j < nb && r.bpkt[j] == r.bpkt[k] && r.b[j].first == first + total && total + r.b[j].count <= kMaxRun) {
            total += r.b[j].count; ++j;
        }
        out[n++] = Run{ first, total };
        k = j;
    }
    return n;
}

struct Stats {
    /* producer */
    std::atomic<uint64_t> invs{0}, cmd_puts{0}, recs_skipped{0}, runs{0}, runs_outside{0}, prepared{0},
        prepare_fail{0}, selfcheck_fail{0}, slot_busy{0}, geom_trunc{0}, producer_ns{0};
    /* consumer (walker only) */
    uint64_t lookups = 0, hit = 0, decl_count = 0, miss_key = 0, miss_bytes = 0, busy = 0, race = 0;
};

/* Per-thread producer state. */
struct Prod {
    dr::Inv inv{};
    dr::Rec rec{};
    int pending = 0;
};

template <class P>
struct alignas(64) Slot {
    std::atomic<uint32_t> seq{0};
    uint32_t key = kNone;
    P p;
};

template <class P>
using PrepareFn = bool (*)(P& out, uint32_t first, uint32_t count, uint32_t idx_ea, const uint8_t* be);

template <class P>
struct alignas(64) Table {
    Slot<P>* s = nullptr;            /* kSlots, owned by the caller */
    /* Compact copy of each slot's key: the walker rejects most draws (not W4, or
     * replaced) here without touching a cold 6 KiB slot. A hint only: a hit is
     * still decided by the slot's own fields and bytes while held. */
    std::atomic<uint32_t> keys[kSlots];
    Table() { for (auto& k : keys) k.store(kNone, std::memory_order_relaxed); }
    PrepareFn<P> prepare = nullptr;
    dr::ResolveFn resolve = nullptr;
    bool selfcheck = true;
    Stats st;

    static uint32_t slot_of(uint32_t key) { return ((key >> 1) * 2654435761u) >> (32u - kSlotBits); }

    /* ---------------- producer ---------------- */
    void begin(Prod& w, uintptr_t ctx, uint32_t cmd_ea, uint32_t cmd_sz, uint32_t io_base) {
        dr::Inv& v = w.inv;
        v.open = 1; v.spu_ctx = ctx; v.cmd_ea = cmd_ea; v.cmd_sz = cmd_sz; v.io_base = io_base;
        v.nx = 0; v.used = 0; v.trunc = 0; v.pending = kNone;
        w.pending = 0;
        st.invs.fetch_add(1, std::memory_order_relaxed);
    }
    void put(Prod& w, const uint8_t* src, uint32_t ea, uint32_t sz) {
        dr::Inv& v = w.inv;
        if (!v.open) return;
        if (ea == v.cmd_ea) { cmd_put(w, src, sz); return; }
        if (!src || !sz || sz > dr::kScratchBytes - v.used || uint64_t(ea) + sz > (1ull << 32)) { v.trunc = 1; return; }
        if (v.nx && uint64_t(v.x[v.nx - 1].ea) + v.x[v.nx - 1].len == ea &&
            v.x[v.nx - 1].scratch_off + v.x[v.nx - 1].len == v.used) {
            if (v.used + sz > dr::kScratchBytes || !v.scratch) { v.trunc = 1; return; }
            std::memcpy(v.scratch + v.used, src, sz);
            v.x[v.nx - 1].len += sz; v.used += sz;
        } else {
            if (v.nx >= dr::kMaxExtents || v.used + sz > dr::kScratchBytes || !v.scratch) { v.trunc = 1; return; }
            std::memcpy(v.scratch + v.used, src, sz);
            v.x[v.nx++] = dr::Extent{ ea, sz, v.used };
            v.used += sz;
        }
    }
    void cmd_put(Prod& w, const uint8_t* src, uint32_t sz) {
        st.cmd_puts.fetch_add(1, std::memory_order_relaxed);
        if (!src || sz == 0 || sz > dr::kMaxCmd) { st.recs_skipped.fetch_add(1, std::memory_order_relaxed); return; }
        dr::Engine::build_rec(w.inv, src, sz, resolve, w.rec, false);
        w.pending = 1;
    }
    /* After the command PUT completed. */
    void publish(Prod& w) {
        if (!w.inv.open || !w.pending) return;
        w.pending = 0;
        const dr::Rec& r = w.rec;
        constexpr uint32_t bad = dr::F_IDX_NOT_U16 | dr::F_IDX_NOT_MAIN | dr::F_GEOM_TRUNC | dr::F_IO_MAP | dr::F_NO_DRAW;
        if ((r.flags & bad) || r.idx_off == kNone || !resolve) {
            if (r.flags & dr::F_GEOM_TRUNC) st.geom_trunc.fetch_add(1, std::memory_order_relaxed);
            st.recs_skipped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const uint32_t idx_ea = resolve(0, r.idx_off);
        if (idx_ea == kNone) { st.recs_skipped.fetch_add(1, std::memory_order_relaxed); return; }
        Run runs[dr::kMaxBatches];
        const uint32_t nr = runs_of(r, runs);
        for (uint32_t i = 0; i < nr; ++i) {
            st.runs.fetch_add(1, std::memory_order_relaxed);
            const uint32_t first = runs[i].first, count = runs[i].count;
            const uint8_t* be = w4upload::index_source(w.inv, resolve, r.idx_off, idx_ea, first, count);
            const uint32_t e0 = idx_ea + 2u * first;
            if (!be) { st.runs_outside.fetch_add(1, std::memory_order_relaxed); continue; }
            Slot<P>& x = s[slot_of(e0)];
            uint32_t q = x.seq.load(std::memory_order_relaxed);
            if ((q & 1u) || !x.seq.compare_exchange_strong(q, q + 1u, std::memory_order_seq_cst)) {
                st.slot_busy.fetch_add(1, std::memory_order_relaxed); continue;
            }
            bool ok = prepare(x.p, first, count, idx_ea, be);
            if (!ok) st.prepare_fail.fetch_add(1, std::memory_order_relaxed);
            else if (!check(x.p, first, count, idx_ea, be)) { ok = false; st.selfcheck_fail.fetch_add(1, std::memory_order_relaxed); }
            x.key = ok ? e0 : kNone;
            keys[slot_of(e0)].store(ok ? e0 : kNone, std::memory_order_relaxed);
            x.seq.store(q + 2u, std::memory_order_release);
            if (ok) st.prepared.fetch_add(1, std::memory_order_relaxed);
        }
    }
    void close(Prod& w) { w.inv.open = 0; w.pending = 0; }

    /* The prepared run must be exactly what the renderer's decode yields from be. */
    bool check(const P& p, uint32_t first, uint32_t count, uint32_t idx_ea, const uint8_t* be) const {
        if (p.first != first || p.count != count || p.idx_ea != idx_ea) return false;
        if (std::memcmp(p.be, be, 2u * count) != 0) return false;
        if (!selfcheck) return true;
        uint32_t lo = 0xFFFFFFFFu, hi = 0u;
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t v = ((uint32_t)be[2 * k] << 8) | be[2 * k + 1];
            if (p.indices[k] != v) return false;
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        return p.vmin == lo && p.vmax == hi;
    }

    /* ---------------- consumer (walker) ---------------- */
    int lookup(uint32_t idx_ea, uint32_t first, uint32_t count, const uint8_t* src_be,
               uint32_t* out, uint32_t* vmin, uint32_t* vmax) {
        ++st.lookups;
        if (count == 0 || count > kMaxRun || !src_be) { ++st.decl_count; return 0; }
        const uint32_t key = idx_ea + 2u * first;
        if (keys[slot_of(key)].load(std::memory_order_relaxed) != key) { ++st.miss_key; return 0; }
        Slot<P>& x = s[slot_of(key)];
        // A post-copy sequence check alone would still allow concurrent
        // non-atomic reads and writes. Try once, never wait on a W4 lane.
        uint32_t q = x.seq.load(std::memory_order_relaxed);
        if (q & 1u) { ++st.busy; return 0; }
        if (!x.seq.compare_exchange_strong(q, q + 1u, std::memory_order_acquire)) {
            ++st.race;
            return 0;
        }
        struct Release {
            Slot<P>& slot;
            uint32_t seq;
            ~Release() { slot.seq.store(seq, std::memory_order_release); }
        } release{x, q + 2u};
        if (x.key != key || x.p.idx_ea != idx_ea || x.p.first != first || x.p.count != count) { ++st.miss_key; return 0; }
        if (std::memcmp(x.p.be, src_be, 2u * count) != 0) { ++st.miss_bytes; return 0; }
        std::memcpy(out, x.p.indices, 4u * count);
        *vmin = x.p.vmin;
        *vmax = x.p.vmax;
        ++st.hit;
        return 1;
    }
};

} // namespace w4ix
