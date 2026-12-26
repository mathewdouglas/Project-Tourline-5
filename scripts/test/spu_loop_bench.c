/* Driver for scripts/test/spu_loop_bench.py: replay captured SPU states
 * (scripts/diag/spu_capture_patch.py, GT5P_SPU_CAPTURE) through one lifted
 * function of one job body, built standalone with this build's helpers.
 * Prints, per state, the median time of one call and a hash of the final
 * registers and local store, so builds with different helpers can be timed
 * and compared exactly.
 *   bench.exe <states file> <repeats> [entry:lo:hi,...] */
#include "spu_helpers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

volatile int g_spu_fast = 1;
volatile int g_spu_chain_back = 1;
volatile int g_yz_lockstep_on;
unsigned g_spu_stack_reset_n;
int g_spu_ls_watch_n;
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);

#define MAXF 8192
static struct { uint32_t addr; void (*fn)(spu_context*); } s_fn[MAXF];
static int s_nfn;
static void bench_register(uint32_t addr, void (*fn)(spu_context*)) { if (s_nfn < MAXF) { s_fn[s_nfn].addr = addr; s_fn[s_nfn].fn = fn; s_nfn++; } }
static void (*lookup(uint32_t pc))(spu_context*)
{
    for (int i = 0; i < s_nfn; i++) if (s_fn[i].addr == (pc & 0x3FFFCu)) return s_fn[i].fn;
    return NULL;
}
static int s_bench_bad, s_bench_left;
static int s_irq_pending;   /* BENCH_IRQ_PENDING, read in main */
static uint32_t s_lo, s_hi = 0x40000;   /* the routine's address range (argv[3]) */
static uint32_t s_ret;                   /* the call's return address (r0 on entry) */
static uint32_t s_chain[16]; static int s_chain_n;   /* BENCH_CHAIN */
static int chain_has(uint32_t pc) { for (int i = 0; i < s_chain_n; i++) if (s_chain[i] == pc) return 1; return 0; }
/* The runtime's indirect branch: here a lookup in this image's table. A
 * target outside the routine's range ends the run there (s_bench_left): routines
 * that leave through a register branch instead of returning. */
void spu_indirect_branch(spu_context* ctx)
{
    const uint32_t pc = ctx->pc & 0x3FFFCu;
    if (pc < s_lo || pc >= s_hi || pc == (s_ret & 0x3FFFCu)) { s_bench_left = 1; return; }
    void (*f)(spu_context*) = lookup(pc);
    if (!f) { s_bench_bad = 1; return; }
    f(ctx);
}
/* Runtime entry points the measured path must never reach. */
int g_spu_drain_ret_fast = 1;
static void unreached(const char* what) { fprintf(stderr, "%s reached: not a self-contained path\n", what); exit(3); }
void spu_drain_call_impl(spu_context* ctx, uint32_t return_pc) { (void)ctx; (void)return_pc; unreached("spu_drain_call_impl"); }
u128 spu_rdch(spu_context* ctx, uint32_t channel) { (void)ctx; (void)channel; unreached("spu_rdch"); return (u128){0}; }
void spu_wrch(spu_context* ctx, uint32_t channel, u128 value) { (void)ctx; (void)channel; (void)value; unreached("spu_wrch"); }
uint32_t spu_rchcnt(spu_context* ctx, uint32_t channel) { (void)ctx; (void)channel; unreached("spu_rchcnt"); return 0; }
void spu_halt(spu_context* ctx) { (void)ctx; unreached("spu_halt"); }
void spu_stop(spu_context* ctx) { (void)ctx; unreached("spu_stop"); }
/* The native replacements and the switches of the post-lift steps already
 * in generated/ (spu_native_patch.py, spu_regpromo.py, spu_region.py), as
 * the game builds them. main() sets the regions and register promotion off
 * unless this variant is built to test them. */
volatile int g_spu_exp;
/* scripts/spu_ib_direct.py's guard (runtime/spu/spu_context.h) reads these.
 * The bench has no resident code span, so the guard always declines and
 * computed branches go through spu_indirect_branch above, as before. */
int g_spu_ib_direct = 0;
volatile int g_spu_task_any;
volatile int g_spu_tlc_fast = 1;
void* volatile g_pm_flow_ctx;
SPU_THREAD_LOCAL uint32_t g_spu_recent[256];
SPU_THREAD_LOCAL uint32_t g_spu_recent_n;
SPU_THREAD_LOCAL unsigned g_spu_irq_takes;   /* spu_drain.c: interrupts taken (never here) */
SPU_THREAD_LOCAL unsigned long long g_spu_hops;   /* spu_drain.c: trampoline transfers */
SPU_THREAD_LOCAL unsigned long long g_frec_dma[4];   /* spu_drain.c: GT5P_FRAMEREC DMA totals */
int spu_ib_direct_init(void) { return g_spu_ib_direct = 0; }
/* GT5P_GEOTRACE (src/gt5p_geotrace.cpp) is never armed here. */
#include "ps3emu/geotrace.h"
ps3_geotrace_fn volatile g_ps3_geotrace;
void gt5p_geotrace_batch(const void* ctx, int kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{ (void)ctx; (void)kind; (void)a; (void)b; (void)c; (void)d; }
#include "../../src/gt5p_spu_native.c"
#include "../../src/gt5p_native_cull.c"
/* The W4 publication observer is disarmed in offline loop replays. */
void gt5p_w4_pub_put16k(spu_context* ctx) {}
void gt5p_w4_pub_put_tail(spu_context* ctx) {}
void gt5p_w4_pub_put_done(spu_context* ctx) {}
void gt5p_w4_pub_geom_begin(spu_context* ctx) {}
void gt5p_w4_pub_enter(spu_context* ctx) {}
void gt5p_w4_pub_cmd_prep(spu_context* ctx) {}
void gt5p_w4_pub_exit(spu_context* ctx) {}
void gt5p_w4_pub_abort(spu_context* ctx) {}
int gt5p_label_wait(spu_context* ctx, int fused) { return 0; }
int gt5p_native_w4_vm_hook(spu_context* ctx, int fused) { return 0; }
volatile int g_ps3_ab = -1;
#ifdef BENCH_COUNT
static unsigned s_cnt[0x40000 / 4];
/* BENCH_TRACE=<state>[:r,r,...]: in --count mode, print every lifted function entry of
 * that state with the preferred slot of the listed registers (default 4,5,6,7). */
static int s_trace_state = -2, s_trace_regs[16], s_trace_nregs, s_cur_state;
void bench_count(unsigned a, void* vctx)
{
    s_cnt[(a & 0x3FFFF) / 4]++;
    if (s_trace_state == -2) {
        const char* e = getenv("BENCH_TRACE"); s_trace_state = -1;
        if (e && *e) {
            char* q; s_trace_state = (int)strtol(e, &q, 10);
            if (*q == ':') { do { s_trace_regs[s_trace_nregs++] = (int)strtol(q + 1, &q, 10); } while (*q == ',' && s_trace_nregs < 16); }
            else { s_trace_regs[0] = 4; s_trace_regs[1] = 5; s_trace_regs[2] = 6; s_trace_regs[3] = 7; s_trace_nregs = 4; }
        }
    }
    if (s_trace_state != s_cur_state) return;
    const spu_context* c = (const spu_context*)vctx;
    printf("T %05X", a & 0x3FFFF);
    for (int i = 0; i < s_trace_nregs; i++) printf(" r%d=%05X", s_trace_regs[i], c->gpr[s_trace_regs[i]]._u32[0]);
    printf("\n");
}
#endif
#define spu_register_function bench_register
#include BENCH_LIFTED
#undef spu_register_function

typedef struct { char magic[8]; uint32_t addr, pc, image, calls; } cap_hdr;
static spu_context s_ctx, s_init;

#ifdef NC_GEOMETRY_TEST
/* Every phase, Y saturation in both directions and signed X comparisons
 * around every byte threshold. Put the table at the very end of LS. */
static __attribute__((target("avx2,fma"))) int check_car_coverage(void)
{
    uint8_t* table = s_ctx.ls_store + SPU_LS_SIZE - 512;
    for (unsigned i = 0; i < 512; i++) table[i] = (uint8_t)(i * 37 + i / 256);
    for (int span = -1; span <= 8; span++) {
        for (unsigned phase = 0; phase < 8; phase++) {
            for (int delta = -1; delta <= 1; delta++) {
                int dx[8];
                for (unsigned i = 0; i < 8; i++) {
                    const unsigned q = ((unsigned)span > 7 ? 7 : span) * 64 + phase * 8 + i;
                    dx[i] = table[(q & ~15u) | ((q + 3u) & 15u)] + delta;
                }
                const __m256i hits = nc_coverage8(table, _mm256_setr_epi32(0,1,2,3,4,5,6,7),
                    _mm256_set1_epi32(phase), _mm256_loadu_si256((const __m256i*)dx), _mm256_set1_epi32(span));
                if (_mm256_movemask_epi8(hits) != (delta < 0 ? 0 : -1)) {
                    fprintf(stderr, "coverage mismatch span=%d phase=%u delta=%d\n", span, phase, delta);
                    return 0;
                }
            }
        }
    }
    return 1;
}

/* Exercise every decision mask through four quads, including padded and
 * completely rejected tails. Compare unused bytes, guards and counters too. */
static int check_car_pack(void)
{
    if (!nc_cpu_ok() || !check_car_coverage()) return 0;
    uint8_t src[16 + 16 * 8 + 16];
    for (unsigned i = 0; i < sizeof src; i++) src[i] = (uint8_t)(i * 37 + 7);
    s_ctx.ls = s_ctx.ls_store;
    s_init.ls = s_init.ls_store;
    for (unsigned n = 1; n <= 16; n++) {
        for (unsigned mask = 0; mask < (1u << n); mask++) {
            const uint8_t keep[2] = { (uint8_t)mask, (uint8_t)(mask >> 8) };
            for (unsigned i = 0; i < 4; i++) {
                s_init.gpr[43]._u32[i] = i >= ((n - 1) % 4 + 1) ? ~0u : 0u;
                s_init.gpr[40]._u32[i] = 0u - 32u * ((n + 3) / 4) + i;
                s_init.gpr[13]._u32[i] = i;
            }
            s_init.gpr[3]._u32[0] = 16;
            memcpy(s_ctx.gpr, s_init.gpr, sizeof s_ctx.gpr);
            memcpy(s_ctx.ls, src, sizeof src);
            memcpy(s_init.ls, src, sizeof src);
            if (!nc_pack(&s_init, keep, n, n & 1, -1) ||
                !nc_pack(&s_ctx, keep, n, n & 1, __builtin_popcount(mask)) ||
                memcmp(s_ctx.ls, s_init.ls, sizeof src) ||
                memcmp(s_ctx.gpr, s_init.gpr, sizeof s_ctx.gpr)) {
                fprintf(stderr, "car pack mismatch n=%u mask=%04X\n", n, mask);
                return 0;
            }
        }
    }
    printf("car batch: 131070 compaction masks matched\n");
    return 1;
}
#endif

static uint64_t fnv(const void* p, size_t n, uint64_t h)
{
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ULL; }
    return h;
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: bench <states> <repeats>\n"); return 2; }
#ifdef BENCH_REGION
    _putenv("GT5P_SPU_REGION=1");
#else
    _putenv("GT5P_SPU_REGION=0");
#endif
#if defined(BENCH_RP) && (!defined(BENCH_RP_MODE) || BENCH_RP_MODE)
    _putenv("GT5P_SPU_REGPROMO=1");
#else
    _putenv("GT5P_SPU_REGPROMO=0");
#endif
    BENCH_REGISTER();
    s_irq_pending = getenv("BENCH_IRQ_PENDING") != NULL;
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    for (const char* q = getenv("BENCH_CHAIN"); q && *q && s_chain_n < 16; ) {
        char* e; s_chain[s_chain_n++] = (uint32_t)strtoul(q, &e, 16);
        if (*e != ',') break;
        q = e + 1;
    }
    const int reps = atoi(argv[2]);
    SetThreadAffinityMask(GetCurrentThread(), 1u << 2);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    LARGE_INTEGER qf; QueryPerformanceFrequency(&qf);
    cap_hdr h; int k = 0; double total = 0;
    while (fread(&h, sizeof h, 1, f) == 1) {
        if (memcmp(h.magic, "SPUCAP1", 8)) { fprintf(stderr, "bad record\n"); return 2; }
        memset(&s_init, 0, sizeof s_init);
        if (fread(s_init.gpr, sizeof s_init.gpr, 1, f) != 1 || fread(s_init.ls_store, SPU_LS_SIZE, 1, f) != 1) return 2;
        void (*entry)(spu_context*) = lookup(h.addr);
        if (!entry) { fprintf(stderr, "no function 0x%X\n", h.addr); return 2; }
        const uint32_t ret = s_init.gpr[0]._u32[0];
        s_ret = ret;
        /* argv[3]: "entry:lo:hi,..." (hex), the address range of each
         * captured routine; default: the whole local store. */
        s_lo = 0; s_hi = 0x40000;
        for (const char* q = argc > 3 ? argv[3] : ""; *q; ) {
            char* e; unsigned long a = strtoul(q, &e, 16), lo = 0, hi = 0x40000;
            if (*e == ':') lo = strtoul(e + 1, &e, 16);
            if (*e == ':') hi = strtoul(e + 1, &e, 16);
            if (a == h.addr) { s_lo = (uint32_t)lo; s_hi = (uint32_t)hi; }
            q = (*e == ',') ? e + 1 : e;
            if (*e != ',') break;
        }
        double best[64]; int nb = 0; uint64_t hash = 0;
        for (int r = 0; r < reps; r++) {
            memcpy(&s_ctx, &s_init, sizeof s_ctx);
            s_ctx.ls = s_ctx.ls_store;
            s_ctx.pc = h.addr; s_ctx.image_id = (int)h.image; s_ctx.host_depth = 1; s_ctx.int_enable = 0;
            /* BENCH_IRQ_PENDING=1: an interrupt enabled and pending for the whole call, so
             * every native stage that checks for one must stand aside. */
            if (s_irq_pending) { s_ctx.int_enable = 1; s_ctx.event_mask = 1; s_ctx.event_status = 1; }
            /* BENCH_SN_HOPS=k: a stall-and-notify interrupt pending from entry and "taken" at the
             * k-th trampoline hop, as the runtime's SPU_SN_DEFER hold delivers it: a handler that
             * does nothing but clear the event and count the take, or, with BENCH_SN_POKE=<reg>:<hex
             * offset>, also flips the low byte of the local-store word at that register's entry
             * value plus the offset (an input changed by the handler). */
            static int sn_hops = -1, sn_reg = -1; static uint32_t sn_off;
            if (sn_hops < 0) { const char* e = getenv("BENCH_SN_HOPS"); sn_hops = e ? atoi(e) : 0;
                               e = getenv("BENCH_SN_POKE");
                               if (e && *e) { char* q; sn_reg = (int)strtol(e, &q, 10); sn_off = (*q == ':') ? (uint32_t)strtoul(q + 1, NULL, 16) : 0; } }
            int sn_left = sn_hops;
            const uint32_t sn_poke = sn_reg >= 0 ? ((s_init.gpr[sn_reg]._u32[0] + sn_off) & SPU_LS_MASK & ~3u) + 3u : 0;
            if (sn_hops) { s_ctx.int_enable = 1; s_ctx.event_mask = 2; s_ctx.event_status = 2; }
            g_spu_trampoline_fn = NULL; s_bench_bad = 0; s_bench_left = 0;
#ifdef BENCH_COUNT
            s_cur_state = r ? -3 : k;   /* BENCH_TRACE prints the first repeat only */
#endif
            LARGE_INTEGER t0, t1; QueryPerformanceCounter(&t0);
            entry(&s_ctx);
            for (int guard = 0; g_spu_trampoline_fn && !s_bench_left && guard < 100000000; guard++) {
                void (*t)(spu_context*) = g_spu_trampoline_fn; g_spu_trampoline_fn = NULL;
                if (sn_left && --sn_left == 0) {
                    s_ctx.event_status = 0; g_spu_irq_takes++;
                    if (sn_reg >= 0) s_ctx.ls[sn_poke] ^= 0x01;
                }
                t(&s_ctx);
            }
#ifdef BENCH_BLOCK
            /* BENCH_CHAIN=a,b,... (hex): in block mode, a transfer to one of these function
             * entries is followed (a loop that spans several lifted functions). */
            for (int guard = 0; chain_has(s_ctx.pc) && guard < 1000000; guard++) {
                void (*t)(spu_context*) = lookup(s_ctx.pc);
                if (!t) break;
                t(&s_ctx);
            }
#endif
            QueryPerformanceCounter(&t1);
            if (s_bench_bad
#ifndef BENCH_BLOCK
                || (!s_bench_left && s_ctx.pc != ret)
#endif
                ) { fprintf(stderr, "state %d: ended at pc 0x%X, expected 0x%X (bad=%d)\n", k, s_ctx.pc, ret, s_bench_bad); return 1; }
            const double us = (double)(t1.QuadPart - t0.QuadPart) * 1e6 / (double)qf.QuadPart;
            if (nb < 64) best[nb++] = us;
            /* BENCH_IGNORE_REGS=lo-hi: registers left out of the comparison (a routine run to its
             * return: the SPU ABI's volatile registers) */
            /* (a comma list of such ranges: "2,4-79") */
            { static int init, ign[128];
              if (!init) { init = 1; const char* e = getenv("BENCH_IGNORE_REGS");
                           while (e && *e) { char* q; int lo = (int)strtol(e, &q, 10), hi = lo;
                                             if (q == e) break;
                                             if (*q == '-') hi = (int)strtol(q + 1, &q, 10);
                                             for (int g = lo; g >= 0 && g <= hi && g < 128; g++) ign[g] = 1;
                                             e = (*q == ',') ? q + 1 : q; if (*q != ',') break; } }
              for (int g = 0; g < 128; g++) if (ign[g]) memset(&s_ctx.gpr[g], 0, sizeof s_ctx.gpr[g]); }
            const uint32_t endpc = s_ctx.pc;
            const char* dump_dir = getenv("BENCH_STATE_DIR");
            if (r == 0 && dump_dir && *dump_dir) {
                char path[2048]; snprintf(path, sizeof path, "%s/state-%03d.bin", dump_dir, k);
                FILE* dump = fopen(path, "wb");
                if (!dump) { perror(path); return 3; }
                fwrite(&endpc, sizeof endpc, 1, dump);
                fwrite(s_ctx.gpr, sizeof s_ctx.gpr, 1, dump);
                fwrite(s_ctx.ls, SPU_LS_SIZE, 1, dump);
                fclose(dump);
            }
            uint64_t hh = fnv(&endpc, 4, fnv(s_ctx.ls_store, SPU_LS_SIZE, fnv(s_ctx.gpr, sizeof s_ctx.gpr, 1469598103934665603ULL)));
            hh=fnv(&s_ctx.int_enable,sizeof s_ctx.int_enable,hh);
            if (r && hh != hash) { fprintf(stderr, "state %d: not deterministic\n", k); return 1; }
            hash = hh;
        }
        for (int i = 1; i < nb; i++) for (int j = i; j > 0 && best[j] < best[j - 1]; j--) { double t = best[j]; best[j] = best[j - 1]; best[j - 1] = t; }
        printf("state %2d entry %05X calls %6u: %9.1f us  hash %016llX\n", k, h.addr, h.calls, best[nb / 2], (unsigned long long)hash);
        total += best[nb / 2]; k++;
    }
    printf("total %.1f us over %d states\n", total, k);
#ifdef NC_GEOMETRY_TEST
    if (!check_car_pack()) return 4;
#endif
#ifdef NC_CAR_BATCH_TEST
    /* the car geometry batch (GT5P_CAR_BATCH): it must have taken whole batches */
    if (s_irq_pending) {   /* with an interrupt pending: transform and glue, then out through the 0xAF14 hop */
        if (s_cb_test[1] || s_cb_test[3] != s_cb_test[0]) { fprintf(stderr, "car batch did not leave at the interrupt hop\n"); return 4; }
    } else if (!s_cb_test[1]) { fprintf(stderr, "car batch never completed a batch natively\n"); return 4; }
    printf("car batch: %lld calls, %lld done natively (%lld with the coverage table), %lld transform declined, %lld cull left to the lifted loop\n",
           s_cb_test[0], s_cb_test[1], s_cb_test[8], s_cb_test[2], s_cb_test[3]);
#endif
#ifdef NC_SKIN_TEST
    printf("skin resume: armed %lld, resumed %lld; lifted on: %lld post, %lld blocks, %lld epilogue, %lld pending, %lld changed, %lld failed\n",
           s_sk_a_test[SK_A_ARMED] / reps, s_sk_a_test[SK_A_RESUMED] / reps, s_sk_a_test[SK_A_POST] / reps, s_sk_a_test[SK_A_BLOCKS] / reps,
           s_sk_a_test[SK_A_END] / reps, s_sk_a_test[SK_A_PENDING] / reps, s_sk_a_test[SK_A_CHANGED] / reps, s_sk_a_test[SK_A_FAILED] / reps);
    printf("skin native: %lld positions-only, %lld with normals, %lld groups; declined %lld interrupt, %lld control, "
           "%lld flag, %lld repeat, %lld empty, %lld range, %lld overlap, %lld long, %lld NaN\n",
           s_sk_test[SK_DONE_V0] / reps, s_sk_test[SK_DONE_V1] / reps, s_sk_test[SK_GROUPS] / reps, s_sk_test[SK_D_IRQ] / reps,
           s_sk_test[SK_D_CTRL] / reps, s_sk_test[SK_D_FLAG] / reps, s_sk_test[SK_D_REPEAT] / reps, s_sk_test[SK_D_EMPTY] / reps,
           s_sk_test[SK_D_RANGE] / reps, s_sk_test[SK_D_OVERLAP] / reps, s_sk_test[SK_D_LONG] / reps, s_sk_test[SK_D_NAN] / reps);
#endif
#ifdef NC_TABLE_TEST
    if (!s_nc_table_hits) { fprintf(stderr, "coverage-table native path never exercised\n"); return 4; }
    printf("coverage-table native calls: %u\n", s_nc_table_hits);
#endif
#ifdef BENCH_COUNT
    printf("counts (function entries per call, all states):\n");
    for (int n = 0; n < 25; n++) {
        unsigned bi = 0;
        for (unsigned i = 0; i < 0x10000; i++) if (s_cnt[i] > s_cnt[bi]) bi = i;
        if (!s_cnt[bi]) break;
        printf("  0x%05X %10.1f\n", bi * 4, (double)s_cnt[bi] / reps / k);
        s_cnt[bi] = 0;
    }
#endif
    return 0;
}
