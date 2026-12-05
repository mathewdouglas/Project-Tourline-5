/* GT5P_CHAIN_REC=<start_s>,<len_s>: sparse upstream item-level causal recorder
 * (01.04 only, default OFF).
 *
 * Independent of GT5P_FRAMEREC so W6 native scene DMA/gather hooks stay active.
 * Scoped by default to W4 and W5 (GT5P_CHAIN_REC_WIDS=4,5; set "all" for 0..7).
 * Unregisters spu_coh_watch_line callbacks under lockline lock on disarm so
 * zero permanent hot-path overhead remains after the window closes.
 *
 * Events (chainrec v2, 8 columns: qpc,tid,kind,a,b,c,d,tok):
 *  - RSX walker: 'u' cycle, 'k' park-jump, 'w' covering PUT, 'i'/'I' idle wait
 *  - SPURS (filtered by wid mask): 'K' PPU ready, 'r' SPU ready-line, 'D' dispatch, 'l'/'L' lane run
 *  - WWS body lifecycle (per spu_context* token):
 *      's' body start (wwsjob 0x31B0, LS 0x12D0 -> 0x12E0)
 *      'P' W4 command publication (b0196FF40 0x10754, cross-checked against LS 0x12E0 + ctx token)
 *      'e' body return (wwsjob 0x3298, before LS 0x12E0 -> -1)
 *      'J' job retirement (wwsjob 0x342C, LS 0x12F0)
 *      'c' committed 1->0 dep release (wwsjob 0x3820 with lr==0x25E8, post-PUTLLC commit)
 *  - WWS header watch (filtered by wid mask):
 *      'E' consumer claim-cursor advance (NOT producer enqueue)
 *      'B' list_ea/epoch change or >64 cursor jump (invalidates stale slot gens)
 *      'A'/'C' per-SPU inflight-progress marker changes (NOT body-only CPU)
 */
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "gt5p_w6_fixture.h"

#include "../spu/spu_context.h"

extern "C" {
#include "ps3emu/chainrec.h"
extern void spu_lockline_lock(void);
extern void spu_lockline_unlock(void);
extern void spu_coh_watch_line(uint32_t line, void (*fn)(uint32_t));
extern void spu_coh_unwatch_line(uint32_t line, void (*fn)(uint32_t));
extern uint8_t* vm_base;
extern uint32_t cellSpurs_wkl_hd_ea(uint32_t wid);
extern int cellSpurs_cur_tid_wid(void);
}

#include "gt5p_chainrec_core.h"

namespace {

chainrec::RingBuffer s_ring;
chainrec::WwsQueueTracker s_tracker;
chainrec::CtxBodyTable s_bodies;
double s_qpc_ns_per_tick = 100.0;
double s_start_s = 0.0;
double s_len_s = 0.0;
uint32_t s_max_events = 1048576u; /* 32 MiB */
uint32_t s_wid_mask = (1u << 4) | (1u << 5); /* default: W4 + W5 only */
char s_out_path[512] = "chainrec.csv";

thread_local int tl_slot = -2; /* -2 = uninitialized, -1 = overflow */

inline int get_slot() {
    if (tl_slot >= 0) return tl_slot;
    if (tl_slot == -1) return -1;
    tl_slot = s_ring.register_thread((uint32_t)GetCurrentThreadId());
    return tl_slot;
}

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

inline bool wid_wanted(int wid) {
    return wid >= 0 && wid < (int)chainrec::kMaxWids && ((s_wid_mask & (1u << wid)) != 0u);
}

void chainrec_emit(uint32_t kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    /* Filter SPURS events by s_wid_mask; always keep RSX walker events ('u','k','w','i','I'). */
    if (kind == 'K' || kind == 'r' || kind == 'D') {
        if (!wid_wanted((int)a)) return;
    } else if (kind == 'l' || kind == 'L') {
        if (!wid_wanted((int)(a >> 8))) return;
    }
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    s_ring.emit_locked(slot, qpc_now(), kind, a, b, c, d, 0u);
    s_ring.leave(slot);
}

/* Called under spu_lockline_lock() only for watched WWS hd_ea lines (default: W4, W5).
 * Reads ONLY the 128-byte header already verified at arming; zero arbitrary guest reads. */
void on_wws_hd_line(uint32_t line) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    if (vm_base && line >= 0x10000u && line <= 0xDFFFFF80u) {
        const uint8_t* hd = vm_base + line;
        const int src_wid = cellSpurs_cur_tid_wid();
        const uint64_t now = qpc_now();
        for (uint32_t wid = 0; wid < chainrec::kMaxWids; ++wid) {
            if (s_tracker.hd_ea[wid] != line) continue;
            s_tracker.on_hd_written(
                wid, hd, src_wid,
                [slot, now](uint32_t kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
                    s_ring.emit_locked(slot, now, kind, a, b, c, d, 0u);
                });
        }
    }
    s_ring.leave(slot);
}

static uint64_t filetime_u64(const FILETIME& ft) {
    return ((uint64_t)ft.dwHighDateTime << 32) | (uint64_t)ft.dwLowDateTime;
}

DWORD WINAPI arm_thread(LPVOID) {
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    s_qpc_ns_per_tick = 1e9 / (double)freq.QuadPart;

    DWORD rem_ms = (DWORD)(s_start_s * 1000.0);
    while (rem_ms > 0) {
        DWORD step = rem_ms > 100u ? 100u : rem_ms;
        Sleep(step);
        rem_ms -= step;
    }

    if (!s_ring.init(s_max_events)) {
        fprintf(stderr, "[chainrec] failed to allocate ring buffer (%u events)\n", s_max_events);
        return 0;
    }
    s_tracker.reset();
    s_bodies.reset();

    uint32_t watched = 0;
    uint32_t watched_lines[chainrec::kMaxWids]{};
    spu_lockline_lock();
    for (uint32_t wid = 0; wid < chainrec::kMaxWids; ++wid) {
        if (!wid_wanted((int)wid)) continue;
        const uint32_t hd_ea = cellSpurs_wkl_hd_ea(wid);
        if (hd_ea < 0x10000u || hd_ea >= 0xC0000000u || (hd_ea & 127u) != 0u) continue;
        s_tracker.hd_ea[wid] = hd_ea;
        if (vm_base) {
            s_tracker.on_hd_written(
                wid, vm_base + hd_ea, -1,
                [](uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {});
        }
        spu_coh_watch_line(hd_ea, on_wws_hd_line);
        watched_lines[watched++] = hd_ea;
    }
    spu_lockline_unlock();

    FILETIME ft_c0, ft_e0, ft_k0, ft_u0;
    GetProcessTimes(GetCurrentProcess(), &ft_c0, &ft_e0, &ft_k0, &ft_u0);
    const uint64_t q0 = qpc_now();

    s_ring.open.store(true, std::memory_order_seq_cst);
    g_ps3_chainrec = chainrec_emit;

    Sleep((DWORD)(s_len_s * 1000.0));

    g_ps3_chainrec = nullptr;
    const uint64_t q1 = qpc_now();

    /* Unregister all coherence watch callbacks so zero hot-path work remains after disarm. */
    spu_lockline_lock();
    for (uint32_t i = 0; i < watched; ++i) {
        spu_coh_unwatch_line(watched_lines[i], on_wws_hd_line);
    }
    spu_lockline_unlock();

    const uint64_t q_q0 = qpc_now();
    const int still_busy = s_ring.close_and_quiesce(2000, []() { Sleep(1); });
    const uint64_t q_q1 = qpc_now();

    FILETIME ft_c1, ft_e1, ft_k1, ft_u1;
    GetProcessTimes(GetCurrentProcess(), &ft_c1, &ft_e1, &ft_k1, &ft_u1);

    const double win_ms = (double)(q1 - q0) * s_qpc_ns_per_tick / 1e6;
    const double quiesce_ms = (double)(q_q1 - q_q0) * s_qpc_ns_per_tick / 1e6;
    const double proc_cpu_ms =
        (double)((filetime_u64(ft_k1) - filetime_u64(ft_k0)) +
                 (filetime_u64(ft_u1) - filetime_u64(ft_u0))) / 1e4;

    if (still_busy != 0) {
        fprintf(stderr,
                "[chainrec] INVALID incomplete window: quiesce timed out with %d busy slot(s); retaining buffer\n",
                still_busy);
        return 0;
    }

    const int nslots = s_ring.nslots.load(std::memory_order_acquire);
    const int lim = nslots < chainrec::kMaxSlots ? nslots : chainrec::kMaxSlots;
    uint64_t total_ev = 0;
    uint64_t total_drop = 0;
    for (int i = 0; i < lim; ++i) {
        total_drop += s_ring.slots[i].dropped;
        for (uint32_t ch = s_ring.slots[i].first_chunk; ch != 0xFFFFFFFFu; ch = s_ring.chunk_next[ch]) {
            total_ev += s_ring.chunk_n[ch];
        }
    }

    FILE* f = std::fopen(s_out_path, "w");
    if (f) {
        std::fprintf(f, "# chainrec v2 qpc_freq=%lld qpc_start=%llu qpc_end=%llu win_ms=%.3f quiesce_ms=%.3f proc_cpu_ms=%.3f wid_mask=0x%02X watched_wids=%u events=%llu dropped=%llu\n",
                     (long long)freq.QuadPart, (unsigned long long)q0, (unsigned long long)q1,
                     win_ms, quiesce_ms, proc_cpu_ms, s_wid_mask, watched,
                     (unsigned long long)total_ev, (unsigned long long)total_drop);
        std::fprintf(f, "# hd_ea");
        for (uint32_t wid = 0; wid < chainrec::kMaxWids; ++wid) {
            if (s_tracker.hd_ea[wid]) std::fprintf(f, " w%u=0x%08X", wid, s_tracker.hd_ea[wid]);
        }
        std::fprintf(f, "\n");
        std::fprintf(f, "qpc,tid,kind,a,b,c,d,tok\n");
        for (int i = 0; i < lim; ++i) {
            const uint32_t tid = s_ring.slots[i].tid;
            for (uint32_t ch = s_ring.slots[i].first_chunk; ch != 0xFFFFFFFFu; ch = s_ring.chunk_next[ch]) {
                const uint32_t n = s_ring.chunk_n[ch];
                const chainrec::Ev* base = s_ring.pool + (size_t)ch * chainrec::kChunk;
                for (uint32_t k = 0; k < n; ++k) {
                    const chainrec::Ev& e = base[k];
                    const char kc = (e.kind >= 32u && e.kind < 127u) ? (char)e.kind : '?';
                    std::fprintf(f, "%llu,%u,%c,0x%08X,0x%08X,0x%08X,0x%08X,%u\n",
                                 (unsigned long long)e.qpc, tid, kc, e.a, e.b, e.c, e.d, e.tok);
                }
            }
        }
        std::fclose(f);
    }

    fprintf(stderr,
            "[chainrec] wrote %s: win=%.1f ms quiesce=%.2f ms proc_cpu=%.1f ms wid_mask=0x%02X watched=%u events=%llu dropped=%llu\n",
            s_out_path, win_ms, quiesce_ms, proc_cpu_ms, s_wid_mask, watched,
            (unsigned long long)total_ev, (unsigned long long)total_drop);

    s_ring.shutdown();
    return 0;
}

static uint32_t parse_wid_mask(const char* s) {
    if (!s || !s[0]) return (1u << 4) | (1u << 5);
    if (std::strcmp(s, "all") == 0 || std::strcmp(s, "ALL") == 0) return 0xFFu;
    uint32_t m = 0u;
    const char* p = s;
    while (*p) {
        while (*p == ',' || *p == ' ') ++p;
        if (!*p) break;
        char* end = nullptr;
        long v = std::strtol(p, &end, 10);
        if (end == p) break;
        if (v >= 0 && v < (long)chainrec::kMaxWids) m |= (1u << v);
        p = end;
    }
    return m ? m : ((1u << 4) | (1u << 5));
}

} // namespace

extern "C" {

void gt5p_chainrec_start(void) {
    gt5p_w6_fixture_init();
    const char* env = std::getenv("GT5P_CHAIN_REC");
    if (!env || !env[0] || env[0] == '0') return;
    double a = 0.0, b = 0.0;
    if (sscanf(env, "%lf,%lf", &a, &b) != 2 || b <= 0.0) return;
    s_start_s = a;
    s_len_s = b;
    if (const char* out = std::getenv("GT5P_CHAIN_REC_OUT")) {
        if (out[0]) snprintf(s_out_path, sizeof(s_out_path), "%s", out);
    }
    if (const char* mx = std::getenv("GT5P_CHAIN_REC_MAX")) {
        int v = std::atoi(mx);
        if (v >= 65536 && v <= 4194304) s_max_events = (uint32_t)v;
    }
    s_wid_mask = parse_wid_mask(std::getenv("GT5P_CHAIN_REC_WIDS"));
    HANDLE h = CreateThread(nullptr, 0, arm_thread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}

/* --- SPU void observer hooks (01.04 only; zero guest writes, zero control flow changes) --- */

/* wwsjob 0x3080: record job_desc_ea (LS 0x1424) for the claimed slot (LS 0x12C0).
 * In wwsjob 0x3080, ceqhi(LS[0x1420], 1) checks the LOW 16 bits of word 0 (type==1),
 * while the HIGH 16 bits hold the descriptor size in bytes ((w0 >> 16) & 511). */
void gt5p_chain_slot_claim(spu_context* ctx) {
    const bool fix_on = (g_ps3_mfc_trace != nullptr);
    if (__builtin_expect(!g_ps3_chainrec && !fix_on, 1)) return;
    const int cur_wid = cellSpurs_cur_tid_wid();
    if (!fix_on && !wid_wanted(cur_wid)) return;
    const uint32_t w0 = ls_u32(ctx, 0x1420u);
    if ((w0 & 0xFFFFu) == 1u) {
        const uint32_t wws_slot = ls_u32(ctx, 0x12C0u);
        const uint32_t desc_ea = ls_u32(ctx, 0x1424u);
        if (g_ps3_chainrec && wid_wanted(cur_wid)) {
            const int slot = get_slot();
            if (s_ring.enter(slot)) {
                s_bodies.on_slot_claim_desc((uintptr_t)ctx, wws_slot, desc_ea);
                s_ring.leave(slot);
            }
        } else {
            s_bodies.on_slot_claim_desc((uintptr_t)ctx, wws_slot, desc_ea);
        }
    }
}

/* wwsjob 0x31B0: real manager-to-body launch.
 * At entry: LS 0x12D0 = slot (0..2) about to be copied to LS 0x12E0;
 * LS 0x1320 = loaded body LS base (lookup in ctx->resident_code for real body image_id/source_ea);
 * LS 0x1440 + slot*32 = { hd_q, ..., job_idx, dep_ea[0..3] }. */
void gt5p_chain_body_start(spu_context* ctx) {
    const bool fix_on = (g_ps3_mfc_trace != nullptr);
    if (__builtin_expect(!g_ps3_chainrec && !fix_on, 1)) return;
    const int cur_wid = cellSpurs_cur_tid_wid();
    const uint32_t wws_slot = ls_u32(ctx, 0x12D0u);
    if (wws_slot >= 3u) return;
    const uint32_t base = 0x1440u + wws_slot * 32u;
    const uint32_t hd_q = ls_u32(ctx, base + 0u);
    const uint32_t job_idx = ls_u32(ctx, base + 8u);
    const uint32_t body_lsa = ls_u32(ctx, 0x1320u) & 0x3FFFFu;
    int32_t body_img = 0;
    uint32_t body_src_ea = 0u;
    for (unsigned r = 0; r < 4u; ++r) {
        if (ctx->resident_code[r].image_id &&
            body_lsa >= ctx->resident_code[r].lsa &&
            body_lsa < ctx->resident_code[r].lsa + ctx->resident_code[r].size) {
            body_img = ctx->resident_code[r].image_id;
            body_src_ea = ctx->resident_code[r].source_ea;
            break;
        }
    }
    const uint32_t desc_ea = s_bodies.get_slot_desc_ea((uintptr_t)ctx, wws_slot);
    const uint32_t desc_size = (ls_u32(ctx, 0x12A0u) >> 16) & 511u;
    uint32_t tok = 0u;
    if (g_ps3_chainrec && wid_wanted(cur_wid)) {
        const int slot = get_slot();
        if (s_ring.enter(slot)) {
            tok = s_bodies.on_body_start(
                (uintptr_t)ctx, cur_wid, wws_slot, hd_q, job_idx, body_img);
            const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | (wws_slot & 0xFFFFu);
            const uint64_t now = qpc_now();
            s_ring.emit_locked(slot, now, 's', a, hd_q, job_idx, (uint32_t)body_img, tok);
            if (cur_wid == 5 || cur_wid == 6) {
                const uint32_t eb = 0xEB0u + wws_slot * 256u;
                const uint32_t ma = ((uint32_t)(body_img & 0xFFFF) << 16) | (wws_slot & 0xFFFFu);
                s_ring.emit_locked(slot, now, 'm', ma, desc_ea, body_src_ea, desc_size, tok);
                const uint32_t dma1_sz = ls_u32(ctx, eb + 8u);
                const uint32_t dma1_ea = ls_u32(ctx, eb + 12u);
                const uint32_t dma2_ea = ls_u32(ctx, eb + 20u);
                s_ring.emit_locked(slot, now, 'M', a, dma1_ea, dma1_sz, dma2_ea, tok);
                const uint32_t ud_lsa = ls_u32(ctx, 0x1350u) & 0x3FFFCu;
                const uint32_t ud0 = ls_u32(ctx, ud_lsa + 0u);
                const uint32_t ud1 = ls_u32(ctx, ud_lsa + 4u);
                const uint32_t ud2 = ls_u32(ctx, ud_lsa + 8u);
                s_ring.emit_locked(slot, now, 'U', a, ud0, ud1, ud2, tok);
            }
            s_ring.leave(slot);
        }
    }
    if (__builtin_expect(fix_on, 0)) {
        gt5p_w6_fixture_on_body_start(ctx, cur_wid, wws_slot, hd_q, job_idx,
                                      desc_ea, desc_size, body_img, body_src_ea, tok);
    }
}

/* wwsjob 0x3298: real body return (BEFORE LS 0x12E0 is cleared to -1 and copied to 0x12F0). */
void gt5p_chain_body_end(spu_context* ctx) {
    const bool fix_on = (g_ps3_mfc_trace != nullptr);
    if (__builtin_expect(!g_ps3_chainrec && !fix_on, 1)) return;
    const int cur_wid = cellSpurs_cur_tid_wid();
    const uint32_t wws_slot = ls_u32(ctx, 0x12E0u);
    uint32_t hd_q = 0u, job_idx = 0u, tok = 0u;
    if (g_ps3_chainrec && wid_wanted(cur_wid)) {
        const int slot = get_slot();
        if (s_ring.enter(slot)) {
            if (wws_slot < 3u) {
                const uint32_t base = 0x1440u + wws_slot * 32u;
                hd_q = ls_u32(ctx, base + 0u);
                job_idx = ls_u32(ctx, base + 8u);
                tok = s_bodies.on_body_end((uintptr_t)ctx, wws_slot, hd_q, job_idx);
            } else {
                s_bodies.on_body_end((uintptr_t)ctx, 0xFFFFu, 0u, 0u);
            }
            const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | (wws_slot & 0xFFFFu);
            s_ring.emit_locked(slot, qpc_now(), 'e', a, hd_q, job_idx, (uint32_t)ctx->image_id, tok);
            s_ring.leave(slot);
        }
    }
    if (__builtin_expect(fix_on, 0)) {
        gt5p_w6_fixture_on_body_end(ctx, cur_wid, wws_slot, tok);
    }
}

/* wwsjob 0x342C: job retirement (before inflight clear & dep_ea[0..3] decrements). */
void gt5p_chain_job_done(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int cur_wid = cellSpurs_cur_tid_wid();
    if (!wid_wanted(cur_wid)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    const uint32_t wws_slot = (ctx->gpr[0]._u32[0] >> 5) & 0xFFu;
    const uint32_t base = (ctx->gpr[81]._u32[0] + ctx->gpr[0]._u32[0]) & 0x3FFF0u;
    const uint32_t hd_q = ls_u32(ctx, base + 0u);
    const uint32_t job_idx = ls_u32(ctx, base + 8u);
    const uint32_t dep0 = ls_u32(ctx, base + 16u);
    const uint32_t tok = s_bodies.on_job_retire((uintptr_t)ctx, wws_slot, hd_q, job_idx);
    const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | (wws_slot & 0xFFFFu);
    s_ring.emit_locked(slot, qpc_now(), 'J', a, hd_q, job_idx, dep0, tok);
    s_ring.leave(slot);
}

/* wwsjob 0x2560: save dep_ea on ctx state (no pre-atomic guest read or speculative emit). */
void gt5p_chain_dep_dec(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    s_bodies.on_dep_enter((uintptr_t)ctx, ctx->gpr[3]._u32[0]);
    s_ring.leave(slot);
}

/* wwsjob 0x25E8: committed exit of 0x2560; clear pending_dep_ea so it cannot leak. */
void gt5p_chain_dep_exit(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    s_bodies.on_dep_exit((uintptr_t)ctx);
    s_ring.leave(slot);
}

/* wwsjob 0x3820: SPU-side cellSpursReadyCountStore(r3 = target_wid, r4 = ready_val).
 * When lr == 0x25E8, PUTLLC in 0x2560 has ALREADY committed 1->0 with ready_val != 0. */
void gt5p_chain_ready_store(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int cur_wid = cellSpurs_cur_tid_wid();
    const uint32_t target_wid = ctx->gpr[3]._u32[0];
    if (!wid_wanted(cur_wid) && !wid_wanted((int)target_wid)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    const uint32_t ready_val = ctx->gpr[4]._u32[0];
    const uint32_t lr_pc = ctx->gpr[0]._u32[0];
    uint32_t dep_ea = 0u, done_hd_q = 0u, done_tok = 0u;
    if (s_bodies.on_dep_commit_ready((uintptr_t)ctx, lr_pc, &dep_ea, &done_hd_q, &done_tok)) {
        const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | (target_wid & 0xFFFFu);
        s_ring.emit_locked(slot, qpc_now(), 'c', a, dep_ea, ready_val, done_hd_q, done_tok);
    } else if (ready_val != 0u) {
        const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | (target_wid & 0xFFFFu);
        s_ring.emit_locked(slot, qpc_now(), 'R', a, ready_val, lr_pc, 0u, 0u);
    }
    s_ring.leave(slot);
}

/* b0196FF40 0x10754: W4 command-block publication (called from gt5p_w4_pub_cmd_prep).
 * Reads REAL active body slot from LS 0x12E0 (NOT 0x12F0) and cross-checks against
 * the per-spu_context execution token established at wwsjob 0x31B0. */
void gt5p_chain_w4_pub(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    const uint32_t r80 = ctx->gpr[80]._u32[0] & 0x3FFFFu;
    const uint32_t cmd_slot_ea = ls_u32(ctx, r80 + 0x20u);
    const uint32_t wws_slot = ls_u32(ctx, 0x12E0u);
    const int cur_wid = cellSpurs_cur_tid_wid();
    uint32_t hd_q = 0u, job_idx = 0u, tok = 0u;
    uint32_t out_slot = 0xFFFFu;
    if (wws_slot < 3u) {
        const uint32_t base = 0x1440u + wws_slot * 32u;
        hd_q = ls_u32(ctx, base + 0u);
        job_idx = ls_u32(ctx, base + 8u);
        tok = s_bodies.lookup_active_pub((uintptr_t)ctx, cur_wid, wws_slot, hd_q, job_idx);
        out_slot = wws_slot;
    }
    const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | (out_slot & 0xFFFFu);
    s_ring.emit_locked(slot, qpc_now(), 'P', a, cmd_slot_ea, hd_q, job_idx, tok);
    s_ring.leave(slot);
}

/* b0173BF00 0x1B668: W6 WWS job-descriptor push into downstream queue (W5).
 * r3 = LS queue-struct ptr (*(r3+4) = queue hd_ea), r4 = LS 8-byte entry ptr
 * (w0 = (size<<16)|type, w1 = desc_ea), r0 = caller LR (0x1BA98 for type=1 job push). */
void gt5p_chain_w6_push(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int cur_wid = cellSpurs_cur_tid_wid();
    if (!wid_wanted(cur_wid)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    const uint32_t q_ls = ctx->gpr[3]._u32[0] & 0x3FFFFu;
    const uint32_t e_ls = ctx->gpr[4]._u32[0] & 0x3FFFFu;
    const uint32_t q_hd_ea = ls_u32(ctx, q_ls + 4u);
    const uint32_t w0 = ls_u32(ctx, e_ls + 0u);
    const uint32_t desc_ea = ls_u32(ctx, e_ls + 4u);
    const uint32_t lr_pc = ctx->gpr[0]._u32[0];
    const uint32_t wws_slot = ls_u32(ctx, 0x12E0u);
    uint32_t tok = 0u;
    if (wws_slot < 3u) {
        const uint32_t base = 0x1440u + wws_slot * 32u;
        const uint32_t hd_q = ls_u32(ctx, base + 0u);
        const uint32_t job_idx = ls_u32(ctx, base + 8u);
        tok = s_bodies.lookup_active_pub((uintptr_t)ctx, cur_wid, wws_slot, hd_q, job_idx);
    }
    s_ring.emit_locked(slot, qpc_now(), 'Q', w0, q_hd_ea, desc_ea, lr_pc, tok);
    s_ring.leave(slot);
}

} // extern "C"
