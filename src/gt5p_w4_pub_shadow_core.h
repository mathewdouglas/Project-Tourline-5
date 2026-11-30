/* Production core for GT5P_W4_PUB_SHADOW (diagnostic-only W4 publication snapshot observer).
 *
 * Included by both src/gt5p_w4_pub_shadow.cpp (runtime) and scripts/test/w4_pub_shadow.py
 * (synthetic lifecycle/range/concurrency tests) so tests exercise the exact production logic.
 *
 * Properties:
 * - CPU-only bounded append-only arena (hard cap <= 128 MiB including metadata/index).
 * - Zero recycling during an armed window; zero GPU fence binding; zero hot-path malloc.
 * - Never modifies guest memory, commands, barriers, or renderer behavior.
 * - Overflow or metadata races decline observation with explicit counters; never stall guest.
 */
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace w4pub {

static constexpr uint32_t kMaxInvs      = 32768u;
static constexpr uint32_t kMaxExtents   = 65536u;
static constexpr uint32_t kCmdBuckets   = 16384u; /* power of 2; keyed by (cmd_ea >> 8) */
static constexpr uint32_t kMaxHardMiB   = 128u;
static constexpr uint32_t kDefaultPayMB = 96u;
static constexpr uint32_t kInvalidIdx   = 0xFFFFFFFFu;
static constexpr uint32_t kMaxMismatchesLog = 8u;

enum InvState : uint32_t {
    INV_IN_PROGRESS = 0,
    INV_PUBLISHED   = 1,
    INV_ABORTED     = 2,
    INV_DROPPED     = 3
};

struct GeomExtent {
    uint32_t ea;
    uint32_t len;
    uint32_t arena_off;
    uint32_t next_ext;      /* next extent index in same PubInv, or kInvalidIdx */
    uint32_t read_count;    /* walker-only counter (single walker thread) */
    uint32_t last_draw_seq; /* walker-only draw_seq of last read */
};

struct PubInv {
    uint64_t inv_id;
    uintptr_t spu_ctx_id;
    int32_t  image_id;
    uint32_t spu_pass;
    uint32_t w4_ctx_ls;
    uint32_t cmd_slot_ea;
    uint32_t cmd_slot_size;
    uint32_t aux_sem_ea;
    uint32_t fp_flag;
    uint32_t cmd_arena_off;
    uint32_t cmd_captured_len;
    uint32_t first_ext;
    uint32_t last_ext;
    uint32_t ext_count;
    uint32_t expected_idx_off;  /* parsed from 0x181C in cmd block, or kInvalidIdx */
    uint32_t expected_vtx0_off; /* parsed from 0x1680 in cmd block, or kInvalidIdx */
    uint32_t has_draw_index;
    uint32_t next_bucket;       /* chain in cmd_buckets[] */
    uint32_t draw_match_count;  /* walker-only */
    std::atomic<uint32_t> state;
};

struct MismatchSample {
    uint64_t inv_id;
    uint32_t ea;
    uint32_t len;
    uint32_t diff_off;
    uint8_t  snap_byte;
    uint8_t  live_byte;
    uint8_t  is_idx;
};

/* Callback to resolve RSX (local=1 VRAM, local=0 MAIN) 1 MiB page -> guest EA, or 0xFFFFFFFFu. */
using ResolvePageFn = uint32_t (*)(int local, uint32_t page_off);
/* Callback to read checked guest RAM bytes into dst; returns 1 on success, 0 if unmapped/out-of-range. */
using ReadGuestFn   = int (*)(uint32_t ea, uint32_t len, uint8_t* dst);
/* Minimal lock abstraction so tests can use std::mutex and runtime can use SRWLOCK. */
struct LockOps {
    void* ctx;
    void (*lock_excl)(void*);
    void (*unlock_excl)(void*);
    void (*lock_shared)(void*);
    void (*unlock_shared)(void*);
};

struct Stats {
    /* Producer side (atomic for multi-lane SPU threads) */
    std::atomic<uint64_t> invs_started{0};
    std::atomic<uint64_t> invs_published{0};
    std::atomic<uint64_t> invs_aborted{0};
    std::atomic<uint64_t> invs_nested_reentry{0};
    std::atomic<uint64_t> invs_image_change{0};
    std::atomic<uint64_t> invs_fp_patch{0};
    std::atomic<uint64_t> aux_sem_puts{0};
    std::atomic<uint64_t> geom_extents{0};
    std::atomic<uint64_t> geom_split_16k{0};
    std::atomic<uint64_t> geom_bytes_captured{0};
    std::atomic<uint64_t> cmd_bytes_captured{0};
    std::atomic<uint64_t> arena_full_drops{0};
    std::atomic<uint64_t> meta_full_drops{0};
    std::atomic<uint64_t> invalid_extents{0};
    std::atomic<uint64_t> spu_obs_ns{0};

    /* Walker side (single walker thread, atomic for safe read after quiesce) */
    std::atomic<uint64_t> draws_seen{0};
    std::atomic<uint64_t> draws_matched_unique{0};
    std::atomic<uint64_t> draws_ambiguous_gen{0};
    std::atomic<uint64_t> draws_metadata_race{0};
    std::atomic<uint64_t> draws_unmatched{0};
    std::atomic<uint64_t> draws_unsupported{0};

    std::atomic<uint64_t> idx_eq_spans{0};
    std::atomic<uint64_t> idx_eq_bytes{0};
    std::atomic<uint64_t> idx_mismatch_spans{0};
    std::atomic<uint64_t> idx_mismatch_bytes{0};
    std::atomic<uint64_t> idx_incomplete_spans{0};
    std::atomic<uint64_t> idx_vram_or_unmapped{0};

    std::atomic<uint64_t> vtx_eq_spans{0};
    std::atomic<uint64_t> vtx_eq_bytes{0};
    std::atomic<uint64_t> vtx_mismatch_spans{0};
    std::atomic<uint64_t> vtx_mismatch_bytes{0};
    std::atomic<uint64_t> vtx_incomplete_spans{0};
    std::atomic<uint64_t> vtx_vram_or_unmapped{0};
    std::atomic<uint64_t> vtx_cache_hit_unobserved{0};
    std::atomic<uint64_t> vtx_cache_hit_bytes{0};

    std::atomic<uint64_t> repeated_reads_same_draw{0};
    std::atomic<uint64_t> repeated_reads_later_draw{0};
    std::atomic<uint64_t> walker_obs_ns{0};
};

/* Per-SPU-thread transient invocation cursor (no cross-thread sharing). */
struct ThreadInvState {
    uint32_t inv_idx = kInvalidIdx;
    uintptr_t spu_ctx_id = 0;
    int32_t  image_id = -1;
    uint32_t w4_ctx_ls = 0;
    uint32_t cmd_slot_ea = 0;
    uint32_t in_geom_flush = 0;
    uint32_t in_cmd_phase = 0;
    uint32_t entered_1036c = 0;
};

struct ShadowEngine {
    uint8_t*    arena = nullptr;
    size_t      arena_cap = 0;
    std::atomic<size_t> arena_used{0};

    PubInv*     invs = nullptr;
    std::atomic<uint32_t> inv_count{0};

    GeomExtent* exts = nullptr;
    std::atomic<uint32_t> ext_count{0};

    uint32_t*   cmd_buckets = nullptr;
    std::atomic<uint64_t> next_inv_id{1};

    ResolvePageFn resolve_page = nullptr;
    ReadGuestFn   read_guest   = nullptr;
    LockOps       lock{};

    Stats stats;
    MismatchSample mismatches[kMaxMismatchesLog]{};
    uint32_t mismatch_log_n = 0;

    /* Walker-thread active draw state (single consumer thread). */
    uint32_t active_inv_idx = kInvalidIdx;
    uint32_t active_draw_seq = 0;

    static size_t metadata_bytes() {
        return sizeof(PubInv) * kMaxInvs +
               sizeof(GeomExtent) * kMaxExtents +
               sizeof(uint32_t) * kCmdBuckets;
    }

    bool init(uint32_t total_budget_mb, ResolvePageFn res_fn, ReadGuestFn rd_fn, LockOps lk) {
        shutdown();
        if (total_budget_mb == 0) total_budget_mb = kDefaultPayMB + 8u;
        if (total_budget_mb > kMaxHardMiB) total_budget_mb = kMaxHardMiB;
        const size_t meta_b = metadata_bytes();
        const size_t total_b = (size_t)total_budget_mb * 1024u * 1024u;
        if (total_b <= meta_b + 65536u) return false;
        arena_cap = total_b - meta_b;

        arena = (uint8_t*)std::malloc(arena_cap);
        invs = (PubInv*)std::calloc(kMaxInvs, sizeof(PubInv));
        exts = (GeomExtent*)std::calloc(kMaxExtents, sizeof(GeomExtent));
        cmd_buckets = (uint32_t*)std::malloc(sizeof(uint32_t) * kCmdBuckets);
        if (!arena || !invs || !exts || !cmd_buckets) { shutdown(); return false; }

        /* Touch every 4 KiB page before arming so hot-path has zero page-fault stalls. */
        for (size_t off = 0; off < arena_cap; off += 4096u) arena[off] = 0;
        for (uint32_t i = 0; i < kCmdBuckets; ++i) cmd_buckets[i] = kInvalidIdx;

        arena_used.store(0, std::memory_order_relaxed);
        inv_count.store(0, std::memory_order_relaxed);
        ext_count.store(0, std::memory_order_relaxed);
        next_inv_id.store(1, std::memory_order_relaxed);
        resolve_page = res_fn;
        read_guest = rd_fn;
        lock = lk;
        active_inv_idx = kInvalidIdx;
        active_draw_seq = 0;
        mismatch_log_n = 0;
        return true;
    }

    void shutdown() {
        std::free(arena); arena = nullptr; arena_cap = 0;
        std::free(invs); invs = nullptr;
        std::free(exts); exts = nullptr;
        std::free(cmd_buckets); cmd_buckets = nullptr;
    }

    static inline uint32_t bucket_of(uint32_t ea) {
        return (ea >> 8) & (kCmdBuckets - 1u);
    }

    static inline uint32_t be32(const uint8_t* p) {
        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
               ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
    }

    /* Allocate bytes from append-only arena; returns kInvalidIdx on exhaustion. */
    uint32_t arena_alloc(uint32_t len) {
        if (len == 0) return kInvalidIdx;
        const size_t aligned = ((size_t)len + 15u) & ~size_t(15u);
        size_t cur = arena_used.load(std::memory_order_relaxed);
        while (true) {
            if (cur + aligned > arena_cap) {
                stats.arena_full_drops.fetch_add(1, std::memory_order_relaxed);
                return kInvalidIdx;
            }
            if (arena_used.compare_exchange_weak(cur, cur + aligned,
                                                 std::memory_order_acq_rel,
                                                 std::memory_order_relaxed)) {
                return (uint32_t)cur;
            }
        }
    }

    uint32_t alloc_inv(uintptr_t spu_ctx_id, int32_t image_id, uint32_t spu_pass,
                       uint32_t w4_ctx_ls, uint32_t cmd_slot_ea, uint32_t cmd_slot_size,
                       uint32_t aux_sem_ea, uint32_t fp_flag) {
        const uint32_t idx = inv_count.fetch_add(1, std::memory_order_acq_rel);
        if (idx >= kMaxInvs) {
            inv_count.store(kMaxInvs, std::memory_order_relaxed);
            stats.meta_full_drops.fetch_add(1, std::memory_order_relaxed);
            return kInvalidIdx;
        }
        PubInv& v = invs[idx];
        v.inv_id = next_inv_id.fetch_add(1, std::memory_order_relaxed);
        v.spu_ctx_id = spu_ctx_id;
        v.image_id = image_id;
        v.spu_pass = spu_pass;
        v.w4_ctx_ls = w4_ctx_ls;
        v.cmd_slot_ea = cmd_slot_ea;
        v.cmd_slot_size = cmd_slot_size;
        v.aux_sem_ea = aux_sem_ea;
        v.fp_flag = fp_flag;
        v.cmd_arena_off = kInvalidIdx;
        v.cmd_captured_len = 0;
        v.first_ext = kInvalidIdx;
        v.last_ext = kInvalidIdx;
        v.ext_count = 0;
        v.expected_idx_off = kInvalidIdx;
        v.expected_vtx0_off = kInvalidIdx;
        v.has_draw_index = 0;
        v.next_bucket = kInvalidIdx;
        v.draw_match_count = 0;
        v.state.store(INV_IN_PROGRESS, std::memory_order_release);
        stats.invs_started.fetch_add(1, std::memory_order_relaxed);

        /* Insert into cmd_buckets right away as IN_PROGRESS so metadata races are visible! */
        if (cmd_slot_ea != 0 && cmd_slot_size != 0 && cmd_slot_size <= 512u &&
            (uint64_t)cmd_slot_ea + cmd_slot_size <= 0x100000000ull) {
            const uint32_t b = bucket_of(cmd_slot_ea);
            lock.lock_excl(lock.ctx);
            v.next_bucket = cmd_buckets[b];
            cmd_buckets[b] = idx;
            lock.unlock_excl(lock.ctx);
        }
        return idx;
    }

    /* Parse BE RSX methods inside W4's 64..176 B command block to extract idx/vtx0 offsets. */
    static void parse_cmd_block(PubInv& v, const uint8_t* bytes, uint32_t len) {
        const uint32_t nwords = len / 4u;
        uint32_t i = 0;
        while (i < nwords) {
            const uint32_t hdr = be32(bytes + i * 4u);
            if (hdr == 0u) { ++i; continue; } /* NOP */
            const uint32_t type = (hdr >> 29) & 7u;
            if (type == 1u || type == 2u) break; /* JUMP / CALL */
            const uint32_t non_inc = (hdr & 0x40000000u) != 0u;
            const uint32_t count = (hdr >> 18) & 0x7FFu;
            const uint32_t method = hdr & 0xFFFCu;
            ++i;
            if (count == 0u || i + count > nwords) break;
            for (uint32_t j = 0; j < count; ++j, ++i) {
                const uint32_t m = non_inc ? method : (method + j * 4u);
                const uint32_t val = be32(bytes + i * 4u);
                if (m == 0x181Cu) v.expected_idx_off = val;
                else if (m == 0x1680u) v.expected_vtx0_off = val;
                else if (m == 0x1824u) v.has_draw_index = 1u;
            }
        }
    }

    /* --- Producer hooks (SPU lane threads) --- */

    void on_geom_flush_begin(ThreadInvState& ts, uintptr_t spu_ctx_id, int32_t image_id,
                             uint32_t spu_pass, uint32_t w4_ctx_ls, uint32_t cmd_slot_ea,
                             uint32_t cmd_slot_size, uint32_t aux_sem_ea, uint32_t fp_flag) {
        ts.in_geom_flush = 1;
        /* If an active invocation already matches this context/descriptor, keep appending to it. */
        if (ts.inv_idx != kInvalidIdx) {
            if (ts.spu_ctx_id == spu_ctx_id && ts.image_id == image_id &&
                ts.w4_ctx_ls == w4_ctx_ls && ts.cmd_slot_ea == cmd_slot_ea) {
                return;
            }
            /* Different context/image/descriptor while previous not closed -> close previous cleanly. */
            if (ts.image_id != image_id) stats.invs_image_change.fetch_add(1, std::memory_order_relaxed);
            else stats.invs_nested_reentry.fetch_add(1, std::memory_order_relaxed);
            invs[ts.inv_idx].state.store(INV_DROPPED, std::memory_order_release);
            ts.inv_idx = kInvalidIdx;
        }
        /* Open a pre-1036C spill invocation (adopted when 0x1036C enters). */
        ts.inv_idx = alloc_inv(spu_ctx_id, image_id, spu_pass, w4_ctx_ls,
                               cmd_slot_ea, cmd_slot_size, aux_sem_ea, fp_flag);
        ts.spu_ctx_id = spu_ctx_id;
        ts.image_id = image_id;
        ts.w4_ctx_ls = w4_ctx_ls;
        ts.cmd_slot_ea = cmd_slot_ea;
        ts.in_cmd_phase = 0;
        ts.entered_1036c = 0;
    }

    void on_pub_enter(ThreadInvState& ts, uintptr_t spu_ctx_id, int32_t image_id,
                      uint32_t spu_pass, uint32_t w4_ctx_ls, uint32_t cmd_slot_ea,
                      uint32_t cmd_slot_size, uint32_t aux_sem_ea, uint32_t fp_flag) {
        if (fp_flag != 0) stats.invs_fp_patch.fetch_add(1, std::memory_order_relaxed);
        /* Adopt matching pre-1036C geometry spill invocation if present. */
        if (ts.inv_idx != kInvalidIdx && !ts.entered_1036c &&
            ts.spu_ctx_id == spu_ctx_id && ts.image_id == image_id &&
            ts.w4_ctx_ls == w4_ctx_ls && ts.cmd_slot_ea == cmd_slot_ea) {
            ts.entered_1036c = 1;
            ts.in_cmd_phase = 0;
            invs[ts.inv_idx].fp_flag = fp_flag;
            invs[ts.inv_idx].aux_sem_ea = aux_sem_ea;
            return;
        }
        if (ts.inv_idx != kInvalidIdx) {
            if (ts.image_id != image_id) stats.invs_image_change.fetch_add(1, std::memory_order_relaxed);
            else stats.invs_nested_reentry.fetch_add(1, std::memory_order_relaxed);
            invs[ts.inv_idx].state.store(INV_DROPPED, std::memory_order_release);
            ts.inv_idx = kInvalidIdx;
        }
        ts.inv_idx = alloc_inv(spu_ctx_id, image_id, spu_pass, w4_ctx_ls,
                               cmd_slot_ea, cmd_slot_size, aux_sem_ea, fp_flag);
        ts.spu_ctx_id = spu_ctx_id;
        ts.image_id = image_id;
        ts.w4_ctx_ls = w4_ctx_ls;
        ts.cmd_slot_ea = cmd_slot_ea;
        ts.in_geom_flush = 0;
        ts.in_cmd_phase = 0;
        ts.entered_1036c = 1;
    }

    void on_cmd_prep(ThreadInvState& ts) {
        ts.in_geom_flush = 0;
        ts.in_cmd_phase = 1;
    }

    void on_abort(ThreadInvState& ts) {
        stats.invs_aborted.fetch_add(1, std::memory_order_relaxed);
        if (ts.inv_idx != kInvalidIdx) {
            invs[ts.inv_idx].state.store(INV_ABORTED, std::memory_order_release);
        }
        ts.in_geom_flush = 0;
        ts.in_cmd_phase = 0;
    }

    /* Called BEFORE spu_wrch(MFC_Cmd, 32) at 0x4128 (is_split16k=1) or 0x4170 (is_split16k=0). */
    void on_put_before(ThreadInvState& ts, const uint8_t* ls_src, uint32_t dst_ea,
                       uint32_t size, int is_split16k) {
        if (ts.inv_idx == kInvalidIdx) return;
        if (!ls_src || size == 0 || (uint64_t)dst_ea + size > 0x100000000ull) {
            stats.invalid_extents.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        PubInv& v = invs[ts.inv_idx];
        if (v.state.load(std::memory_order_relaxed) != INV_IN_PROGRESS) return;

        if (ts.in_cmd_phase && !is_split16k && dst_ea == v.cmd_slot_ea && size <= 512u) {
            const uint32_t aoff = arena_alloc(size);
            if (aoff == kInvalidIdx) {
                v.state.store(INV_DROPPED, std::memory_order_release);
                return;
            }
            std::memcpy(arena + aoff, ls_src, size);
            v.cmd_arena_off = aoff;
            v.cmd_captured_len = size;
            parse_cmd_block(v, arena + aoff, size);
            stats.cmd_bytes_captured.fetch_add(size, std::memory_order_relaxed);
            return;
        }
        if (ts.in_geom_flush) {
            const uint32_t eidx = ext_count.fetch_add(1, std::memory_order_acq_rel);
            if (eidx >= kMaxExtents) {
                ext_count.store(kMaxExtents, std::memory_order_relaxed);
                stats.meta_full_drops.fetch_add(1, std::memory_order_relaxed);
                v.state.store(INV_DROPPED, std::memory_order_release);
                return;
            }
            const uint32_t aoff = arena_alloc(size);
            if (aoff == kInvalidIdx) {
                v.state.store(INV_DROPPED, std::memory_order_release);
                return;
            }
            std::memcpy(arena + aoff, ls_src, size);
            GeomExtent& e = exts[eidx];
            e.ea = dst_ea;
            e.len = size;
            e.arena_off = aoff;
            e.next_ext = kInvalidIdx;
            e.read_count = 0;
            e.last_draw_seq = 0;
            if (v.first_ext == kInvalidIdx) v.first_ext = eidx;
            else exts[v.last_ext].next_ext = eidx;
            v.last_ext = eidx;
            v.ext_count++;
            stats.geom_extents.fetch_add(1, std::memory_order_relaxed);
            if (is_split16k) stats.geom_split_16k.fetch_add(1, std::memory_order_relaxed);
            stats.geom_bytes_captured.fetch_add(size, std::memory_order_relaxed);
            return;
        }
        /* Auxiliary semaphore/ring PUTs (0x10454 / 0x104B4): tracked separately, not geometry. */
        stats.aux_sem_puts.fetch_add(1, std::memory_order_relaxed);
    }

    /* Called at 0x41A0 RIGHT AFTER spu_wrch(MFC_Cmd, 32) completes. */
    void on_put_done(ThreadInvState& ts) {
        ts.in_geom_flush = 0;
        if (ts.in_cmd_phase && ts.inv_idx != kInvalidIdx) {
            PubInv& v = invs[ts.inv_idx];
            if (v.state.load(std::memory_order_relaxed) == INV_IN_PROGRESS &&
                v.cmd_arena_off != kInvalidIdx) {
                v.state.store(INV_PUBLISHED, std::memory_order_release);
                stats.invs_published.fetch_add(1, std::memory_order_relaxed);
            }
            ts.in_cmd_phase = 0;
        }
    }

    /* Called at 0x10764 (single exit of 0x1036C). */
    void on_pub_exit(ThreadInvState& ts) {
        if (ts.inv_idx != kInvalidIdx) {
            PubInv& v = invs[ts.inv_idx];
            if (v.state.load(std::memory_order_relaxed) == INV_IN_PROGRESS) {
                v.state.store(INV_DROPPED, std::memory_order_release);
            }
        }
        ts = ThreadInvState{};
    }

    /* --- Consumer hooks (single RSX FIFO walker thread) --- */

    void log_mismatch(uint64_t inv_id, uint32_t ea, uint32_t len, uint32_t diff_off,
                      uint8_t snap_b, uint8_t live_b, uint8_t is_idx) {
        if (mismatch_log_n < kMaxMismatchesLog) {
            mismatches[mismatch_log_n++] = { inv_id, ea, len, diff_off, snap_b, live_b, is_idx };
        }
    }

    /* Compare a contiguous guest-EA span [ea, ea+len) in WB bytes against inv's captured extents
     * (stitching split >16 KiB PUTs). No partial credit: full span must be covered. */
    void compare_span(PubInv& v, uint32_t ea, uint32_t len, const uint8_t* wb, bool is_idx) {
        if (!wb || len == 0 || (uint64_t)ea + len > 0x100000000ull) {
            if (is_idx) stats.idx_vram_or_unmapped.fetch_add(1, std::memory_order_relaxed);
            else stats.vtx_vram_or_unmapped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        uint64_t cur = ea;
        const uint64_t end = (uint64_t)ea + len;
        bool mismatch = false;
        uint32_t first_diff = 0;
        uint8_t snap_b = 0, live_b = 0;

        while (cur < end) {
            GeomExtent* hit = nullptr;
            uint32_t ei = v.first_ext;
            while (ei != kInvalidIdx) {
                GeomExtent& e = exts[ei];
                if (cur >= e.ea && cur < (uint64_t)e.ea + e.len) {
                    hit = &e;
                    break;
                }
                ei = e.next_ext;
            }
            if (!hit) {
                if (is_idx) stats.idx_incomplete_spans.fetch_add(1, std::memory_order_relaxed);
                else stats.vtx_incomplete_spans.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            const uint64_t avail = (uint64_t)hit->ea + hit->len - cur;
            const uint32_t step = (uint32_t)((end - cur) < avail ? (end - cur) : avail);
            const uint8_t* snap = arena + hit->arena_off + (cur - hit->ea);
            const uint8_t* live = wb + (cur - ea);

            if (hit->read_count > 0) {
                if (hit->last_draw_seq == active_draw_seq)
                    stats.repeated_reads_same_draw.fetch_add(1, std::memory_order_relaxed);
                else
                    stats.repeated_reads_later_draw.fetch_add(1, std::memory_order_relaxed);
            }
            hit->read_count++;
            hit->last_draw_seq = active_draw_seq;

            if (!mismatch && std::memcmp(snap, live, step) != 0) {
                for (uint32_t k = 0; k < step; ++k) {
                    if (snap[k] != live[k]) {
                        mismatch = true;
                        first_diff = (cur - ea) + k;
                        snap_b = snap[k];
                        live_b = live[k];
                        break;
                    }
                }
            }
            cur += step;
        }

        if (mismatch) {
            if (is_idx) {
                stats.idx_mismatch_spans.fetch_add(1, std::memory_order_relaxed);
                stats.idx_mismatch_bytes.fetch_add(len, std::memory_order_relaxed);
            } else {
                stats.vtx_mismatch_spans.fetch_add(1, std::memory_order_relaxed);
                stats.vtx_mismatch_bytes.fetch_add(len, std::memory_order_relaxed);
            }
            log_mismatch(v.inv_id, ea, len, first_diff, snap_b, live_b, is_idx ? 1u : 0u);
        } else {
            if (is_idx) {
                stats.idx_eq_spans.fetch_add(1, std::memory_order_relaxed);
                stats.idx_eq_bytes.fetch_add(len, std::memory_order_relaxed);
            } else {
                stats.vtx_eq_spans.fetch_add(1, std::memory_order_relaxed);
                stats.vtx_eq_bytes.fetch_add(len, std::memory_order_relaxed);
            }
        }
    }

    /* Translate RSX (loc=1 MAIN, loc=0 VRAM) [off, off+len) across 1 MiB pages and compare. */
    void compare_rsx_span(PubInv& v, uint32_t loc, uint32_t off, uint32_t len,
                          const uint8_t* wb, bool is_idx) {
        if (loc != 1u || !wb || len == 0 || (uint64_t)off + len > 0x100000000ull) {
            if (is_idx) stats.idx_vram_or_unmapped.fetch_add(1, std::memory_order_relaxed);
            else stats.vtx_vram_or_unmapped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        uint32_t done = 0;
        while (done < len) {
            const uint32_t cur_off = off + done;
            const uint32_t in_page = cur_off & 0xFFFFFu;
            uint32_t n = 0x100000u - in_page;
            if (n > len - done) n = len - done;
            const uint32_t page_ea = resolve_page(0 /*MAIN*/, cur_off & ~0xFFFFFu);
            if (page_ea == 0xFFFFFFFFu || (uint64_t)page_ea + in_page + n > 0x100000000ull) {
                if (is_idx) stats.idx_vram_or_unmapped.fetch_add(1, std::memory_order_relaxed);
                else stats.vtx_vram_or_unmapped.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            compare_span(v, page_ea + in_page, n, wb + done, is_idx);
            done += n;
        }
    }

    void on_draw_begin(uint32_t cmd_io, uint32_t idx_off, uint32_t idx_dma,
                       uint32_t vtx0_off, uint32_t first, uint32_t count,
                       uint32_t elem_sz, const uint8_t* idx_wb_ptr) {
        active_inv_idx = kInvalidIdx;
        stats.draws_seen.fetch_add(1, std::memory_order_relaxed);
        const uint32_t page_ea = resolve_page(0 /*MAIN*/, cmd_io & ~0xFFFFFu);
        if (page_ea == 0xFFFFFFFFu) {
            stats.draws_unmatched.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const uint32_t cmd_ea = page_ea + (cmd_io & 0xFFFFFu);

        /* Search bucket(cmd_ea) and bucket(cmd_ea - 256) in case cmd block crosses a 256 B line. */
        const uint32_t b0 = bucket_of(cmd_ea);
        const uint32_t b1 = bucket_of(cmd_ea >= 256u ? (cmd_ea - 256u) : 0u);
        uint32_t buckets[2] = { b0, b1 };
        const int nb = (b0 == b1) ? 1 : 2;

        uint32_t matched_idx = kInvalidIdx;
        uint32_t match_count = 0;
        bool saw_in_progress = false;
        uint8_t live_cmd[512];

        lock.lock_shared(lock.ctx);
        for (int bi = 0; bi < nb; ++bi) {
            uint32_t idx = cmd_buckets[buckets[bi]];
            while (idx != kInvalidIdx) {
                PubInv& v = invs[idx];
                if (cmd_ea >= v.cmd_slot_ea && cmd_ea < v.cmd_slot_ea + v.cmd_slot_size) {
                    const uint32_t st = v.state.load(std::memory_order_acquire);
                    if (st == INV_IN_PROGRESS) {
                        saw_in_progress = true;
                    } else if (st == INV_PUBLISHED && v.cmd_arena_off != kInvalidIdx &&
                               v.cmd_captured_len > 0 && v.cmd_captured_len <= sizeof(live_cmd)) {
                        /* Disambiguate reused cmd_slot_ea (ABA / overlapping generations):
                         * verify both parsed idx/vtx0 offsets AND exact command-block bytes! */
                        bool ok = true;
                        if (v.expected_idx_off != kInvalidIdx && v.expected_idx_off != idx_off) ok = false;
                        if (ok && v.expected_vtx0_off != kInvalidIdx && v.expected_vtx0_off != vtx0_off) ok = false;
                        if (ok) {
                            if (!read_guest(v.cmd_slot_ea, v.cmd_captured_len, live_cmd) ||
                                std::memcmp(arena + v.cmd_arena_off, live_cmd, v.cmd_captured_len) != 0) {
                                ok = false;
                            }
                        }
                        if (ok) {
                            matched_idx = idx;
                            match_count++;
                        }
                    }
                }
                idx = v.next_bucket;
            }
        }
        lock.unlock_shared(lock.ctx);

        /* A covering in-progress publication can replace identical command bytes.
         * Do not attribute the draw to an older completed candidate in that race. */
        if (match_count == 1u && !saw_in_progress) {
            active_inv_idx = matched_idx;
            active_draw_seq++;
            invs[matched_idx].draw_match_count++;
            stats.draws_matched_unique.fetch_add(1, std::memory_order_relaxed);
            /* Verify the exact index span just decoded from WB guest memory. */
            const uint32_t idx_loc = (idx_dma & 0xFu) ? 1u : 0u; /* RSX: 1=MAIN, 0=VRAM */
            const uint64_t byte_off = (uint64_t)idx_off + (uint64_t)first * elem_sz;
            const uint64_t byte_len = (uint64_t)count * elem_sz;
            if (byte_off + byte_len <= 0x100000000ull && byte_len <= 0x10000000ull) {
                compare_rsx_span(invs[matched_idx], idx_loc, (uint32_t)byte_off,
                                 (uint32_t)byte_len, idx_wb_ptr, true);
            } else {
                stats.idx_vram_or_unmapped.fetch_add(1, std::memory_order_relaxed);
            }
        } else if (match_count > 1u || (match_count != 0u && saw_in_progress)) {
            stats.draws_ambiguous_gen.fetch_add(1, std::memory_order_relaxed);
        } else if (saw_in_progress) {
            stats.draws_metadata_race.fetch_add(1, std::memory_order_relaxed);
        } else {
            stats.draws_unmatched.fetch_add(1, std::memory_order_relaxed);
        }
    }

    void on_vtx_copy(uint32_t loc, uint32_t src_off, uint32_t len, const uint8_t* wb_ptr) {
        if (active_inv_idx == kInvalidIdx) return;
        compare_rsx_span(invs[active_inv_idx], loc, src_off, len, wb_ptr, false);
    }

    void on_vtx_cache_hit(uint32_t /*loc*/, uint32_t /*src_off*/, uint32_t len) {
        if (active_inv_idx == kInvalidIdx) return;
        stats.vtx_cache_hit_unobserved.fetch_add(1, std::memory_order_relaxed);
        stats.vtx_cache_hit_bytes.fetch_add(len, std::memory_order_relaxed);
    }

    void on_draw_end() {
        active_inv_idx = kInvalidIdx;
    }

    void on_unsupported_draw() {
        stats.draws_seen.fetch_add(1, std::memory_order_relaxed);
        stats.draws_unsupported.fetch_add(1, std::memory_order_relaxed);
    }
};

} // namespace w4pub
