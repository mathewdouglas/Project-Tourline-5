/* Core of GT5P_W4_DRAWREC: a native draw record built at W4 (b0196FF40)
 * func_0001036C publication, verified against the renderer at consumption.
 *
 * Diagnostic only. Nothing here changes guest memory, commands, DMA, barriers,
 * IRQs or renderer behaviour, and no consumer uses a record instead of the
 * walker's own decode: this establishes identity and state agreement first.
 *
 * Producer (one W4 lane thread per invocation; several lanes concurrently):
 *   begin()        at 0x1036C: open an invocation for this thread.
 *   geom_put()     before every non-command 0x40A0 PUT of the invocation: copy the
 *                  final LS source bytes (post-fixup) into the thread's scratch.
 *   cmd_put()      before the command-block PUT (ea == cmd_slot_ea): decode the
 *                  exact bytes being published into a Rec, derive per-batch index
 *                  range and hash from this invocation's own geometry bytes, and
 *                  insert it PENDING.
 *   put_done()     after that PUT (0x41A0): mark it PUBLISHED.
 *   abort()/end()  close the invocation (abort publishes a NOP and no record).
 *
 * Consumer (the single FIFO walker thread):
 *   on_draw()      for every backend indexed draw, find the record whose command
 *                  block holds the walker's FIFO offset, confirm the generation
 *                  (live command bytes equal the record's), then compare every
 *                  field the renderer decoded with the record.
 *
 * Included by src/gt5p_w4_drawrec_impl.h (runtime) and scripts/test/w4_drawrec.py. */
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace w4drawrec {

static constexpr uint32_t kMaxBatches   = 32u;
static constexpr uint32_t kMaxExtents   = 8u;
static constexpr uint32_t kMaxCmd       = 256u;
static constexpr uint32_t kBuckets      = 16384u;   /* keyed by cmd_ea >> 6 */
static constexpr uint32_t kNone         = 0xFFFFFFFFu;
static constexpr uint32_t kScratchBytes = 256u * 1024u;
static constexpr uint32_t kMaxSamples   = 12u;

enum RecFlag : uint32_t {
    F_FP_PATCH     = 1u << 0,  /* 0x08E4 in the block (FP program from W4) */
    F_INVALIDATE   = 1u << 1,  /* 0x1710 in the block (aux semaphore variant) */
    F_UNSUP_METHOD = 1u << 2,  /* a method this decoder does not model */
    F_IDX_NOT_U16  = 1u << 3,
    F_IDX_NOT_MAIN = 1u << 4,
    F_IDX_OUTSIDE  = 1u << 5,  /* index bytes not inside this invocation's geometry */
    F_NO_DRAW      = 1u << 6,  /* no 0x1824 batch */
    F_TOO_MANY     = 1u << 7,  /* > kMaxBatches batches or > 16 attrs */
    F_GEOM_TRUNC   = 1u << 8,  /* geometry larger than the thread scratch */
    F_IO_MAP       = 1u << 9,  /* cmd_ea - io_base disagrees with the IO mapping */
    F_PRIM         = 1u << 10, /* begin argument is not TRIANGLES (5) */
    F_JUMP         = 1u << 11, /* block ends in a jump/call, not NOP padding */
};

enum RecState : uint32_t { REC_PENDING = 0, REC_PUBLISHED = 1 };

struct Batch { uint32_t first, count, vmin, vmax; uint64_t hash; };
struct Extent { uint32_t ea, len, scratch_off; };

struct Rec {
    uint64_t gen;                 /* monotonic publication id */
    uintptr_t spu_ctx;
    uint32_t cmd_ea, cmd_io, cmd_len;
    uint32_t flags;
    uint32_t attr_mask;           /* attributes the block sets (0x1680 + 4*i) */
    uint32_t attr_off[16];
    uint32_t idx_off, idx_fmt;    /* 0x181C, 0x1820 */
    uint32_t prim;                /* 0x1808 begin argument */
    uint32_t fp;                  /* 0x08E4 argument */
    uint32_t nb;
    Batch b[kMaxBatches];
    uint32_t nx;
    struct { uint32_t ea, len; } x[kMaxExtents];
    uint8_t cmd[kMaxCmd];
    uint8_t bpkt[kMaxBatches];    /* method packet ordinal of each batch (coalescing stops at packet ends) */
    uint32_t next;                /* bucket chain, newest first */
    std::atomic<uint32_t> state;
    /* walker-only */
    uint32_t consumed_idx, consumed_calls;
};

/* Full IO offset -> guest EA (local=1 VRAM, local=0 MAIN), or kNone. */
using ResolveFn = uint32_t (*)(int local, uint32_t off);
using ReadGuestFn = int (*)(uint32_t ea, uint32_t len, uint8_t* dst);
struct LockOps {
    void* ctx;
    void (*lock_excl)(void*);
    void (*unlock_excl)(void*);
    void (*lock_shared)(void*);
    void (*unlock_shared)(void*);
};

/* What the renderer decoded for one backend indexed draw (mirrors the runtime's
 * ps3_w4_drawrec_obs; kept separate so tests need no runtime header). */
struct Obs {
    uint32_t cmd_io, primitive, first, count;
    uint32_t idx_off, idx_dma;
    uint32_t vtx_base_index, vtx_base_offset, restart_enable;
    uint32_t fp_program, begin_epoch;
    uint32_t attr_enabled;
    uint32_t attr_off[16], attr_fmt[16];
    uint32_t gpu_fetch, minmax_valid, carry, vmin, vmax;
    uint64_t tsc_total, tsc_upload;
};

/* Per-thread producer state (one per W4 lane thread). */
struct Inv {
    int open = 0;
    uintptr_t spu_ctx = 0;
    uint32_t cmd_ea = 0, cmd_sz = 0, io_base = 0;
    uint32_t nx = 0, used = 0, trunc = 0;
    Extent x[kMaxExtents] = {};
    uint32_t pending = kNone;     /* record inserted by cmd_put, awaiting put_done */
    uint8_t* scratch = nullptr;   /* kScratchBytes, preallocated by the owner */
};

inline uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
inline uint64_t fnv1a(const uint8_t* p, uint32_t n) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}

struct Stats {
    /* producer */
    std::atomic<uint64_t> invs{0}, recs{0}, published{0}, aborted{0}, nested{0};
    std::atomic<uint64_t> rec_drops{0}, geom_puts{0}, geom_bytes{0}, extent_drops{0};
    std::atomic<uint64_t> cmd_size_mismatch{0}, put_outside_inv{0};
    std::atomic<uint64_t> flag_count[12]{};
    std::atomic<uint64_t> spu_ns{0};
    /* consumer */
    std::atomic<uint64_t> draws{0}, draws_gf{0}, io_unresolved{0}, stale_before_ea{0}, stale_after_ea{0};
    std::atomic<uint64_t> unmatched{0}, pending_race{0}, stale_only{0}, ambiguous{0}, matched{0};
    std::atomic<uint64_t> m_unsupported_rec{0};
    std::atomic<uint64_t> f_attr_eq{0}, f_attr_ne{0}, f_attr_foreign{0};
    std::atomic<uint64_t> f_idx_off_ne{0}, f_idx_fmt_ne{0}, f_prim_ne{0}, f_base_ne{0};
    std::atomic<uint64_t> f_range_unaligned{0}, f_carry{0};
    std::atomic<uint64_t> f_minmax_eq{0}, f_minmax_ne{0}, f_minmax_unavail{0};
    std::atomic<uint64_t> f_hash_eq{0}, f_hash_ne{0}, f_hash_unread{0};
    std::atomic<uint64_t> f_vtx_inside{0}, f_vtx_outside{0};
    std::atomic<uint64_t> verified{0};
    std::atomic<uint64_t> walker_ns{0};
    /* renderer cost (rdtsc ticks) by class */
    std::atomic<uint64_t> tsc_total_verified{0}, tsc_upload_verified{0};
    std::atomic<uint64_t> tsc_total_other{0}, tsc_upload_other{0};
    std::atomic<uint64_t> idx_verified{0};
};

struct Sample { uint64_t gen; uint32_t cmd_io, what, rec_v, obs_v; };
struct StaleSample { uint64_t gen, gen_now; uint32_t cmd_ea, walker_ea, diff_off, len, rec_w, live_w; };

struct Engine {
    Rec* recs = nullptr;
    uint32_t cap = 0;
    std::atomic<uint32_t> n{0};
    std::atomic<uint64_t> gen{0};
    uint32_t buckets[kBuckets];
    ResolveFn resolve = nullptr;
    ReadGuestFn read_guest = nullptr;
    LockOps lock{};
    Stats st;
    Sample samples[kMaxSamples];
    uint32_t nsamples = 0;        /* walker-only */
    StaleSample stale_s[kMaxSamples];
    uint32_t stale_n = 0;         /* walker-only */

    static uint32_t bucket_of(uint32_t ea) { return (ea >> 6) & (kBuckets - 1u); }

    bool init(uint32_t max_recs, ResolveFn r, ReadGuestFn rg, LockOps lk) {
        recs = (Rec*)std::calloc(max_recs, sizeof(Rec));
        if (!recs) return false;
        cap = max_recs;
        for (uint32_t i = 0; i < kBuckets; ++i) buckets[i] = kNone;
        resolve = r; read_guest = rg; lock = lk;
        return true;
    }
    void shutdown() { std::free(recs); recs = nullptr; cap = 0; }
    static size_t bytes_for(uint32_t max_recs) { return (size_t)max_recs * sizeof(Rec) + sizeof(Engine); }

    /* ---------------- producer ---------------- */

    void begin(Inv& v, uintptr_t ctx, uint32_t cmd_ea, uint32_t cmd_sz, uint32_t io_base) {
        if (v.open) st.nested.fetch_add(1, std::memory_order_relaxed);
        v.open = 1; v.spu_ctx = ctx; v.cmd_ea = cmd_ea; v.cmd_sz = cmd_sz; v.io_base = io_base;
        v.nx = 0; v.used = 0; v.trunc = 0; v.pending = kNone;
        st.invs.fetch_add(1, std::memory_order_relaxed);
    }

    /* Classify one 0x40A0 PUT of the open invocation by destination. Returns 1 if
     * it was the command-block PUT (record inserted PENDING), else 0. */
    int put(Inv& v, const uint8_t* ls_src, uint32_t ea, uint32_t sz) {
        if (!v.open) { st.put_outside_inv.fetch_add(1, std::memory_order_relaxed); return 0; }
        if (ea == v.cmd_ea) {
            if (sz != v.cmd_sz) st.cmd_size_mismatch.fetch_add(1, std::memory_order_relaxed);
            cmd_put(v, ls_src, sz);
            return 1;
        }
        geom_put(v, ls_src, ea, sz);
        return 0;
    }

    void geom_put(Inv& v, const uint8_t* src, uint32_t ea, uint32_t sz) {
        st.geom_puts.fetch_add(1, std::memory_order_relaxed);
        if (!src || sz == 0) return;
        /* Split 16 KiB chunks continue the previous extent. */
        if (v.nx && v.x[v.nx - 1].ea + v.x[v.nx - 1].len == ea &&
            v.x[v.nx - 1].scratch_off + v.x[v.nx - 1].len == v.used) {
            if (v.used + sz > kScratchBytes || !v.scratch) { v.trunc = 1; return; }
            std::memcpy(v.scratch + v.used, src, sz);
            v.x[v.nx - 1].len += sz; v.used += sz;
        } else {
            if (v.nx >= kMaxExtents) { st.extent_drops.fetch_add(1, std::memory_order_relaxed); v.trunc = 1; return; }
            if (v.used + sz > kScratchBytes || !v.scratch) { v.trunc = 1; return; }
            std::memcpy(v.scratch + v.used, src, sz);
            v.x[v.nx++] = Extent{ ea, sz, v.used };
            v.used += sz;
        }
        st.geom_bytes.fetch_add(sz, std::memory_order_relaxed);
    }

    /* Bytes [ea, ea+len) of this invocation's geometry, or nullptr. */
    static const uint8_t* geom_at(const Inv& v, uint32_t ea, uint32_t len) {
        for (uint32_t i = 0; i < v.nx; ++i) {
            const Extent& e = v.x[i];
            if (ea >= e.ea && (uint64_t)ea + len <= (uint64_t)e.ea + e.len)
                return v.scratch + e.scratch_off + (ea - e.ea);
        }
        return nullptr;
    }

    /* Decode the exact command bytes about to be published. */
    static void decode(Rec& r, const uint8_t* cmd, uint32_t len) {
        uint32_t i = 0, pk = 0;
        r.prim = kNone; r.idx_off = kNone; r.idx_fmt = kNone; r.fp = kNone;
        while (i + 4 <= len) {
            const uint32_t h = be32(cmd + i);
            i += 4;
            if (h == 0) continue;                              /* NOP */
            ++pk;
            /* old jump, new jump (bit 0), call (bit 1), return */
            if ((h & 0xE0000003u) == 0x20000000u || (h & 3u) != 0u || h == 0x00020000u) {
                r.flags |= F_JUMP; break;
            }
            const uint32_t cnt = (h >> 18) & 0x7FFu;
            const uint32_t m0 = h & 0x1FFCu;
            const bool ninc = (h & 0x40000000u) != 0;
            for (uint32_t k = 0; k < cnt; ++k, i += 4) {
                if (i + 4 > len) { r.flags |= F_UNSUP_METHOD; return; }
                const uint32_t m = ninc ? m0 : m0 + 4u * k;
                const uint32_t d = be32(cmd + i);
                if (m >= 0x1680u && m < 0x16C0u) {
                    const uint32_t a = (m - 0x1680u) >> 2;
                    r.attr_mask |= 1u << a; r.attr_off[a] = d;
                } else if (m == 0x181Cu) r.idx_off = d;
                else if (m == 0x1820u) r.idx_fmt = d;
                else if (m == 0x1808u) { if (d) r.prim = d; }
                else if (m == 0x1824u) {
                    if (r.nb >= kMaxBatches) { r.flags |= F_TOO_MANY; continue; }
                    r.b[r.nb].first = d & 0xFFFFFFu;
                    r.b[r.nb].count = ((d >> 24) & 0xFFu) + 1u;
                    r.bpkt[r.nb] = (uint8_t)pk;
                    r.nb++;
                } else if (m == 0x1710u) r.flags |= F_INVALIDATE;
                else if (m == 0x08E4u) { r.flags |= F_FP_PATCH; r.fp = d; }
                else r.flags |= F_UNSUP_METHOD;
            }
        }
    }

    void cmd_put(Inv& v, const uint8_t* src, uint32_t sz) {
        if (!src || sz == 0 || sz > kMaxCmd) { st.rec_drops.fetch_add(1, std::memory_order_relaxed); return; }
        const uint32_t slot = n.fetch_add(1, std::memory_order_relaxed);
        if (slot >= cap) { st.rec_drops.fetch_add(1, std::memory_order_relaxed); return; }
        Rec& r = recs[slot];
        build_rec(v, src, sz, resolve, r);
        r.gen = gen.fetch_add(1, std::memory_order_relaxed) + 1;
        for (int f = 0; f < 12; ++f) if (r.flags & (1u << f)) st.flag_count[f].fetch_add(1, std::memory_order_relaxed);
        r.consumed_idx = 0; r.consumed_calls = 0;
        r.state.store(REC_PENDING, std::memory_order_relaxed);
        lock.lock_excl(lock.ctx);
        const uint32_t bk = bucket_of(r.cmd_ea);
        r.next = buckets[bk];
        buckets[bk] = slot;
        lock.unlock_excl(lock.ctx);
        v.pending = slot;
        st.recs.fetch_add(1, std::memory_order_relaxed);
    }

    /* Storage-free record of the command bytes src[0..sz) about to be published by
     * invocation v (sz <= kMaxCmd), with per-batch index range/hash from v's own
     * geometry. Pure: also used by the GT5P_W4_IX producer. */
    static void build_rec(const Inv& v, const uint8_t* src, uint32_t sz, ResolveFn resolve, Rec& r,
                          bool batch_stats = true) {
        r.gen = 0; r.flags = 0; r.attr_mask = 0; r.nb = 0; r.nx = 0;
        r.spu_ctx = v.spu_ctx;
        r.cmd_ea = v.cmd_ea; r.cmd_io = v.cmd_ea - v.io_base; r.cmd_len = sz;
        std::memcpy(r.cmd, src, sz);
        decode(r, src, sz);
        if (resolve) {
            const uint32_t chk = resolve(0, r.cmd_io);
            if (chk != r.cmd_ea) r.flags |= F_IO_MAP;
        }
        if (v.trunc) r.flags |= F_GEOM_TRUNC;
        if (!r.nb) r.flags |= F_NO_DRAW;
        if (r.prim != 5u) r.flags |= F_PRIM;
        const bool u16 = r.idx_fmt != kNone && ((r.idx_fmt >> 4) & 0xFu) == 1u;
        const bool main = r.idx_fmt != kNone && (r.idx_fmt & 0xFu) != 0u;
        if (!u16) r.flags |= F_IDX_NOT_U16;
        if (!main) r.flags |= F_IDX_NOT_MAIN;
        /* Per-batch index range and hash from the geometry this invocation wrote. */
        if (!batch_stats) {
            /* caller derives index data itself */
        } else if (u16 && main && r.idx_off != kNone && resolve) {
            for (uint32_t k = 0; k < r.nb; ++k) {
                Batch& b = r.b[k];
                const uint32_t o0 = r.idx_off + b.first * 2u, nbytes = b.count * 2u;
                const uint32_t e0 = resolve(0, o0), e1 = resolve(0, o0 + nbytes - 1u);
                const uint8_t* p = (e0 != kNone && e1 == e0 + nbytes - 1u) ? geom_at(v, e0, nbytes) : nullptr;
                if (!p) { r.flags |= F_IDX_OUTSIDE; b.vmin = kNone; b.vmax = 0; b.hash = 0; continue; }
                uint32_t lo = 0xFFFFFFFFu, hi = 0;
                for (uint32_t j = 0; j < b.count; ++j) {
                    const uint32_t ix = ((uint32_t)p[2 * j] << 8) | p[2 * j + 1];
                    if (ix < lo) lo = ix;
                    if (ix > hi) hi = ix;
                }
                b.vmin = lo; b.vmax = hi; b.hash = fnv1a(p, nbytes);
            }
        } else if (r.nb) {
            r.flags |= F_IDX_OUTSIDE;
        }
        r.nx = v.nx < kMaxExtents ? v.nx : kMaxExtents;
        for (uint32_t k = 0; k < r.nx; ++k) { r.x[k].ea = v.x[k].ea; r.x[k].len = v.x[k].len; }
    }

    void put_done(Inv& v) {
        if (!v.open || v.pending == kNone) return;
        recs[v.pending].state.store(REC_PUBLISHED, std::memory_order_release);
        v.pending = kNone;
        st.published.fetch_add(1, std::memory_order_relaxed);
    }

    void abort(Inv& v) {
        if (v.open) st.aborted.fetch_add(1, std::memory_order_relaxed);
        v.open = 0; v.pending = kNone;
    }

    void end(Inv& v) {
        /* A record whose PUT never reported done stays PENDING (never matched). */
        v.open = 0; v.pending = kNone;
    }

    /* ---------------- consumer ---------------- */

    void sample(const Rec& r, uint32_t io, uint32_t what, uint32_t rv, uint32_t ov) {
        if (nsamples < kMaxSamples) samples[nsamples++] = Sample{ r.gen, io, what, rv, ov };
    }

    bool inside_extents(const Rec& r, uint32_t ea, uint32_t len) const {
        for (uint32_t k = 0; k < r.nx; ++k)
            if (ea >= r.x[k].ea && (uint64_t)ea + len <= (uint64_t)r.x[k].ea + r.x[k].len) return true;
        return false;
    }

    /* Bytes per attribute element, from the RSX vertex format word (type, size, stride). */
    static uint32_t attr_elem_bytes(uint32_t fmt) {
        const uint32_t type = fmt & 0xFu, size = (fmt >> 4) & 0xFu;
        switch (type) {
            case 1: return 2u * size;       /* S1 */
            case 2: return 4u * size;       /* F */
            case 3: return 2u * size;       /* SF (half) */
            case 4: return 4u;              /* UB */
            case 5: return 2u * size;       /* S32K */
            case 6: return 4u;              /* CMP */
            case 7: return size;            /* UB256 */
            default: return 4u * size;
        }
    }

    void on_draw(const Obs& o) {
        st.draws.fetch_add(1, std::memory_order_relaxed);
        if (o.gpu_fetch) st.draws_gf.fetch_add(1, std::memory_order_relaxed);
        uint32_t cand[4]; uint32_t nc = 0;
        bool saw_pending = false, saw_stale = false;
        uint8_t live[kMaxCmd];
        /* The walker can reach a block through any IO alias of it: match by guest EA. */
        const uint32_t ea = resolve ? resolve(0, o.cmd_io) : kNone;
        if (ea == kNone) { st.unmatched.fetch_add(1, std::memory_order_relaxed); st.io_unresolved.fetch_add(1, std::memory_order_relaxed);
                           st.tsc_total_other.fetch_add(o.tsc_total, std::memory_order_relaxed);
                           st.tsc_upload_other.fetch_add(o.tsc_upload, std::memory_order_relaxed); return; }
        lock.lock_shared(lock.ctx);
        /* A block (<= kMaxCmd bytes) starts at most kMaxCmd bytes before ea: look in the
         * buckets of the 64-byte lines from ea back to ea - kMaxCmd. */
        for (uint32_t d = 0; d <= kMaxCmd / 64u; ++d) {
            if (ea < 64u * d) break;
            const uint32_t bk = bucket_of(ea - 64u * d);
            for (uint32_t s = buckets[bk]; s != kNone; s = recs[s].next) {
                const Rec& r = recs[s];
                if (ea < r.cmd_ea || ea >= r.cmd_ea + r.cmd_len) continue;
                if (r.state.load(std::memory_order_acquire) != REC_PUBLISHED) { saw_pending = true; continue; }
                if (!read_guest || !read_guest(r.cmd_ea, r.cmd_len, live)) { saw_stale = true; continue; }
                if (std::memcmp(live, r.cmd, r.cmd_len) != 0) {
                    saw_stale = true;
                    if (stale_n < kMaxSamples) {
                        uint32_t d = 0; while (d < r.cmd_len && live[d] == r.cmd[d]) ++d;
                        d &= ~3u;
                        stale_s[stale_n++] = StaleSample{ r.gen, gen.load(std::memory_order_relaxed), r.cmd_ea, ea, d, r.cmd_len,
                                                          be32(r.cmd + d), be32(live + d) };
                    }
                    /* Where the difference starts: inside the methods the walker decodes, or past them. */
                    uint32_t d = 0; while (d < r.cmd_len && live[d] == r.cmd[d]) ++d;
                    if (d < (ea - r.cmd_ea) + 4u) st.stale_before_ea.fetch_add(1, std::memory_order_relaxed);
                    else st.stale_after_ea.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                if (nc < 4) cand[nc++] = s;
            }
        }
        lock.unlock_shared(lock.ctx);

        bool verified_draw = false;
        if (saw_pending) {
            /* A replacement is being published over this slot: the walker may be reading
             * either generation, so attribute the draw to neither. */
            st.pending_race.fetch_add(1, std::memory_order_relaxed);
        } else if (nc == 0) {
            if (saw_stale) st.stale_only.fetch_add(1, std::memory_order_relaxed);
            else st.unmatched.fetch_add(1, std::memory_order_relaxed);
            /* A few unmatched draws, for locating what the walker reads instead. */
            if (nsamples < kMaxSamples / 2u) samples[nsamples++] = Sample{ 0, o.cmd_io, 6u, ea, o.idx_off };
        } else if (nc > 1) {
            st.ambiguous.fetch_add(1, std::memory_order_relaxed);
        } else {
            st.matched.fetch_add(1, std::memory_order_relaxed);
            verified_draw = compare(recs[cand[0]], o);
        }
        if (verified_draw) {
            st.verified.fetch_add(1, std::memory_order_relaxed);
            st.idx_verified.fetch_add(o.count, std::memory_order_relaxed);
            st.tsc_total_verified.fetch_add(o.tsc_total, std::memory_order_relaxed);
            st.tsc_upload_verified.fetch_add(o.tsc_upload, std::memory_order_relaxed);
        } else {
            st.tsc_total_other.fetch_add(o.tsc_total, std::memory_order_relaxed);
            st.tsc_upload_other.fetch_add(o.tsc_upload, std::memory_order_relaxed);
        }
    }

    /* Field-by-field: does the renderer's decoded draw equal the record? */
    bool compare(Rec& r, const Obs& o) {
        bool ok = true;
        const uint32_t unsup = F_UNSUP_METHOD | F_IDX_NOT_U16 | F_IDX_NOT_MAIN | F_IDX_OUTSIDE |
                               F_NO_DRAW | F_TOO_MANY | F_GEOM_TRUNC | F_IO_MAP | F_PRIM | F_JUMP;
        if (r.flags & unsup) { st.m_unsupported_rec.fetch_add(1, std::memory_order_relaxed); ok = false; }
        r.consumed_calls++;
        r.consumed_idx += o.count;
        /* Attributes: every attribute the block set must equal the renderer's; an
         * attribute the renderer reads that the block did not set comes from older state. */
        for (uint32_t a = 0; a < 16; ++a) {
            const uint32_t bit = 1u << a;
            if (r.attr_mask & bit) {
                if (r.attr_off[a] == o.attr_off[a]) st.f_attr_eq.fetch_add(1, std::memory_order_relaxed);
                else { st.f_attr_ne.fetch_add(1, std::memory_order_relaxed); sample(r, o.cmd_io, 0x100u + a, r.attr_off[a], o.attr_off[a]); ok = false; }
            } else if (o.attr_enabled & bit) {
                st.f_attr_foreign.fetch_add(1, std::memory_order_relaxed); ok = false;
            }
        }
        if (r.idx_off != o.idx_off) { st.f_idx_off_ne.fetch_add(1, std::memory_order_relaxed); sample(r, o.cmd_io, 1, r.idx_off, o.idx_off); ok = false; }
        if (r.idx_fmt != o.idx_dma) { st.f_idx_fmt_ne.fetch_add(1, std::memory_order_relaxed); sample(r, o.cmd_io, 2, r.idx_fmt, o.idx_dma); ok = false; }
        if (o.primitive != 5u || r.prim != 5u) { st.f_prim_ne.fetch_add(1, std::memory_order_relaxed); ok = false; }
        if (o.vtx_base_index || o.vtx_base_offset || o.restart_enable) { st.f_base_ne.fetch_add(1, std::memory_order_relaxed); ok = false; }
        if (o.carry) { st.f_carry.fetch_add(1, std::memory_order_relaxed); ok = false; }
        /* The call must be a whole run of the record's batches. */
        uint32_t k0 = kNone, k1 = kNone, lo = 0xFFFFFFFFu, hi = 0;
        {
            uint32_t pos = o.first;
            for (uint32_t k = 0; k < r.nb; ++k) {
                if (r.b[k].first == pos && pos < o.first + o.count) {
                    if (k0 == kNone) k0 = k;
                    k1 = k; pos += r.b[k].count;
                    if (r.b[k].vmin < lo) lo = r.b[k].vmin;
                    if (r.b[k].vmax > hi) hi = r.b[k].vmax;
                }
            }
            if (k0 == kNone || pos != o.first + o.count) {
                st.f_range_unaligned.fetch_add(1, std::memory_order_relaxed);
                sample(r, o.cmd_io, 3, k0 == kNone ? kNone : r.b[k0].first, o.first);
                return false;
            }
        }
        if (o.minmax_valid && !o.carry) {
            if (o.vmin == lo && o.vmax == hi) st.f_minmax_eq.fetch_add(1, std::memory_order_relaxed);
            else { st.f_minmax_ne.fetch_add(1, std::memory_order_relaxed); sample(r, o.cmd_io, 4, lo, o.vmin); ok = false; }
        } else {
            st.f_minmax_unavail.fetch_add(1, std::memory_order_relaxed); ok = false;
        }
        /* The index bytes the renderer reads now equal the bytes W4 published. */
        {
            static thread_local uint8_t buf[1024u * 2u];
            bool hashed = true;
            for (uint32_t k = k0; k <= k1 && hashed; ++k) {
                const Batch& b = r.b[k];
                const uint32_t nbytes = b.count * 2u;
                const uint32_t e0 = resolve ? resolve(0, r.idx_off + b.first * 2u) : kNone;
                if (e0 == kNone || nbytes > sizeof(buf) || !read_guest || !read_guest(e0, nbytes, buf)) { hashed = false; break; }
                if (fnv1a(buf, nbytes) != b.hash) {
                    st.f_hash_ne.fetch_add(1, std::memory_order_relaxed);
                    sample(r, o.cmd_io, 5, (uint32_t)b.hash, (uint32_t)fnv1a(buf, nbytes));
                    ok = false; hashed = false; break;
                }
            }
            if (hashed) st.f_hash_eq.fetch_add(1, std::memory_order_relaxed);
            else if (ok) { st.f_hash_unread.fetch_add(1, std::memory_order_relaxed); ok = false; }
        }
        /* Every vertex byte the renderer reads for [lo, hi] lies in this invocation's geometry. */
        if (lo <= hi) {
            bool inside = true;
            for (uint32_t a = 0; a < 16 && inside; ++a) {
                if (!(o.attr_enabled & (1u << a))) continue;
                const uint32_t off = o.attr_off[a];
                const uint32_t stride = (o.attr_fmt[a] >> 8) & 0xFFu;
                const uint32_t eb = attr_elem_bytes(o.attr_fmt[a]);
                if (!(off >> 31)) { inside = false; break; }   /* VRAM attribute */
                const uint64_t b0 = (uint64_t)(off & 0x7FFFFFFFu) + (uint64_t)lo * stride;
                const uint64_t b1 = (uint64_t)(off & 0x7FFFFFFFu) + (uint64_t)hi * stride + eb;
                if (b1 > 0xFFFFFFFFull || !resolve) { inside = false; break; }
                const uint32_t e0 = resolve(0, (uint32_t)b0), e1 = resolve(0, (uint32_t)(b1 - 1));
                if (e0 == kNone || e1 != e0 + (uint32_t)(b1 - 1 - b0) ||
                    !inside_extents(r, e0, (uint32_t)(b1 - b0))) inside = false;
            }
            if (inside) st.f_vtx_inside.fetch_add(1, std::memory_order_relaxed);
            else { st.f_vtx_outside.fetch_add(1, std::memory_order_relaxed); ok = false; }
        }
        return ok;
    }

    /* Coverage of published records by the walker (call after quiesce). */
    void coverage(uint64_t& full, uint64_t& partial, uint64_t& none, uint64_t& over) const {
        full = partial = none = over = 0;
        const uint32_t m = n.load() < cap ? n.load() : cap;
        for (uint32_t s = 0; s < m; ++s) {
            const Rec& r = recs[s];
            if (r.state.load() != REC_PUBLISHED) continue;
            uint32_t tot = 0;
            for (uint32_t k = 0; k < r.nb; ++k) tot += r.b[k].count;
            if (r.consumed_idx == 0) none++;
            else if (r.consumed_idx == tot) full++;
            else if (r.consumed_idx < tot) partial++;
            else over++;
        }
    }
};

} // namespace w4drawrec
