/* GT5P_FRAMEREC=<start s>,<length s>: a sparse, normal-speed record of the frame chain, for
 * finding what a frame's interval is spent waiting on (include/ps3emu/framerec.h lists the
 * events: blocking PPU calls, SPURS ready counts, passes and lane runs, user commands, flip
 * requests, the walker's idle waits and flips, frame-set submits, replay, Present, vblank).
 *
 * Cheap by construction: a few events a frame per thread, each one QueryPerformanceCounter
 * read and a store into the calling thread's own preallocated buffer (GT5P_FRAMEREC_MAX
 * events a thread, default 262,144, 24 bytes each; slots for 256 threads, each allocated on the
 * thread's first event while armed). No lock, formatting or disk on the recording path; events
 * past a buffer's end are counted and dropped. The hook pointer is set for the window only;
 * outside it each site costs one load and a predicted branch. Nothing is written into guest
 * memory and nothing changes in what the game or the renderer does. Unlike PS3_TIMELINE and
 * GT5P_FRAME_LOG it takes no per-walk thread-cycle queries.
 *
 * Output (GT5P_FRAMEREC_OUT, default scratch/pv/framerec.csv), written after the window:
 *   #framerec 1, #qpc_hz <hz>, #armed <qpc> <qpc end>, #env NAME=VALUE (GT5P_, RSX_, SPURS_,
 *   SPU_, PS3_, GCM_, PAD_, AUDIO_), #thread <host tid> <name> <events> <dropped>,
 *   then "qpc,tid,seq,kind,a,b,c" lines per thread (seq orders a thread's own events).
 * Read by scripts/diag/framerec.py. */
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#include "ps3emu/framerec.h"
}

namespace {
struct Ev { uint64_t qpc; uint32_t kind, a, b, c; };
static_assert(sizeof(Ev) == 24, "event layout");
struct Slot { DWORD tid; uint32_t n, dropped; Ev* ev; };

constexpr int kSlots = 256;
Slot s_slot[kSlots];
std::atomic<int> s_nslot{0};
uint32_t s_cap = 262144;
thread_local Slot* t_slot;
thread_local bool t_full_noslot;
std::atomic<uint32_t> s_noslot{0};

void rec(uint32_t kind, uint32_t a, uint32_t b, uint32_t c)
{
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    Slot* s = t_slot;
    if (!s) {
        if (t_full_noslot) { s_noslot.fetch_add(1, std::memory_order_relaxed); return; }
        const int i = s_nslot.fetch_add(1, std::memory_order_relaxed);
        if (i >= kSlots) { t_full_noslot = true; s_noslot.fetch_add(1, std::memory_order_relaxed); return; }
        s = &s_slot[i];
        s->tid = GetCurrentThreadId();
        s->ev = (Ev*)VirtualAlloc(nullptr, (SIZE_T)s_cap * sizeof(Ev), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        s->n = 0; s->dropped = 0;
        t_slot = s;
        if (!s->ev) { s->dropped++; return; }
    }
    if (s->n >= s_cap || !s->ev) { s->dropped++; return; }
    Ev& e = s->ev[s->n];
    e.qpc = (uint64_t)q.QuadPart; e.kind = kind; e.a = a; e.b = b; e.c = c;
    s->n++;
}

void thread_name(DWORD tid, char* out, size_t n)
{
    snprintf(out, n, "?");
    HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    if (!h) return;
    typedef HRESULT (WINAPI *GTD)(HANDLE, PWSTR*);
    static GTD gtd = (GTD)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription");
    PWSTR w = nullptr;
    if (gtd && SUCCEEDED(gtd(h, &w)) && w) {
        int k = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, nullptr, nullptr);
        if (k <= 1) snprintf(out, n, "?");
        for (char* p = out; *p; p++) if (*p == ' ' || *p == ',') *p = '_';
        LocalFree(w);
    }
    CloseHandle(h);
}

void dump(const char* path, uint64_t q0, uint64_t q1)
{
    FILE* f = fopen(path, "w");
    if (!f) { fprintf(stderr, "[framerec] cannot write %s\n", path); return; }
    LARGE_INTEGER hz; QueryPerformanceFrequency(&hz);
    fprintf(f, "#framerec 1\n#qpc_hz %lld\n#armed %llu %llu\n#pid %lu\n", (long long)hz.QuadPart,
            (unsigned long long)q0, (unsigned long long)q1, (unsigned long)GetCurrentProcessId());
    const char* pre[] = { "GT5P_", "RSX_", "SPURS_", "SPU_", "PS3_", "GCM_", "PAD_", "AUDIO_" };
    if (LPCH env = GetEnvironmentStringsA()) {
        for (LPCH p = env; *p; p += strlen(p) + 1)
            for (const char* x : pre) if (!strncmp(p, x, strlen(x))) { fprintf(f, "#env %s\n", p); break; }
        FreeEnvironmentStringsA(env);
    }
    const int ns = s_nslot.load() < kSlots ? s_nslot.load() : kSlots;
    uint64_t total = 0, dropped = 0;
    for (int i = 0; i < ns; i++) {
        char nm[128]; thread_name(s_slot[i].tid, nm, sizeof nm);
        fprintf(f, "#thread %lu %s %u %u\n", (unsigned long)s_slot[i].tid, nm, s_slot[i].n, s_slot[i].dropped);
        total += s_slot[i].n; dropped += s_slot[i].dropped;
    }
    fprintf(f, "#noslot %u\n", s_noslot.load());
    for (int i = 0; i < ns; i++) {
        const Slot& s = s_slot[i];
        for (uint32_t k = 0; k < s.n; k++) {
            const Ev& e = s.ev[k];
            fprintf(f, "%llu,%lu,%u,%c,%u,%u,%u\n", (unsigned long long)e.qpc, (unsigned long)s.tid, k,
                    (char)e.kind, e.a, e.b, e.c);
        }
    }
    fclose(f);
    fprintf(stderr, "[framerec] wrote %llu events from %d threads (%llu dropped, %u without a slot) to %s\n",
            (unsigned long long)total, ns, (unsigned long long)dropped, s_noslot.load(), path);
}

DWORD WINAPI armer(LPVOID)
{
    const char* e = getenv("GT5P_FRAMEREC");
    double start = 0, len = 0;
    if (!e || sscanf(e, "%lf,%lf", &start, &len) != 2 || len <= 0) return 0;
    Sleep((DWORD)(start * 1000.0));
    LARGE_INTEGER a; QueryPerformanceCounter(&a);
    g_ps3_frec = rec;
    fprintf(stderr, "[framerec] armed for %.1f s\n", len);
    Sleep((DWORD)(len * 1000.0));
    g_ps3_frec = nullptr;
    LARGE_INTEGER b; QueryPerformanceCounter(&b);
    Sleep(200);   /* hooks that read the pointer just before it was cleared finish */
    const char* out = getenv("GT5P_FRAMEREC_OUT");
    dump(out && *out ? out : "scratch/pv/framerec.csv", (uint64_t)a.QuadPart, (uint64_t)b.QuadPart);
    return 0;
}
} // namespace

/* From main(), before the guest starts: start the armer thread. */
extern "C" void gt5p_framerec_start(void)
{
    const char* e = getenv("GT5P_FRAMEREC");
    if (!e || !*e) return;
    if (const char* m = getenv("GT5P_FRAMEREC_MAX")) { const uint32_t v = (uint32_t)strtoul(m, nullptr, 10); if (v) s_cap = v; }
    HANDLE h = CreateThread(nullptr, 0, armer, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}
