/* GT5P_W4_IX=1|2: guarded native index preparation for W4 draws (01.04 only,
 * default OFF). 1 = shadow (the renderer decodes as before and compares the
 * supplied result), 2 = use (a supplied result replaces the decode; any decline
 * decodes). Core and guarantees: src/gt5p_w4_ixcons_core.h; renderer side:
 * ps3emu/w4_ix.h (runtime).
 *
 * Included once by src/gt5p_w4_pub_shadow.cpp after the draw-record impl; shares its
 * 0x1036C / 0x4128 / 0x4170 / 0x41A0 / 0x10764 / 0x1078C hook entries.
 *
 * GT5P_W4_IX_REPORT=<s>     report interval (default 10, 0 = none)
 * GT5P_W4_IX_OUT=<file>     also append reports to this file
 * GT5P_W4_IX_SELFCHECK=0    skip the producer's decode check (default on) */
#include "ps3emu/w4_ix.h"
#include "gt5p_w4_ixcons_core.h"
#if __has_include("gt5p_w4_upload.h")
#include "gt5p_w4_upload.h"
#define GT5P_W4_IX_PRODUCER "w4upload::prepare_span"
using IxPrepared = w4upload::Prepared;
static bool ix_prepare_span(IxPrepared& o, uint32_t f, uint32_t c, uint32_t ea, const uint8_t* be) {
    return w4upload::prepare_span(o, f, c, ea, be);
}
#else
#define GT5P_W4_IX_PRODUCER "reference"
using IxPrepared = w4ix::RefPrepared;
static bool ix_prepare_span(IxPrepared& o, uint32_t f, uint32_t c, uint32_t ea, const uint8_t* be) {
    return w4ix::ref_prepare_span(o, f, c, ea, be);
}
#endif

namespace {

constexpr int kIxProds = 64;
w4ix::Table<IxPrepared>* s_ix = nullptr;
w4ix::Prod* s_ix_prod = nullptr;            /* kIxProds */
std::atomic<int> s_ix_nprod{0};
volatile int g_ix_hooks = 0;
int s_ix_mode = 0;
int s_ix_report_s = 10;
char s_ix_out[512] = {};
thread_local w4ix::Prod* tl_ix = nullptr;
thread_local bool tl_ix_none = false;

w4ix::Prod* ix_prod() {
    if (tl_ix) return tl_ix;
    if (tl_ix_none) return nullptr;
    const int i = s_ix_nprod.fetch_add(1, std::memory_order_relaxed);
    if (i >= kIxProds) { tl_ix_none = true; return nullptr; }
    tl_ix = &s_ix_prod[i];
    return tl_ix;
}

int ix_lookup(uint32_t idx_ea, uint32_t first, uint32_t count, const uint8_t* src_be,
              uint32_t* out, uint32_t* vmin, uint32_t* vmax) {
    return s_ix->lookup(idx_ea, first, count, src_be, out, vmin, vmax);
}

void ix_report(FILE* f, double sec, double tsc_per_ns, const unsigned long long* rs, const w4ix::Stats& d,
               uint64_t prod_ns) {
    auto ms_s = [&](unsigned long long tsc) { return tsc_per_ns > 0 ? (double)tsc / tsc_per_ns / 1e6 / sec : 0.0; };
    fprintf(f,
        "[w4-ix] mode=%d producer=%s window=%.1fs\n"
        "[w4-ix] producer: invs=%llu cmd_puts=%llu skipped=%llu (geom_trunc=%llu) runs=%llu outside=%llu prepared=%llu prepare_fail=%llu selfcheck_fail=%llu slot_busy=%llu cost=%.3fms/s\n"
        "[w4-ix] walker: lookups=%llu hit=%llu declined count=%llu key=%llu bytes=%llu busy=%llu race=%llu\n"
        "[w4-ix] renderer: offered=%llu supplied=%llu equal=%llu MISMATCH=%llu bias=%llu used=%llu idx=%llu decode=%.3fms/s callback=%.3fms/s\n",
        s_ix_mode, GT5P_W4_IX_PRODUCER, sec,
        (unsigned long long)d.invs.load(), (unsigned long long)d.cmd_puts.load(), (unsigned long long)d.recs_skipped.load(),
        (unsigned long long)d.geom_trunc.load(), (unsigned long long)d.runs.load(), (unsigned long long)d.runs_outside.load(),
        (unsigned long long)d.prepared.load(), (unsigned long long)d.prepare_fail.load(), (unsigned long long)d.selfcheck_fail.load(),
        (unsigned long long)d.slot_busy.load(), (double)prod_ns / 1e6 / sec,
        (unsigned long long)d.lookups, (unsigned long long)d.hit, (unsigned long long)d.decl_count, (unsigned long long)d.miss_key,
        (unsigned long long)d.miss_bytes, (unsigned long long)d.busy, (unsigned long long)d.race,
        rs[PS3_W4IX_CALLS], rs[PS3_W4IX_SUPPLIED], rs[PS3_W4IX_EQUAL], rs[PS3_W4IX_MISMATCH], rs[PS3_W4IX_BIAS],
        rs[PS3_W4IX_USED], rs[PS3_W4IX_IDX], ms_s(rs[PS3_W4IX_TSC_DECODE]), ms_s(rs[PS3_W4IX_TSC_CB]));
    fflush(f);
}

/* Periodic per-interval report (deltas). Counters are read racily: a report line is
 * a monitoring snapshot, exact only once traffic stops. */
DWORD WINAPI ix_report_thread(LPVOID) {
    LARGE_INTEGER hz; QueryPerformanceFrequency(&hz);
    const double ns_per_tick = 1e9 / (double)hz.QuadPart;
    unsigned long long prev_rs[PS3_W4IX_NSTAT] = {};
    w4ix::Stats prev;
    uint64_t prev_prod = 0;
    uint64_t q0 = qpc_now(), c0 = __rdtsc();
    for (;;) {
        Sleep((DWORD)s_ix_report_s * 1000u);
        const uint64_t q1 = qpc_now(), c1 = __rdtsc();
        const double sec = (double)(q1 - q0) * ns_per_tick / 1e9;
        const double tsc_per_ns = (double)(c1 - c0) / ((double)(q1 - q0) * ns_per_tick);
        unsigned long long rs[PS3_W4IX_NSTAT];
        for (int i = 0; i < PS3_W4IX_NSTAT; ++i) { const unsigned long long v = g_ps3_w4_ix_stat[i]; rs[i] = v - prev_rs[i]; prev_rs[i] = v; }
        const w4ix::Stats& s = s_ix->st;
        w4ix::Stats d;
#define IXD(f) do { const uint64_t v = s.f.load(std::memory_order_relaxed); d.f.store(v - prev.f.load()); prev.f.store(v); } while (0)
#define IXW(f) do { const uint64_t v = s.f; d.f = v - prev.f; prev.f = v; } while (0)
        IXD(invs); IXD(cmd_puts); IXD(recs_skipped); IXD(runs); IXD(runs_outside); IXD(prepared);
        IXD(prepare_fail); IXD(selfcheck_fail); IXD(slot_busy); IXD(geom_trunc);
        IXW(lookups); IXW(hit); IXW(decl_count); IXW(miss_key); IXW(miss_bytes); IXW(busy); IXW(race);
#undef IXD
#undef IXW
        const uint64_t pn = s.producer_ns.load(std::memory_order_relaxed);
        ix_report(stderr, sec, tsc_per_ns, rs, d, pn - prev_prod);
        if (s_ix_out[0]) if (FILE* f = fopen(s_ix_out, "a")) { ix_report(f, sec, tsc_per_ns, rs, d, pn - prev_prod); fclose(f); }
        prev_prod = pn; q0 = q1; c0 = c1;
    }
    return 0;
}

inline void ix_enter(spu_context* ctx) {
    w4ix::Prod* w = ix_prod(); if (!w) return;
    const uint64_t t0 = qpc_now();
    const uint32_t w4 = ctx->gpr[3]._u32[0] & 0x3FFFFu;
    const uint32_t jd = ls_u32(ctx, w4 + 0x1D0u) & 0x3FFFFu;
    s_ix->begin(*w, (uintptr_t)ctx, ls_u32(ctx, jd + 0x20u), ls_u32(ctx, jd + 0x24u), ls_u32(ctx, jd + 0x14u));
    s_ix->st.producer_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}
inline void ix_put(spu_context* ctx, uint32_t lsa, uint32_t ea, uint32_t sz) {
    w4ix::Prod* w = ix_prod(); if (!w) return;
    const uint64_t t0 = qpc_now();
    lsa &= 0x3FFFFu;
    const uint8_t* src = ((uint64_t)lsa + sz <= 0x40000u) ? ctx->ls + lsa : nullptr;
    s_ix->put(*w, src, ea, sz);
    s_ix->st.producer_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}
inline void ix_put_done() {
    w4ix::Prod* w = ix_prod(); if (!w || !w->pending) return;
    const uint64_t t0 = qpc_now();
    s_ix->publish(*w);
    s_ix->st.producer_ns.fetch_add((uint64_t)((qpc_now() - t0) * s_qpc_ns_per_tick), std::memory_order_relaxed);
}
inline void ix_close() { if (w4ix::Prod* w = ix_prod()) s_ix->close(*w); }

} // namespace

extern "C" void gt5p_w4_ix_start(void) {
    const char* env = std::getenv("GT5P_W4_IX");
    if (!env || (env[0] != '1' && env[0] != '2') || env[1]) return;
    s_ix_mode = env[0] - '0';
    if (const char* r = std::getenv("GT5P_W4_IX_REPORT")) s_ix_report_s = std::atoi(r);
    if (const char* o = std::getenv("GT5P_W4_IX_OUT")) snprintf(s_ix_out, sizeof(s_ix_out), "%s", o);
    {
        LARGE_INTEGER hz; QueryPerformanceFrequency(&hz);
        s_qpc_ns_per_tick = 1e9 / (double)hz.QuadPart;
    }
    const size_t slot_bytes = sizeof(w4ix::Slot<IxPrepared>) * w4ix::kSlots;
    const size_t prod_bytes = sizeof(w4ix::Prod) * kIxProds;
    const size_t scr_bytes = (size_t)kIxProds * w4drawrec::kScratchBytes;
    uint8_t* mem = (uint8_t*)VirtualAlloc(nullptr, sizeof(w4ix::Table<IxPrepared>) + slot_bytes + prod_bytes + scr_bytes,
                                          MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!mem) { fprintf(stderr, "[w4-ix] allocation failed; off\n"); return; }
    s_ix = new (mem) w4ix::Table<IxPrepared>();
    w4ix::Slot<IxPrepared>* slots = (w4ix::Slot<IxPrepared>*)(mem + sizeof(w4ix::Table<IxPrepared>));
    for (uint32_t i = 0; i < w4ix::kSlots; ++i) new (&slots[i]) w4ix::Slot<IxPrepared>();
    s_ix_prod = (w4ix::Prod*)((uint8_t*)slots + slot_bytes);
    uint8_t* scr = (uint8_t*)s_ix_prod + prod_bytes;
    for (int i = 0; i < kIxProds; ++i) {
        new (&s_ix_prod[i]) w4ix::Prod();
        s_ix_prod[i].inv.scratch = scr + (size_t)i * w4drawrec::kScratchBytes;
    }
    s_ix->s = slots;
    s_ix->prepare = ix_prepare_span;
    s_ix->resolve = dr_resolve;
    if (const char* sc = std::getenv("GT5P_W4_IX_SELFCHECK")) s_ix->selfcheck = sc[0] != '0';
    g_ps3_w4_ix = ix_lookup;
    g_ix_hooks = 1;
    g_ps3_w4_ix_mode = s_ix_mode;
    fprintf(stderr, "[w4-ix] on: mode=%d (%s) producer=%s selfcheck=%d slots=%u (%.1f MiB)\n", s_ix_mode,
            s_ix_mode == 1 ? "shadow" : "use", GT5P_W4_IX_PRODUCER, s_ix->selfcheck ? 1 : 0, w4ix::kSlots,
            (double)(slot_bytes + prod_bytes + scr_bytes) / 1048576.0);
    if (s_ix_report_s > 0) { HANDLE h = CreateThread(nullptr, 0, ix_report_thread, nullptr, 0, nullptr); if (h) CloseHandle(h); }
}
