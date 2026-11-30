/* Production core for GT5P_CHAIN_REC (sparse upstream item-level causal recorder).
 *
 * Included by both src/gt5p_chainrec.cpp (runtime) and scripts/test/chainrec.py
 * (synthetic tests) so unit tests exercise the exact production buffer, quiesce,
 * per-spu_context active-body execution token tracker, and WWS header tracker.
 *
 * Protocol semantics derived directly from lifted wwsjob (image=1):
 * - 0x31B0: manager-to-body launch (writes active slot 0..2 from LS 0x12D0 -> 0x12E0).
 * - 0x3298: body return (moves LS 0x12E0 -> 0x12F0, sets 0x12E0 = -1).
 * - 0x342C: job retirement (clears 0x12F0, updates inflight[spu], calls 0x2560 for dep_ea[0..3]).
 * - 0x2560 -> PUTLLC retry loop -> 0x3820 (lr=0x25E8) -> 0x25E8: atomic dep decrement;
 *   0x3820 with lr==0x25E8 is reached ONLY after PUTLLC commits 1->0 with ready_val!=0.
 * - 0x23A8/0x23BC/0x2460/0x2498: WWS consumer claim-cursor advance (row +0 halfword) and
 *   per-SPU lowest-inflight marker (row +4..+14). Legacy 'E' observes claim-cursor advance,
 *   NOT producer enqueue; 'A'/'C' delimit inflight progress occupancy, NOT body-only CPU.
 */
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace chainrec {

struct Ev {
    uint64_t qpc;
    uint32_t kind;
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t d;
    uint32_t tok; /* monotonic per-body execution token (0 when N/A) */
};
static_assert(sizeof(Ev) == 32, "chainrec Ev layout");

static constexpr uint32_t kChunk    = 16384u;
static constexpr int      kMaxSlots = 256;
static constexpr int      kMaxCtxs  = 64;
static constexpr uint32_t kMaxWids  = 8u;
static constexpr uint32_t kMaxQs    = 4u;
static constexpr uint32_t kSlotMask = 1023u; /* 1024-entry gen ring per (wid, q) */

struct alignas(64) ThreadSlot {
    std::atomic<int> busy{0};
    uint32_t tid = 0;
    uint32_t dropped = 0;
    uint32_t first_chunk = 0xFFFFFFFFu;
    uint32_t last_chunk  = 0xFFFFFFFFu;
    uint32_t cur_chunk   = 0xFFFFFFFFu;
    uint32_t cur_n       = kChunk;
};

struct RingBuffer {
    ThreadSlot slots[kMaxSlots];
    std::atomic<int> nslots{0};
    std::atomic<bool> open{false};

    Ev*       pool = nullptr;
    uint32_t  pool_events = 0;
    uint32_t  nchunks = 0;
    std::atomic<uint32_t> next_chunk{0};
    uint32_t* chunk_n = nullptr;
    uint32_t* chunk_owner = nullptr;
    uint32_t* chunk_next = nullptr;
    bool      alloc_ok = false;

    bool init(uint32_t max_events = 1048576u) {
        shutdown();
        nchunks = max_events / kChunk;
        if (nchunks == 0) nchunks = 1;
        pool_events = nchunks * kChunk;
        pool = (Ev*)std::malloc((size_t)pool_events * sizeof(Ev));
        chunk_n = (uint32_t*)std::calloc(nchunks, sizeof(uint32_t));
        chunk_owner = (uint32_t*)std::calloc(nchunks, sizeof(uint32_t));
        chunk_next = (uint32_t*)std::malloc((size_t)nchunks * sizeof(uint32_t));
        if (!pool || !chunk_n || !chunk_owner || !chunk_next) {
            shutdown();
            return false;
        }
        uint8_t* p = (uint8_t*)pool;
        const size_t bytes = (size_t)pool_events * sizeof(Ev);
        for (size_t off = 0; off < bytes; off += 4096u) p[off] = 0;
        for (uint32_t i = 0; i < nchunks; ++i) chunk_next[i] = 0xFFFFFFFFu;
        next_chunk.store(0, std::memory_order_relaxed);
        nslots.store(0, std::memory_order_relaxed);
        open.store(false, std::memory_order_relaxed);
        for (int i = 0; i < kMaxSlots; ++i) {
            slots[i].busy.store(0, std::memory_order_relaxed);
            slots[i].tid = 0;
            slots[i].dropped = 0;
            slots[i].first_chunk = 0xFFFFFFFFu;
            slots[i].last_chunk = 0xFFFFFFFFu;
            slots[i].cur_chunk = 0xFFFFFFFFu;
            slots[i].cur_n = kChunk;
        }
        alloc_ok = true;
        return true;
    }

    void shutdown() {
        std::free(pool); pool = nullptr;
        std::free(chunk_n); chunk_n = nullptr;
        std::free(chunk_owner); chunk_owner = nullptr;
        std::free(chunk_next); chunk_next = nullptr;
        pool_events = 0; nchunks = 0; alloc_ok = false;
    }

    int register_thread(uint32_t tid) {
        const int i = nslots.fetch_add(1, std::memory_order_relaxed);
        if (i >= kMaxSlots) {
            nslots.store(kMaxSlots, std::memory_order_relaxed);
            return -1;
        }
        slots[i].tid = tid;
        slots[i].dropped = 0;
        slots[i].first_chunk = 0xFFFFFFFFu;
        slots[i].last_chunk = 0xFFFFFFFFu;
        slots[i].cur_chunk = 0xFFFFFFFFu;
        slots[i].cur_n = kChunk;
        return i;
    }

    inline bool enter(int slot_idx) {
        if (slot_idx < 0 || slot_idx >= kMaxSlots) return false;
        ThreadSlot& s = slots[slot_idx];
        s.busy.store(1, std::memory_order_seq_cst);
        if (!open.load(std::memory_order_seq_cst)) {
            s.busy.store(0, std::memory_order_release);
            return false;
        }
        return true;
    }

    inline void leave(int slot_idx) {
        if (slot_idx >= 0 && slot_idx < kMaxSlots) {
            slots[slot_idx].busy.store(0, std::memory_order_release);
        }
    }

    inline void emit_locked(int slot_idx, uint64_t qpc, uint32_t kind,
                            uint32_t a, uint32_t b, uint32_t c, uint32_t d,
                            uint32_t tok = 0u) {
        ThreadSlot& s = slots[slot_idx];
        if (s.cur_n >= kChunk) {
            const uint32_t ch = next_chunk.fetch_add(1, std::memory_order_relaxed);
            if (ch >= nchunks) {
                s.dropped++;
                return;
            }
            chunk_owner[ch] = (uint32_t)slot_idx;
            chunk_next[ch] = 0xFFFFFFFFu;
            if (s.last_chunk == 0xFFFFFFFFu) s.first_chunk = ch;
            else chunk_next[s.last_chunk] = ch;
            s.last_chunk = ch;
            s.cur_chunk = ch;
            s.cur_n = 0;
        }
        Ev& e = pool[(size_t)s.cur_chunk * kChunk + s.cur_n];
        e.qpc = qpc; e.kind = kind; e.a = a; e.b = b; e.c = c; e.d = d; e.tok = tok;
        chunk_n[s.cur_chunk] = ++s.cur_n;
    }

    template <typename SleepFn>
    int close_and_quiesce(int max_iters, SleepFn sleep_one) {
        open.store(false, std::memory_order_seq_cst);
        int still_busy = 0;
        for (int iter = 0; iter < max_iters; ++iter) {
            still_busy = 0;
            const int n = nslots.load(std::memory_order_acquire);
            const int lim = n < kMaxSlots ? n : kMaxSlots;
            for (int i = 0; i < lim; ++i) {
                if (slots[i].busy.load(std::memory_order_seq_cst) != 0) still_busy++;
            }
            if (still_busy == 0) break;
            sleep_one();
        }
        return still_busy;
    }
};

/* Per-spu_context active-body execution token table.
 * Keyed by (uintptr_t)spu_context* so nested IRQ/manager execution, buffered
 * prefetches, and context swaps stay tied to the exact SPU context. */
struct CtxBodyState {
    std::atomic<uintptr_t> ctx_key{0};
    /* Active body (set at wwsjob 0x31B0, cleared at wwsjob 0x3298) */
    uint32_t active_tok     = 0u;
    uint32_t active_slot    = 0xFFFFu;
    uint32_t active_hd_q    = 0u;
    uint32_t active_job_idx = 0u;
    int32_t  active_wid     = -1;
    int32_t  active_img     = -1;
    /* Retiring body (moved from active at 0x3298 -> consumed at 0x342C) */
    uint32_t retiring_tok     = 0u;
    uint32_t retiring_slot    = 0xFFFFu;
    uint32_t retiring_hd_q    = 0u;
    uint32_t retiring_job_idx = 0u;
    /* Last retired job (set at 0x342C -> linked to committed 0x2560/0x3820) */
    uint32_t last_done_tok     = 0u;
    uint32_t last_done_hd_q    = 0u;
    uint32_t last_done_job_idx = 0u;
    /* Pending dependency EA inside 0x2560..0x25E8 (cleared at 0x25E8) */
    uint32_t pending_dep_ea    = 0u;
    /* Per-slot job_desc_ea captured at wwsjob 0x3080 (LS 0x1424 for slot LS 0x12C0) */
    uint32_t slot_desc_ea[3]   = { 0u, 0u, 0u };
};

struct CtxBodyTable {
    CtxBodyState entries[kMaxCtxs];
    std::atomic<uint32_t> next_tok{1u};

    void reset() {
        for (int i = 0; i < kMaxCtxs; ++i) {
            entries[i].ctx_key.store(0, std::memory_order_relaxed);
            entries[i].active_tok = 0u;
            entries[i].active_slot = 0xFFFFu;
            entries[i].active_hd_q = 0u;
            entries[i].active_job_idx = 0u;
            entries[i].active_wid = -1;
            entries[i].active_img = -1;
            entries[i].retiring_tok = 0u;
            entries[i].retiring_slot = 0xFFFFu;
            entries[i].retiring_hd_q = 0u;
            entries[i].retiring_job_idx = 0u;
            entries[i].last_done_tok = 0u;
            entries[i].last_done_hd_q = 0u;
            entries[i].last_done_job_idx = 0u;
            entries[i].pending_dep_ea = 0u;
            entries[i].slot_desc_ea[0] = 0u;
            entries[i].slot_desc_ea[1] = 0u;
            entries[i].slot_desc_ea[2] = 0u;
        }
        next_tok.store(1u, std::memory_order_relaxed);
    }

    CtxBodyState* get_or_alloc(uintptr_t key) {
        if (key == 0) return nullptr;
        for (int i = 0; i < kMaxCtxs; ++i) {
            if (entries[i].ctx_key.load(std::memory_order_acquire) == key) {
                return &entries[i];
            }
        }
        for (int i = 0; i < kMaxCtxs; ++i) {
            uintptr_t expected = 0;
            if (entries[i].ctx_key.compare_exchange_strong(
                    expected, key, std::memory_order_acq_rel, std::memory_order_acquire)) {
                return &entries[i];
            }
            if (expected == key) return &entries[i];
        }
        return nullptr;
    }

    /* Called at wwsjob 0x31B0 (real manager-to-body launch). */
    uint32_t on_body_start(uintptr_t ctx_key, int32_t wid, uint32_t slot,
                           uint32_t hd_q, uint32_t job_idx, int32_t img_id) {
        if (slot >= 3u) return 0u;
        CtxBodyState* st = get_or_alloc(ctx_key);
        if (!st) return 0u;
        const uint32_t tok = next_tok.fetch_add(1u, std::memory_order_relaxed);
        st->active_tok = tok;
        st->active_slot = slot;
        st->active_hd_q = hd_q;
        st->active_job_idx = job_idx;
        st->active_wid = wid;
        st->active_img = img_id;
        return tok;
    }

    /* Called at W4 publication (b0196FF40 0x10754).
     * Requires EXACT agreement between ctx active-body state and live LS 0x12E0/0x1440.
     * Returns 0 if unavailable or mismatched (never fabricates). */
    uint32_t lookup_active_pub(uintptr_t ctx_key, int32_t wid, uint32_t ls_slot_12e0,
                               uint32_t ls_hd_q, uint32_t ls_job_idx) const {
        if (ctx_key == 0 || ls_slot_12e0 >= 3u) return 0u;
        for (int i = 0; i < kMaxCtxs; ++i) {
            if (entries[i].ctx_key.load(std::memory_order_acquire) == ctx_key) {
                const CtxBodyState& st = entries[i];
                if (st.active_tok != 0u &&
                    st.active_wid == wid &&
                    st.active_slot == ls_slot_12e0 &&
                    st.active_hd_q == ls_hd_q &&
                    st.active_job_idx == ls_job_idx) {
                    return st.active_tok;
                }
                return 0u;
            }
        }
        return 0u;
    }

    /* Called at wwsjob 0x3298 (real body return, BEFORE LS 0x12E0 -> -1). */
    uint32_t on_body_end(uintptr_t ctx_key, uint32_t ls_slot_12e0,
                         uint32_t ls_hd_q, uint32_t ls_job_idx) {
        CtxBodyState* st = get_or_alloc(ctx_key);
        if (!st) return 0u;
        uint32_t tok = 0u;
        if (st->active_tok != 0u &&
            st->active_slot == ls_slot_12e0 &&
            st->active_hd_q == ls_hd_q &&
            st->active_job_idx == ls_job_idx) {
            tok = st->active_tok;
            st->retiring_tok = tok;
            st->retiring_slot = ls_slot_12e0;
            st->retiring_hd_q = ls_hd_q;
            st->retiring_job_idx = ls_job_idx;
        } else {
            st->retiring_tok = 0u;
            st->retiring_slot = 0xFFFFu;
            st->retiring_hd_q = 0u;
            st->retiring_job_idx = 0u;
        }
        st->active_tok = 0u;
        st->active_slot = 0xFFFFu;
        st->active_hd_q = 0u;
        st->active_job_idx = 0u;
        return tok;
    }

    /* Called at wwsjob 0x342C (job retirement, BEFORE inflight update & dep_ea[0..3]). */
    uint32_t on_job_retire(uintptr_t ctx_key, uint32_t slot,
                           uint32_t ls_hd_q, uint32_t ls_job_idx) {
        CtxBodyState* st = get_or_alloc(ctx_key);
        if (!st) return 0u;
        uint32_t tok = 0u;
        if (st->retiring_tok != 0u &&
            st->retiring_slot == slot &&
            st->retiring_hd_q == ls_hd_q &&
            st->retiring_job_idx == ls_job_idx) {
            tok = st->retiring_tok;
        }
        st->retiring_tok = 0u;
        st->retiring_slot = 0xFFFFu;
        st->retiring_hd_q = 0u;
        st->retiring_job_idx = 0u;
        st->last_done_tok = tok;
        st->last_done_hd_q = ls_hd_q;
        st->last_done_job_idx = ls_job_idx;
        return tok;
    }

    void on_dep_enter(uintptr_t ctx_key, uint32_t dep_ea) {
        CtxBodyState* st = get_or_alloc(ctx_key);
        if (st) st->pending_dep_ea = dep_ea;
    }

    /* Called at wwsjob 0x3820. Only lr==0x25E8 is a committed 1->0 dep release from 0x2560. */
    bool on_dep_commit_ready(uintptr_t ctx_key, uint32_t lr_pc,
                             uint32_t* out_dep_ea, uint32_t* out_done_hd_q,
                             uint32_t* out_done_tok) {
        if (lr_pc != 0x25E8u) return false;
        CtxBodyState* st = get_or_alloc(ctx_key);
        if (!st || st->pending_dep_ea == 0u) return false;
        *out_dep_ea = st->pending_dep_ea;
        *out_done_hd_q = st->last_done_hd_q;
        *out_done_tok = st->last_done_tok;
        return true;
    }

    void on_dep_exit(uintptr_t ctx_key) {
        CtxBodyState* st = get_or_alloc(ctx_key);
        if (st) st->pending_dep_ea = 0u;
    }

    void on_slot_claim_desc(uintptr_t ctx_key, uint32_t slot, uint32_t desc_ea) {
        if (slot >= 3u) return;
        CtxBodyState* st = get_or_alloc(ctx_key);
        if (st) st->slot_desc_ea[slot] = desc_ea;
    }

    uint32_t get_slot_desc_ea(uintptr_t ctx_key, uint32_t slot) const {
        if (ctx_key == 0 || slot >= 3u) return 0u;
        for (int i = 0; i < kMaxCtxs; ++i) {
            if (entries[i].ctx_key.load(std::memory_order_acquire) == ctx_key) {
                return entries[i].slot_desc_ea[slot];
            }
        }
        return 0u;
    }
};

/* WWS Job List header observer (claim-cursor advance 'E' and inflight-progress
 * markers 'A'/'C'). Called under spu_lockline_lock().
 *
 * Explicitly invalidates slot_gen[wid][q] on list_ea change, header epoch change,
 * or >64 cursor jump/reset so stale generations never carry across resets.
 * Reads ONLY the 128-byte header (zero arbitrary guest EA reads). */
struct WwsQueueTracker {
    struct RowShadow {
        bool     init = false;
        uint32_t list_ea = 0u;
        uint32_t epoch = 0u;
        uint16_t claim_cursor = 0u;
        uint16_t inflight[6] = { 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu };
    };
    uint32_t  hd_ea[kMaxWids]{};
    RowShadow rows[kMaxWids][kMaxQs]{};
    uint32_t  slot_gen[kMaxWids][kMaxQs][kSlotMask + 1u]{};
    uint32_t  next_gen = 1u;

    void reset() {
        std::memset(hd_ea, 0, sizeof(hd_ea));
        std::memset(rows, 0, sizeof(rows));
        std::memset(slot_gen, 0, sizeof(slot_gen));
        next_gen = 1u;
    }

    static inline uint16_t be16(const uint8_t* p) {
        return (uint16_t)(((uint32_t)p[0] << 8) | p[1]);
    }
    static inline uint32_t be32(const uint8_t* p) {
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
               ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
    }

    template <typename EmitFn>
    void on_hd_written(uint32_t wid, const uint8_t hd[128], int src_wid, EmitFn emit) {
        if (wid >= kMaxWids) return;
        const uint32_t hdr_epoch = be32(hd + 0x0Cu);
        for (uint32_t q = 0; q < kMaxQs; ++q) {
            const uint32_t list_ea = be32(hd + 0x30u + 4u * q);
            if (list_ea < 0x10000u || list_ea >= 0xC0000000u) continue;
            const uint8_t* rp = hd + 0x40u + 16u * q;
            const uint16_t new_cursor = be16(rp + 0);
            uint16_t new_inf[6];
            for (int s = 0; s < 6; ++s) new_inf[s] = be16(rp + 4 + 2 * s);

            RowShadow& sh = rows[wid][q];
            if (!sh.init) {
                sh.init = true;
                sh.list_ea = list_ea;
                sh.epoch = hdr_epoch;
                sh.claim_cursor = new_cursor;
                for (int s = 0; s < 6; ++s) sh.inflight[s] = new_inf[s];
                continue;
            }

            const uint32_t a_hdr = (wid << 16) | (q << 8) | ((uint32_t)(src_wid & 0xFF));

            /* List pointer or epoch change: explicitly invalidate all stale slot gens! */
            if (list_ea != sh.list_ea || hdr_epoch != sh.epoch) {
                std::memset(slot_gen[wid][q], 0, sizeof(slot_gen[wid][q]));
                emit('B', a_hdr, ((uint32_t)sh.claim_cursor << 16) | new_cursor, list_ea, hdr_epoch);
                sh.list_ea = list_ea;
                sh.epoch = hdr_epoch;
                sh.claim_cursor = new_cursor;
                for (int s = 0; s < 6; ++s) sh.inflight[s] = new_inf[s];
                continue;
            }

            /* 1. Consumer claim-cursor advance ('E' legacy ID; NOT producer enqueue) */
            if (new_cursor != sh.claim_cursor) {
                const uint16_t delta = (uint16_t)(new_cursor - sh.claim_cursor);
                if (delta <= 64u) {
                    for (uint16_t k = 0; k < delta; ++k) {
                        const uint16_t slot = (uint16_t)(sh.claim_cursor + k);
                        const uint32_t gen = next_gen++;
                        slot_gen[wid][q][slot & kSlotMask] = gen;
                        emit('E', a_hdr, ((uint32_t)sh.claim_cursor << 16) | slot, list_ea, gen);
                    }
                } else {
                    /* Queue reset or >64 jump: invalidate all stale slot gens explicitly! */
                    std::memset(slot_gen[wid][q], 0, sizeof(slot_gen[wid][q]));
                    emit('B', a_hdr, ((uint32_t)sh.claim_cursor << 16) | new_cursor, delta, 0u);
                }
                sh.claim_cursor = new_cursor;
            }

            /* 2. Per-SPU inflight-progress marker changes ('A'/'C') */
            for (uint32_t spu = 0; spu < 6u; ++spu) {
                const uint16_t old_s = sh.inflight[spu];
                const uint16_t new_s = new_inf[spu];
                if (old_s == new_s) continue;
                const uint32_t a = (wid << 16) | (q << 8) | spu;
                if (old_s != 0xFFFFu) {
                    const uint32_t og = slot_gen[wid][q][old_s & kSlotMask];
                    emit('C', a, old_s, new_s, og);
                }
                if (new_s != 0xFFFFu) {
                    const uint32_t ng = slot_gen[wid][q][new_s & kSlotMask];
                    emit('A', a, new_s, list_ea, ng);
                }
                sh.inflight[spu] = new_s;
            }
        }
    }
};

} // namespace chainrec
