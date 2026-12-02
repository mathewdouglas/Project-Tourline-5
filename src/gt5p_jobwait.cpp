/* Job-list wait recorder (diagnostic, default off, private builds only; not in CMakeLists).
 *
 * GT5P_JOBWAIT=<on|off>, GT5P_JOBWAIT_CLOCK=<hex EA of the big-endian replay clock word> (required),
 * GT5P_JOBWAIT_ARM (milestone, default RaceStart), GT5P_JOBWAIT_WINDOW=<start ms>,<len ms> (default 12000,3000),
 * GT5P_JOBWAIT_OUT=<file> (the dump; <file>.rows and <file>.jobs hold the binary event arrays),
 * GT5P_JOBWAIT_ROWS=<max row events> (default 600000), GT5P_JOBWAIT_JOBS=<max job events> (default 300000).
 *
 * Window: nothing is read from guest memory before the arm milestone; the first clock reading after it must be at
 * most 2000 ms and the clock may never go back (src/gt5p_prio_screen_core.h's ps_step, one clip). Both modes take
 * the same snapshots at the window edges (QPC, TSC, process CPU, every thread's CPU and cycles) and sample the
 * renderer's existing per-frame GPU timestamp result (g_rsx_gpu_n / g_rsx_gpu_ms_last, RSX_GPU_TIME) once a
 * millisecond. Mode "on" also, for the window only:
 *   - watches every SPURS workload's WWS job-list header line (spu_coh_watch_line): each committed write is
 *     copied (+0x30..+0x7F) with its TSC, writer thread and workload; a per-SPU in-flight marker that moves to a
 *     job index has that job's list entry and descriptor+0x10 (code EA) read, from committed pages only;
 *   - arms the spin hook (src/gt5p_spin.cpp built with GT5P_JOBWAIT_HOOK): a gt5p_spin_pause call from the
 *     lifted loop func_00C350C0 (the 0x00C3503C job-list wait) records the wait's identity (object, queue,
 *     header, row, target, generations, three guest callers) and, after the call returns, evaluates the guest's
 *     own exit predicate on the same bytes (src/gt5p_jobwait_core.h). Calls from other spin sites are counted.
 * Hooks only read guest memory, never write it, take no lock and do not allocate; the line callback runs under
 * the lock-line lock the runtime already holds there, copies 80 bytes and, on a marker change, may make one
 * VirtualQuery for a page it has not seen before. The controller thread never takes g_lockline except to
 * (un)register the watches. */
#include <windows.h>
#include <tlhelp32.h>
#include <intrin.h>
#include <stdio.h>
#include <vector>
#include "gt5p_prio_screen_core.h"
#include "gt5p_jobwait_core.h"
#include "vm.h"

extern "C" int pad_milestone_reached(const char* name);
extern "C" uint32_t cellSpurs_wkl_hd_ea(uint32_t wid);
extern "C" int cellSpurs_cur_tid_wid(void);
extern "C" void spu_lockline_lock(void);
extern "C" void spu_lockline_unlock(void);
extern "C" void spu_coh_watch_line(uint32_t line, void (*fn)(uint32_t));
extern "C" void spu_coh_unwatch_line(uint32_t line, void (*fn)(uint32_t));
extern "C" volatile double g_rsx_gpu_ms_last, g_rsx_gpu_ms_sum;
extern "C" volatile long g_rsx_gpu_n;
struct ppu_context;
extern "C" __declspec(thread) ppu_context* g_active_ctx;
void func_00C350C0(ppu_context* ctx);   /* the lifted loop (generated code, C++ linkage) */

extern "C" volatile int g_jw_armed = 0;

namespace {
PsOpts g_o;
int g_on = 0, g_yield = 1;
unsigned g_rows_want, g_jobs_want;
char g_out[512];
uint64_t g_target_begin;
JwThread* s_thr;
volatile long s_nthr;
JwLines s_L;
volatile int s_lines_on;
uint32_t s_wid_hd[32];
unsigned long s_vq_calls;
unsigned char s_okpage[(0x100000000ull >> 12) / 8];   /* guest pages seen committed and readable */
thread_local int t_slot = -1;

bool page_ok(uint32_t ea, uint32_t len)
{
    for (uint64_t p = ea >> 12; p <= ((uint64_t)ea + len - 1) >> 12; p++) {
        if (s_okpage[p >> 3] & (1u << (p & 7))) continue;
        MEMORY_BASIC_INFORMATION mbi;
        s_vq_calls++;
        if (!VirtualQuery(vm_base + (p << 12), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT ||
            (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !mbi.Protect)
            return false;
        s_okpage[p >> 3] |= (unsigned char)(1u << (p & 7));
    }
    return true;
}

void line_cb(uint32_t line)   /* under the lock-line lock */
{
    if (!s_lines_on || !vm_base) return;
    jw_on_line(&s_L, line, vm_base, __rdtsc(), GetCurrentThreadId(), cellSpurs_cur_tid_wid(), page_ok);
}

JwThread* slot(void)
{
    if (t_slot >= 0) return &s_thr[t_slot];
    const long k = InterlockedIncrement(&s_nthr) - 1;
    if (k >= JW_THREADS) { t_slot = -2; return nullptr; }
    t_slot = (int)k;
    s_thr[k].tid = GetCurrentThreadId();
    s_thr[k].open = -1;
    return &s_thr[k];
}

uint64_t func_begin(void* ret)
{
    DWORD64 base = 0;
    PRUNTIME_FUNCTION f = RtlLookupFunctionEntry((DWORD64)ret, &base, nullptr);
    return f ? base + f->BeginAddress : 0;
}
}   // namespace

/* From gt5p_spin_pause (GT5P_JOBWAIT_HOOK builds): before the pause/yield/sleep. Returns a token for the post. */
extern "C" int gt5p_jobwait_pre(void* ret, uint32_t i)
{
    if (t_slot == -2) return -2;
    JwThread* t = slot();
    if (!t) return -2;
    t->busy = 1;
    MemoryBarrier();
    int k = -2;
    if (g_jw_armed) {
        const uint64_t b = func_begin(ret);
        jw_site_count(t, b);
        if (b != g_target_begin) t->other_calls++;
        else if (g_active_ctx && vm_base) {
            const uint64_t* g = (const uint64_t*)g_active_ctx;   /* ppu_context: gpr[32] first */
            k = jw_pre(t, vm_base, g[1], g[30], g[31], i, g_yield, __rdtsc());
        }
    }
    t->busy = 0;
    return k;
}

extern "C" void gt5p_jobwait_post(int k, uint32_t i)
{
    if (k < 0 || t_slot < 0) return;
    JwThread* t = &s_thr[t_slot];
    t->busy = 1;
    MemoryBarrier();
    if (g_jw_armed) jw_post(t, vm_base, k, i, g_yield, __rdtsc());
    t->busy = 0;
}

namespace {
int64_t read_clock(void)
{
    if (!vm_base) return -1;
    uint32_t v;
    memcpy(&v, vm_base + g_o.clock_ea, 4);
    return (int64_t)_byteswap_ulong(v);
}

struct ThrCpu { DWORD tid; unsigned long long t100ns; unsigned long long cyc; };
struct Snap {
    long long qpc; unsigned long long tsc, proc100ns; int64_t clock;
    long gpu_n; double gpu_sum;
    std::vector<ThrCpu> thr;
};
struct GpuSample { long long qpc; long n; double ms; };

unsigned long long ft(const FILETIME& f) { return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime; }

void snap(Snap* s, int64_t clock)
{
    s->clock = clock;
    s->thr.clear();
    const DWORD pid = GetCurrentProcessId();
    HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (h != INVALID_HANDLE_VALUE) {
        THREADENTRY32 te; te.dwSize = sizeof te;
        for (BOOL ok = Thread32First(h, &te); ok; ok = Thread32Next(h, &te)) {
            if (te.th32OwnerProcessID != pid) continue;
            HANDLE t = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, te.th32ThreadID);
            if (!t) continue;
            FILETIME c, e, k, u; ULONG64 cyc = 0;
            ThrCpu r = { te.th32ThreadID, 0, 0 };
            if (GetThreadTimes(t, &c, &e, &k, &u)) r.t100ns = ft(k) + ft(u);
            if (QueryThreadCycleTime(t, &cyc)) r.cyc = cyc;
            CloseHandle(t);
            s->thr.push_back(r);
        }
        CloseHandle(h);
    }
    FILETIME c, e, k, u;
    s->proc100ns = GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u) ? ft(k) + ft(u) : 0;
    s->gpu_n = g_rsx_gpu_n; s->gpu_sum = g_rsx_gpu_ms_sum;
    LARGE_INTEGER q; QueryPerformanceCounter(&q); s->qpc = q.QuadPart;
    s->tsc = __rdtsc();
}

void log_line(const char* what, const Snap& s)
{
    fprintf(stderr, "[jobwait] %s replay_ms=%lld qpc=%lld tsc=%llu mode=%s proc_cpu_ms=%llu threads=%zu gpu_n=%ld\n", what,
            (long long)s.clock, s.qpc, s.tsc, g_on ? "on" : "off", s.proc100ns / 10000, s.thr.size(), s.gpu_n);
    fflush(stderr);
}

void arm_lines(void)
{
    spu_lockline_lock();
    for (uint32_t wid = 0; wid < 32; wid++) {
        const uint32_t hd = cellSpurs_wkl_hd_ea(wid);
        if (hd < 0x10000u || hd >= 0xC0000000u || (hd & 127u)) continue;
        s_wid_hd[wid] = hd;
        int dup = 0;
        for (int i = 0; i < s_L.n; i++) if (s_L.l[i].ea == hd) dup = 1;
        if (dup || s_L.n >= JW_LINES) continue;
        JwLine& l = s_L.l[s_L.n++];
        l.ea = hd; memcpy(l.prev, vm_base + hd + 0x30, 80); l.init = 1;
        spu_coh_watch_line(hd, line_cb);
    }
    s_lines_on = 1;
    spu_lockline_unlock();
}

void disarm(int* settled)
{
    g_jw_armed = 0;
    MemoryBarrier();
    spu_lockline_lock();
    s_lines_on = 0;
    for (int i = 0; i < s_L.n; i++) spu_coh_unwatch_line(s_L.l[i].ea, line_cb);
    spu_lockline_unlock();
    *settled = 0;
    for (int w = 0; w < 200 && !*settled; w++) {   /* hooks in flight finish, at most 2 s */
        *settled = 1;
        const long n = s_nthr < JW_THREADS ? s_nthr : JW_THREADS;
        for (long i = 0; i < n; i++) if (s_thr[i].busy) *settled = 0;
        if (!*settled) Sleep(10);
    }
    const long n = s_nthr < JW_THREADS ? s_nthr : JW_THREADS;
    for (long i = 0; i < n; i++) jw_censor(&s_thr[i]);
}

void dump(const Snap& a, const Snap& b, int settled, const std::vector<GpuSample>& gs)
{
    if (!g_out[0]) return;
    FILE* f = fopen(g_out, "w");
    if (!f) { fprintf(stderr, "[jobwait] cannot write %s\n", g_out); return; }
    LARGE_INTEGER qf; QueryPerformanceFrequency(&qf);
    const double secs = (double)(b.qpc - a.qpc) / (double)qf.QuadPart;
    const unsigned long long img = (unsigned long long)(uintptr_t)GetModuleHandleW(NULL);
    const long nthr = s_nthr < JW_THREADS ? s_nthr : JW_THREADS;
    fprintf(f, "H mode=%s start_ms=%lld end_ms=%lld qpf=%lld qpc0=%lld qpc1=%lld tsc0=%llu tsc1=%llu tsc_hz=%.0f "
               "proc0_100ns=%llu proc1_100ns=%llu base=%llx target_rva=%llx yield=%d settled=%d threads=%ld "
               "rows=%u rows_drop=%u jobs=%u jobs_drop=%u deref_skip=%u unknown_line=%u vq=%lu lines=%d "
               "gpu_n0=%ld gpu_n1=%ld gpu_sum0=%.6f gpu_sum1=%.6f sz_row=%d sz_job=%d\n",
            g_on ? "on" : "off", (long long)a.clock, (long long)b.clock, qf.QuadPart, a.qpc, b.qpc, a.tsc, b.tsc,
            secs > 0 ? (double)(b.tsc - a.tsc) / secs : 0.0, a.proc100ns, b.proc100ns, img,
            g_target_begin ? g_target_begin - img : 0ull, g_yield, settled, nthr, s_L.rows_n, s_L.rows_drop,
            s_L.jobs_n, s_L.jobs_drop, s_L.deref_skip, s_L.unknown_line, s_vq_calls, s_L.n,
            a.gpu_n, b.gpu_n, a.gpu_sum, b.gpu_sum, (int)sizeof(JwRowEv), (int)sizeof(JwJobEv));
    for (uint32_t w = 0; w < 32; w++) if (s_wid_hd[w]) fprintf(f, "W %u %08X\n", w, s_wid_hd[w]);
    for (const ThrCpu& r1 : b.thr)
        for (const ThrCpu& r0 : a.thr) if (r0.tid == r1.tid)
            fprintf(f, "C %lu %llu %llu\n", r1.tid, r1.t100ns - r0.t100ns, r1.cyc - r0.cyc);
    for (const GpuSample& g : gs) fprintf(f, "G %lld %ld %.6f\n", g.qpc, g.n, g.ms);
    for (long i = 0; i < nthr; i++) {
        const JwThread& t = s_thr[i];
        fprintf(f, "T %ld %u %u %u %u %u %u\n", i, t.tid, t.n, t.over, t.cont_after_done, t.other_calls, t.site_over);
        for (int s = 0; s < JW_SITES; s++)
            if (t.site[s].begin) fprintf(f, "S %u %llx %llu\n", t.tid, t.site[s].begin - img, t.site[s].calls);
        for (uint32_t k = 0; k < t.n && k < JW_EPIS; k++) {
            const JwEpi& e = t.e[k];
            fprintf(f, "E %u %u %llu %llu %llu %llu %llu %08X %08X %08X %u %u %u %u %u %u %08X %08X %08X %u %u %u %u %u %u %u",
                    t.tid, k, e.t_first, e.t_last_pre, e.t_last_post, e.t_end, e.sleep_tsc, e.obj, e.queue, e.hd,
                    e.target, e.gen_obj, e.gen_q, e.ring, e.q, e.n_calls, e.caller[0], e.caller[1], e.caller[2],
                    e.n_pause, e.n_yield, e.n_sleep, e.end, e.left, e.bad, 0u);
            for (int h = 0; h < 8; h++) fprintf(f, " %u", e.row_first[h]);
            for (int h = 0; h < 8; h++) fprintf(f, " %u", e.row_end[h]);
            fprintf(f, "\n");
        }
    }
    fclose(f);
    char p[600];
    snprintf(p, sizeof p, "%s.rows", g_out);
    if ((f = fopen(p, "wb"))) { fwrite(s_L.rows, sizeof(JwRowEv), s_L.rows_n, f); fclose(f); }
    snprintf(p, sizeof p, "%s.jobs", g_out);
    if ((f = fopen(p, "wb"))) { fwrite(s_L.jobs, sizeof(JwJobEv), s_L.jobs_n, f); fclose(f); }
}

/* The tables are committed only when the window starts in mode on, never at process start: nothing is held while
 * the game boots, and a failed commit stops the recorder instead of arming it. */
bool alloc_tables(void)
{
    s_thr = (JwThread*)VirtualAlloc(NULL, sizeof(JwThread) * JW_THREADS, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    s_L.rows = (JwRowEv*)VirtualAlloc(NULL, sizeof(JwRowEv) * (size_t)g_rows_want, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    s_L.jobs = (JwJobEv*)VirtualAlloc(NULL, sizeof(JwJobEv) * (size_t)g_jobs_want, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!s_thr || !s_L.rows || !s_L.jobs) return false;
    s_L.rows_cap = g_rows_want; s_L.jobs_cap = g_jobs_want;
    for (int i = 0; i < JW_THREADS; i++) s_thr[i].open = -1;
    return true;
}

DWORD WINAPI jw_thread(void*)
{
    while (!pad_milestone_reached(g_o.arm)) Sleep(20);
    PsState s; ps_init(&s);
    char why[160];
    Snap a, b;
    std::vector<GpuSample> gs; gs.reserve(8192);
    long last_n = -1;
    int started = 0;
    for (;;) {
        const int64_t c = read_clock();
        const int r = ps_step(&g_o, &s, c, why, sizeof why);
        if (r == PS_SWITCH && !started) {
            snap(&a, c);
            if (g_on && !alloc_tables()) {
                fprintf(stderr, "[jobwait] stopped: no memory for the tables at the window start\n");
                return 0;
            }
            if (g_on) { arm_lines(); MemoryBarrier(); g_jw_armed = 1; }
            started = 1;
            last_n = a.gpu_n;
            log_line("start", a);
        } else if (r == PS_END || r == PS_FAIL) {
            int settled = 1;
            if (g_on) disarm(&settled);
            snap(&b, c);
            if (r == PS_FAIL || !started) {
                fprintf(stderr, "[jobwait] stopped: %s\n", r == PS_FAIL ? why : "window skipped (clock jumped past it)");
                return 0;
            }
            log_line("end", b);
            fprintf(stderr, "[jobwait] dumped settled=%d threads=%ld rows=%u/%u jobs=%u/%u gpu_samples=%zu\n", settled,
                    s_nthr, s_L.rows_n, s_L.rows_drop, s_L.jobs_n, s_L.jobs_drop, gs.size());
            dump(a, b, settled, gs);
            return 0;
        }
        if (started) {
            const long n = g_rsx_gpu_n;
            if (n != last_n && gs.size() < 8192) {
                LARGE_INTEGER q; QueryPerformanceCounter(&q);
                gs.push_back({ q.QuadPart, n, g_rsx_gpu_ms_last });
                last_n = n;
            }
        }
        Sleep(1);
    }
}

struct Start {
    Start()
    {
        const char* m = getenv("GT5P_JOBWAIT");
        if (!m || !*m) return;
        if (!strcmp(m, "on")) g_on = 1;
        else if (strcmp(m, "off")) { fprintf(stderr, "[jobwait] invalid, off: GT5P_JOBWAIT must be on or off\n"); return; }
        const char* w = getenv("GT5P_JOBWAIT_WINDOW");
        char clips[64];
        unsigned st = 12000, ln = 3000; char tail;
        if (w && *w && (sscanf(w, "%u,%u%c", &st, &ln, &tail) != 2 || !ln)) {
            fprintf(stderr, "[jobwait] invalid, off: GT5P_JOBWAIT_WINDOW must be <start>,<len>\n"); return;
        }
        snprintf(clips, sizeof clips, "%u,%u,1", st, ln);
        char err[160] = "";
        const int k = ps_parse("x:noop:0", getenv("GT5P_JOBWAIT_CLOCK"), getenv("GT5P_JOBWAIT_ARM"), clips, &g_o, err, sizeof err);
        if (k <= 0) { fprintf(stderr, "[jobwait] invalid, off: %s\n", k < 0 ? err : "unset"); return; }
        const char* o = getenv("GT5P_JOBWAIT_OUT");
        if (o && strlen(o) < sizeof g_out) strcpy(g_out, o);
        const char* y = getenv("GT5P_SPIN_YIELD");
        g_yield = !(y && *y == '0');
        unsigned rows = 600000, jobs = 300000;
        if (const char* e = getenv("GT5P_JOBWAIT_ROWS")) rows = (unsigned)atoi(e);
        if (const char* e = getenv("GT5P_JOBWAIT_JOBS")) jobs = (unsigned)atoi(e);
        g_rows_want = rows; g_jobs_want = jobs;
        g_target_begin = func_begin((void*)&func_00C350C0);
        const uint64_t img = (uint64_t)(uintptr_t)GetModuleHandleW(NULL);
        fprintf(stderr, "[jobwait] armed on '%s': mode %s clock %08X window %u+%u out '%s' target %llx (fn %llx) yield %d rows %u jobs %u\n",
                g_o.arm, g_on ? "on" : "off", g_o.clock_ea, g_o.start, g_o.len, g_out,
                g_target_begin ? g_target_begin - img : 0ull, (unsigned long long)((uintptr_t)&func_00C350C0 - img), g_yield, rows, jobs);
        if (g_on && g_target_begin != (uint64_t)(uintptr_t)&func_00C350C0)
            fprintf(stderr, "[jobwait] warning: func_00C350C0 is not a .pdata function start\n");
        HANDLE h = CreateThread(NULL, 0, jw_thread, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
} g_start;
}
