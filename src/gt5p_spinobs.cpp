/* Spin-wait observer (diagnostic; default off; private builds only, never in CMakeLists).
 *
 * Question it answers: which guest thread waits in which SPU job-list wait loop, from which guest caller, on which
 * SPURS workload's job list, and how far each wait gets through the spin helper's tiers (pause, yield, timer).
 * Built only by scripts/diag/spinobs_build.py, which compiles src/gt5p_spin.cpp with -DGT5P_SPINOBS_BUILD and a
 * private copy of the lifted chunk that holds func_00C3503C / func_00C3508C with three marked hooks
 * (scripts/diag/spinobs_patch.py). Switched on with GT5P_SPINOBS=1 (unset, empty or 0: every hook returns at once).
 *
 * Hooks, all read-only on guest memory (no guest write, no allocation, no logging, no OS calls on the hot path):
 *   gt5p_spinobs_pause   every gt5p_spin_pause call (all spin-patched loops): site = the lifted function that called
 *                        the helper (.pdata begin of its return address); for func_00C350C0 also the wait's guest
 *                        caller (saved LR at r1+0xA0 of func_00C3503C's frame) and the job-list header *(r30+0x80);
 *   gt5p_spinobs_entry   first statement of func_00C3503C (the wait entry): guest caller = LR at entry, and the path
 *                        the entry takes, computed from the same reads: status *(obj+0x18) < 0 or queue *(obj+0x2C)
 *                        == 0 -> exits; bit 34 of *(queue+0xE0) clear -> C350C4 then the spin-patched C350C0; set ->
 *                        C3508C (lock call C450C0, then its own copy of the loop whose back edge is NOT spin-patched);
 *   gt5p_spinobs_busy_*  func_00C3508C entry and exit label: iterations of that unpatched loop and TSC ticks.
 * Identity: host thread id plus the guest thread name found for it in the runtime's g_ppu_threads at first sight;
 * the header is mapped to a workload id by cellSpurs_wkl_hd_ea (this process's registrations) at first sight.
 *
 * Output: a separate host thread (started only when on) prints every GT5P_SPINOBS_MS (default 1000) the rows that
 * changed, cumulative, with the UTC time: "[spinobs] snap ..." and "[spinobs] row ..." on stderr.
 * scripts/diag/spinobs_read.py differences two snapshots. Counters of other threads are read without a lock:
 * each value is exact at some instant, a row is not a consistent cut. */
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt5p_spinobs_core.h"
#include "ppu_context.h"
#include "vm.h"
#include "sys_ppu_thread.h"

extern "C" uint32_t cellSpurs_wkl_hd_ea(uint32_t wid);
extern "C" __declspec(thread) ppu_context* g_active_ctx;
void func_00C350C0(ppu_context* ctx);   /* the spin-patched loop (generated code, C++ linkage) */

extern "C" volatile int g_so_on = 0;
static int s_yield_on = 1;
static SoTable s_t;
static uint64_t s_loop_begin;           /* .pdata begin of func_00C350C0 */
static thread_local SoCache t_cache;
static thread_local void* t_last_ret; static thread_local uint64_t t_last_begin;
static thread_local SoRow* t_busy; static thread_local uint64_t t_busy_tsc;

static inline uint32_t be32(uint32_t ea) { const uint8_t* p = vm_base + ea; return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static inline uint64_t be64(uint32_t ea) { return ((uint64_t)be32(ea) << 32) | be32(ea + 4); }
static inline bool ea_ok(uint32_t ea) { return ea >= 0x10000u && ea < 0xC0000000u; }

static uint64_t func_begin(void* ret)
{
    if (ret == t_last_ret) return t_last_begin;
    DWORD64 base = 0;
    PRUNTIME_FUNCTION f = RtlLookupFunctionEntry((DWORD64)ret, &base, nullptr);
    t_last_ret = ret; t_last_begin = f ? base + f->BeginAddress : 0;
    return t_last_begin;
}

static void fill(SoRow* r)   /* once per row, under the table lock */
{
    for (uint32_t w = 0; r->k.hd && w < 16; w++)
        if (cellSpurs_wkl_hd_ea(w) == r->k.hd) { r->wid = (int32_t)w; break; }
    for (int i = 0; i < PPU_THREAD_MAX; i++)
        if (g_ppu_threads[i].state != PPU_THREAD_STATE_FREE && g_ppu_threads[i].host_tid == r->k.tid) {
            memcpy(r->name, g_ppu_threads[i].name, sizeof r->name - 1); r->name[sizeof r->name - 1] = 0;
            for (char* c = r->name; *c; c++) if (*c <= ' ') *c = '_';
            break;
        }
}

static SoRow* row(uint8_t kind, uint8_t path, uint64_t site, uint32_t caller, uint32_t hd)
{
    SoKey k; memset(&k, 0, sizeof k);
    k.tid = GetCurrentThreadId(); k.kind = kind; k.path = path; k.site = site; k.caller = caller; k.hd = hd;
    return so_row(&s_t, &t_cache, k, fill);
}

extern "C" void gt5p_spinobs_pause(void* ret, uint32_t i)
{
    if (!g_so_on) return;
    const uint64_t site = func_begin(ret);
    uint32_t caller = 0, hd = 0;
    if (site == s_loop_begin && vm_base) {
        const ppu_context* c = g_active_ctx;
        if (c) {
            const uint32_t r1 = (uint32_t)c->gpr[1], q = (uint32_t)c->gpr[30];
            if (ea_ok(r1)) caller = (uint32_t)be64(r1 + 0xA0);
            if (ea_ok(q)) hd = be32(q + 0x80);
        }
    }
    if (SoRow* r = row(SO_PAUSE, 0, site, caller, hd)) so_count_pause(r, i, s_yield_on != 0);
}

extern "C" void gt5p_spinobs_entry(ppu_context* ctx)
{
    if (!g_so_on || !vm_base) return;
    const uint32_t obj = (uint32_t)ctx->gpr[3], caller = (uint32_t)ctx->lr;
    uint8_t path = 0; uint32_t hd = 0;
    if (ea_ok(obj) && (int64_t)be64(obj + 0x18) >= 0) {
        const uint32_t q = be32(obj + 0x2C);
        if (q && ea_ok(q)) {
            const uint64_t f = be64(q + 0xE0);
            path = ((f >> 34) & 1) ? 2 : 1;   /* rldicl r0,r3,30,63 at 0x00C35078 */
            hd = be32(q + 0x80);
        }
    }
    if (SoRow* r = row(SO_ENTRY, path, 0, caller, hd)) r->c[0]++;
}

extern "C" void gt5p_spinobs_busy_begin(ppu_context* ctx)
{
    t_busy = nullptr;
    if (!g_so_on || !vm_base) return;
    const uint32_t r1 = (uint32_t)ctx->gpr[1], q = (uint32_t)ctx->gpr[30];
    const uint32_t caller = ea_ok(r1) ? (uint32_t)be64(r1 + 0xA0) : 0, hd = ea_ok(q) ? be32(q + 0x80) : 0;
    if (SoRow* r = row(SO_BUSY, 2, 0, caller, hd)) { r->c[0]++; t_busy = r; t_busy_tsc = __rdtsc(); }
}

extern "C" void gt5p_spinobs_busy_end(uint32_t iterations)
{
    SoRow* r = t_busy;
    if (!r) return;
    t_busy = nullptr;
    so_count_busy_end(r, iterations, __rdtsc() - t_busy_tsc);
}

namespace {
uint64_t s_prev[SO_ROWS][SO_C];
char s_buf[1 << 20];

DWORD WINAPI dumper(void*)
{
    const char* e = getenv("GT5P_SPINOBS_MS");
    const DWORD ms = e && atoi(e) >= 100 ? (DWORD)atoi(e) : 1000;
    const uint64_t base = (uint64_t)GetModuleHandleW(nullptr);
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    for (unsigned seq = 0;; seq++) {
        Sleep(ms);
        FILETIME ft; GetSystemTimePreciseAsFileTime(&ft);
        const double unix_ms = (((uint64_t)ft.dwHighDateTime << 32 | ft.dwLowDateTime) - 116444736000000000ull) / 1e4;
        const LONG n = s_t.n;
        size_t o = (size_t)snprintf(s_buf, sizeof s_buf, "[spinobs] snap %u unix_ms %.3f rows %ld overflow %ld tsc %llu\n",
                                    seq, unix_ms, n, s_t.overflow, (unsigned long long)__rdtsc());
        for (LONG i = 0; i < n && o + 512 < sizeof s_buf; i++) {
            const SoRow& r = s_t.row[i];
            uint64_t c[SO_C]; bool changed = false;
            for (int j = 0; j < SO_C; j++) { c[j] = so_load(&r.c[j]); changed |= c[j] != s_prev[i][j]; }
            if (!changed && seq) continue;
            memcpy(s_prev[i], c, sizeof c);
            o += (size_t)snprintf(s_buf + o, sizeof s_buf - o,
                "[spinobs] row %ld kind %u tid %lu name %s site %llX caller %08X hd %08X wid %d path %u c",
                i, r.k.kind, (unsigned long)r.k.tid, r.name[0] ? r.name : "-",
                (unsigned long long)(r.k.site ? r.k.site - base : 0), r.k.caller, r.k.hd, r.wid, r.k.path);
            for (int j = 0; j < SO_C; j++) o += (size_t)snprintf(s_buf + o, sizeof s_buf - o, " %llu", (unsigned long long)c[j]);
            s_buf[o++] = '\n';
        }
        fwrite(s_buf, 1, o, stderr); fflush(stderr);
    }
}

struct Start {
    Start()
    {
        const char* m = getenv("GT5P_SPINOBS");
        if (!m || !*m || !strcmp(m, "0")) return;
        if (strcmp(m, "1")) { fprintf(stderr, "[spinobs] invalid, off: GT5P_SPINOBS must be 0 or 1\n"); return; }
        const char* y = getenv("GT5P_SPIN_YIELD");
        s_yield_on = !(y && *y == '0');
        s_loop_begin = func_begin((void*)&func_00C350C0);
        t_last_ret = nullptr;
        if (s_loop_begin != (uint64_t)(uintptr_t)&func_00C350C0) {
            fprintf(stderr, "[spinobs] invalid, off: func_00C350C0 is not a .pdata function start\n"); return;
        }
        LARGE_INTEGER f; QueryPerformanceFrequency(&f);
        fprintf(stderr, "[spinobs] on: module base %llX func_00C350C0 rva %llX yield %d qpc_hz %lld\n",
                (unsigned long long)(uint64_t)GetModuleHandleW(nullptr),
                (unsigned long long)(s_loop_begin - (uint64_t)GetModuleHandleW(nullptr)), s_yield_on, (long long)f.QuadPart);
        g_so_on = 1;
        HANDLE h = CreateThread(nullptr, 0, dumper, nullptr, 0, nullptr);
        if (h) { SetThreadDescription(h, L"spinobs-dump"); CloseHandle(h); }
    }
} g_start;
}
