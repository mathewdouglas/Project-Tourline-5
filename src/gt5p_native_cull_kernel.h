/* Shared triangle decisions and compaction. See gt5p_native_cull.c for
 * provenance and the lifted contract. Based on gt5-recomp nx_decide / nx_pack
 * (MIT License, Copyright (c) 2026 MormonFTP-hub). */
#pragma once

typedef struct {
    float bias, k1, k2, xlim, ylim;
    uint32_t flip;          /* r36: 0, or the sign bit */
    int two_sided;          /* r10 == 16 */
    uint32_t cover_mask;    /* r58 */
    uint32_t near_off;      /* r50: ~0 = no near-plane test */
    int keep_small;         /* not the game's: g_gt5p_keep_small */
} nc_consts;

/* The game drops triangles that hit no sample of a 1280x720 picture. Drawn
 * larger, those triangles do hit pixels, and the car bodies showed dots along
 * their gaps. Set while the picture is finer than the game's (gt5p_present.cpp,
 * GT5P_KEEP_SMALL_TRIS=0: never): such triangles stay. The other tests (facing
 * away, out of view, no area) are as before. 0 is bit-exact with the game.
 * 1: only in a batch of a car near the camera, where they are at most a quarter
 * of what is drawn, or the batch covers 8 pixels (of 1280x720) or more for each
 * triangle (thin trim is nearly all small ones). Far cars are mostly such
 * triangles; 2 keeps those too. */
__declspec(selectany) volatile int g_gt5p_keep_small = 0;

#ifndef NC_DOUBLE_ONLY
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
#else
#pragma clang attribute push (__attribute__((target("avx2,fma"))), apply_to = function)
#endif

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
#if !defined(NC_DOUBLE_ONLY) || defined(NC_ALLOW_FMA)
    if (fused) return _mm256_fmadd_ps(a, b, c);
#else
    (void)fused;
#endif
    const __m256d lo = _mm256_fmadd_pd(_mm256_cvtps_pd(_mm256_castps256_ps128(a)), _mm256_cvtps_pd(_mm256_castps256_ps128(b)),
                                       _mm256_cvtps_pd(_mm256_castps256_ps128(c)));
    const __m256d hi = _mm256_fmadd_pd(_mm256_cvtps_pd(_mm256_extractf128_ps(a, 1)), _mm256_cvtps_pd(_mm256_extractf128_ps(b, 1)),
                                       _mm256_cvtps_pd(_mm256_extractf128_ps(c, 1)));
    return _mm256_set_m128(_mm256_cvtpd_ps(hi), _mm256_cvtpd_ps(lo));
}
/* c - a * b: spu_fnms(a, b, c) = fmaf(a, -b, c) */
static inline __m256 nc_fnms(__m256 a, __m256 b, __m256 c, int fused)
{
#if !defined(NC_DOUBLE_ONLY) || defined(NC_ALLOW_FMA)
    if (fused) return _mm256_fnmadd_ps(a, b, c);
#else
    (void)fused;
#endif
    const __m256 nb = _mm256_xor_ps(b, _mm256_set1_ps(-0.0f));
    return nc_fma(a, nb, c, 0);
}
/* a * b - c: spu_fms(a, b, c) = fmaf(a, b, -c) */
static inline __m256 nc_fms(__m256 a, __m256 b, __m256 c, int fused)
{
#if !defined(NC_DOUBLE_ONLY) || defined(NC_ALLOW_FMA)
    if (fused) return _mm256_fmsub_ps(a, b, c);
#else
    (void)fused;
#endif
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
 * outside what the x86 operations reproduce (the lifted loop then runs).
 * Specialized on compile-time `fused` so hot inner FMA calls have zero branches. */
static inline int nc_decide_impl(const uint8_t* ls, uint32_t list, uint32_t scratch, uint32_t ntri, uint32_t nvert,
                                 const nc_consts* k, uint8_t* keep, const int fused, const uint8_t* coverage,
                                 const uint32_t* projected)
{
    const __m256 bias = _mm256_set1_ps(k->bias), k1 = _mm256_set1_ps(k->k1), k2 = _mm256_set1_ps(k->k2);
    const __m256 xlim = _mm256_set1_ps(k->xlim), ylim = _mm256_set1_ps(k->ylim);
    const __m256 absm = _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFFFF));
    const __m256i flip = _mm256_set1_epi32((int)k->flip);
    const __m256i expmask = _mm256_set1_epi32(0x7F800000);
    const __m256i two_sided_mask = k->two_sided ? _mm256_setzero_si256() : _mm256_set1_epi32(-1);
    const __m256i hsw = _mm256_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14,
                                         1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
    const __m256i ev = _mm256_setr_epi32(0, 2, 4, 6, 1, 3, 5, 7);
    const __m256i lo16 = _mm256_set1_epi32(0xFFFF);
    const __m256i top = _mm256_set1_epi32((int)0xFF000000u);
    const __m256i cmask = _mm256_set1_epi32((int)k->cover_mask);
    const __m256i noff = _mm256_set1_epi32((int)k->near_off);
    __m256i bad = _mm256_setzero_si256();
    int kept = 0, nsmall = 0;
    uint8_t strict[4096];   /* the game's own choice, while small ones are kept */
    __m256 bx0 = xlim, by0 = ylim, bx1 = _mm256_setzero_ps(), by1 = _mm256_setzero_ps();   /* what the kept ones cover */
    const int keep_small = ntri <= 8u * sizeof strict ? k->keep_small : 0;
    const uint32_t nv4 = (nvert + 3u) & ~3u;
    if (scratch > SPU_LS_SIZE - 16u * nv4 || (scratch & 15u)) return -1;
    if ((list & 7u) || list > SPU_LS_SIZE - 8u * ((ntri + 7u) & ~7u)) return -1;
    const __m256i lim = _mm256_set1_epi32((int)nv4 - 1);
    const uint32_t* soa = projected;
#ifdef NC_DOUBLE_ONLY
    if (!soa) return -1;
#else
    if (!soa) {
        uint32_t* dst = nc_lines(nv4);
        if (!dst) return -1;
        const __m256i bsw = _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
        for (uint32_t v = 0; v < nv4; v += 2)
            _mm256_store_si256((__m256i*)(dst + 4u * v), _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + scratch + 16u * v)), bsw));
        soa = dst;
    }
#endif
    for (uint32_t t0 = 0; t0 < ntri; t0 += 8) {
        int32_t i0v[8], i1v[8], i2v[8];
        const uint32_t n = ntri - t0 < 8 ? ntri - t0 : 8;
        {
            const uint8_t* e = ls + list + 8u * t0;
            const __m256i v0 = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)e), hsw);
            const __m256i v1 = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(e + 32)), hsw);
            const __m256i p0 = _mm256_permutevar8x32_epi32(v0, ev), p1 = _mm256_permutevar8x32_epi32(v1, ev);
            const __m256i E = _mm256_permute2x128_si256(p0, p1, 0x20), O = _mm256_permute2x128_si256(p0, p1, 0x31);
            __m256i I0 = _mm256_and_si256(E, lo16), I1 = _mm256_srli_epi32(E, 16), I2 = _mm256_and_si256(O, lo16);
            if (__builtin_expect(n < 8, 0)) {
                const __m256i lane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7), valid = _mm256_cmpgt_epi32(_mm256_set1_epi32((int)n), lane);
                I0 = _mm256_blendv_epi8(_mm256_permutevar8x32_epi32(I0, _mm256_setzero_si256()), I0, valid);
                I1 = _mm256_blendv_epi8(_mm256_permutevar8x32_epi32(I1, _mm256_setzero_si256()), I1, valid);
                I2 = _mm256_blendv_epi8(_mm256_permutevar8x32_epi32(I2, _mm256_setzero_si256()), I2, valid);
            }
            const __m256i over = _mm256_or_si256(_mm256_cmpgt_epi32(I0, lim), _mm256_or_si256(_mm256_cmpgt_epi32(I1, lim), _mm256_cmpgt_epi32(I2, lim)));
            if (__builtin_expect(!_mm256_testz_si256(over, over), 0)) return -1;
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
        __m256i cover = _mm256_and_si256(_mm256_sub_epi32(nc_cflts2(xmin), _mm256_and_si256(nc_cflts2(xmaxb), cmask)),
                                               _mm256_sub_epi32(nc_cflts2(ymin), _mm256_and_si256(nc_cflts2(ymaxb), cmask)));
        if (__builtin_expect(coverage != NULL, 0)) {
            if (projected) {
                const __m256i X = nc_cflts8(xmin), Y = nc_cflts8(ymin);
                cover = nc_coverage8(coverage, X, Y, _mm256_sub_epi32(nc_cflts8(xmaxb), X),
                                     _mm256_sub_epi32(nc_cflts8(ymaxb), Y));
            } else {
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
        }
        const __m256i nA = _mm256_cmpeq_epi32(_mm256_and_si256(An, top), top), nB = _mm256_cmpeq_epi32(_mm256_and_si256(Bn, top), top);
        const __m256i nC = _mm256_cmpeq_epi32(_mm256_and_si256(Cn, top), top);
        const __m256i zA = _mm256_cmpeq_epi32(_mm256_and_si256(An, top), _mm256_setzero_si256());
        const __m256i zB = _mm256_cmpeq_epi32(_mm256_and_si256(Bn, top), _mm256_setzero_si256());
        const __m256i zC = _mm256_cmpeq_epi32(_mm256_and_si256(Cn, top), _mm256_setzero_si256());
        const __m256i allnear = _mm256_andnot_si256(noff, _mm256_and_si256(nA, _mm256_and_si256(nB, nC)));
        const __m256i nonenear = _mm256_or_si256(noff, _mm256_and_si256(zA, _mm256_and_si256(zB, zC)));
        const __m256i facing_on = _mm256_or_si256(allnear, nonenear);
        const __m256i allfar = _mm256_and_si256(Af, _mm256_and_si256(Bf, Cf));
        __m256i facing = _mm256_and_si256(_mm256_xor_si256(_mm256_castps_si256(uu), flip), two_sided_mask);
        facing = _mm256_and_si256(facing, facing_on);
        __m256i rej = _mm256_or_si256(degenerate, facing);
        rej = _mm256_or_si256(rej, allnear);
        rej = _mm256_or_si256(rej, allfar);
        rej = _mm256_or_si256(rej, _mm256_castps_si256(xmaxb));
        rej = _mm256_or_si256(rej, _mm256_castps_si256(ymaxb));
        rej = _mm256_or_si256(rej, _mm256_castps_si256(_mm256_cmp_ps(xmin, xlim, _CMP_GT_OQ)));
        rej = _mm256_or_si256(rej, _mm256_castps_si256(_mm256_cmp_ps(ymin, ylim, _CMP_GT_OQ)));
        uint32_t km = (~(uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(rej))) & ((1u << n) - 1u);
        const uint32_t hit = km & (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(cover));
        if (keep_small) {
            strict[t0 >> 3] = (uint8_t)hit; nsmall += __builtin_popcount(km ^ hit);
            const __m256 drop = _mm256_castsi256_ps(_mm256_or_si256(rej,
                _mm256_cmpgt_epi32(_mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7), _mm256_set1_epi32((int)n - 1))));
            bx0 = _mm256_min_ps(bx0, _mm256_blendv_ps(xmin, bx0, drop)); by0 = _mm256_min_ps(by0, _mm256_blendv_ps(ymin, by0, drop));
            bx1 = _mm256_max_ps(bx1, _mm256_blendv_ps(xmax, bx1, drop)); by1 = _mm256_max_ps(by1, _mm256_blendv_ps(ymax, by1, drop));
        }
        else km = hit;
        keep[t0 >> 3] = (uint8_t)km;
        kept += __builtin_popcount(km);
    }
    if (_mm256_movemask_ps(_mm256_castsi256_ps(bad))) return -1;
    float area = 0;
    if (keep_small == 1 && nsmall * 4 > kept) {
        float x0[8], y0[8], x1[8], y1[8];
        _mm256_storeu_ps(x0, bx0); _mm256_storeu_ps(y0, by0);
        _mm256_storeu_ps(x1, _mm256_min_ps(bx1, xlim)); _mm256_storeu_ps(y1, _mm256_min_ps(by1, ylim));
        for (int i = 1; i < 8; i++) {
            if (x0[i] < x0[0]) x0[0] = x0[i];
            if (y0[i] < y0[0]) y0[0] = y0[i];
            if (x1[i] > x1[0]) x1[0] = x1[i];
            if (y1[i] > y1[0]) y1[0] = y1[i];
        }
        if (x0[0] < 0) x0[0] = 0;
        if (y0[0] < 0) y0[0] = 0;
        if (x1[0] > x0[0] && y1[0] > y0[0]) area = (x1[0] - x0[0]) * (y1[0] - y0[0]);
    }
    if (keep_small == 1 && nsmall * 4 > kept && area < 8.0f * (float)kept) {
        memcpy(keep, strict, (ntri + 7u) >> 3);
        kept -= nsmall;
    }
    return kept;
}

static int nc_decide(const uint8_t* ls, uint32_t list, uint32_t scratch, uint32_t ntri, uint32_t nvert,
                     const nc_consts* k, uint8_t* keep, int fused, const uint8_t* coverage,
                     const uint32_t* projected)
{
    if (__builtin_expect(fused, 1))
        return nc_decide_impl(ls, list, scratch, ntri, nvert, k, keep, 1, coverage, projected);
    return nc_decide_impl(ls, list, scratch, ntri, nvert, k, keep, 0, coverage, projected);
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
