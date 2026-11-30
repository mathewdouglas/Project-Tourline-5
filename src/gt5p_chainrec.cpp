/* GT5P_CHAIN_REC=<start_s>,<len_s>: sparse upstream item-level causal recorder
 * (01.04 only, default OFF).
 *
 * Independent of GT5P_FRAMEREC so W6 native scene DMA/gather hooks stay 100%
 * active during observation. Captures:
 *  - RSX walker cycle/park-jump/covering-PUT/idle events ('u','k','w','i','I')
 *  - SPURS ready-count stores, dispatches, lane runs ('K','r','D','l','L')
 *  - WWS Job List queue-row enqueue/acquire/complete with monotonic slot_gen
 *    ('E','B','A','C') via spu_coh_watch_line on active WWS hd_ea headers
 *  - WWS job completion & dependency-counter decrement chain ('J','j','d','R')
 *  - W4 (b0196FF40) command-block publication binding cmd_slot_ea -> (w4_hd,q,slot) ('P')
 *
 * Zero guest memory writes, zero queue order changes, zero hot-path malloc.
 */
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../spu/spu_context.h"

extern "C" {
#include "ps3emu/chainrec.h"
extern void spu_lockline_lock(void);
extern void spu_lockline_unlock(void);
extern void spu_coh_watch_line(uint32_t line, void (*fn)(uint32_t));
extern uint8_t* vm_base;
extern uint32_t cellSpurs_wkl_hd_ea(uint32_t wid);
extern int cellSpurs_cur_tid_wid(void);
}

#include "gt5p_chainrec_core.h"

namespace {

chainrec::RingBuffer s_ring;
chainrec::WwsQueueTracker s_tracker;
double s_qpc_ns_per_tick = 100.0;
double s_start_s = 0.0;
double s_len_s = 0.0;
uint32_t s_max_events = 1048576u; /* 32 MiB */
char s_out_path[512] = "chainrec.csv";

thread_local int tl_slot = -2; /* -2 = uninitialized, -1 = overflow */
thread_local uint32_t tl_last_hd_q = 0;
thread_local uint32_t tl_last_job_idx = 0;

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

inline uint32_t vm_read_be32_checked(uint32_t ea) {
    if (!vm_base || ea < 0x10000u || ea >= 0xDFFFFFFCu) return 0u;
    const uint8_t* p = vm_base + ea;
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

void chainrec_emit(uint32_t kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    s_ring.emit_locked(slot, qpc_now(), kind, a, b, c, d);
    s_ring.leave(slot);
}

/* Called under spu_lockline_lock() whenever a watched WWS hd_ea 128-byte line
 * is written by PPU coherent store, PUTLLC, or DMA PUT. */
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
                [](uint32_t ea) -> uint32_t { return vm_read_be32_checked(ea); },
                [slot, now](uint32_t kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
                    s_ring.emit_locked(slot, now, kind, a, b, c, d);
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

    /* Sleep until start_s */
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

    /* Discover active WWS hd_ea headers, seed initial shadows under lockline lock,
     * and register watch callbacks. */
    uint32_t watched = 0;
    spu_lockline_lock();
    for (uint32_t wid = 0; wid < chainrec::kMaxWids; ++wid) {
        const uint32_t hd_ea = cellSpurs_wkl_hd_ea(wid);
        if (hd_ea < 0x10000u || hd_ea >= 0xC0000000u || (hd_ea & 127u) != 0u) continue;
        s_tracker.hd_ea[wid] = hd_ea;
        if (vm_base) {
            s_tracker.on_hd_written(
                wid, vm_base + hd_ea, -1,
                [](uint32_t ea) -> uint32_t { return vm_read_be32_checked(ea); },
                [](uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {});
        }
        spu_coh_watch_line(hd_ea, on_wws_hd_line);
        watched++;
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
        std::fprintf(f, "# chainrec v1 qpc_freq=%lld qpc_start=%llu qpc_end=%llu win_ms=%.3f quiesce_ms=%.3f proc_cpu_ms=%.3f watched_wids=%u events=%llu dropped=%llu\n",
                     (long long)freq.QuadPart, (unsigned long long)q0, (unsigned long long)q1,
                     win_ms, quiesce_ms, proc_cpu_ms, watched,
                     (unsigned long long)total_ev, (unsigned long long)total_drop);
        std::fprintf(f, "# hd_ea");
        for (uint32_t wid = 0; wid < chainrec::kMaxWids; ++wid) {
            if (s_tracker.hd_ea[wid]) std::fprintf(f, " w%u=0x%08X", wid, s_tracker.hd_ea[wid]);
        }
        std::fprintf(f, "\n");
        std::fprintf(f, "qpc,tid,kind,a,b,c,d\n");
        for (int i = 0; i < lim; ++i) {
            const uint32_t tid = s_ring.slots[i].tid;
            for (uint32_t ch = s_ring.slots[i].first_chunk; ch != 0xFFFFFFFFu; ch = s_ring.chunk_next[ch]) {
                const uint32_t n = s_ring.chunk_n[ch];
                const chainrec::Ev* base = s_ring.pool + (size_t)ch * chainrec::kChunk;
                for (uint32_t k = 0; k < n; ++k) {
                    const chainrec::Ev& e = base[k];
                    const char kc = (e.kind >= 32u && e.kind < 127u) ? (char)e.kind : '?';
                    std::fprintf(f, "%llu,%u,%c,0x%08X,0x%08X,0x%08X,0x%08X\n",
                                 (unsigned long long)e.qpc, tid, kc, e.a, e.b, e.c, e.d);
                }
            }
        }
        std::fclose(f);
    }

    fprintf(stderr,
            "[chainrec] wrote %s: win=%.1f ms quiesce=%.2f ms proc_cpu=%.1f ms watched=%u events=%llu dropped=%llu\n",
            s_out_path, win_ms, quiesce_ms, proc_cpu_ms, watched,
            (unsigned long long)total_ev, (unsigned long long)total_drop);

    s_ring.shutdown();
    return 0;
}

} // namespace

extern "C" {

void gt5p_chainrec_start(void) {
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
    HANDLE h = CreateThread(nullptr, 0, arm_thread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}

/* --- SPU void observer hooks (01.04 only; zero guest writes, zero control flow changes) --- */

/* wwsjob 0x342C: job completion before inflight clear & dep_ea[0..3] decrements.
 * At entry: r81 = 0x1440 (3-slot table), r0 = slot * 32, r7 = ls[0x1440 + slot*32]. */
void gt5p_chain_job_done(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    const uint32_t base = (ctx->gpr[81]._u32[0] + ctx->gpr[0]._u32[0]) & 0x3FFF0u;
    const uint32_t hd_q = ls_u32(ctx, base + 0u);
    const uint32_t job_idx = ls_u32(ctx, base + 8u);
    const uint32_t dep0 = ls_u32(ctx, base + 16u);
    const uint32_t dep1 = ls_u32(ctx, base + 20u);
    const uint32_t dep2 = ls_u32(ctx, base + 24u);
    const uint32_t dep3 = ls_u32(ctx, base + 28u);
    const int cur_wid = cellSpurs_cur_tid_wid();
    const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | ((ctx->gpr[0]._u32[0] >> 5) & 0xFFu);
    tl_last_hd_q = hd_q;
    tl_last_job_idx = job_idx;
    const uint64_t now = qpc_now();
    s_ring.emit_locked(slot, now, 'J', a, hd_q, job_idx, dep0);
    if (dep1 || dep2 || dep3) {
        s_ring.emit_locked(slot, now, 'j', a, dep1, dep2, dep3);
    }
    s_ring.leave(slot);
}

/* wwsjob 0x2560: atomic dependency counter decrement (r3 = dep_ea).
 * Reads *(be u32*)dep_ea BEFORE the atomic decrement:
 *   upper 16 bits = old_cnt, byte 2 = target_wid, byte 3 = ready_val. */
void gt5p_chain_dep_dec(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    const uint32_t dep_ea = ctx->gpr[3]._u32[0];
    const uint32_t dep_word = vm_read_be32_checked(dep_ea);
    const int cur_wid = cellSpurs_cur_tid_wid();
    const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | (tl_last_job_idx & 0xFFFFu);
    s_ring.emit_locked(slot, qpc_now(), 'd', a, dep_ea, dep_word, tl_last_hd_q);
    s_ring.leave(slot);
}

/* wwsjob 0x3820: SPU-side cellSpursReadyCountStore(r3 = target_wid, r4 = ready_val). */
void gt5p_chain_ready_store(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    const uint32_t target_wid = ctx->gpr[3]._u32[0];
    const uint32_t ready_val = ctx->gpr[4]._u32[0];
    const uint32_t lr_pc = ctx->gpr[0]._u32[0];
    const int cur_wid = cellSpurs_cur_tid_wid();
    const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | (target_wid & 0xFFFFu);
    s_ring.emit_locked(slot, qpc_now(), 'R', a, ready_val, tl_last_hd_q, lr_pc);
    s_ring.leave(slot);
}

/* b0196FF40 0x10754: W4 command-block publication (called from gt5p_w4_pub_cmd_prep).
 * Binds cmd_slot_ea (ls[r80 + 0x20]) directly to the active WWS job slot in LS 0x12F0/0x1440. */
void gt5p_chain_w4_pub(spu_context* ctx) {
    if (__builtin_expect(!g_ps3_chainrec, 1)) return;
    const int slot = get_slot();
    if (!s_ring.enter(slot)) return;
    const uint32_t r80 = ctx->gpr[80]._u32[0] & 0x3FFFFu;
    const uint32_t cmd_slot_ea = ls_u32(ctx, r80 + 0x20u);
    const uint32_t wws_slot = ls_u32(ctx, 0x12F0u);
    uint32_t hd_q = 0u, job_idx = 0u;
    if (wws_slot < 3u) {
        const uint32_t base = 0x1440u + wws_slot * 32u;
        hd_q = ls_u32(ctx, base + 0u);
        job_idx = ls_u32(ctx, base + 8u);
    }
    const int cur_wid = cellSpurs_cur_tid_wid();
    const uint32_t a = ((uint32_t)(cur_wid & 0xFF) << 16) | (wws_slot & 0xFFFFu);
    s_ring.emit_locked(slot, qpc_now(), 'P', a, cmd_slot_ea, hd_q, job_idx);
    s_ring.leave(slot);
}

} // extern "C"
