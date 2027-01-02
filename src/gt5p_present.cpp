/* Present / vblank ticker.
 *
 * Nothing in a port's own main() advances the display. The game requests a flip
 * (`_cellGcmSetFlipCommand`), then polls `cellGcmGetFlipStatus` until it clears
 * -- and `cellGcmTickFlip` is what clears it. Without a thread calling it, a
 * title that flips waits forever, and nothing ever drains the RSX FIFO, so no
 * command the guest wrote is ever executed.
 *
 * ps3recomp's own harness (runtime/ppu/tests/boot_main.cpp) runs a thread like
 * this; a port with its own main() needs its own.
 *
 * Ticks are driven off real elapsed time rather than off how long present()
 * takes: on a hidden or occluded window DXGI throttles Present hard, and pacing
 * the guest's frame counter behind it drops the whole boot to a few frames a
 * second.
 *
 * ponytail: the harness cadence, unchanged (16 ms ticks, drain again at the
 * outer 4 ms cadence). Measure before retuning -- the drain interval is
 * load-bearing for titles that fence every render pass.
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
#include <tlhelp32.h>
#include <io.h>          /* _dup2: the stall dump's log file */
#include <fcntl.h>
#include <sys/stat.h>

#include "ppu_context.h"
#include "sys_ppu_thread.h"
#include "vm.h"
#include "ps3emu/thread_name.h"
#include "gt5p_settings.h"
#include "gt5p_achievements.h"
#include "gt5p_debug_export.h"
#include "pt5_resources.h"
#include "pt5_restart.h"
#include "gt5p_build_info.h"
#include "gt5p_vr.h"
#include "ps3emu/timeline.h"

#ifndef GT5P_DEFAULT_WINDOW_TITLE
#define GT5P_DEFAULT_WINDOW_TITLE "Gran Turismo 5 Prologue (ps3recomp)"
#endif

/* Apply the executable's branding after the backend has created its window.
 * Keep this in the port so a shared runtime never needs project-specific art.
 * GT5P_WINDOW_ICON=0 retains the backend's default window icon. */
static BOOL CALLBACK apply_project_icon(HWND window, LPARAM)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    wchar_t cls[64] = {};
    GetClassNameW(window, cls, 64);
    if (wcscmp(cls, L"ps3recomp_d3d12")) return TRUE;
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    const int kinds[] = { ICON_BIG, ICON_SMALL };
    for (int kind : kinds) {
        const bool is_small = kind == ICON_SMALL;
        const HICON icon = (HICON)LoadImageW(instance, MAKEINTRESOURCEW(IDI_PT5), IMAGE_ICON,
            GetSystemMetrics(is_small ? SM_CXSMICON : SM_CXICON),
            GetSystemMetrics(is_small ? SM_CYSMICON : SM_CYICON), LR_SHARED);
        if (!icon) continue;
        SetClassLongPtrW(window, is_small ? GCLP_HICONSM : GCLP_HICON, (LONG_PTR)icon);
        DWORD_PTR result = 0;
        SendMessageTimeoutW(window, WM_SETICON, kind, (LPARAM)icon,
                            SMTO_ABORTIFHUNG, 500, &result);
    }
    return FALSE;
}

/* GT5P_THREADS=1: every 2 s, print each PPU thread's state and the guest
 * address of its last syscall/HLE call. "Runs its job loop but never loads
 * anything" is exactly the shape a wedged worker produces, and nothing else
 * shows which thread is where. */
extern "C" const char* g_hle_inflight[];
extern "C" uint32_t g_sc_inflight[];
extern "C" ppu_context* g_sc_context[];
extern "C" uint64_t vm_read64(uint64_t);
extern "C" void ppu_ww_dump_tail(void);
extern "C" unsigned ppu_thread_prof_pc(unsigned tid);

static void dump_threads_now(int regs);
static void dump_threads(void)
{
    static int on = -1;
    if (on < 0) on = getenv("GT5P_THREADS") ? 1 : 0;
    if (!on) return;

    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 2000;
    dump_threads_now(getenv("GT5P_THREADS")[0] == '2');
}

static void dump_threads_now(int regs)
{

    static const char* kState[] = { "FREE", "RUNNING", "FINISHED", "DETACHED" };
    fprintf(stderr, "[threads]\n");
    for (int i = 0; i < PPU_THREAD_MAX; i++) {
        const ppu_thread_info* t = &g_ppu_threads[i];
        if (t->state == PPU_THREAD_STATE_FREE) continue;
        fprintf(stderr, "   tid=%d %-9s entry=0x%08llX prof_pc=0x%08X hle=%-26s syscall=%u name=\"%s\"\n",
                i + 1, kState[t->state & 3],
                (unsigned long long)t->entry_addr, ppu_thread_prof_pc((unsigned)i + 1),
                (i + 1 < 64 && g_hle_inflight[i + 1]) ? g_hle_inflight[i + 1] : "-",
                i + 1 < 64 ? g_sc_inflight[i + 1] : 0,
                t->name);
        /* GT5P_THREADS=2: also some registers and the 16 bytes at r9, read
         * racily from the live context. A thread spinning in a loop with no
         * calls shows what it is comparing (func_00BA97B0: r9 = the job
         * queue's row of per-SPU counters, r5 = the target). */
        if (t->state == PPU_THREAD_STATE_RUNNING && regs) {
          __try {
            const ppu_context* c = i + 1 < 64 && g_sc_context[i + 1] ? g_sc_context[i + 1] : &t->ctx;
            uint32_t r9 = (uint32_t)c->gpr[9];
            fprintf(stderr, "      r3=%08X r4=%08X r5=%08X r9=%08X r31=%08X lr=%08X",
                    (uint32_t)c->gpr[3], (uint32_t)c->gpr[4], (uint32_t)c->gpr[5], r9,
                    (uint32_t)c->gpr[31], (uint32_t)c->lr);
            if (r9 >= 0x10000 && r9 < 0xF0000000u) {
                const uint8_t* m = (const uint8_t*)vm_base + r9;
                fprintf(stderr, " [r9]=");
                for (int k = 0; k < 16; k += 2) fprintf(stderr, " %02X%02X", m[k], m[k + 1]);
            }
            fprintf(stderr, "\n");
            if (getenv("GT5P_STALL_STACKS")) {
                __try {
                    uint32_t sp = (uint32_t)c->gpr[1];
                    fprintf(stderr, "      callers:");
                    for (int k = 0; k < 12; ++k) {
                        uint32_t back = (uint32_t)vm_read64(sp);
                        if (back <= sp || back - sp > 0x100000u || back >= 0xF0000000u) break;
                        fprintf(stderr, " %08X", (uint32_t)vm_read64(back + 16));
                        sp = back;
                    }
                    fprintf(stderr, "\n");
                } __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(stderr, " unavailable\n"); }
            }
          } __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(stderr, "      registers unavailable\n"); }
        }
    }
    /* GT5P_PEEK=<ea>[,<ea>...] (hex): with each dump, follow the pointer
     * stored at each address and print the 0xC0 bytes behind it as rows of
     * eight u16. For the job manager object func_00BA97B0 takes in r3 (r31):
     * rows from +0x40 are its queues, each a head index and the progress
     * counters it waits on. */
    if (const char* pk = getenv("GT5P_PEEK")) {
        for (const char* s = pk; s && *s; ) {
            uint32_t ea = (uint32_t)strtoul(s, nullptr, 16);
            uint32_t base = (ea >= 0x10000) ? _byteswap_ulong(*(const uint32_t*)((const uint8_t*)vm_base + ea)) : 0;
            fprintf(stderr, "   peek [%08X] = %08X\n", ea, base);
            if (base >= 0x10000 && base < 0xF0000000u)
                for (uint32_t r = 0; r < 0xC0; r += 16) {
                    fprintf(stderr, "     +%02X:", r);
                    for (uint32_t k = 0; k < 16; k += 2) fprintf(stderr, " %04X", _byteswap_ushort(*(const uint16_t*)((const uint8_t*)vm_base + base + r + k)));
                    fprintf(stderr, "\n");
                }
            s = strchr(s, ','); if (s) s++;
        }
    }
}

extern "C" {
int  rsx_d3d12_backend_init(unsigned width, unsigned height, const char* title);
void rsx_d3d12_backend_present(void);
unsigned rsx_d3d12_backend_failure(void);
unsigned long long rsx_d3d12_backend_present_count(void);
int rsx_d3d12_backend_present_suspended(void);
int  rsx_d3d12_backend_pump_messages(void);
int  rsx_d3d12_finer_than_game(void);
extern volatile int g_gt5p_keep_small;   /* gt5p_native_cull_kernel.h */
void cellGcmTickVBlank(void);
void cellGcmTickFlip(void);
void cellGcm_rsx_process_fifo(void);
void cellGcm_fifo_kick_wait(unsigned ms);
int  cellGcm_take_flip_pending(void);

}

static int backend_init(const char* title)
{
    /* Window and swap chain at the display mode main() reported to the game. */
    if (gt5p_vr_enabled()) {
        return rsx_d3d12_backend_init(1280, 1470, title);
    }
    const uint32_t w = gt5p_settings().resolution >= 1080 ? 1920 : 1280;
    const uint32_t h = gt5p_settings().resolution >= 1080 ? 1080 : 720;
    return rsx_d3d12_backend_init(w, h, title);
}

static void backend_present(void)
{
    gt5p_vr_tick();
    rsx_d3d12_backend_present();
    /* GT5P_KEEP_SMALL_TRIS (1; 0 as the game does; 2 far cars too): the car jobs keep triangles too small
     * for a 720p pixel while the picture is finer than that. */
    static const int keep = [] { const char* e = getenv("GT5P_KEEP_SMALL_TRIS"); return e && *e ? atoi(e) : 1; }();
    g_gt5p_keep_small = rsx_d3d12_finer_than_game() ? keep : 0;
}

static int backend_pump(void)
{
    return rsx_d3d12_backend_pump_messages();
}

/* GT5P_SAMPLE=<n>: a sampling profiler for the n busiest threads (default 4,
 * at most 16). Every 10 s it reports, for each thread it sampled, the 60
 * busiest 256-byte code buckets as offsets from the executable's base, then
 * picks the threads that used the most CPU in that round to sample next. A
 * sample in a DLL is charged to its first caller in the executable (bit 0
 * set), so time in the CRT or the driver shows up under the function that
 * called it. `scratch/maplook.py build/gt5p.map <log>` names the buckets; the
 * thread ids match the [hostthread] and [THREAD] lines. Lifted guest code is
 * in the executable, so a guest thread's buckets are func_XXXXXXXX names. */
/* Per round: samples that failed, and where the raw instruction pointer was
 * (the executable or a DLL) before any unwinding, for judging the sampler. */
static unsigned s_sr_fail, s_sr_exe, s_sr_dll;
static int sample_rip(HANDLE th, unsigned long long base, unsigned long long* rva)
{
    if (SuspendThread(th) == (DWORD)-1) { s_sr_fail++; return 0; }
    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
    BOOL ok = GetThreadContext(th, &c);
    if (!ok) s_sr_fail++;
    else if (c.Rip >= base && c.Rip < base + 0x10000000ull) s_sr_exe++;
    else s_sr_dll++;
    unsigned long long tag = 0;
    /* GT5P_SAMPLE_DLL=1: keep a sample that lands in a DLL where it is
     * (module+offset) instead of unwinding to the executable: frames without
     * unwind data fall back to a stack guess and named stale return
     * addresses (the FIFO walker's "present_thread" bucket, Phase 105). */
    static int dll_raw = -1;
    if (dll_raw < 0) dll_raw = getenv("GT5P_SAMPLE_DLL") ? 1 : 0;
    if (ok && !dll_raw && (c.Rip < base || c.Rip >= base + 0x10000000ull)) {
        for (int f = 0; f < 24; f++) {
            DWORD64 ib = 0;
            PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(c.Rip, &ib, NULL);
            if (!rf) { c.Rip = *(DWORD64*)c.Rsp; c.Rsp += 8; }
            else { void* hd = NULL; DWORD64 ef = 0;
                   RtlVirtualUnwind(UNW_FLAG_NHANDLER, ib, c.Rip, rf, &c, &hd, &ef, NULL); }
            if (c.Rip >= base && c.Rip < base + 0x10000000ull) { tag = 1; break; }
            if (!c.Rip) break;
        }
    }
    ResumeThread(th);
    if (!ok) return 0;
    /* GT5P_SAMPLE_GRAIN=<bytes> (a power of two, 2 to 256; default 256): the
     * bucket size. A bucket is named after the symbol at its start, so with
     * 256 a hot function starting mid-bucket is charged to the one before. */
    static unsigned long long grain_mask = 0;
    if (!grain_mask) {
        unsigned g = 256;
        if (const char* e = getenv("GT5P_SAMPLE_GRAIN")) { unsigned v = (unsigned)atoi(e); if (v >= 2 && v <= 256 && !(v & (v - 1))) g = v; }
        grain_mask = ~(unsigned long long)(g - 1);
    }
    *rva = ((c.Rip - base) & grain_mask) | tag;
    return 1;
}

static unsigned long long thread_cpu_100ns(HANDLE th)
{
    FILETIME a, b, k, u;
    if (!GetThreadTimes(th, &a, &b, &k, &u)) return 0;
    return (((unsigned long long)k.dwHighDateTime << 32) | k.dwLowDateTime) +
           (((unsigned long long)u.dwHighDateTime << 32) | u.dwLowDateTime);
}

struct SampThread {
    DWORD tid; HANDLE h; unsigned long long cpu0;
    struct { unsigned long long rva; unsigned n; } b[4096];
    unsigned nb, total;
};
struct ThreadCpu { DWORD tid; unsigned long long cpu, d; };

/* GT5P_SAMPLE_PRESENT=1: the per-thread sampler always takes the present
 * (FIFO walker) thread as one of its n, busy or not. */
static DWORD s_samp_force_tid;
/* GT5P_SAMPLE_WID=<wid>: also one table of the samples, from any sampled lane
 * thread, taken while that lane was running SPURS workload <wid> (printed as
 * tid=w<wid>). Lanes of a pool take passes in turn, so no one thread holds a
 * workload's profile. */
extern "C" volatile signed char g_spurs_tid_wid[4096];
/* GT5P_SAMPLE_JITTER=1 (off by default): wait 0.6-1.4 ms between
 * samples on a high-resolution timer instead of Sleep(1). Sleep(1) wakes on
 * the 1 ms system tick (timeBeginPeriod(1)), the same tick that wakes the
 * guest threads from their timed waits, so it caught them just woken and
 * still in the wait stub: the game thread gFKsE sampled 96% in
 * NtWaitForAlertByThreadId while its own cycle count (PS3_LWC_PROF) put it
 * at 54% of a core (Monza, 2026-11-29). Measured: with either or both, the game
 * thread and the walker still sampled mostly in their waits while their cycle
 * counts put them at 45% and 60% of a core, so neither is the cause; kept
 * opt-in. The sampler under-reads busy non-lane threads; see progress-gt5.md. */
static void samp_wait(void)
{
    /* GT5P_SAMPLE_PRIO=1 (off by default): the sampler at time-critical priority,
     * so it runs when a sample is due, not only when the busy threads have
     * just left their CPUs (which put its samples in their waits). */
    static thread_local int prio_set = 0;
    if (!prio_set) {
        prio_set = 1;
        const char* e = getenv("GT5P_SAMPLE_PRIO");
        if (e && e[0] == '1') SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    }
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_SAMPLE_JITTER"); on = e && e[0] == '1'; }
    static thread_local HANDLE timer = nullptr;
    if (on && !timer) timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    if (!on || !timer) { Sleep(1); return; }
    static thread_local uint32_t x = 2463534242u ^ GetCurrentThreadId();
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    LARGE_INTEGER due; due.QuadPart = -(LONGLONG)(6000 + x % 8000);   /* 100 ns units */
    SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
    WaitForSingleObject(timer, INFINITE);
}
static int s_samp_wid = -1;
static struct { unsigned long long rva; unsigned n; } s_wid_b[4096];
static unsigned s_wid_nb, s_wid_total, s_wid_seen[32];
static DWORD WINAPI sampler_thread(LPVOID p)
{
    const int want = (int)(uintptr_t)p;
    const unsigned long long base = (unsigned long long)GetModuleHandleW(NULL);
    const DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
    static SampThread s[16];
    static ThreadCpu prev[1024], cur[1024];
    int ns = 0, nprev = 0, round = 0;
    ULONGLONG t0 = GetTickCount64();
    for (;;) {
        samp_wait();
        for (int i = 0; i < ns; i++) {
            unsigned long long rva;
            if (!sample_rip(s[i].h, base, &rva)) continue;
            if (s_samp_wid >= 0) s_wid_seen[(unsigned char)g_spurs_tid_wid[s[i].tid & 4095u] & 31]++;
            if (s_samp_wid >= 0 && g_spurs_tid_wid[s[i].tid & 4095u] == s_samp_wid + 1) {
                unsigned k = 0;
                for (; k < s_wid_nb; k++) if (s_wid_b[k].rva == rva) { s_wid_b[k].n++; break; }
                if (k == s_wid_nb && s_wid_nb < 4096) { s_wid_b[k].rva = rva; s_wid_b[k].n = 1; s_wid_nb++; }
                s_wid_total++;
            }
            unsigned k = 0;
            for (; k < s[i].nb; k++) if (s[i].b[k].rva == rva) { s[i].b[k].n++; break; }
            if (k == s[i].nb && s[i].nb < 4096) { s[i].b[k].rva = rva; s[i].b[k].n = 1; s[i].nb++; }
            s[i].total++;
        }
        const ULONGLONG now = GetTickCount64();
        if (now - t0 < (round ? 10000u : 3000u)) continue;
        const double secs = (double)(now - t0) / 1000.0;
        for (int i = 0; i < ns; i++) {
            SampThread* t = &s[i];
            const double pct = 100.0 * (double)(thread_cpu_100ns(t->h) - t->cpu0) / 1e7 / secs;
            fprintf(stderr, "[ps-sample] round=%d tid=%lu cpu=%.0f%% %u samples, %u buckets, base 0x%llX\n",
                    round, (unsigned long)t->tid, pct, t->total, t->nb, base);
            if (i == 0) { fprintf(stderr, "[ps-sample] round=%d raw: %u failed, %u in the executable, %u in DLLs\n",
                                  round, s_sr_fail, s_sr_exe, s_sr_dll); s_sr_fail = s_sr_exe = s_sr_dll = 0; }
            static int s_ptop = -1;   /* GT5P_SAMPLE_TOP=<n>: buckets printed per thread (60) */
            if (s_ptop < 0) { const char* e = getenv("GT5P_SAMPLE_TOP"); s_ptop = e && atoi(e) > 0 ? atoi(e) : 60; }
            for (int r = 0; r < s_ptop; r++) {
                unsigned best = 0;
                for (unsigned q = 1; q < t->nb; q++) if (t->b[q].n > t->b[best].n) best = q;
                if (!t->nb || !t->b[best].n) break;
                HMODULE hm = NULL; char mn[MAX_PATH] = "";
                if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       (LPCSTR)(base + (t->b[best].rva & ~1ull)), &hm) &&
                    hm && (unsigned long long)hm != base) {
                    GetModuleFileNameA(hm, mn, sizeof mn);
                    const char* sl = strrchr(mn, '\\');
                    fprintf(stderr, "[ps-sample]   %s+0x%llX  %u\n", sl ? sl + 1 : mn,
                            base + t->b[best].rva - (unsigned long long)hm, t->b[best].n);
                } else
                    fprintf(stderr, "[ps-sample]   +0x%llX  %u\n", t->b[best].rva, t->b[best].n);
                t->b[best].n = 0;
            }
            CloseHandle(t->h);
        }
        if (s_samp_wid >= 0) {
            fprintf(stderr, "[ps-sample] round=%d tid=w%d cpu=lanes %u samples, %u buckets, base 0x%llX\n",
                    round, s_samp_wid, s_wid_total, s_wid_nb, base);
            fprintf(stderr, "[ps-sample] samples by running workload:");
            for (int k = 0; k < 32; k++) if (s_wid_seen[k]) fprintf(stderr, " %s%d=%u", k ? "w" : "none", k ? k - 1 : 0, s_wid_seen[k]);
            fprintf(stderr, "\n"); memset(s_wid_seen, 0, sizeof s_wid_seen);
            static int s_wtop = -1;   /* GT5P_SAMPLE_WID_TOP=<n>: buckets printed for WID table (300) */
            if (s_wtop < 0) { const char* e = getenv("GT5P_SAMPLE_WID_TOP"); s_wtop = e && atoi(e) > 0 ? atoi(e) : 300; }
            for (int r = 0; r < s_wtop; r++) {
                unsigned best = 0;
                for (unsigned q = 1; q < s_wid_nb; q++) if (s_wid_b[q].n > s_wid_b[best].n) best = q;
                if (!s_wid_nb || !s_wid_b[best].n) break;
                fprintf(stderr, "[ps-sample]   +0x%llX  %u\n", s_wid_b[best].rva, s_wid_b[best].n);
                s_wid_b[best].n = 0;
            }
            s_wid_nb = 0; s_wid_total = 0;
        }
        /* The next round samples the threads that used the most CPU in this one. */
        int ncur = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 te; te.dwSize = sizeof te;
        if (snap != INVALID_HANDLE_VALUE) {
            if (Thread32First(snap, &te)) do {
                if (te.th32OwnerProcessID != pid || te.th32ThreadID == me || ncur >= 1024) continue;
                HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
                if (!h) continue;
                cur[ncur].tid = te.th32ThreadID; cur[ncur].cpu = thread_cpu_100ns(h);
                CloseHandle(h);
                cur[ncur].d = 0;
                for (int j = 0; j < nprev; j++)
                    if (prev[j].tid == cur[ncur].tid) { cur[ncur].d = cur[ncur].cpu - prev[j].cpu; break; }
                ncur++;
            } while (Thread32Next(snap, &te));
            CloseHandle(snap);
        }
        memcpy(prev, cur, sizeof(cur[0]) * (size_t)ncur); nprev = ncur;
        ns = 0;
        for (int pick = 0; pick < want; pick++) {
            int best = -1;
            if (pick == 0 && s_samp_force_tid)
                for (int j = 0; j < ncur; j++) if (cur[j].tid == s_samp_force_tid) { best = j; break; }
            if (best < 0)
            for (int j = 0; j < ncur; j++)
                if (cur[j].d && (best < 0 || cur[j].d > cur[best].d)) best = j;
            if (best < 0) break;
            HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                                  FALSE, cur[best].tid);
            if (h) {
                s[ns].tid = cur[best].tid; s[ns].h = h; s[ns].cpu0 = thread_cpu_100ns(h);
                s[ns].nb = 0; s[ns].total = 0; ns++;
            }
            cur[best].d = 0;
        }
        round++;
        t0 = GetTickCount64();
    }
}

/* GT5P_SAMPLE=all: one table for the whole process. Threads are re-listed
 * every 250 ms and each is sampled about once a millisecond while it has used
 * CPU since its last sample, so short-lived threads (the job manager's lanes,
 * created for each dispatch) are counted too. Every 10 s the 80 busiest
 * buckets, in the same format, with round=N tid=0. */
/* Lane threads announce themselves (cellSpurs.c's g_spurs_lane_start_hook):
 * the sampler takes each handle from this ring on its next pass. */
extern "C" void (*g_spurs_lane_start_hook)(void);
extern "C" volatile DWORD_PTR g_spurs_lane_allowed_mask;
extern "C" volatile DWORD_PTR g_rsx_replay_allowed_mask;
static HANDLE s_lane_ring[1024];
static volatile LONG s_lane_ring_n = 0;
/* PS3_HOST_AVOID_PPU=1 (unset, empty or 0: off, unless GT5P_W6_SPLIT is on and
 * PS3_HOST_AVOID_PPU is unset): the present thread, present-replay thread, and
 * the job manager's lanes are kept off the logical CPUs the guest PPU threads are
 * pinned to (sys_ppu_thread.c, PS3_PPU_PRIO_SCHED / PS3_PPU_CORES), so they do
 * not take time from them. An experiment (Phase 44). The lanes' own pinning
 * code changes their masks at every wake, so the start hook is not enough:
 * cellSpurs.c composes each of those with g_spurs_lane_allowed_mask. */
extern "C" DWORD_PTR ppu_sched_mask(void);
static DWORD_PTR host_avoid_mask(void)
{
    static int on = -1; static DWORD_PTR m = 0;
    if (on < 0) {
        const char* e = getenv("PS3_HOST_AVOID_PPU");
        int explicit_avoid = (e && *e) ? 1 : 0;
        if (explicit_avoid) {
            on = strcmp(e, "0") ? 1 : 0;
        } else {
            const char* w6 = getenv("GT5P_W6_SPLIT");
            on = (w6 && !strcmp(w6, "0")) ? 0 : 1;
        }
        if (on) {
            DWORD_PTR pm = 0, sm = 0;
            GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
            DWORD_PTR ppu = ppu_sched_mask();
            if (!ppu && !explicit_avoid) {
                on = 0;          /* <=4-CPU process (PS3_PPU_PRIO_SCHED=0): leave unpinned */
            } else {
                if (!ppu) ppu = 3;   /* explicit PS3_HOST_AVOID_PPU=1 fallback */
                m = pm & ~ppu;
                if (m)
                    fprintf(stderr, "[sched] PS3_HOST_AVOID_PPU: present, replay and lanes on mask 0x%llX\n",
                            (unsigned long long)m);
                else
                    on = 0;
            }
        }
    }
    return on ? m : 0;
}
static void sampler_lane_hook(void);
static int s_sampler_lanes = 0;
/* GT5P_WALKER_CPUS=<hex mask> (unset, empty or 0: off, as before): the walker (present)
 * thread runs only on these logical CPUs. GT5P_WALKER_RESERVE=<hex> (default: the walker
 * mask) is taken out of the SPURS lanes' and replay thread's ceilings and out of the
 * process's default CPU set, so threads without a mask of their own avoid it too. CPUs the
 * guest PPU threads are pinned to are never used. Measures whether the walker's preemption
 * (scripts/diag/critpath.py: busy but off CPU) can be removed by giving it a CPU. */
static DWORD_PTR walker_env_mask(const char* name, DWORD_PTR dflt)
{
    const char* e = getenv(name);
    if (!e || !*e) return dflt;
    DWORD_PTR pm = 0, sm = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
    return (DWORD_PTR)_strtoui64(e, NULL, 16) & pm & ~ppu_sched_mask();
}
static DWORD_PTR walker_mask(void)
{
    static int done = 0; static DWORD_PTR m = 0;
    if (!done) { m = walker_env_mask("GT5P_WALKER_CPUS", 0); done = 1; }
    return m;
}
static DWORD_PTR walker_reserve(void)
{
    static int done = 0; static DWORD_PTR r = 0;
    if (!done) { r = walker_mask() ? walker_env_mask("GT5P_WALKER_RESERVE", walker_mask()) : 0; done = 1; }
    return r;
}
/* The ceiling for lanes and replay: PS3_HOST_AVOID_PPU's mask (or the process's), minus the
 * walker's reserve. Without a reserve exactly host_avoid_mask(). */
static DWORD_PTR lanes_ceiling(void)
{
    const DWORD_PTR m = host_avoid_mask(), r = walker_reserve();
    if (!r) return m;
    DWORD_PTR pm = 0, sm = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
    const DWORD_PTR c = (m ? m : pm) & ~r;   /* PS3_HOST_AVOID_PPU off: lanes anywhere else */
    return c ? c : m;
}
/* CPU-set ids (group 0) of the logical CPUs in mask; Windows 10 API, looked up at run time. */
static ULONG walker_cpu_set_ids(DWORD_PTR mask, ULONG* ids, ULONG cap)
{
    typedef BOOL (WINAPI *Fn)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
    Fn fn = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetSystemCpuSetInformation");
    if (!fn) return 0;
    static unsigned char buf[16384];
    ULONG len = 0;
    if (!fn((PSYSTEM_CPU_SET_INFORMATION)buf, sizeof buf, &len, GetCurrentProcess(), 0)) return 0;
    ULONG n = 0;
    for (ULONG off = 0; off + 8 <= len && n < cap;) {
        const SYSTEM_CPU_SET_INFORMATION* i = (const SYSTEM_CPU_SET_INFORMATION*)(buf + off);
        if (!i->Size) break;
        if (i->Type == CpuSetInformation && i->CpuSet.Group == 0 &&
            i->CpuSet.LogicalProcessorIndex < 64 &&
            (mask >> i->CpuSet.LogicalProcessorIndex & 1))
            ids[n++] = i->CpuSet.Id;
        off += i->Size;
    }
    return n;
}
static void walker_reserve_publish(void)
{
    const DWORD_PTR r = walker_reserve();
    if (!r) return;
    DWORD_PTR pm = 0, sm = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
    ULONG ids[64];
    const ULONG n = walker_cpu_set_ids(pm & ~r, ids, 64);
    typedef BOOL (WINAPI *Fn)(HANDLE, const ULONG*, ULONG);
    Fn fn = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessDefaultCpuSets");
    const int ok = n && fn && fn(GetCurrentProcess(), ids, n);
    fprintf(stderr, "[sched] GT5P_WALKER_CPUS: walker 0x%llX, reserved 0x%llX, lanes/replay 0x%llX, "
            "process default CPU set %s (%lu CPUs)\n", (unsigned long long)walker_mask(),
            (unsigned long long)r, (unsigned long long)lanes_ceiling(), ok ? "set" : "NOT set",
            (unsigned long)n);
}
static void walker_affinity_apply(void)
{
    const DWORD_PTR w = walker_mask();
    if (!w) return;
    const int aff = SetThreadAffinityMask(GetCurrentThread(), w) != 0;
    ULONG ids[64];
    const ULONG n = walker_cpu_set_ids(w, ids, 64);
    typedef BOOL (WINAPI *Fn)(HANDLE, const ULONG*, ULONG);
    Fn fn = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadSelectedCpuSets");
    const int ok = n && fn && fn(GetCurrentThread(), ids, n);
    fprintf(stderr, "[sched] walker (present) thread on 0x%llX: affinity %s, CPU set %s\n",
            (unsigned long long)w, aff ? "set" : "FAILED", ok ? "set" : "NOT set");
}
static void lane_start_hook(void)
{
    DWORD_PTR m = lanes_ceiling();
    if (m) SetThreadAffinityMask(GetCurrentThread(), m);
    if (s_sampler_lanes) sampler_lane_hook();
}
/* Before the present thread and the guest start: the main guest thread is
 * already registered, so its CPUs are known, and no lane exists yet. */
static void host_avoid_publish(void)
{
    walker_reserve_publish();
    const DWORD_PTR m = lanes_ceiling();
    if (!m) return;
    g_spurs_lane_allowed_mask = m;
    g_rsx_replay_allowed_mask = m;
    g_spurs_lane_start_hook = lane_start_hook;
}
static void sampler_lane_hook(void)
{
    HANDLE h = NULL;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &h,
                         0, FALSE, DUPLICATE_SAME_ACCESS)) return;
    LONG k = InterlockedIncrement(&s_lane_ring_n) - 1;
    HANDLE old = (HANDLE)InterlockedExchangePointer((PVOID volatile*)&s_lane_ring[k & 1023], h);
    if (old) CloseHandle(old);   /* the sampler fell 1,024 behind; drop the oldest */
}

static DWORD WINAPI sampler_all_thread(LPVOID)
{
    const unsigned long long base = (unsigned long long)GetModuleHandleW(NULL);
    const DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
    struct T { DWORD tid; HANDLE h; unsigned long long cpu; int seen, lane; };
    static T th[1024]; int nth = 0;
    /* Table 0: every thread but the lanes; table 1: the job manager's lanes. */
    struct B { unsigned long long rva; unsigned n; };
    static B bt[2][16384];
    unsigned nbt[2] = { 0, 0 }, tot[2] = { 0, 0 }; int round = 0;
    ULONGLONG t0 = GetTickCount64(), tl = 0;
    for (;;) {
        samp_wait();
        const ULONGLONG now = GetTickCount64();
        if (now - tl >= 250) {
            tl = now;
            for (int i = 0; i < nth; i++) th[i].seen = 0;
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            THREADENTRY32 te; te.dwSize = sizeof te;
            if (snap != INVALID_HANDLE_VALUE) {
                if (Thread32First(snap, &te)) do {
                    if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
                    int k = 0;
                    for (; k < nth; k++) if (th[k].tid == te.th32ThreadID) { th[k].seen = 1; break; }
                    if (k == nth && nth < 1024) {
                        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT |
                                              THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
                        if (h) { th[nth].tid = te.th32ThreadID; th[nth].h = h; th[nth].lane = 0;
                                 th[nth].cpu = thread_cpu_100ns(h); th[nth].seen = 1; nth++; }
                    }
                } while (Thread32Next(snap, &te));
                CloseHandle(snap);
            }
            for (int i = 0; i < nth; ) {
                if (!th[i].seen || WaitForSingleObject(th[i].h, 0) == WAIT_OBJECT_0) {
                    CloseHandle(th[i].h); th[i] = th[--nth]; continue; }
                i++;
            }
        }
        static LONG lane_taken = 0;
        while (lane_taken < s_lane_ring_n && nth < 1024) {
            HANDLE h = (HANDLE)InterlockedExchangePointer((PVOID volatile*)&s_lane_ring[lane_taken & 1023], NULL);
            lane_taken++;
            if (!h) continue;
            const DWORD tid = GetThreadId(h);
            int k = 0;
            for (; k < nth; k++) if (th[k].tid == tid) break;
            if (k < nth) { th[k].lane = 1; CloseHandle(h); continue; }
            th[nth].tid = tid; th[nth].h = h; th[nth].cpu = 0; th[nth].seen = 1; th[nth].lane = 1; nth++;
        }
        for (int i = 0; i < nth; i++) {
            const unsigned long long c = thread_cpu_100ns(th[i].h);
            if (c == th[i].cpu) continue;          /* idle since the last look */
            th[i].cpu = c;
            unsigned long long rva;
            if (!sample_rip(th[i].h, base, &rva)) continue;
            const int t = th[i].lane;
            B* b = bt[t]; unsigned& nb = nbt[t];
            unsigned k = 0;
            for (; k < nb; k++) if (b[k].rva == rva) { b[k].n++; break; }
            if (k == nb && nb < 16384) { b[k].rva = rva; b[k].n = 1; nb++; }
            tot[t]++;
        }
        if (GetTickCount64() - t0 < 10000) continue;
        for (int t = 0; t < 2; t++) {
        B* b = bt[t]; unsigned nb = nbt[t];
        fprintf(stderr, "[ps-sample] round=%d tid=%d cpu=%s %u samples, %u buckets, base 0x%llX\n",
                round, t, t ? "lanes" : "rest", tot[t], nb, base);
        static int s_top = -1;   /* GT5P_SAMPLE_TOP=<n>: buckets printed per table (150) */
        if (s_top < 0) { const char* e = getenv("GT5P_SAMPLE_TOP"); s_top = e ? atoi(e) : 150; if (s_top < 1) s_top = 150; }
        for (int r = 0; r < s_top; r++) {
            unsigned best = 0;
            for (unsigned q = 1; q < nb; q++) if (b[q].n > b[best].n) best = q;
            if (!nb || !b[best].n) break;
            HMODULE hm = NULL; char mn[MAX_PATH] = "";
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCSTR)(base + (b[best].rva & ~1ull)), &hm) &&
                hm && (unsigned long long)hm != base) {
                GetModuleFileNameA(hm, mn, sizeof mn);
                const char* sl = strrchr(mn, '\\');
                fprintf(stderr, "[ps-sample]   %s+0x%llX  %u\n", sl ? sl + 1 : mn,
                        base + b[best].rva - (unsigned long long)hm, b[best].n);
            } else
                fprintf(stderr, "[ps-sample]   +0x%llX  %u\n", b[best].rva, b[best].n);
            b[best].n = 0;
        }
        }
        nbt[0] = nbt[1] = 0; tot[0] = tot[1] = 0; round++;
        t0 = GetTickCount64();
    }
}

extern "C" void gt5p_start_sampler(void)
{
    const char* e = getenv("GT5P_SAMPLE");
    if (!e) return;
    if (const char* w = getenv("GT5P_SAMPLE_WID")) s_samp_wid = atoi(w);
    if (!strcmp(e, "all")) {
        s_sampler_lanes = 1;
        g_spurs_lane_start_hook = lane_start_hook;
        CreateThread(NULL, 0, sampler_all_thread, NULL, 0, NULL);
        return;
    }
    int n = atoi(e); if (n <= 0) n = 4; if (n > 16) n = 16;
    if (getenv("GT5P_SAMPLE_PRESENT")) s_samp_force_tid = GetCurrentThreadId();
    CreateThread(NULL, 0, sampler_thread, (LPVOID)(uintptr_t)n, 0, NULL);
}

/* GT5P_STALL_DUMP (on; =0 off): once presents have run and then stop for
 * 3 s, print the guest threads with registers, the SPURS workloads and the
 * FIFO walker, once per stall. Costs nothing until then -- the stalls this is
 * for vanish when any tracing is on. */
extern "C" void cellSpurs_debug_dump(void);
extern "C" void cellGcm_debug_dump(void);
extern "C" void spurs_pm_debug_dump(void);
extern "C" void cellSpurs_debug_dump_to(FILE*);
extern "C" void cellGcm_debug_dump_to(FILE*);
extern "C" void spurs_pm_debug_dump_to(FILE*);
extern "C" void rsx_d3d12_debug_dump_to(FILE*);
extern "C" void pad_debug_milestones_to(FILE*);
extern "C" void gt5p_debug_main(FILE*);
extern "C" volatile LONG g_rsx_shader_busy, g_rsx_shaders_pending, g_rsx_shaders_compiled, g_rsx_pipelines_built;
extern "C" volatile LONG g_rsx_shader_preload_busy, g_rsx_shader_preload_total, g_rsx_shader_demand_total;

/* Each live section gets its own guard so a damaged pointer does not discard
 * the remaining report. No guest/renderer lock or thread suspension here. */
extern "C" void gt5p_debug_snapshot(FILE* out)
{
    fprintf(out, "Shaders: busy=%ld pending=%ld compiled=%ld pipelines=%ld preload_busy=%ld preload_total=%ld demand_total=%ld\n",
        g_rsx_shader_busy, g_rsx_shaders_pending, g_rsx_shaders_compiled, g_rsx_pipelines_built,
        g_rsx_shader_preload_busy, g_rsx_shader_preload_total, g_rsx_shader_demand_total);
    __try { pad_debug_milestones_to(out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(out, "Milestones unavailable\n"); }
    __try { gt5p_debug_main(out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(out, "Main context unavailable\n"); }
    for (int i = 0; i < PPU_THREAD_MAX; i++) {
        __try {
            const ppu_thread_info* t = &g_ppu_threads[i];
            if (t->state == PPU_THREAD_STATE_FREE) continue;
            fprintf(out, "PPU tid=%d host=%lu state=%d name=%.63s entry=%08llX pc=%08X hle=%s syscall=%u\n",
                i + 1, t->host_tid, t->state, t->name, (unsigned long long)t->entry_addr,
                ppu_thread_prof_pc(i + 1), i + 1 < 64 && g_hle_inflight[i + 1] ? g_hle_inflight[i + 1] : "-",
                i + 1 < 64 ? g_sc_inflight[i + 1] : 0);
            if (i == 0) { fprintf(out, "Main registers are listed above (not stored in the thread table)\n"); continue; }
            const ppu_context* c = i + 1 < 64 && g_sc_context[i + 1] ? g_sc_context[i + 1] : &t->ctx;
            fprintf(out, "lr=%08llX ctr=%08llX stack=%08X+%X syscall_context=%d\n",
                (unsigned long long)c->lr, (unsigned long long)c->ctr, t->stack_addr, t->stack_size, c != &t->ctx);
            for (int r = 0; r < 32; r++) fprintf(out, "r%d=%016llX%s", r,
                (unsigned long long)c->gpr[r], r % 4 == 3 ? "\n" : " ");
        } __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(out, "PPU slot %d unavailable\n", i); }
    }
    __try { cellGcm_debug_dump_to(out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(out, "FIFO snapshot unavailable\n"); }
    __try { cellSpurs_debug_dump_to(out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(out, "SPURS workload snapshot incomplete\n"); }
    __try { spurs_pm_debug_dump_to(out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(out, "SPU lane snapshot incomplete\n"); }
    __try { rsx_d3d12_debug_dump_to(out); }
    __except(EXCEPTION_EXECUTE_HANDLER) { fprintf(out, "Renderer snapshot unavailable\n"); }
}
extern "C" volatile unsigned long g_spurs_lane_tid[16][8];   /* cellSpurs.c: pool lane host threads */
extern "C" void gt5p_memsnap_write(void);   /* gt5p_settings_ui.cpp */
extern "C" unsigned long spu_lockline_holder(unsigned long long* held_ms);
/* One host thread's call stack (offsets from the executable base, or
 * module!offset), suspended while it is walked. Resolve with
 * scripts/diag/maplook.py against build/gt5.map. */
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } stall_fn_entry;
extern "C" const stall_fn_entry function_table[];
extern "C" const uint64_t function_table_count;
/* The game function whose translated code begins last before a host address; 0: none near. */
static uint32_t stall_guest_fn(unsigned long long rip)
{
    unsigned long long best = 0; uint32_t fn = 0;
    for (uint64_t i = 0; i < function_table_count; i++) {
        const unsigned long long f = (unsigned long long)(uintptr_t)function_table[i].func;
        if (f <= rip && f > best) { best = f; fn = (uint32_t)function_table[i].addr; }
    }
    return best && rip - best < 0x20000ull ? fn : 0u;
}
static void stall_print_stack(const char* tag, DWORD tid, bool guest = false)
{
    const unsigned long long base = (unsigned long long)GetModuleHandleA(NULL);
    HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    if (!th) return;
    char line[1024]; int n = snprintf(line, sizeof line, "[stall]   %s tid=%lu prio=%d:", tag, tid, GetThreadPriority(th));
    if (SuspendThread(th) != (DWORD)-1) {
        CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(th, &c)) {
            for (int f = 0; f < 14 && c.Rip && n < (int)sizeof line - 40; f++) {
                HMODULE m = NULL; char mn[64] = "";
                if (c.Rip >= base && c.Rip < base + 0x10000000ull)
                    n += snprintf(line + n, sizeof line - n, " +%llX", c.Rip - base);
                else if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                            (LPCSTR)c.Rip, &m) && GetModuleBaseNameA(GetCurrentProcess(), m, mn, sizeof mn))
                    n += snprintf(line + n, sizeof line - n, " %s!%llX", mn, c.Rip - (unsigned long long)m);
                else n += snprintf(line + n, sizeof line - n, " ?%llX", c.Rip);
                DWORD64 ib = 0;
                PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(c.Rip, &ib, NULL);
                if (!rf) { c.Rip = *(DWORD64*)c.Rsp; c.Rsp += 8; continue; }
                void* hd = NULL; DWORD64 ef = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, ib, c.Rip, rf, &c, &hd, &ef, NULL);
            }
        }
        ResumeThread(th);
    }
    CloseHandle(th);
    if (guest)                            /* after the thread runs again: which game functions those are */
        for (const char* p = strstr(line, " +"); p && n < (int)sizeof line - 24; p = strstr(p + 2, " +")) {
            const uint32_t fn = stall_guest_fn(base + strtoull(p + 2, NULL, 16));
            if (fn) n += snprintf(line + n, sizeof line - n, "%s%08X", strstr(line, " game ") ? " " : " game ", fn);
            if (p > strstr(line, " game ") && strstr(line, " game ")) break;
        }
    fprintf(stderr, "%s\n", line);
}

/* Called on the presentation owner, after runtime diagnostics are published.
 * Exit instead of joining workers or destroying a removed device. The launcher
 * offers reporting/restart after this process has released its driver state. */
static void renderer_failure_check(void)
{
    const unsigned hr = rsx_d3d12_backend_failure();
    if (!hr) return;
    fprintf(stderr, "[renderer-report] source=%s target=%s built=%s %s\n",
            GT5P_REPORT_REVISION, GT5P_REPORT_TARGET, __DATE__, __TIME__);
    gt5p_debug_snapshot(stderr);
    fflush(stdout); fflush(stderr);
    gt5p_debug_shutdown();
    if (!pt5_restart::managed()) {
        char message[512];
        snprintf(message, sizeof message, "Graphics rendering stopped (0x%08X).\n\n"
                 "Close and restart the game. Diagnostic details were written to the game log.\n"
                 "The launcher can save a problem report and restart the game.", hr);
        MessageBoxA(NULL, message, "Project Tourline 5 - graphics error", MB_OK | MB_ICONERROR);
    }
    ExitProcess(pt5_restart::renderer_error);
}

/* How busy the PC was in the last seconds: a game that stands still because other programs have the CPUs
 * looks in every other line of a dump like one that waits for itself. In percent of all logical CPUs. */
static unsigned long long s_cpu_all0, s_cpu_idle0, s_cpu_own0; static ULONGLONG s_cpu_ms0;
static void pc_cpu_read(unsigned long long* all, unsigned long long* idle, unsigned long long* own)
{
    auto v = [](const FILETIME& f) { return (unsigned long long)f.dwHighDateTime << 32 | f.dwLowDateTime; };
    FILETIME i{}, k{}, u{}, a{}, b{}; *all = *idle = *own = 0;
    if (GetSystemTimes(&i, &k, &u)) { *all = v(k) + v(u); *idle = v(i); }
    if (GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) *own = v(k) + v(u);
}
static void pc_cpu_say(void)
{
    unsigned long long all, idle, own; pc_cpu_read(&all, &idle, &own);
    const double n = (double)(all - s_cpu_all0);
    MEMORYSTATUSEX m; m.dwLength = sizeof m; m.ullAvailPhys = 0; GlobalMemoryStatusEx(&m);
    if (!s_cpu_ms0 || n <= 0) return;
    const double busy = 100.0 * (n - (double)(idle - s_cpu_idle0)) / n, mine = 100.0 * (double)(own - s_cpu_own0) / n;
    fprintf(stderr, "[stall] the PC in the last %.1f s: CPUs %.0f%% busy, %.0f%% of it by other programs; %llu MB of memory free\n",
            (GetTickCount64() - s_cpu_ms0) * 0.001, busy, busy > mine && busy > 0 ? 100.0 * (busy - mine) / busy : 0.0, m.ullAvailPhys >> 20);
}

static void stall_dump_check(unsigned long long presents_total, bool suspended = false)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_STALL_DUMP"); on = (e && *e == '0') ? 0 : 1; }
    if (!on) return;
    static unsigned long long last_n = 0; static ULONGLONG last_ms = 0; static int dumped = 0;
    const ULONGLONG now = GetTickCount64();
    if (suspended || presents_total != last_n) {
        last_n = presents_total; last_ms = now; dumped = 0;
        if (now - s_cpu_ms0 > 1000) { pc_cpu_read(&s_cpu_all0, &s_cpu_idle0, &s_cpu_own0); s_cpu_ms0 = now; }
        return;
    }
    /* GT5P_STALL_MS lowers the first snapshot threshold for short recoverable
     * stalls in diagnostic runs. Normal play keeps the 3/8-second thresholds. */
    static unsigned threshold = 0;
    if (!threshold) {
        const char* e = getenv("GT5P_STALL_MS");
        threshold = e ? (unsigned)strtoul(e, nullptr, 10) : 3000u;
        if (threshold < 100u) threshold = 100u;
        if (threshold > 8000u) threshold = 8000u;
    }
    /* GT5P_STALL_DUMPS=<n> (default 2) snapshots per stall, the later ones
     * GT5P_STALL_SECOND_MS apart (default 8000): repeated snapshots tell a
     * lane that is stuck from one that is busy. */
    static unsigned ndumps = 0, second = 0;
    if (!ndumps) { const char* e = getenv("GT5P_STALL_DUMPS"); ndumps = e && atoi(e) > 0 ? (unsigned)atoi(e) : 2u;
                   const char* f = getenv("GT5P_STALL_SECOND_MS"); second = f && atoi(f) > 0 ? (unsigned)atoi(f) : 8000u; }
    static ULONGLONG last_dump = 0;
    if ((unsigned)dumped >= ndumps || presents_total < 200 || now - last_ms < threshold) return;
    if (dumped && now - last_dump < second) return;
    last_dump = now;
    dumped++;
    /* GT5P_STALL_LOG (on; =0 off): a game started by hand has its stderr on
     * a console or nowhere, so a freeze someone reports came with no dump.
     * Unless stderr is already a file, the dump goes to
     * logs\stall-<date>-<time>.log under the working directory (the project
     * root) as well: stderr's descriptor points there for its length. */
    const char* log_env = getenv("GT5P_STALL_LOG");
    const bool to_file = !(log_env && *log_env == '0') && !gt5p_debug_logs_active() &&
        GetFileType(GetStdHandle(STD_ERROR_HANDLE)) != FILE_TYPE_DISK;
    static char path[MAX_PATH] = "";
    int saved = -1, fd = -1;
    if (to_file) {
        if (!path[0]) {
            SYSTEMTIME st; GetLocalTime(&st);
            CreateDirectoryA("logs", NULL);
            snprintf(path, sizeof path, "logs\\stall-%04u%02u%02u-%02u%02u%02u.log",
                     st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        }
        fflush(stderr);
        fd = _open(path, _O_WRONLY | _O_CREAT | _O_APPEND | _O_BINARY, _S_IREAD | _S_IWRITE);
        if (fd >= 0) { saved = _dup(2); if (saved < 0 || _dup2(fd, 2) != 0) { if (saved >= 0) _close(saved); saved = -1; } }
    }
    fprintf(stderr, "[stall] no present for %llu ms after %llu presents\n",
            (unsigned long long)(now - last_ms), presents_total);
    pc_cpu_say();
    dump_threads_now(1);
    /* Each SPURS pool lane's host call stack (offsets from the executable
     * base, or module!offset), so a lane that holds still between snapshots
     * shows what it is blocked in. Resolve with scripts/diag/maplook.py's map. */
    for (int w = 0; w < 16; w++) for (int l = 0; l < 8; l++) {
        const DWORD tid = g_spurs_lane_tid[w][l];
        if (!tid) continue;
        char tag[64]; snprintf(tag, sizeof tag, "lane-stack wid=%d lane=%d", w, l);
        stall_print_stack(tag, tid);
    }
    /* The game's frame thread and its simulation thread: where they are. The registers above can be old. */
    for (int i = 0; i < PPU_THREAD_MAX; i++) {
        const ppu_thread_info* t = &g_ppu_threads[i];
        if (t->state != PPU_THREAD_STATE_RUNNING || !t->host_tid || (strcmp(t->name, "gFKsE") && strcmp(t->name, "9qstY"))) continue;
        char tag[96]; snprintf(tag, sizeof tag, "ppu-stack %s", t->name);
        stall_print_stack(tag, t->host_tid, true);
    }
    /* The SPU lock-line lock's holder (Phase 32: every lane of a frozen race
     * waits on it). Its thread id matches a [THREAD] hosttid above. */
    { unsigned long long held = 0;
      const unsigned long holder = spu_lockline_holder(&held);
      fprintf(stderr, "[stall] lockline holder tid=%lu held %llu ms\n", holder, held);
      if (holder) stall_print_stack("lockline-holder-stack", holder); }
    cellSpurs_debug_dump();
    spurs_pm_debug_dump();
    cellGcm_debug_dump();
    if (getenv("PPU_WWATCH_TAIL")) ppu_ww_dump_tail();
    /* GT5P_STALL_MEMSNAP=1: also snapshot guest memory (scratch/memsnap),
     * to read the job lists and FIFO the freeze is waiting on. */
    { static int snaps = 0;
      if (getenv("GT5P_STALL_MEMSNAP") && snaps++ < 1) gt5p_memsnap_write(); }
    fflush(stderr);
    if (saved >= 0) { _dup2(saved, 2); _close(saved); }
    if (fd >= 0) {
        _close(fd);
        fprintf(stderr, "[stall] dump written to %s\n", path);
        printf("[GT5P] the game stopped drawing; details in %s\n", path);
        fflush(stdout);
    }
}

extern "C" void gt5p_start_profview(void);
extern "C" void gt5p_start_settings_ui(void);   /* F1 settings page: gt5p_settings_ui.cpp */
extern "C" void gt5p_start_shader_indicator(void);   /* gt5p_shaderbusy.cpp */
extern "C" void gt5p_start_fpshud(void);             /* gt5p_fpshud.cpp */
extern "C" void gt5p_ab_frame(void);                 /* gt5p_ab.cpp */
extern "C" void gt5p_pacelog_frame(void);            /* gt5p_pacelog.cpp */
extern "C" void gt5p_rt_save_frame(void);            /* gt5p_rt_save.cpp */
extern "C" void gt5p_autodetail_frame(void);         /* gt5p_autodetail.cpp */
extern "C" void gt5p_fpshud_frame(void);             /* gt5p_fpshud.cpp */
extern "C" void gt5p_pv_frame(double fifo_total, double pres_total, double pump_total,
                             double vblank_total, double flip_total, double wait_total);
extern "C" volatile double g_rsx_gpu_ms_last, g_rsx_gpu_ms_sum, g_rsx_gpu_ms_max;
extern "C" volatile long g_rsx_gpu_n;

extern "C" void rsx_d3d12_backend_prewarm(void);
extern "C" void rsx_d3d12_backend_prepare_library(void);
extern "C" void gt5p_disc_shaders_run(void);
extern "C" void gt5p_disc_pipelines_run(void);
static HANDLE s_startup_ready;
static int s_startup_warm;   /* RSX_SHADER_WARMUP=1: the preload runs behind the barrier too */

/* GT5P_VBLANK_THREAD (on; =0 off): the vblank and flip clock on its own
 * thread. It used to share the present thread with the FIFO walk, so no
 * vblank could fire while a walk ran -- and a race frame's walk is 13-17 ms in
 * one call. GT5 Prologue paces its frames on the vblank handler, so the beat
 * the game saw was the walk's: wakes on its vblank-driven workers were 2 to
 * 37 ms apart instead of multiples of 16.68 (mean error 3.2 ms), late ticks
 * then fired back to back, and a frame that could have made the next vblank
 * started late and took two. This thread only advances the count and marks
 * the tick pending; guest threads deliver the handlers (ppu_gcm_pump) and the
 * present thread still presents and drains. */
static volatile LONG s_vbl_ticks = 0;
static int vblank_thread_on(void)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("GT5P_VBLANK_THREAD"); on = !(e && *e == '0'); }
    return on;
}
/* Game speed (issue #13): the vblank rate times this factor, 1 to 3. GT5
 * advances its simulation per vblank, so 2 and 3 run it that much faster
 * where the PC keeps up (B-Spec races are long). F2 cycles it in the game
 * window (gt5p_settings_ui.cpp); the speed badge shows it above 1. */
extern "C" volatile LONG g_gt5p_game_speed = 1;

/* GT5P_FLIP_INTERVAL=<n> (1 by default; performance.frame_cap = 30 sets 2):
 * a requested flip completes only on every n-th vblank, as a console flip
 * with a vsync interval of n would. The vblank clock and its handlers still
 * run at every vblank, so the game's own timing is unchanged; it sees its
 * flips complete at 30 a second and holds an even 30 instead of swinging
 * between 40 and 55 on a PC that cannot hold 60. Measured at Monza
 * (2026-11-29, with flip_gate below): 151 frames per 5 s, and the HUD race
 * timer advanced 30.300 s over 30.30 s of wall time between window shots. */
static volatile LONG s_flip_interval_live = 0;

extern "C" void rsx_d3d12_set_fg_base_fps(int fps);   /* Frame Generation fits 30 or 60 to the monitor */
extern "C" void gt5p_set_flip_interval(int interval)
{
    if (interval < 1) interval = 1;
    if (interval > 4) interval = 4;
    InterlockedExchange(&s_flip_interval_live, interval);
    rsx_d3d12_set_fg_base_fps(interval > 1 ? 30 : 60);
}

static unsigned flip_interval(void)
{
    LONG v = InterlockedCompareExchange(&s_flip_interval_live, 0, 0);
    if (v <= 0) {
        const char* e = getenv("GT5P_FLIP_INTERVAL");
        v = e ? atoi(e) : 1;
        if (v < 1) v = 1;
        if (v > 4) v = 4;
        InterlockedCompareExchange(&s_flip_interval_live, v, 0);
        rsx_d3d12_set_fg_base_fps(v > 1 ? 30 : 60);
    }
    return (unsigned)v;
}
extern "C" int gt5p_flip_interval(void) { return (int)flip_interval(); }

/* GT5 does not pace itself by flip completion (measured 2026-11-29: with only
 * the flip status held to every second vblank, Monza still presented 301
 * frames per 5 s). On hardware a flip with a vsync interval also holds the
 * RSX's command processing until its vblank, and that is what throttles a
 * title. So with an interval above 1 a flip the walker reached is held, and
 * the FIFO is not walked past it, until n vblanks have passed since the last
 * present. s_vbl_total counts every vblank (the vblank thread or the loop). */
static volatile LONG s_vbl_total = 0;
extern "C" volatile LONG g_gt5p_frames = 0;   /* the game's own frames so far (gt5p_unpark.cpp) */
static int s_flip_held = 0;
static LONG s_flip_last_vbl = 0;
/* GT5P_SHOW_EARLY (01.04 with more than four CPUs: 1, else 0, set in main.cpp; 0 off; 2 without the even pace; 3 follows GT5P_AB; 4 with ray tracing too): GT5 writes a picture, waits for the next vertical
 * blank and flips there; the picture has been finished for about 10 ms by then, and only at the flip does the renderer start on
 * it. With this on it is shown when the walker has read its last command (the marker cellGcmSetPrepareFlip leaves). To
 * keep the pace even it waits until the time after the blank by which 19 of 20 of the last 128 pictures were ready. The game's own
 * flip ends the wait, so a picture is never shown later than without this. Not with Unlock FPS, where the game flips as soon as it
 * is done and the wait would hold it at 60, and not with the 30 FPS cap, which spaces the pictures itself. When the renderer is
 * not free at that time the picture is left to the game's flip, and so are the next 60 to 480. Not while pictures are ray
 * traced: 10 to 29 pictures of 3,600 came more than 25 ms after the one before, against 0 and 1. */
extern "C" volatile long g_rsx_rt_takes;                      /* rsx_rt_dxr.h */
extern "C" volatile int g_gcm_show_early;                     /* cellGcmSys.c */
extern "C" int gcm_flip_is_early(void);
extern "C" int gcm_flip_early_waiting(void);
extern "C" int gcm_flip_early_leave(void);
extern "C" int rsx_d3d12_replay_busy(void);
extern "C" volatile long long g_ps3_vblank_q, g_ps3_vblank_period_q;
extern "C" volatile int g_ps3_ab;                             /* spu_coherency.c: the state of a GT5P_AB test */
extern "C" int g_gt5_patch_unlock_fps;                            /* gt5p_patches.cpp */
/* A picture was ray traced in the last half second. */
static bool show_early_traced(void)
{
    static long last; static LONG at;
    const long takes = g_rsx_rt_takes;                         /* counts the frames traced */
    if (takes != last) { last = takes; at = s_vbl_total; }
    return last && (LONG)(s_vbl_total - at) < 30;
}
static int s_show_early = -1;                                  /* read at the first flip: main.cpp sets the default */
static int s_early_rest, s_early_rest_len = 60;                /* pictures without it, after the renderer was not free in time */
/* 1: left to the game's own flip. */
static int show_early_pace(void)
{
    if (!gcm_flip_early_waiting()) return 0;
    static unsigned char ring[128], count[64]; static unsigned n; static double qms;
    if (!qms) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); qms = 1000.0 / (double)f.QuadPart; }
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    const long long v = g_ps3_vblank_q;
    const double ready = (double)(q.QuadPart - v) * qms, period = (double)g_ps3_vblank_period_q * qms;
    int b = (int)(ready * 2.0); b = b < 0 ? 0 : b > 63 ? 63 : b;                   /* half a millisecond each */
    if (n >= 128) count[ring[n & 127]]--;
    ring[n++ & 127] = (unsigned char)b; count[b]++;
    const unsigned have = n < 128 ? n : 128; unsigned seen = 0; int p = 0;
    while (p < 63 && (seen += count[p]) * 20 < have * 19) p++;
    const double at = s_show_early == 2 ? 0.0 : fmin((p + 1) * 0.5, period * 0.9);
    static HANDLE t = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    while (gcm_flip_early_waiting()) {
        QueryPerformanceCounter(&q);
        const double left = at - (double)(q.QuadPart - v) * qms;
        if (left <= 0.05 || left > 20.0) break;
        LARGE_INTEGER due; due.QuadPart = -(LONGLONG)(fmin(left, 1.0) * 10000.0);
        if (!t || !SetWaitableTimer(t, &due, 0, nullptr, nullptr, FALSE)) break;
        WaitForSingleObject(t, 2);
    }
    static int fine;
    if (rsx_d3d12_replay_busy()) {
        fine = 0; s_early_rest = s_early_rest_len; if (s_early_rest_len < 480) s_early_rest_len *= 2;
        return gcm_flip_early_leave();
    }
    if (++fine > 240) { fine = 0; s_early_rest_len = 60; }
    return 0;
}

/* A picture shown early has no refresh to spare: on a processor at its limit they come unevenly (four CPUs, crowded Monza:
 * 52 of 2,400 late, none without). About 12 of the last 200 more than 6 ms off the beat, or three refreshes skipped: the game's own flips for a
 * minute, longer each time it comes back in the same race. Where it runs well that count stays at 6 or below. Only while a
 * race is driven: loading and some menu pages have a pace of their own. */
extern "C" long long pad_milestone_age_ms(const char* label);
static void show_early_watch(void)
{
    static long long last; static double off, qms; static int calm, len = 3600;
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    if (!qms) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); qms = 1000.0 / (double)f.QuadPart; }
    const double gap = (double)(q.QuadPart - last) * qms, period = (double)g_ps3_vblank_period_q * qms;
    last = q.QuadPart;
    static float gaps[24]; static unsigned ng; gaps[ng++ % 24] = (float)gap;
    static int look, driven;
    if (--look <= 0) {                                         /* four times a second: this asks by name */
        look = 15;
        const long long start = pad_milestone_age_ms("RaceStart"), load = pad_milestone_age_ms("RaceLoad");
        const int now = start >= 3000 && (load < 0 || load > start);
        if (now && !driven) { s_early_rest = 0; len = 3600; calm = 0; }
        driven = now;
    }
    if ((s_show_early != 1 && s_show_early != 4) || !driven || !g_gcm_show_early || s_early_rest || gap > 200.0 || period <= 0.0) { off = 0.0; return; }
    /* A whole refresh skipped is what one sees: three within a second are enough. */
    off = off * 0.995 + (gap > period * 1.7 ? 5.0 : fabs(gap - period) > 6.0 ? 1.0 : 0.0);
    if (off <= 12.0) { if (++calm > 7200) len = 3600; return; }
    fprintf(stderr, "[show-early] pictures came unevenly: left to the game's flips for %d s; RaceStart %.1f s ago, period %.1f, last (ms)", len / 60,
            pad_milestone_age_ms("RaceStart") * 0.001, period);
    for (unsigned i = 0; i < 24; i++) fprintf(stderr, " %.0f", gaps[(ng + i) % 24]);
    fputc('\n', stderr);
    s_early_rest = len; off = 0.0; calm = 0;
    if (len < 14400) len *= 2;
}

/* 1: a held or newly reached flip may be presented now (it is taken). 0: no
 * flip is waiting, or it waits for its vblank (then the FIFO must not be
 * walked). *hold tells the two apart. */
static int flip_gate(int* hold)
{
    *hold = 0;
    const unsigned n = flip_interval();
    if (s_show_early < 0) { const char* e = getenv("GT5P_SHOW_EARLY"); s_show_early = e && *e ? atoi(e) : 0; }
    if (s_show_early) g_gcm_show_early = n == 1 && !g_gt5_patch_unlock_fps && !s_early_rest && (s_show_early != 3 || g_ps3_ab > 0) && (s_show_early == 4 || !show_early_traced());
    if (!s_flip_held && !cellGcm_take_flip_pending()) return 0;
    if (s_show_early && !s_flip_held && gcm_flip_is_early()) {
        /* The marker of a picture. Shown now, or at the game's flip: so always while none is shown early. */
        if (n == 1 && g_gcm_show_early) { if (show_early_pace()) return 0; }
        else if (gcm_flip_early_waiting() && gcm_flip_early_leave()) return 0;
    }
    if (n > 1 && (LONG)(s_vbl_total - s_flip_last_vbl) < (LONG)n) { s_flip_held = 1; *hold = 1; return 0; }
    s_flip_held = 0;
    s_flip_last_vbl = s_vbl_total;
    if (s_early_rest > 0) s_early_rest--;
    if (s_show_early > 0) show_early_watch();
    return 1;
}

/* GT5P_SIM_PRIO_BOOST (on; =0 off): when a presented frame exceeds its vblank
 * budget (catch-up tick: dvbl > flip_interval()), temporarily raise GT5's
 * simulation thread ("9qstY") to THREAD_PRIORITY_ABOVE_NORMAL so the 60 Hz
 * simulation loop maintains real-time pace on low-core CPUs where GT5P_FEW_CPUS
 * disables full guest priority mapping. Restores the saved base priority after
 * 120 on-cadence vblanks (~2 s). Never lowers any thread below NORMAL, so the
 * GT5P_FEW_CPUS cold-boot fix is preserved. */
static void sim_prio_catchup_tick(LONG vbl_now)
{
    static int enabled = -1;
    if (enabled < 0) {
        const char* e = getenv("GT5P_SIM_PRIO_BOOST");
        enabled = !(e && e[0] == '0');
    }
    if (!enabled) return;

    static LONG prev_vbl = 0;
    static LONG boost_until_vbl = 0;
    static int  boosted = 0;
    static int  saved_prio = THREAD_PRIORITY_NORMAL;
    static HANDLE sim_h = NULL;
    static uint32_t sim_tid = 0;

    if (prev_vbl == 0) { prev_vbl = vbl_now; return; }
    const LONG dvbl = vbl_now - prev_vbl;
    prev_vbl = vbl_now;

    const LONG budget = (LONG)flip_interval();
    if (dvbl > budget) boost_until_vbl = vbl_now + 180;

    const int want_boost = (vbl_now < boost_until_vbl);
    if (want_boost == boosted) return;

    if (!sim_h || (sim_tid && g_ppu_threads[sim_tid - 1].state == PPU_THREAD_STATE_FREE)) {
        sim_h = NULL;
        sim_tid = 0;
        for (int i = 0; i < PPU_THREAD_MAX; i++) {
            const ppu_thread_info* t = &g_ppu_threads[i];
            if (t->state != PPU_THREAD_STATE_FREE && t->host_thread &&
                strcmp(t->name, "9qstY") == 0) {
                sim_h = t->host_thread;
                sim_tid = (uint32_t)(i + 1);
                break;
            }
        }
    }
    if (!sim_h) return;

    if (want_boost) {
        int cur = GetThreadPriority(sim_h);
        if (cur == THREAD_PRIORITY_ERROR_RETURN) return;
        if (cur >= THREAD_PRIORITY_HIGHEST) return; /* never lower */
        saved_prio = cur;
        if (SetThreadPriority(sim_h, THREAD_PRIORITY_HIGHEST)) {
            boosted = 1;
            static int logged = 0;
            if (!logged) {
                logged = 1;
                fprintf(stderr, "[sim-prio] boosted 9qstY (tid=%u, base=%d -> HIGHEST) on catch-up tick (dvbl=%ld > %ld)\n",
                        sim_tid, saved_prio, (long)dvbl, (long)budget);
            }
        }
    } else {
        SetThreadPriority(sim_h, saved_prio);
        boosted = 0;
    }
}

extern "C" void gt5p_timing_vblank(void);   /* gt5p_guest_timing.cpp */
extern "C" int gt5p_timing_speed(void);
extern "C" void rsx_d3d12_set_present_hurry(int on);     /* libs/video/rsx_d3d12_backend.c */

/* The renderer's measure of the monitor (RSX_DISPLAY_LOCK): ns between vblanks, 0 = our own clock. */
extern "C" volatile LONG64 g_rsx_frame_period_ns;

static DWORD WINAPI vblank_thread(LPVOID p)
{
    fprintf(stderr, "[hostthread] vblank hosttid=%lu\n", (unsigned long)GetCurrentThreadId());
    ps3_name_thread(L"vblank");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    const double hz = *(const double*)p;
    LARGE_INTEGER qf; QueryPerformanceFrequency(&qf);
    const LONGLONG own = (LONGLONG)((double)qf.QuadPart / hz);
    LONGLONG period = own;
    const bool follow = hz > 59.9 && hz < 60.0;            /* a rate chosen by hand (62.5) is kept */
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    LONGLONG next = c.QuadPart + period;
    unsigned long long vbl_n = 0;
    for (;;) {
        /* Sleep to within 0.4 ms, then spin the remainder: the
         * high-resolution timer alone can wake a few hundred us late. The
         * spin is short because this thread outranks a pinned lane. */
        for (;;) {
            QueryPerformanceCounter(&c);
            const LONGLONG left = next - c.QuadPart;
            if (left <= 0) break;
            const LONGLONG left_100ns = left * 10000000 / qf.QuadPart;
            if (left_100ns > 6000 && timer) {
                LARGE_INTEGER due; due.QuadPart = -(left_100ns - 4000);
                SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
                WaitForSingleObject(timer, INFINITE);
            } else if (left_100ns > 15000) Sleep(1);
            else YieldProcessor();
        }
        if (follow) {
            const LONG64 ns = InterlockedCompareExchange64(&g_rsx_frame_period_ns, 0, 0);
            const LONGLONG q = ns > 0 ? (LONGLONG)((double)ns * 1e-9 * (double)qf.QuadPart) : 0;
            period = q > own - own / 100 && q < own + own / 100 ? q : own;
        }
        cellGcmTickVBlank();
        if (++vbl_n % flip_interval() == 0) cellGcmTickFlip();
        InterlockedIncrement(&s_vbl_ticks);
        InterlockedIncrement(&s_vbl_total);
        ps3_tl('V', 0, 0);
        const LONG speed = g_gt5p_game_speed;
        const int load = gt5p_timing_speed();                              /* faster while a load waits */
        /* A race's load is a number of pictures, not of refreshes: they do not wait for the monitor either.
         * GT5P_LOAD_UNSYNCED=0: they do, as before. */
        static const bool unsynced = [] { const char* e = getenv("GT5P_LOAD_UNSYNCED"); return !(e && *e == '0'); }();
        if (unsynced) rsx_d3d12_set_present_hurry(load > 1);
        const LONGLONG div = speed > 1 && speed <= 3 && speed > load ? speed : load;
        next += div > 1 ? period / div : period;
        QueryPerformanceCounter(&c);
        if (c.QuadPart - next > 6 * period) next = c.QuadPart + period;   /* suspended: resync */
        gt5p_timing_vblank();
    }
}

static DWORD WINAPI present_thread(LPVOID)
{
    fprintf(stderr, "[hostthread] present hosttid=%lu\n", (unsigned long)GetCurrentThreadId());
    ps3_name_thread(L"present");
    gt5p_start_sampler();
    if (walker_mask()) walker_affinity_apply();
    else if (host_avoid_mask()) SetThreadAffinityMask(GetCurrentThread(), host_avoid_mask());
    const char* title = getenv("PS3_TITLE");
    if (!title || !*title) title = GT5P_DEFAULT_WINDOW_TITLE;

    /* PS3_HEADLESS=1: no window (RDP / unattended runs), but the vblank and
     * flip clock and the FIFO drain still run, so the guest sees the same
     * timing it would with a display. */
    const int headless = getenv("PS3_HEADLESS") != NULL;
    int rsx_ok = !headless && (backend_init(title) == 0);
    fprintf(stderr, "[rsx] backend init %s\n",
            headless ? "skipped -- headless" : rsx_ok ? "OK -- window open" : "FAILED");
    const char* window_icon = getenv("GT5P_WINDOW_ICON");
    if (rsx_ok && (!window_icon || strcmp(window_icon, "0"))) EnumWindows(apply_project_icon, 0);
    const int drain = rsx_ok || headless;

    /* GT5P_PRESENT_PROF=1: every 5 s, where this thread's time went. */
    const int prof = getenv("GT5P_PRESENT_PROF") != nullptr;
    LARGE_INTEGER qf; QueryPerformanceFrequency(&qf);
    double p_vbl = 0, p_flip = 0, p_pres = 0, p_fifo = 0, p_pump = 0, p_wait = 0;
    unsigned p_ticks = 0, p_pres_n = 0, p_pres_total = 0;
    ULONGLONG p_last = GetTickCount64();
    /* Running totals of the same, never reset, for the profiler view
     * (gt5p_profview.cpp), which takes the difference at each present. */
    double c_p_vbl = 0, c_p_flip = 0, c_p_pres = 0, c_p_fifo = 0, c_p_pump = 0, c_p_wait = 0;
/* PS3_TIMELINE also gets each present (P) and FIFO walk (R), with its length. */
#define PROF_T(acc, stmt) do { LARGE_INTEGER a_, b_; QueryPerformanceCounter(&a_); stmt; QueryPerformanceCounter(&b_); double d_ = (double)(b_.QuadPart - a_.QuadPart) / qf.QuadPart; acc += d_; c_##acc += d_;     if (g_tl_on && (&acc == &p_pres || &acc == &p_fifo)) ps3_tl_rec(&acc == &p_pres ? 'P' : 'R', 0, (uint32_t)(d_ * 1e6)); } while (0)
    /* The walk's own CPU time beside its wall time: thread cycles over a
     * calibrated cycle rate. A walk whose CPU time is well under its wall
     * time was descheduled or blocked inside the backend; the timeline's R
     * event carries both (a = CPU us, b = wall us). */
    double p_fifo_cpu = 0, f_walk = 0, f_walk_cpu = 0;
    double cyc_per_s = 0;
    { LARGE_INTEGER a, b; ULONG64 ca = 0, cb = 0;
      QueryPerformanceCounter(&a); QueryThreadCycleTime(GetCurrentThread(), &ca);
      do { QueryPerformanceCounter(&b); } while ((double)(b.QuadPart - a.QuadPart) / qf.QuadPart < 0.02);
      QueryThreadCycleTime(GetCurrentThread(), &cb);
      cyc_per_s = (double)(cb - ca) / ((double)(b.QuadPart - a.QuadPart) / qf.QuadPart); }
    /* The cycle query is a system call per walk (3% of the walker when
     * always on): only when something reads the result. */
    const bool walk_cpu = prof || getenv("GT5P_FRAME_LOG") != nullptr;
    auto walk_fifo = [&]() {
        LARGE_INTEGER a, b; ULONG64 ca = 0, cb = 0;
        const bool cyc = walk_cpu || g_tl_on;
        QueryPerformanceCounter(&a); if (cyc) QueryThreadCycleTime(GetCurrentThread(), &ca);
        cellGcm_rsx_process_fifo();
        if (cyc) QueryThreadCycleTime(GetCurrentThread(), &cb); QueryPerformanceCounter(&b);
        const double d = (double)(b.QuadPart - a.QuadPart) / qf.QuadPart;
        const double cpu = cyc_per_s > 0 ? (double)(cb - ca) / cyc_per_s : 0;
        p_fifo += d; c_p_fifo += d; p_fifo_cpu += cpu;
        if (g_tl_on) ps3_tl_rec('R', (uint32_t)(cpu * 1e6), (uint32_t)(d * 1e6));
        f_walk += d; f_walk_cpu += cpu;
    };
    /* GT5P_FRAME_LOG=<path>: one line per presented frame -- wall-clock time
     * (Unix ms), then the FIFO walk's wall and CPU ms since the previous
     * present. scripts/test/race.ps1 -FrameTest reads it for frame-time
     * statistics over its sampling window. */
    FILE* frame_log = nullptr;
    if (const char* e = getenv("GT5P_FRAME_LOG")) {
        frame_log = fopen(e, "w");
        if (frame_log) setvbuf(frame_log, nullptr, _IOFBF, 1 << 16);
    }
    unsigned frame_log_n = 0;
    auto log_frame = [&]() {
        if (!frame_log) return;
        FILETIME ft; GetSystemTimePreciseAsFileTime(&ft);
        const unsigned long long t = ((unsigned long long)ft.dwHighDateTime << 32 | ft.dwLowDateTime);
        const double unix_ms = (double)(t - 116444736000000000ull) / 10000.0;
        fprintf(frame_log, "%.3f,%.3f,%.3f%c", unix_ms, f_walk * 1e3, f_walk_cpu * 1e3, 10);
        f_walk = f_walk_cpu = 0;
        if (++frame_log_n % 30 == 0) fflush(frame_log);
    };
    if (rsx_ok) { gt5p_start_profview(); gt5p_start_settings_ui(); gt5p_start_shader_indicator(); gt5p_start_fpshud(); }
    if (s_startup_ready) {
        if (rsx_ok) {
            gt5p_disc_shaders_run();
            gt5p_disc_pipelines_run();
            if (s_startup_warm) { rsx_d3d12_backend_prepare_library(); rsx_d3d12_backend_prewarm(); }
        }
        else fprintf(stderr, "[shader-warmup] skipped: standard windowed D3D12 backend required\n");
        SetEvent(s_startup_ready);
    }


    /* GT5P_PRESENT_SLEEP=<ms>: the outer cadence, 1 by default (4 until
     * Phase 59). The FIFO is only walked once per pass, so the sleep is time
     * the guest's command rings are not drained. Once the walk itself got
     * short, the 4 ms gaps between walks were where the SPU render jobs
     * waited for ring space: 27.4 to about 28.3 fps at 1 ms, for no more CPU
     * on this thread (0 spins a core for the same rate). */
    const char* sl = getenv("GT5P_PRESENT_SLEEP");
    const DWORD outer_sleep = sl ? (DWORD)atoi(sl) : 1;

    /* The sleep waits on the walker's kick event: a fence poll, or an SPU
     * write to the block the walker is parked at (Phase 60), ends it early.
     * GCM_FIFO_KICK=0 / GCM_WALK_WAKE=0 undo those. */
    /* GT5P_VBLANK_HZ=<hz>: the vblank rate, 59.94 by default (the console's
     * NTSC rate). It was a 16 ms step from GetTickCount64, 62.5 Hz, so the
     * two vblanks a 30 fps frame has came to 32.0 ms instead of 33.4: a
     * dealer page whose render pass took 31 ms flipped between two and three
     * vblanks (Phase 60). 62.5 gives the old clock (a 31.25 fps ceiling). */
    double vbl_hz = 59.94;
    if (const char* e = getenv("GT5P_VBLANK_HZ")) { double h = atof(e); if (h >= 10 && h <= 240) vbl_hz = h; }
    const LONGLONG vbl_period = (LONGLONG)((double)qf.QuadPart / vbl_hz);
    auto qpc_now = []() { LARGE_INTEGER c; QueryPerformanceCounter(&c); return c.QuadPart; };
    LONGLONG next_tick = qpc_now();
    const int vbl_thread = vblank_thread_on();
    if (vbl_thread) {
        static double hz; hz = vbl_hz;
        HANDLE vt = CreateThread(NULL, 64 * 1024, vblank_thread, &hz, 0, NULL);
        if (vt) CloseHandle(vt);
        else fprintf(stderr, "[GT5P] could not start the vblank thread\n");
    }
    for (;;) {
        renderer_failure_check();
        PROF_T(p_wait, cellGcm_fifo_kick_wait(outer_sleep));
        ps3_tl_tick();
        ULONGLONG now = GetTickCount64();
        const LONGLONG now_q = qpc_now();

        /* Catch up on missed ticks, but not for longer than 100 ms at a
         * time: when one tick's work takes more than its 16 ms the backlog
         * never clears, and running 240 of them back to back kept this
         * thread away from the message pump for so long that Windows marked
         * the window "not responding". With the vblank thread this loop
         * only counts its ticks; the drain below presents and walks. */
        int fired = 0;
        if (vbl_thread) {
            p_ticks += (unsigned)InterlockedExchange(&s_vbl_ticks, 0);
            next_tick = now_q + vbl_period;
        }
        while (!vbl_thread && now_q - next_tick >= 0 && fired < 240) {
            PROF_T(p_vbl, cellGcmTickVBlank());
            { static unsigned long long n_; if (++n_ % flip_interval() == 0) PROF_T(p_flip, cellGcmTickFlip()); }
            InterlockedIncrement(&s_vbl_total);
            int held = 0;
            if (rsx_ok && flip_gate(&held)) {
                sim_prio_catchup_tick(s_vbl_total);
                PROF_T(p_pres, backend_present()); p_pres_n++; p_pres_total++; InterlockedIncrement(&g_gt5p_frames); log_frame();
                gt5p_fpshud_frame();
                gt5p_autodetail_frame();
                gt5p_ab_frame();
                gt5p_pacelog_frame();
                gt5p_rt_save_frame();
                gt5p_pv_frame(c_p_fifo, c_p_pres, c_p_pump, c_p_vbl, c_p_flip, c_p_wait);
                gt5p_achievements_frame();
                if (g_gt5p_game_speed > 1) gt5p_achievements_casual("speedhack");
            }
            if (drain && !held)
                walk_fifo();
            next_tick += g_gt5p_game_speed > 1 && g_gt5p_game_speed <= 3 ? vbl_period / g_gt5p_game_speed : vbl_period;
            fired++; p_ticks++;
            if (GetTickCount64() - now >= 100) { fired = 240; break; }
        }
        if (fired >= 240)
            next_tick = qpc_now();   /* fell behind -- resync */

        dump_threads();
        renderer_failure_check();
        stall_dump_check(rsx_d3d12_backend_present_count(), rsx_d3d12_backend_present_suspended());

        /* Drain again at the outer cadence: titles fence every render pass on
         * an RSX label the drain writes, and waiting a full 16 ms per fence
         * paces the guest to single-digit fps. */
        if (drain) {
            int held = 0;
            if (flip_gate(&held) && rsx_ok) {
                sim_prio_catchup_tick(s_vbl_total);
                PROF_T(p_pres, backend_present()); p_pres_n++; p_pres_total++; InterlockedIncrement(&g_gt5p_frames); log_frame();
                gt5p_fpshud_frame();
                gt5p_autodetail_frame();
                gt5p_ab_frame();
                gt5p_pacelog_frame();
                gt5p_rt_save_frame();
                gt5p_pv_frame(c_p_fifo, c_p_pres, c_p_pump, c_p_vbl, c_p_flip, c_p_wait);
                gt5p_achievements_frame();
                if (g_gt5p_game_speed > 1) gt5p_achievements_casual("speedhack");
            }
            if (!held) walk_fifo();
        }
        if (rsx_ok) {
            int closed = 0;
            PROF_T(p_pump, closed = backend_pump());
            if (closed != 0)
                rsx_ok = 0;           /* window closed */
        }
        if (prof && GetTickCount64() - p_last >= 5000) {
            /* The GPU's own time per frame (RSX_GPU_TIME in the backend). */
            const long gn = g_rsx_gpu_n;
            const double gavg = gn ? g_rsx_gpu_ms_sum / gn : 0.0, gmax = g_rsx_gpu_ms_max;
            g_rsx_gpu_ms_sum = 0; g_rsx_gpu_ms_max = 0; g_rsx_gpu_n = 0;
            fprintf(stderr, "[present-prof] 5 s: ticks=%u presents=%u | vblank %.2fs flip %.2fs "
                            "present %.2fs fifo %.2fs (cpu %.2fs) pump %.2fs | gpu %.2f ms avg %.2f max\n",
                    p_ticks, p_pres_n, p_vbl, p_flip, p_pres, p_fifo, p_fifo_cpu, p_pump, gavg, gmax);
            p_vbl = p_flip = p_pres = p_fifo = p_pump = p_wait = p_fifo_cpu = 0; p_ticks = p_pres_n = 0;
            p_last = GetTickCount64();
        }
    }
}

extern "C" void gt5p_start_present_thread(void)
{
    if (getenv("GT5P_NO_PRESENT")) {
        printf("[GT5P] GT5P_NO_PRESENT: headless, no present thread\n");
        return;
    }
    host_avoid_publish();
    const char* warm = getenv("RSX_SHADER_WARMUP");
    s_startup_warm = warm && !strcmp(warm, "1");
    /* The disc shader pass (gt5p_disc_shaders.cpp) runs behind the same barrier, before the game starts;
     * it returns at once when its work is done (GT5P_DISC_SHADERS=0 off). */
    const char* disc = getenv("GT5P_DISC_SHADERS");
    const char* profile = getenv("GT5P_DISC_PIPELINES");
    const char* rpred = getenv("GT5P_RACE_PIPELINES");
    const char* rpred_rt = getenv("RSX_RACE_PREDICT");
    const bool race_pred = (rpred && rpred[0] == '1') || (rpred_rt && rpred_rt[0] == '1');
    if (s_startup_warm || !disc || strcmp(disc, "0") || race_pred ||
        (profile && (!strcmp(profile, "1") || !strcmp(profile, "2")))) {
        s_startup_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!s_startup_ready) fprintf(stderr, "[shader-warmup] startup barrier unavailable; skipping preload\n");
    }
    HANDLE thread = CreateThread(NULL, 4u * 1024 * 1024, present_thread, NULL, 0, NULL);
    if (!thread) {
        if (s_startup_ready) { CloseHandle(s_startup_ready); s_startup_ready = nullptr; }
        fprintf(stderr, "[GT5P] could not start present thread\n"); return;
    }
    CloseHandle(thread);
    if (s_startup_ready) {
        WaitForSingleObject(s_startup_ready, INFINITE);
        CloseHandle(s_startup_ready); s_startup_ready = nullptr;
    }
    printf("[GT5P] present thread started (60 Hz vblank/flip ticker)\n");
}
