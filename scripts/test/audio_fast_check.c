/* The audio programs' arithmetic with one look at each result (GT5P_AUDIO_FAST_CHECK=1) against a look at
 * every operand (0): the same bits for edge values and random ones, in every rounding and flush mode the
 * lanes use, and the time of both. Built once per setting; audio_fast_check.py compares what they print. */
#include "gt5p_spu_audio_math.h"
#include <stdio.h>
#include <windows.h>

static uint32_t seed = 0x32A71u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static const uint32_t k_edge[] = {
    0, 0x80000000u, 1, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu, 0x00800000u, 0x80800000u, 0x3F800000u, 0xBF800000u,
    0x34000000u, 0x7F000000u, 0xFF000000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7F800001u,
    0xFF800001u, 0x7FC00000u, 0xFFC00000u, 0x7FFFFFFFu, 0xFFFFFFFFu, 0x7FBFFFFFu };
#define NE (sizeof k_edge / sizeof *k_edge)
static uint64_t s_hash = 14695981039346656037ull;
static void add(u128 r)
{
    for (int i = 0; i < 4; i++) {
        uint32_t w = r._u32[i];
#if !GT5P_AUDIO_EXTENDED_RANGE_BUILD
        if ((w & 0x7F800000u) == 0x7F800000u && (w & 0x7FFFFFu)) w = 0x7FC00000u;   /* which NaN is the compiler's choice */
#endif
        s_hash = (s_hash ^ w) * 1099511628211ull;
    }
}
static void all(u128 a, u128 b, u128 c)
{
    add(spu_fm(a, b)); add(spu_fma(a, b, c)); add(spu_fms(a, b, c)); add(spu_fnms(a, b, c));
    add(spu_fa(a, b)); add(spu_fs(a, b)); add(spu_fceq(a, b)); add(spu_fcgt(a, b)); add(spu_fi(a, b));
}
static __declspec(noinline) u128 chain(u128 x, u128 k, int n)
{
    u128 y = x, z = k;
    for (int i = 0; i < n; i++) {
        y = spu_fma(y, k, x); z = spu_fnms(z, k, y); y = spu_fm(y, k); z = spu_fa(z, x); y = spu_fs(y, z);
    }
    return y;
}
int main(void)
{
    const unsigned modes[] = { 0x1F80u, 0x7F80u, 0x9FC0u, 0xFFC0u };   /* nearest, to zero; the same flushing */
    for (int m = 0; m < 4; m++) {
        _mm_setcsr(modes[m]);
        for (size_t i = 0; i < NE; i++) for (size_t j = 0; j < NE; j++) for (size_t k = 0; k < NE; k++) {
            u128 a, b, c;
            for (int l = 0; l < 4; l++) {
                a._u32[l] = k_edge[(i + l) % NE]; b._u32[l] = k_edge[(j + 5u * l) % NE]; c._u32[l] = k_edge[(k + 11u * l) % NE]; }
            all(a, b, c);
        }
        for (int i = 0; i < 1000000; i++) {
            u128 a, b, c;
            for (int l = 0; l < 4; l++) { a._u32[l] = rnd(); b._u32[l] = rnd(); c._u32[l] = rnd(); }
            const int p = i & 3, l = (i >> 2) & 3;      /* often an odd exponent in one lane only */
            if (p == 1) a._u32[l] |= 0x7F800000u; else if (p == 2) b._u32[l] |= 0x7F800000u; else if (p == 3) c._u32[l] |= 0x7F800000u;
            if (i & 16) b._u32[l] &= 0x807FFFFFu;
            all(a, b, c);
        }
    }
    printf("hash %016llx\n", (unsigned long long)s_hash);
    _mm_setcsr(0x9FC0u);
    u128 x, k; for (int l = 0; l < 4; l++) { x._f32[l] = 0.1f + 0.2f * l; k._f32[l] = 0.3f - 0.1f * l; }
    double best = 1e9; u128 y = x;
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f);
    for (int r = 0; r < 7; r++) {
        QueryPerformanceCounter(&t0); y = chain(x, k, 4000000); QueryPerformanceCounter(&t1);
        const double ns = (double)(t1.QuadPart - t0.QuadPart) * 1e9 / (double)f.QuadPart / 20e6;
        if (ns < best) best = ns;
    }
    printf("time %.3f ns an operation (%08x)\n", best, y._u32[0]);
    return 0;
}
