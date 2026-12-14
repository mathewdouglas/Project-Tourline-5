/* GT5 01.04, b0196FF40, func_00005AE0. The VM supplies r4 (instruction
 * in its high halfword) and handles the return to the dispatcher. This
 * reproduces the workspace and staging writes. Scratch GPRs and guest
 * stack spills are dead at the VM boundary. */
#include "spu_context.h"
#include <immintrin.h>
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#define PACK_AVX __attribute__((target("avx2,fma")))
#define PACK_INLINE static inline PACK_AVX __attribute__((always_inline))

static uint32_t get32(const uint8_t *p)
{
    uint32_t x;
    memcpy(&x, p, 4);
    return _byteswap_ulong(x);
}

static uint16_t get16(const uint8_t *p)
{
    uint16_t x;
    memcpy(&x, p, 2);
    return _byteswap_ushort(x);
}

static void put32(uint8_t *p, uint32_t x)
{
    x = _byteswap_ulong(x);
    memcpy(p, &x, 4);
}

static int avx2_state;

static __attribute__((target("xsave"), noinline)) int check_avx2(void)
{
    int r[4], mode = -1;
    __cpuid(r, 0);
    if (r[0] >= 7) {
        __cpuidex(r, 1, 0);
        if ((r[2] & 0x18001000) == 0x18001000 && (_xgetbv(0) & 6) == 6) { /* OSXSAVE + AVX + FMA */
            __cpuidex(r, 7, 0);
            if (r[1] & 32) mode = 1;
        }
    }
    __atomic_store_n(&avx2_state, mode, __ATOMIC_RELAXED);
    return mode;
}

/* Each 128-bit half holds one vertex. Keep the lift's double product
 * and sum, rounding to float before the scaled integer conversion. */
PACK_INLINE __m256i load_pair(const uint8_t *p)
{
    const __m128i sw = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    return _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i *)p),
                               _mm256_broadcastsi128_si256(sw));
}

/* Four single-precision products are exact in double (48 < 53 mantissa bits),
 * so _mm256_fmadd_pd is bit-exact to mul_pd + add_pd and halves latency. */
PACK_INLINE __m256 transform(__m256i bits, __m256d scale, __m256d bias)
{
    __m256d a = _mm256_cvtps_pd(_mm_castsi128_ps(_mm256_castsi256_si128(bits)));
    __m256d b = _mm256_cvtps_pd(_mm_castsi128_ps(_mm256_extracti128_si256(bits, 1)));
    __m128 lo = _mm256_cvtpd_ps(_mm256_fmadd_pd(a, scale, bias));
    __m128 hi = _mm256_cvtpd_ps(_mm256_fmadd_pd(b, scale, bias));
    return _mm256_insertf128_ps(_mm256_castps128_ps256(lo), hi, 1);
}

/* CFLTS returns INT_MIN for negative overflow and unordered inputs. */
PACK_INLINE __m256i cflts(__m256 x, float scale)
{
    x = _mm256_mul_ps(x, _mm256_set1_ps(scale));
    __m256 overflow = _mm256_cmp_ps(x, _mm256_set1_ps(2147483648.0f), _CMP_GE_OQ);
    return _mm256_blendv_epi8(_mm256_cvttps_epi32(x), _mm256_set1_epi32(0x7fffffff),
                              _mm256_castps_si256(overflow));
}

/* BEC0/C038 truncates mantissas and clamps by the top four exponent
 * bits. Underflow produces +0 and overflow produces +65504 for either sign. */
PACK_INLINE __m256i halves(__m256i bits)
{
    __m256i hi = _mm256_srli_epi32(bits, 16);
    __m256i exp = _mm256_and_si256(hi, _mm256_set1_epi32(0x7800));
    __m256i v = _mm256_or_si256(_mm256_and_si256(hi, _mm256_set1_epi32(0xc000)),
        _mm256_and_si256(_mm256_srli_epi32(bits, 13), _mm256_set1_epi32(0x3fff)));
    v = _mm256_blendv_epi8(v, _mm256_set1_epi32(0x7bff),
                           _mm256_cmpgt_epi32(exp, _mm256_set1_epi32(0x4000)));
    return _mm256_andnot_si256(_mm256_cmpgt_epi32(_mm256_set1_epi32(0x3800), exp), v);
}

/* C440, X in bits 0..10, Y in 11..21, Z in 22..31. */
PACK_INLINE __m256i normals(__m256i bits)
{
    __m256 f = transform(bits, _mm256_setr_pd(2047.0/2048, 2047.0/2048, 1023.0/1024, 0),
                              _mm256_setr_pd(-1.0/2048, -1.0/2048, -1.0/1024, 0));
    __m256i s = cflts(f, 2147483648.0f);
    __m256i x = _mm256_srli_epi32(s, 21);
    __m256i y = _mm256_and_si256(_mm256_srli_epi32(s, 10), _mm256_set1_epi32(0x003ff800));
    __m256i z = _mm256_and_si256(s, _mm256_set1_epi32(0xffc00000));
    return _mm256_or_si256(x, _mm256_or_si256(_mm256_srli_si256(y, 4), _mm256_srli_si256(z, 8)));
}

/* C1C0/C318 only keeps the top byte of CFLTU(..., 149). */
PACK_INLINE __m256i colours(__m256i bits)
{
    __m256 f = transform(bits, _mm256_set1_pd(255), _mm256_set1_pd(0.5));
    f = _mm256_blendv_ps(f, _mm256_set1_ps(128), _mm256_cmp_ps(f, f, _CMP_UNORD_Q));
    f = _mm256_min_ps(_mm256_max_ps(f, _mm256_setzero_ps()), _mm256_set1_ps(255));
    return _mm256_cvttps_epi32(f);
}

typedef struct {
    const uint8_t *src;
    uint8_t offset;
    uint8_t format;
} Attribute;

PACK_INLINE void store_pair(uint8_t *dst, uint32_t stride, __m256i pair, int bytes)
{
    __m128i a = _mm256_castsi256_si128(pair);
    __m128i b = _mm256_extracti128_si256(pair, 1);
    /* Keep memcpy sizes constant so unaligned stores stay in the loop. */
    if (bytes == 8) {
        memcpy(dst, &a, 8);
        memcpy(dst + stride, &b, 8);
    } else if (bytes == 4) {
        memcpy(dst, &a, 4);
        memcpy(dst + stride, &b, 4);
    } else {
        memcpy(dst, &a, 2);
        memcpy(dst + stride, &b, 2);
    }
}

static PACK_AVX void pack_attribute(Attribute attr, uint8_t *out, uint32_t stride, uint32_t count)
{
    const uint8_t *src = attr.src;
    uint8_t *dst = out + attr.offset;
    const __m256i shorts = _mm256_broadcastsi128_si256(
        _mm_setr_epi8(1,0,5,4,9,8,13,12, -1,-1,-1,-1,-1,-1,-1,-1));
    const __m256i rgba = _mm256_broadcastsi128_si256(
        _mm_setr_epi8(0,4,8,12, -1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1));

    /* Dispatch once per stream. All accepted formats have identity
     * input scale/bias (05880) and sequential 16-byte input vectors. */
    switch (attr.format) {
    /* B9C0 copies raw BE float words. */
    case 0x02:
        for (uint32_t i = 0; i < count; ++i)
            memcpy(dst + i * stride, src + i * 16, 8);
        break;
    case 0x03:
        for (uint32_t i = 0; i < count; ++i)
            memcpy(dst + i * stride, src + i * 16, 12);
        break;
    case 0x04:
        for (uint32_t i = 0; i < count; ++i)
            memcpy(dst + i * stride, src + i * 16, 16);
        break;
    case 0x12: case 0x14:
        for (uint32_t i = 0; i < count; i += 2) {
            __m256i h = halves(load_pair(src + i * 16));
            store_pair(dst + i * stride, stride, _mm256_shuffle_epi8(h, shorts),
                       attr.format == 0x12 ? 4 : 8);
        }
        break;
    case 0x22: case 0x24: /* BC40, high half of CFLTS(..., 157). */
        for (uint32_t i = 0; i < count; i += 2) {
            __m256 f = transform(load_pair(src + i * 16), _mm256_set1_pd(32767.5), _mm256_set1_pd(-0.5));
            __m256i h = _mm256_srli_epi32(cflts(f, 65536), 16);
            store_pair(dst + i * stride, stride, _mm256_shuffle_epi8(h, shorts),
                       attr.format == 0x22 ? 4 : 8);
        }
        break;
    case 0x43:
        for (uint32_t i = 0; i < count; i += 2) {
            __m256i p = normals(load_pair(src + i * 16));
            put32(dst + i * stride, _mm256_extract_epi32(p, 0));
            put32(dst + (i + 1) * stride, _mm256_extract_epi32(p, 4));
        }
        break;
    case 0x52: case 0x54:
        for (uint32_t i = 0; i < count; i += 2) {
            __m256i p = colours(load_pair(src + i * 16));
            store_pair(dst + i * stride, stride, _mm256_shuffle_epi8(p, rgba),
                       attr.format == 0x52 ? 2 : 4);
        }
        break;
    }
}

/* 102E4. The bump is a quadword add, including the other three lanes.
 * Rotating the seed at 11840 by four produces offsets 8,24,... which
 * LQX aligns down. Only the padded index list needs those low bits. */
static PACK_AVX void fill_indices(uint8_t *w, uint8_t *indices, uint32_t vertices)
{
    for (unsigned j = 0; j < 4; j++) {
        uint32_t x = j == 3 ? 0 : get32(w + 0x104 + j * 4);
        uint32_t bump = (((x << 1) | (x >> 31)) + 63) & ~31u;
        uint8_t *p = w + 0xa0 + j * 4;
        put32(p, get32(p) + bump);
    }
    __m128i seq = _mm_setr_epi16(8,24,40,56,72,88,104,120);
    const __m128i sw = _mm_setr_epi8(1,0,3,2,5,4,7,6,9,8,11,10,13,12,15,14);
    for (uint32_t i = 0; i < vertices; i += 8) {
        _mm_storeu_si128((__m128i *)(indices + i * 2), _mm_shuffle_epi8(seq, sw));
        seq = _mm_add_epi16(seq, _mm_set1_epi16(128));
    }
    put32(w + 0x344, vertices);
    put32(w + 0x348, UINT32_MAX);
    put32(w + 0x34c, 0);
}

/* Return 1 on completion, or 0 with ctx and LS untouched. */
int gt5p_w4_op_2a_pack(spu_context *ctx, uint32_t w4_ctx)
{
    if (!ctx || !ctx->ls || (w4_ctx & 15) || w4_ctx < 0x118c0 ||
        w4_ctx > SPU_LS_SIZE - 0x10000) return 0;
    uint8_t *ls = ctx->ls, *w = ls + w4_ctx;
    const uint32_t slot = (ctx->gpr[4]._u32[0] >> 20) & 7;
    const uint32_t bump = get32(w + 0xa0), limit = get32(w + 0xb0);
    const uint32_t vertices = get32(w + 0x104);
    if (limit != w4_ctx + 0x10000 || bump < w4_ctx + 0x500 || bump > limit ||
        (bump & 15) || !vertices || vertices > 4096 ||
        ((vertices * 2 + 63) & ~31u) > limit - bump ||
        get32(w + 0x340) || get32(w + 0x320 + slot * 4)) return 0;

    /* 04650 fast path. A missing buffer calls WWS, and overflow or a
     * full relocation list can flush and switch buffers. Leave those
     * cases (and pre-existing remaps or custom packers) to the lift. */
    uint32_t active = get32(w + 0xc0);
    if (active != 0 && active != 4) return 0;
    uint32_t base = get32(w + 0xc4 + active) & 0x3ffff;
    uint32_t cur = get32(w + 0xd0), start = get32(w + 0xe0);
    uint32_t reloc = get32(w + 0x430);
    if (base < limit || base > SPU_LS_SIZE - 0x7800 || (base & 15) ||
        start < base || cur < start || cur > base + 0x7800 || reloc >= 16) return 0;

    /* 05AE0/057D8. A BE halfword offset selects the stream descriptor.
     * Preflight the entire layout and its sources before modifying LS. */
    uint32_t table = get32(w + 0x2d0);
    if ((table & 15) || table < w4_ctx + 0x500 || table > bump ||
        4 + slot * 2 > bump - table) return 0;
    uint32_t desc = table + get16(ls + table + 2 + slot * 2);
    if ((desc & 3) || desc > bump - 4) return 0;
    uint32_t n = get16(ls + desc), stride = get16(ls + desc + 2);
    uint32_t count = (vertices + 3) & ~3u;
    uint32_t dst = (cur + 15) & ~15u;
    uint32_t bytes = (count * stride + 15) & ~15u;
    Attribute attrs[16];
    /* The lift groups destinations by alignment. A 2 mod 4 stride
     * needs a complete group of eight, otherwise it writes past count. */
    if (!n || n > 16 || desc + 4 + n * 4 > bump ||
        stride < 12 || stride > 256 || (stride & 1) ||
        ((stride & 2) && (count & 7)) || dst + bytes > base + 0x7800) return 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint8_t *a = ls + desc + 4 + i * 4;
        if (a[2]) return 0; /* extended scale/bias */
        unsigned width;
        switch (a[1]) {
        case 0x02: case 0x14: case 0x24: width = 8; break;
        case 0x03: width = 12; break;
        case 0x04: width = 16; break;
        case 0x12: case 0x22: case 0x43: case 0x54: width = 4; break;
        case 0x52: width = 2; break;
        default: return 0;
        }
        if (a[3] + width > stride) return 0;
        unsigned k = 0;
        while (k < 16 && w[0x2a0 + k] != a[0]) ++k;
        if (k == 16) return 0;
        uint32_t src = get32(w + 0x260 + k * 4);
        if ((src & 15) || src < w4_ctx + 0x500 || src > bump ||
            count * 16 > bump - src) return 0;
        attrs[i] = (Attribute){ ls + src, a[3], a[1] };
    }

    int mode = __atomic_load_n(&avx2_state, __ATOMIC_RELAXED);
    if ((mode ? mode : check_avx2()) < 0) return 0;
    fill_indices(w, ls + bump, vertices);
    put32(w + 0x340, bump);
    put32(w + 0xd0, dst + bytes);
    put32(w + 0x430, reloc + 1);
    put32(w + 0x440 + reloc * 4, w4_ctx + 0x300 + slot * 4);
    put32(w + 0x300 + slot * 4, dst - start);
    for (uint32_t i = 0; i < n; ++i)
        pack_attribute(attrs[i], ls + dst, stride, count);
    return 1;
}
