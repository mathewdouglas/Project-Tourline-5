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
 * (g_vm_inline_span) and no destination line is armed for SPU coherence (those stores
 * go through vm_write and the lock line). Everything else, overlapping copies of 8 bytes
 * or more and lengths over 64 MB included, runs the lifted body. Faults in guest memory
 * are served by the same handler either way (it does not depend on the faulting code).
 * One difference by design: some lifted paths read whole doublewords past the end of
 * the source; the native copy reads only the source range.
 *
 * GT5P_PPU_MEMMOVE=0 lifted only (rollback), 1 native (default), 2 native with a
 * report every 5 s of calls, bytes and fallbacks by reason. Test: scripts/test/ppu_memmove.py. */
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
    static int m = -1;
    if (m < 0) { const char* e = getenv("GT5P_PPU_MEMMOVE"); m = e && *e ? atoi(e) : 1; }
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

inline bool coherent_line_in(uint32_t ea, uint64_t n)
{
    if (!g_spu_coh_armed || !n) return false;
    for (uint32_t line = ea >> 7, last = (uint32_t)((ea + n - 1) >> 7); line <= last; line++)
        if ((g_spu_coh_bitmap[line >> 3] >> (line & 7)) & 1u) return true;
    return false;
}
} // namespace

extern "C" int gt5p_ppu_memmove(void* vctx)
{
    const int m = mm_mode();
    if (!m) return 0;
    Ctx* ctx = (Ctx*)vctx;
    const uint32_t d = (uint32_t)ctx->gpr[3], s = (uint32_t)ctx->gpr[4];
    const uint64_t n = ctx->gpr[5];
    if (n > (64ull << 20)) { count(m, S_BIG, n); return 0; }
    if (n && (!in_span(d, n) || !in_span(s, n))) { count(m, S_SPAN, n); return 0; }
    if (coherent_line_in(d, n)) { count(m, S_COH, n); return 0; }
    if (n <= 7) {
        /* the guest's short path: forward, a byte at a time */
        uint8_t* dp = vm_base + d; const uint8_t* sp = vm_base + s;
        for (uint64_t i = 0; i < n; i++) dp[i] = sp[i];
        count(m, n ? S_SMALL : S_ZERO, n);
    } else {
        if ((uint64_t)d < (uint64_t)s + n && (uint64_t)s < (uint64_t)d + n) { count(m, S_OVERLAP, n); return 0; }
        memcpy(vm_base + d, vm_base + s, (size_t)n);
        count(m, S_NATIVE, n);
    }
    ctx->gpr[3] = d;   /* the guest zero-extends both pointers; r3 is its return value */
    ctx->gpr[4] = s;
    return 1;
}
