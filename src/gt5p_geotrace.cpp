/* GT5P_GEOTRACE=<start s>,<length s>: an out-of-band trace of the geometry path, for
 * establishing which SPU job output becomes which draw before anything bypasses it.
 *
 * Recorded through the runtime's hook (include/ps3emu/geotrace.h): SPU DMA puts (with
 * the SPU context, the image that owns the putting pc, local-store address and pc),
 * the FIFO walker's jumps, calls and returns, flips, label writes and draw calls (FIFO
 * position, index array and first vertex array), plus the car body's batch entries
 * ('B', from the 0xAB00 hook) and native batch results ('K'). Nothing is written into
 * guest memory, and nothing changes in what the game or the renderer does.
 *
 * Bounded: events go into a preallocated array (GT5P_GEOTRACE_MAX events, default
 * 3,000,000, 40 bytes each); the hook is armed for the window only, and the file is
 * written once it closes (GT5P_GEOTRACE_OUT, default scratch/pv/geotrace.bin). Events
 * past the array's end are counted and dropped. The window's frames are slower than
 * untraced ones (every put and draw takes a timestamp and an atomic slot): do not read
 * frame times from a traced window.
 *
 * File: "GEOTRC1\0", u32 count, u32 dropped, u32 qpc_hz_lo, u32 qpc_hz_hi, then count
 * records { u64 qpc; u32 thread; u8 kind; u8 pad; u16 image; u32 a, b, c, d; u32 ctx }
 * and, after them, "IOMAP\0\0\0", u32 n, then n pairs { u32 io_page, u32 ea } for the
 * IO pages the events touched (1 MB pages). scripts/diag/geotrace.py reads it. */
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <algorithm>

extern "C" {
#include "ps3emu/geotrace.h"
/* src/gt5p_native_cull.c (a C file with the SPU context's layout): the image that owns pc
 * in the context's resident code spans, else its overlay or own image id. */
uint16_t gt5p_geotrace_image_of(const void* ctx, uint32_t pc);
}

namespace {
#pragma pack(push, 1)
struct Ev {
    uint64_t qpc;
    uint32_t thread;
    uint8_t kind, pad;
    uint16_t image;
    uint32_t a, b, c, d;
    uint32_t ctx;
};
#pragma pack(pop)
static_assert(sizeof(Ev) == 36, "event layout");

Ev* s_ev;
uint32_t s_cap;
std::atomic<uint32_t> s_n{0};
std::atomic<uint32_t> s_dropped{0};

void rec(int kind, const void* ctx, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    const uint32_t i = s_n.fetch_add(1, std::memory_order_relaxed);
    if (i >= s_cap) { s_dropped.fetch_add(1, std::memory_order_relaxed); return; }
    Ev& e = s_ev[i];
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    e.qpc = (uint64_t)q.QuadPart;
    e.thread = GetCurrentThreadId();
    e.kind = (uint8_t)kind; e.pad = 0;
    /* puts: the image owning the putting pc; batch events: the one owning 0xAB00 */
    e.image = ctx ? gt5p_geotrace_image_of(ctx, kind == 'P' ? (d & 0x3FFFFu) : 0xAB00u) : 0;
    e.a = a; e.b = b; e.c = c; e.d = d;
    e.ctx = (uint32_t)(uintptr_t)ctx;
}

void dump(const char* path)
{
    FILE* f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[geotrace] cannot write %s\n", path); return; }
    const uint32_t n = std::min(s_n.load(), s_cap), dropped = s_dropped.load();
    LARGE_INTEGER hz; QueryPerformanceFrequency(&hz);
    fwrite("GEOTRC1\0", 1, 8, f);
    const uint32_t hdr[4] = { n, dropped, (uint32_t)hz.QuadPart, (uint32_t)((uint64_t)hz.QuadPart >> 32) };
    fwrite(hdr, sizeof hdr, 1, f);
    fwrite(s_ev, sizeof(Ev), n, f);
    /* The IO pages the FIFO events name, translated now (the mapping is set at boot and
     * does not change in a race). */
    std::vector<uint32_t> pages;
    for (uint32_t i = 0; i < n; i++) {
        const Ev& e = s_ev[i];
        if (e.kind == 'J' || e.kind == 'C' || e.kind == 'R') { pages.push_back(e.a >> 20); pages.push_back(e.b >> 20); }
        else if (e.kind == 'D' || e.kind == 'A' || e.kind == 'F') pages.push_back(e.a >> 20);
        else if (e.kind == 'S') pages.push_back(e.c >> 20);
    }
    std::sort(pages.begin(), pages.end());
    pages.erase(std::unique(pages.begin(), pages.end()), pages.end());
    fwrite("IOMAP\0\0\0", 1, 8, f);
    const uint32_t np = (uint32_t)pages.size();
    fwrite(&np, 4, 1, f);
    for (uint32_t p : pages) {
        const uint32_t pair[2] = { p, cellGcm_trace_io2ea(p << 20) };
        fwrite(pair, sizeof pair, 1, f);
    }
    fclose(f);
    fprintf(stderr, "[geotrace] wrote %u events (%u dropped) and %u IO pages to %s\n", n, dropped, np, path);
}

DWORD WINAPI armer(LPVOID)
{
    const char* e = getenv("GT5P_GEOTRACE");
    double start = 0, len = 0;
    if (!e || sscanf(e, "%lf,%lf", &start, &len) != 2 || len <= 0) return 0;
    Sleep((DWORD)(start * 1000.0));
    g_ps3_geotrace = rec;
    fprintf(stderr, "[geotrace] armed for %.1f s\n", len);
    Sleep((DWORD)(len * 1000.0));
    g_ps3_geotrace = nullptr;
    Sleep(200);   /* hooks that read the pointer just before it was cleared finish */
    const char* out = getenv("GT5P_GEOTRACE_OUT");
    dump(out && *out ? out : "scratch/pv/geotrace.bin");
    return 0;
}
} // namespace

/* From main(), before the guest starts: allocate and start the armer thread. */
extern "C" void gt5p_geotrace_start(void)
{
    const char* e = getenv("GT5P_GEOTRACE");
    if (!e || !*e) return;
    const char* m = getenv("GT5P_GEOTRACE_MAX");
    s_cap = m ? (uint32_t)strtoul(m, nullptr, 10) : 3000000u;
    s_ev = (Ev*)VirtualAlloc(nullptr, (SIZE_T)s_cap * sizeof(Ev), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!s_ev) { fprintf(stderr, "[geotrace] no memory for %u events\n", s_cap); return; }
    HANDLE h = CreateThread(nullptr, 0, armer, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}

/* The car body's batch entry (gt5p_cull_ab00) and native result (gt5p_carbatch_ad30):
 * 'B' list, ntri, nvert, scratch with the batch's image; 'K' list, kept, stage, 0. */
extern "C" void gt5p_geotrace_batch(const void* ctx, int kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    if (!g_ps3_geotrace) return;
    rec(kind, ctx, a, b, c, d);
}
