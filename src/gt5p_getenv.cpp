/* The environment, looked up once instead of at every question.
 *
 * Several hundred places in the port and its runtime ask getenv() for a
 * switch, and some of them do it for every draw or every system call. The C
 * library takes a lock that all threads share and then goes through the whole
 * list: 1.5 to 3 us a call with our 100 to 200 variables, and 8 us or more
 * when four threads ask at once.
 *
 * This file provides `__imp_getenv`, the pointer through which code built
 * against the DLL runtime calls getenv, and the same for _putenv and
 * _putenv_s. The linker takes ours before the import library's, so every
 * caller in the program comes here and nothing is patched while it runs. The
 * plug-in DLLs keep the library's own.
 *
 * An answer is remembered by its name and is good until somebody changes the
 * environment. The value returned is the
 * library's own string, so its lifetime is what it always was.
 *
 *   GT5P_GETENV_FAST  1 (default); 0 asks the library every time; 2 asks both
 *                     and reports a difference; 3 follows GT5P_AB
 *   GT5P_GETENV_PROF  1: every 5 s, the names asked for most, with the time
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>

extern "C" volatile int g_ps3_ab;   /* spu_coherency.c; the state of a GT5P_AB test */

namespace {

typedef char* (__cdecl* getenv_fn)(const char*);
typedef int   (__cdecl* putenv_fn)(const char*);
typedef int   (__cdecl* putenv_s_fn)(const char*, const char*);

struct Entry {
    std::atomic<uint64_t> answer;      /* the string's address and, in the top 16 bits, the environment's number */
    std::atomic<uint64_t> asked, ticks;
    char     name[1];
};

constexpr uint32_t SLOTS = 8192;      /* about 2,000 different names in the sources */
constexpr uint32_t PROBES = 16;
constexpr long     MAX_ENTRIES = SLOTS / 2;
constexpr uint64_t ADDRESS = 0xFFFFFFFFFFFFull;

std::atomic<Entry*>   g_slot[SLOTS];
std::atomic<uint32_t> g_gen{ 1 };
std::atomic<long>     g_made{ 0 };
std::atomic<uint64_t> g_library{ 0 };
std::atomic<int>      g_mode{ -1 }, g_prof{ 0 };
std::atomic<getenv_fn>   g_getenv{ nullptr };
std::atomic<putenv_fn>   g_putenv{ nullptr };
std::atomic<putenv_s_fn> g_putenv_s{ nullptr };

FARPROC library(const char* name)
{
    HMODULE m = GetModuleHandleW(L"ucrtbase.dll");
    if (!m) m = LoadLibraryW(L"ucrtbase.dll");
    FARPROC p = m ? GetProcAddress(m, name) : nullptr;
    if (!p) {
        std::fprintf(stderr, "[getenv] ucrtbase.dll has no %s\n", name);
        TerminateProcess(GetCurrentProcess(), 3);
    }
    return p;
}

char* ask_library(const char* name)
{
    getenv_fn f = g_getenv.load(std::memory_order_acquire);
    if (!f) { f = (getenv_fn)library("getenv"); g_getenv.store(f, std::memory_order_release); }
    return f(name);
}

DWORD WINAPI report(void*)
{
    struct Row { uint64_t n, t; const char* name; };
    static Row row[SLOTS];
    LARGE_INTEGER f, q0, q1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&q0);
    uint64_t c0 = __rdtsc();
    for (;;) {
        Sleep(5000);
        QueryPerformanceCounter(&q1);
        const uint64_t c1 = __rdtsc();
        const double s = (double)(q1.QuadPart - q0.QuadPart) / (double)f.QuadPart;
        const double per_ms = (double)(c1 - c0) / (s * 1000.0);
        uint64_t n = 0, t = 0; uint32_t rows = 0;
        for (uint32_t i = 0; i < SLOTS; i++) {
            Entry* e = g_slot[i].load(std::memory_order_acquire);
            if (!e) continue;
            const Row r = { e->asked.exchange(0), e->ticks.exchange(0), e->name };
            if (!r.n) continue;
            n += r.n; t += r.t; row[rows++] = r;
        }
        std::sort(row, row + rows, [](const Row& a, const Row& b) { return a.t > b.t; });
        std::fprintf(stderr, "[getenv] %.0f calls a second, %.2f ms a second in them, %llu went to the library:",
                     (double)n / s, (double)t / per_ms / s, (unsigned long long)g_library.exchange(0));
        for (uint32_t i = 0; i < rows && i < 24; i++)
            std::fprintf(stderr, " %s %.0f (%.2f ms)", row[i].name, (double)row[i].n / s, (double)row[i].t / per_ms / s);
        std::fprintf(stderr, "\n");
        q0 = q1; c0 = c1;
    }
}

int mode()
{
    int m = g_mode.load(std::memory_order_relaxed);
    if (m >= 0) return m;
    const char* p = ask_library("GT5P_GETENV_PROF");
    const char* e = ask_library("GT5P_GETENV_FAST");
    m = e && e[0] >= '0' && e[0] <= '3' ? e[0] - '0' : 1;
    int none = -1;
    if (g_mode.compare_exchange_strong(none, m)) {
        if (p && p[0] == '1') {
            g_prof.store(1);
            HANDLE h = CreateThread(nullptr, 0, report, nullptr, 0, nullptr);
            if (h) CloseHandle(h);
        }
        return m;
    }
    return none;
}

uint32_t slot_of(const char* name)
{
    uint32_t h = 2166136261u;
    for (; *name; ++name) h = (h ^ (uint8_t)*name) * 16777619u;
    return (h ^ (h >> 15)) % SLOTS;
}

uint64_t now() { return (uint64_t)(uint16_t)g_gen.load(std::memory_order_acquire) << 48; }

/* What the library says, with the environment's number from before the
 * question: a change that comes meanwhile makes the answer old at once. */
uint64_t fresh(const char* name)
{
    const uint64_t gen = now();
    g_library.fetch_add(1, std::memory_order_relaxed);
    return gen | ((uint64_t)(uintptr_t)ask_library(name) & ADDRESS);
}

Entry* find(const char* name)
{
    const uint32_t at = slot_of(name);
    for (uint32_t i = 0; i < PROBES; i++) {
        Entry* e = g_slot[(at + i) % SLOTS].load(std::memory_order_acquire);
        if (!e) break;
        if (std::strcmp(e->name, name) == 0) return e;
    }
    if (g_made.load(std::memory_order_relaxed) >= MAX_ENTRIES) return nullptr;
    g_made.fetch_add(1, std::memory_order_relaxed);
    const size_t len = std::strlen(name);
    void* mem = HeapAlloc(GetProcessHeap(), 0, sizeof(Entry) + len);
    if (!mem) return nullptr;
    Entry* e = new (mem) Entry;
    e->answer.store(fresh(name), std::memory_order_relaxed);
    e->asked.store(0, std::memory_order_relaxed);
    e->ticks.store(0, std::memory_order_relaxed);
    std::memcpy(e->name, name, len + 1);
    for (uint32_t i = 0; i < PROBES; i++) {
        Entry* none = nullptr;
        if (g_slot[(at + i) % SLOTS].compare_exchange_strong(none, e, std::memory_order_acq_rel)) return e;
        if (std::strcmp(none->name, name) == 0) { HeapFree(GetProcessHeap(), 0, mem); return none; }   /* another thread was first */
    }
    HeapFree(GetProcessHeap(), 0, mem);     /* no room: the library answers this one */
    return nullptr;
}

char* __cdecl fast_getenv(const char* name)
{
    int m = mode();
    if (m == 3) m = g_ps3_ab != 0;
    const int prof = g_prof.load(std::memory_order_relaxed);
    if ((m == 0 && !prof) || !name) return ask_library(name);
    const uint64_t t0 = prof ? __rdtsc() : 0;
    Entry* e = find(name);
    if (!e) return ask_library(name);
    char* v;
    if (m == 0) v = ask_library(name);
    else {
        uint64_t a = e->answer.load(std::memory_order_acquire);
        if ((a & ~ADDRESS) != now()) { a = fresh(name); e->answer.store(a, std::memory_order_release); }
        v = (char*)(uintptr_t)(a & ADDRESS);
        if (m == 2) {
            char* own = ask_library(name);
            if (own != v && (a & ~ADDRESS) == now())
                std::fprintf(stderr, "[getenv] %s: remembered %s, the library says %s\n", name, v ? v : "nothing", own ? own : "nothing");
            v = own;
        }
    }
    if (prof) {
        e->asked.fetch_add(1, std::memory_order_relaxed);
        e->ticks.fetch_add(__rdtsc() - t0, std::memory_order_relaxed);
    }
    return v;
}

/* Counted before and after: before, so that nobody is given a string that is
 * being freed; after, so that an answer read in between is not kept. */
int __cdecl fast_putenv(const char* text)
{
    putenv_fn f = g_putenv.load(std::memory_order_acquire);
    if (!f) { f = (putenv_fn)library("_putenv"); g_putenv.store(f, std::memory_order_release); }
    g_gen.fetch_add(1, std::memory_order_acq_rel);
    const int r = f(text);
    g_gen.fetch_add(1, std::memory_order_acq_rel);
    return r;
}

int __cdecl fast_putenv_s(const char* name, const char* value)
{
    putenv_s_fn f = g_putenv_s.load(std::memory_order_acquire);
    if (!f) { f = (putenv_s_fn)library("_putenv_s"); g_putenv_s.store(f, std::memory_order_release); }
    g_gen.fetch_add(1, std::memory_order_acq_rel);
    const int r = f(name, value);
    g_gen.fetch_add(1, std::memory_order_acq_rel);
    return r;
}

} // namespace

extern "C" {
extern getenv_fn   __imp_getenv;
extern putenv_fn   __imp__putenv;
extern putenv_s_fn __imp__putenv_s;
getenv_fn   __imp_getenv    = fast_getenv;
putenv_fn   __imp__putenv   = fast_putenv;
putenv_s_fn __imp__putenv_s = fast_putenv_s;
}
