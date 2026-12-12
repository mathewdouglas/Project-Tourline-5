/* GT5P_W4_DRAWREC=[@<milestone>+]<start_s>,<len_s>: native W4 draw records built at
 * b0196FF40 func_0001036C publication and compared with the renderer's decode at
 * consumption (01.04 only, default OFF, diagnostic only; no consumer bypass).
 *
 * Included once, at the end of src/gt5p_w4_pub_shadow.cpp, which owns the existing
 * 0x1036C / 0x4128 / 0x4170 / 0x41A0 / 0x10764 / 0x1078C hooks. Shares nothing with
 * GT5P_W4_PUB_SHADOW except those hook entries and the checked guest reader.
 *
 * GT5P_W4_DRAWREC_MAX   records preallocated (default 49152, 4096..131072)
 * GT5P_W4_DRAWREC_OUT   also write the report to this file */
#include "ps3emu/w4_drawrec.h"
#include "gt5p_w4_drawrec_core.h"
#include <intrin.h>

extern "C" long long pad_milestone_age_ms(const char* name);

namespace {

namespace dr = w4drawrec;

constexpr int kDrSlots = 64;
struct alignas(64) DrSlot {
    std::atomic<int> busy{0};
    dr::Inv inv{};
};

DrSlot s_dr_slot[kDrSlots];
uint8_t* s_dr_scratch = nullptr;          /* kDrSlots * kScratchBytes */
std::atomic<int> s_dr_nslot{0};
std::atomic<bool> s_dr_on{false};          /* producers + walker observe */
volatile int g_dr_hooks = 0;               /* cheap gate for the SPU hooks */
SRWLOCK s_dr_srw = SRWLOCK_INIT;
dr::Engine* s_dr = nullptr;
double s_dr_start = 0.0, s_dr_len = 0.0;
char s_dr_at[64] = {};
uint32_t s_dr_max = 49152u;
char s_dr_out[512] = {};
thread_local DrSlot* tl_dr = nullptr;
thread_local bool tl_dr_none = false;

DrSlot* dr_slot() {
    if (tl_dr) return tl_dr;
    if (tl_dr_none) return nullptr;
    const int i = s_dr_nslot.fetch_add(1, std::memory_order_relaxed);
    if (i >= kDrSlots) { tl_dr_none = true; return nullptr; }
    tl_dr = &s_dr_slot[i];
    tl_dr->inv.scratch = s_dr_scratch + (size_t)i * dr::kScratchBytes;
    return tl_dr;
}

struct DrGuard {
    DrSlot* s = nullptr;
    bool active = false;
    DrGuard() {
        s = dr_slot();
        if (!s) return;
        s->busy.store(1, std::memory_order_seq_cst);
        if (!s_dr_on.load(std::memory_order_seq_cst)) { s->busy.store(0, std::memory_order_release); return; }
        active = true;
    }
    ~DrGuard() { if (active) s->busy.store(0, std::memory_order_release); }
};

uint32_t dr_resolve(int local, uint32_t off) { return cellGcmResolveLocated(local, off); }

/* Walker thread: the renderer's decoded draw. Uses a separate busy slot so the
 * quiesce below also waits for it. */
std::atomic<int> s_dr_walker_busy{0};
void dr_on_draw(const ps3_w4_drawrec_obs* o) {
    s_dr_walker_busy.store(1, std::memory_order_seq_cst);
    if (s_dr_on.load(std::memory_order_seq_cst)) {
        const uint64_t t0 = qpc_now();
        dr::Obs b;
        static_assert(sizeof(dr::Obs) == sizeof(ps3_w4_drawrec_obs), "Obs layout");
        std::memcpy(&b, o, sizeof(b));
        s_dr->on_draw(b);
        s_dr->st.walker_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
    }
    s_dr_walker_busy.store(0, std::memory_order_release);
}

void dr_report(FILE* f, double win_ms, double tsc_per_ns) {
    auto& st = s_dr->st;
    auto L = [](const std::atomic<uint64_t>& a) { return (unsigned long long)a.load(); };
    const double sec = win_ms / 1000.0;
    uint64_t full, partial, none, over;
    s_dr->coverage(full, partial, none, over);
    const uint32_t nrec = s_dr->n.load() < s_dr->cap ? s_dr->n.load() : s_dr->cap;
    auto ms_per_s = [&](uint64_t tsc) { return tsc_per_ns > 0 ? (double)tsc / tsc_per_ns / 1e6 / sec : 0.0; };
    auto us_per = [&](uint64_t tsc, uint64_t n) { return (tsc_per_ns > 0 && n) ? (double)tsc / tsc_per_ns / 1e3 / (double)n : 0.0; };
    const uint64_t other = L(st.draws) - L(st.verified);
    fprintf(f,
        "[w4-drawrec] window=%.1fms records=%u/%u (%.1f MiB) drops=%llu extent_drops=%llu\n"
        "[w4-drawrec] producer: invs=%llu records=%llu published=%llu aborted=%llu nested=%llu geom_puts=%llu geom_bytes=%llu cmd_size_mismatch=%llu put_outside_inv=%llu spu_obs=%.2fms\n"
        "[w4-drawrec] record flags: fp_patch=%llu invalidate=%llu unsup_method=%llu idx_not_u16=%llu idx_not_main=%llu idx_outside=%llu no_draw=%llu too_many=%llu geom_trunc=%llu io_map=%llu prim=%llu jump=%llu\n"
        "[w4-drawrec] consumer: draws=%llu gpu_fetch=%llu io_unresolved=%llu matched=%llu unmatched=%llu stale_only=%llu (diff before walker=%llu after=%llu) pending_race=%llu ambiguous=%llu\n"
        "[w4-drawrec] fields: unsupported_rec=%llu attr eq=%llu ne=%llu foreign=%llu idx_off_ne=%llu idx_fmt_ne=%llu prim_ne=%llu base_ne=%llu carry=%llu range_unaligned=%llu\n"
        "[w4-drawrec] data: minmax eq=%llu ne=%llu unavail=%llu idx_hash eq=%llu ne=%llu unread=%llu vtx_inside=%llu vtx_outside=%llu\n"
        "[w4-drawrec] VERIFIED draws=%llu (%.1f%% of draws) indices=%llu\n"
        "[w4-drawrec] records consumed: full=%llu partial=%llu none=%llu over=%llu\n"
        "[w4-drawrec] renderer cost: verified total=%.3fms/s upload=%.3fms/s (%.2f/%.2f us/draw); other total=%.3fms/s upload=%.3fms/s (%.2f/%.2f us/draw)\n"
        "[w4-drawrec] observer cost: walker=%.2fms spu=%.2fms\n",
        win_ms, nrec, s_dr->cap, (double)dr::Engine::bytes_for(s_dr->cap) / 1048576.0, L(st.rec_drops), L(st.extent_drops),
        L(st.invs), L(st.recs), L(st.published), L(st.aborted), L(st.nested), L(st.geom_puts), L(st.geom_bytes),
        L(st.cmd_size_mismatch), L(st.put_outside_inv), (double)L(st.spu_ns) / 1e6,
        L(st.flag_count[0]), L(st.flag_count[1]), L(st.flag_count[2]), L(st.flag_count[3]), L(st.flag_count[4]),
        L(st.flag_count[5]), L(st.flag_count[6]), L(st.flag_count[7]), L(st.flag_count[8]), L(st.flag_count[9]),
        L(st.flag_count[10]), L(st.flag_count[11]),
        L(st.draws), L(st.draws_gf), L(st.io_unresolved), L(st.matched), L(st.unmatched), L(st.stale_only), L(st.stale_before_ea), L(st.stale_after_ea), L(st.pending_race), L(st.ambiguous),
        L(st.m_unsupported_rec), L(st.f_attr_eq), L(st.f_attr_ne), L(st.f_attr_foreign), L(st.f_idx_off_ne), L(st.f_idx_fmt_ne),
        L(st.f_prim_ne), L(st.f_base_ne), L(st.f_carry), L(st.f_range_unaligned),
        L(st.f_minmax_eq), L(st.f_minmax_ne), L(st.f_minmax_unavail), L(st.f_hash_eq), L(st.f_hash_ne), L(st.f_hash_unread),
        L(st.f_vtx_inside), L(st.f_vtx_outside),
        L(st.verified), L(st.draws) ? 100.0 * (double)L(st.verified) / (double)L(st.draws) : 0.0, L(st.idx_verified),
        (unsigned long long)full, (unsigned long long)partial, (unsigned long long)none, (unsigned long long)over,
        ms_per_s(L(st.tsc_total_verified)), ms_per_s(L(st.tsc_upload_verified)),
        us_per(L(st.tsc_total_verified), L(st.verified)), us_per(L(st.tsc_upload_verified), L(st.verified)),
        ms_per_s(L(st.tsc_total_other)), ms_per_s(L(st.tsc_upload_other)),
        us_per(L(st.tsc_total_other), other), us_per(L(st.tsc_upload_other), other),
        (double)L(st.walker_ns) / 1e6, (double)L(st.spu_ns) / 1e6);
    static const char* what[] = { "idx_off", "idx_fmt", "range", "minmax", "idx_hash", "unmatched(ea,idx_off)" };
    for (uint32_t i = 0; i < s_dr->nsamples; ++i) {
        const auto& m = s_dr->samples[i];
        char nm[32];
        if (m.what >= 0x100u) snprintf(nm, sizeof(nm), "attr%u", m.what - 0x100u);
        else snprintf(nm, sizeof(nm), "%s", (m.what >= 1 && m.what <= 6) ? what[m.what - 1] : "?");
        fprintf(f, "[w4-drawrec] sample[%u]: gen=%llu cmd_io=0x%08X %s record=0x%08X renderer=0x%08X\n",
                i, (unsigned long long)m.gen, m.cmd_io, nm, m.rec_v, m.obs_v);
    }
    for (uint32_t i = 0; i < s_dr->stale_n; ++i) {
        const auto& m = s_dr->stale_s[i];
        fprintf(f, "[w4-drawrec] stale[%u]: gen=%llu (newest %llu) cmd_ea=0x%08X walker_ea=+%u len=%u first_diff=+%u record=0x%08X live=0x%08X\n",
                i, (unsigned long long)m.gen, (unsigned long long)m.gen_now, m.cmd_ea, m.walker_ea - m.cmd_ea, m.len,
                m.diff_off, m.rec_w, m.live_w);
    }
    fflush(f);
}

/* Walker-side reader: bounds-checked, access faults caught (no VirtualQuery walk per read). */
int dr_read_guest(uint32_t ea, uint32_t len, uint8_t* dst) {
    if (!vm_base || !dst || len == 0 || ea < 0x10000u || (uint64_t)ea + len > 0xE0000000ull) return 0;
    __try { std::memcpy(dst, vm_base + ea, len); }
    __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) { return 0; }
    return 1;
}

DWORD WINAPI dr_arm_thread(LPVOID) {
    LARGE_INTEGER hz; QueryPerformanceFrequency(&hz);
    s_qpc_ns_per_tick = 1e9 / (double)hz.QuadPart;
    const double pre = s_dr_start > 3.0 ? s_dr_start - 3.0 : 0.0;
    if (s_dr_at[0]) { while (pad_milestone_age_ms(s_dr_at) < (long long)(pre * 1000.0)) Sleep(50); }
    else if (pre > 0.0) Sleep((DWORD)(pre * 1000.0));

    s_dr_scratch = (uint8_t*)VirtualAlloc(nullptr, (size_t)kDrSlots * dr::kScratchBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    s_dr = (dr::Engine*)VirtualAlloc(nullptr, sizeof(dr::Engine), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    dr::LockOps lk{ &s_dr_srw, srw_lock_excl, srw_unlock_excl, srw_lock_sh, srw_unlock_sh };
    if (!s_dr_scratch || !s_dr) { fprintf(stderr, "[w4-drawrec] allocation failed\n"); return 0; }
    new (s_dr) dr::Engine();
    if (!s_dr->init(s_dr_max, dr_resolve, dr_read_guest, lk)) { fprintf(stderr, "[w4-drawrec] record allocation failed\n"); return 0; }
    /* Touch every page now so no fault lands inside the window. */
    for (size_t i = 0; i < (size_t)kDrSlots * dr::kScratchBytes; i += 4096) s_dr_scratch[i] = 0;
    for (size_t i = 0; i < (size_t)s_dr_max * sizeof(dr::Rec); i += 4096) ((volatile uint8_t*)s_dr->recs)[i] = 0;

    if (s_dr_at[0]) { while (pad_milestone_age_ms(s_dr_at) < (long long)(s_dr_start * 1000.0)) Sleep(1); }
    else { const double rem = s_dr_start - pre; if (rem > 0.0) Sleep((DWORD)(rem * 1000.0)); }

    g_ps3_w4_drawrec = dr_on_draw;
    const uint64_t q0 = qpc_now(); const uint64_t c0 = __rdtsc();
    s_dr_on.store(true, std::memory_order_seq_cst);
    g_dr_hooks = 1;
    g_ps3_w4_drawrec_open = 1;
    fprintf(stderr, "[w4-drawrec] armed for %.2fs%s%s (records=%u)\n", s_dr_len,
            s_dr_at[0] ? " after " : "", s_dr_at, s_dr_max);
    Sleep((DWORD)(s_dr_len * 1000.0));
    g_ps3_w4_drawrec_open = 0;
    g_dr_hooks = 0;
    s_dr_on.store(false, std::memory_order_seq_cst);
    const uint64_t q1 = qpc_now(); const uint64_t c1 = __rdtsc();

    int busy = 0;
    for (int it = 0; it < 2000; ++it) {
        busy = s_dr_walker_busy.load(std::memory_order_seq_cst) ? 1 : 0;
        const int n = s_dr_nslot.load(std::memory_order_acquire);
        for (int i = 0; i < n && i < kDrSlots; ++i) if (s_dr_slot[i].busy.load(std::memory_order_seq_cst)) busy++;
        if (!busy) break;
        Sleep(1);
    }
    if (busy) { fprintf(stderr, "[w4-drawrec] INVALID: quiesce timed out (%d busy); no report, memory retained\n", busy); return 0; }
    const double win_ms = (double)(q1 - q0) * s_qpc_ns_per_tick / 1e6;
    const double tsc_per_ns = (double)(c1 - c0) / ((double)(q1 - q0) * s_qpc_ns_per_tick);
    dr_report(stderr, win_ms, tsc_per_ns);
    if (s_dr_out[0]) if (FILE* f = fopen(s_dr_out, "w")) { dr_report(f, win_ms, tsc_per_ns); fclose(f); }
    g_ps3_w4_drawrec = nullptr;
    s_dr->shutdown();
    return 0;
}

/* SPU side: the invocation and its PUTs. */
inline void dr_enter(spu_context* ctx) {
    DrGuard g; if (!g.active) return;
    const uint64_t t0 = qpc_now();
    const uint32_t w4 = ctx->gpr[3]._u32[0] & 0x3FFFFu;
    const uint32_t jd = ls_u32(ctx, w4 + 0x1D0u) & 0x3FFFFu;
    s_dr->begin(g.s->inv, (uintptr_t)ctx, ls_u32(ctx, jd + 0x20u), ls_u32(ctx, jd + 0x24u), ls_u32(ctx, jd + 0x14u));
    s_dr->st.spu_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}
inline void dr_put(spu_context* ctx, uint32_t lsa, uint32_t ea, uint32_t sz) {
    DrGuard g; if (!g.active) return;
    const uint64_t t0 = qpc_now();
    lsa &= 0x3FFFFu;
    const uint8_t* src = ((uint64_t)lsa + sz <= 0x40000u) ? ctx->ls + lsa : nullptr;
    s_dr->put(g.s->inv, src, ea, sz);
    s_dr->st.spu_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}
inline void dr_put_done() { DrGuard g; if (g.active) s_dr->put_done(g.s->inv); }
inline void dr_exit()     { DrGuard g; if (g.active) s_dr->end(g.s->inv); }
inline void dr_abort()    { DrGuard g; if (g.active) s_dr->abort(g.s->inv); }

} // namespace

extern "C" void gt5p_w4_drawrec_start(void) {
    const char* env = std::getenv("GT5P_W4_DRAWREC");
    if (!env || !env[0] || env[0] == '0') return;
    const char* p = env;
    if (*p == '@') {
        const char* plus = std::strchr(p, '+');
        if (!plus || plus - p - 1 <= 0 || plus - p - 1 >= (long)sizeof(s_dr_at)) return;
        std::memcpy(s_dr_at, p + 1, (size_t)(plus - p - 1));
        s_dr_at[plus - p - 1] = 0;
        p = plus + 1;
    }
    double a = 0.0, b = 0.0;
    if (sscanf(p, "%lf,%lf", &a, &b) != 2 || b <= 0.0) return;
    s_dr_start = a; s_dr_len = b;
    if (const char* m = std::getenv("GT5P_W4_DRAWREC_MAX")) {
        const int v = std::atoi(m);
        if (v >= 4096 && v <= 131072) s_dr_max = (uint32_t)v;
    }
    if (const char* o = std::getenv("GT5P_W4_DRAWREC_OUT")) snprintf(s_dr_out, sizeof(s_dr_out), "%s", o);
    HANDLE h = CreateThread(nullptr, 0, dr_arm_thread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}
