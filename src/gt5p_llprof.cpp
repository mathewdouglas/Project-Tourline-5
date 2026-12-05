/* Lock-line probe window controller (diagnostic, default off, private builds only; not in CMakeLists).
 *
 * GT5P_LLPROF=<on|off>, GT5P_LLPROF_CLOCK=<hex EA of the big-endian replay clock word> (required),
 * GT5P_LLPROF_ARM (milestone, default RaceStart), GT5P_LLPROF_WINDOW=<start ms>,<len ms> (default 12000,3000),
 * GT5P_LLPROF_OUT=<file> (the dump; without it only the two log lines).
 *
 * Nothing is read from guest memory before the arm milestone; the first clock reading after it must be at most
 * 2000 ms (the replay's onset) and the clock may never go back (src/gt5p_prio_screen_core.h's ps_step, one
 * clip). At the window start it records QPC, TSC, process CPU and every thread's CPU time and cycles, then (mode
 * "on" only) arms the runtime probe (spu_llprof_set, patches/experiments/lockline-prof). At the window end it
 * disarms first, records the same, waits for in-flight acquisitions to fold (bounded), and writes the dump. Mode
 * "off" takes the same snapshots without arming: the same-executable probe-off control. The controller thread
 * never takes g_lockline. */
#include <windows.h>
#include <tlhelp32.h>
#include <intrin.h>
#include <stdio.h>
#include <vector>
#include "gt5p_prio_screen_core.h"
#include "gt5p_llprof_core.h"
#include "vm.h"

extern "C" int pad_milestone_reached(const char* name);
extern "C" void spu_llprof_set(int on);
extern "C" LlpThread* spu_llprof_table(long* n, long* unslotted, int* size);

namespace {
PsOpts g_o;
int g_on = 0;
char g_out[512];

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
    std::vector<ThrCpu> thr;
};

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
    LARGE_INTEGER q; QueryPerformanceCounter(&q); s->qpc = q.QuadPart;
    s->tsc = __rdtsc();
}

void log_line(const char* what, const Snap& s)
{
    fprintf(stderr, "[llprof] %s replay_ms=%lld qpc=%lld tsc=%llu mode=%s proc_cpu_ms=%llu threads=%zu\n", what,
            (long long)s.clock, s.qpc, s.tsc, g_on ? "on" : "off", s.proc100ns / 10000, s.thr.size());
    fflush(stderr);
}

void dump(const Snap& a, const Snap& b, int settled, long n, long unslotted, const std::vector<LlpThread>& tab)
{
    if (!g_out[0]) return;
    FILE* f = fopen(g_out, "w");
    if (!f) { fprintf(stderr, "[llprof] cannot write %s\n", g_out); return; }
    LARGE_INTEGER qf; QueryPerformanceFrequency(&qf);
    const double secs = (double)(b.qpc - a.qpc) / (double)qf.QuadPart;
    fprintf(f, "H mode=%s start_ms=%lld end_ms=%lld qpf=%lld qpc0=%lld qpc1=%lld tsc0=%llu tsc1=%llu tsc_hz=%.0f "
               "proc0_100ns=%llu proc1_100ns=%llu base=%llx slots=%ld unslotted=%ld settled=%d sizeof=%d\n",
            g_on ? "on" : "off", (long long)a.clock, (long long)b.clock, qf.QuadPart, a.qpc, b.qpc, a.tsc, b.tsc,
            secs > 0 ? (double)(b.tsc - a.tsc) / secs : 0.0, a.proc100ns, b.proc100ns,
            (unsigned long long)(uintptr_t)GetModuleHandleW(NULL), n, unslotted, settled, (int)sizeof(LlpThread));
    for (const ThrCpu& r1 : b.thr) {
        for (const ThrCpu& r0 : a.thr) if (r0.tid == r1.tid)
            fprintf(f, "C %lu %llu %llu\n", r1.tid, r1.t100ns - r0.t100ns, r1.cyc - r0.cyc);
    }
    for (long i = 0; i < (long)tab.size(); i++) {
        const LlpThread& t = tab[i];
        fprintf(f, "T %ld %u %llu %llu %llu %llu %llu %llu\n", i, t.tid, t.entered, t.n, t.n_cont, t.transitions,
                t.site_overflow, t.pair_overflow);
        for (int j = 0; j <= LLP_SITES; j++) {
            const LlpSite& s = j < LLP_SITES ? t.s[j] : t.over;
            if (!s.n) continue;
            fprintf(f, "S %u %llx %u %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu |", t.tid,
                    j < LLP_SITES ? s.site : 0ull, s.wid1, s.n, s.n_cont, s.spins, s.yields, s.sleeps, s.hold,
                    s.hold_max, s.wait, s.wait_max, s.cyc_upper, s.cyc_lower);
            for (int k = 0; k < LLP_HB; k++) fprintf(f, " %u", s.hh[k]);
            fprintf(f, " |");
            for (int k = 0; k < LLP_HB; k++) fprintf(f, " %u", s.wh[k]);
            fprintf(f, "\n");
        }
        for (int j = 0; j < LLP_PAIRS; j++)
            if (t.p[j].n) fprintf(f, "P %u %llx %llx %llu %llu\n", t.tid, t.p[j].site, t.p[j].blk_site, t.p[j].n, t.p[j].wait);
        const uint64_t nb = t.bt_n < LLP_BT ? t.bt_n : LLP_BT;
        for (uint64_t j = 0; j < nb; j++) {
            const LlpBt& x = t.bt[j];
            fprintf(f, "B %u %llx %u %u %llu %llx %llx %llx %llx\n", t.tid, x.site, x.wid1, x.contended, x.tsc,
                    x.frame[0], x.frame[1], x.frame[2], x.frame[3]);
        }
    }
    fclose(f);
}

DWORD WINAPI llp_thread(void*)
{
    while (!pad_milestone_reached(g_o.arm)) Sleep(20);
    PsState s; ps_init(&s);
    char why[160];
    Snap a, b;
    int started = 0;
    for (;;) {
        const int64_t c = read_clock();
        const int r = ps_step(&g_o, &s, c, why, sizeof why);
        if (r == PS_SWITCH && !started) {
            snap(&a, c);
            if (g_on) spu_llprof_set(1);
            started = 1;
            log_line("start", a);
        } else if (r == PS_END || r == PS_FAIL) {
            if (g_on) spu_llprof_set(0);
            snap(&b, c);
            if (r == PS_FAIL || !started) {
                fprintf(stderr, "[llprof] stopped: %s\n", r == PS_FAIL ? why : "window skipped (clock jumped past it)");
                return 0;
            }
            log_line("end", b);
            long n = 0, uns = 0; int size = 0;
            LlpThread* tab = spu_llprof_table(&n, &uns, &size);
            int settled = 0;
            for (int w = 0; w < 200 && !settled; w++) {   /* in-flight armed acquisitions fold, at most 2 s */
                settled = 1;
                for (long i = 0; i < n; i++)
                    if (tab[i].busy || tab[i].entered != tab[i].n) settled = 0;
                if (!settled) Sleep(10);
            }
            std::vector<LlpThread> copy(tab, tab + n);
            fprintf(stderr, "[llprof] dumped slots=%ld unslotted=%ld settled=%d\n", n, uns, settled);
            dump(a, b, settled, n, uns, copy);
            return 0;
        }
        Sleep(1);
    }
}

struct Start {
    Start()
    {
        const char* m = getenv("GT5P_LLPROF");
        if (!m || !*m) return;
        if (!strcmp(m, "on")) g_on = 1;
        else if (strcmp(m, "off")) { fprintf(stderr, "[llprof] invalid, off: GT5P_LLPROF must be on or off\n"); return; }
        /* One clip = the window; mode/phase of the priority screen are not used. */
        const char* w = getenv("GT5P_LLPROF_WINDOW");
        char clips[64];
        unsigned st = 12000, ln = 3000; char tail;
        if (w && *w && (sscanf(w, "%u,%u%c", &st, &ln, &tail) != 2 || !ln)) {
            fprintf(stderr, "[llprof] invalid, off: GT5P_LLPROF_WINDOW must be <start>,<len>\n"); return;
        }
        snprintf(clips, sizeof clips, "%u,%u,1", st, ln);
        char err[160] = "";
        const int k = ps_parse("x:noop:0", getenv("GT5P_LLPROF_CLOCK"), getenv("GT5P_LLPROF_ARM"), clips, &g_o, err, sizeof err);
        if (k <= 0) { fprintf(stderr, "[llprof] invalid, off: %s\n", k < 0 ? err : "unset"); return; }
        const char* o = getenv("GT5P_LLPROF_OUT");
        if (o && strlen(o) < sizeof g_out) strcpy(g_out, o);
        fprintf(stderr, "[llprof] armed on '%s': mode %s clock %08X window %u+%u out '%s'\n", g_o.arm, g_on ? "on" : "off",
                g_o.clock_ea, g_o.start, g_o.len, g_out);
        HANDLE h = CreateThread(NULL, 0, llp_thread, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
} g_start;
}
