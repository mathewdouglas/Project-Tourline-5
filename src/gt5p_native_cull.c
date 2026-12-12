/*
 * gt5p_native_cull.c -- the triangle loop of the car render job's cull as native code.
 *
 * Body b0196FF40 (workload 4: the car list's and the race's car render pass) culls each batch's
 * triangles at 0xAB00: a vertex stage leaves per vertex screen x, y and near / far flags in its
 * scratch (r8) and the batch's constants in registers; from 0xAF88 a software-pipelined loop
 * (0xAFC0..0xB204, 4 triangles a pass) decides every triangle and packs the kept ones in place
 * at the front of the list (r3); 0xB4E0 then restores the caller's registers and writes the
 * kept count. At Rome with the field in view the loop's functions are about a fifth of the
 * workload's time (progress-gt5.md, 2026-11-22).
 *
 * gt5_cull_af88 (a jump hook at 0xAF88, scripts/spu_native_patch.py) decides 8 triangles a
 * step in AVX2 and makes the loop's stores as the lifted loop makes them, sets the two
 * registers the loop leaves for 0xB4E0 (r13 the write position, r40 the read counter) and
 * returns 1: the lifted code goes on at 0xB4E0. It returns 0 (the lifted loop runs) for an
 * interrupt pending, a sample pattern 1 or 5 (not verified), a value with exponent 255, an
 * index past the vertices, counters of another shape, or a CPU without AVX2/FMA.
 *
 * The decision logic and the store model are gt5-recomp's (MIT License, Copyright (c) 2026
 * MormonFTP-hub, GT5/src/native/native_w018CAD00.c, nx_decide / nx_pack, 2026-11-20; their job
 * w018CAD00 is byte-identical to b0196FF40). Changed for this runtime: its SPU float runs in the
 * thread's own MXCSR mode (no round-toward-zero requirement: the same host operations give the
 * same bits in any mode), and fma/fnms are computed as the lifted copy does them, fused in an
 * FMA copy, through doubles otherwise (`fused`, from the hook).
 *
 * GT5P_NATIVE_CULL=0: the lifted loop always. Test: scripts/test/native_cull.py (captured states:
 * local store and every register but the volatile r2-r79 the same as the lifted run).
 *
 * The optional B210 -> B4E0 variant uses the guest's 512-byte coverage table:
 * quantize bounds in eighths, clamp the Y span for the table, index by Y/X
 * phases, then compare its threshold against X span. Its pipeline starts
 * with a different carried quadword and two fill batches. Only measured
 * pattern 5 is enabled; aliases and unknown values remain lifted.
 * GT5P_NATIVE_CULL_TABLE=1 opts in (default off). --table-only --expand in
 * native_cull.py compares against the existing native cull, requires this
 * path to be exercised, and varies batch counts and facing flags.
 */
#include "spu_context.h"
#include "spu_helpers.h"
#include <immintrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NC_LSM (SPU_LS_MASK & ~0u)
static inline uint32_t nc_be32(const uint8_t* ls, uint32_t a) { uint32_t v; memcpy(&v, ls + (a & SPU_LS_MASK), 4); return __builtin_bswap32(v); }

/* ---- the sample pattern of the batch 0xAB00 started (a plain hook there) ---- */
#if defined(_MSC_VER) && !defined(__clang__)
#define NC_TLS __declspec(thread)
#else
#define NC_TLS _Thread_local
#endif
static NC_TLS const spu_context* t_nc_ctx;
static NC_TLS uint32_t t_nc_pat;
/* GT5P_GEOTRACE (src/gt5p_geotrace.cpp): the batch's entry and its kept count, out of band. */
void gt5p_geotrace_batch(const void* ctx, int kind, uint32_t a, uint32_t b, uint32_t c, uint32_t d);
uint16_t gt5p_geotrace_image_of(const void* ctx, uint32_t pc)
{
    const spu_context* c = (const spu_context*)ctx;
    for (unsigned s = 0; s < 4; ++s)
        if (c->resident_code[s].image_id && pc - c->resident_code[s].lsa < c->resident_code[s].size)
            return (uint16_t)c->resident_code[s].image_id;
    return (uint16_t)(c->resident_ovl ? c->resident_ovl : c->image_id);
}
#include "ps3emu/geotrace.h"
void gt5p_cull_ab00(spu_context* ctx)
{
    t_nc_ctx = ctx;
    t_nc_pat = ctx->ls[ctx->gpr[5]._u32[0] & SPU_LS_MASK & ~15u];
    if (__builtin_expect(g_ps3_geotrace != 0, 0)) {
        const uint32_t line = ctx->gpr[4]._u32[0] & SPU_LS_MASK & ~15u;
        gt5p_geotrace_batch(ctx, 'B', ctx->gpr[3]._u32[0], nc_be32(ctx->ls, line), nc_be32(ctx->ls, line + 4), ctx->gpr[10]._u32[0]);
    }
}
/* A plain hook at 0xB4E0, which every batch reaches (natively or lifted): r13 is the
 * packed list's write position, 8 bytes a kept triangle. Trace only. */
void gt5p_cull_b4e0(spu_context* ctx)
{
    if (__builtin_expect(g_ps3_geotrace != 0, 0))
        gt5p_geotrace_batch(ctx, 'K', ctx->gpr[3]._u32[0], ctx->gpr[13]._u32[0] / 8u, t_nc_pat, 0);
}

/* GT5P_NATIVE_CULL (read once) and the CPU check: AVX2, FMA and the OS saving YMM state */
#include <intrin.h>
static int nc_cpu_ok(void)
{
    int r[4];
    __cpuid(r, 1);
    const int fma = (r[2] >> 12) & 1, osxsave = (r[2] >> 27) & 1, avx = (r[2] >> 28) & 1;
    if (!(fma && osxsave && avx) || (_xgetbv(0) & 6) != 6) return 0;
    __cpuidex(r, 7, 0);
    return (r[1] >> 5) & 1;   /* AVX2 */
}
static int g_nc_on = -1;
static __attribute__((noinline)) int nc_init(void)
{
    const char* e = getenv("GT5P_NATIVE_CULL");
    int on = !(e && e[0] == '0');
    if (on && !nc_cpu_ok()) on = 0;
#ifdef NC_FORCE_OFF   /* scripts/test/native_cull.py: the lifted reference build */
    on = 0;
#endif
    g_nc_on = on;
    return on;
}

typedef struct {
    float bias, k1, k2, xlim, ylim;
    uint32_t flip;          /* r36: 0, or the sign bit */
    int two_sided;          /* r10 == 16 */
    uint32_t cover_mask;    /* r58 */
    uint32_t near_off;      /* r50: ~0 = no near-plane test */
} nc_consts;

/* One worker's projection cache. A batch can pass the host-order lines directly
 * to the cull, but only within this call and for the exact LS range produced. */
typedef struct {
    uint32_t* lines;
    uint32_t base, count;
} nc_projection;

static uint32_t* nc_lines(uint32_t nv4)
{
    static NC_TLS uint32_t* lines;
    static NC_TLS uint32_t capacity;
    if (nv4 > capacity) {
        uint32_t* next = (uint32_t*)_mm_malloc(16u * nv4, 32);
        if (!next) return NULL;
        _mm_free(lines);
        lines = next;
        capacity = nv4;
    }
    return lines;
}

#pragma clang attribute push (__attribute__((target("avx2,fma"))), apply_to = function)

/* SPU cflts(x, 172): x * 2 truncated toward zero, saturated to int32 */
static inline __m256i nc_cflts2(__m256 x)
{
    const __m256 t = _mm256_add_ps(x, x);
    __m256i r = _mm256_cvttps_epi32(t);
    const __m256 pos_over = _mm256_cmp_ps(t, _mm256_set1_ps(2147483648.0f), _CMP_GE_OQ);
    return _mm256_blendv_epi8(r, _mm256_set1_epi32(0x7FFFFFFF), _mm256_castps_si256(pos_over));
}
static inline __m256i nc_cflts8(__m256 x)
{
    const __m256 t = _mm256_mul_ps(x, _mm256_set1_ps(8.0f));
    const __m256i r = _mm256_cvttps_epi32(t);
    return _mm256_blendv_epi8(r, _mm256_set1_epi32(0x7FFFFFFF),
        _mm256_castps_si256(_mm256_cmp_ps(t, _mm256_set1_ps(2147483648.0f), _CMP_GE_OQ)));
}
/* a * b + c as the lifted copy computes it: fused, or (float)((double)a * b + c) */
static inline __m256 nc_fma(__m256 a, __m256 b, __m256 c, int fused)
{
    if (fused) return _mm256_fmadd_ps(a, b, c);
    const __m256d lo = _mm256_add_pd(_mm256_mul_pd(_mm256_cvtps_pd(_mm256_castps256_ps128(a)), _mm256_cvtps_pd(_mm256_castps256_ps128(b))),
                                     _mm256_cvtps_pd(_mm256_castps256_ps128(c)));
    const __m256d hi = _mm256_add_pd(_mm256_mul_pd(_mm256_cvtps_pd(_mm256_extractf128_ps(a, 1)), _mm256_cvtps_pd(_mm256_extractf128_ps(b, 1))),
                                     _mm256_cvtps_pd(_mm256_extractf128_ps(c, 1)));
    return _mm256_set_m128(_mm256_cvtpd_ps(hi), _mm256_cvtpd_ps(lo));
}
/* c - a * b: spu_fnms(a, b, c) = fmaf(a, -b, c) */
static inline __m256 nc_fnms(__m256 a, __m256 b, __m256 c, int fused)
{
    if (fused) return _mm256_fnmadd_ps(a, b, c);
    const __m256 nb = _mm256_xor_ps(b, _mm256_set1_ps(-0.0f));
    return nc_fma(a, nb, c, 0);
}
/* a * b - c: spu_fms(a, b, c) = fmaf(a, b, -c) */
static inline __m256 nc_fms(__m256 a, __m256 b, __m256 c, int fused)
{
    if (fused) return _mm256_fmsub_ps(a, b, c);
    const __m256 nc = _mm256_xor_ps(c, _mm256_set1_ps(-0.0f));
    return nc_fma(a, b, nc, 0);
}
/* the 16-byte host-order lines (x y near far) of 8 vertices -> x[8], y[8], near[8], far[8] */
static inline void nc_role(const uint32_t* soa, const int32_t* idx, __m256* x, __m256* y, __m256i* nn, __m256i* ff)
{
    const __m128i* L = (const __m128i*)soa;
    const __m256i r0 = _mm256_setr_m128i(_mm_load_si128(L + idx[0]), _mm_load_si128(L + idx[4]));
    const __m256i r1 = _mm256_setr_m128i(_mm_load_si128(L + idx[1]), _mm_load_si128(L + idx[5]));
    const __m256i r2 = _mm256_setr_m128i(_mm_load_si128(L + idx[2]), _mm_load_si128(L + idx[6]));
    const __m256i r3 = _mm256_setr_m128i(_mm_load_si128(L + idx[3]), _mm_load_si128(L + idx[7]));
    const __m256i t0 = _mm256_unpacklo_epi32(r0, r1), t1 = _mm256_unpackhi_epi32(r0, r1);
    const __m256i t2 = _mm256_unpacklo_epi32(r2, r3), t3 = _mm256_unpackhi_epi32(r2, r3);
    *x = _mm256_castsi256_ps(_mm256_unpacklo_epi64(t0, t2)); *y = _mm256_castsi256_ps(_mm256_unpackhi_epi64(t0, t2));
    *nn = _mm256_unpacklo_epi64(t1, t3); *ff = _mm256_unpackhi_epi64(t1, t3);
}
/* Pattern 5 coverage. A byte at rotated offset q is selected from a
 * 16-byte line. Gather its containing dword so even offset 511 is in range. */
static inline __m256i nc_coverage8(const uint8_t* table, __m256i x, __m256i y, __m256i dx, __m256i dy)
{
    const __m256i seven = _mm256_set1_epi32(7), low = _mm256_set1_epi32(15);
    const __m256i row = _mm256_slli_epi32(_mm256_min_epu32(dy, seven), 6);
    const __m256i phases = _mm256_or_si256(_mm256_slli_epi32(_mm256_and_si256(y, seven), 3),
                                          _mm256_and_si256(x, seven));
    const __m256i q = _mm256_or_si256(row, phases);
    const __m256i offset = _mm256_or_si256(_mm256_andnot_si256(low, q),
        _mm256_and_si256(low, _mm256_add_epi32(q, _mm256_set1_epi32(3))));
    const __m256i words = _mm256_i32gather_epi32((const int*)table, _mm256_srli_epi32(offset, 2), 4);
    const __m256i shift = _mm256_slli_epi32(_mm256_and_si256(offset, _mm256_set1_epi32(3)), 3);
    const __m256i threshold = _mm256_and_si256(_mm256_srlv_epi32(words, shift), _mm256_set1_epi32(255));
    return _mm256_xor_si256(_mm256_cmpgt_epi32(threshold, dx), _mm256_set1_epi32(-1));
}

/* keep: bit (t & 7) of byte t >> 3 = triangle t kept. The number kept, or -1 for a value
 * outside what the x86 operations reproduce (the lifted loop then runs). */
static int nc_decide(const uint8_t* ls, uint32_t list, uint32_t scratch, uint32_t ntri, uint32_t nvert,
                     const nc_consts* k, uint8_t* keep, int fused, const uint8_t* coverage,
                     const uint32_t* projected)
{
    const __m256 bias = _mm256_set1_ps(k->bias), k1 = _mm256_set1_ps(k->k1), k2 = _mm256_set1_ps(k->k2);
    const __m256 xlim = _mm256_set1_ps(k->xlim), ylim = _mm256_set1_ps(k->ylim);
    const __m256 absm = _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFFFF));
    const __m256i flip = _mm256_set1_epi32((int)k->flip);
    const __m256i expmask = _mm256_set1_epi32(0x7F800000);
    __m256i bad = _mm256_setzero_si256();
    int kept = 0;
    const uint32_t nv4 = (nvert + 3u) & ~3u;
    if (scratch > SPU_LS_SIZE - 16u * nv4 || (scratch & 15u)) return -1;
    if ((list & 7u) || list > SPU_LS_SIZE - 8u * ((ntri + 7u) & ~7u)) return -1;
    const uint32_t* soa = projected;
    if (!soa) {
        uint32_t* dst = nc_lines(nv4);
        if (!dst) return -1;
        const __m256i bsw = _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
        for (uint32_t v = 0; v < nv4; v += 2)
            _mm256_store_si256((__m256i*)(dst + 4u * v), _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + scratch + 16u * v)), bsw));
        soa = dst;
    }
    for (uint32_t t0 = 0; t0 < ntri; t0 += 8) {
        int32_t i0v[8], i1v[8], i2v[8];
        const uint32_t n = ntri - t0 < 8 ? ntri - t0 : 8;
        {
            const __m256i hsw = _mm256_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14, 1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
            const uint8_t* e = ls + list + 8u * t0;
            const __m256i v0 = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)e), hsw);
            const __m256i v1 = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(e + 32)), hsw);
            const __m256i ev = _mm256_setr_epi32(0, 2, 4, 6, 1, 3, 5, 7);
            const __m256i p0 = _mm256_permutevar8x32_epi32(v0, ev), p1 = _mm256_permutevar8x32_epi32(v1, ev);
            const __m256i E = _mm256_permute2x128_si256(p0, p1, 0x20), O = _mm256_permute2x128_si256(p0, p1, 0x31);
            const __m256i lo = _mm256_set1_epi32(0xFFFF);
            __m256i I0 = _mm256_and_si256(E, lo), I1 = _mm256_srli_epi32(E, 16), I2 = _mm256_and_si256(O, lo);
            if (n < 8) {
                const __m256i lane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7), valid = _mm256_cmpgt_epi32(_mm256_set1_epi32((int)n), lane);
                I0 = _mm256_blendv_epi8(_mm256_permutevar8x32_epi32(I0, _mm256_setzero_si256()), I0, valid);
                I1 = _mm256_blendv_epi8(_mm256_permutevar8x32_epi32(I1, _mm256_setzero_si256()), I1, valid);
                I2 = _mm256_blendv_epi8(_mm256_permutevar8x32_epi32(I2, _mm256_setzero_si256()), I2, valid);
            }
            const __m256i lim = _mm256_set1_epi32((int)nv4 - 1);
            const __m256i over = _mm256_or_si256(_mm256_cmpgt_epi32(I0, lim), _mm256_or_si256(_mm256_cmpgt_epi32(I1, lim), _mm256_cmpgt_epi32(I2, lim)));
            if (!_mm256_testz_si256(over, over)) return -1;
            _mm256_storeu_si256((__m256i*)i0v, I0); _mm256_storeu_si256((__m256i*)i1v, I1); _mm256_storeu_si256((__m256i*)i2v, I2);
        }
        __m256 Ax, Ay, Bx, By, Cx, Cy; __m256i An, Bn, Cn, Af, Bf, Cf;
        nc_role(soa, i0v, &Ax, &Ay, &An, &Af);
        nc_role(soa, i1v, &Bx, &By, &Bn, &Bf);
        nc_role(soa, i2v, &Cx, &Cy, &Cn, &Cf);
        bad = _mm256_or_si256(bad, _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(Ax), expmask), expmask));
        bad = _mm256_or_si256(bad, _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(Ay), expmask), expmask));
        bad = _mm256_or_si256(bad, _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(Bx), expmask), expmask));
        bad = _mm256_or_si256(bad, _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(By), expmask), expmask));
        bad = _mm256_or_si256(bad, _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(Cx), expmask), expmask));
        bad = _mm256_or_si256(bad, _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(Cy), expmask), expmask));
        const __m256 dxb = _mm256_sub_ps(Bx, Ax), dxc = _mm256_sub_ps(Cx, Ax), dyb = _mm256_sub_ps(By, Ay), dyc = _mm256_sub_ps(Cy, Ay);
        const __m256 s = _mm256_add_ps(_mm256_add_ps(_mm256_and_ps(dxb, absm), _mm256_and_ps(dxc, absm)),
                                       _mm256_add_ps(_mm256_and_ps(dyb, absm), _mm256_and_ps(dyc, absm)));
        const __m256 eps = nc_fma(s, k1, k2, fused);
        const __m256 tt = nc_fnms(dyc, dxb, eps, fused);
        const __m256 uu = nc_fma(dxc, dyb, tt, fused);
        bad = _mm256_or_si256(bad, _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(s), expmask), expmask));
        bad = _mm256_or_si256(bad, _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(uu), expmask), expmask));
        const __m256i degenerate = _mm256_cmpeq_epi32(_mm256_castps_si256(uu), _mm256_castps_si256(eps));
        const __m256 gx = _mm256_cmp_ps(Ax, Bx, _CMP_GT_OQ), gy = _mm256_cmp_ps(Ay, By, _CMP_GT_OQ);
        const __m256 mxAB = _mm256_blendv_ps(Bx, Ax, gx), mnAB = _mm256_blendv_ps(Ax, Bx, gx);
        const __m256 myAB = _mm256_blendv_ps(By, Ay, gy), nyAB = _mm256_blendv_ps(Ay, By, gy);
        const __m256 xmax = _mm256_blendv_ps(mxAB, Cx, _mm256_cmp_ps(Cx, mxAB, _CMP_GT_OQ));
        const __m256 xmin = _mm256_blendv_ps(Cx, mnAB, _mm256_cmp_ps(Cx, mnAB, _CMP_GT_OQ));
        const __m256 ymax = _mm256_blendv_ps(myAB, Cy, _mm256_cmp_ps(Cy, myAB, _CMP_GT_OQ));
        const __m256 ymin = _mm256_blendv_ps(Cy, nyAB, _mm256_cmp_ps(Cy, nyAB, _CMP_GT_OQ));
        const __m256 xmaxb = _mm256_add_ps(xmax, bias), ymaxb = _mm256_add_ps(ymax, bias);
        const __m256i cmask = _mm256_set1_epi32((int)k->cover_mask);
        __m256i cover = _mm256_and_si256(_mm256_sub_epi32(nc_cflts2(xmin), _mm256_and_si256(nc_cflts2(xmaxb), cmask)),
                                               _mm256_sub_epi32(nc_cflts2(ymin), _mm256_and_si256(nc_cflts2(ymaxb), cmask)));
        if (coverage && projected) {
            const __m256i X = nc_cflts8(xmin), Y = nc_cflts8(ymin);
            cover = nc_coverage8(coverage, X, Y, _mm256_sub_epi32(nc_cflts8(xmaxb), X),
                                 _mm256_sub_epi32(nc_cflts8(ymaxb), Y));
        } else if (coverage) {
            uint32_t ix[8], iy[8], dx[8], dy[8], hit[8];
            const __m256i X = nc_cflts8(xmin), Y = nc_cflts8(ymin);
            _mm256_storeu_si256((__m256i*)ix, X); _mm256_storeu_si256((__m256i*)iy, Y);
            _mm256_storeu_si256((__m256i*)dx, _mm256_sub_epi32(nc_cflts8(xmaxb), X));
            _mm256_storeu_si256((__m256i*)dy, _mm256_sub_epi32(nc_cflts8(ymaxb), Y));
            for (unsigned j = 0; j < 8; j++) {
                /* The guest indexes by Y span and Y/X phases, then compares
                 * the threshold with the X span. Its rotate stays in a line. */
                const uint32_t q = ((dy[j] > 7u ? 7u : dy[j]) << 6) + ((iy[j] & 7u) << 3) + (ix[j] & 7u);
                const unsigned threshold = coverage[(q & ~15u) | ((q + 3u) & 15u)];
                hit[j] = (int32_t)dx[j] >= (int32_t)threshold ? ~0u : 0u;
            }
            cover = _mm256_loadu_si256((const __m256i*)hit);
        }
        const __m256i top = _mm256_set1_epi32((int)0xFF000000u);
        const __m256i nA = _mm256_cmpeq_epi32(_mm256_and_si256(An, top), top), nB = _mm256_cmpeq_epi32(_mm256_and_si256(Bn, top), top);
        const __m256i nC = _mm256_cmpeq_epi32(_mm256_and_si256(Cn, top), top);
        const __m256i zA = _mm256_cmpeq_epi32(_mm256_and_si256(An, top), _mm256_setzero_si256());
        const __m256i zB = _mm256_cmpeq_epi32(_mm256_and_si256(Bn, top), _mm256_setzero_si256());
        const __m256i zC = _mm256_cmpeq_epi32(_mm256_and_si256(Cn, top), _mm256_setzero_si256());
        const __m256i noff = _mm256_set1_epi32((int)k->near_off);
        const __m256i allnear = _mm256_andnot_si256(noff, _mm256_and_si256(nA, _mm256_and_si256(nB, nC)));
        const __m256i nonenear = _mm256_or_si256(noff, _mm256_and_si256(zA, _mm256_and_si256(zB, zC)));
        const __m256i facing_on = _mm256_or_si256(allnear, nonenear);
        const __m256i allfar = _mm256_and_si256(Af, _mm256_and_si256(Bf, Cf));
        __m256i facing = _mm256_xor_si256(_mm256_castps_si256(uu), flip);
        if (k->two_sided) facing = _mm256_setzero_si256();
        facing = _mm256_and_si256(facing, facing_on);
        __m256i rej = _mm256_or_si256(degenerate, _mm256_andnot_si256(cover, _mm256_set1_epi32(-1)));
        rej = _mm256_or_si256(rej, facing);
        rej = _mm256_or_si256(rej, allnear);
        rej = _mm256_or_si256(rej, allfar);
        rej = _mm256_or_si256(rej, _mm256_castps_si256(xmaxb));
        rej = _mm256_or_si256(rej, _mm256_castps_si256(ymaxb));
        rej = _mm256_or_si256(rej, _mm256_castps_si256(_mm256_cmp_ps(xmin, xlim, _CMP_GT_OQ)));
        rej = _mm256_or_si256(rej, _mm256_castps_si256(_mm256_cmp_ps(ymin, ylim, _CMP_GT_OQ)));
        const uint32_t km = (~(uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(rej))) & ((1u << n) - 1u);
        keep[t0 >> 3] = (uint8_t)km;
        kept += __builtin_popcount(km);
    }
    if (_mm256_movemask_ps(_mm256_castsi256_ps(bad))) return -1;
    return kept;
}

/* Native AVX2 vertex transform for b0196FF40 0xAD30..0xAEB4.
 * Transforms nv4 (multiple of 4) 16-byte vertices at ls[src_base] into
 * {screen_x, screen_y, near, far} at ls[dst_base], bit-exact with 0xAD30. */
static int nc_vtx_transform(uint8_t* ls, uint32_t src_base, uint32_t dst_base, uint32_t nv4,
                            const spu_context* ctx, int fused, uint32_t* projected)
{
    const __m256i bsw = _mm256_setr_epi8(
        3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12,
        3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const __m256 wx = _mm256_set1_ps(ctx->gpr[31]._f32[0]), wy = _mm256_set1_ps(ctx->gpr[32]._f32[0]);
    const __m256 wz = _mm256_set1_ps(ctx->gpr[34]._f32[0]), ww = _mm256_set1_ps(ctx->gpr[35]._f32[0]);
    const __m256 yx = _mm256_set1_ps(ctx->gpr[39]._f32[0]), yy = _mm256_set1_ps(ctx->gpr[41]._f32[0]);
    const __m256 yz = _mm256_set1_ps(ctx->gpr[43]._f32[0]), yw = _mm256_set1_ps(ctx->gpr[45]._f32[0]);
    const __m256 xx = _mm256_set1_ps(ctx->gpr[47]._f32[0]), xy = _mm256_set1_ps(ctx->gpr[49]._f32[0]);
    const __m256 xz = _mm256_set1_ps(ctx->gpr[50]._f32[0]), xw = _mm256_set1_ps(ctx->gpr[51]._f32[0]);
    const __m256 zx = _mm256_set1_ps(ctx->gpr[52]._f32[0]), zy = _mm256_set1_ps(ctx->gpr[53]._f32[0]);
    const __m256 zz = _mm256_set1_ps(ctx->gpr[54]._f32[0]), zw = _mm256_set1_ps(ctx->gpr[55]._f32[0]);
    const __m256 offY = _mm256_set1_ps(ctx->gpr[28]._f32[0]), offX = _mm256_set1_ps(ctx->gpr[29]._f32[0]);
    const __m256 one = _mm256_set1_ps(1.0f), c_1_64 = _mm256_set1_ps(0.015625f);
    const __m256 sgn_m = _mm256_castsi256_ps(_mm256_set1_epi32((int)0x80000000u));
    const __m256 abs_m = _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFFFF));
    const __m256i one_bits = _mm256_set1_epi32(0x3F800000);
    const __m256i c253 = _mm256_set1_epi32(253), c13 = _mm256_set1_epi32(13), c14 = _mm256_set1_epi32(14);
    const __m256i mFF = _mm256_set1_epi32(0xFF), m1F = _mm256_set1_epi32(0x1F);
    const __m256i m3FF = _mm256_set1_epi32(0x3FF), m7FFFF = _mm256_set1_epi32(0x7FFFF);
    const __m256i mBase = _mm256_set1_epi32((int)0xFFFFFC00u);
    const __m256 inv524k = _mm256_set1_ps(1.0f / 524288.0f);
    const __m256i zero_i = _mm256_setzero_si256();

    for (uint32_t v = 0; v < nv4; v += 8) {
        const int tail4 = (v + 4u == nv4);
        const uint8_t* sp = ls + src_base + 16u * v;
        const uint8_t* sp2 = tail4 ? sp : (sp + 64);
        /* Load 8 vertices (low 128-bit lane = v+0..v+3, high 128-bit lane = v+4..v+7). */
        const __m256i r0 = _mm256_shuffle_epi8(_mm256_setr_m128i(
            _mm_loadu_si128((const __m128i*)(sp + 0)), _mm_loadu_si128((const __m128i*)(sp2 + 0))), bsw);
        const __m256i r1 = _mm256_shuffle_epi8(_mm256_setr_m128i(
            _mm_loadu_si128((const __m128i*)(sp + 16)), _mm_loadu_si128((const __m128i*)(sp2 + 16))), bsw);
        const __m256i r2 = _mm256_shuffle_epi8(_mm256_setr_m128i(
            _mm_loadu_si128((const __m128i*)(sp + 32)), _mm_loadu_si128((const __m128i*)(sp2 + 32))), bsw);
        const __m256i r3 = _mm256_shuffle_epi8(_mm256_setr_m128i(
            _mm_loadu_si128((const __m128i*)(sp + 48)), _mm_loadu_si128((const __m128i*)(sp2 + 48))), bsw);

        /* Transpose AoS -> SoA (X, Y, Z). */
        const __m256i t0 = _mm256_unpacklo_epi32(r0, r1), t1 = _mm256_unpackhi_epi32(r0, r1);
        const __m256i t2 = _mm256_unpacklo_epi32(r2, r3), t3 = _mm256_unpackhi_epi32(r2, r3);
        const __m256 X = _mm256_castsi256_ps(_mm256_unpacklo_epi64(t0, t2));
        const __m256 Y = _mm256_castsi256_ps(_mm256_unpackhi_epi64(t0, t2));
        const __m256 Z = _mm256_castsi256_ps(_mm256_unpacklo_epi64(t1, t3));

        /* 4x3 matrix multiply (exact operand order of 0xAD30). */
        const __m256 W  = nc_fma(Z, wz, nc_fma(Y, wy, nc_fma(X, wx, ww, fused), fused), fused);
        const __m256 Zc = nc_fma(Z, zz, nc_fma(Y, zy, nc_fma(X, zx, zw, fused), fused), fused);
        const __m256 Xc = nc_fma(Z, xz, nc_fma(xy, Y, nc_fma(X, xx, xw, fused), fused), fused);
        const __m256 Yc = nc_fma(Z, yz, nc_fma(Y, yy, nc_fma(X, yx, yw, fused), fused), fused);

        /* abs(W), -abs(W), frest + fi + 1 Newton-Raphson refinement. */
        const __m256 absW    = _mm256_and_ps(W, abs_m);
        const __m256 negAbsW = _mm256_or_ps(W, sgn_m);
        const __m256i ai     = _mm256_castps_si256(absW);
        const __m256i exp    = _mm256_and_si256(_mm256_srli_epi32(ai, 23), mFF);
        const __m256i fidx   = _mm256_and_si256(_mm256_srli_epi32(ai, 18), m1F);
        const __m256i diff   = _mm256_sub_epi32(c253, exp);
        const __m256i rexp   = _mm256_slli_epi32(_mm256_and_si256(diff, _mm256_cmpgt_epi32(diff, zero_i)), 23);
        const __m256i frac   = _mm256_i32gather_epi32((const int*)spu_frest_fraction_lut, fidx, 4);
        const __m256i est    = _mm256_blendv_epi8(_mm256_or_si256(rexp, frac),
                                                  _mm256_set1_epi32(0x7FFFFFFF),
                                                  _mm256_cmpeq_epi32(exp, zero_i));
        const __m256i e_est  = _mm256_and_si256(_mm256_srli_epi32(est, 23), mFF);
        __m256 fi_val;
        if (__builtin_expect(_mm256_movemask_epi8(_mm256_cmpgt_epi32(c14, e_est)), 0)) {
            uint32_t a8[8], b8[8]; float f8[8];
            _mm256_storeu_si256((__m256i*)a8, ai);
            _mm256_storeu_si256((__m256i*)b8, est);
            for (int k = 0; k < 8; k++) {
                uint32_t rb = b8[k], ra = a8[k];
                uint32_t eb = (rb >> 23) & 0xFFu;
                uint32_t bb = rb & 0xFFFFFC00u;
                float b_f; memcpy(&b_f, &bb, 4);
                float st = spu__ldexpf((float)(rb & 0x3FFu), (int)eb - 127 - 13);
                if (b_f < 0.0f) st = -st;
                float yf = spu__ldexpf((float)(ra & 0x7FFFFu), -19);
                f8[k] = b_f - st * yf;
            }
            fi_val = _mm256_loadu_ps(f8);
        } else {
            const __m256 base    = _mm256_castsi256_ps(_mm256_and_si256(est, mBase));
            const __m256 scale   = _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_sub_epi32(e_est, c13), 23));
            const __m256 step    = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_and_si256(est, m3FF)), scale);
            const __m256 y_fi    = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_and_si256(ai, m7FFFF)), inv524k);
            fi_val = _mm256_sub_ps(base, _mm256_mul_ps(step, y_fi));
        }

        const __m256 nr_err  = nc_fnms(absW, fi_val, one, fused);
        const __m256 invW    = nc_fma(fi_val, nr_err, fi_val, fused);

        /* Clip flags and screen X, Y. */
        const __m256 w_neg_f = _mm256_castsi256_ps(_mm256_and_si256(
            _mm256_srai_epi32(_mm256_castps_si256(W), 31), one_bits));
        const __m256 far_f   = _mm256_cmp_ps(Zc, absW, _CMP_GT_OQ);
        const __m256 near_f  = _mm256_cmp_ps(negAbsW, Zc, _CMP_GT_OQ);
        const __m256 sy      = nc_fma(w_neg_f, offY, nc_fms(invW, Yc, c_1_64, fused), fused);
        const __m256 sx      = nc_fma(w_neg_f, offX, nc_fms(Xc, invW, c_1_64, fused), fused);

        /* Transpose SoA (sx, sy, near, far) -> AoS and store big-endian. */
        const __m256i o0 = _mm256_unpacklo_epi32(_mm256_castps_si256(sx), _mm256_castps_si256(sy));
        const __m256i o1 = _mm256_unpackhi_epi32(_mm256_castps_si256(sx), _mm256_castps_si256(sy));
        const __m256i o2 = _mm256_unpacklo_epi32(_mm256_castps_si256(near_f), _mm256_castps_si256(far_f));
        const __m256i o3 = _mm256_unpackhi_epi32(_mm256_castps_si256(near_f), _mm256_castps_si256(far_f));
        const __m256i a = _mm256_unpacklo_epi64(o0, o2), b = _mm256_unpackhi_epi64(o0, o2);
        const __m256i c = _mm256_unpacklo_epi64(o1, o3), d = _mm256_unpackhi_epi64(o1, o3);
        if (projected) {
            __m256i* p = (__m256i*)(projected + 4u * v);
            _mm256_store_si256(p,     _mm256_permute2x128_si256(a, b, 0x20));
            _mm256_store_si256(p + 1, _mm256_permute2x128_si256(c, d, 0x20));
            if (!tail4) {
                _mm256_store_si256(p + 2, _mm256_permute2x128_si256(a, b, 0x31));
                _mm256_store_si256(p + 3, _mm256_permute2x128_si256(c, d, 0x31));
            }
        }
        const __m256i v0 = _mm256_shuffle_epi8(a, bsw), v1 = _mm256_shuffle_epi8(b, bsw);
        const __m256i v2 = _mm256_shuffle_epi8(c, bsw), v3 = _mm256_shuffle_epi8(d, bsw);

        uint8_t* dp = ls + dst_base + 16u * v;
        _mm_storeu_si128((__m128i*)(dp + 0),  _mm256_castsi256_si128(v0));
        _mm_storeu_si128((__m128i*)(dp + 16), _mm256_castsi256_si128(v1));
        _mm_storeu_si128((__m128i*)(dp + 32), _mm256_castsi256_si128(v2));
        _mm_storeu_si128((__m128i*)(dp + 48), _mm256_castsi256_si128(v3));
        if (!tail4) {
            _mm_storeu_si128((__m128i*)(dp + 64),  _mm256_extracti128_si256(v0, 1));
            _mm_storeu_si128((__m128i*)(dp + 80),  _mm256_extracti128_si256(v1, 1));
            _mm_storeu_si128((__m128i*)(dp + 96),  _mm256_extracti128_si256(v2, 1));
            _mm_storeu_si128((__m128i*)(dp + 112), _mm256_extracti128_si256(v3, 1));
        }
    }
    return 1;
}

/* Native AVX2 vertex transform for b0196FF40 0xF970..0xFA78.
 * Transforms nv4 (multiple of 4) 16-byte vertices at ls[src_base] into
 * {ox, oy, oz, 0.0f} at ls[dst_base], bit-exact with 0xF970. */
static int nc_f970_transform(uint8_t* ls, uint32_t src_base, uint32_t dst_base, uint32_t nv4,
                             const spu_context* ctx, int fused)
{
    const __m256i bsw = _mm256_setr_epi8(
        3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12,
        3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const __m256 wx = _mm256_set1_ps(ctx->gpr[34]._f32[0]), wy = _mm256_set1_ps(ctx->gpr[28]._f32[0]);
    const __m256 wz = _mm256_set1_ps(ctx->gpr[37]._f32[0]), ww = _mm256_set1_ps(ctx->gpr[32]._f32[0]);
    const __m256 zx = _mm256_set1_ps(ctx->gpr[22]._f32[0]), zy = _mm256_set1_ps(ctx->gpr[21]._f32[0]);
    const __m256 zz = _mm256_set1_ps(ctx->gpr[6]._f32[0]),  zw = _mm256_set1_ps(ctx->gpr[38]._f32[0]);
    const __m256 yx = _mm256_set1_ps(ctx->gpr[39]._f32[0]), yy = _mm256_set1_ps(ctx->gpr[35]._f32[0]);
    const __m256 yz = _mm256_set1_ps(ctx->gpr[29]._f32[0]), yw = _mm256_set1_ps(ctx->gpr[23]._f32[0]);
    const __m256 xx = _mm256_set1_ps(ctx->gpr[2]._f32[0]),  xy = _mm256_set1_ps(ctx->gpr[42]._f32[0]);
    const __m256 xz = _mm256_set1_ps(ctx->gpr[27]._f32[0]), xw = _mm256_set1_ps(ctx->gpr[33]._f32[0]);
    const __m256 zflip = _mm256_castsi256_ps(_mm256_set1_epi32((int)ctx->gpr[45]._u32[0]));
    const __m256 c_sub = _mm256_set1_ps(ctx->gpr[11]._f32[0]);
    const __m256 one   = _mm256_set1_ps(ctx->gpr[13]._f32[0]);
    const __m256 abs_m = _mm256_castsi256_ps(_mm256_set1_epi32((int)ctx->gpr[25]._u32[0]));
    const __m256 sgn_m = _mm256_castsi256_ps(_mm256_set1_epi32((int)0x80000000u));
    const __m256 zero_f = _mm256_setzero_ps();
    const __m256i sgn_i = _mm256_set1_epi32((int)0x80000000u);
    const __m256i c253 = _mm256_set1_epi32(253), c13 = _mm256_set1_epi32(13), c14 = _mm256_set1_epi32(14);
    const __m256i mFF = _mm256_set1_epi32(0xFF), m1F = _mm256_set1_epi32(0x1F);
    const __m256i m3FF = _mm256_set1_epi32(0x3FF), m7FFFF = _mm256_set1_epi32(0x7FFFF);
    const __m256i mBase = _mm256_set1_epi32((int)0xFFFFFC00u);
    const __m256 inv524k = _mm256_set1_ps(1.0f / 524288.0f);
    const __m256i zero_i = _mm256_setzero_si256();

    for (uint32_t v = 0; v < nv4; v += 8) {
        const int tail4 = (v + 4u == nv4);
        const uint8_t* sp = ls + src_base + 16u * v;
        const uint8_t* sp2 = tail4 ? sp : (sp + 64);
        const __m256i r0 = _mm256_shuffle_epi8(_mm256_setr_m128i(
            _mm_loadu_si128((const __m128i*)(sp + 0)), _mm_loadu_si128((const __m128i*)(sp2 + 0))), bsw);
        const __m256i r1 = _mm256_shuffle_epi8(_mm256_setr_m128i(
            _mm_loadu_si128((const __m128i*)(sp + 16)), _mm_loadu_si128((const __m128i*)(sp2 + 16))), bsw);
        const __m256i r2 = _mm256_shuffle_epi8(_mm256_setr_m128i(
            _mm_loadu_si128((const __m128i*)(sp + 32)), _mm_loadu_si128((const __m128i*)(sp2 + 32))), bsw);
        const __m256i r3 = _mm256_shuffle_epi8(_mm256_setr_m128i(
            _mm_loadu_si128((const __m128i*)(sp + 48)), _mm_loadu_si128((const __m128i*)(sp2 + 48))), bsw);

        const __m256i t0 = _mm256_unpacklo_epi32(r0, r1), t1 = _mm256_unpackhi_epi32(r0, r1);
        const __m256i t2 = _mm256_unpacklo_epi32(r2, r3), t3 = _mm256_unpackhi_epi32(r2, r3);
        const __m256 X  = _mm256_castsi256_ps(_mm256_unpacklo_epi64(t0, t2));
        const __m256 Y  = _mm256_castsi256_ps(_mm256_unpackhi_epi64(t0, t2));
        const __m256 Z  = _mm256_castsi256_ps(_mm256_unpacklo_epi64(t1, t3));
        const __m256 Zf = _mm256_xor_ps(Z, zflip);

        const __m256 W  = nc_fma(Z,  wz, nc_fma(Y,  wy, nc_fma(X,  wx, ww, fused), fused), fused);
        const __m256 Zo = nc_fma(Zf, zz, nc_fma(Y,  zy, nc_fma(X,  zx, zw, fused), fused), fused);
        const __m256 Yo = nc_fma(Zf, yz, nc_fma(yy, Y,  nc_fma(X,  yx, yw, fused), fused), fused);
        const __m256 Xo = nc_fma(Zf, xz, nc_fma(Y,  xy, nc_fma(xx, X,  xw, fused), fused), fused);

        /* Signed frest(W) + fi(W, est) + 1 Newton-Raphson step. */
        const __m256i wi    = _mm256_castps_si256(W);
        const __m256i sign  = _mm256_and_si256(wi, sgn_i);
        const __m256i exp   = _mm256_and_si256(_mm256_srli_epi32(wi, 23), mFF);
        const __m256i fidx  = _mm256_and_si256(_mm256_srli_epi32(wi, 18), m1F);
        const __m256i diff  = _mm256_sub_epi32(c253, exp);
        const __m256i rexp  = _mm256_slli_epi32(_mm256_and_si256(diff, _mm256_cmpgt_epi32(diff, zero_i)), 23);
        const __m256i frac  = _mm256_i32gather_epi32((const int*)spu_frest_fraction_lut, fidx, 4);
        const __m256i est   = _mm256_blendv_epi8(
            _mm256_or_si256(sign, _mm256_or_si256(rexp, frac)),
            _mm256_or_si256(sign, _mm256_set1_epi32(0x7FFFFFFF)),
            _mm256_cmpeq_epi32(exp, zero_i));
        const __m256i e_est = _mm256_and_si256(_mm256_srli_epi32(est, 23), mFF);
        __m256 fi_val;
        if (__builtin_expect(_mm256_movemask_epi8(_mm256_cmpgt_epi32(c14, e_est)), 0)) {
            uint32_t a8[8], b8[8]; float f8[8];
            _mm256_storeu_si256((__m256i*)a8, wi);
            _mm256_storeu_si256((__m256i*)b8, est);
            for (int k = 0; k < 8; k++) {
                uint32_t rb = b8[k], ra = a8[k];
                uint32_t eb = (rb >> 23) & 0xFFu;
                uint32_t bb = rb & 0xFFFFFC00u;
                float b_f; memcpy(&b_f, &bb, 4);
                float st = spu__ldexpf((float)(rb & 0x3FFu), (int)eb - 127 - 13);
                if (b_f < 0.0f) st = -st;
                float yf = spu__ldexpf((float)(ra & 0x7FFFFu), -19);
                f8[k] = b_f - st * yf;
            }
            fi_val = _mm256_loadu_ps(f8);
        } else {
            const __m256 base  = _mm256_castsi256_ps(_mm256_and_si256(est, mBase));
            const __m256 scale = _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_sub_epi32(e_est, c13), 23));
            __m256 step        = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_and_si256(est, m3FF)), scale);
            step = _mm256_xor_ps(step, _mm256_and_ps(_mm256_cmp_ps(base, zero_f, _CMP_LT_OQ), sgn_m));
            const __m256 y_fi  = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_and_si256(wi, m7FFFF)), inv524k);
            fi_val = _mm256_sub_ps(base, _mm256_mul_ps(step, y_fi));
        }

        const __m256 nr_err  = nc_fnms(fi_val, W, one, fused);
        const __m256 invW    = nc_fma(nr_err, fi_val, fi_val, fused);
        const __m256 absInvW = _mm256_and_ps(invW, abs_m);

        const __m256 ox = nc_fms(Xo, absInvW, c_sub, fused);
        const __m256 oy = nc_fms(Yo, absInvW, c_sub, fused);
        const __m256 oz = nc_fms(Zo, absInvW, c_sub, fused);

        const __m256i o0 = _mm256_unpacklo_epi32(_mm256_castps_si256(ox), _mm256_castps_si256(oy));
        const __m256i o1 = _mm256_unpackhi_epi32(_mm256_castps_si256(ox), _mm256_castps_si256(oy));
        const __m256i o2 = _mm256_unpacklo_epi32(_mm256_castps_si256(oz), zero_i);
        const __m256i o3 = _mm256_unpackhi_epi32(_mm256_castps_si256(oz), zero_i);
        const __m256i v0 = _mm256_shuffle_epi8(_mm256_unpacklo_epi64(o0, o2), bsw);
        const __m256i v1 = _mm256_shuffle_epi8(_mm256_unpackhi_epi64(o0, o2), bsw);
        const __m256i v2 = _mm256_shuffle_epi8(_mm256_unpacklo_epi64(o1, o3), bsw);
        const __m256i v3 = _mm256_shuffle_epi8(_mm256_unpackhi_epi64(o1, o3), bsw);

        uint8_t* dp = ls + dst_base + 16u * v;
        _mm_storeu_si128((__m128i*)(dp + 0),  _mm256_castsi256_si128(v0));
        _mm_storeu_si128((__m128i*)(dp + 16), _mm256_castsi256_si128(v1));
        _mm_storeu_si128((__m128i*)(dp + 32), _mm256_castsi256_si128(v2));
        _mm_storeu_si128((__m128i*)(dp + 48), _mm256_castsi256_si128(v3));
        if (!tail4) {
            _mm_storeu_si128((__m128i*)(dp + 64),  _mm256_extracti128_si256(v0, 1));
            _mm_storeu_si128((__m128i*)(dp + 80),  _mm256_extracti128_si256(v1, 1));
            _mm_storeu_si128((__m128i*)(dp + 96),  _mm256_extracti128_si256(v2, 1));
            _mm_storeu_si128((__m128i*)(dp + 112), _mm256_extracti128_si256(v3, 1));
        }
    }
    return 1;
}

/* Stable in-place compaction of four opaque 8-byte records at a time. Each
 * selector lists the retained pairs of 32-bit words in source order. The
 * destination never runs ahead of the loaded quad. Only the retained prefix
 * and the final aligned pair may change, even if the whole batch is culled. */
static void nc_compact(uint8_t* data, const uint8_t* keep, uint32_t ntri)
{
    static const uint8_t select[16][8] = {
        {0},         {0,1},           {2,3},           {0,1,2,3},
        {4,5},       {0,1,4,5},       {2,3,4,5},       {0,1,2,3,4,5},
        {6,7},       {0,1,6,7},       {2,3,6,7},       {0,1,2,3,6,7},
        {4,5,6,7},   {0,1,4,5,6,7},   {2,3,4,5,6,7},   {0,1,2,3,4,5,6,7}
    };
    const uint32_t end = (ntri + 3u) & ~3u;
    uint64_t tail[2];
    memcpy(tail, data + 8u * (end - 2u), sizeof tail);
    uint32_t pos = 0, mask = 0;
    for (uint32_t i = 0; i < end; i += 4) {
        mask = (keep[i >> 3] >> (i & 4u)) & 15u; /* padding bits are zero */
        const __m256i idx = _mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)select[mask]));
        const __m256i quad = _mm256_loadu_si256((const __m256i*)(data + 8u * i));
        const int n = __builtin_popcount(mask);
        const __m256i write = _mm256_cmpgt_epi64(_mm256_set1_epi64x(n), _mm256_setr_epi64x(0, 1, 2, 3));
        _mm256_maskstore_epi64((long long*)(data + 8u * pos), write, _mm256_permutevar8x32_epi32(quad, idx));
        pos += n;
    }
    /* The last physical lane stores even if rejected or padding. At an even
     * position it shifts the previous low half into the high half. That low
     * half came from the penultimate lane if rejected, otherwise from the
     * preceding completed pair (the penultimate lane filled its high half). */
    const uint32_t before = pos - (mask >> 3);
    memcpy(data + 8u * before, &tail[1], 8);
    if (!(before & 1u)) {
        if (mask & 4u) memcpy(&tail[0], data + 8u * (before - 2u), 8);
        memcpy(data + 8u * (before + 1u), &tail[0], 8);
    }
}
#pragma clang attribute pop

/* the loop's stores. 0 when its counters are not the shape this model knows (nothing written). */
static int nc_pack(spu_context* ctx, const uint8_t* keep, uint32_t ntri, int coverage, int direct_count)
{
    uint8_t* const ls = ctx->ls;
    const uint32_t list = ctx->gpr[3]._u32[0];
    const u128 R13 = ctx->gpr[13], R40 = ctx->gpr[40];
    const int32_t r40e = (int32_t)R40._u32[0];
    const uint32_t quads = (ntri + 3u) / 4u;
    if ((uint32_t)r40e != 0u - 32u * quads) return 0;
    const uint32_t P = quads + 2u;                                        /* passes: (quads) + 2 of fill */
    for (uint32_t j = 0; j < 4; j++)                                       /* the last pass's lane mask is the count's */
        if ((ctx->gpr[43]._u32[j] != 0) != (4u * ((ntri + 3u) / 4u - 1u) + j >= ntri)) return 0;
    if (direct_count >= 0) {
        nc_compact(ls + list, keep, ntri);
        for (int i = 0; i < 4; i++) {
            ctx->gpr[13]._u32[i] = R13._u32[i] + 8u * (uint32_t)direct_count;
            ctx->gpr[40]._u32[i] = R40._u32[i] + 32u * P;
        }
        return 1;
    }
    uint8_t Q[16], fill[2][4][8];
    for (int i = 0; i < 4; i++) { const uint32_t w = __builtin_bswap32(ctx->gpr[coverage ? 87 : 84]._u32[i]); memcpy(Q + 4 * i, &w, 4); }
    const int fr[4] = { 45, coverage ? 53 : 32, 37, coverage ? 32 : 57 };
    for (int f = 0; f < 4; f++) {
        uint8_t b[16];
        for (int i = 0; i < 4; i++) { const uint32_t w = __builtin_bswap32(ctx->gpr[fr[f]]._u32[i]); memcpy(b + 4 * i, &w, 4); }
        memcpy(fill[f >> 1][2 * (f & 1)], b, 8); memcpy(fill[f >> 1][2 * (f & 1) + 1], b + 8, 8);
    }
    uint32_t pos = R13._u32[0], kept = 0;
    uint64_t qlo, qhi, plo = 0, phi = 0;                                   /* the quadword carried; the last one stored */
    memcpy(&qlo, Q, 8); memcpy(&qhi, Q + 8, 8);
    uint32_t cur = 0xFFFFFFFFu;                                            /* where it was stored: only its last store there stays */
    uint8_t quad[3][32];                                                   /* pass p loads quad p, stores quad p - 2's lanes */
    for (uint32_t p = 0; p < P; p++) {
        if (p + 2u < P) {
            const uint32_t a = (list + 32u * p) & SPU_LS_MASK;
            if (a + 32u <= SPU_LS_SIZE) memcpy(quad[p % 3u], ls + a, 32);
            else for (uint32_t i = 0; i < 32u; i++) quad[p % 3u][i] = ls[(a + i) & SPU_LS_MASK];
        }
        for (uint32_t j = 0; j < 4; j++) {
            uint64_t d;
            uint32_t kk = 0;
            if (p < 2) memcpy(&d, fill[p][j], 8);
            else {
                const uint32_t t = 4u * (p - 2u) + j;
                memcpy(&d, quad[(p - 2u) % 3u] + 8u * j, 8);
                kk = t < ntri ? (keep[t >> 3] >> (t & 7)) & 1u : 0u;
            }
            if (pos & 8u) qhi = d;
            else { qhi = qlo; qlo = d; }
            const uint32_t addr = (list + pos) & SPU_LS_MASK & ~15u;     /* stqx: the quadword at the list + the position */
            if (addr != cur) {
                if (cur != 0xFFFFFFFFu) { memcpy(ls + cur, &plo, 8); memcpy(ls + cur + 8, &phi, 8); }
                cur = addr;
            }
            plo = qlo; phi = qhi;
            if (kk) { pos += 8u; kept++; }
        }
    }
    if (cur != 0xFFFFFFFFu) { memcpy(ls + cur, &plo, 8); memcpy(ls + cur + 8, &phi, 8); }
    for (int i = 0; i < 4; i++) { ctx->gpr[13]._u32[i] = R13._u32[i] + 8u * kept; ctx->gpr[40]._u32[i] = R40._u32[i] + 32u * P; }
    return 1;
}

/* What a car-body kernel does when an SPU interrupt is pending (enabled and an event
 * raised) at its entry. Measured (GT5P_NATIVE_IRQ_STATS=1, car list): the pending event is
 * always a stall-and-notify (0x2) that the runtime holds for SPU_SN_DEFER drain hops (GT5
 * default 4), so the lifted code takes it at its own fourth hop, a few loop iterations
 * into the work; with the plain check the 0xF970 kernel ran for under 1% of its calls.
 *
 *  - default: decline; the lifted code runs and takes the interrupt at its fourth hop.
 *  - GT5P_NATIVE_IRQ_SERVICE=1 (experimental, off): leave through hops at the kernel's own
 *    entry (ctx->pc = entry, return -1: a branch to itself through the trampoline), up to
 *    8, while the runtime holds the interrupt; its normal path delivers it there (handler,
 *    register save, SRR0 = the entry). Run natively once re-entered with nothing pending.
 *    NOT the original timing: the hops consume the hold without the guest work that
 *    normally runs during it, so that work moves from before the handler to after it.
 *    Opt-in; handler/kernel commutation is not established.
 *  - GT5P_NATIVE_IRQ_DEFER=1 (experimental, off): run anyway and let the interrupt be taken
 *    at the next hop after the kernel (the handler moves after all of its work). Not
 *    established either.
 *
 * GT5P_NATIVE_IRQ_STATS=1: every ~10 s, service requests and hops, re-entries by outcome
 * (clear after an observed take on this thread, clear without one, a new event pending,
 * never delivered), deferrals, and the pending event bits ([native-irq]). The take count is
 * per host thread; it does not identify the context or the event. */
static int g_nc_irq_mode = -1, g_nc_irq_stats;        /* 0 decline, 1 service, 2 defer */
static NC_TLS const spu_context* t_svc_ctx;
static NC_TLS uint32_t t_svc_pc;
static NC_TLS unsigned t_svc_takes, t_svc_tries;
static volatile long long s_irq_n[8];      /* see nc_irq_note's report */
static volatile long long s_irq_bits[4];   /* pending events at a kernel entry: tag update only, stall notify, other, mixed */
static __attribute__((noinline)) void nc_irq_init(void)
{
    const char* sv = getenv("GT5P_NATIVE_IRQ_SERVICE");
    const char* df = getenv("GT5P_NATIVE_IRQ_DEFER");
    const char* st = getenv("GT5P_NATIVE_IRQ_STATS");
    g_nc_irq_stats = st && st[0] == '1';
    g_nc_irq_mode = (sv && sv[0] == '1') ? 1 : (df && df[0] == '1') ? 2 : 0;
}
static void nc_irq_note(int i)
{
    if (!g_nc_irq_stats) return;
    __atomic_fetch_add(&s_irq_n[i], 1, __ATOMIC_RELAXED);
    static volatile unsigned long long last;
    const unsigned long long now = __rdtsc() >> 32, was = last;
    if (!was) { __atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (now - was < 6 || !__atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    long long v[8], b[4];
    for (int k = 0; k < 8; k++) v[k] = __atomic_exchange_n(&s_irq_n[k], 0, __ATOMIC_RELAXED);
    for (int k = 0; k < 4; k++) b[k] = __atomic_exchange_n(&s_irq_bits[k], 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[native-irq] %lld service requests (+%lld further hops while the runtime held the interrupt); "
            "re-entered: %lld clear after a take on this thread (native), %lld clear without one (native), "
            "%lld delivered with a new event pending (declined), %lld not delivered after 8 hops (declined); %lld deferred; "
            "pending at entry: %lld tag update only, %lld stall-notify only, %lld other, %lld mixed%c",
            v[0], v[5], v[1], v[6], v[4], v[2], v[3], b[0], b[1], b[2], b[3], 10);
}
/* 0: run the kernel; 1: decline (the lifted code runs); -1: leave through a hop at entry. */
static inline int nc_irq_gate(spu_context* ctx, uint32_t entry)
{
    const int pending = ctx->int_enable && (ctx->event_status & ctx->event_mask);
    if (__builtin_expect(t_svc_ctx == ctx, 0) && t_svc_pc == entry) {     /* the re-entry after a service hop */
        const int delivered = g_spu_irq_takes != t_svc_takes;
        if (!pending) { t_svc_ctx = NULL; nc_irq_note(delivered ? 1 : 6); return 0; }
        /* Not delivered yet: the runtime holds a stall-notify interrupt for a few drain
         * hops (SPU_SN_DEFER, GT5 default 4); each hop here counts one down, as the lifted
         * code's own hops would. Ask again, up to 8 hops, so it is delivered before any
         * of the kernel's work; if it never is, run the lifted code. */
        if (!delivered && ++t_svc_tries < 8) { ctx->pc = entry; nc_irq_note(5); return -1; }
        t_svc_ctx = NULL;
        nc_irq_note(delivered ? 4 : 2);
        return 1;
    }
    if (!pending) return 0;
    if (__builtin_expect(g_nc_irq_mode < 0, 0)) nc_irq_init();
    if (g_nc_irq_stats) {
        const uint32_t ev = ctx->event_status & ctx->event_mask;   /* bit 0x1 tag update, 0x2 stall-notify */
        __atomic_fetch_add(&s_irq_bits[ev == 0x1u ? 0 : ev == 0x2u ? 1 : (ev & 0x3u) == 0 ? 2 : 3], 1, __ATOMIC_RELAXED);
    }
    if (g_nc_irq_mode == 1) {
        t_svc_ctx = ctx; t_svc_pc = entry; t_svc_takes = g_spu_irq_takes; t_svc_tries = 0;
        ctx->pc = entry;
        nc_irq_note(0);
        return -1;
    }
    if (g_nc_irq_mode == 2) { nc_irq_note(3); return 0; }
    return 1;
}
#define NC_IRQ_GATE(ctx, entry) do { const int _g = nc_irq_gate((ctx), (entry)); if (_g) return _g < 0 ? -1 : 0; } while (0)

/* The jump hook at 0xAF88: 1 = the loop is done (r13, r40 and the list written), go on at 0xB4E0;
 * 0 = nothing changed, the lifted loop runs. */
static int nc_try_cull(spu_context* ctx, int fused, int coverage, const nc_projection* projection)
{
    static NC_TLS uint8_t keep[0x8000 / 8 + 8];
    int on = g_nc_on;
    if (__builtin_expect(on < 0, 0)) on = nc_init();
    if (!on) return 0;
    NC_IRQ_GATE(ctx, coverage ? 0xB210u : 0xAF88u);
    if (t_nc_ctx != ctx || (!coverage && (t_nc_pat == 1u || t_nc_pat == 5u))) return 0;
    if (coverage && t_nc_pat != 5u) return 0; /* captured/verified table pattern */
    const uint8_t* ls = ctx->ls;
    const uint32_t table = ctx->gpr[28]._u32[0];
    if (coverage && ((table & 15u) || table > SPU_LS_SIZE - 512u)) return 0;
    const uint32_t line = ctx->gpr[4]._u32[0] & SPU_LS_MASK & ~15u;
    const uint32_t ntri = nc_be32(ls, line), nvert = nc_be32(ls, line + 4);
    if (!ntri || ntri > 0x8000u || !nvert || nvert > 4096u) return 0;
    const uint32_t list = ctx->gpr[3]._u32[0], scratch = ctx->gpr[8]._u32[0];
    if (coverage || projection) {
        const uint32_t list_end = list + 8u * ((ntri + 7u) & ~7u);
        const uint32_t scratch_end = scratch + 16u * ((nvert + 3u) & ~3u);
        /* Deciding first is valid only when packing cannot overwrite its
         * vertex or coverage inputs. Unusual aliases stay lifted. */
        if (list_end < list || scratch_end < scratch ||
            (coverage && list < table + 512u && table < list_end) ||
            (list < scratch_end && scratch < list_end)) return 0;
        if (projection) {
            /* The glue between projection and cull writes the stack frame.
             * Exclude wrapped frames and any clobber of the cached lines. */
            const uint32_t sp = ctx->gpr[1]._u32[0] & SPU_LS_MASK & ~15u;
            if (projection->base != scratch || projection->count != ((nvert + 3u) & ~3u) ||
                sp > SPU_LS_SIZE - 0x160u || (sp < scratch_end && scratch < sp + 0x160u) ||
                (list & 15u) || ctx->gpr[13]._u32[0]) return 0;
        }
    }
    nc_consts k;
    uint32_t u;
    u = ctx->gpr[5]._u32[0]; memcpy(&k.bias, &u, 4); u = ctx->gpr[6]._u32[0]; memcpy(&k.k1, &u, 4);
    u = ctx->gpr[34]._u32[0]; memcpy(&k.k2, &u, 4); u = ctx->gpr[55]._u32[0]; memcpy(&k.xlim, &u, 4);
    u = ctx->gpr[14]._u32[0]; memcpy(&k.ylim, &u, 4);
    k.flip = ctx->gpr[36]._u32[0]; k.two_sided = ctx->gpr[10]._u32[0] == 16u;
    k.cover_mask = ctx->gpr[58]._u32[0]; k.near_off = ctx->gpr[50]._u32[0];
    if (coverage) {
        const unsigned constants[] = {5, 6, 34, 55, 14};
        for (unsigned i = 0; i < sizeof constants / sizeof *constants; i++)
            if ((ctx->gpr[constants[i]]._u32[0] & 0x7F800000u) == 0x7F800000u) return 0;
    }
    const int kn = nc_decide(ls, list, scratch, ntri, nvert, &k, keep, fused,
                             coverage ? ls + table : NULL, projection ? projection->lines : NULL);
    if (kn < 0) return 0;
    return nc_pack(ctx, keep, ntri, coverage, projection ? kn : -1);
}
int gt5p_cull_af88(spu_context* ctx, int fused) { return nc_try_cull(ctx, fused, 0, NULL); }
#ifdef NC_TABLE_TEST
static unsigned s_nc_table_hits;
#endif
static int nc_table_cull(spu_context* ctx, int fused, const nc_projection* projection)
{
    static int mode = -1;
    int enabled = __atomic_load_n(&mode, __ATOMIC_ACQUIRE);
    if (enabled < 0) {
        const char* e = getenv("GT5P_NATIVE_CULL_TABLE"); enabled = !(e && *e == '0');
        __atomic_store_n(&mode, enabled, __ATOMIC_RELEASE);
    }
#ifdef NC_TABLE_FORCE_OFF
    enabled = 0;
#endif
    const int taken = enabled ? nc_try_cull(ctx, fused, 1, projection) : 0;
#ifdef NC_TABLE_TEST
    s_nc_table_hits += taken != 0;
#endif
    return taken;
}
int gt5p_cull_b210(spu_context* ctx, int fused) { return nc_table_cull(ctx, fused, NULL); }

static int g_nv_on = -1;
static __attribute__((noinline)) int nv_init(void)
{
    const char* e = getenv("GT5P_NATIVE_VTX");
    int on = !(e && e[0] == '0');
    if (on && !nc_cpu_ok()) on = 0;
#if defined(NC_FORCE_OFF) || defined(NC_VTX_FORCE_OFF)
    on = 0;
#endif
    g_nv_on = on;
    return on;
}

/* irq_ok: the caller keeps the next interrupt point itself (the car batch leaves through
 * the trampoline at 0xAF14's computed branch, the first drain hop after this code in the
 * lifted flow), so a pending interrupt need not stop the transform. */
static int nc_ad30_run(spu_context* ctx, int fused, int irq_ok, nc_projection* projection)
{
    int on = g_nv_on;
    if (__builtin_expect(on < 0, 0)) on = nv_init();
    if (!on) return 0;
    if (!irq_ok) NC_IRQ_GATE(ctx, 0xAD30u);

    const int32_t neg_bytes = (int32_t)ctx->gpr[33]._u32[0];
    if (neg_bytes >= 0 || (neg_bytes & 63) != 0) return 0;
    const uint32_t bytes = 0u - (uint32_t)neg_bytes;
    const uint32_t nv4 = bytes >> 4;
    if (nv4 == 0 || nv4 > 4096u) return 0;

    const uint32_t src_base = (ctx->gpr[10]._u32[0] + (uint32_t)neg_bytes) & SPU_LS_MASK;
    const uint32_t dst_base = (ctx->gpr[30]._u32[0] + (uint32_t)neg_bytes) & SPU_LS_MASK;
    if ((src_base & 15u) || (dst_base & 15u)) return 0;
    if (src_base + bytes > SPU_LS_SIZE || dst_base + bytes > SPU_LS_SIZE) return 0;
    /* Reject overlapping src/dst or non-standard step pointers. */
    if (src_base < dst_base + bytes && dst_base < src_base + bytes) return 0;
    if (ctx->gpr[36]._u32[0] != ctx->gpr[10]._u32[0] + 16u ||
        ctx->gpr[38]._u32[0] != ctx->gpr[10]._u32[0] + 32u ||
        ctx->gpr[40]._u32[0] != ctx->gpr[10]._u32[0] + 48u ||
        ctx->gpr[42]._u32[0] != ctx->gpr[30]._u32[0] + 16u ||
        ctx->gpr[44]._u32[0] != ctx->gpr[30]._u32[0] + 32u ||
        ctx->gpr[46]._u32[0] != ctx->gpr[30]._u32[0] + 48u) return 0;

    if (projection) {
        projection->base = dst_base;
        projection->count = nv4;
        projection->lines = nc_lines(nv4);
        if (!projection->lines) return 0;
    }
    if (!nc_vtx_transform(ctx->ls, src_base, dst_base, nv4, ctx, fused,
                          projection ? projection->lines : NULL)) return 0;

    /* Exact epilogue of 0xAD30 before 0xAEB4. */
    const u128 r3 = ctx->gpr[3], r5_in = ctx->gpr[5], r6_in = ctx->gpr[6], r7_in = ctx->gpr[7], r11 = ctx->gpr[11];
    const u128 r12 = spu_ila(0x10203);
    const u128 r50 = spu_fsmbi(0x0);
    const u128 r15_a = spu_ila(0xAF88);
    const u128 r35 = spu_fsmbi(0xBF80);
    const u128 r20_a = spu_ila(0xB210);
    const u128 r25_a = spu_ls_read128(ctx, r5_in._u32[0] + 0x0);
    const u128 r5 = spu_ilhu(0x3D00);
    const u128 r26_a = spu_ls_read128(ctx, 0x110F0);
    const u128 r13 = spu_il(0);
    const u128 r27_a = spu_ls_read128(ctx, r7_in._u32[0] + 0x0);
    const u128 r56 = spu_selb(r15_a, r20_a, r6_in);
    const u128 r15 = spu_fsmbi(0xBBBB);
    const u128 r28_a = spu_cgti(r7_in, 0);
    const u128 r7 = spu_ls_read128(ctx, 0x113A0);
    const u128 r29_a = spu_shli(r11, 3);
    const u128 r6 = spu_ilhu(0x3400);
    const u128 r51 = spu_shufb(r25_a, r25_a, r50);
    const u128 r31_a = spu_sfi(r11, 4);
    const u128 r10_a = spu_shlqbyi(r25_a, 1);
    const u128 r20 = spu_il(1);
    const u128 r26_b = spu_shufb(r25_a, r25_a, r26_a);
    const u128 r27_b = spu_and(r27_a, r28_a);
    const u128 r37 = spu_ls_read128(ctx, r3._u32[0] + 0x0);
    const u128 r28_b = spu_ai(r29_a, 31);
    const u128 r25 = spu_ls_read128(ctx, 0x11070);
    const u128 r29_b = spu_cgtbi(r10_a, 0);
    const u128 r10_b = spu_shufb(r27_b, r27_b, r50);
    const u128 r40 = spu_csflt(r26_b, 155);
    const u128 r26 = spu_ls_read128(ctx, 0x11650);
    const u128 r27 = spu_il(7);
    const u128 r52 = spu_shlqbyi(r29_b, 1);
    const u128 r41 = spu_andi(r28_b, -32);
    const u128 r36 = spu_shufb(r29_b, r29_b, r50);
    const u128 r28 = spu_ila(0x10D40);
    const u128 r49 = spu_ls_read128(ctx, r3._u32[0] + 0x0);
    const u128 r10_c = spu_cgtbi(r10_b, 0);
    const u128 r29 = spu_ls_read128(ctx, 0x11060);
    const u128 r33_a = spu_andi(r31_a, 3);
    const u128 r31 = spu_rotqbyi(r25, 2);
    const u128 r10 = spu_andi(r10_c, 16);
    const u128 r32 = spu_rotqbyi(r13, 0);
    const u128 r39 = spu_shl(r20, r33_a);
    const u128 r33 = spu_fsmbi(0xFFFF);
    const u128 r53 = spu_ila(0xB5D8);

    ctx->gpr[5] = r5; ctx->gpr[6] = r6; ctx->gpr[7] = r7; ctx->gpr[10] = r10;
    ctx->gpr[12] = r12; ctx->gpr[13] = r13; ctx->gpr[15] = r15; ctx->gpr[20] = r20;
    ctx->gpr[25] = r25; ctx->gpr[26] = r26; ctx->gpr[27] = r27; ctx->gpr[28] = r28;
    ctx->gpr[29] = r29; ctx->gpr[31] = r31; ctx->gpr[32] = r32; ctx->gpr[33] = r33;
    ctx->gpr[35] = r35; ctx->gpr[36] = r36; ctx->gpr[37] = r37; ctx->gpr[39] = r39;
    ctx->gpr[40] = r40; ctx->gpr[41] = r41; ctx->gpr[49] = r49; ctx->gpr[50] = r50;
    ctx->gpr[51] = r51; ctx->gpr[52] = r52; ctx->gpr[53] = r53; ctx->gpr[56] = r56;
    return 1;
}
int gt5p_cull_ad30(spu_context* ctx, int fused) { return nc_ad30_run(ctx, fused, 0, NULL); }

static int g_nf970_on = -1;
static __attribute__((noinline)) int nf970_init(void)
{
    const char* e = getenv("GT5P_NATIVE_F970");
    int on = !(e && e[0] == '0');
    if (on && !nc_cpu_ok()) on = 0;
#if defined(NC_FORCE_OFF) || defined(NC_F970_FORCE_OFF)
    on = 0;
#endif
    g_nf970_on = on;
    return on;
}

/* GT5P_NATIVE_F970_STATS=1: every ~10 s, calls of the 0xF970 hook and why the lifted
 * loop ran instead ([native-f970]). Off by default. */
static int g_nf970_stats = -1;
static volatile long long s_nf970_n[11];
static void nf970_note(int i)
{
    if (g_nf970_stats < 0) { const char* e = getenv("GT5P_NATIVE_F970_STATS"); g_nf970_stats = e && e[0] == '1'; }
    if (!g_nf970_stats) return;
    __atomic_fetch_add(&s_nf970_n[i], 1, __ATOMIC_RELAXED);
    static volatile unsigned long long last;
    const unsigned long long now = __rdtsc() >> 32, was = last;
    if (!was) { __atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (now - was < 6 || !__atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    long long v[11];
    for (int k = 0; k < 11; k++) v[k] = __atomic_exchange_n(&s_nf970_n[k], 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[native-f970] %lld native (+%lld with an interrupt deferred); lifted: %lld interrupt pending, %lld byte count shape, %lld vertex count "
            "(0 or over 2048), %lld alignment, %lld bounds, %lld overlap (%lld of them in place), %lld step registers, %lld kernel\n",
            v[0], v[9], v[1], v[2], v[3], v[4], v[5], v[6], v[10], v[7], v[8]);
}

int gt5p_cull_f970(spu_context* ctx, int fused)
{
    int on = g_nf970_on;
    if (__builtin_expect(on < 0, 0)) on = nf970_init();
    if (!on) return 0;
    { const int g = nc_irq_gate(ctx, 0xF970u); if (g) { if (g > 0) nf970_note(1); return g < 0 ? -1 : 0; } }
    const int irq_pending = ctx->int_enable && (ctx->event_status & ctx->event_mask);

    const int32_t neg_bytes = (int32_t)ctx->gpr[31]._u32[0];
    if (neg_bytes >= 0 || neg_bytes <= -32768 || ((-neg_bytes) & 63) != 0) { nf970_note(2); return 0; }
    const uint32_t bytes = (uint32_t)(-neg_bytes);
    const uint32_t nv4 = bytes >> 4;
    if (nv4 == 0 || nv4 > 2048u) { nf970_note(3); return 0; }

    const uint32_t src_base = (ctx->gpr[8]._u32[0] + (uint32_t)neg_bytes) & SPU_LS_MASK;
    const uint32_t dst_base = (ctx->gpr[41]._u32[0] + (uint32_t)neg_bytes) & SPU_LS_MASK;
    if ((src_base & 15u) || (dst_base & 15u)) { nf970_note(4); return 0; }
    if (src_base + bytes > SPU_LS_SIZE || dst_base + bytes > SPU_LS_SIZE) { nf970_note(5); return 0; }
    if (src_base < dst_base + bytes && dst_base < src_base + bytes) { if (src_base == dst_base) nf970_note(10); nf970_note(6); return 0; }
    if (ctx->gpr[53]._u32[0] != ctx->gpr[8]._u32[0] + 16u ||
        ctx->gpr[54]._u32[0] != ctx->gpr[8]._u32[0] + 32u ||
        ctx->gpr[55]._u32[0] != ctx->gpr[8]._u32[0] + 48u ||
        ctx->gpr[43]._u32[0] != ctx->gpr[41]._u32[0] + 16u ||
        ctx->gpr[49]._u32[0] != ctx->gpr[41]._u32[0] + 32u ||
        ctx->gpr[51]._u32[0] != ctx->gpr[41]._u32[0] + 48u ||
        ctx->gpr[16]._u32[0] != 0u) { nf970_note(7); return 0; }

    if (!nc_f970_transform(ctx->ls, src_base, dst_base, nv4, ctx, fused)) { nf970_note(8); return 0; }
    nf970_note(irq_pending ? 9 : 0);

    /* Exact epilogue of 0xF970 before 0xFA78. */
    const u128 r7 = ctx->gpr[7], r9_in = ctx->gpr[9], r12_in = ctx->gpr[12];
    const u128 r24_in = ctx->gpr[24], r26 = ctx->gpr[26];
    const u128 r2_a = spu_il(1);
    const u128 r21 = spu_mpyi(r26, -16);
    const u128 r22 = spu_ls_read128(ctx, r7._u32[0] + 0x0);
    const u128 r13_a = spu_shl(r2_a, r24_in);
    const u128 r23 = spu_ls_read128(ctx, r7._u32[0] + 0x0);
    const u128 r8 = spu_il(0);
    const u128 r24 = spu_ls_read128(ctx, r7._u32[0] + 0x0);
    const u128 r16_a = spu_shl(r2_a, r12_in);
    const u128 r6 = spu_ls_read128(ctx, r7._u32[0] + 0x0);
    const u128 r2 = spu_il(1);
    const u128 r25 = spu_ai(r13_a, -1);
    const u128 r27 = spu_ilhu(0x7F00);
    const u128 r12 = spu_rotqbyi(r12_in, 0);
    const u128 r28 = spu_ilhu(0xFF00);
    const u128 r13 = spu_rotqbyi(r9_in, 0);
    const u128 r16 = spu_ai(r16_a, -1);
    const u128 r9 = spu_fsm(r25);

    ctx->gpr[2] = r2; ctx->gpr[6] = r6; ctx->gpr[8] = r8; ctx->gpr[9] = r9;
    ctx->gpr[12] = r12; ctx->gpr[13] = r13; ctx->gpr[16] = r16; ctx->gpr[21] = r21;
    ctx->gpr[22] = r22; ctx->gpr[23] = r23; ctx->gpr[24] = r24; ctx->gpr[25] = r25;
    ctx->gpr[27] = r27; ctx->gpr[28] = r28;
    return 1;
}

/* Native triangle-strip index decompressor for b0196FF40 / 2.11 b017BD780
 * 0xA3C0 -> 0xA408 (RET hook). Unpacks nibble-coded strip control bytes at r4
 * and big-endian 16-bit vertex indices at r3 into 16-byte-aligned output at r5
 * directly in big-endian LS byte order using SSSE3 palignr + pshufb (no bswaps).
 * Rollback: GT5P_NATIVE_A3C0=0. */
static __attribute__((target("sse4.1"))) void nc_a3c0_run(
    uint8_t* ls, uint32_t src, uint32_t ctrl, uint32_t dst, uint32_t nblocks)
{
    static const uint8_t adv[16] = {
        4, 4, 8, 8, 4, 4, 8, 8, 8, 8, 12, 12, 8, 8, 12, 12
    };
    static const uint8_t lut[16][16] = {
        {0x00, 0x01, 0x04, 0x05, 0x08, 0x09, 0x00, 0x01, 0x00, 0x01, 0x08, 0x09, 0x0A, 0x0B, 0x00, 0x01},
        {0x00, 0x01, 0x04, 0x05, 0x08, 0x09, 0x00, 0x01, 0x08, 0x09, 0x04, 0x05, 0x0A, 0x0B, 0x08, 0x09},
        {0x00, 0x01, 0x04, 0x05, 0x08, 0x09, 0x00, 0x01, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x0A, 0x0B},
        {0x00, 0x01, 0x04, 0x05, 0x08, 0x09, 0x00, 0x01, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x0A, 0x0B},
        {0x04, 0x05, 0x02, 0x03, 0x08, 0x09, 0x04, 0x05, 0x04, 0x05, 0x08, 0x09, 0x0A, 0x0B, 0x04, 0x05},
        {0x04, 0x05, 0x02, 0x03, 0x08, 0x09, 0x04, 0x05, 0x08, 0x09, 0x02, 0x03, 0x0A, 0x0B, 0x08, 0x09},
        {0x04, 0x05, 0x02, 0x03, 0x08, 0x09, 0x04, 0x05, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x0A, 0x0B},
        {0x04, 0x05, 0x02, 0x03, 0x08, 0x09, 0x04, 0x05, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x0A, 0x0B},
        {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00, 0x01, 0x00, 0x01, 0x04, 0x05, 0x06, 0x07, 0x00, 0x01},
        {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00, 0x01, 0x04, 0x05, 0x02, 0x03, 0x06, 0x07, 0x04, 0x05},
        {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00, 0x01, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x06, 0x07},
        {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00, 0x01, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x06, 0x07},
        {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00, 0x01, 0x00, 0x01, 0x04, 0x05, 0x06, 0x07, 0x00, 0x01},
        {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00, 0x01, 0x04, 0x05, 0x02, 0x03, 0x06, 0x07, 0x04, 0x05},
        {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00, 0x01, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x06, 0x07},
        {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00, 0x01, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x06, 0x07}
    };
    __m128i prev = _mm_setzero_si128();
    const uint8_t* cp = ls + ctrl;
    uint8_t* dp = ls + dst;
    for (uint32_t k = 0; k < nblocks; k++) {
        const uint8_t b = cp[k];
        const unsigned hi = b >> 4;
        const unsigned lo = b & 15u;

        __m128i cur0 = _mm_loadu_si128((const __m128i*)(ls + src));
        __m128i win0 = (hi < 8u) ? _mm_alignr_epi8(cur0, prev, 8) : cur0;
        __m128i out0 = _mm_shuffle_epi8(win0, _mm_loadu_si128((const __m128i*)lut[hi]));
        src += adv[hi];

        __m128i cur1 = _mm_loadu_si128((const __m128i*)(ls + src));
        __m128i win1 = (lo < 8u) ? _mm_alignr_epi8(cur1, out0, 8) : cur1;
        __m128i out1 = _mm_shuffle_epi8(win1, _mm_loadu_si128((const __m128i*)lut[lo]));
        src += adv[lo];

        _mm_store_si128((__m128i*)(dp + 0), out0);
        _mm_store_si128((__m128i*)(dp + 16), out1);
        dp += 32;
        prev = out1;
    }
}

static int g_na3c0_on = -1;
static __attribute__((noinline)) int na3c0_init(void)
{
    const char* e = getenv("GT5P_NATIVE_A3C0");
    int on = !(e && e[0] == '0');
#if defined(NC_FORCE_OFF) || defined(NC_A3C0_FORCE_OFF)
    on = 0;
#endif
    g_na3c0_on = on;
    return on;
}

int gt5p_cull_a3c0(spu_context* ctx, int fused)
{
    (void)fused;
    int on = g_na3c0_on;
    if (__builtin_expect(on < 0, 0)) on = na3c0_init();
    if (!on) return 0;
    NC_IRQ_GATE(ctx, 0xA3C0u);

    const int32_t r6_in = (int32_t)ctx->gpr[6]._u32[0];
    if (r6_in <= 0 || r6_in > 32768) return 0;
    const uint32_t nblocks = (uint32_t)((r6_in + 3) >> 2);
    if (nblocks == 0) return 0;

    const uint32_t src = ctx->gpr[3]._u32[0] & SPU_LS_MASK;
    const uint32_t ctrl = ctx->gpr[4]._u32[0] & SPU_LS_MASK;
    const uint32_t dst = ctx->gpr[5]._u32[0] & 0x3FFF0u;
    const uint32_t src_max = nblocks * 24u + 16u;
    const uint32_t dst_bytes = nblocks * 32u;
    if (src + src_max > SPU_LS_SIZE || dst + dst_bytes > SPU_LS_SIZE || ctrl + nblocks > SPU_LS_SIZE)
        return 0;
    if (dst < src + src_max && src < dst + dst_bytes) return 0;
    if (dst < ctrl + nblocks && ctrl < dst + dst_bytes) return 0;
    if ((ctx->ls[ctrl] >> 4) < 8u) return 0;

    nc_a3c0_run(ctx->ls, src, ctrl, dst, nblocks);
    return 1;
}

/* Native RSX CMP (10_11_11) normal/tangent vertex packer for b0196FF40 /
 * 2.11 b017BD780 0xC440 -> 0xC4C0 -> 0xC5A0 -> 0xC5E0 (RET hook).
 * Replaces the 60-register multi-pass unaligned read-modify-write loop with a
 * single pass per vertex. Rollback: GT5P_NATIVE_C440=0. */
static __attribute__((target("sse4.1"))) void nc_c440_sse(
    uint8_t* ls, uint32_t src, uint32_t dst, uint32_t stride,
    uint32_t idx_ptr, uint32_t count, u128 scale, u128 bias)
{
    const __m128i bswap = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const uint8_t* ip = ls + idx_ptr;
    uint8_t* dp = ls + dst;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t off = ((uint32_t)ip[0] << 8) | ip[1];
        ip += 2;
        u128 v;
        _mm_storeu_si128((__m128i*)v._u32,
            _mm_shuffle_epi8(_mm_load_si128((const __m128i*)(ls + ((src + off) & 0x3FFF0u))), bswap));
        u128 f = spu_fma(v, scale, bias);
        u128 s = spu_cflts(f, 142);
        uint32_t packed = (s._u32[2] & 0xFFC00000u)
                        | ((s._u32[1] >> 10) & 0x003FF800u)
                        | (s._u32[0] >> 21);
        uint32_t be = __builtin_bswap32(packed);
        memcpy(dp, &be, 4);
        dp += stride;
    }
}

static __attribute__((target("sse4.1,fma"))) void nc_c440_fma(
    uint8_t* ls, uint32_t src, uint32_t dst, uint32_t stride,
    uint32_t idx_ptr, uint32_t count, u128 scale, u128 bias)
{
    const __m128i bswap = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const __m128 vscale = _mm_loadu_ps(scale._f32);
    const __m128 vbias  = _mm_loadu_ps(bias._f32);
    const uint8_t* ip = ls + idx_ptr;
    uint8_t* dp = ls + dst;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t off = ((uint32_t)ip[0] << 8) | ip[1];
        ip += 2;
        __m128 v = _mm_castsi128_ps(_mm_shuffle_epi8(
            _mm_load_si128((const __m128i*)(ls + ((src + off) & 0x3FFF0u))), bswap));
        u128 f;
        _mm_storeu_ps(f._f32, _mm_fmadd_ps(v, vscale, vbias));
        u128 s = spu_cflts(f, 142);
        uint32_t packed = (s._u32[2] & 0xFFC00000u)
                        | ((s._u32[1] >> 10) & 0x003FF800u)
                        | (s._u32[0] >> 21);
        uint32_t be = __builtin_bswap32(packed);
        memcpy(dp, &be, 4);
        dp += stride;
    }
}

static __attribute__((target("sse4.1,fma"))) u128 nc_fma_one(u128 a, u128 b, u128 c)
{
    u128 r;
    _mm_storeu_ps(r._f32, _mm_fmadd_ps(_mm_loadu_ps(a._f32), _mm_loadu_ps(b._f32), _mm_loadu_ps(c._f32)));
    return r;
}

static int g_nc440_on = -1;
static __attribute__((noinline)) int nc440_init(void)
{
    const char* e = getenv("GT5P_NATIVE_C440");
    int on = !(e && e[0] == '0');
#if defined(NC_FORCE_OFF) || defined(NC_C440_FORCE_OFF)
    on = 0;
#endif
    g_nc440_on = on;
    return on;
}

int gt5p_cull_c440(spu_context* ctx, int fused)
{
    int on = g_nc440_on;
    if (__builtin_expect(on < 0, 0)) on = nc440_init();
    if (!on) return 0;
    NC_IRQ_GATE(ctx, 0xC440u);

    const uint32_t count = ctx->gpr[8]._u32[0];
    if (count == 0u) return 1;
    if (count > 16384u) return 0;

    const uint32_t src = ctx->gpr[3]._u32[0] & SPU_LS_MASK;
    const uint32_t dst = ctx->gpr[4]._u32[0] & SPU_LS_MASK;
    const uint32_t stride = ctx->gpr[5]._u32[0];
    const uint32_t idx_ptr = ctx->gpr[7]._u32[0] & SPU_LS_MASK;
    if (stride == 0u || stride > 256u || (stride & 3u) != 0u || (dst & 3u) != 0u || (idx_ptr & 15u) != 0u) return 0;

    const uint64_t dst_end = (uint64_t)dst + (uint64_t)(count - 1u) * stride + 4u;
    const uint64_t idx_end = (uint64_t)idx_ptr + (uint64_t)count * 2u;
    if (dst_end > SPU_LS_SIZE || idx_end > SPU_LS_SIZE) return 0;
    if (dst < idx_end && idx_ptr < dst_end) return 0;

    uint32_t or_bits = 0u, max_off = 0u;
    const uint8_t* ip = ctx->ls + idx_ptr;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t off = ((uint32_t)ip[2*i] << 8) | ip[2*i + 1];
        or_bits |= off;
        if (off > max_off) max_off = off;
    }
    if ((or_bits & 0x8003u) != 0u) return 0;
    const uint64_t src_end = (uint64_t)(src & 0x3FFF0u) + max_off + 16u;
    if (src_end > SPU_LS_SIZE) return 0;
    if (dst < src_end && (src & 0x3FFF0u) < dst_end) return 0;

    u128 c_bc0, c_bd0;
    c_bc0._u32[0] = 0x3F7FE000u; c_bc0._u32[1] = 0x3F7FE000u;
    c_bc0._u32[2] = 0x3F7FC000u; c_bc0._u32[3] = 0u;
    c_bd0._u32[0] = 0xBA000000u; c_bd0._u32[1] = 0xBA000000u;
    c_bd0._u32[2] = 0xBA800000u; c_bd0._u32[3] = 0u;

    const u128 scale = spu_fm(c_bc0, ctx->gpr[9]);
    const u128 bias  = fused ? nc_fma_one(ctx->gpr[10], c_bc0, c_bd0)
                             : spu_fma(ctx->gpr[10], c_bc0, c_bd0);

    if (fused)
        nc_c440_fma(ctx->ls, src, dst, stride, idx_ptr, count, scale, bias);
    else
        nc_c440_sse(ctx->ls, src, dst, stride, idx_ptr, count, scale, bias);
    return 1;
}

/* ==== Car geometry batch: 0xAD30 -> 0xB4E0 as one host call (GT5P_CAR_BATCH) ====
 *
 * The batch boundary. Body b0196FF40 (01.04 only; image chosen by name and its lifted
 * entry table, which lift_spu_jobs.py builds from that body's bytes) culls one batch of
 * a car's triangles per call of its function at 0xAB00:
 *   0xAB00          prologue: batch header (r4 line: triangle and vertex counts), the
 *                   view/projection rows (r5), the batch's flags (r6), constants at LS
 *                   0x110F0/0x11520/0x11380/0x11580/0x112F0; stays lifted (it runs once
 *                   a batch, and the 0xAB00 hook records the sample pattern there)
 *   0xAD30 loop     vertex transform, 4 a pass: r10-based 16-byte inputs -> r30-based
 *                   {x, y, near, far} lines in the batch's scratch     [native kernel]
 *   0xAD30 tail     constants for the cull (0x113A0, 0x11070, 0x11650, 0x11060, ...)
 *   0xAEB4..0xAF14  counters and masks for the cull pipeline, the 320-byte stack frame
 *                   (back chain, r0 at +0x150, r80-r97 at +0x20..+0x130), r0 = the
 *                   cull's return, then a computed branch to r56:
 *   0xAF88 / 0xB210 the triangle cull, plain or with the coverage table, packing the
 *                   kept triangles in place at r3                        [native kernels]
 *   0xB4E0          restores the frame, writes the kept count into the r4 line, and
 *                   returns or goes on at 0xB5D8 (more of the same function); lifted.
 * Guest-visible effects of the unit: local store only (the scratch lines, the stack
 * frame, the packed triangle list); no channel, DMA, label or completion is touched
 * between 0xAD30 and 0xB4E0, and none is reordered: the caller's DMAs and the job's
 * completion come after this function returns, as before.
 *
 * gt5p_carbatch_ad30 (hook at 0xAD30, before the 0xAD30 transform hook) runs the
 * transform kernel and its exact tail (gt5p_cull_ad30's, without its interrupt check: no
 * interrupt can be taken between 0xAD30 and 0xAF14's computed branch in the lifted flow,
 * whose loop is local and whose blocks chain by direct tail calls, and this function leaves
 * through the trampoline there when one is pending), the 0xAEB4..0xAF14 glue with the
 * registers in locals and one write-back, the frame stores, and the cull kernel for the
 * variant r56 names. At Monza every transform decline had been an interrupt pending at
 * 0xAD30 (6-11% of batches). Returns:
 *   0  nothing written (switch off, transform declined): the lifted 0xAD30 runs
 *   1  done up to 0xB4E0
 *   2  transform and glue done, the plain cull declined: the lifted loop at 0xAFC0
 *   3  as 2 for the coverage cull: the lifted loop at 0xB240
 *  -1  as 2 or 3 but through the trampoline at pc = r56: an interrupt is pending (the
 *      lifted branch at 0xAF14 is a drain hop where it would be taken), or r56 is not
 *      one of the two variants
 * Every register the lifted 0xAD30..0xAF14 writes is written here except the transform
 * loop's own temporaries (r2's loop value, r57-r79), which the existing 0xAD30 hook
 * already leaves unset: the whole-function comparison (scripts/test/native_cull.py)
 * holds them dead. Arithmetic: the kernels' policy (fused in an FMA copy, through
 * doubles otherwise, from the hook's `fused`); the glue has no float rounding but fs.
 *
 * GT5P_CAR_BATCH=1 turns it on (off by default: experimental until the differential
 * check and an A/B have run). It also stays out when GT5P_NATIVE_VTX=0 (the transform
 * declines) and defers to GT5P_NATIVE_CULL / GT5P_NATIVE_CULL_TABLE for the cull.
 * GT5P_NATIVE_GEOMETRY=1 selects the batch with direct projection and compaction.
 * GT5P_CAR_BATCH_STATS=1: every 10 s, batches, hits, declines, vertices, triangles in
 * and kept, and the lifted block dispatches the hits skipped ([car-batch]). */
typedef struct {
    uint32_t list, scratch, header;   /* r3 triangle list, r8 scratch, r4 header line */
    uint32_t ntri, nvert;             /* from the header line */
    uint32_t pattern;                 /* the 0xAB00 hook's sample pattern */
    int coverage;                     /* r56: 0xB210 (coverage table) or 0xAF88 */
} gt5p_car_batch_in;
typedef struct {
    uint32_t kept;                    /* triangles kept (r13 advance / 8) */
    int stage;                        /* 0 declined, 1 done, 2/3 cull left to the lifted loop */
} gt5p_car_batch_out;

static NC_TLS int g_cb_on = -1, g_cb_stats = -1;
static volatile long long s_cb_n[14];   /* calls, hits, vtx declines, cull declines, verts, tris, kept, skipped dispatches, coverage hits */
#ifdef NC_CAR_BATCH_TEST
static long long s_cb_test[14];   /* scripts/test/spu_loop_bench.c: never reset by the report */
static void cb_note(int i, long long v) { __atomic_fetch_add(&s_cb_n[i], v, __ATOMIC_RELAXED); s_cb_test[i] += v; }
#else
static void cb_note(int i, long long v) { __atomic_fetch_add(&s_cb_n[i], v, __ATOMIC_RELAXED); }
#endif
static __attribute__((noinline)) int cb_init(void)
{
    const char* e = getenv("GT5P_CAR_BATCH");
    const char* s = getenv("GT5P_CAR_BATCH_STATS");
    g_cb_stats = s && s[0] == '1';
    g_cb_on = e && e[0] == '1';
    const char* geometry = getenv("GT5P_NATIVE_GEOMETRY");
    if (geometry && strcmp(geometry, "1") == 0) g_cb_on = 2;
#if defined(NC_CAR_BATCH_TEST)
    g_cb_on = 1; g_cb_stats = 1;   /* the bench's batch variant */
#endif
#if defined(NC_GEOMETRY_TEST)
    g_cb_on = 2;
#endif
#if defined(NC_FORCE_OFF)
    g_cb_on = 0;                   /* the bench's lifted reference */
#endif
    return g_cb_on;
}
static void cb_report(void)
{
    static volatile unsigned long long last;
    const unsigned long long now = __rdtsc() >> 32, was = last;   /* ~1.7 s units at 2.5 GHz */
    if (!was) { __atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (now - was < 6 || !__atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    long long v[14];
    for (int i = 0; i < 14; i++) v[i] = __atomic_exchange_n(&s_cb_n[i], 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[car-batch] %lld batches: %lld done natively (%lld with the coverage table), %lld transform declined, "
            "%lld cull left to the lifted loop; %lld vertices, %lld triangles, %lld kept; %lld lifted block dispatches skipped\n",
            v[0], v[1], v[8], v[2], v[3], v[4], v[5], v[6], v[7]);
    fprintf(stderr, "[car-batch]   transform declines: %lld interrupt pending, %lld count shape, %lld over 4096 vertices, "
            "%lld alignment/bounds/overlap, %lld step registers or kernel\n", v[9], v[10], v[11], v[12], v[13]);
}

int gt5p_carbatch_ad30(spu_context* ctx, int fused)
{
    int on = g_cb_on;
    if (__builtin_expect(on < 0, 0)) on = cb_init();
    if (!on) return 0;
    if (g_cb_stats) { cb_note(0, 1); cb_report(); }
    gt5p_car_batch_in in;
    gt5p_car_batch_out out = { 0, 0 };
    {
        const uint32_t line = ctx->gpr[4]._u32[0] & SPU_LS_MASK & ~15u;
        in.header = line; in.list = ctx->gpr[3]._u32[0]; in.scratch = ctx->gpr[8]._u32[0];
        in.ntri = nc_be32(ctx->ls, line); in.nvert = nc_be32(ctx->ls, line + 4);
        in.pattern = t_nc_ctx == ctx ? t_nc_pat : 0xFFFFFFFFu;
    }
    /* Stage 1: the transform and its tail; it writes nothing when it declines. With the
     * stats on, a decline is put down to the first of gt5p_cull_ad30's conditions it fails. */
    nc_projection projection;
    nc_projection* direct = on == 2 ? &projection : NULL;
    if (!nc_ad30_run(ctx, fused, 1, direct)) {
        if (g_cb_stats) {
            cb_note(2, 1);
            const int32_t nb = (int32_t)ctx->gpr[33]._u32[0];
            const uint32_t src = (ctx->gpr[10]._u32[0] + (uint32_t)nb) & SPU_LS_MASK, dst = (ctx->gpr[30]._u32[0] + (uint32_t)nb) & SPU_LS_MASK;
            const uint32_t bytes = nb < 0 ? 0u - (uint32_t)nb : 0;
            int why = 9;                                                     /* interrupt pending */
            if (!(ctx->int_enable && (ctx->event_status & ctx->event_mask))) {
                if (nb >= 0 || (bytes & 63)) why = 10;                       /* vertex count's shape */
                else if ((bytes >> 4) > 4096u) why = 11;                     /* over 4096 vertices */
                else if ((src & 15u) || (dst & 15u) || src + bytes > SPU_LS_SIZE || dst + bytes > SPU_LS_SIZE ||
                         (src < dst + bytes && dst < src + bytes)) why = 12;   /* alignment, bounds, overlap */
                else why = 13;                                               /* step registers, or the kernel */
            }
            cb_note(why, 1);
        }
        return 0;
    }

    /* Stage 2: 0xAEB4..0xAF14, registers in locals (inputs as the 0xAD30 tail left them). */
    const u128 r0 = ctx->gpr[0], r1 = ctx->gpr[1], r3 = ctx->gpr[3], r9 = ctx->gpr[9], r12 = ctx->gpr[12];
    const u128 r14_in = ctx->gpr[14], r48 = ctx->gpr[48], r35_in = ctx->gpr[35], r36_in = ctx->gpr[36];
    const u128 r37_in = ctx->gpr[37], r39_in = ctx->gpr[39], r40_in = ctx->gpr[40], r41_in = ctx->gpr[41];
    const u128 r49_in = ctx->gpr[49], r50_in = ctx->gpr[50], r51_in = ctx->gpr[51], r52_in = ctx->gpr[52];
    const u128 r53_in = ctx->gpr[53];
    /* 0xAEB4 */
    const u128 r43_a = spu_shlqbyi(r40_in, 4);
    const u128 r34 = spu_ilhu(0x2880);
    const u128 r35 = spu_gbb(r35_in);
    const u128 r36 = spu_and(r48, r36_in);
    const u128 r37 = spu_rotqbyi(r37_in, 8);
    const u128 r45_a = spu_sfi(r41_in, 0);
    /* 0xAECC */
    const u128 r38 = spu_fsmbi(0xFFFF);
    const u128 r47_a = spu_ai(r39_in, -1);
    const u128 r39 = spu_ls_read128(ctx, 0x112A0);
    const u128 r55_a = spu_fs(r43_a, r40_in);
    const u128 r40 = spu_shufb(r45_a, r45_a, r12);
    const u128 r41 = spu_a(r41_in, r3);
    /* 0xAEE4 */
    const u128 r43 = spu_fsm(r47_a);
    const u128 r54_a = spu_cgti(r9, 0);
    const u128 r45 = spu_rotqbyi(r37, 0);
    const u128 r47 = spu_ai(r41, 16);
    const u128 r57 = spu_rotqbyi(r49_in, 8);
    const u128 r49 = spu_selb(r0, r53_in, r54_a);
    /* 0xAEFC */
    const u128 r50 = spu_shufb(r52_in, r52_in, r50_in);
    const u128 r2_a = spu_clgtbi(r51_in, 0);
    const u128 r51 = spu_ilhu(0xBF80);
    const u128 r52 = spu_ilhu(0xBF80);
    const u128 r53 = spu_rotqbyi(r57, 0);
    const u128 r54 = spu_ilhu(0xBF80);
    /* 0xAF14 */
    const u128 r14 = spu_shufb(r55_a, r55_a, r14_in);
    const u128 r58 = spu_sfi(r2_a, -2);
    const u128 r55 = spu_shufb(r55_a, r55_a, r12);
    const u128 r59 = spu_il(-320);
    const u128 r2 = spu_ori(r1, 0);
    const u128 r1n = spu_a(r59, r1);
    const uint32_t sp = r1n._u32[0];
    spu_ls_write128(ctx, sp + 0x0, r2);
    spu_ls_write128(ctx, sp + 0x150, r0);
    for (int k = 0; k < 18; k++) spu_ls_write128(ctx, sp + 0x20 + 0x10u * (uint32_t)k, ctx->gpr[80 + k]);
    const u128 r0n = spu_ori(r40, 0);
    ctx->gpr[0] = r0n; ctx->gpr[1] = r1n; ctx->gpr[2] = r2; ctx->gpr[14] = r14;
    ctx->gpr[34] = r34; ctx->gpr[35] = r35; ctx->gpr[36] = r36; ctx->gpr[37] = r37; ctx->gpr[38] = r38;
    ctx->gpr[39] = r39; ctx->gpr[40] = r40; ctx->gpr[41] = r41; ctx->gpr[43] = r43; ctx->gpr[45] = r45;
    ctx->gpr[47] = r47; ctx->gpr[49] = r49; ctx->gpr[50] = r50; ctx->gpr[51] = r51; ctx->gpr[52] = r52;
    ctx->gpr[53] = r53; ctx->gpr[54] = r54; ctx->gpr[55] = r55; ctx->gpr[57] = r57; ctx->gpr[58] = r58;
    ctx->gpr[59] = r59;

    /* Stage 3: the cull the computed branch at 0xAF14 would reach. That branch is a
     * trampoline hop, where the drain loop takes a pending interrupt: with one pending,
     * leave through the trampoline too (-1, pc = r56) and let the cull's own hooks run. */
    const uint32_t target = ctx->gpr[56]._u32[0] & SPU_LS_MASK & ~3u;
    in.coverage = target == 0xB210u;
    if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) {
        if (g_cb_stats) cb_note(3, 1);
        ctx->pc = ctx->gpr[56]._u32[0];
        return -1;
    }
    if (target != 0xAF88u && target != 0xB210u) {
        /* Not a variant this unit knows: everything up to the branch is done; let the
         * lifted code branch (stage 2 as the plain variant's entry would not be right). */
        if (g_cb_stats) cb_note(3, 1);
        ctx->pc = ctx->gpr[56]._u32[0];
        return -1;
    }
    const uint32_t pos0 = ctx->gpr[13]._u32[0];
    const int done = in.coverage ? nc_table_cull(ctx, fused, direct) : nc_try_cull(ctx, fused, 0, direct);
    if (!done) {
        if (g_cb_stats) cb_note(3, 1);
        out.stage = in.coverage ? 3 : 2;
        return out.stage;
    }
    out.kept = (ctx->gpr[13]._u32[0] - pos0) / 8u;
    out.stage = 1;
    if (g_cb_stats) {
        cb_note(1, 1); cb_note(4, in.nvert); cb_note(5, in.ntri); cb_note(6, out.kept); if (in.coverage) cb_note(8, 1);
        cb_note(7, 7);   /* 0xAEB4, 0xAECC, 0xAEE4, 0xAEFC, 0xAF14, its computed branch, 0xAF88/0xB210 */
    }
    return 1;
}

/* The vertex skinning routine (0xC740 / 0xC760); see that file. */
#include "gt5p_native_skin.c"
