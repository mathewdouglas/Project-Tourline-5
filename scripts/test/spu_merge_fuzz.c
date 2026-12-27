/* Harness of spu_merge_fuzz.py: the blocks of one lifted SPU program before and after spu_w6_merge.py, each started
 * from the same random states. Compared: registers, local store, the order and values of every channel write, computed
 * branch and stop, and what is asked of the channels. A start that does not end in time is not compared. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"

typedef void (*Fn)(spu_context*);
volatile int g_spu_chain_back = 1, g_spu_fast = 1, g_yz_lockstep_on, g_spu_tlc_fast = 1, g_spu_task_any, g_gt5p_spu_merge = 1;
unsigned g_spu_stack_reset_n;
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ib_direct = 1, g_spu_drain_disable, g_spu_drain_ret_fast = 1;
void* volatile g_pm_flow_ctx;
SPU_THREAD_LOCAL uint32_t g_spu_recent_n, g_spu_recent[256];
volatile int g_gt5p_spu_region = 0; int gt5p_spu_region_init(void) { return 0; }
int spu_ib_direct_init(void) { return 1; }

static __declspec(thread) uint64_t t_log; static __declspec(thread) uint32_t t_n;
static void note(uint32_t what, uint32_t a, uint32_t b)
{
    t_n++;
    t_log = (t_log ^ what) * 0x100000001B3ull; t_log = (t_log ^ a) * 0x100000001B3ull; t_log = (t_log ^ b) * 0x100000001B3ull;
}
static uint32_t mix(uint32_t x) { x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; return x ^ x >> 16; }
void spu_drain_call_impl(spu_context* c, uint32_t r) { (void)c; note(1, r, 0); g_spu_trampoline_fn = NULL; }
void spu_drain_trampoline(spu_context* c, uint32_t r) { (void)c; note(1, r, 0); g_spu_trampoline_fn = NULL; }
void spu_indirect_branch(spu_context* c) { note(2, c->pc, 0); }
void spu_stop(spu_context* c) { note(3, c->stop_code, 0); }
void spu_halt(spu_context* c) { (void)c; note(4, 0, 0); }
void spu_wrch(spu_context* c, uint32_t ch, u128 v) { (void)c; note(5 + (ch << 8), v._u32[0], v._u32[1] ^ v._u32[2] * 3u ^ v._u32[3] * 5u); }
u128 spu_rdch(spu_context* c, uint32_t ch) { (void)c; note(6, ch, 0); u128 r; memset(&r, 0, sizeof r); r._u32[0] = mix(t_n * 977u + ch) & (t_n & 1 ? 0xFFu : ~0u); return r; }
uint32_t spu_rchcnt(spu_context* c, uint32_t ch) { (void)c; note(7, ch, 0); return mix(t_n * 31u + ch) & 1u; }
void spu_img_switch(spu_context* c, int32_t img) { c->image_id = img; note(8, (uint32_t)img, 0); }

static struct { uint32_t pc; Fn fn[2]; } s_e[8192]; static int s_ne, s_side;
void spu_register_function(uint32_t pc, Fn fn)
{
    for (int i = 0; i < s_ne; i++) if (s_e[i].pc == pc) { s_e[i].fn[s_side] = fn; return; }
    if (s_ne < 8192) { s_e[s_ne].pc = pc; s_e[s_ne++].fn[s_side] = fn; }
}
extern void OLD_REG(void); extern void NEW_REG(void);

static uint32_t s_r = 1;
static uint32_t rnd(void) { s_r ^= s_r << 13; s_r ^= s_r >> 17; s_r ^= s_r << 5; return s_r; }
static int s_plain;     /* this state has no word that is a NaN as a float */
static uint32_t word1(void)
{
    const uint32_t k = rnd() % 10u; uint32_t u; float f;
    if (k < 4) return rnd() & 63u;
    if (k < 6) return rnd() & 0x3FFF0u;
    if (k < 8) { f = ((float)(int)(rnd() & 0xFFFF) - 32768.0f) * (k == 6 ? 0.001f : 0.3f); memcpy(&u, &f, 4); return u; }
    if (k < 9) return 0u - (rnd() & 63u);
    return rnd();
}
static uint32_t word(void) { uint32_t u = word1(); if (s_plain && (u & 0x7F800000u) == 0x7F800000u) u &= 0x807FFFFFu; return u; }
/* -1: the same; 0: only words that are a NaN on both sides differ (with two NaNs to choose from, x86 takes the first
 * operand, and the compiler may swap them); 1: something else. */
static int nan2(uint32_t a, uint32_t b) { return (a & 0x7FFFFFFFu) > 0x7F800000u && (b & 0x7FFFFFFFu) > 0x7F800000u; }
static int differ(const spu_context* a, const spu_context* b, int* reg)
{
    int d = -1; *reg = -1;
    for (int r = 0; r < 128; r++) for (int k = 0; k < 4; k++) {
        const uint32_t x = a->gpr[r]._u32[k], y = b->gpr[r]._u32[k];
        if (x != y) { if (nan2(x, y)) { if (d < 0) d = 0; } else { if (*reg < 0) *reg = r; d = 1; } }
    }
    if (memcmp(a->ls_store, b->ls_store, sizeof a->ls_store))
        for (int i = 0; i < 65536; i++) {
            const uint32_t x = _byteswap_ulong(((const uint32_t*)a->ls_store)[i]), y = _byteswap_ulong(((const uint32_t*)b->ls_store)[i]);
            if (x != y) { if (nan2(x, y)) { if (d < 0) d = 0; } else { if (*reg < 0) *reg = 1000 + i * 4; d = 1; } }
        }
    return d;
}
typedef struct { spu_context* c; Fn fn; HANDLE go, done; volatile int state; uint64_t log; uint32_t n; HANDLE th; } Run;
static DWORD WINAPI worker(void* p)
{
    Run* r = (Run*)p;
    for (;;) {
        WaitForSingleObject(r->go, INFINITE);
        t_log = 1469598103934665603ull; t_n = 0; g_spu_trampoline_fn = NULL;
        __try { r->fn(r->c); r->state = 1; } __except (EXCEPTION_EXECUTE_HANDLER) { r->state = 2; }
        r->log = t_log; r->n = t_n;
        const int bad = r->state == 2;
        SetEvent(r->done);
        if (bad) return 0;
    }
}
static int run(Run* r, Fn fn, spu_context* c, DWORD ms)
{
    if (!r->go) { r->go = CreateEventA(0, 0, 0, 0); r->done = CreateEventA(0, 0, 0, 0); }
    if (!r->th) r->th = CreateThread(0, 64 << 20, worker, r, STACK_SIZE_PARAM_IS_A_RESERVATION, 0);
    r->fn = fn; r->c = c; r->state = 0; SetEvent(r->go);
    if (WaitForSingleObject(r->done, ms) != WAIT_OBJECT_0) {
        TerminateThread(r->th, 0); WaitForSingleObject(r->th, 1000); CloseHandle(r->th); r->th = 0;
        CloseHandle(r->go); CloseHandle(r->done); r->go = r->done = 0;
        return 0;
    }
    if (r->state == 2) { WaitForSingleObject(r->th, 1000); CloseHandle(r->th); r->th = 0; }
    return r->state;
}
int main(int argc, char** argv)
{
    const int states = argc > 1 ? atoi(argv[1]) : 8; s_r = argc > 2 ? (uint32_t)atoi(argv[2]) * 2654435761u | 1u : 12345u;
    const int patience = argc > 3 ? atoi(argv[3]) : 2;      /* states a block may fail to end from before it is left */
    const char* const only = getenv("FUZZ_ONLY");           /* one block's address, for a loop that hardly ends */
    setvbuf(stdout, NULL, _IONBF, 0);
    OLD_REG(); s_side = 1; NEW_REG();
    spu_context* base = _aligned_malloc(sizeof *base, 64); spu_context* a = _aligned_malloc(sizeof *a, 64); spu_context* b = _aligned_malloc(sizeof *b, 64);
    memset(base, 0, sizeof *base);
    static Run ra, rb;
    int same = 0, bad = 0, late = 0, crash = 0, covered = 0, missing = 0, nans = 0;
    for (int i = 0; i < s_ne; i++) {
        if (!s_e[i].fn[0] || !s_e[i].fn[1]) { missing++; continue; }
        if (only && s_e[i].pc != strtoul(only, NULL, 16)) continue;
        int ok = 0, slow = 0;
        /* A loop with a random count hardly ends: such a block gets states with small numbers in most registers too. */
        for (int s = 0, few = 0; s < states && few < 3 * patience; s++) {
            const int little = slow >= patience;
            s_plain = s % 4 != 3;
            uint32_t* L = (uint32_t*)base->ls_store;
            if (!s || s_plain != (s && (s - 1) % 4 != 3)) for (int k = 0; k < 65536; k++) L[k] = _byteswap_ulong(word());
            else for (int k = 0; k < 2048; k++) L[rnd() & 65535u] = _byteswap_ulong(word());
            for (int r = 0; r < 128; r++) for (int k = 0; k < 4; k++) base->gpr[r]._u32[k] = word();
            if (little) for (int r = 0; r < 128; r++) if (rnd() % 8) {
                const uint32_t v = rnd() % 3 ? 1u + rnd() % 24 : rnd() % 2 ? (rnd() % 2048) * 16u : 0u - (1u + rnd() % 24) * (rnd() % 2 ? 1u : 16u << rnd() % 4);
                for (int k = 0; k < 4; k++) base->gpr[r]._u32[k] = rnd() % 4 ? v : 1u + rnd() % 24;
            }
            base->gpr[1]._u32[0] = 0x3F000u;
            base->pc = s_e[i].pc; base->image_id = 7;
            memcpy(a, base, sizeof *a); a->ls = a->ls_store;
            int q = run(&ra, s_e[i].fn[0], a, 40);
            if (q == 0) { late++; slow++; few += little; continue; }
            if (q == 2) { crash++; continue; }
            memcpy(b, base, sizeof *b); b->ls = b->ls_store;
            int p = run(&rb, s_e[i].fn[1], b, 4000);
            int dr; const int d = differ(a, b, &dr);
            if (p != 1 || d > 0 || ra.n != rb.n || (ra.log != rb.log && d < 0)) {
                if (bad++ < 12) printf("  DIFFERS at %05X state %d: ended %d, register (or 1000 + address) %d, calls %u and %u%s\n", s_e[i].pc, s, p, dr, ra.n, rb.n, ra.log != rb.log ? " (other)" : "");
                if (bad <= 12 && dr >= 0 && dr < 128) printf("    was %08X %08X %08X %08X  is %08X %08X %08X %08X\n", a->gpr[dr]._u32[0], a->gpr[dr]._u32[1], a->gpr[dr]._u32[2], a->gpr[dr]._u32[3],
                                                            b->gpr[dr]._u32[0], b->gpr[dr]._u32[1], b->gpr[dr]._u32[2], b->gpr[dr]._u32[3]);
            } else if (d == 0) { nans++; ok = 1;
            } else { same++; ok = 1; }
        }
        covered += ok;
        if (!ok && getenv("FUZZ_LIST")) printf("  not compared: %05X\n", s_e[i].pc);
    }
    const int need = only ? 10 : s_ne * 6;
    printf("%s: %d of %d blocks compared, %d runs the same, %d but for a NaN's bits, %d differ, %d did not end, %d faulted, %d missing\n", bad || missing ? "FAIL" : covered * 10 < need ? "TOO FEW BLOCKS" : "PASS", covered, s_ne, same, nans, bad, late, crash, missing);
    fflush(stdout); TerminateProcess(GetCurrentProcess(), bad || missing || covered * 10 < need);
}
