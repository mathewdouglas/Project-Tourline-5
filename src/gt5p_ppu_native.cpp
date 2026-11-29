/* Native replacements for lifted PPU functions, hooked at their entry by the post-lift
 * step scripts/ppu_native_patch.py (ppu_native_hooks in config/targets.json). Each hook
 * returns 1 when it has done the guest function's work, 0 to run the lifted body.
 *
 * gt5p_ppu_memmove: the game's block copy (01.04 func_00D42090; r3 destination, r4
 * source, r5 length, returns r3 = destination). From the code's behaviour: copies of
 * 0-7 bytes go forward a byte at a time; longer ones choose their direction from the
 * page offsets of source and destination (not their addresses), so the guest result for
 * overlapping ranges depends on its own order. The native path takes only what it can
 * reproduce exactly:
 *   - 0-7 bytes: the same forward byte copy (overlap included);
 *   - longer, non-overlapping copies: any order gives the same bytes;
 * and only when both ranges lie in the span the lifted code accesses inline
 * (g_vm_inline_span) and no destination line is armed for SPU coherence at entry.
 * Everything else, overlapping copies of 8 bytes or more and lengths over 64 MB included,
 * runs the lifted body. During the copy each destination line's coherence bit is read
 * again just before the line is written, and a line an SPU reserved meanwhile is written
 * through the runtime's vm_write8 (lock line, lost-reservation event), as the lifted
 * stores would be (copy_lines below).
 *
 * What this does not reproduce, by design: the lifted code's exact store order, widths
 * and transient states (a concurrent reader of the destination may see a different
 * partial copy); its reads of whole doublewords past the end of the source on some paths
 * (the native copy reads only the source range, so a fault the lifted code would take
 * just past the source is not taken); and the final values of the volatile registers it
 * clobbers (r0, r4-r12, ctr, cr fields): only r3 (the destination, zero-extended) and r4
 * are set. Faults inside the ranges are served by the same handler either way.
 *
 * GT5P_PPU_MEMMOVE=0 lifted only (default), 1 native, 2 native with a report every 5 s
 * of calls, bytes and fallbacks by reason. Experimental: off by default, because the
 * differences above cannot be made identical and the measured saving is small (about a
 * point of a core per frame thread, no frame-rate change). Tests:
 * scripts/test/ppu_memmove.py (results against the lifted function, mid-copy
 * reservations), scripts/test/ppu_native_abi.py (no caller reads a register the native
 * code leaves different). */
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif

extern "C" {
extern uint8_t* vm_base;
extern uint32_t g_vm_inline_span;       /* ppu_loader.cpp: [0x10000, 0x10000 + span) is plain */
extern int g_spu_coh_armed;              /* spu_coherency.c */
extern unsigned char g_spu_coh_bitmap[]; /* a bit per 128-byte line */
}

namespace {
/* The lifted context's fields this file uses (generated/ppu_recomp.h layout). */
struct Ctx { uint64_t gpr[32]; };

int mm_mode()
{
    /* a function-local static: initialised once, thread-safely, by the first caller */
    static const int m = [] { const char* e = getenv("GT5P_PPU_MEMMOVE"); return e && *e ? atoi(e) : 0; }();
    return m;
}

enum { S_NATIVE, S_SMALL, S_ZERO, S_OVERLAP, S_SPAN, S_COH, S_BIG, S_N };
std::atomic<uint64_t> s_cnt[S_N], s_bytes, s_sz[6];
std::atomic<uint64_t> s_last;

void mm_report()
{
#ifdef _WIN32
    const uint64_t now = GetTickCount64();
    uint64_t last = s_last.load(std::memory_order_relaxed);
    if (!last) { s_last.compare_exchange_strong(last, now); return; }
    if (now - last < 5000 || !s_last.compare_exchange_strong(last, now)) return;
    uint64_t c[S_N], z[6];
    for (int i = 0; i < S_N; i++) c[i] = s_cnt[i].exchange(0);
    for (int i = 0; i < 6; i++) z[i] = s_sz[i].exchange(0);
    const uint64_t b = s_bytes.exchange(0);
    const double s = (double)(now - last) / 1000.0;
    fprintf(stderr, "[ppu-memmove] per s: native %.0f (%.0f KB; 0-7 B %.0f, empty %.0f), lifted: overlap %.0f, "
            "outside span %.0f, coherent line %.0f, over 64 MB %.0f; sizes <=7 %.0f, 8-64 %.0f, 65-512 %.0f, "
            "513-4K %.0f, 4K-64K %.0f, >64K %.0f\n",
            (c[S_NATIVE] + c[S_SMALL] + c[S_ZERO]) / s, b / 1024.0 / s, c[S_SMALL] / s, c[S_ZERO] / s,
            c[S_OVERLAP] / s, c[S_SPAN] / s, c[S_COH] / s, c[S_BIG] / s,
            z[0] / s, z[1] / s, z[2] / s, z[3] / s, z[4] / s, z[5] / s);
#endif
}

inline void count(int m, int why, uint64_t n)
{
    if (m < 2) return;
    s_cnt[why].fetch_add(1, std::memory_order_relaxed);
    const int b = n <= 7 ? 0 : n <= 64 ? 1 : n <= 512 ? 2 : n <= 4096 ? 3 : n <= 65536 ? 4 : 5;
    s_sz[b].fetch_add(1, std::memory_order_relaxed);
    if (why <= S_ZERO) s_bytes.fetch_add(n, std::memory_order_relaxed);
    mm_report();
}

inline bool in_span(uint32_t ea, uint64_t n)
{
    /* [ea, ea + n) inside [0x10000, 0x10000 + span) */
    return ea >= 0x10000u && (uint64_t)(ea - 0x10000u) + n <= (uint64_t)g_vm_inline_span;
}

inline bool line_armed(uint32_t line)
{
    return g_spu_coh_armed && ((g_spu_coh_bitmap[line >> 3] >> (line & 7)) & 1u);
}

inline bool coherent_line_in(uint32_t ea, uint64_t n)
{
    if (!g_spu_coh_armed || !n) return false;
    for (uint32_t line = ea >> 7, last = (uint32_t)((ea + n - 1) >> 7); line <= last; line++)
        if (line_armed(line)) return true;
    return false;
}
} // namespace

extern "C" void vm_write8(uint64_t addr, uint8_t val);   /* the runtime's out-of-line store */
#ifdef GT5P_PPU_NATIVE_TEST
/* scripts/test/ppu_memmove.py: lets the harness arm a line between two of the copy's
 * line-sized pieces, as an SPU's GETLLAR could */
extern "C" void gt5p_ppu_native_test_before_line(uint32_t line);
#define BEFORE_LINE(l) gt5p_ppu_native_test_before_line(l)
#else
#define BEFORE_LINE(l) ((void)0)
#endif

/* Store [d, d + n) from [s, s + n) (not overlapping, or n <= 7 copied forward) the way the
 * lifted stores would reach memory: a destination line an SPU has reserved (its bit in the
 * coherence bitmap, set at GETLLAR and never cleared) is written through vm_write8, which
 * takes the lock line and raises the lost-reservation event; any other line is copied
 * directly. Each line's bit is read just before that line is written, as the lifted code
 * reads it before each store; the window between the check and the stores is one line
 * here against one store there (an SPU arming the line inside that window is missed by
 * both alike, until its own data check). */
static void copy_lines(uint32_t d, uint32_t s, uint64_t n)
{
    uint64_t done = 0;
    while (done < n) {
        const uint32_t at = d + (uint32_t)done;
        const uint64_t room = 128u - (at & 127u);
        const uint64_t len = n - done < room ? n - done : room;
        BEFORE_LINE(at >> 7);
        if (line_armed(at >> 7)) {
            for (uint64_t i = 0; i < len; i++) vm_write8(at + i, vm_base[s + done + i]);
        } else if (n <= 7) {
            for (uint64_t i = 0; i < len; i++) vm_base[at + i] = vm_base[s + done + i];   /* forward, byte by byte */
        } else {
            memcpy(vm_base + at, vm_base + s + done, (size_t)len);
        }
        done += len;
    }
}

extern "C" int gt5p_ppu_memmove(void* vctx)
{
    const int m = mm_mode();
    if (!m) return 0;
    Ctx* ctx = (Ctx*)vctx;
    const uint32_t d = (uint32_t)ctx->gpr[3], s = (uint32_t)ctx->gpr[4];
    const uint64_t n = ctx->gpr[5];
    if (n > (64ull << 20)) { count(m, S_BIG, n); return 0; }
    /* outside the span the lifted accesses take vm_read/vm_write, which may do more than a
     * plain access: leave those to it */
    if (n && (!in_span(d, n) || !in_span(s, n))) { count(m, S_SPAN, n); return 0; }
    /* a destination line already reserved at entry: the lifted body, as before */
    if (coherent_line_in(d, n)) { count(m, S_COH, n); return 0; }
    if (n > 7 && (uint64_t)d < (uint64_t)s + n && (uint64_t)s < (uint64_t)d + n) { count(m, S_OVERLAP, n); return 0; }
    copy_lines(d, s, n);
    count(m, n == 0 ? S_ZERO : n <= 7 ? S_SMALL : S_NATIVE, n);
    ctx->gpr[3] = d;   /* the guest zero-extends both pointers; r3 is its return value */
    ctx->gpr[4] = s;
    return 1;
}
