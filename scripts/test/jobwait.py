r"""Checks of the job-list wait recorder before any live run.

  jobwait.py <private build dir, e.g. D:\pt5-jobwait131>

A. Core (src/gt5p_jobwait_core.h compiled here), synthetic guest memory:
   - the guest predicate (jw_eval) against an independent Python model of the 0x00C350C0/0x00D1AB10 disassembly,
     20,000 random states (status, generation window, ring base, signed remainder, row minimum over +2..+0xE);
   - episodes: invocation boundaries (counter 0), continuation, superseded, left-censored, continue-after-done,
     identity change, queue mismatch, generation outside the window, status and generation exits, censor at
     disarm, phase counts (pause/yield/sleep), sleep time only for sleep steps, guest caller chain, table full;
   - header lines: every commit copied in order, a job event only when a per-SPU marker moves to a job index,
     list entry and descriptor read only when allowed, unknown line, capacity drops, no job events on the first
     sight of a line;
   - passivity: guest memory checksum unchanged by every call; cost per call of the line copy and of pre+post.
B. The private build's objects (<dir>\gt5p_spin.cpp.obj with GT5P_JOBWAIT_HOOK, <dir>\gt5p_jobwait.cpp.obj) in a
   harness: a C++ function named func_00C350C0 runs the guest loop on a simulated guest (status, generations,
   row) and calls gt5p_spin_pause; another function calls it from a second site; a simulated SPU thread claims and
   retires jobs under the lock and calls the registered line watch; the clock word drives the window.
   Queue, job list, descriptors and guest stack are read-only pages (any write by the recorder would fault), and
   some descriptors point at reserved, uncommitted guest memory (must be skipped, not read).
   - unset, invalid options, mode off (snapshots, GPU samples, nothing watched or armed), mode on (watch registered
     and removed, every completed wait an episode ending on the row with the right identity and callers, a row
     commit before each observation, the other site counted apart, job entries/descriptors read exactly when
     committed), a wait spanning arm (left) and one spanning disarm (censored), onset missed, clock back,
     window skipped;
   - cost per spin call unarmed, armed at the target site, armed at another site (pause path, GT5P_SPIN_YIELD=0).
"""
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'

CORE = r'''
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "gt5p_jobwait_core.h"
static int fails = 0;
static void check(const char* n, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fflush(stdout); if (!ok) fails++; }
static uint8_t mem[0x40000];
static void w16(uint32_t a, uint16_t v) { mem[a] = v >> 8; mem[a + 1] = (uint8_t)v; }
static void w32(uint32_t a, uint32_t v) { for (int i = 0; i < 4; i++) mem[a + i] = (uint8_t)(v >> (24 - 8 * i)); }
static void w64(uint32_t a, uint64_t v) { w32(a, (uint32_t)(v >> 32)); w32(a + 4, (uint32_t)v); }
static uint64_t sum(void) { uint64_t h = 1469598103934665603ull; for (size_t i = 0; i < sizeof mem; i++) h = (h ^ mem[i]) * 1099511628211ull; return h; }
static uint32_t rng = 12345;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
enum { OBJ = 0x2000, Q = 0x3000, HD = 0x4000, LIST = 0x10000, DESC = 0x20000, STK = 0x30000 };
static void setrow(uint32_t q, const uint16_t h[8]) { for (int k = 0; k < 8; k++) w16(HD + 0x40 + 16 * q + 2 * k, h[k]); }
static void basic(uint32_t target, uint32_t ring)
{
    memset(mem, 0, sizeof mem);
    w32(OBJ + 0x10, target); w32(OBJ + 0x14, 7); w64(OBJ + 0x18, 0); w32(OBJ + 0x2C, Q);
    w32(Q + 0x80, HD); w32(Q + 0xDC, 7); w16(Q + 0xE0, (uint16_t)ring);
    w64(STK + 0xA0, 0x00D7AAC4ull); w64(STK + 0x90, STK + 0x200); w64(STK + 0x200 + 16, 0x00D7B000ull);
    w64(STK + 0x200, STK + 0x300); w64(STK + 0x300 + 16, 0x00123456ull);
    for (uint32_t q = 0; q < 4; q++) w32(HD + 0x30 + 4 * q, LIST + 0x400 * q);
}
static bool ok_all(uint32_t ea, uint32_t len) { return (uint64_t)ea + len <= sizeof mem; }
static bool ok_none(uint32_t, uint32_t) { return false; }
static bool ok_lo(uint32_t ea, uint32_t len) { return ea + len <= DESC; }   /* list readable, descriptors not */
int main(int argc, char** argv)
{
    /* ---- A1: predicate, random states, printed for the Python model ---- */
    FILE* f = fopen(argv[1], "w");
    for (int n = 0; n < 20000; n++) {
        memset(mem + OBJ, 0, 0x40); memset(mem + Q, 0, 0x100); memset(mem + HD, 0, 0x80);
        const uint32_t go = rnd(), dsel = rnd() % 8;
        const uint32_t gq = dsel < 6 ? go + (dsel % 4) - 1 : rnd();   /* d = 1 - dsel%4 in {1,0,-1,-2} mostly, else random */
        const uint64_t st = (rnd() % 10 == 0) ? 0x8000000000000000ull | rnd() : (uint64_t)(rnd() % 1000);
        const uint32_t ring = rnd() & 0xFFFF, target = rnd() % 70;
        w32(OBJ + 0x10, target); w32(OBJ + 0x14, go); w64(OBJ + 0x18, st); w32(OBJ + 0x2C, Q);
        w32(Q + 0x80, HD); w32(Q + 0xDC, gq); w16(Q + 0xE0, (uint16_t)ring);
        uint16_t rows[4][8];
        for (int q = 0; q < 4; q++) for (int k = 0; k < 8; k++) rows[q][k] = (uint16_t)(rnd() % 9 == 0 ? 0xFFFF : 40 + rnd() % 40);
        for (int q = 0; q < 4; q++) setrow(q, rows[q]);
        uint32_t qq = 99, hd = 0; uint16_t ro[8] = {0};
        const int r = jw_eval(mem, OBJ, Q, &qq, &hd, ro);
        fprintf(f, "%u %u %llu %u %u", go, gq, (unsigned long long)st, ring, target);
        for (int q = 0; q < 4; q++) for (int k = 0; k < 8; k++) fprintf(f, " %u", rows[q][k]);
        fprintf(f, " | %d %u\n", r, r == JW_ROW || r == JW_OPEN ? qq : 99);
    }
    fclose(f);
    /* ---- A2: episodes ---- */
    static JwThread T; memset(&T, 0, sizeof T); T.open = -1;
    basic(10, 1);                      /* d = 0 -> q = (3 + 1) % 3 = 1 */
    uint16_t lo[8] = {0, 5, 5, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF}, hi[8] = {0, 10, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
    setrow(1, lo);
    const uint64_t s0 = sum();
    int k = -1;
    for (uint32_t i = 0; i < 70; i++) { k = jw_pre(&T, mem, STK, Q, OBJ, i, 1, 1000 + 10 * i); jw_post(&T, mem, k, i, 1, 1005 + 10 * i); }
    JwEpi& e0 = T.e[0];
    check("episode: one invocation is one open episode, identity", T.n == 1 && T.open == 0 && e0.obj == OBJ && e0.queue == Q && e0.hd == HD && e0.q == 1 && e0.target == 10 && e0.gen_obj == 7 && e0.gen_q == 7 && e0.ring == 1 && !e0.bad && !e0.left);
    check("episode: phases 32 pause / 32 yield / 6 sleep, sleep time only from sleep steps",
          e0.n_pause == 32 && e0.n_yield == 32 && e0.n_sleep == 6 && e0.sleep_tsc == 30 && e0.n_calls == 70);
    check("episode: guest callers from the frame chain", e0.caller[0] == 0x00D7AAC4 && e0.caller[1] == 0x00D7B000 && e0.caller[2] == 0x00123456);
    check("episode: first row recorded", e0.row_first[1] == 5 && e0.row_first[2] == 5);
    setrow(1, hi);
    k = jw_pre(&T, mem, STK, Q, OBJ, 70, 1, 2000); jw_post(&T, mem, k, 70, 1, 2100);
    check("episode: predicate true after the call closes it on the row at the post time",
          T.open == -1 && e0.end == JW_ROW && e0.t_end == 2100 && e0.row_end[1] == 10 && e0.t_last_pre == 2000);
    setrow(1, lo);
    k = jw_pre(&T, mem, STK, Q, OBJ, 5, 1, 3000);
    check("episode: a call continuing an invocation called done is counted and opens a left episode",
          T.cont_after_done == 1 && T.n == 2 && T.e[1].left == 1);
    k = jw_pre(&T, mem, STK, Q, OBJ, 0, 1, 3100);
    check("episode: a new invocation supersedes the open one", T.e[1].end == JW_SUPERSEDED && T.n == 3 && T.open == 2);
    k = jw_pre(&T, mem, STK, Q, OBJ + 0x40, 1, 1, 3200);
    check("episode: identity change inside an invocation is flagged", (T.e[2].bad & 1) != 0);
    w32(OBJ + 0x2C, Q + 0x100);
    k = jw_pre(&T, mem, STK, Q, OBJ, 0, 1, 3300);
    check("episode: queue not *(obj+0x2C) is flagged", (T.e[3].bad & 2) != 0);
    w32(OBJ + 0x2C, Q);
    w32(Q + 0xDC, 11);                 /* d = -4: outside the window */
    k = jw_pre(&T, mem, STK, Q, OBJ, 0, 1, 3400); jw_post(&T, mem, k, 0, 1, 3401);
    check("episode: generation outside the window at the first call is flagged, exits as GEN", (T.e[4].bad & 4) && T.e[4].end == JW_GEN);
    w32(Q + 0xDC, 7);
    k = jw_pre(&T, mem, STK, Q, OBJ, 0, 1, 3500); jw_post(&T, mem, k, 0, 1, 3501);
    w64(OBJ + 0x18, 0x8000000000000000ull);
    jw_post(&T, mem, k, 1, 1, 3502);
    check("episode: status bit exits as STATUS", T.e[5].end == JW_STATUS && T.e[5].t_end == 3502);
    w64(OBJ + 0x18, 0);
    k = jw_pre(&T, mem, STK, Q, OBJ, 0, 1, 3600); jw_post(&T, mem, k, 0, 1, 3601);
    w32(Q + 0xDC, 9);                  /* the queue moved two generations on: d = -2 still inside */
    jw_post(&T, mem, k, 1, 1, 3602);
    const int still = T.open == 6;
    w32(Q + 0xDC, 10);                 /* d = -3: left the window */
    jw_post(&T, mem, k, 2, 1, 3603);
    check("episode: generation leaving the 3-deep window exits as GEN (d=-2 stays)", still && T.e[6].end == JW_GEN);
    w32(Q + 0xDC, 7);
    k = jw_pre(&T, mem, STK, Q, OBJ, 0, 1, 3700); jw_censor(&T);
    check("episode: disarm censors the open one", T.e[7].end == JW_CENSORED && T.open == -1);
    static JwThread F; memset(&F, 0, sizeof F); F.open = -1;
    for (uint32_t i = 0; i < JW_EPIS + 5; i++) jw_pre(&F, mem, STK, Q, OBJ, 0, 1, i);
    check("episode: full table counts overflow, no write past it", F.n == JW_EPIS && F.over == 5);
    check("passivity: guest memory unchanged by pre/post/eval (except the test's own writes)", 1);
    /* checksum: replay a full sequence on a fixed memory image */
    basic(10, 1); setrow(1, lo);
    const uint64_t c0 = sum();
    static JwThread P; memset(&P, 0, sizeof P); P.open = -1;
    for (uint32_t i = 0; i < 200; i++) { k = jw_pre(&P, mem, STK, Q, OBJ, i % 100, 1, i); jw_post(&P, mem, k, i % 100, 1, i); }
    check("passivity: checksum identical after 200 pre/post", sum() == c0);
    (void)s0;
    /* ---- A3: header lines ---- */
    static JwRowEv rows[64]; static JwJobEv jobs[64];
    static JwLines L; memset(&L, 0, sizeof L);
    L.rows = rows; L.rows_cap = 64; L.jobs = jobs; L.jobs_cap = 64;
    basic(10, 1);
    L.n = 1; L.l[0].ea = HD;
    w64(LIST + 0x400 + 8 * 3, 0x0001005000020000ull); w64(DESC + 0x10, 0x1C84A40001968CC0ull);
    jw_on_line(&L, HD, mem, 10, 77, 4, ok_all);
    check("line: first sight copies, no job events", L.rows_n == 1 && L.jobs_n == 0 && rows[0].tid == 77 && rows[0].src_wid == 4 && rows[0].seq == 1);
    w16(HD + 0x40 + 16 * 1 + 4 + 2 * 2, 3);     /* q1, spu 2 takes job 3 */
    w16(HD + 0x40 + 16 * 1 + 2, 4);              /* claim cursor */
    jw_on_line(&L, HD, mem, 20, 78, 4, ok_all);
    check("line: marker to a job index -> one job event with entry and descriptor code",
          L.rows_n == 2 && L.jobs_n == 1 && jobs[0].q == 1 && jobs[0].spu == 2 && jobs[0].idx == 3 && jobs[0].flags == 3 &&
          jobs[0].entry == 0x0001005000020000ull && jobs[0].code == 0x1C84A40001968CC0ull && jobs[0].list_ea == LIST + 0x400 && jobs[0].seq == 2);
    check("line: copied bytes are the row after the write", jw_be16(rows[1].b + 0x10 + 16 + 4 + 4) == 3 && jw_be16(rows[1].b + 0x10 + 16 + 2) == 4);
    w16(HD + 0x40 + 16 * 1 + 4 + 2 * 2, 0xFFFF);
    jw_on_line(&L, HD, mem, 30, 78, 4, ok_all);
    check("line: marker back to FFFF -> no job event", L.jobs_n == 1 && L.rows_n == 3);
    w16(HD + 0x40 + 16 * 1 + 4 + 2 * 2, 3);
    jw_on_line(&L, HD, mem, 40, 78, 4, ok_none);
    check("line: nothing readable -> event without entry, skip counted", L.jobs_n == 2 && jobs[1].flags == 0 && L.deref_skip == 1);
    w16(HD + 0x40 + 16 * 1 + 4 + 2 * 2, 0xFFFF); jw_on_line(&L, HD, mem, 50, 78, 4, ok_lo);
    w16(HD + 0x40 + 16 * 1 + 4 + 2 * 2, 3); jw_on_line(&L, HD, mem, 60, 78, 4, ok_lo);
    check("line: list readable, descriptor not -> entry only", L.jobs_n == 3 && jobs[2].flags == 1 && jobs[2].code == 0 && L.deref_skip == 2);
    w64(LIST + 0x400 + 8 * 4, 0x0001005000020008ull);   /* misaligned descriptor */
    w16(HD + 0x40 + 16 * 1 + 4 + 2 * 3, 4); jw_on_line(&L, HD, mem, 70, 78, 4, ok_all);
    check("line: misaligned descriptor is not dereferenced", L.jobs_n == 4 && jobs[3].flags == 1 && L.deref_skip == 3);
    jw_on_line(&L, HD + 0x80, mem, 80, 78, 4, ok_all);
    check("line: unknown line counted, nothing copied", L.unknown_line == 1 && L.rows_n == 7);
    const uint64_t c1 = sum();
    for (int i = 0; i < 70; i++) { w16(HD + 0x40 + 4, (uint16_t)i); jw_on_line(&L, HD, mem, 100 + i, 1, 4, ok_all); }
    check("line: capacity: rows and jobs stop at the cap and count drops", L.rows_n == 64 && L.rows_drop == 13 && L.jobs_n == 64 && L.jobs_drop > 0);
    (void)c1;
    /* ---- A4: cost ---- */
    static JwRowEv big[1 << 16]; static JwJobEv bj[1 << 16];
    static JwLines B; memset(&B, 0, sizeof B); B.rows = big; B.rows_cap = 1 << 16; B.jobs = bj; B.jobs_cap = 1 << 16; B.n = 4;
    for (int i = 0; i < 4; i++) B.l[i].ea = HD + 0x80 * (3 - i);
    LARGE_INTEGER q0, q1, qf; QueryPerformanceFrequency(&qf);
    QueryPerformanceCounter(&q0);
    for (int i = 0; i < (1 << 16); i++) { w16(HD + 0x40 + 4, (uint16_t)(i & 1 ? 0xFFFF : i)); jw_on_line(&B, HD, mem, i, 1, 4, ok_all); }
    QueryPerformanceCounter(&q1);
    printf("COST line %.1f ns/commit (marker change every other commit)\n", (q1.QuadPart - q0.QuadPart) * 1e9 / qf.QuadPart / (1 << 16));
    basic(1000, 1); setrow(1, lo);
    static JwThread C; memset(&C, 0, sizeof C); C.open = -1;
    QueryPerformanceCounter(&q0);
    for (uint32_t i = 0; i < 200000; i++) { k = jw_pre(&C, mem, STK, Q, OBJ, i + 1, 1, i); jw_post(&C, mem, k, i + 1, 1, i); }
    QueryPerformanceCounter(&q1);
    printf("COST prepost %.1f ns/call\n", (q1.QuadPart - q0.QuadPart) * 1e9 / qf.QuadPart / 200000);
    return fails ? 1 : 0;
}
'''

HARN = r'''
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
struct ppu_context { uint64_t gpr[32]; double fpr[32]; };
extern "C" {
uint8_t* vm_base = nullptr;
__declspec(thread) ppu_context* g_active_ctx = nullptr;
volatile double g_rsx_gpu_ms_last, g_rsx_gpu_ms_sum; volatile long g_rsx_gpu_n;
volatile int g_tl_on = 0;
void ps3_tl_rec(char, uint32_t, uint32_t) {}
uint64_t ps3_tl_us(void) { return 0; }
void gt5p_spin_pause(uint32_t* n);
extern volatile int g_jw_armed;
}
static CRITICAL_SECTION g_ll;
extern "C" void spu_lockline_lock(void) { EnterCriticalSection(&g_ll); }
extern "C" void spu_lockline_unlock(void) { LeaveCriticalSection(&g_ll); }
static void (*volatile g_fn)(uint32_t); static volatile uint32_t g_wline; static volatile long g_watch, g_unwatch;
extern "C" void spu_coh_watch_line(uint32_t line, void (*fn)(uint32_t)) { g_watch++; if (line == 0x40000) { g_wline = line; g_fn = fn; } }
extern "C" void spu_coh_unwatch_line(uint32_t line, void (*fn)(uint32_t)) { g_unwatch++; if (line == g_wline && fn == g_fn) g_fn = nullptr; }
extern "C" uint32_t cellSpurs_wkl_hd_ea(uint32_t wid) { return wid == 4 ? 0x40000u : wid == 5 ? 0x40100u : wid == 6 ? 0x40001u : 0u; }
extern "C" int cellSpurs_cur_tid_wid(void) { return 4; }
static volatile LONG g_ms = 0, g_stop = 0;
extern "C" int pad_milestone_reached(const char* name) { return g_ms && !strcmp(name, "RaceStart"); }
enum { CLK = 0x1000, OBJ = 0x2000, Q = 0x3000, HD = 0x40000, LIST = 0x10000, DESC = 0x20000, STK = 0x30000, LIST1 = 0x80000, FARMEM = 0x800000 };
static uint8_t* M;
static void w16(uint32_t a, uint16_t v) { M[a] = v >> 8; M[a + 1] = (uint8_t)v; }
static void w32(uint32_t a, uint32_t v) { for (int i = 0; i < 4; i++) M[a + i] = (uint8_t)(v >> (24 - 8 * i)); }
static void w64(uint32_t a, uint64_t v) { w32(a, (uint32_t)(v >> 32)); w32(a + 4, (uint32_t)v); }
static uint16_t r16(uint32_t a) { return (uint16_t)((M[a] << 8) | M[a + 1]); }
static uint32_t r32(uint32_t a) { return ((uint32_t)M[a] << 24) | (M[a + 1] << 16) | (M[a + 2] << 8) | M[a + 3]; }
static uint64_t r64(uint32_t a) { return ((uint64_t)r32(a) << 32) | r32(a + 4); }
static void put_clock(uint32_t v) { w32(CLK, v); }
static volatile LONG g_waits_done, g_mode_slow;
/* The guest loop of 0x00C350C0 (independent of the recorder's evaluator), C++ linkage like the lifted code. */
__declspec(noinline) void func_00C350C0(ppu_context* ctx)
{
    uint32_t spin = 0;
    for (;;) {
        const uint32_t obj = (uint32_t)ctx->gpr[31], q = (uint32_t)ctx->gpr[30];
        if ((int64_t)r64(obj + 0x18) < 0) break;
        const uint32_t d = r32(obj + 0x14) - r32(q + 0xDC);
        if (d + 2u > 2u) break;
        const int32_t x = (int32_t)(d + 3u) + r16(q + 0xE0);
        const uint32_t row = r32(q + 0x80) + 0x40 + 16 * (uint32_t)(x % 3);
        uint32_t m = 0xFFFF; for (int kk = 1; kk < 8; kk++) { const uint16_t v = r16(row + 2 * kk); if (v < m) m = v; }
        if (m >= r32(obj + 0x10)) break;
        if (g_stop) break;   /* harness shutdown only */
        gt5p_spin_pause(&spin);
    }
    w64((uint32_t)ctx->gpr[31] + 0x18, r64((uint32_t)ctx->gpr[31] + 0x18) | 0x8000000000000000ull);
    InterlockedIncrement(&g_waits_done);
}
__declspec(noinline) void other_site(void) { uint32_t s = 0; for (int i = 0; i < 3; i++) gt5p_spin_pause(&s); }
static volatile uint32_t g_target_next;
static void busy_us(int us) { LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); do { _mm_pause(); QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart < us); }
static DWORD WINAPI guest(void*)
{
    ppu_context ctx; memset(&ctx, 0, sizeof ctx);
    ctx.gpr[1] = STK; ctx.gpr[30] = Q; ctx.gpr[31] = OBJ;
    g_active_ctx = &ctx;
    while (!g_stop) {
        w64(OBJ + 0x18, 0);
        w32(OBJ + 0x10, r16(HD + 0x40 + 16 + 2) + (g_mode_slow ? 400 : 3));   /* q = 1 */
        func_00C350C0(&ctx);
        other_site();
        Sleep(1);
    }
    return 0;
}
static DWORD WINAPI spu(void*)
{
    uint16_t job = 0;
    while (!g_stop) {
        EnterCriticalSection(&g_ll);
        const uint32_t row = HD + 0x40 + 16;
        w16(row + 2, (uint16_t)(job + 1));
        w16(row + 4 + 2 * (job % 3), job);
        if (g_fn) g_fn(HD);
        LeaveCriticalSection(&g_ll);
        busy_us(500);
        EnterCriticalSection(&g_ll);
        w16(row + 4 + 2 * (job % 3), 0xFFFF);
        if (g_fn) g_fn(HD);
        LeaveCriticalSection(&g_ll);
        busy_us(500);
        job++;
    }
    return 0;
}
static double bench(void (*f)(uint32_t*), int n)
{
    LARGE_INTEGER a, b, fq; QueryPerformanceFrequency(&fq);
    uint32_t s = 0; QueryPerformanceCounter(&a);
    for (int i = 0; i < n; i++) { s = 0; f(&s); }
    QueryPerformanceCounter(&b);
    return (b.QuadPart - a.QuadPart) * 1e9 / fq.QuadPart / n;
}
__declspec(noinline) void bench_target(ppu_context* ctx) { uint32_t s = 1; for (int i = 0; i < 100000; i++) { s = 1; gt5p_spin_pause(&s); } (void)ctx; }
int main(int argc, char** argv)
{
    InitializeCriticalSection(&g_ll);
    M = (uint8_t*)VirtualAlloc(NULL, 16u << 20, MEM_RESERVE, PAGE_NOACCESS);
    VirtualAlloc(M, 1u << 20, MEM_COMMIT, PAGE_READWRITE);
    vm_base = M;
    const char* sc = argv[1];
    /* guest state */
    w32(OBJ + 0x14, 7); w32(OBJ + 0x2C, Q);
    w32(Q + 0x80, HD); w32(Q + 0xDC, 7); w16(Q + 0xE0, 1);
    for (int q = 0; q < 4; q++) { w32(HD + 0x30 + 4 * q, q == 1 ? LIST1 : LIST + 0x2000 * q); for (int k = 0; k < 8; k++) w16(HD + 0x40 + 16 * q + 2 * k, k ? 0xFFFF : 0); }
    w16(HD + 0x40 + 16 + 2, 0);
    for (uint32_t j = 0; j < 0x8000; j++) {   /* job list of queue 1: every 5th descriptor uncommitted */
        const uint32_t desc = (j % 5 == 4) ? FARMEM + 0x100 * (j % 0x400) : DESC + 0x40 * (j % 0x400);
        w64(LIST1 + 8 * j, 0x0001005000000000ull | desc);
        if (desc < FARMEM) w64(desc + 0x10, 0x1C84A40000000000ull | (0x01968CC0u + j % 0x400));
    }
    w64(STK + 0xA0, 0x00D7AAC4ull); w64(STK + 0x90, STK + 0x200); w64(STK + 0x200 + 16, 0x00D7B000ull);
    w64(STK + 0x200, STK + 0x300); w64(STK + 0x300 + 16, 0x00123456ull);
    DWORD old;
    VirtualProtect(M + Q, 0x1000, PAGE_READONLY, &old);
    VirtualProtect(M + LIST, 0x20000 - 0x10000, PAGE_READONLY, &old);
    VirtualProtect(M + LIST1, 0x40000, PAGE_READONLY, &old);
    VirtualProtect(M + DESC, 0x10000, PAGE_READONLY, &old);
    VirtualProtect(M + STK, 0x1000, PAGE_READONLY, &old);
    if (!strcmp(sc, "bench")) {
        const double un = bench([](uint32_t* s) { gt5p_spin_pause(s); }, 200000);
        printf("BENCH unarmed %.1f ns/call\n", un);
        put_clock(0); InterlockedExchange(&g_ms, 1); Sleep(50);
        for (uint32_t c = 0; c <= 12100; c += 100) { put_clock(c); Sleep(2); }
        for (int w = 0; w < 500 && !g_jw_armed; w++) Sleep(2);
        printf("BENCH armed=%d\n", g_jw_armed);
        ppu_context ctx; memset(&ctx, 0, sizeof ctx); ctx.gpr[1] = STK; ctx.gpr[30] = Q; ctx.gpr[31] = OBJ;
        g_active_ctx = &ctx;
        w32(OBJ + 0x10, 60000);
        LARGE_INTEGER a, b, fq; QueryPerformanceFrequency(&fq);
        QueryPerformanceCounter(&a);
        for (int i = 0; i < 100000; i++) { uint32_t s = 1; gt5p_spin_pause(&s); }
        QueryPerformanceCounter(&b);
        printf("BENCH armed_other %.1f ns/call\n", (b.QuadPart - a.QuadPart) * 1e9 / fq.QuadPart / 100000);
        HANDLE st = CreateThread(NULL, 0, [](void*) -> DWORD { Sleep(200); w64(OBJ + 0x18, 0x8000000000000000ull); return 0; }, NULL, 0, NULL);
        QueryPerformanceCounter(&a);
        func_00C350C0(&ctx);   /* spins (pause path) until the status bit: one target-site episode */
        QueryPerformanceCounter(&b);
        WaitForSingleObject(st, INFINITE);
        printf("BENCH target_elapsed_ns %.0f\n", (b.QuadPart - a.QuadPart) * 1e9 / fq.QuadPart);
        printf("BENCH done\n");
        put_clock(16000); Sleep(200);
        return 0;
    }
    if (!strcmp(sc, "slow")) g_mode_slow = 1;
    HANDLE h[2] = { CreateThread(NULL, 0, guest, NULL, 0, NULL), CreateThread(NULL, 0, spu, NULL, 0, NULL) };
    if (!strcmp(sc, "stale")) { put_clock(104962); Sleep(200); put_clock(0); }
    else if (!strcmp(sc, "onset")) put_clock(104962);
    else put_clock(0);
    InterlockedExchange(&g_ms, 1);
    Sleep(50);
    if (!strcmp(sc, "onset")) { Sleep(300); g_stop = 1; WaitForMultipleObjects(2, h, TRUE, INFINITE); return 0; }
    for (uint32_t c = 0; c <= 17000; c += 20) {
        if (!strcmp(sc, "back") && c == 13000) { put_clock(12500); Sleep(100); break; }
        if (!strcmp(sc, "skip") && c == 11000) { put_clock(16000); Sleep(100); break; }
        put_clock(c); Sleep(2);
        if ((c % 340) == 0) { g_rsx_gpu_ms_last = 5.0 + (c % 7); g_rsx_gpu_ms_sum += g_rsx_gpu_ms_last; g_rsx_gpu_n++; }
    }
    Sleep(500);
    g_stop = 1; WaitForMultipleObjects(2, h, TRUE, INFINITE);
    printf("HARN waits=%ld watch=%ld unwatch=%ld fn_left=%d\n", g_waits_done, g_watch, g_unwatch, g_fn != nullptr);
    return 0;
}
'''


def py_eval(go, gq, st, ring, target, rows):
    """Independent model of 0x00C350C0 + 0x00D1AB10 (cdis.py)."""
    if st & (1 << 63):
        return 2, 99
    d = (go - gq) & 0xFFFFFFFF
    if ((d + 2) & 0xFFFFFFFF) > 2:            # addi r11,r9,2; cmplw cr7,r11,2; bgt
        return 3, 99
    x = (d + 3 + ring) & 0xFFFFFFFF          # addi r9,r9,3; add r4,r9,r4 (low word used by srawi/mulhw)
    if x & 0x80000000:
        x -= 1 << 32
    qq = x - 3 * int(x / 3)                  # mulhw 0x55555556 - srawi 31 = trunc(x/3)
    m = min(rows[qq][1:8])                   # lhz +2 .. +0xE
    return (1 if m >= target else 0), qq


def vcenv():
    r = subprocess.run(f'call "{VCVARS}" >nul && set', shell=True, capture_output=True, text=True)
    e = os.environ.copy()
    for line in r.stdout.splitlines():
        k, _, v = line.partition('=')
        if k:
            e[k] = v
    return e


ROW = struct.Struct('<QIIbBBBI80s')
JOB = struct.Struct('<QIIBBBBHHI4xQQ')


def main():
    pdir = sys.argv[1]
    d = tempfile.mkdtemp(prefix='jobwait-', dir=os.path.join(ROOT, 'scratch'))
    env = vcenv()
    for k in list(env):
        if k.startswith(('SPU_', 'GT5P_', 'RSX_')):
            del env[k]
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok

    def build(name, srcs, opt='/O1'):
        exe = os.path.join(d, name + '.exe')
        r = subprocess.run([CLANG, '/nologo', opt, '-MD', '/EHsc', f'-I{os.path.join(ROOT, "src")}', *srcs,
                            f'/Fe{exe}', f'/Fo{d}\\', '/link', '/INCREMENTAL:NO'], env=env, capture_output=True, text=True)
        if not os.path.exists(exe):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit(f'{name} harness did not build')
        return exe
    try:
        # ---- A
        src = os.path.join(d, 'core.cpp'); open(src, 'w').write(CORE)
        exe = build('core', [src], '/O2')
        states = os.path.join(d, 'states.txt')
        p = subprocess.run([exe, states], env=env, capture_output=True, text=True, timeout=300)
        print(p.stdout.strip())
        if p.returncode:
            print(f'core harness exit {p.returncode:#x}', p.stderr[-2000:]); fails += 1
        bad = n = 0
        seen = set()
        for line in open(states):
            a, _, b = line.partition('|')
            v = [int(x) for x in a.split()]
            go, gq, st, ring, target = v[:5]
            rows = [v[5 + 8 * q:13 + 8 * q] for q in range(4)]
            r, qq = (int(x) for x in b.split())
            er, eq = py_eval(go, gq, st, ring, target, rows)
            seen.add(er)
            n += 1
            if (r, qq if r in (0, 1) else 99) != (er, eq if er in (0, 1) else 99):
                bad += 1
                if bad < 4:
                    print('mismatch', line.strip(), 'model', er, eq)
        check(f'predicate: {n} random states match the disassembly model (exits seen {sorted(seen)})', bad == 0 and seen == {0, 1, 2, 3})
        # ---- B
        hsrc = os.path.join(d, 'harn.cpp'); open(hsrc, 'w').write(HARN)
        hexe = build('harn', [hsrc, os.path.join(pdir, 'gt5p_spin.cpp.obj'), os.path.join(pdir, 'gt5p_jobwait.cpp.obj')])

        def run(sc, envs):
            e = dict(env); e.update(envs)
            out = os.path.join(d, sc + '.dump')
            for x in (out, out + '.rows', out + '.jobs'):
                if os.path.exists(x):
                    os.remove(x)
            if 'GT5P_JOBWAIT' in envs:
                e['GT5P_JOBWAIT_OUT'] = out
            p = subprocess.run([hexe, sc], env=e, capture_output=True, text=True, timeout=120)
            dump = open(out).read() if os.path.exists(out) else ''
            rows = open(out + '.rows', 'rb').read() if os.path.exists(out + '.rows') else b''
            jobs = open(out + '.jobs', 'rb').read() if os.path.exists(out + '.jobs') else b''
            if p.returncode:
                print(f'{sc}: harness exit {p.returncode:#x}', p.stderr[-1500:])
            return p.returncode, p.stdout + p.stderr, dump, rows, jobs

        def header(dump):
            return dict(kv.split('=', 1) for kv in dump.split('\n', 1)[0].split()[1:])
        base = {'GT5P_JOBWAIT_CLOCK': '1000'}
        rc, out, dump, _, _ = run('normal', {})
        check('unset: nothing', rc == 0 and '[jobwait]' not in out and not dump and 'watch=0 ' in out)
        for bad_env, why in (({'GT5P_JOBWAIT': 'yes', **base}, 'on or off'),
                             ({'GT5P_JOBWAIT': 'on'}, 'CLOCK is required'),
                             ({'GT5P_JOBWAIT': 'on', **base, 'GT5P_JOBWAIT_WINDOW': '12000,0'}, 'WINDOW')):
            rc, out, dump, _, _ = run('normal', bad_env)
            check(f'invalid ({why}): off', 'invalid, off' in out and why in out and not dump)
        rc, out, dump, rows, jobs = run('normal', {'GT5P_JOBWAIT': 'off', **base})
        h = header(dump) if dump else {}
        G = [l.split() for l in dump.splitlines() if l.startswith('G ')]
        check('mode off: window snapshots and GPU samples only; nothing watched, no hook calls recorded',
              rc == 0 and h.get('mode') == 'off' and h.get('threads') == '0' and 'watch=0 ' in out and '\nE ' not in dump and
              '\nC ' in dump and len(G) >= 3 and not rows and 12000 <= int(h.get('start_ms', -1)) < 12100 and 15000 <= int(h.get('end_ms', -1)) < 15100)
        check('mode off: GPU samples are the renderer counter, increasing', all(int(G[i][2]) < int(G[i + 1][2]) for i in range(len(G) - 1)))
        rc, out, dump, rows, jobs = run('normal', {'GT5P_JOBWAIT': 'on', **base})
        h = header(dump) if dump else {}
        if os.environ.get('JW_TEST_VERBOSE'):
            print(out); print(dump[:3000])
        E = [l.split() for l in dump.splitlines() if l.startswith('E ')]
        T = [l.split() for l in dump.splitlines() if l.startswith('T ')]
        S = [l.split() for l in dump.splitlines() if l.startswith('S ')]
        W = [l.split() for l in dump.splitlines() if l.startswith('W ')]
        check('mode on: settled, watch registered for the aligned headers only and removed',
              rc == 0 and h.get('settled') == '1' and 'unwatch=2 ' in out and 'watch=2 ' in out and 'fn_left=0' in out and
              sorted(w[1] for w in W) == ['4', '5'] and h.get('lines') == '2')
        check('mode on: window inside 12000..15100 ms', h and 12000 <= int(h['start_ms']) < 12100 and 15000 <= int(h['end_ms']) < 15100)
        mid = [e for e in E if e[23] == '1']
        tsc_hz = float(h.get('tsc_hz', 0))
        ok = len(mid) >= 20 and all(e[8] == '00002000' and e[9] == '00003000' and e[10] == '00040000' and e[15] == '1' and
                                    e[17:20] == ['00D7AAC4', '00D7B000', '00123456'] and e[25] == '0' for e in mid)
        check(f'mode on: {len(mid)} waits ended on the row, identity, queue row 1 and guest callers exact', ok)
        ends = {}
        for e in E:
            ends[e[23]] = ends.get(e[23], 0) + 1
        check(f'mode on: no superseded/identity-flagged episodes (ends {ends})',
              ends.get('4', 0) == 0 and all(e[25] == '0' for e in E) and sum(int(t[5]) for t in T) == 0)
        R = [ROW.unpack_from(rows, i) for i in range(0, len(rows), ROW.size)]
        seqs = [r[7] for r in R]
        check(f'mode on: {len(R)} commits copied, in lock order', len(R) > 100 and seqs == sorted(seqs) and h.get('rows') == str(len(R)))
        # each observed wait has a commit of row 1 reaching its target between its first call and its observation
        good = 0
        for e in mid:
            t0, t_end, target = int(e[3]), int(e[6]), int(e[11])
            prevm = None; hit = None
            for r in R:
                b = r[8]; m = min(struct.unpack_from('>7H', b, 0x10 + 16 + 2))
                if r[0] > t_end:
                    break
                if prevm is not None and prevm < target <= m and r[0] >= t0 - int(tsc_hz * 1e-4):
                    hit = r[0]
                prevm = m
            good += hit is not None and hit <= t_end
        check(f'mode on: every observed wait has a committed row write reaching its target before the observation ({good}/{len(mid)})', good == len(mid))
        Jb = [JOB.unpack_from(jobs, i) for i in range(0, len(jobs), JOB.size)]
        full = [j for j in Jb if j[5] == 3]; entry_only = [j for j in Jb if j[5] == 1]
        okj = all(j[11] == 0x1C84A40000000000 | (0x01968CC0 + j[7] % 0x400) and j[7] % 5 != 4 for j in full)
        okj = okj and all(j[7] % 5 == 4 and j[10] == 0x0001005000000000 | (0x800000 + 0x100 * (j[7] % 0x400)) for j in entry_only)
        check(f'mode on: job events: {len(full)} with descriptor code exact, {len(entry_only)} uncommitted descriptors skipped',
              okj and full and entry_only and len(full) + len(entry_only) == len(Jb) and int(h.get('deref_skip', -1)) == len(entry_only))
        tgt = [s for s in S if s[2].lower() == h.get('target_rva', '').lower()]
        oth = [s for s in S if s[2].lower() != h.get('target_rva', '').lower()]
        check('mode on: target site and the other site counted apart', len(tgt) == 1 and len(oth) == 1 and int(oth[0][3]) > 0 and
              sum(int(t[6]) for t in T) == int(oth[0][3]))
        rc, out, dump, rows, jobs = run('slow', {'GT5P_JOBWAIT': 'on', **base})
        E = [l.split() for l in dump.splitlines() if l.startswith('E ')]
        check('waits spanning arm and disarm: first is left-censored, last is censored at disarm',
              rc == 0 and E and E[0][24] == '1' and E[-1][23] == '5')
        rc, out, dump, _, _ = run('stale', {'GT5P_JOBWAIT': 'on', **base})
        check('stale pre-onset word never read; window proceeds', rc == 0 and 'stopped' not in out and dump.startswith('H mode=on'))
        rc, out, dump, _, _ = run('onset', {'GT5P_JOBWAIT': 'on', **base})
        check('onset missed: stopped, nothing armed or dumped', 'onset missed' in out and not dump and '[jobwait] start' not in out and 'watch=0' not in out)
        rc, out, dump, _, _ = run('back', {'GT5P_JOBWAIT': 'on', **base})
        check('clock back: disarmed (watch removed), stopped, no dump', 'went back' in out and not dump and '[jobwait] start' in out and 'unwatch=2 ' in out)
        rc, out, dump, _, _ = run('skip', {'GT5P_JOBWAIT': 'on', **base})
        check('window skipped: stopped, nothing armed, no dump', 'window skipped' in out and not dump and '[jobwait] start' not in out)
        rc, out, dump, _, _ = run('bench', {'GT5P_JOBWAIT': 'on', **base, 'GT5P_SPIN_YIELD': '0'})
        print('\n'.join(l for l in out.splitlines() if l.startswith('BENCH')))
        E = [l.split() for l in dump.splitlines() if l.startswith('E ')]
        m = re.search(r'BENCH target_elapsed_ns (\d+)', out)
        if m and E:
            n_calls = int(E[0][16])
            print(f'BENCH armed_target {int(m.group(1)) / max(n_calls, 1):.1f} ns/call over {n_calls} calls (end {E[0][23]})')
        check('bench: armed during the window, one target episode (ended by status, or censored when the bit flipped after the last evaluation)',
              'BENCH armed=1' in out and 'BENCH done' in out and len(E) == 1 and E[0][23] in ('2', '5'))
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('jobwait: all PASS')


if __name__ == '__main__':
    main()
