/* GT5P_PPROF=<start s>,<length s>: an instrumenting profiler for lifted PPU code, for
 * threads the in-process sampler cannot see (it under-reads busy non-lane threads).
 *
 * Spans come from three places:
 *  - lifted functions wrapped by scripts/diag/pprof_patch.py (a diagnostic build only:
 *    the patch rewrites generated/ and is restored afterwards), kind 0, id = guest address;
 *  - HLE imports, kind 1, id = NID, and lv2 syscalls, kind 2, id = number, through the
 *    runtime's hook (include/ps3emu/pprof.h).
 * Per host thread, each span's inclusive and exclusive TSC ticks, call counts and the
 * instrumented calls below it are summed into a per-thread table (no locks, no shared
 * cache lines). HLE and syscall spans also read the thread's own cycle count
 * (QueryThreadCycleTime) on entry and exit, so their wall time splits into CPU and
 * blocked; blocked time is carried up to every enclosing span. Caller -> callee edges
 * are kept as well. The armer reads each thread's cycle count at the window's start and
 * end, so the report can reconcile attributed time against the thread's real CPU time.
 *
 * Limits (stated in the report too): exclusive time of a lifted function includes any
 * preemption outside HLE/syscall spans; uninstrumented leaf functions (the patch skips
 * small call-free ones) count in their caller; a cross-fragment branch through the
 * trampoline runs after its function returned, so it counts under the caller; frames
 * entered before the window opened (a thread's main loop) are not spans, and their own
 * code shows only as unattributed thread time. The per-call cost of the probes is
 * measured at start (calibration) and printed; the report subtracts it.
 *
 * GT5P_PPROF_OUT (default scratch/pv/pprof.csv) receives the raw tables;
 * scripts/diag/pprof.py ranks them. */
#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "ps3emu/pprof.h"
volatile int g_gt5p_pp_on;
uint32_t gt5p_pp_enter(uint32_t addr);
void gt5p_pp_exit(uint32_t tok);
/* runtime: the guest thread whose stack holds ea, and the running context */
int ppu_thread_stack_owner(uint32_t ea, char* name, size_t n);
extern __declspec(thread) void* g_active_ctx;
}

namespace {
constexpr uint32_t TBITS = 15, TN = 1u << TBITS;        /* functions per thread */
constexpr uint32_t EBITS = 16, EN = 1u << EBITS;        /* edges per thread */
constexpr int DEPTH = 1024;

struct Fn {
    uint64_t key;               /* kind << 32 | id, 0 = empty */
    uint64_t calls, incl, excl, blocked, cpu;   /* cpu: cycles of outermost calls (cycle-reading spans) */
    uint64_t cpux;              /* cycles minus those of wrapped children */
    uint64_t desc;              /* instrumented spans below it (for probe-cost correction) */
    uint64_t kids;              /* direct instrumented children */
    uint32_t active, pad;
};
struct Edge { uint32_t parent, child; uint64_t calls, incl; };
struct Frame {
    uint32_t slot;
    uint32_t pad;
    uint64_t t0, child, blocked, desc, kids, q0, childq;
    void* sp;
    uint32_t serial;
};
/* Narrow mode's per-thread log of frame markers and root spans, in the thread's own
 * order: 'W' entering sys_cond_wait, 'F' leaving it, 'B'/'E' a root span begins/ends. */
struct LogEv { uint64_t qpc, qtc; uint32_t type, id; };
constexpr uint32_t LOGN = 1u << 16;
struct Thr {
    Fn fn[TN];
    LogEv log[LOGN];
    uint32_t nlog, lost_log;
    Edge edge[EN];
    Frame st[DEPTH];
    int depth;
    uint32_t serial;
    uint32_t host;
    char guest[64];
    uint64_t tsc0, q0, ft0;      /* at registration: TSC, cycle count, GetThreadTimes (100 ns) */
    uint64_t tsc1, q1, ft1;      /* at the window's close */
    uint64_t stale, overflow, lost_fn, lost_edge;
    Thr* next;
};

std::atomic<Thr*> s_threads{nullptr};
thread_local Thr* t_thr;

uint64_t thread_times(HANDLE h)
{
    FILETIME c, x, k, u;
    if (!GetThreadTimes(h, &c, &x, &k, &u)) return 0;
    return (((uint64_t)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((uint64_t)u.dwHighDateTime << 32) | u.dwLowDateTime);
}
/* Set when the window closes: spans still open then are not accounted, so the tables
 * stop changing at the moment each thread's end snapshot is taken. */
volatile int s_closed;

/* GT5P_PPROF_NARROW=1 (narrow mode, for a build with only a few wrapped functions):
 * spans use QueryPerformanceCounter for elapsed time and read the thread's cycle count
 * (kept in cycles: the report converts them with the thread's own cycles per CPU second
 * over the window, from GetThreadTimes); HLE, syscall and dispatch spans are off, and
 * sys_cond_wait entries/exits and the spans of GT5P_PPROF_ROOTS (hex addresses, default
 * 004CD73C,009AE104) go to the per-thread log. */
int s_narrow;
uint32_t s_roots[16]; int s_nroots;
inline uint64_t now()
{
    if (s_narrow) { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (uint64_t)q.QuadPart; }
    return __rdtsc();
}
inline bool is_root(uint64_t key)
{
    for (int i = 0; i < s_nroots; i++) if (key == s_roots[i]) return true;
    return false;
}

uint64_t qtc_self()
{
    ULONG64 c = 0; QueryThreadCycleTime(GetCurrentThread(), &c); return c;
}

Thr* thr()
{
    Thr* t = t_thr;
    if (__builtin_expect(t != nullptr, 1)) return t;
    t = (Thr*)VirtualAlloc(nullptr, sizeof(Thr), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!t) return nullptr;
    t->host = GetCurrentThreadId();
    t->tsc0 = now();
    t->q0 = qtc_self();
    t->ft0 = thread_times(GetCurrentThread());
    if (const uint64_t* c = (const uint64_t*)g_active_ctx)   /* gpr[1] is the guest sp */
        if (!ppu_thread_stack_owner((uint32_t)c[1], t->guest, sizeof t->guest)) t->guest[0] = 0;
    Thr* h = s_threads.load();
    do { t->next = h; } while (!s_threads.compare_exchange_weak(h, t));
    t_thr = t;
    return t;
}

uint32_t slot_of(Thr* t, uint64_t key)
{
    uint32_t h = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> (64 - TBITS));
    for (uint32_t i = 0; i < 64; i++) {
        Fn& f = t->fn[(h + i) & (TN - 1)];
        if (f.key == key) return (h + i) & (TN - 1);
        if (f.key == 0) { f.key = key; return (h + i) & (TN - 1); }
    }
    t->lost_fn++;
    return 0;                    /* slot 0 doubles as the overflow bucket */
}

void add_edge(Thr* t, uint32_t p, uint32_t c, uint64_t incl)
{
    const uint64_t k = ((uint64_t)p << 32) | c;
    uint32_t h = (uint32_t)((k * 0x9E3779B97F4A7C15ull) >> (64 - EBITS));
    for (uint32_t i = 0; i < 64; i++) {
        Edge& e = t->edge[(h + i) & (EN - 1)];
        if (e.calls && e.parent == p && e.child == c) { e.calls++; e.incl += incl; return; }
        if (!e.calls) { e.parent = p; e.child = c; e.calls = 1; e.incl = incl; return; }
    }
    t->lost_edge++;
}

/* A span's token is its stack index + 1 with a serial above it, so an exit always closes
 * its own frame: comparing host stack addresses at exit fails when the compiler turns the
 * exit probe into a tail jump. */
inline void log_ev(Thr* t, uint32_t type, uint32_t id, uint64_t qpc, uint64_t qtc)
{
    if (t->nlog >= LOGN) { t->lost_log++; return; }
    LogEv& e = t->log[t->nlog++];
    e.qpc = qpc; e.qtc = qtc; e.type = type; e.id = id;
}

inline uint32_t push(Thr* t, uint64_t key, void* sp, bool cyc)
{
    /* Frames at or below this one's host stack position are not its ancestors: their
     * exits were skipped (a longjmp). */
    while (t->depth > 0 && t->st[t->depth - 1].sp <= sp) {
        Frame& s = t->st[--t->depth];
        t->fn[s.slot].active--;
        t->stale++;
    }
    if (t->depth >= DEPTH) { t->overflow++; return 0; }
    Frame& f = t->st[t->depth++];
    f.slot = slot_of(t, key);
    t->fn[f.slot].active++;
    f.child = f.blocked = f.desc = f.kids = f.childq = 0;
    f.sp = sp;
    f.serial = ++t->serial & 0xFFFFFu;
    f.q0 = cyc ? qtc_self() : 0;
    f.t0 = now();
    if (s_narrow && is_root(key) && !s_closed) log_ev(t, 'B', (uint32_t)key, f.t0, f.q0);
    return (f.serial << 11) | (uint32_t)t->depth;
}

inline void pop(Thr* t, uint32_t tok, bool cyc)
{
    const uint64_t t1 = now();
    if (s_closed) return;
    const int d = (int)(tok & 0x7FFu);
    if (!tok || d > t->depth || t->st[d - 1].serial != (tok >> 11)) return;   /* already discarded */
    while (t->depth > d) {                    /* deeper frames whose exits were skipped */
        Frame& s = t->st[--t->depth];
        t->fn[s.slot].active--;
        t->stale++;
    }
    Frame& f = t->st[--t->depth];
    Fn& fn = t->fn[f.slot];
    const uint64_t incl = t1 - f.t0;
    uint64_t blocked = f.blocked;
    uint64_t c = 0;
    if (cyc) {
        const uint64_t q1 = qtc_self();
        c = q1 - f.q0;
        if (s_narrow && is_root(fn.key)) log_ev(t, 'E', (uint32_t)fn.key, t1, q1);
        if (fn.active == 1) fn.cpu += c;          /* outermost call only, as incl */
        fn.cpux += c > f.childq ? c - f.childq : 0;
        /* wall - cpu of an HLE/syscall span is its blocked time (callbacks inside it
         * are inside both); in narrow mode wall and cycles are different units and the
         * report does this with a measured conversion instead */
        blocked = !s_narrow && incl > c ? incl - c : 0;
    }
    fn.calls++;
    fn.active--;
    if (fn.active == 0) { fn.incl += incl; fn.blocked += blocked; fn.desc += f.desc; }
    fn.excl += incl - f.child;
    fn.kids += f.kids;
    if (t->depth > 0) {
        Frame& p = t->st[t->depth - 1];
        p.child += incl;
        p.childq += c;
        p.blocked += blocked;
        p.desc += f.desc + 1;
        p.kids++;
        add_edge(t, p.slot, f.slot, incl);
    }
}

int hle_hook(int phase, uint32_t kind, uint32_t id, int tok)
{
    Thr* t = thr();
    if (!t) return 0;
    if (s_narrow) {
        /* frame markers only: entering and leaving sys_cond_wait */
        if (kind == 2 && id == 107 && !s_closed) log_ev(t, (phase & 1) ? 'W' : 'F', id, now(), qtc_self());
        return 0;
    }
    /* phases 1/0: with the thread's cycle count (CPU vs blocked); 3/2: TSC only */
    if (phase & 1) return (int)push(t, ((uint64_t)kind << 32) | id, _AddressOfReturnAddress(), phase == 1);
    pop(t, (uint32_t)tok, phase == 0);
    return 0;
}

/* Dispatch timing target (see armer). */
extern "C" void ps3_indirect_call(void* ctx);
extern "C" void ppu_register_function(uint64_t addr, void (*fn)(void*));
volatile int s_disp_hits;
double s_disp_direct, s_disp_via;
__declspec(noinline) void disp_target(void*) { s_disp_hits = s_disp_hits + 1; }

/* Calibration: the same probe pattern the patch emits, on the armer thread. */
__declspec(noinline) void cal_body() { __nop(); }
/* (the probes are called directly: calibration never sets the shared g_gt5p_pp_on flag,
 * so no guest thread records anything before the window opens) */
__declspec(noinline) void cal_leaf() { const uint32_t k = gt5p_pp_enter(0xFFFFFF01u); cal_body(); gt5p_pp_exit(k); }
__declspec(noinline) void cal_parent(int n) { const uint32_t k = gt5p_pp_enter(0xFFFFFF02u); for (int i = 0; i < n; i++) cal_leaf(); gt5p_pp_exit(k); }

void dump(const char* path, double cal_self, double cal_parent_cost, double cal_total, double cal_plain,
          uint64_t tsc_end, double secs, uint64_t tsc_win)
{
    FILE* f = fopen(path, "w");
    if (!f) { fprintf(stderr, "[pprof] cannot write %s\n", path); return; }
    fprintf(f, "D,%.2f,%.2f\n", s_disp_via, s_disp_direct);
    { LARGE_INTEGER qf; QueryPerformanceFrequency(&qf);
      fprintf(f, "N,%d,%llu\n", s_narrow, (unsigned long long)qf.QuadPart); }
    fprintf(f, "C,%.2f,%.2f,%.2f,%.2f,%.6f,%llu\n", cal_self, cal_parent_cost, cal_total, cal_plain,
            secs, (unsigned long long)tsc_win);
    for (Thr* t = s_threads.load(); t; t = t->next) {
        if (!t->host) continue;
        HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, t->host);
        const ULONG64 q1 = t->q1; char name[96] = "";
        if (h) {
            PWSTR w = nullptr;
            if (SUCCEEDED(GetThreadDescription(h, &w)) && w) {
                WideCharToMultiByte(CP_UTF8, 0, w, -1, name, sizeof name, nullptr, nullptr);
                LocalFree(w);
            }
            CloseHandle(h);
        }
        for (char* c = name; *c; c++) if (*c == ',' || *c == '\n') *c = ' ';
        if (t->guest[0]) { strncat(name, name[0] ? "/" : "", sizeof name - strlen(name) - 1); strncat(name, t->guest, sizeof name - strlen(name) - 1); }
        for (char* c = name; *c; c++) if (*c == ',' || *c == 10) *c = ' ';
        fprintf(f, "T,%u,%s,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n", t->host, name,
                (unsigned long long)t->tsc0, (unsigned long long)tsc_end, (unsigned long long)t->q0,
                (unsigned long long)q1, (unsigned long long)t->stale, (unsigned long long)t->overflow,
                (unsigned long long)t->lost_fn, (unsigned long long)t->lost_edge,
                (unsigned long long)t->ft0, (unsigned long long)t->ft1);
        for (uint32_t i = 0; i < TN; i++) {
            const Fn& x = t->fn[i];
            if (!x.key || !x.calls) continue;
            fprintf(f, "F,%u,%u,%X,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n", t->host, (unsigned)(x.key >> 32),
                    (unsigned)x.key, (unsigned long long)x.calls, (unsigned long long)x.incl,
                    (unsigned long long)x.excl, (unsigned long long)x.blocked, (unsigned long long)x.cpu,
                    (unsigned long long)x.desc, (unsigned long long)x.kids, (unsigned long long)x.cpux);
        }
        for (uint32_t i = 0; i < EN; i++) {
            const Edge& e = t->edge[i];
            if (!e.calls) continue;
            const Fn& p = t->fn[e.parent]; const Fn& c = t->fn[e.child];
            fprintf(f, "E,%u,%u,%X,%u,%X,%llu,%llu\n", t->host, (unsigned)(p.key >> 32), (unsigned)p.key,
                    (unsigned)(c.key >> 32), (unsigned)c.key, (unsigned long long)e.calls, (unsigned long long)e.incl);
        }
        for (uint32_t i = 0; i < t->nlog; i++) {
            const LogEv& e = t->log[i];
            fprintf(f, "L,%u,%c,%X,%llu,%llu\n", t->host, (char)e.type, e.id,
                    (unsigned long long)e.qpc, (unsigned long long)e.qtc);
        }
        if (t->lost_log) fprintf(f, "X,%u,%u\n", t->host, t->lost_log);
    }
    fclose(f);
    fprintf(stderr, "[pprof] wrote %s\n", path);
}

DWORD WINAPI armer(LPVOID)
{
    const char* e = getenv("GT5P_PPROF");
    double start = 0, len = 0;
    if (!e || sscanf(e, "%lf,%lf", &start, &len) != 2 || len <= 0) return 0;
    { const char* nm = getenv("GT5P_PPROF_NARROW"); s_narrow = nm && *nm == '1'; }
    { const char* r = getenv("GT5P_PPROF_ROOTS");
      char buf[256]; snprintf(buf, sizeof buf, "%s", r && *r ? r : "004CD73C,009AE104");
      for (char* tok = strtok(buf, ","); tok && s_nroots < 16; tok = strtok(nullptr, ","))
          s_roots[s_nroots++] = (uint32_t)strtoul(tok, nullptr, 16); }
    Sleep((DWORD)(start * 1000.0));

    /* The runtime's indirect-call dispatch on its own, unprobed: a trivial target
     * registered at an address no lifted function uses, called through
     * ps3_indirect_call, against the same target called directly. */
    {
        alignas(64) static unsigned char ctxbuf[4096];
        const uint64_t tgt = 0x7FFFFF00u;
        memcpy(ctxbuf + 1040, &tgt, 8);     /* ppu_context.ctr (generated/ppu_recomp.h layout) */
        ppu_register_function(tgt, disp_target);
        const int M = 200000;
        uint64_t a0 = __rdtsc();
        for (int i = 0; i < M; i++) disp_target(ctxbuf);
        const double direct = (double)(__rdtsc() - a0) / M;
        a0 = __rdtsc();
        for (int i = 0; i < M; i++) ps3_indirect_call(ctxbuf);
        const double via = (double)(__rdtsc() - a0) / M;
        s_disp_direct = direct; s_disp_via = via;
        fprintf(stderr, "[pprof] indirect-call dispatch: %.1f ticks a call through ps3_indirect_call, %.1f direct (%d hits)\n",
                via, direct, (int)s_disp_hits);
    }

    /* Calibrate on this thread: plain calls, then the probed pattern. */
    const int N = 200000;
    uint64_t a = now();
    for (int i = 0; i < N; i++) cal_body();
    const double plain = (double)(now() - a) / N;
    a = now();
    cal_parent(N);
    const double total = (double)(now() - a) / N;
    double self = 0, parent = 0;
    if (Thr* t = t_thr) {
        const Fn& l = t->fn[slot_of(t, 0xFFFFFF01u)];
        const Fn& p = t->fn[slot_of(t, 0xFFFFFF02u)];
        if (l.calls) self = (double)l.excl / (double)l.calls;
        parent = (double)p.excl / N;    /* includes the loop and the plain call */
        memset(t->fn, 0, sizeof t->fn); memset(t->edge, 0, sizeof t->edge);
        t->depth = 0;
        t->host = 0;                    /* the armer thread: left out of the report */
    }
    fprintf(stderr, "[pprof] calibration: probed call %.1f ticks (plain %.1f): %.1f in the span, %.1f charged to the caller\n",
            total, plain, self, parent);

    LARGE_INTEGER qa, qb, hz; QueryPerformanceFrequency(&hz);
    const uint64_t tsc_a = now(); QueryPerformanceCounter(&qa);
    g_ps3_pprof = hle_hook;
    g_gt5p_pp_on = 1;
    fprintf(stderr, "[pprof] armed for %.1f s\n", len);
    Sleep((DWORD)(len * 1000.0));
    g_gt5p_pp_on = 0;
    g_ps3_pprof = nullptr;
    s_closed = 1;
    const uint64_t tsc_b = now(); QueryPerformanceCounter(&qb);
    /* each thread's end snapshot, now (not after the dump's wait) */
    for (Thr* t = s_threads.load(); t; t = t->next) {
        t->tsc1 = tsc_b;
        if (!t->host) continue;
        if (HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, t->host)) {
            ULONG64 q = 0; QueryThreadCycleTime(h, &q); t->q1 = q;
            t->ft1 = thread_times(h);
            CloseHandle(h);
        }
    }
    Sleep(300);   /* lets probes that read the flags just before they were cleared finish */
    const char* out = getenv("GT5P_PPROF_OUT");
    dump(out && *out ? out : "scratch/pv/pprof.csv", self, parent, total, plain, tsc_b,
         (double)(qb.QuadPart - qa.QuadPart) / (double)hz.QuadPart, tsc_b - tsc_a);
    return 0;
}
} // namespace

extern "C" uint32_t gt5p_pp_enter(uint32_t addr)
{
    Thr* t = thr();
    return t ? push(t, addr, _AddressOfReturnAddress(), s_narrow != 0) : 0;
}
extern "C" void gt5p_pp_exit(uint32_t tok)
{
    if (Thr* t = t_thr) pop(t, tok, s_narrow != 0);
}

/* From main(), before the guest starts. */
extern "C" void gt5p_pprof_start(void)
{
    const char* e = getenv("GT5P_PPROF");
    if (!e || !*e) return;
    HANDLE h = CreateThread(nullptr, 0, armer, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}
