/* GT5P_FRAMEREC=<start s>,<length s>: a sparse, normal-speed record of the frame chain, for
 * finding what a frame's interval is spent waiting on (include/ps3emu/framerec.h lists the
 * events: blocking PPU calls, SPURS ready counts, passes and lane runs, user commands, flip
 * requests, the walker's idle waits and drain-point counts, frame-set submits, replay, Present,
 * vblank).
 *
 * Cheap by construction: a few events a frame per thread, each one QueryPerformanceCounter read
 * and a store into a chunk the thread owns. The event pool (GT5P_FRAMEREC_POOL events, default
 * 4,194,304, 24 bytes each) is allocated and touched 3 s before the window opens, outside it;
 * threads take 32,768-event chunks from it with one atomic add. No lock, formatting or disk on the
 * recording path. When the pool is exhausted later events are dropped and counted per thread.
 * Outside the window each hook site costs one load and a predicted branch. Nothing is written into
 * guest memory and nothing changes in what the game or the renderer does. Unlike PS3_TIMELINE and
 * GT5P_FRAME_LOG it takes no per-walk thread-cycle queries.
 *
 * Closing: each writer marks its own slot busy before it checks that the window is open, and idle
 * after its store; the closer clears "open" (sequentially consistent on both sides), then waits for
 * every slot to be idle (bounded, 2 s) before reading anything, so no event is written during or
 * after the dump. A writer that saw the window closed writes nothing.
 *
 * GT5P_FRAMEREC=@<milestone>+<start s>,<length s> starts the window that long after the named
 * milestone was first seen (e.g. @RaceStart+4,6), so runs whose loading takes a different time
 * record the same stretch of the race. The armer polls the milestone every 50 ms; the pool is
 * still allocated and touched 3 s ahead. The record notes the milestone in #at.
 *
 * GT5P_FRAMEREC_CPU=1 also stores the writing thread's CPU cycle count with every event
 * (QueryThreadCycleTime, about 0.1 us) as an eighth column, and the TSC rate (#tsc_hz) measured
 * over the window, so a reader can tell a thread's work from its time off the CPU. Off by default:
 * the record then has seven columns as before.
 *
 * Output (GT5P_FRAMEREC_OUT, default scratch/pv/framerec.csv), written after the window:
 *   #framerec 2, #qpc_hz <hz>, #armed <qpc> <qpc end>, #pool <events> <chunks used> <alloc ok>,
 *   #quiesce <ms> <writers still busy>, #env NAME=VALUE (GT5P_, RSX_, SPURS_, SPU_, PS3_, GCM_,
 *   PAD_, AUDIO_), #thread <host tid> <name> <events> <dropped>, then "qpc,tid,seq,kind,a,b,c"
 *   lines per thread (seq orders a thread's own events). Read by scripts/diag/framerec.py. */
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <intrin.h>

extern "C" {
#include "ps3emu/framerec.h"
void* spu_image_fn(int image_id);   /* runtime/spu/spu_channels.c */
long long pad_milestone_age_ms(const char* name);   /* libs/input/cellPad.c: -1 until seen */
}

namespace {
struct Ev { uint64_t qpc; uint64_t cyc; uint32_t kind, a, b, c; };
static_assert(sizeof(Ev) == 32, "event layout");

constexpr uint32_t kChunk = 32768;
constexpr int kSlots = 256;
struct alignas(64) Slot {
    std::atomic<int> busy{0};
    DWORD tid = 0;
    uint32_t dropped = 0;
    uint32_t first_chunk = 0xFFFFFFFFu;
};
Slot s_slot[kSlots];
std::atomic<int> s_nslot{0};
std::atomic<bool> s_open{false};

Ev* s_pool;
uint32_t s_pool_events = 4194304, s_nchunks;
std::atomic<uint32_t> s_next_chunk{0};
uint32_t* s_chunk_n;      /* events written in each chunk */
uint32_t* s_chunk_owner;  /* slot index of each chunk */
uint32_t* s_chunk_next;   /* the owner's next chunk, in order */
bool s_alloc_ok;
bool s_cpu;               /* GT5P_FRAMEREC_CPU=1: thread cycles with each event */
uint64_t s_tsc0, s_tsc1;  /* TSC at the window's ends, for #tsc_hz */
char s_at[64];            /* the milestone the window is relative to, or empty */
double s_at_start;

struct T { Slot* s; int slot; uint32_t chunk, n, last; bool noslot; };
thread_local T t;

void rec(uint32_t kind, uint32_t a, uint32_t b, uint32_t c)
{
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    if (!t.s) {
        if (t.noslot) return;
        const int i = s_nslot.fetch_add(1, std::memory_order_relaxed);
        if (i >= kSlots) { t.noslot = true; return; }
        t.s = &s_slot[i]; t.slot = i; t.s->tid = GetCurrentThreadId();
        t.chunk = 0xFFFFFFFFu; t.n = kChunk; t.last = 0xFFFFFFFFu;
    }
    Slot* s = t.s;
    s->busy.store(1, std::memory_order_seq_cst);
    if (!s_open.load(std::memory_order_seq_cst)) { s->busy.store(0, std::memory_order_release); return; }
    if (t.n >= kChunk) {
        const uint32_t ch = s_next_chunk.fetch_add(1, std::memory_order_relaxed);
        if (ch >= s_nchunks) { s->dropped++; s->busy.store(0, std::memory_order_release); return; }
        s_chunk_owner[ch] = (uint32_t)t.slot; s_chunk_next[ch] = 0xFFFFFFFFu;
        if (t.last == 0xFFFFFFFFu) s->first_chunk = ch; else s_chunk_next[t.last] = ch;
        t.last = ch; t.chunk = ch; t.n = 0;
    }
    Ev& e = s_pool[(size_t)t.chunk * kChunk + t.n];
    e.qpc = (uint64_t)q.QuadPart; e.kind = kind; e.a = a; e.b = b; e.c = c;
    e.cyc = 0;
    if (s_cpu) { ULONG64 cy = 0; QueryThreadCycleTime(GetCurrentThread(), &cy); e.cyc = (uint64_t)cy; }
    s_chunk_n[t.chunk] = ++t.n;
    s->busy.store(0, std::memory_order_release);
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

void dump(const char* path, uint64_t q0, uint64_t q1, double quiesce_ms, int still_busy)
{
    FILE* f = fopen(path, "w");
    if (!f) { fprintf(stderr, "[framerec] cannot write %s\n", path); return; }
    LARGE_INTEGER hz; QueryPerformanceFrequency(&hz);
    const uint32_t used = s_next_chunk.load() < s_nchunks ? s_next_chunk.load() : s_nchunks;
    fprintf(f, "#framerec 2\n#qpc_hz %lld\n#armed %llu %llu\n#pid %lu\n#pool %u %u %d\n#quiesce %.3f %d\n",
            (long long)hz.QuadPart, (unsigned long long)q0, (unsigned long long)q1,
            (unsigned long)GetCurrentProcessId(), s_pool_events, used, s_alloc_ok ? 1 : 0, quiesce_ms, still_busy);
    if (s_at[0]) fprintf(f, "#at %s %.3f\n", s_at, s_at_start);
    if (s_cpu && q1 > q0)
        fprintf(f, "#tsc_hz %.0f\n", (double)(s_tsc1 - s_tsc0) * (double)hz.QuadPart / (double)(q1 - q0));
    const char* pre[] = { "GT5P_", "RSX_", "SPURS_", "SPU_", "PS3_", "GCM_", "PAD_", "AUDIO_" };
    if (LPCH env = GetEnvironmentStringsA()) {
        for (LPCH p = env; *p; p += strlen(p) + 1)
            for (const char* x : pre) if (!strncmp(p, x, strlen(x))) { fprintf(f, "#env %s\n", p); break; }
        FreeEnvironmentStringsA(env);
    }
    /* SPU image ids, by one lifted function's address in this exe (the map names the image) */
    { const uintptr_t base = (uintptr_t)GetModuleHandleW(nullptr);
      for (int id = 0; id < 256; id++)
          if (void* p = spu_image_fn(id)) fprintf(f, "#image %d %llx\n", id, (unsigned long long)((uintptr_t)p - base)); }
    const int ns = s_nslot.load() < kSlots ? s_nslot.load() : kSlots;
    uint64_t total = 0, dropped = 0;
    for (int i = 0; i < ns; i++) {
        uint64_t n = 0;
        for (uint32_t ch = s_slot[i].first_chunk; ch != 0xFFFFFFFFu; ch = s_chunk_next[ch]) n += s_chunk_n[ch];
        char nm[128]; thread_name(s_slot[i].tid, nm, sizeof nm);
        fprintf(f, "#thread %lu %s %llu %u\n", (unsigned long)s_slot[i].tid, nm, (unsigned long long)n, s_slot[i].dropped);
        total += n; dropped += s_slot[i].dropped;
    }
    for (int i = 0; i < ns; i++) {
        uint32_t seq = 0;
        for (uint32_t ch = s_slot[i].first_chunk; ch != 0xFFFFFFFFu; ch = s_chunk_next[ch])
            for (uint32_t k = 0; k < s_chunk_n[ch]; k++) {
                const Ev& e = s_pool[(size_t)ch * kChunk + k];
                if (s_cpu)
                    fprintf(f, "%llu,%lu,%u,%c,%u,%u,%u,%llu\n", (unsigned long long)e.qpc, (unsigned long)s_slot[i].tid, seq++,
                            (char)e.kind, e.a, e.b, e.c, (unsigned long long)e.cyc);
                else
                    fprintf(f, "%llu,%lu,%u,%c,%u,%u,%u\n", (unsigned long long)e.qpc, (unsigned long)s_slot[i].tid, seq++,
                            (char)e.kind, e.a, e.b, e.c);
            }
    }
    fclose(f);
    fprintf(stderr, "[framerec] wrote %llu events from %d threads (%llu dropped, %u of %u chunks, quiesced in %.1f ms, "
            "%d writers still busy) to %s\n", (unsigned long long)total, ns, (unsigned long long)dropped, used, s_nchunks,
            quiesce_ms, still_busy, path);
}

DWORD WINAPI armer(LPVOID)
{
    const char* e = getenv("GT5P_FRAMEREC");
    double start = 0, len = 0;
    if (e && e[0] == '@') {
        /* @<milestone>+<start>,<length> */
        const char* plus = strchr(e, '+');
        const size_t n = plus ? (size_t)(plus - e - 1) : 0;
        if (!plus || !n || n >= sizeof s_at || sscanf(plus + 1, "%lf,%lf", &start, &len) != 2 || len <= 0 || start < 0) {
            fprintf(stderr, "[framerec] cannot parse GT5P_FRAMEREC=%s (@<milestone>+<start s>,<length s>)\n", e);
            return 0;
        }
        memcpy(s_at, e + 1, n); s_at[n] = 0; s_at_start = start;
        /* wait until 3 s before the window (or the milestone itself when the start is closer) */
        const long long pre = start > 3.0 ? (long long)((start - 3.0) * 1000.0) : 0;
        while (pad_milestone_age_ms(s_at) < pre) Sleep(50);
        start = 0;   /* allocate now; the window opens at the milestone age below */
    } else if (!e || sscanf(e, "%lf,%lf", &start, &len) != 2 || len <= 0) return 0;
    /* allocate and touch the pool 3 s ahead of the window */
    if (start > 3.0) Sleep((DWORD)((start - 3.0) * 1000.0));
    s_nchunks = (s_pool_events + kChunk - 1) / kChunk;
    s_pool = (Ev*)VirtualAlloc(nullptr, (SIZE_T)s_nchunks * kChunk * sizeof(Ev), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    s_chunk_n = (uint32_t*)calloc(s_nchunks, sizeof(uint32_t));
    s_chunk_owner = (uint32_t*)calloc(s_nchunks, sizeof(uint32_t));
    s_chunk_next = (uint32_t*)calloc(s_nchunks, sizeof(uint32_t));
    s_alloc_ok = s_pool && s_chunk_n && s_chunk_owner && s_chunk_next;
    if (!s_alloc_ok) { fprintf(stderr, "[framerec] allocation of %u events failed: not armed\n", s_pool_events); return 0; }
    memset(s_pool, 0, (size_t)s_nchunks * kChunk * sizeof(Ev));
    if (s_at[0]) { while (pad_milestone_age_ms(s_at) < (long long)(s_at_start * 1000.0)) Sleep(1); }
    else Sleep(start > 3.0 ? 3000 : (DWORD)(start * 1000.0));
    LARGE_INTEGER a; QueryPerformanceCounter(&a); s_tsc0 = __rdtsc();
    s_open.store(true, std::memory_order_seq_cst);
    g_ps3_frec = rec;
    if (s_at[0]) fprintf(stderr, "[framerec] armed for %.1f s, %lld ms after %s\n", len, pad_milestone_age_ms(s_at), s_at);
    else fprintf(stderr, "[framerec] armed for %.1f s\n", len);
    Sleep((DWORD)(len * 1000.0));
    g_ps3_frec = nullptr;
    s_open.store(false, std::memory_order_seq_cst);
    LARGE_INTEGER b; QueryPerformanceCounter(&b); s_tsc1 = __rdtsc();
    /* wait until no writer is inside rec(): a later caller sees the window closed */
    LARGE_INTEGER hz, c; QueryPerformanceFrequency(&hz);
    int busy = 0;
    for (;;) {
        busy = 0;
        const int ns = s_nslot.load() < kSlots ? s_nslot.load() : kSlots;
        for (int i = 0; i < ns; i++) busy += s_slot[i].busy.load(std::memory_order_acquire);
        QueryPerformanceCounter(&c);
        if (!busy || (double)(c.QuadPart - b.QuadPart) / (double)hz.QuadPart > 2.0) break;
        SwitchToThread();
    }
    const double qms = (double)(c.QuadPart - b.QuadPart) * 1000.0 / (double)hz.QuadPart;
    const char* out = getenv("GT5P_FRAMEREC_OUT");
    dump(out && *out ? out : "scratch/pv/framerec.csv", (uint64_t)a.QuadPart, (uint64_t)b.QuadPart, qms, busy);
    return 0;
}
} // namespace

/* From main(), before the guest starts: start the armer thread. */
extern "C" void gt5p_framerec_start(void)
{
    const char* e = getenv("GT5P_FRAMEREC");
    if (!e || !*e) return;
    if (const char* m = getenv("GT5P_FRAMEREC_POOL")) { const uint32_t v = (uint32_t)strtoul(m, nullptr, 10); if (v) s_pool_events = v; }
    { const char* c = getenv("GT5P_FRAMEREC_CPU"); s_cpu = c && *c && *c != '0'; }
    HANDLE h = CreateThread(nullptr, 0, armer, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}
