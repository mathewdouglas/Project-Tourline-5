/* Completion wake for one guest job-list wait (prototype; default off; private builds only, not in CMakeLists).
 * Protocol: src/gt5p_cwake_core.h. Wiring: src/gt5p_spin.cpp built with -DGT5P_CWAKE_BUILD calls
 * gt5p_cwake_sleep in the timer phase only; returning 0 runs the original timer step unchanged.
 *
 * GT5P_CWAKE=1 enables it (unset, empty or 0: off, the original step always).
 * Scope, all required, else the original step (counted by reason):
 *   GT5P_CWAKE_THREAD=<guest thread name>  the waiting thread's name in the runtime's thread table (e.g. 9qstY);
 *   GT5P_CWAKE_CALLER=<hex guest LR>       the wait function's caller (guest address of this executable);
 *   GT5P_CWAKE_WID=<n>                     the SPURS workload whose job-list header the wait must name; the header
 *                                          is read from this process's registration (cellSpurs_wkl_hd_ea), never a
 *                                          constant, and re-checked against the guest queue on every step;
 *   the spin call must come from the lifted loop func_00C350C0 (.pdata begin of the return address).
 * One waiter thread only: the first thread matching all of it binds the slot; a second matching thread makes the
 * scope ambiguous and everything falls back for the rest of the process. The commit watch is registered once, on
 * the bound header line, under the lock-line lock (spu_coh_watch_line, the runtime's existing mechanism; existing
 * watches are untouched). GT5P_CWAKE_LOG_S=<s> (default 10, 0 none): counters to stderr from the waiting thread,
 * never from the watch. */
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt5p_cwake_core.h"
#include "vm.h"
#include "sys_ppu_thread.h"

extern "C" uint32_t cellSpurs_wkl_hd_ea(uint32_t wid);
extern "C" void spu_lockline_lock(void);
extern "C" void spu_lockline_unlock(void);
extern "C" void spu_coh_watch_line(uint32_t line, void (*fn)(uint32_t));
extern "C" __declspec(thread) ppu_context* g_active_ctx;
void func_00C350C0(ppu_context* ctx);   /* the lifted loop (generated code, C++ linkage) */

extern "C" volatile int g_cw_on = 0;

namespace {
CwSlot s_slot;
volatile LONG s_state;          /* 0 unbound, 1 bound, 2 ambiguous or failed: fall back for good */
volatile DWORD s_owner;
uint32_t s_wid, s_caller, s_line;
char s_thread[64];
uint64_t s_target_begin;
int s_log_s = 10;
enum { R_SITE, R_CALLER, R_THREAD, R_WID, R_LINE, R_STATE, R_NOCTX, R_CORE, R_N };
const char* const s_rn[R_N] = { "site", "caller", "thread", "wid", "line", "scope", "ctx", "core" };
/* Waiter-side counters: written only by the bound thread (fallback reasons by any thread: approximate). */
uint64_t s_res[5], s_fb[R_N], s_spurious;
thread_local int t_name_ok = -1;
thread_local void* t_last_ret; thread_local uint64_t t_last_begin;
volatile ULONGLONG s_last_log;

uint64_t func_begin(void* ret)
{
    if (ret == t_last_ret) return t_last_begin;
    DWORD64 base = 0;
    PRUNTIME_FUNCTION f = RtlLookupFunctionEntry((DWORD64)ret, &base, nullptr);
    t_last_ret = ret; t_last_begin = f ? base + f->BeginAddress : 0;
    return t_last_begin;
}

bool thread_named(void)
{
    if (t_name_ok >= 0) return t_name_ok != 0;
    const DWORD me = GetCurrentThreadId();
    t_name_ok = 0;
    for (int i = 0; i < PPU_THREAD_MAX; i++)
        if (g_ppu_threads[i].state != PPU_THREAD_STATE_FREE && g_ppu_threads[i].host_tid == me) {
            char n[64]; memcpy(n, g_ppu_threads[i].name, sizeof n); n[63] = 0;
            t_name_ok = !strcmp(n, s_thread);
            break;
        }
    return t_name_ok != 0;
}

void watch(uint32_t line)   /* under the lock-line lock, from the runtime's notify */
{
    if (vm_base) cw_watch(&s_slot, line, vm_base);
}

void log_counters(bool force)
{
    if (!s_log_s) return;
    const ULONGLONG now = GetTickCount64(), last = s_last_log;
    if (!force && now - last < (ULONGLONG)s_log_s * 1000) return;
    if ((ULONGLONG)InterlockedCompareExchange64((volatile LONG64*)&s_last_log, (LONG64)now, (LONG64)last) != last) return;   /* one printer */
    fprintf(stderr, "[cwake] state=%ld line=%08X steps: done-before-wait %llu event %llu timer %llu timer-after-fail %llu "
                    "spurious %llu | watch calls %llu signals %llu below %llu unarmed %llu other-line %llu | fallback",
            s_state, s_line, s_res[CW_DONE_BEFORE_WAIT], s_res[CW_EVENT], s_res[CW_TIMER], s_res[CW_TIMER_AFTER_FAIL],
            s_spurious, s_slot.cb_calls, s_slot.cb_signal, s_slot.cb_below, s_slot.cb_unarmed, s_slot.cb_other_line);
    for (int i = 0; i < R_N; i++) fprintf(stderr, " %s=%llu", s_rn[i], s_fb[i]);
    fprintf(stderr, "\n");
    fflush(stderr);
}
}   // namespace

static int sleep_impl(HANDLE timer, LONGLONG step_100ns, void* ret);

/* From gt5p_spin_pause's timer phase. 1: the step was taken here; 0: run the original step (nothing blocked). */
extern "C" int gt5p_cwake_sleep(HANDLE timer, LONGLONG step_100ns, void* ret)
{
    if (!g_cw_on) return 0;
    const int r = sleep_impl(timer, step_100ns, ret);
    log_counters(false);   /* from the waiting thread, outside every lock; at most once per GT5P_CWAKE_LOG_S */
    return r;
}

static int sleep_impl(HANDLE timer, LONGLONG step_100ns, void* ret)
{
    if (s_state == 2) { s_fb[R_STATE]++; return 0; }
    if (func_begin(ret) != s_target_begin) { s_fb[R_SITE]++; return 0; }
    const uint64_t* g = (const uint64_t*)g_active_ctx;   /* ppu_context: gpr[32] first */
    if (!g || !vm_base) { s_fb[R_NOCTX]++; return 0; }
    const uint32_t r1 = (uint32_t)g[1], queue = (uint32_t)g[30], obj = (uint32_t)g[31];
    if ((uint32_t)jw_be64(vm_base + r1 + 0xA0) != s_caller) { s_fb[R_CALLER]++; return 0; }
    if (!thread_named()) { s_fb[R_THREAD]++; return 0; }
    const uint32_t hd = cellSpurs_wkl_hd_ea(s_wid);
    if (hd < 0x10000u || hd >= 0xC0000000u || (hd & 127u) || jw_be32(vm_base + queue + 0x80) != hd) { s_fb[R_WID]++; return 0; }
    const DWORD me = GetCurrentThreadId();
    if (s_state == 0) {
        if (InterlockedCompareExchange((volatile LONG*)&s_owner, (LONG)me, 0) == 0) {
            if (!cw_init(&s_slot)) { s_state = 2; s_fb[R_STATE]++; return 0; }
            s_line = hd;
            s_slot.line = hd;
            spu_lockline_lock();
            spu_coh_watch_line(hd, watch);
            spu_lockline_unlock();
            fprintf(stderr, "[cwake] bound: thread '%s' host %lu caller %08X wid %u header %08X\n", s_thread, me, s_caller, s_wid, hd);
            MemoryBarrier();
            s_state = 1;
        } else { s_fb[R_STATE]++; return 0; }    /* another thread is binding */
    }
    if (s_owner != me) { s_state = 2; s_fb[R_STATE]++; return 0; }   /* a second matching thread: ambiguous */
    if (hd != s_line) { s_fb[R_LINE]++; return 0; }                   /* registration moved: not watched */
    const int r = cw_wait(&s_slot, vm_base, obj, queue, s_line, timer, step_100ns, nullptr);
    if (r == CW_FALLBACK) { s_fb[R_CORE]++; return 0; }
    s_res[r]++;
    if (r == CW_EVENT) {   /* spurious: woken but the row has not reached the target (stale signal) */
        uint32_t q = 0, h2 = 0; uint16_t row[8];
        if (jw_eval(vm_base, obj, queue, &q, &h2, row) == JW_OPEN) s_spurious++;
    }
    return 1;
}

namespace {
struct Start {
    Start()
    {
        const char* m = getenv("GT5P_CWAKE");
        if (!m || !*m || !strcmp(m, "0")) return;
        if (strcmp(m, "1")) { fprintf(stderr, "[cwake] invalid, off: GT5P_CWAKE must be 0 or 1\n"); return; }
        const char* t = getenv("GT5P_CWAKE_THREAD"); const char* c = getenv("GT5P_CWAKE_CALLER");
        const char* w = getenv("GT5P_CWAKE_WID");
        char* e1 = nullptr; char* e2 = nullptr;
        if (!t || !*t || strlen(t) >= sizeof s_thread || !c || !*c || !w || !*w) {
            fprintf(stderr, "[cwake] invalid, off: GT5P_CWAKE_THREAD, _CALLER and _WID are required\n"); return;
        }
        const unsigned long cv = strtoul(c, &e1, 16), wv = strtoul(w, &e2, 10);
        if (*e1 || !cv || (cv & 3) || *e2 || wv >= 32) { fprintf(stderr, "[cwake] invalid, off: bad _CALLER or _WID\n"); return; }
        strcpy(s_thread, t); s_caller = (uint32_t)cv; s_wid = (uint32_t)wv;
        if (const char* l = getenv("GT5P_CWAKE_LOG_S")) s_log_s = atoi(l);
        s_target_begin = func_begin((void*)&func_00C350C0);
        if (s_target_begin != (uint64_t)(uintptr_t)&func_00C350C0) {
            fprintf(stderr, "[cwake] invalid, off: func_00C350C0 is not a .pdata function start\n"); return;
        }
        g_cw_on = 1;
        fprintf(stderr, "[cwake] on: thread '%s' caller %08X wid %u\n", s_thread, s_caller, s_wid);
    }
} g_start;
}
