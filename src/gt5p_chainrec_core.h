/* Production core for GT5P_CHAIN_REC (sparse upstream item-level causal recorder).
 *
 * Included by both src/gt5p_chainrec.cpp (runtime) and scripts/test/chainrec.py
 * (synthetic tests) so unit tests exercise the exact production buffer, quiesce,
 * and WWS queue-slot generation tracker.
 *
 * Properties:
 * - Preallocated bounded per-thread chunked ring buffer (default 32 MiB = 1M events).
 * - Independent of GT5P_FRAMEREC so W6 native scene DMA/gather hooks remain active.
 * - Zero guest writes, zero queue order changes, zero hot-path malloc.
 * - Explicit monotonic slot_gen per (wid, queue, slot) to resolve slot reuse / ABA.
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
    uint32_t pad;
};
static_assert(sizeof(Ev) == 32, "chainrec Ev layout");

static constexpr uint32_t kChunk    = 16384u;
static constexpr int      kMaxSlots = 256;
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
        /* Pre-touch every 4 KiB page outside the armed window. */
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

    /* Acquire slot busy flag + verify open (seq_cst on both sides). Returns false if closed. */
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

    /* Write one event while enter(slot_idx) is held. */
    inline void emit_locked(int slot_idx, uint64_t qpc, uint32_t kind,
                            uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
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
        e.qpc = qpc; e.kind = kind; e.a = a; e.b = b; e.c = c; e.d = d; e.pad = 0;
        chunk_n[s.cur_chunk] = ++s.cur_n;
    }

    /* Close buffer and wait up to max_iters for all busy writers to drain. Returns still_busy count. */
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

/* WWS Job List queue-row watcher & monotonic slot-generation tracker.
 * Called under the runtime's lock-line lock (spu_coh_watch_line), so updates
 * to a given hd_ea are totally ordered. */
struct WwsQueueTracker {
    struct RowShadow {
        bool     init = false;
        uint16_t head = 0;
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

    template <typename ReadU32Fn, typename EmitFn>
    void on_hd_written(uint32_t wid, const uint8_t hd[128], int src_wid,
                       ReadU32Fn read_u32, EmitFn emit) {
        if (wid >= kMaxWids) return;
        for (uint32_t q = 0; q < kMaxQs; ++q) {
            const uint32_t list_ea = be32(hd + 0x30u + 4u * q);
            if (list_ea < 0x10000u || list_ea >= 0xC0000000u) continue;
            const uint8_t* rp = hd + 0x40u + 16u * q;
            const uint16_t new_head = be16(rp + 0);
            uint16_t new_inf[6];
            for (int s = 0; s < 6; ++s) new_inf[s] = be16(rp + 4 + 2 * s);

            RowShadow& sh = rows[wid][q];
            if (!sh.init) {
                sh.init = true;
                sh.head = new_head;
                for (int s = 0; s < 6; ++s) sh.inflight[s] = new_inf[s];
                continue;
            }

            /* 1. Enqueue detection: head advanced */
            if (new_head != sh.head) {
                const uint16_t delta = (uint16_t)(new_head - sh.head);
                const uint32_t a = (wid << 16) | (q << 8) | ((uint32_t)(src_wid & 0xFF));
                if (delta <= 64u) {
                    for (uint16_t k = 0; k < delta; ++k) {
                        const uint16_t slot = (uint16_t)(sh.head + k);
                        const uint32_t gen = next_gen++;
                        slot_gen[wid][q][slot & kSlotMask] = gen;
                        const uint32_t entry_w0 = read_u32(list_ea + 8u * (uint32_t)slot);
                        emit('E', a, ((uint32_t)sh.head << 16) | slot, entry_w0, gen);
                    }
                } else {
                    /* Large jump or queue reset: log explicitly without fabricating per-slot gens. */
                    emit('B', a, ((uint32_t)sh.head << 16) | new_head, delta, 0u);
                }
                sh.head = new_head;
            }

            /* 2. Per-SPU acquire ('A') / complete ('C') detection */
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
                    const uint32_t entry_w0 = read_u32(list_ea + 8u * (uint32_t)new_s);
                    emit('A', a, new_s, entry_w0, ng);
                }
                sh.inflight[spu] = new_s;
            }
        }
    }
};

} // namespace chainrec
