/* Shared by the lifted skin hooks and the W4 VM opcode. */
#pragma once

typedef struct { uint32_t r1, r3, r4, r5, r6, r7, r8, r9; int variant; uint32_t r10; } sk_args;
typedef struct { uint32_t groups; uint8_t kind[4096]; } sk_plan;

static inline __m128 sk_ld(const uint8_t* p)
{
    const __m128i bswap = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)p), bswap));
}
static inline void sk_st(uint8_t* p, __m128 v)
{
    const __m128i bswap = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    _mm_store_si128((__m128i*)p, _mm_shuffle_epi8(_mm_castps_si128(v), bswap));
}
static inline void sk_st_q(uint8_t* ls, uint32_t a, const u128* q)
{
    __m128 v; memcpy(&v, q, 16);
    sk_st(ls + (a & 0x3FFF0u), v);
}
static inline __m128 sk_splat(__m128 v, int j)
{
    switch (j) {
    case 0: return _mm_shuffle_ps(v, v, 0x00);
    case 1: return _mm_shuffle_ps(v, v, 0x55);
    case 2: return _mm_shuffle_ps(v, v, 0xAA);
    default: return _mm_shuffle_ps(v, v, 0xFF);
    }
}
static inline uint32_t sk_hw(const uint8_t* ls, uint32_t p)
{
    p &= 0x3FFFEu;
    return ((uint32_t)ls[p] << 8) | ls[p + 1];
}
/* the shared stream's address word is (previous halfword : this one), read from the quad
 * holding p + 2 rotated by p: the previous halfword is at p - 2, or at p + 14 when p starts
 * a quad. Only its two low bits reach the 18-bit address. */
static inline uint32_t sk_hioff(const uint8_t* ls, uint32_t p)
{
    return (sk_hw(ls, (p & 15u) ? p - 2u : p + 14u) & 3u) << 16;
}
