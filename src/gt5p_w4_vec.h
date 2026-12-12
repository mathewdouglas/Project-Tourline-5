/* W4 vertex processing and packing helpers, 01.04 private lift only
 * (scripts/diag/w4_vec.py). Included after spu_helpers.h in a build without
 * FMA and without local-store probes. Each one gives the bits of the
 * spu_helpers.h version it replaces in that build:
 *   - fma/fms/fnms: the product and sum in double, one rounding to float
 *     (SPU__FMAF without __FMA__). clang compiles the negated operands of
 *     fms (a*b + -c) and fnms (a*-b + c) as subtractions, a*b - c and
 *     c - a*b, which differ only in the sign of a NaN result; these are
 *     the same subtractions, so a NaN keeps the sign the lifted code gives;
 *   - shlqby/rotqmby: the byte loops as one PSHUFB (SPU byte P is host
 *     byte P ^ 3).
 * cfltu is not replaced: the C conversion of a NaN to an unsigned integer
 * is undefined, and the lifted code gives 0 or 0x80000000 depending on how
 * the compiler built each use. scripts/test/w4_vec.py compares the helpers
 * with the originals. */
#ifndef GT5P_W4_VEC_H
#define GT5P_W4_VEC_H
#include <immintrin.h>
#define W4V __attribute__((target("avx2,no-fma"), always_inline)) static inline
W4V __m128i w4v_i(u128 x) { __m128i v; memcpy(&v, &x, 16); return v; }
W4V u128 w4v_u(__m128i v) { u128 x; memcpy(&x, &v, 16); return x; }
W4V __m256d w4v_d(__m128i v) { return _mm256_cvtps_pd(_mm_castsi128_ps(v)); }
W4V u128 w4v_round(__m256d v) { return w4v_u(_mm_castps_si128(_mm256_cvtpd_ps(v))); }
W4V u128 w4v_fma(u128 a, u128 b, u128 c) {
    return w4v_round(_mm256_add_pd(_mm256_mul_pd(w4v_d(w4v_i(a)), w4v_d(w4v_i(b))), w4v_d(w4v_i(c))));
}
W4V u128 w4v_fms(u128 a, u128 b, u128 c) {
    return w4v_round(_mm256_sub_pd(_mm256_mul_pd(w4v_d(w4v_i(a)), w4v_d(w4v_i(b))), w4v_d(w4v_i(c))));
}
W4V u128 w4v_fnms(u128 a, u128 b, u128 c) {
    return w4v_round(_mm256_sub_pd(w4v_d(w4v_i(c)), _mm256_mul_pd(w4v_d(w4v_i(a)), w4v_d(w4v_i(b)))));
}
W4V u128 w4v_shlqby(u128 a, u128 b) {
    const __m128i spu = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const __m128i s = _mm_add_epi8(spu, _mm_set1_epi8((char)(b._u32[0] & 0x1F)));
    const __m128i out = _mm_cmpgt_epi8(s, _mm_set1_epi8(15));
    return w4v_u(_mm_shuffle_epi8(w4v_i(a), _mm_or_si128(_mm_xor_si128(s, _mm_set1_epi8(3)), out)));
}
W4V u128 w4v_rotqmby(u128 a, u128 b) {
    const __m128i spu = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const __m128i s = _mm_sub_epi8(spu, _mm_set1_epi8((char)((0u - b._u32[0]) & 0x1F)));
    return w4v_u(_mm_shuffle_epi8(w4v_i(a), _mm_xor_si128(s, _mm_set1_epi8(3))));   /* s < 0 keeps bit 7 */
}
#undef W4V
#endif
