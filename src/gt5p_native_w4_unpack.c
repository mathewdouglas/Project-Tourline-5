/* Native AVX2 replacement for GT5 W4 (b0196FF40) vertex unpacking (0x9500).
 *
 * 0x9500 is the #1 hottest lifted SPU function in W4 (3.3% of all W4 samples).
 * It unpacks 4 vertices per iteration from compressed ubyte4 (0..255) or
 * snorm16 (-32768..32767) into 4x big-endian float32 via:
 *     out[i] = (float)((double)val[i] * (double)scale[i] + (double)bias[i])
 *
 * Controlled by GT5P_NATIVE_W4_UNPACK=1 (default OFF; =0 rollback).
 * Bit-exact against the lifted double-intermediate build (verified on all
 * 96 real Monza captures in D:\pt5-geom104\unpackcap\9500-*.bin).
 */
#include "spu_context.h"
#include "spu_helpers.h"
#include <immintrin.h>
#include <intrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__attribute__((target("xsave"), noinline))
static int nw4u_avx2_ok(void)
{
    int cpu[4];
    __cpuidex(cpu, 1, 0);
    if ((cpu[2] & 0x18000000) != 0x18000000 || (_xgetbv(0) & 6) != 6) return 0;
    __cpuidex(cpu, 7, 0);
    return (cpu[1] & 32) != 0;
}

static int nw4u_enabled(void)
{
    static __declspec(thread) int mode;
    if (!mode) {
        const char* e = getenv("GT5P_NATIVE_W4_UNPACK");
        mode = (e && e[0] == '1' && nw4u_avx2_ok()) ? 1 : -1;
        if (mode > 0) {
            static int logged;
            if (!logged) { logged = 1; fprintf(stderr, "[native-w4-unpack] enabled (AVX2)\n"); }
        }
    }
    return mode > 0;
}

/* Classify r21 shuffle pattern:
 *   Returns 1 for ubyte4 at byte offset *off in {0, 4, 8, 12} (uses only `a`).
 *   Returns 2 for snorm16 at byte offset *off in {0, 4, 8} (uses only `a`).
 *   Returns 0 for anything else (e.g. off==12 spanning into b -> fallback). */
static inline int nw4u_classify_r21(u128 r21, uint32_t* off_out)
{
    const uint32_t w0 = r21._u32[0], w1 = r21._u32[1], w2 = r21._u32[2], w3 = r21._u32[3];
    /* ubyte4: w[k] = (0x80|off)<<24 | (off+k)<<16 | (0x80|off)<<8 | (0x80|off) */
    if ((w0 & 0x80008080u) == 0x80008080u) {
        const uint32_t off = (w0 >> 16) & 0xFFu;
        if (off <= 12u && (off & 3u) == 0u) {
            const uint32_t fill = (0x80u | off);
            const uint32_t base = (fill << 24) | (fill << 8) | fill;
            if (w0 == (base | (off << 16)) &&
                w1 == (base | ((off + 1u) << 16)) &&
                w2 == (base | ((off + 2u) << 16)) &&
                w3 == (base | ((off + 3u) << 16))) {
                *off_out = off;
                return 1;
            }
        }
    }
    /* snorm16 (within single quadword): off in {0, 4, 8} */
    if ((w0 & 0x80808080u) == 0x00008080u) {
        const uint32_t off = (w0 >> 24) & 0xFFu;
        if (off <= 8u && (off & 3u) == 0u) {
            const uint32_t fill = (0x80u | off);
            const uint32_t low = (fill << 8) | fill;
            if (w0 == ((off << 24) | ((off + 1u) << 16) | low) &&
                w1 == (((off + 2u) << 24) | ((off + 3u) << 16) | low) &&
                w2 == (((off + 4u) << 24) | ((off + 5u) << 16) | low) &&
                w3 == (((off + 6u) << 24) | ((off + 7u) << 16) | low)) {
                *off_out = off;
                return 2;
            }
        }
    }
    return 0;
}

__attribute__((target("avx2,no-fma"), noinline))
static void nw4u_9500_avx2(spu_context* ctx, int kind, uint32_t off)
{
    uint8_t* const ls = ctx->ls;
    const __m128i bswap32 = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const __m128i bswap16_4 = _mm_setr_epi8(1,0, 3,2, 5,4, 7,6, -1,-1,-1,-1,-1,-1,-1,-1);

    __m128 f8, f9;
    memcpy(&f8, &ctx->gpr[8], 16);
    memcpy(&f9, &ctx->gpr[9], 16);
    const __m256d scale_d = _mm256_cvtps_pd(f8);
    const __m256d bias_d  = _mm256_cvtps_pd(f9);

    const uint32_t s0 = ctx->gpr[34]._u32[0], s1 = ctx->gpr[35]._u32[0];
    const uint32_t s2 = ctx->gpr[37]._u32[0], s3 = ctx->gpr[39]._u32[0];
    const uint32_t d0 = ctx->gpr[5]._u32[0],  d1 = ctx->gpr[32]._u32[0];
    const uint32_t d2 = ctx->gpr[33]._u32[0], d3 = ctx->gpr[25]._u32[0];
    const uint32_t r19_0 = ctx->gpr[19]._u32[0];

    /* Keep full 4-lane SPU vector arithmetic for r31/r27/r28/r30 so all 4 words match bit-exact. */
    u128 r31 = ctx->gpr[31], r19 = ctx->gpr[19];
    u128 r27 = ctx->gpr[27], r28 = ctx->gpr[28], r30 = ctx->gpr[30], r10 = ctx->gpr[10], r58 = ctx->gpr[58];
    u128 r40 = ctx->gpr[40], r41 = ctx->gpr[41], r42 = ctx->gpr[42], r43 = ctx->gpr[43];
    u128 r44 = ctx->gpr[44], r45 = ctx->gpr[45], r46 = ctx->gpr[46], r47 = ctx->gpr[47];
    u128 r54 = ctx->gpr[54], r55 = ctx->gpr[55], r56 = ctx->gpr[56], r57 = ctx->gpr[57];

    __m128i p0, p1, p2, p3;
    memcpy(&p0, &r44, 16); memcpy(&p1, &r45, 16); memcpy(&p2, &r46, 16); memcpy(&p3, &r47, 16);
    __m128i o0, o1, o2, o3;
    memcpy(&o0, &r40, 16); memcpy(&o1, &r41, 16); memcpy(&o2, &r42, 16); memcpy(&o3, &r43, 16);

    /* Iteration 0 converts entry r44..r47 via csflt(..., 139); subsequent iterations
     * convert unpacked int32 values directly with _mm256_cvtepi32_pd (4 fewer ops/vertex). */
    const __m128 cs_scale = _mm_set1_ps(1.0f / 65536.0f);
    __m256d d_in0 = _mm256_cvtps_pd(_mm_mul_ps(_mm_cvtepi32_ps(p0), cs_scale));
    __m256d d_in1 = _mm256_cvtps_pd(_mm_mul_ps(_mm_cvtepi32_ps(p1), cs_scale));
    __m256d d_in2 = _mm256_cvtps_pd(_mm_mul_ps(_mm_cvtepi32_ps(p2), cs_scale));
    __m256d d_in3 = _mm256_cvtps_pd(_mm_mul_ps(_mm_cvtepi32_ps(p3), cs_scale));

    /* Advance only scalar word-0 counters inside the loop; reconstruct full 4-lane
     * SPU vectors r31/r27/r28/r30/r58 once after the loop! */
    const uint32_t d_step0 = r30._u32[0];
    const uint32_t d_step1 = r28._u32[0];
    const uint32_t d_step2 = r10._u32[0];
    uint32_t src_off = r31._u32[0];
    uint32_t dst_off = r27._u32[0];
    uint32_t cur_dstep = d_step0, next_dstep = d_step1;

    uint32_t iters = 0;
    __m128i last_i0 = _mm_setzero_si128(), last_i1 = _mm_setzero_si128();
    __m128i last_i2 = _mm_setzero_si128(), last_i3 = _mm_setzero_si128();
    uint32_t last_src_off = src_off;

    if (kind == 1) {
        for (;;) {
            _mm_storeu_si128((__m128i*)(ls + ((d0 + dst_off) & (SPU_LS_MASK & ~15u))), _mm_shuffle_epi8(o0, bswap32));
            _mm_storeu_si128((__m128i*)(ls + ((d1 + dst_off) & (SPU_LS_MASK & ~15u))), _mm_shuffle_epi8(o1, bswap32));
            _mm_storeu_si128((__m128i*)(ls + ((d2 + dst_off) & (SPU_LS_MASK & ~15u))), _mm_shuffle_epi8(o2, bswap32));
            _mm_storeu_si128((__m128i*)(ls + ((d3 + dst_off) & (SPU_LS_MASK & ~15u))), _mm_shuffle_epi8(o3, bswap32));

            o0 = _mm_castps_si128(_mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(d_in0, scale_d), bias_d)));
            o1 = _mm_castps_si128(_mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(d_in1, scale_d), bias_d)));
            o2 = _mm_castps_si128(_mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(d_in2, scale_d), bias_d)));
            o3 = _mm_castps_si128(_mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(d_in3, scale_d), bias_d)));

            uint32_t v0, v1, v2, v3;
            memcpy(&v0, ls + (((s0 + src_off) & (SPU_LS_MASK & ~15u)) + off), 4);
            memcpy(&v1, ls + (((s1 + src_off) & (SPU_LS_MASK & ~15u)) + off), 4);
            memcpy(&v2, ls + (((s2 + src_off) & (SPU_LS_MASK & ~15u)) + off), 4);
            memcpy(&v3, ls + (((s3 + src_off) & (SPU_LS_MASK & ~15u)) + off), 4);
            last_i0 = _mm_cvtepu8_epi32(_mm_cvtsi32_si128((int)v0));
            last_i1 = _mm_cvtepu8_epi32(_mm_cvtsi32_si128((int)v1));
            last_i2 = _mm_cvtepu8_epi32(_mm_cvtsi32_si128((int)v2));
            last_i3 = _mm_cvtepu8_epi32(_mm_cvtsi32_si128((int)v3));

            last_src_off = src_off;
            src_off += r19_0;
            dst_off += cur_dstep;
            cur_dstep = next_dstep;
            next_dstep = d_step2;
            iters++;
            if (src_off == 0) break;
            d_in0 = _mm256_cvtepi32_pd(last_i0);
            d_in1 = _mm256_cvtepi32_pd(last_i1);
            d_in2 = _mm256_cvtepi32_pd(last_i2);
            d_in3 = _mm256_cvtepi32_pd(last_i3);
        }
    } else {
        for (;;) {
            _mm_storeu_si128((__m128i*)(ls + ((d0 + dst_off) & (SPU_LS_MASK & ~15u))), _mm_shuffle_epi8(o0, bswap32));
            _mm_storeu_si128((__m128i*)(ls + ((d1 + dst_off) & (SPU_LS_MASK & ~15u))), _mm_shuffle_epi8(o1, bswap32));
            _mm_storeu_si128((__m128i*)(ls + ((d2 + dst_off) & (SPU_LS_MASK & ~15u))), _mm_shuffle_epi8(o2, bswap32));
            _mm_storeu_si128((__m128i*)(ls + ((d3 + dst_off) & (SPU_LS_MASK & ~15u))), _mm_shuffle_epi8(o3, bswap32));

            o0 = _mm_castps_si128(_mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(d_in0, scale_d), bias_d)));
            o1 = _mm_castps_si128(_mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(d_in1, scale_d), bias_d)));
            o2 = _mm_castps_si128(_mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(d_in2, scale_d), bias_d)));
            o3 = _mm_castps_si128(_mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(d_in3, scale_d), bias_d)));

            __m128i q0 = _mm_shuffle_epi8(_mm_loadl_epi64((const __m128i*)(ls + (((s0 + src_off) & (SPU_LS_MASK & ~15u)) + off))), bswap16_4);
            __m128i q1 = _mm_shuffle_epi8(_mm_loadl_epi64((const __m128i*)(ls + (((s1 + src_off) & (SPU_LS_MASK & ~15u)) + off))), bswap16_4);
            __m128i q2 = _mm_shuffle_epi8(_mm_loadl_epi64((const __m128i*)(ls + (((s2 + src_off) & (SPU_LS_MASK & ~15u)) + off))), bswap16_4);
            __m128i q3 = _mm_shuffle_epi8(_mm_loadl_epi64((const __m128i*)(ls + (((s3 + src_off) & (SPU_LS_MASK & ~15u)) + off))), bswap16_4);
            last_i0 = _mm_cvtepi16_epi32(q0);
            last_i1 = _mm_cvtepi16_epi32(q1);
            last_i2 = _mm_cvtepi16_epi32(q2);
            last_i3 = _mm_cvtepi16_epi32(q3);

            last_src_off = src_off;
            src_off += r19_0;
            dst_off += cur_dstep;
            cur_dstep = next_dstep;
            next_dstep = d_step2;
            iters++;
            if (src_off == 0) break;
            d_in0 = _mm256_cvtepi32_pd(last_i0);
            d_in1 = _mm256_cvtepi32_pd(last_i1);
            d_in2 = _mm256_cvtepi32_pd(last_i2);
            d_in3 = _mm256_cvtepi32_pd(last_i3);
        }
    }

    /* Reconstruct exact 4-lane SPU exit registers once after the loop */
    for (int k = 0; k < 4; k++) {
        r31._u32[k] += iters * r19._u32[k];
        if (iters == 1u) {
            r27._u32[k] += r30._u32[k];
        } else {
            r27._u32[k] += r30._u32[k] + r28._u32[k] + (iters - 2u) * r10._u32[k];
        }
    }
    if (iters == 1u) { r58 = r28; r30 = r28; r28 = r10; }
    else             { r58 = r10; r30 = r10; r28 = r10; }

    __m128 c0 = _mm256_cvtpd_ps(d_in0);
    __m128 c1 = _mm256_cvtpd_ps(d_in1);
    memcpy(&r54, &c0, 16);
    memcpy(&r55, &c1, 16);
    r56 = spu_ls_read128(ctx, s2 + last_src_off);
    r57 = spu_ls_read128(ctx, s3 + last_src_off);
    p0 = _mm_slli_epi32(last_i0, 16);
    p1 = _mm_slli_epi32(last_i1, 16);
    p2 = _mm_slli_epi32(last_i2, 16);
    p3 = _mm_slli_epi32(last_i3, 16);

    (void)r19_0;
    memcpy(&r40, &o0, 16); memcpy(&r41, &o1, 16); memcpy(&r42, &o2, 16); memcpy(&r43, &o3, 16);
    memcpy(&r44, &p0, 16); memcpy(&r45, &p1, 16); memcpy(&r46, &p2, 16); memcpy(&r47, &p3, 16);

    ctx->gpr[27] = r27; ctx->gpr[28] = r28; ctx->gpr[30] = r30; ctx->gpr[31] = r31;
    ctx->gpr[40] = r40; ctx->gpr[41] = r41; ctx->gpr[42] = r42; ctx->gpr[43] = r43;
    ctx->gpr[44] = r44; ctx->gpr[45] = r45; ctx->gpr[46] = r46; ctx->gpr[47] = r47;
    ctx->gpr[54] = r54; ctx->gpr[55] = r55; ctx->gpr[56] = r56; ctx->gpr[57] = r57;
    ctx->gpr[58] = r58;
    ctx->steps += iters;
}

int gt5p_native_w4_9500(spu_context* ctx)
{
    if (!nw4u_enabled() || ctx->int_enable) return 0;
    if ((ctx->gpr[23]._u32[0] & 0x3FFFCu) != 0x9500u) return 0;
    if (!spu_ib_direct_ok(ctx, 0x9500u, 0x9500u)) return 0;
    uint32_t off = 0;
    const int kind = nw4u_classify_r21(ctx->gpr[21], &off);
    if (!kind) return 0;
    nw4u_9500_avx2(ctx, kind, off);
    return 1;
}
