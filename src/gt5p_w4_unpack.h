/* W4 unpack loops, 01.04 only. Included in the private lift after spu_helpers.h.
 * Keep double intermediates and the original rounding point. */
#include <immintrin.h>
#define W4_AVX __attribute__((target("avx2,no-fma"), always_inline)) static inline
W4_AVX __m128i w4_i(u128 x) {
    __m128i v; memcpy(&v, &x, 16); return v;
}
W4_AVX u128 w4_u(__m128i v) {
    u128 x; memcpy(&x, &v, 16); return x;
}
W4_AVX u128 w4_shl(u128 x, u128 n) {
    return w4_u(_mm_sllv_epi32(w4_i(x), _mm_and_si128(w4_i(n), _mm_set1_epi32(63))));
}
W4_AVX u128 w4_rot(u128 x, u128 n) {
    __m128i l = _mm_and_si128(w4_i(n), _mm_set1_epi32(31));
    __m128i r = _mm_sub_epi32(_mm_set1_epi32(32), l);
    return w4_u(_mm_or_si128(_mm_sllv_epi32(w4_i(x), l), _mm_srlv_epi32(w4_i(x), r)));
}
W4_AVX u128 w4_madd(u128 a, u128 b, u128 c) {
    __m256d x = _mm256_cvtps_pd(_mm_castsi128_ps(w4_i(a)));
    __m256d y = _mm256_cvtps_pd(_mm_castsi128_ps(w4_i(b)));
    __m256d z = _mm256_cvtps_pd(_mm_castsi128_ps(w4_i(c)));
    return w4_u(_mm_castps_si128(_mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(x, y), z))));
}
/* Build the two PSHUFB selectors and constant result independently so the
 * compiler can move invariant selectors outside the loop. SPU byte indices
 * count from the other end of each 32-bit word. */
W4_AVX u128 w4_shuffle(u128 a, u128 b, u128 c) {
    __m128i ctl = w4_i(c), index = _mm_xor_si128(ctl, _mm_set1_epi8(3));
    __m128i sel = _mm_and_si128(_mm_slli_epi16(ctl, 3), _mm_set1_epi8(-128));
    __m128i left = _mm_shuffle_epi8(w4_i(a), _mm_or_si128(index, sel));
    __m128i right = _mm_shuffle_epi8(w4_i(b), _mm_or_si128(index, _mm_xor_si128(sel, _mm_set1_epi8(-128))));
    __m128i spec = _mm_setr_epi8(0,0,0,0, 0,0,0,0, 0,0,0,0, -1,-1,-128,-128);
    __m128i hi = _mm_and_si128(_mm_srli_epi16(ctl, 4), _mm_set1_epi8(15));
    return w4_u(_mm_or_si128(_mm_or_si128(left, right), _mm_shuffle_epi8(spec, hi)));
}
#undef W4_AVX
