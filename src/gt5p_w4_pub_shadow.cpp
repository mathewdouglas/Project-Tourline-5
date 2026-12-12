/* GT5P_W4_PUB_SHADOW=<start_s>,<len_s>: diagnostic-only W4 (b0196FF40) publication
 * snapshot observer (01.04 only, default OFF).
 *
 * Captures immutable pre-copy LS snapshots at actual 0x40A0 (0x4128 / 0x4170) transfer
 * boundaries, links split >16 KiB geometry PUTs and command-block PUTs to a monotonic
 * per-invocation ID, and verifies WB bytes consumed by the RSX FIFO walker.
 *
 * Preserves 100% of guest writes, RSX commands, barriers, labels, IRQ behavior, and
 * renderer paths. Uses a preallocated, bounded CPU-only append-only arena (<= 128 MiB
 * total including metadata/index) with zero recycling during the window and full CPU
 * quiesce before reporting and freeing. */
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "../spu/spu_context.h"

extern "C" {
#include "ps3emu/chainrec.h"
#include "ps3emu/w4_pub_shadow.h"
extern uint8_t* vm_base;
extern uint32_t cellGcmResolveLocated(int local, uint32_t offset);
extern void gt5p_chain_w4_pub(spu_context* ctx);
}

#include "gt5p_w4_pub_shadow_core.h"

namespace {

constexpr int kSlots = 256;
struct alignas(64) Slot {
    std::atomic<int> busy{0};
    w4pub::ThreadInvState inv{};
};

Slot s_slot[kSlots];
std::atomic<int> s_nslot{0};
std::atomic<bool> s_open{false};
SRWLOCK s_srw = SRWLOCK_INIT;
w4pub::ShadowEngine s_eng;
double s_qpc_ns_per_tick = 100.0;
double s_start_s = 0.0, s_len_s = 0.0;
uint32_t s_budget_mb = 104u;
char s_out_path[512] = {};

thread_local Slot* tl_slot = nullptr;
thread_local bool tl_noslot = false;

inline Slot* get_slot() {
    if (tl_slot) return tl_slot;
    if (tl_noslot) return nullptr;
    const int i = s_nslot.fetch_add(1, std::memory_order_relaxed);
    if (i >= kSlots) { tl_noslot = true; return nullptr; }
    tl_slot = &s_slot[i];
    return tl_slot;
}

struct SlotGuard {
    Slot* s = nullptr;
    bool active = false;
    SlotGuard() {
        s = get_slot();
        if (!s) return;
        s->busy.store(1, std::memory_order_seq_cst);
        if (!s_open.load(std::memory_order_seq_cst)) {
            s->busy.store(0, std::memory_order_release);
            return;
        }
        active = true;
    }
    ~SlotGuard() {
        if (active && s) s->busy.store(0, std::memory_order_release);
    }
};

inline uint64_t qpc_now() {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return (uint64_t)q.QuadPart;
}

inline uint32_t ls_u32(const spu_context* ctx, uint32_t addr) {
    const uint32_t a = addr & 0x3FFFCu;
    const uint8_t* p = ctx->ls + a;
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

void srw_lock_excl(void* c)   { AcquireSRWLockExclusive((SRWLOCK*)c); }
void srw_unlock_excl(void* c) { ReleaseSRWLockExclusive((SRWLOCK*)c); }
void srw_lock_sh(void* c)     { AcquireSRWLockShared((SRWLOCK*)c); }
void srw_unlock_sh(void* c)   { ReleaseSRWLockShared((SRWLOCK*)c); }

int read_guest_checked(uint32_t ea, uint32_t len, uint8_t* dst) {
    if (!vm_base || !dst || len == 0 || ea < 0x10000u ||
        (uint64_t)ea + len > 0xE0000000ull) {
        return 0;
    }
    const uint8_t* cur = vm_base + ea;
    const uint8_t* end = cur + len;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery(cur, &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
        const DWORD access = mi.Protect & 0xFFu;
        if (access != PAGE_READONLY && access != PAGE_READWRITE &&
            access != PAGE_WRITECOPY && access != PAGE_EXECUTE_READ &&
            access != PAGE_EXECUTE_READWRITE && access != PAGE_EXECUTE_WRITECOPY) return 0;
        const uint8_t* next = (const uint8_t*)mi.BaseAddress + mi.RegionSize;
        if (next <= cur) return 0;
        cur = next < end ? next : end;
    }
    /* Mapping can change after VirtualQuery; decline a subsequent access fault. */
    __try {
        std::memcpy(dst, vm_base + ea, len);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ?
                    EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return 0;
    }
    return 1;
}

/* --- Walker callbacks --- */
void cb_draw_begin(uint32_t cmd_io, uint32_t idx_off, uint32_t idx_dma,
                   uint32_t vtx0_off, uint32_t first, uint32_t count,
                   uint32_t elem_sz, const uint8_t* idx_wb_ptr) {
    SlotGuard g;
    if (!g.active) return;
    const uint64_t t0 = qpc_now();
    s_eng.on_draw_begin(cmd_io, idx_off, idx_dma, vtx0_off, first, count, elem_sz, idx_wb_ptr);
    s_eng.stats.walker_obs_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}

void cb_vtx_copy(uint32_t loc, uint32_t src_off, uint32_t len, const uint8_t* wb_ptr) {
    SlotGuard g;
    if (!g.active) return;
    const uint64_t t0 = qpc_now();
    s_eng.on_vtx_copy(loc, src_off, len, wb_ptr);
    s_eng.stats.walker_obs_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}

void cb_vtx_cache_hit(uint32_t loc, uint32_t src_off, uint32_t len) {
    SlotGuard g;
    if (!g.active) return;
    s_eng.on_vtx_cache_hit(loc, src_off, len);
}

void cb_draw_end(void) {
    SlotGuard g;
    if (!g.active) return;
    s_eng.on_draw_end();
}

void cb_unsupported_draw(uint32_t /*cmd_io*/) {
    SlotGuard g;
    if (!g.active) return;
    s_eng.on_unsupported_draw();
}

void write_report(FILE* f, double window_ms, double quiesce_ms, int still_busy) {
    const auto& st = s_eng.stats;
    const size_t pay_used = s_eng.arena_used.load(std::memory_order_relaxed);
    const size_t meta_b = w4pub::ShadowEngine::metadata_bytes();
    uint64_t unique_invs_matched = 0;
    const uint32_t ninv = s_eng.inv_count.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < ninv; ++i) {
        if (s_eng.invs[i].draw_match_count > 0) unique_invs_matched++;
    }
    fprintf(f,
        "[w4-pub-shadow] window=%.1fms quiesce=%.3fms still_busy=%d\n"
        "[w4-pub-shadow] memory: payload=%.2f/%.2f MiB metadata=%.2f MiB total_cap=%.2f MiB (drops: arena=%llu meta=%llu invalid=%llu)\n"
        "[w4-pub-shadow] producer: invs_started=%llu published=%llu aborted=%llu nested=%llu img_chg=%llu fp_patch=%llu aux_sem_puts=%llu\n"
        "[w4-pub-shadow] producer_bytes: geom_extents=%llu split_16k=%llu geom_bytes=%llu cmd_bytes=%llu\n"
        "[w4-pub-shadow] walker_draws: seen=%llu matched_unique=%llu (unique_invs=%llu) ambiguous_gen=%llu metadata_race=%llu unmatched=%llu unsupported=%llu\n"
        "[w4-pub-shadow] idx_cmp: eq=%llu (%llu B) mismatch=%llu (%llu B) incomplete=%llu vram_unmapped=%llu\n"
        "[w4-pub-shadow] vtx_cmp: eq=%llu (%llu B) mismatch=%llu (%llu B) incomplete=%llu vram_unmapped=%llu cache_hit_unobs=%llu (%llu B)\n"
        "[w4-pub-shadow] repeated_reads: same_draw=%llu later_draw=%llu\n"
        "[w4-pub-shadow] observer_cost: spu=%.3fms walker=%.3fms\n",
        window_ms, quiesce_ms, still_busy,
        (double)pay_used / (1024.0 * 1024.0), (double)s_eng.arena_cap / (1024.0 * 1024.0),
        (double)meta_b / (1024.0 * 1024.0), (double)(s_eng.arena_cap + meta_b) / (1024.0 * 1024.0),
        (unsigned long long)st.arena_full_drops.load(),
        (unsigned long long)st.meta_full_drops.load(),
        (unsigned long long)st.invalid_extents.load(),
        (unsigned long long)st.invs_started.load(),
        (unsigned long long)st.invs_published.load(),
        (unsigned long long)st.invs_aborted.load(),
        (unsigned long long)st.invs_nested_reentry.load(),
        (unsigned long long)st.invs_image_change.load(),
        (unsigned long long)st.invs_fp_patch.load(),
        (unsigned long long)st.aux_sem_puts.load(),
        (unsigned long long)st.geom_extents.load(),
        (unsigned long long)st.geom_split_16k.load(),
        (unsigned long long)st.geom_bytes_captured.load(),
        (unsigned long long)st.cmd_bytes_captured.load(),
        (unsigned long long)st.draws_seen.load(),
        (unsigned long long)st.draws_matched_unique.load(),
        (unsigned long long)unique_invs_matched,
        (unsigned long long)st.draws_ambiguous_gen.load(),
        (unsigned long long)st.draws_metadata_race.load(),
        (unsigned long long)st.draws_unmatched.load(),
        (unsigned long long)st.draws_unsupported.load(),
        (unsigned long long)st.idx_eq_spans.load(), (unsigned long long)st.idx_eq_bytes.load(),
        (unsigned long long)st.idx_mismatch_spans.load(), (unsigned long long)st.idx_mismatch_bytes.load(),
        (unsigned long long)st.idx_incomplete_spans.load(), (unsigned long long)st.idx_vram_or_unmapped.load(),
        (unsigned long long)st.vtx_eq_spans.load(), (unsigned long long)st.vtx_eq_bytes.load(),
        (unsigned long long)st.vtx_mismatch_spans.load(), (unsigned long long)st.vtx_mismatch_bytes.load(),
        (unsigned long long)st.vtx_incomplete_spans.load(), (unsigned long long)st.vtx_vram_or_unmapped.load(),
        (unsigned long long)st.vtx_cache_hit_unobserved.load(), (unsigned long long)st.vtx_cache_hit_bytes.load(),
        (unsigned long long)st.repeated_reads_same_draw.load(),
        (unsigned long long)st.repeated_reads_later_draw.load(),
        (double)st.spu_obs_ns.load() / 1e6,
        (double)st.walker_obs_ns.load() / 1e6);
    for (uint32_t i = 0; i < s_eng.mismatch_log_n; ++i) {
        const auto& m = s_eng.mismatches[i];
        fprintf(f, "[w4-pub-shadow] mismatch[%u]: %s inv=%llu ea=0x%08X len=%u off=%u snap=0x%02X live=0x%02X\n",
                i, m.is_idx ? "IDX" : "VTX", (unsigned long long)m.inv_id,
                m.ea, m.len, m.diff_off, m.snap_byte, m.live_byte);
    }
    fflush(f);
}

DWORD WINAPI arm_thread(LPVOID) {
    LARGE_INTEGER hz;
    QueryPerformanceFrequency(&hz);
    s_qpc_ns_per_tick = 1e9 / (double)hz.QuadPart;

    /* Allocate & touch arena 3 s before arming so page faults stay outside window. */
    const double pre_s = s_start_s > 3.0 ? (s_start_s - 3.0) : 0.0;
    if (pre_s > 0.0) Sleep((DWORD)(pre_s * 1000.0));

    w4pub::LockOps lk{ &s_srw, srw_lock_excl, srw_unlock_excl, srw_lock_sh, srw_unlock_sh };
    if (!s_eng.init(s_budget_mb, cellGcmResolveLocated, read_guest_checked, lk)) {
        fprintf(stderr, "[w4-pub-shadow] arena alloc failed (budget=%u MiB)\n", s_budget_mb);
        return 0;
    }

    const double rem_s = s_start_s - pre_s;
    if (rem_s > 0.0) Sleep((DWORD)(rem_s * 1000.0));

    g_ps3_w4_pub_shadow.on_draw_begin = cb_draw_begin;
    g_ps3_w4_pub_shadow.on_vtx_copy = cb_vtx_copy;
    g_ps3_w4_pub_shadow.on_vtx_cache_hit = cb_vtx_cache_hit;
    g_ps3_w4_pub_shadow.on_draw_end = cb_draw_end;
    g_ps3_w4_pub_shadow.on_unsupported_draw = cb_unsupported_draw;

    const uint64_t q0 = qpc_now();
    s_open.store(true, std::memory_order_seq_cst);
    g_ps3_w4_pub_shadow_open = 1;
    fprintf(stderr, "[w4-pub-shadow] armed at %.2fs for %.2fs (budget=%u MiB, payload=%.2f MiB)\n",
            s_start_s, s_len_s, s_budget_mb, (double)s_eng.arena_cap / (1024.0 * 1024.0));

    Sleep((DWORD)(s_len_s * 1000.0));

    g_ps3_w4_pub_shadow_open = 0;
    s_open.store(false, std::memory_order_seq_cst);
    const uint64_t q1 = qpc_now();

    /* Bounded CPU quiesce (up to 2 s) before reading stats or freeing arena. */
    const uint64_t q_start = qpc_now();
    int still_busy = 0;
    for (int iter = 0; iter < 2000; ++iter) {
        still_busy = 0;
        const int n = s_nslot.load(std::memory_order_acquire);
        const int lim = n < kSlots ? n : kSlots;
        for (int i = 0; i < lim; ++i) {
            if (s_slot[i].busy.load(std::memory_order_seq_cst) != 0) still_busy++;
        }
        if (still_busy == 0) break;
        Sleep(1);
    }
    const double quiesce_ms = (double)(qpc_now() - q_start) * s_qpc_ns_per_tick / 1e6;
    const double win_ms = (double)(q1 - q0) * s_qpc_ns_per_tick / 1e6;

    if (still_busy != 0) {
        /* Detailed report walks non-atomic invocation fields. A timeout is not
         * quiescence, so retain the arena and skip both reporting and freeing. */
        fprintf(stderr, "[w4-pub-shadow] INVALID incomplete window: quiesce timed out with %d busy slot(s); retaining arena, no detailed report\n", still_busy);
        return 0;
    }
    write_report(stderr, win_ms, quiesce_ms, still_busy);
    if (s_out_path[0]) {
        if (FILE* f = fopen(s_out_path, "w")) {
            write_report(f, win_ms, quiesce_ms, still_busy);
            fclose(f);
        }
    }
    s_eng.shutdown();
    return 0;
}

} // namespace

/* GT5P_W4_DRAWREC (native W4 draw records) shares these hook entries. */
#include "gt5p_w4_drawrec_impl.h"
/* GT5P_W4_IX (guarded native index preparation) shares them too. */
#include "gt5p_w4_ixcons_impl.h"

extern "C" {

void gt5p_w4_pub_shadow_start(void) {
    gt5p_w4_drawrec_start();
    gt5p_w4_ix_start();
    const char* env = std::getenv("GT5P_W4_PUB_SHADOW");
    if (!env || !env[0] || env[0] == '0') return;
    double a = 0.0, b = 0.0;
    if (sscanf(env, "%lf,%lf", &a, &b) != 2 || b <= 0.0) return;
    s_start_s = a;
    s_len_s = b;
    if (const char* mb = std::getenv("GT5P_W4_PUB_SHADOW_MB")) {
        int v = std::atoi(mb);
        if (v >= 8 && v <= (int)w4pub::kMaxHardMiB) s_budget_mb = (uint32_t)v;
    }
    if (const char* out = std::getenv("GT5P_W4_PUB_SHADOW_OUT")) {
        snprintf(s_out_path, sizeof(s_out_path), "%s", out);
    }
    HANDLE h = CreateThread(nullptr, 0, arm_thread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}

/* --- SPU observer hooks (b0196FF40, 01.04 only; void hooks, zero guest mutation) --- */

void gt5p_w4_pub_geom_begin(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_w4_pub_shadow_open, 1)) return;
    SlotGuard g;
    if (!g.active) return;
    const uint64_t t0 = qpc_now();
    const uint32_t w4_ctx_ls = ctx->gpr[3]._u32[0] & 0x3FFFFu;
    const uint32_t job_desc = ls_u32(ctx, w4_ctx_ls + 0x1D0u) & 0x3FFFFu;
    const uint32_t cmd_ea = ls_u32(ctx, job_desc + 0x20u);
    const uint32_t cmd_sz = ls_u32(ctx, job_desc + 0x24u);
    const uint32_t aux_sem = ls_u32(ctx, job_desc + 0x28u);
    const uint32_t fp_flag = ls_u32(ctx, w4_ctx_ls + 0x1A0u);
    s_eng.on_geom_flush_begin(g.s->inv, (uintptr_t)ctx, (int32_t)ctx->image_id, 0u,
                              w4_ctx_ls, cmd_ea, cmd_sz, aux_sem, fp_flag);
    s_eng.stats.spu_obs_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}

void gt5p_w4_pub_enter(spu_context* ctx) {
    if (__builtin_expect(g_dr_hooks != 0, 0)) dr_enter(ctx);
    if (__builtin_expect(g_ix_hooks != 0, 0)) ix_enter(ctx);
    if (__builtin_expect(!g_ps3_w4_pub_shadow_open, 1)) return;
    SlotGuard g;
    if (!g.active) return;
    const uint64_t t0 = qpc_now();
    const uint32_t w4_ctx_ls = ctx->gpr[3]._u32[0] & 0x3FFFFu;
    const uint32_t job_desc = ls_u32(ctx, w4_ctx_ls + 0x1D0u) & 0x3FFFFu;
    const uint32_t cmd_ea = ls_u32(ctx, job_desc + 0x20u);
    const uint32_t cmd_sz = ls_u32(ctx, job_desc + 0x24u);
    const uint32_t aux_sem = ls_u32(ctx, job_desc + 0x28u);
    const uint32_t fp_flag = ls_u32(ctx, w4_ctx_ls + 0x1A0u);
    s_eng.on_pub_enter(g.s->inv, (uintptr_t)ctx, (int32_t)ctx->image_id, 0u,
                       w4_ctx_ls, cmd_ea, cmd_sz, aux_sem, fp_flag);
    s_eng.stats.spu_obs_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}

void gt5p_w4_pub_cmd_prep(spu_context* ctx) {
    if (__builtin_expect(g_ps3_chainrec != nullptr, 0)) gt5p_chain_w4_pub(ctx);
    if (__builtin_expect(!g_ps3_w4_pub_shadow_open, 1)) return;
    SlotGuard g;
    if (!g.active) return;
    (void)ctx;
    s_eng.on_cmd_prep(g.s->inv);
}

void gt5p_w4_pub_abort(spu_context* ctx) {
    if (__builtin_expect(g_dr_hooks != 0, 0)) dr_abort();
    if (__builtin_expect(g_ix_hooks != 0, 0)) ix_close();
    if (__builtin_expect(!g_ps3_w4_pub_shadow_open, 1)) return;
    SlotGuard g;
    if (!g.active) return;
    (void)ctx;
    s_eng.on_abort(g.s->inv);
}

void gt5p_w4_pub_put16k(spu_context* ctx) {
    if (__builtin_expect(g_dr_hooks != 0, 0))
        dr_put(ctx, ctx->gpr[8]._u32[0], ctx->gpr[9]._u32[0], ctx->gpr[10]._u32[0]);
    if (__builtin_expect(g_ix_hooks != 0, 0))
        ix_put(ctx, ctx->gpr[8]._u32[0], ctx->gpr[9]._u32[0], ctx->gpr[10]._u32[0]);
    if (__builtin_expect(!g_ps3_w4_pub_shadow_open, 1)) return;
    SlotGuard g;
    if (!g.active) return;
    const uint64_t t0 = qpc_now();
    const uint32_t lsa = ctx->gpr[8]._u32[0] & 0x3FFFFu;
    const uint32_t ea  = ctx->gpr[9]._u32[0];
    const uint32_t sz  = ctx->gpr[10]._u32[0];
    const uint8_t* src = (lsa + sz <= 0x40000u) ? (ctx->ls + lsa) : nullptr;
    s_eng.on_put_before(g.s->inv, src, ea, sz, 1);
    s_eng.stats.spu_obs_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}

void gt5p_w4_pub_put_tail(spu_context* ctx) {
    if (__builtin_expect(g_dr_hooks != 0, 0))
        dr_put(ctx, ctx->gpr[8]._u32[0], ctx->gpr[9]._u32[0], ctx->gpr[7]._u32[0]);
    if (__builtin_expect(g_ix_hooks != 0, 0))
        ix_put(ctx, ctx->gpr[8]._u32[0], ctx->gpr[9]._u32[0], ctx->gpr[7]._u32[0]);
    if (__builtin_expect(!g_ps3_w4_pub_shadow_open, 1)) return;
    SlotGuard g;
    if (!g.active) return;
    const uint64_t t0 = qpc_now();
    const uint32_t lsa = ctx->gpr[8]._u32[0] & 0x3FFFFu;
    const uint32_t ea  = ctx->gpr[9]._u32[0];
    const uint32_t sz  = ctx->gpr[7]._u32[0];
    const uint8_t* src = (lsa + sz <= 0x40000u) ? (ctx->ls + lsa) : nullptr;
    s_eng.on_put_before(g.s->inv, src, ea, sz, 0);
    s_eng.stats.spu_obs_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}

void gt5p_w4_pub_put_done(spu_context* ctx) {
    if (__builtin_expect(g_dr_hooks != 0, 0)) dr_put_done();
    if (__builtin_expect(g_ix_hooks != 0, 0)) ix_put_done();
    if (__builtin_expect(!g_ps3_w4_pub_shadow_open, 1)) return;
    SlotGuard g;
    if (!g.active) return;
    (void)ctx;
    s_eng.on_put_done(g.s->inv);
}

void gt5p_w4_pub_exit(spu_context* ctx) {
    if (__builtin_expect(g_dr_hooks != 0, 0)) dr_exit();
    if (__builtin_expect(g_ix_hooks != 0, 0)) ix_close();
    if (__builtin_expect(!g_ps3_w4_pub_shadow_open, 1)) return;
    SlotGuard g;
    if (!g.active) return;
    (void)ctx;
    s_eng.on_pub_exit(g.s->inv);
}

} // extern "C"
