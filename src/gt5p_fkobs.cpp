/* Fragment-constant patch observer (diagnostic; default off; private builds only, never in CMakeLists).
 * Hooks for the patched runtime copies from scripts/diag/fkobs_rt_patch.py (-DGT5P_FKOBS_RT): the NV308A inline
 * write in cellGcmSys.c's gcm_2d_method and the fragment-constant read in rsx_d3d12_backend.c's vp_record_cb.
 * Counters and their meaning: src/gt5p_fkobs_core.h. Switched on with GT5P_FKOBS=1; unset, each hook is one load and
 * a return. No clock reads, no allocation, no lock, no OS call on the walker beyond GetCurrentThreadId (a TEB read).
 * A dump thread prints cumulative counters every GT5P_FKOBS_MS (default 1000) with UTC:
 *   "[fkobs] unix_ms <t> <name> <n> ..."; a dump that does not fit is refused whole ("[fkobs-error] ...").
 * No guest addresses or values are printed. */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt5p_fkobs_core.h"

extern "C" volatile int g_fk_on = 0;
extern "C" uint8_t* vm_base;
static FkObs s_o;
static DWORD s_tid;

static inline bool fk_thread_ok()
{
    const DWORD t = GetCurrentThreadId();
    if (!s_tid) s_tid = t;
    if (t != s_tid) { s_o.x_thread++; return false; }
    return true;
}

extern "C" void gt5p_fk_inline(uint32_t base, uint32_t at, uint32_t data, uint32_t idx, int local)
{
    if (!g_fk_on || !fk_thread_ok()) return;
    uint32_t mem; memcpy(&mem, vm_base + at, 4);     /* the address the next statement stores to */
    fk_inline(&s_o, base, at, data, _byteswap_ulong(mem), idx, local);
}
extern "C" void gt5p_fk_draw(uint32_t ea, const uint8_t* ucode, uint32_t max)
{
    if (!g_fk_on || !fk_thread_ok()) return;
    fk_draw(&s_o, ea, ucode, max);
}

namespace {
char s_buf[1 << 14];
bool s_bad;
int put(int o, const char* f, ...)
{
    if (s_bad) return o;
    if (o < 0 || (size_t)o >= sizeof s_buf - 1) { s_bad = true; return 0; }
    const size_t room = sizeof s_buf - (size_t)o - 1;
    va_list a; va_start(a, f);
    const int n = vsnprintf(s_buf + o, room, f, a);
    va_end(a);
    if (n < 0 || (size_t)n >= room) { s_bad = true; return o; }
    return o + n;
}
DWORD WINAPI dumper(void*)
{
    const char* e = getenv("GT5P_FKOBS_MS");
    const DWORD ms = e && atoi(e) >= 100 ? (DWORD)atoi(e) : 1000;
    for (;;) {
        Sleep(ms);
        FILETIME ft; GetSystemTimePreciseAsFileTime(&ft);
        const double unix_ms = (((uint64_t)ft.dwHighDateTime << 32 | ft.dwLowDateTime) - 116444736000000000ull) / 1e4;
        const volatile FkObs* h = &s_o;
        s_bad = false;
        int o = put(0, "[fkobs] unix_ms %.3f", unix_ms);
#define FK_PUT(n) o = put(o, " " #n " %llu", (unsigned long long)h->n);
        FK_COUNTERS(FK_PUT)
#undef FK_PUT
        s_o.epoch++;                               /* next interval */
        if (s_bad) { fputs("[fkobs-error] output truncated or formatting failed\n", stderr); fflush(stderr); continue; }
        s_buf[o++] = '\n';
        fwrite(s_buf, 1, (size_t)o, stderr); fflush(stderr);
    }
}
struct Start {
    Start()
    {
        const char* m = getenv("GT5P_FKOBS");
        if (!m || !*m || !strcmp(m, "0")) return;
        if (strcmp(m, "1")) { fprintf(stderr, "[fkobs] invalid, off: GT5P_FKOBS must be 0 or 1\n"); return; }
        s_o.epoch = 1;
        g_fk_on = 1;
        fprintf(stderr, "[fkobs] on\n");
        HANDLE h = CreateThread(nullptr, 0, dumper, nullptr, 0, nullptr);
        if (h) { SetThreadDescription(h, L"fkobs-dump"); CloseHandle(h); }
    }
} g_start;
}
