// Race-clock recorder for a private relink (scripts/diag/clock_rec.py); never in the normal build.
// GT5P_CLOCKREC=<output csv>: from RaceStart+1.5 s for 45 s. Unset: every hook returns at once.
// Light by default: the clock words at each vblank, and every 30th vblank process CPU and the clock together
// (one endpoint for both). GT5P_CLOCKREC_FULL=1 adds deliveries, timers, per-thread and per-CPU rows and the 1 kHz sampler.
// Guest words are read plainly on the vblank thread; nothing is written or delayed.
#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "sys_ppu_thread.h"
extern "C" {
extern uint8_t* vm_base;
extern uint32_t g_sc_inflight[];
extern const char* g_hle_inflight[];
long long pad_milestone_age_ms(const char* name);
void clockrec_tick(uint32_t vcount, int merged);
void clockrec_deliver(uint32_t vcount, long bits, long long q0, long long q1, long long q2);
void clockrec_refused(void);
void clockrec_timer(uint32_t id, uint32_t queue, uint64_t due, uint64_t now, int rc);
long long clockrec_now(void);
volatile LONG clockrec_on = 0;
volatile LONG clockrec_spin[4096]; // by host thread id: 1 while in the port's spin-wait yield or sleep
}
namespace {
struct Rec { char k; uint32_t tid; long long q; long long a, b, c, d, e; };
constexpr LONG kCap = 1 << 18;
Rec* g_r;
std::atomic<LONG> g_n{0}, g_drop{0}, g_busy{0}, g_refused{0};
long long g_f;
const char* g_path;
int g_state = -1;                       // vblank thread only: -1 unread, 0 off, 1 waiting, 2 armed, 3 closed
long long g_end;
bool g_full;
uint32_t g_ticks;
uint32_t g_addr[3] = {0x421850BCu, 0x421B40C0u, 0x019AEF14u};

long long now() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return q.QuadPart; }
void put(char k, long long a, long long b, long long c, long long d, long long e) {
    if (!clockrec_on) return;
    g_busy++;
    const LONG i = g_n.fetch_add(1);
    if (clockrec_on && i < kCap) g_r[i] = {k, GetCurrentThreadId(), now(), a, b, c, d, e};
    else g_drop++;
    g_busy--;
}
// The three words are checked once, when the window opens: VirtualQuery on guest memory took
// milliseconds per call in the first version and delayed the vblank thread.
bool g_ok[3];
void check_words() {
    for (int i = 0; i < 3; ++i) {
        MEMORY_BASIC_INFORMATION m;
        g_ok[i] = VirtualQuery(vm_base + g_addr[i], &m, sizeof m) && m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD));
    }
}
uint32_t word(int i) { return g_ok[i] ? _byteswap_ulong(*(volatile uint32_t*)(vm_base + g_addr[i])) : 0xFFFFFFFFu; }
// The guest threads looked at once per vblank: running cycles, lv2 call in flight, guest and host priority.
struct Watch { int slot; HANDLE h; DWORD tid; } g_w[3];
int g_nw;
const char* const kNames[3] = {"9qstY", "gFKsE", "PDI:1"};
void find_threads(FILE* f) {
    int n = 0;
    for (int k = 0; k < 3; ++k)
        for (int i = 0; i < PPU_THREAD_MAX; ++i)
            if (g_ppu_threads[i].host_thread && !strncmp(g_ppu_threads[i].name, kNames[k], sizeof g_ppu_threads[i].name)) {
                g_w[n] = {i, g_ppu_threads[i].host_thread, GetThreadId(g_ppu_threads[i].host_thread)};
                ++n; break;
            }
    g_nw = n;
    (void)f;
}
typedef NTSTATUS(NTAPI* Qit)(HANDLE, ULONG, PVOID, ULONG, PULONG);
struct TBI { NTSTATUS st; PVOID teb; CLIENT_ID id; ULONG_PTR affinity; LONG prio, base; };
void threads(FILE* f, const char* when) {
    Qit q = (Qit)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread");
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te{sizeof te};
    for (BOOL ok = Thread32First(s, &te); ok; ok = Thread32Next(s, &te)) {
        if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
        HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
        if (!h) continue;
        TBI t{}; FILETIME c, e, k, u; ULONG64 cyc = 0; PWSTR d = nullptr;
        q(h, 0, &t, sizeof t, nullptr); GetThreadTimes(h, &c, &e, &k, &u); QueryThreadCycleTime(h, &cyc); GetThreadDescription(h, &d);
        fprintf(f, "# thread %s %lu aff %llX base %ld prio %ld cpu_us %llu cycles %llu %ls\n", when, te.th32ThreadID, (unsigned long long)t.affinity, t.base, t.prio,
                ((((unsigned long long)k.dwHighDateTime + u.dwHighDateTime) << 32) + k.dwLowDateTime + u.dwLowDateTime) / 10, cyc, d ? d : L"");
        if (d) LocalFree(d);
        CloseHandle(h);
    }
    CloseHandle(s);
}
// 1 kHz: how far each watched thread ran since the last sample, and what it was in.
DWORD WINAPI sampler(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (clockrec_on) {
        for (int i = 0; i < g_nw; ++i) {
            ULONG64 cyc = 0;
            const unsigned id = (unsigned)g_w[i].slot + 1u;
            QueryThreadCycleTime(g_w[i].h, &cyc);
            const long long t = (long long)__rdtsc();
            put('S', ((long long)i << 32) | (uint32_t)g_ppu_threads[g_w[i].slot].priority, (long long)cyc, t, (id < 64 ? g_sc_inflight[id] : 0) | ((long long)clockrec_spin[g_w[i].tid & 4095] << 16),
                id < 64 ? (long long)(intptr_t)g_hle_inflight[id] : 0);
        }
        Sleep(1);
    }
    return 0;
}
DWORD WINAPI writer(void*) {
    FILE* f = fopen(g_path, "w");
    if (!f) return 0;
    for (int i = 0; i < g_nw; ++i) fprintf(f, "# guest %lu %s%c", g_w[i].tid, g_ppu_threads[g_w[i].slot].name, 10);
    threads(f, "start");
    while (clockrec_on) Sleep(5);
    for (int i = 0; i < 2000 && g_busy; ++i) Sleep(1);
    threads(f, "end");
    const LONG n = g_n < kCap ? (LONG)g_n : kCap;
    fprintf(f, "# qpc_freq %lld records %ld dropped %ld refused %ld\nk,tid,q,a,b,c,d,e\n", g_f, n, (long)g_drop, (long)g_refused);
    for (LONG i = 0; i < n; ++i)
        fprintf(f, "%c,%u,%lld,%lld,%lld,%lld,%lld,%lld\n", g_r[i].k, g_r[i].tid, g_r[i].q, g_r[i].a, g_r[i].b, g_r[i].c, g_r[i].d, g_r[i].e);
    { long long seen[64]; int ns = 0;
      for (LONG i = 0; i < n; ++i) if (g_r[i].k == 'S' && g_r[i].e) {
          int k = 0; while (k < ns && seen[k] != g_r[i].e) ++k;
          if (k == ns && ns < 64) { seen[ns++] = g_r[i].e; fprintf(f, "N,0,%lld,%s,,,,%c", g_r[i].e, (const char*)(intptr_t)g_r[i].e, 10); }
      } }
    fclose(f);
    fprintf(stderr, "[clockrec] %ld records, dropped %ld\n", n, (long)g_drop);
    return 0;
}
} // namespace
long long clockrec_now(void) { return clockrec_on ? now() : 0; }
void clockrec_tick(uint32_t vcount, int merged) {
    if (g_state == -1) {
        g_path = getenv("GT5P_CLOCKREC");
        g_state = g_path && *g_path ? 1 : 0;
        LARGE_INTEGER q; QueryPerformanceFrequency(&q); g_f = q.QuadPart;
        if (g_state) g_r = (Rec*)calloc(kCap, sizeof(Rec));
    }
    if (g_state == 0 || g_state == 3) return;
    if (g_state == 1) {
        if (pad_milestone_age_ms("RaceStart") < 1500) return;
        g_full = getenv("GT5P_CLOCKREC_FULL") && *getenv("GT5P_CLOCKREC_FULL") == '1';
        g_state = 2; g_end = now() + 45 * g_f;
        check_words();
        find_threads(nullptr);
        InterlockedExchange(&clockrec_on, 1);
        CloseHandle(CreateThread(nullptr, 0, writer, nullptr, 0, nullptr));
        if (g_full) CloseHandle(CreateThread(nullptr, 0, sampler, nullptr, 0, nullptr));
    }
    put('T', vcount, merged, word(0), word(1), word(2));
    if (g_ticks++ % 30 == 0) {
        FILETIME c, e, k, u, n; ULONG64 cyc = 0;
        GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
        QueryProcessCycleTime(GetCurrentProcess(), &cyc);
        GetSystemTimePreciseAsFileTime(&n);
        auto v = [](const FILETIME& f) { return (long long)(((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime); };
        put('C', v(k) + v(u), word(0), v(n) - 116444736000000000ll, (long long)cyc, 0);
    }
    if (!g_full) { if (now() > g_end) { g_state = 3; InterlockedExchange(&clockrec_on, 0); } return; }
    ULONG64 idle[64]; ULONG len = sizeof idle;
    if (QueryIdleProcessorCycleTime(&len, idle)) { // idle cycles so far: CPUs 2-5 (the guest PPU set) and the others
        long long in = 0, out = 0;
        for (unsigned k = 0; k < len / 8 && k < 12; ++k) (k >= 2 && k <= 5 ? in : out) += (long long)idle[k];
        put('I', in, out, len / 8, (long long)__rdtsc(), 0);
    }
    for (int i = 0; i < g_nw; ++i) {
        ULONG64 cyc = 0;
        QueryThreadCycleTime(g_w[i].h, &cyc);
        const unsigned id = (unsigned)g_w[i].slot + 1u; /* guest thread id */
        put('P', g_w[i].tid, (long long)cyc, id < 256 ? g_sc_inflight[id] : 0xFFFF, g_ppu_threads[g_w[i].slot].priority, (long long)__rdtsc());
    }
    if (now() > g_end) { g_state = 3; InterlockedExchange(&clockrec_on, 0); }
}
void clockrec_deliver(uint32_t vcount, long bits, long long q0, long long q1, long long q2) { if (g_full) put('D', vcount, bits, q0, q1, q2); }
void clockrec_refused(void) { if (clockrec_on) g_refused++; }
void clockrec_timer(uint32_t id, uint32_t queue, uint64_t due, uint64_t nw, int rc) { if (g_full) put('R', id, queue, (long long)due, (long long)nw, rc); }
