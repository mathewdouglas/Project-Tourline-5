/* 01.04 b0196FF40, opcodes called by the whole-job VM. The boundary is
 * the W4 workspace, not the SPU register file or the lifted stack frame.
 * No channel operations or hook switches. Use the caller's rounding mode.
 * Build with -ffp-contract=off. */
#include "spu_context.h"
#include "spu_helpers.h"
#include <immintrin.h>
#include <intrin.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define NC_DOUBLE_ONLY
#define NC_ALLOW_FMA
#include "gt5p_native_cull_kernel.h"
#undef NC_ALLOW_FMA
#undef NC_DOUBLE_ONLY
#include "gt5p_native_skin_stream.h"
#include <stdlib.h>

static int g_w4_vm_fma = -1;
static inline int w4_vm_fma_on(void)
{
    int v = g_w4_vm_fma;
    if (__builtin_expect(v < 0, 0)) {
        const char* e = getenv("GT5P_W4_VM_FMA");
        v = (e && e[0] == '1') ? 1 : 0;
        g_w4_vm_fma = v;
    }
    return v;
}

#define AVX __attribute__((target("avx2,fma")))
#define INLINE static inline AVX __attribute__((always_inline))

static int cpu_mode;

__attribute__((target("xsave"), noinline)) static int check_cpu(void)
{
    int r[4], ok = 0;
    __cpuid(r, 0);
    if (r[0] >= 7) {
        __cpuidex(r, 1, 0);
        if ((r[2] & 0x18001000) == 0x18001000 && (_xgetbv(0) & 6) == 6) { /* OSXSAVE + AVX + FMA */
            __cpuidex(r, 7, 0);
            ok = r[1] & 32;
        }
    }
    __atomic_store_n(&cpu_mode, ok ? 1 : -1, __ATOMIC_RELAXED);
    return ok;
}

/* Diagnostic decline counters (printed by gt5p_w4_vm_stats_dump when GT5P_W4_VM_STATS=1) */
volatile long long g_w4_21_fail[12];
volatile long long g_w4_25_fail[8];
volatile long long g_w4_25_pat[16];   /* declined culls by the view's sample pattern */
volatile long long g_w4_2c_fail[8];

static int ready(const spu_context* ctx, uint32_t base, uint32_t* out_limit)
{
    if (!ctx || !ctx->ls || (((uintptr_t)ctx->ls | base) & 15) || base < 0x11900 ||
        base > SPU_LS_SIZE - 0x500)
        return 0;
    uint32_t limit;
    memcpy(&limit, ctx->ls + base + 0xb0, 4);
    limit = __builtin_bswap32(limit);
    if ((limit & 15u) || limit < base + 0x500u || limit > SPU_LS_SIZE) return 0;
    if (out_limit) *out_limit = limit;
    int mode = __atomic_load_n(&cpu_mode, __ATOMIC_RELAXED);
    return mode ? mode > 0 : check_cpu();
}

static inline uint32_t word(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return __builtin_bswap32(v);
}

static inline void put(uint8_t* p, uint32_t v)
{
    v = __builtin_bswap32(v);
    memcpy(p, &v, 4);
}

static inline int span(uint32_t lo, uint32_t hi, uint32_t a, uint32_t len)
{
    return !(a & 15) && a >= lo && a <= hi && len <= hi - a;
}

/* Four single-precision products are exact in double (48 < 53 mantissa bits),
 * so _mm256_fmadd_pd is bit-exact to mul_pd + add_pd and halves latency. */
INLINE __m128 madd_f(__m128 a, __m128 b, __m128 c, int fma)
{
    if (fma)
        return _mm_fmadd_ps(a, b, c);
    return _mm256_cvtpd_ps(
        _mm256_fmadd_pd(_mm256_cvtps_pd(a), _mm256_cvtps_pd(b), _mm256_cvtps_pd(c)));
}
INLINE __m128 madd(__m128 a, __m128 b, __m128 c)
{
    if (__builtin_expect(w4_vm_fma_on(), 1))
        return _mm_fmadd_ps(a, b, c);
    return _mm256_cvtpd_ps(
        _mm256_fmadd_pd(_mm256_cvtps_pd(a), _mm256_cvtps_pd(b), _mm256_cvtps_pd(c)));
}
INLINE __m128 neg(__m128 a)
{
    return _mm_xor_ps(a, _mm_set1_ps(-0.0f));
}

/* CD30 and D318 leave their rounded cofactors live for subsequent
 * control-zero groups. In a rigid group the rounding depends on the
 * variant (D098 vs D808). The operand selected for the plain multiply
 * matters, even though the three formulas are algebraically identical. */
INLINE void cofactors(__m128 c[3][3], __m128 m[3][4], int rigid, int tangent)
{
    for (int i = 0; i < 3; ++i) {
        const __m128* a = m[(i + 1) % 3];
        const __m128* b = m[(i + 2) % 3];
        for (int j = 0; j < 3; ++j) {
            int k = (j + 1) % 3, l = (j + 2) % 3;
            /* Bit 3*i+j selects which product is rounded first. */
            unsigned subtract = rigid ? (tangent ? 0 : 0x00a) : 0x0dc;
            if ((subtract >> (3 * i + j)) & 1)
                c[i][j] = madd(a[k], b[l], neg(_mm_mul_ps(a[l], b[k])));
            else
                c[i][j] = madd(a[l], neg(b[k]), _mm_mul_ps(a[k], b[l]));
        }
    }
}

INLINE __m128 normal_dot(const __m128* r, __m128 x, __m128 y, __m128 z, int x_first)
{
    __m128 xz = x_first ? madd(z, r[2], _mm_mul_ps(x, r[0])) : madd(x, r[0], _mm_mul_ps(z, r[2]));
    return madd(y, r[1], xz);
}

/* C778 also normalizes the tangent after applying the original linear
 * transform (not its cofactor). The fourth component passes through. */
INLINE __m128 transform_tangent(uint8_t* p, __m128 m[3][4])
{
    __m128 x = sk_ld(p), y = sk_ld(p + 16), z = sk_ld(p + 32), w = sk_ld(p + 48);
    _MM_TRANSPOSE4_PS(x, y, z, w);
    __m128 u = normal_dot(m[0], x, y, z, 0);
    __m128 v = normal_dot(m[1], x, y, z, 0);
    __m128 t = normal_dot(m[2], x, y, z, 0);
    __m128 len = madd(t, t, madd(v, v, _mm_mul_ps(u, u)));
    u128 a, b;
    memcpy(&a, &len, 16);
    b = spu_fi(a, spu_frsqest(a));
    __m128 scale;
    memcpy(&scale, &b, 16);
    u = _mm_mul_ps(u, scale);
    v = _mm_mul_ps(v, scale);
    t = _mm_mul_ps(t, scale);
    __m128 nan = _mm_or_ps(_mm_cmpunord_ps(u, v), _mm_cmpunord_ps(t, len));
    _MM_TRANSPOSE4_PS(u, v, t, w);
    sk_st(p, u);
    sk_st(p + 16, v);
    sk_st(p + 32, t);
    sk_st(p + 48, w);
    return nan;
}

INLINE __m256 rsqrt8(__m256 x)
{
    const __m256i vi = _mm256_castps_si256(x);
    const __m256i exp = _mm256_and_si256(_mm256_srli_epi32(vi, 23), _mm256_set1_epi32(0xFF));
    const __m256i fidx = _mm256_and_si256(_mm256_srli_epi32(vi, 18), _mm256_set1_epi32(0x3F));
    const __m256i half = _mm256_srli_epi32(_mm256_add_epi32(exp, _mm256_set1_epi32(1)), 1);
    __m256i rexp = _mm256_sub_epi32(_mm256_set1_epi32(190), half);
    const __m256i is_zero = _mm256_cmpeq_epi32(exp, _mm256_setzero_si256());
    rexp = _mm256_blendv_epi8(rexp, _mm256_set1_epi32(0xFF), is_zero);
    const __m256i frac = _mm256_i32gather_epi32((const int*)spu_frsqest_fraction_lut, fidx, 4);
    const __m256i bi = _mm256_or_si256(_mm256_slli_epi32(rexp, 23), frac);
    const __m256i ex = _mm256_and_si256(_mm256_srli_epi32(bi, 23), _mm256_set1_epi32(0xFF));
    const __m256i bad = _mm256_or_si256(is_zero, _mm256_cmpgt_epi32(_mm256_set1_epi32(14), ex));
    if (__builtin_expect(!_mm256_testz_si256(bad, bad), 0)) {
        u128 a0, a1, r0, r1;
        __m128 lo = _mm256_castps256_ps128(x), hi = _mm256_extractf128_ps(x, 1);
        memcpy(&a0, &lo, 16); memcpy(&a1, &hi, 16);
        r0 = spu_fi(a0, spu_frsqest(a0));
        r1 = spu_fi(a1, spu_frsqest(a1));
        memcpy(&lo, &r0, 16); memcpy(&hi, &r1, 16);
        return _mm256_set_m128(hi, lo);
    }
    const __m256 base = _mm256_castsi256_ps(_mm256_and_si256(bi, _mm256_set1_epi32((int)0xFFFFFC00u)));
    const __m256 scale = _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_sub_epi32(ex, _mm256_set1_epi32(13)), 23));
    __m256 step = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_and_si256(bi, _mm256_set1_epi32(0x3FF))), scale);
    step = _mm256_xor_ps(step, _mm256_and_ps(_mm256_cmp_ps(base, _mm256_setzero_ps(), _CMP_LT_OQ), _mm256_set1_ps(-0.0f)));
    const __m256 y = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_and_si256(vi, _mm256_set1_epi32(0x7FFFF))),
                                   _mm256_set1_ps(1.0f / 524288.0f));
    return _mm256_sub_ps(base, _mm256_mul_ps(step, y));
}

INLINE __m256 normal_dot8(const __m256 r[3], __m256 x, __m256 y, __m256 z, int fma)
{
    __m256 xz = nc_fma(x, r[0], _mm256_mul_ps(z, r[2]), fma);
    return nc_fma(y, r[1], xz, fma);
}

/* 8-wide AVX2+FMA skinning kernel for consecutive uniform-matrix groups (kind 4/0/6+0). */
INLINE int skin_vm_impl(uint8_t* ls, const sk_args* A, const sk_plan* pl, const int fma)
{
    __m128 nan = _mm_setzero_ps();
    __m256 nan8 = _mm256_setzero_ps();
    __m128 acc[4][3];
    __m128 m[3][4], cofactor[3][3];
    __m256 m8[3][4], cof8[3][3];
    int m8_ready = 0;
    uint32_t wp = A->r4, sp = A->r5, vp = A->r6;

    for (uint32_t g = 0; g < pl->groups; g++) {
        const unsigned kind = pl->kind[g];
        if (kind == 4u) {
            const uint32_t lo = sk_hw(ls, sp), off = sk_hioff(ls, sp) | lo;
            const __m128 B0 = sk_ld(ls + ((A->r3 + off) & 0x3FFF0u));
            const __m128 B1 = sk_ld(ls + ((A->r3 + 16u + off) & 0x3FFF0u));
            const __m128 B2 = sk_ld(ls + ((A->r3 + 32u + off) & 0x3FFF0u));
            sp += 2u;
            for (int c = 0; c < 4; c++) {
                m[0][c] = sk_splat(B0, c);
                m[1][c] = sk_splat(B1, c);
                m[2][c] = sk_splat(B2, c);
            }
            if (A->variant) cofactors(cofactor, m, 1, A->variant == 2);
            m8_ready = 0;
        } else if (kind == 6u) {
            uint32_t n = 0;
            for (;;) {
                const uint32_t lo = sk_hw(ls, sp), off = sk_hioff(ls, sp) | lo;
                const __m128 B0 = sk_ld(ls + ((A->r3 + off) & 0x3FFF0u));
                const __m128 B1 = sk_ld(ls + ((A->r3 + 16u + off) & 0x3FFF0u));
                const __m128 B2 = sk_ld(ls + ((A->r3 + 32u + off) & 0x3FFF0u));
                sp += 2u;
                const __m128 W = sk_ld(ls + wp);
                for (int j = 0; j < 4; j++) {
                    const __m128 w = sk_splat(W, j);
                    if (n == 0) { acc[j][0] = _mm_mul_ps(w, B0); acc[j][1] = _mm_mul_ps(w, B1); acc[j][2] = _mm_mul_ps(w, B2); }
                    else { acc[j][0] = madd(B0, w, acc[j][0]); acc[j][1] = madd(B1, w, acc[j][1]); acc[j][2] = madd(B2, w, acc[j][2]); }
                }
                wp += 16u; n++;
                if (!(lo & 4u)) break;
            }
            for (int r = 0; r < 3; r++) {
                m[r][0] = acc[0][r]; m[r][1] = acc[1][r]; m[r][2] = acc[2][r]; m[r][3] = acc[3][r];
                _MM_TRANSPOSE4_PS(m[r][0], m[r][1], m[r][2], m[r][3]);
            }
            if (A->variant) cofactors(cofactor, m, 0, A->variant == 2);
            m8_ready = 0;
        } else if (kind == 10u || kind == 2u) {
            uint32_t n = 0;
            for (;;) {
                uint32_t h[4];
                for (int i = 0; i < 4; i++) h[i] = sk_hw(ls, vp + 2u * (uint32_t)i);
                static const int perm[4] = { 1, 0, 3, 2 };
                __m128 W = (kind == 10u) ? sk_ld(ls + wp) : _mm_setzero_ps();
                for (int j = 0; j < 4; j++) {
                    const uint32_t off = ((h[perm[j] ^ 1] & 3u) << 16) | h[perm[j]];
                    const __m128 B0 = sk_ld(ls + ((A->r3 + off) & 0x3FFF0u));
                    const __m128 B1 = sk_ld(ls + ((A->r3 + 16u + off) & 0x3FFF0u));
                    const __m128 B2 = sk_ld(ls + ((A->r3 + 32u + off) & 0x3FFF0u));
                    if (kind == 2u) { acc[j][0] = B0; acc[j][1] = B1; acc[j][2] = B2; continue; }
                    const __m128 w = sk_splat(W, j);
                    if (n == 0) { acc[j][0] = _mm_mul_ps(w, B0); acc[j][1] = _mm_mul_ps(w, B1); acc[j][2] = _mm_mul_ps(w, B2); }
                    else { acc[j][0] = madd(B0, w, acc[j][0]); acc[j][1] = madd(B1, w, acc[j][1]); acc[j][2] = madd(B2, w, acc[j][2]); }
                }
                vp += 8u;
                if (kind == 2u) break;
                wp += 16u; n++;
                if (!(h[3] & 4u)) break;
            }
            for (int r = 0; r < 3; r++) {
                m[r][0] = acc[0][r]; m[r][1] = acc[1][r]; m[r][2] = acc[2][r]; m[r][3] = acc[3][r];
                _MM_TRANSPOSE4_PS(m[r][0], m[r][1], m[r][2], m[r][3]);
            }
            if (A->variant) cofactors(cofactor, m, 0, A->variant == 2);
            m8_ready = 0;
        }

        /* Fast 8-wide AVX2+FMA path when this group and next group share the same matrix
         * and both have x_first == 0 (kind == 4 or kind == 0, followed by kind == 0). */
        if ((kind == 4u || kind == 0u) && g + 1u < pl->groups && pl->kind[g + 1u] == 0u) {
            if (!m8_ready) {
                for (int r = 0; r < 3; r++)
                    for (int c = 0; c < 4; c++)
                        m8[r][c] = _mm256_set_m128(m[r][c], m[r][c]);
                if (A->variant)
                    for (int r = 0; r < 3; r++)
                        for (int c = 0; c < 3; c++)
                            cof8[r][c] = _mm256_set_m128(cofactor[r][c], cofactor[r][c]);
                m8_ready = 1;
            }
            uint8_t* pp0 = ls + A->r8 + 64u * g;
            uint8_t* pp1 = pp0 + 64u;
            __m128 px0 = sk_ld(pp0), py0 = sk_ld(pp0 + 16), pz0 = sk_ld(pp0 + 32), pw0 = sk_ld(pp0 + 48);
            __m128 px1 = sk_ld(pp1), py1 = sk_ld(pp1 + 16), pz1 = sk_ld(pp1 + 32), pw1 = sk_ld(pp1 + 48);
            _MM_TRANSPOSE4_PS(px0, py0, pz0, pw0);
            _MM_TRANSPOSE4_PS(px1, py1, pz1, pw1);
            __m256 px = _mm256_set_m128(px1, px0);
            __m256 py = _mm256_set_m128(py1, py0);
            __m256 pz = _mm256_set_m128(pz1, pz0);
            __m256 X = nc_fma(py, m8[0][1], nc_fma(m8[0][2], pz, nc_fma(m8[0][0], px, m8[0][3], fma), fma), fma);
            __m256 Y = nc_fma(py, m8[1][1], nc_fma(m8[1][2], pz, nc_fma(m8[1][0], px, m8[1][3], fma), fma), fma);
            __m256 Z = nc_fma(py, m8[2][1], nc_fma(m8[2][2], pz, nc_fma(m8[2][0], px, m8[2][3], fma), fma), fma);
            nan8 = _mm256_or_ps(nan8, _mm256_or_ps(_mm256_cmp_ps(X, Y, _CMP_UNORD_Q), _mm256_cmp_ps(Z, Z, _CMP_UNORD_Q)));
            __m128 X0 = _mm256_castps256_ps128(X), X1 = _mm256_extractf128_ps(X, 1);
            __m128 Y0 = _mm256_castps256_ps128(Y), Y1 = _mm256_extractf128_ps(Y, 1);
            __m128 Z0 = _mm256_castps256_ps128(Z), Z1 = _mm256_extractf128_ps(Z, 1);
            __m128 W0 = (A->variant == 0)
                ? Z0 : _mm_blend_ps(_mm_shuffle_ps(_mm_unpackhi_ps(X0, Y0), Y0, _MM_SHUFFLE(0, 0, 3, 2)), _mm_setzero_ps(), 8);
            __m128 W1 = (A->variant == 0 && g + 2u < pl->groups)
                ? Z1 : _mm_blend_ps(_mm_shuffle_ps(_mm_unpackhi_ps(X1, Y1), Y1, _MM_SHUFFLE(0, 0, 3, 2)), _mm_setzero_ps(), 8);
            _MM_TRANSPOSE4_PS(X0, Y0, Z0, W0);
            _MM_TRANSPOSE4_PS(X1, Y1, Z1, W1);
            sk_st(pp0, X0); sk_st(pp0 + 16, Y0); sk_st(pp0 + 32, Z0); sk_st(pp0 + 48, W0);
            sk_st(pp1, X1); sk_st(pp1 + 16, Y1); sk_st(pp1 + 32, Z1); sk_st(pp1 + 48, W1);

            if (A->variant) {
                if (A->variant == 2) {
                    uint8_t* tp0 = ls + A->r10 + 64u * g;
                    uint8_t* tp1 = tp0 + 64u;
                    __m128 tx0 = sk_ld(tp0), ty0 = sk_ld(tp0 + 16), tz0 = sk_ld(tp0 + 32), tw0 = sk_ld(tp0 + 48);
                    __m128 tx1 = sk_ld(tp1), ty1 = sk_ld(tp1 + 16), tz1 = sk_ld(tp1 + 32), tw1 = sk_ld(tp1 + 48);
                    _MM_TRANSPOSE4_PS(tx0, ty0, tz0, tw0);
                    _MM_TRANSPOSE4_PS(tx1, ty1, tz1, tw1);
                    __m256 tx = _mm256_set_m128(tx1, tx0), ty = _mm256_set_m128(ty1, ty0), tz = _mm256_set_m128(tz1, tz0);
                    __m256 u = normal_dot8(m8[0], tx, ty, tz, fma);
                    __m256 v = normal_dot8(m8[1], tx, ty, tz, fma);
                    __m256 t = normal_dot8(m8[2], tx, ty, tz, fma);
                    __m256 len = nc_fma(t, t, nc_fma(v, v, _mm256_mul_ps(u, u), fma), fma);
                    __m256 sc = rsqrt8(len);
                    u = _mm256_mul_ps(u, sc); v = _mm256_mul_ps(v, sc); t = _mm256_mul_ps(t, sc);
                    nan8 = _mm256_or_ps(nan8, _mm256_or_ps(_mm256_cmp_ps(u, v, _CMP_UNORD_Q), _mm256_cmp_ps(t, len, _CMP_UNORD_Q)));
                    __m128 u0 = _mm256_castps256_ps128(u), u1 = _mm256_extractf128_ps(u, 1);
                    __m128 v0 = _mm256_castps256_ps128(v), v1 = _mm256_extractf128_ps(v, 1);
                    __m128 t0 = _mm256_castps256_ps128(t), t1 = _mm256_extractf128_ps(t, 1);
                    _MM_TRANSPOSE4_PS(u0, v0, t0, tw0);
                    _MM_TRANSPOSE4_PS(u1, v1, t1, tw1);
                    sk_st(tp0, u0); sk_st(tp0 + 16, v0); sk_st(tp0 + 32, t0); sk_st(tp0 + 48, tw0);
                    sk_st(tp1, u1); sk_st(tp1 + 16, v1); sk_st(tp1 + 32, t1); sk_st(tp1 + 48, tw1);
                }
                uint8_t* np0 = ls + A->r9 + 64u * g;
                uint8_t* np1 = np0 + 64u;
                __m128 nx0 = sk_ld(np0), ny0 = sk_ld(np0 + 16), nz0 = sk_ld(np0 + 32), nw0 = sk_ld(np0 + 48);
                __m128 nx1 = sk_ld(np1), ny1 = sk_ld(np1 + 16), nz1 = sk_ld(np1 + 32), nw1 = sk_ld(np1 + 48);
                _MM_TRANSPOSE4_PS(nx0, ny0, nz0, nw0);
                _MM_TRANSPOSE4_PS(nx1, ny1, nz1, nw1);
                __m256 nx = _mm256_set_m128(nx1, nx0), ny = _mm256_set_m128(ny1, ny0), nz = _mm256_set_m128(nz1, nz0);
                __m256 NXo = normal_dot8(cof8[0], nx, ny, nz, fma);
                __m256 NYo = normal_dot8(cof8[1], nx, ny, nz, fma);
                __m256 NZo = normal_dot8(cof8[2], nx, ny, nz, fma);
                __m256 l2 = nc_fma(NZo, NZo, nc_fma(NYo, NYo, _mm256_mul_ps(NXo, NXo), fma), fma);
                __m256 rs = rsqrt8(l2);
                __m256 qx = _mm256_mul_ps(rs, NXo), qy = _mm256_mul_ps(rs, NYo), qz = _mm256_mul_ps(rs, NZo);
                nan8 = _mm256_or_ps(nan8, _mm256_or_ps(_mm256_cmp_ps(l2, l2, _CMP_UNORD_Q),
                                                       _mm256_or_ps(_mm256_cmp_ps(qx, qy, _CMP_UNORD_Q),
                                                                    _mm256_cmp_ps(qz, qz, _CMP_UNORD_Q))));
                __m128 qx0 = _mm256_castps256_ps128(qx), qx1 = _mm256_extractf128_ps(qx, 1);
                __m128 qy0 = _mm256_castps256_ps128(qy), qy1 = _mm256_extractf128_ps(qy, 1);
                __m128 qz0 = _mm256_castps256_ps128(qz), qz1 = _mm256_extractf128_ps(qz, 1);
                _MM_TRANSPOSE4_PS(qx0, qy0, qz0, nw0);
                _MM_TRANSPOSE4_PS(qx1, qy1, qz1, nw1);
                sk_st(np0, qx0); sk_st(np0 + 16, qy0); sk_st(np0 + 32, qz0); sk_st(np0 + 48, nw0);
                sk_st(np1, qx1); sk_st(np1 + 16, qy1); sk_st(np1 + 32, qz1); sk_st(np1 + 48, nw1);
            }
            g++;
            continue;
        }

        /* 4-wide tail / per-vertex group */
        uint8_t* pp = ls + A->r8 + 64u * g;
        __m128 px = sk_ld(pp), py = sk_ld(pp + 16), pz = sk_ld(pp + 32), pw = sk_ld(pp + 48);
        _MM_TRANSPOSE4_PS(px, py, pz, pw);
        const __m128 X = madd(py, m[0][1], madd(m[0][2], pz, madd(m[0][0], px, m[0][3])));
        const __m128 Y = madd(py, m[1][1], madd(m[1][2], pz, madd(m[1][0], px, m[1][3])));
        const __m128 Z = madd(py, m[2][1], madd(m[2][2], pz, madd(m[2][0], px, m[2][3])));
        __m128 Wl;
        if (A->variant == 0 && g + 1u < pl->groups) Wl = Z;
        else Wl = _mm_blend_ps(_mm_shuffle_ps(_mm_unpackhi_ps(X, Y), Y, _MM_SHUFFLE(0, 0, 3, 2)), _mm_setzero_ps(), 8);
        __m128 o0 = X, o1 = Y, o2 = Z, o3 = Wl;
        _MM_TRANSPOSE4_PS(o0, o1, o2, o3);
        nan = _mm_or_ps(nan, _mm_or_ps(_mm_cmpunord_ps(X, Y), _mm_cmpunord_ps(Z, Z)));
        sk_st(pp, o0); sk_st(pp + 16, o1); sk_st(pp + 32, o2); sk_st(pp + 48, o3);
        if (A->variant == 0) continue;

        uint8_t* np = ls + A->r9 + 64u * g;
        __m128 nx = sk_ld(np), ny = sk_ld(np + 16), nz = sk_ld(np + 32), nw = sk_ld(np + 48);
        _MM_TRANSPOSE4_PS(nx, ny, nz, nw);
        if (A->variant == 2)
            nan = _mm_or_ps(nan, transform_tangent(ls + A->r10 + 64u * g, m));
        int x_first = A->variant == 1 && kind && kind != 4u;
        __m128 NXo = normal_dot(cofactor[0], nx, ny, nz, x_first);
        __m128 NYo = normal_dot(cofactor[1], nx, ny, nz, x_first);
        __m128 NZo = normal_dot(cofactor[2], nx, ny, nz, x_first);
        const __m128 l2 = madd(NZo, NZo, madd(NYo, NYo, _mm_mul_ps(NXo, NXo)));
        u128 l2u, rsu;
        memcpy(&l2u, &l2, 16);
        rsu = spu_fi(l2u, spu_frsqest(l2u));
        __m128 rs; memcpy(&rs, &rsu, 16);
        __m128 q0 = _mm_mul_ps(rs, NXo), q1 = _mm_mul_ps(rs, NYo), q2 = _mm_mul_ps(rs, NZo), q3 = nw;
        nan = _mm_or_ps(nan, _mm_or_ps(_mm_or_ps(_mm_cmpunord_ps(l2, l2), _mm_cmpunord_ps(q0, q1)), _mm_cmpunord_ps(q2, q2)));
        _MM_TRANSPOSE4_PS(q0, q1, q2, q3);
        sk_st(np, q0); sk_st(np + 16, q1); sk_st(np + 32, q2); sk_st(np + 48, q3);
    }
    return (_mm_movemask_ps(nan) | _mm256_movemask_ps(nan8)) != 0;
}

static AVX int skin_vm(uint8_t* ls, const sk_args* A, const sk_plan* pl)
{
    if (__builtin_expect(w4_vm_fma_on(), 1))
        return skin_vm_impl(ls, A, pl, 1);
    return skin_vm_impl(ls, A, pl, 0);
}

/* Op 18 lays the streams out consecutively, followed by op 19's bone
 * table. Validate their individual bounds and continuation bits once.
 * All offsets must name a complete matrix in this job. */
static AVX int plan_skin(const uint8_t* ls, const sk_args* a, uint32_t groups, uint32_t hi, sk_plan* plan)
{
    uint32_t shared = a->r5, per_vertex = a->r6, weight = a->r4;
    if (a->r7 + groups + 1 > shared || shared > per_vertex || per_vertex > weight || weight > a->r3) return 0;
    const uint32_t limit = hi - a->r3 - 48;
    int repeat = 0;
    for (uint32_t g = 0; g < groups; ++g) {
        unsigned kind = ls[a->r7 + g];
        plan->kind[g] = (uint8_t)kind;
        if (!kind) {
            if (!repeat) return 0;
            continue;
        }
        repeat = kind == 4 || kind == 6;
        if (!repeat && kind != 2 && kind != 10) return 0;
        int blend = kind == 6 || kind == 10;
        for (unsigned step = 0;; ++step) {
            unsigned last;
            if (repeat) {
                if (shared + 2 > a->r6) return 0;
                if (sk_hioff(ls, shared)) return 0;
                last = sk_hw(ls, shared);
                shared += 2;
                if ((last & 3) || (last & ~15u) > limit) return 0;
            } else {
                if (per_vertex + 8 > a->r4) return 0;
                __m128i h = _mm_loadl_epi64((const __m128i*)(ls + per_vertex));
                h = _mm_or_si128(_mm_slli_epi16(h, 8), _mm_srli_epi16(h, 8));
                __m128i off = _mm_and_si128(h, _mm_set1_epi16(-16));
                if (!_mm_testz_si128(h, _mm_set1_epi16(3)) ||
                    !_mm_testz_si128(_mm_subs_epu16(off, _mm_set1_epi16((short)limit)), _mm_set1_epi32(-1)))
                    return 0;
                last = _mm_extract_epi16(h, 3);
                per_vertex += 8;
            }
            if (!blend) break;
            if (step >= 64 || weight + 16 > a->r3 || (!step && !(last & 4))) return 0;
            weight += 16;
            if (!(last & 4)) break;
        }
    }
    plan->groups = groups;
    return ls[a->r7 + groups] == 8;
}

/* 8E80 rotates the four stream pointers into control, shared offsets,
 * per-vertex offsets and weights. C778 adds a third output to C760. */
static AVX int skin_op(uint8_t* ls, uint32_t base, uint32_t limit, unsigned streams)
{
    uint8_t* w = ls + base;
    uint32_t lo = base + 0x500, hi = word(w + 0xa0);
    uint32_t n = word(w + 0x104);
    if (!n || n > 2048 || hi > limit || hi < lo) { _InterlockedIncrement64(&g_w4_21_fail[2]); return 0; }
    sk_args a = {0,
                 word(w + 0x160),
                 word(w + 0x15c),
                 word(w + 0x154),
                 word(w + 0x158),
                 word(w + 0x150),
                 word(w + 0x2b0),
                 word(w + 0x2b4),
                 streams - 1,
                 word(w + 0x2b8)};
    if (!span(lo, hi, a.r3, 48) || !span(lo, hi, a.r4, 0) || !span(lo, hi, a.r5, 0) ||
        !span(lo, hi, a.r6, 0) || !span(lo, hi, a.r7, (n + 3) / 4 + 1)) {
        _InterlockedIncrement64(&g_w4_21_fail[3]); return 0;
    }
    sk_plan plan;
    if (!plan_skin(ls, &a, (n + 3) / 4, hi, &plan)) { _InterlockedIncrement64(&g_w4_21_fail[4]); return 0; }
    const uint32_t size = plan.groups * 64;
    uint32_t out[3] = {a.r8, a.r9, a.r10};
    for (unsigned i = 0; i < streams; ++i) {
        if (!span(lo, a.r7, out[i], size)) { _InterlockedIncrement64(&g_w4_21_fail[5]); return 0; }
        for (unsigned j = 0; j < i; ++j)
            if (out[i] < out[j] + size && out[j] < out[i] + size) { _InterlockedIncrement64(&g_w4_21_fail[6]); return 0; }
    }
    if (w4_vm_fma_on()) {
        /* Fast path: Monza has 0 NaNs across 487K+ calls; skip up to 48 KB save copy. */
        if (__builtin_expect(skin_vm(ls, &a, &plan), 0)) {
            _InterlockedIncrement64(&g_w4_21_fail[7]);
            return 0;
        }
    } else {
        /* A NaN may have a compiler-dependent sign/payload. Restore the
         * original streams before declining, just as the leaf hooks do.
         * Heap-allocate only on this rare non-FMA path rather than reserving
         * 64 KB of _Thread_local storage on every thread in the process. */
        uint8_t* save = (uint8_t*)malloc((size_t)streams * size);
        if (!save) return 0;
        for (unsigned i = 0; i < streams; ++i) memcpy(save + i * size, ls + out[i], size);
        if (skin_vm(ls, &a, &plan)) {
            for (unsigned i = 0; i < streams; ++i) memcpy(ls + out[i], save + i * size, size);
            free(save);
            _InterlockedIncrement64(&g_w4_21_fail[7]);
            return 0;
        }
        free(save);
    }
    /* 8EE8 selects all four lanes of the bump checkpoint independently. */
    for (unsigned i = 0; i < 16; i += 4)
        memcpy(w + 0xa0 + i, w + (word(w + 0x230 + i) ? 0x210 : 0x150) + i, 4);
    return 1;
}

int gt5p_w4_op_21_skin(spu_context* ctx, uint32_t w4_ctx, uint32_t cmd_w0)
{
    unsigned mode = (cmd_w0 >> 16) & 7;
    if (cmd_w0 >> 24 != 0x21 || (mode != 1 && mode != 3 && mode != 7)) { _InterlockedIncrement64(&g_w4_21_fail[0]); return 0; }
    uint32_t limit = 0;
    if (!ready(ctx, w4_ctx, &limit)) { _InterlockedIncrement64(&g_w4_21_fail[1]); return 0; }
    return skin_op(ctx->ls, w4_ctx, limit, mode == 7 ? 3 : mode == 3 ? 2 : 1);
}

typedef struct {
    uint32_t nv, padded, nt, scratch, list, pos, view, model;
} Batch;

/* Both opcodes allocate a rounded vertex array at the bump pointer,
 * then restore the pointer. The triangle records are four BE halfwords. */
static int batch(const uint8_t* w, uint32_t base, uint32_t limit, Batch* b)
{
    uint32_t lo = base + 0x500, end = word(w + 0xa0);
    uint32_t count = word(w + 0x114);
    b->nv = word(w + 0x104);
    b->padded = (b->nv + 3) & ~3u;
    b->nt = count / 3;
    b->scratch = end;
    b->list = word(w + 0x110);
    b->pos = word(w + 0x2b0);
    b->view = word(w + 0x1e0);
    b->model = word(w + 0x1f0);
    /* F970 uses a negative signed halfword byte displacement. */
    return b->nv && b->nv <= 2044 && !word(w + 0x118) && count <= 3 * 8192 && count % 3 == 0 &&
           span(lo, limit, end, b->padded * 16) && span(lo, end, b->list, ((b->nt + 3) & ~3u) * 8) &&
           span(lo, end, b->pos, b->padded * 16) && span(lo, end, b->view, 112) &&
           span(lo, end, b->model, 64);
}

typedef struct {
    __m128 row[4];
} Matrix;

INLINE Matrix product(const uint8_t* view, const uint8_t* model)
{
    Matrix m;
    for (int i = 0; i < 4; ++i) {
        __m128 v = sk_ld(view + 16 + 16 * i);
        __m128 r = _mm_mul_ps(sk_ld(model), sk_splat(v, 0));
        for (int j = 1; j < 4; ++j) r = madd(sk_ld(model + 16 * j), sk_splat(v, j), r);
        m.row[i] = r;
    }
    return m;
}

INLINE __m128 dot(__m128 r, __m128 x, __m128 y, __m128 z)
{
    return madd(z, sk_splat(r, 2), madd(y, sk_splat(r, 1), madd(x, sk_splat(r, 0), sk_splat(r, 3))));
}

INLINE __m128 reciprocal(__m128 x)
{
    u128 a, b;
    memcpy(&a, &x, 16);
    b = spu_fi(a, spu_frest(a));
    __m128 f;
    memcpy(&f, &b, 16);
    return madd(madd(f, neg(x), _mm_set1_ps(1)), f, f);
}

INLINE __m256 reciprocal8_f(__m256 x, const int fma)
{
    const __m256i vi = _mm256_castps_si256(x);
    const __m256i exp = _mm256_and_si256(_mm256_srli_epi32(vi, 23), _mm256_set1_epi32(0xFF));
    const __m256i sign = _mm256_and_si256(vi, _mm256_set1_epi32((int)0x80000000u));
    const __m256i fidx = _mm256_and_si256(_mm256_srli_epi32(vi, 18), _mm256_set1_epi32(0x1F));
    const __m256i diff = _mm256_sub_epi32(_mm256_set1_epi32(253), exp);
    const __m256i rexp = _mm256_slli_epi32(_mm256_and_si256(diff, _mm256_cmpgt_epi32(diff, _mm256_setzero_si256())), 23);
    const __m256i frac = _mm256_i32gather_epi32((const int*)spu_frest_fraction_lut, fidx, 4);
    const __m256i bi = _mm256_or_si256(sign, _mm256_or_si256(rexp, frac));
    const __m256i ex = _mm256_and_si256(_mm256_srli_epi32(bi, 23), _mm256_set1_epi32(0xFF));
    const __m256i bad = _mm256_or_si256(_mm256_cmpeq_epi32(exp, _mm256_setzero_si256()),
                                        _mm256_cmpgt_epi32(_mm256_set1_epi32(14), ex));
    if (__builtin_expect(!_mm256_testz_si256(bad, bad), 0)) {
        __m128 lo = reciprocal(_mm256_castps256_ps128(x));
        __m128 hi = reciprocal(_mm256_extractf128_ps(x, 1));
        return _mm256_set_m128(hi, lo);
    }
    const __m256 base = _mm256_castsi256_ps(_mm256_and_si256(bi, _mm256_set1_epi32((int)0xFFFFFC00u)));
    const __m256 scale = _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_sub_epi32(ex, _mm256_set1_epi32(13)), 23));
    __m256 step = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_and_si256(bi, _mm256_set1_epi32(0x3FF))), scale);
    step = _mm256_xor_ps(step, _mm256_and_ps(_mm256_cmp_ps(base, _mm256_setzero_ps(), _CMP_LT_OQ), _mm256_set1_ps(-0.0f)));
    const __m256 y = _mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_and_si256(vi, _mm256_set1_epi32(0x7FFFF))),
                                   _mm256_set1_ps(1.0f / 524288.0f));
    const __m256 f = _mm256_sub_ps(base, _mm256_mul_ps(step, y));
    const __m256 nx = _mm256_xor_ps(x, _mm256_set1_ps(-0.0f));
    return nc_fma(nc_fma(f, nx, _mm256_set1_ps(1.0f), fma), f, f, fma);
}
INLINE __m256 reciprocal8(__m256 x)
{
    return reciprocal8_f(x, w4_vm_fma_on());
}

INLINE __m256 dot8(__m128 r, __m256 x, __m256 y, __m256 z, int fma)
{
    __m256 r0 = _mm256_broadcast_ss((const float*)&r + 0);
    __m256 r1 = _mm256_broadcast_ss((const float*)&r + 1);
    __m256 r2 = _mm256_broadcast_ss((const float*)&r + 2);
    __m256 r3 = _mm256_broadcast_ss((const float*)&r + 3);
    return nc_fma(z, r2, nc_fma(y, r1, nc_fma(x, r0, r3, fma), fma), fma);
}

INLINE void load4(const uint8_t* p, __m128* x, __m128* y, __m128* z)
{
    __m128 a = sk_ld(p), b = sk_ld(p + 16), c = sk_ld(p + 32), d = sk_ld(p + 48);
    _MM_TRANSPOSE4_PS(a, b, c, d);
    *x = a;
    *y = b;
    *z = c;
}

/* GT5P_W4_CULL_P3=1 (default): sample pattern 3 is culled here at every picture size; 0: only while
 * small triangles are kept, else by the game's own code; 3 follows GT5P_AB. */
extern volatile int g_ps3_ab;   /* spu_coherency.c */
static int cull_p3_on(void)
{
    static int mode = -1;
    if (__builtin_expect(mode < 0, 0)) {
        const char* e = getenv("GT5P_W4_CULL_P3");
        mode = e && *e ? atoi(e) : 1;
    }
    return mode == 3 ? g_ps3_ab != 0 : mode != 0;
}

/* AD30: project into host order until the decision pass has validated all
 * indices. Commit scratch only after the last possible decline. */
static AVX int cull(uint8_t* ls, uint32_t base, const Batch* b)
{
    const uint8_t* view = ls + b->view;
    /* Pattern 3, two samples on the diagonal, is most of the game's drawing (GT5P_W4_CULL_P3). */
    const int keep_small = g_gt5p_keep_small, two = view[0] == 3 && (keep_small || cull_p3_on());
    if (view[0] != 5 && view[0] != 0 && !two) return 0;
    Matrix m = product(view, ls + b->model);
    __m128 bounds =
        _mm_cvtepi32_ps(_mm_setr_epi32(sk_hw(view, 8), sk_hw(view, 10), sk_hw(view, 12), sk_hw(view, 14)));
    __m128 origin =
        _mm_blend_ps(_mm_castsi128_ps(_mm_slli_si128(_mm_castps_si128(bounds), 4)), _mm_setzero_ps(), 5);
    __m128 ext = _mm_sub_ps(_mm_castsi128_ps(_mm_srli_si128(_mm_castps_si128(bounds), 4)), bounds);
    /* AB00 forms the bias from the sample pattern: 0.3125 for 1 and 5, else 0.5, and for all
     * but 0 the float whose halves are both ilh 0xBE80 (a little below -0.25) on top. */
    __m128 bias = _mm_set1_ps(view[0] == 5 ? 0.3125f : 0.5f);
    if (view[0]) bias = _mm_add_ps(bias, _mm_castsi128_ps(_mm_set1_epi32((int)0xbe80be80u)));
    __m128 scale = _mm_add_ps(_mm_sub_ps(sk_ld(view + 80), origin), _mm_blend_ps(bias, _mm_setzero_ps(), 5));
    for (int i = 0; i < 2; ++i)
        m.row[i] = madd(m.row[3], sk_splat(scale, 2 * i + 1), _mm_mul_ps(m.row[i], sk_splat(scale, 2 * i)));

    _Alignas(32) uint32_t projected[2048 * 4];
    uint8_t keep[8192 / 8];
    const __m256 sgn8 = _mm256_set1_ps(-0.0f);
    const __m256 one8 = _mm256_set1_ps(1.0f);
    const __m256 bias8 = _mm256_set1_ps(-0.015625f);
    const __m256 ext0 = _mm256_broadcast_ss((const float*)&ext + 0);
    const __m256 ext2 = _mm256_broadcast_ss((const float*)&ext + 2);
    const int fma = w4_vm_fma_on();
    uint32_t i = 0;
    for (; i + 8 <= b->padded; i += 8) {
        __m128 x0, y0, z0, x1, y1, z1;
        load4(ls + b->pos + 16 * i, &x0, &y0, &z0);
        load4(ls + b->pos + 16 * (i + 4), &x1, &y1, &z1);
        __m256 x = _mm256_set_m128(x1, x0);
        __m256 y = _mm256_set_m128(y1, y0);
        __m256 z = _mm256_set_m128(z1, z0);
        __m256 w = dot8(m.row[3], x, y, z, fma), depth = dot8(m.row[2], x, y, z, fma);
        __m256 aw = _mm256_andnot_ps(sgn8, w);
        __m256 inv = reciprocal8_f(aw, fma);
        __m256 behind = _mm256_blendv_ps(_mm256_setzero_ps(), one8, w);
        __m256 u = nc_fma(behind, ext0, nc_fma(dot8(m.row[0], x, y, z, fma), inv, bias8, fma), fma);
        __m256 v = nc_fma(behind, ext2, nc_fma(dot8(m.row[1], x, y, z, fma), inv, bias8, fma), fma);
        if (_mm256_movemask_ps(_mm256_cmp_ps(u, v, _CMP_UNORD_Q))) return 0;
        __m256 near_clip = _mm256_cmp_ps(_mm256_xor_ps(aw, sgn8), depth, _CMP_GT_OQ);
        __m256 far_clip  = _mm256_cmp_ps(depth, aw, _CMP_GT_OQ);
        __m128 u0 = _mm256_castps256_ps128(u), u1 = _mm256_extractf128_ps(u, 1);
        __m128 v0 = _mm256_castps256_ps128(v), v1 = _mm256_extractf128_ps(v, 1);
        __m128 n0 = _mm256_castps256_ps128(near_clip), n1 = _mm256_extractf128_ps(near_clip, 1);
        __m128 f0 = _mm256_castps256_ps128(far_clip),  f1 = _mm256_extractf128_ps(far_clip, 1);
        _MM_TRANSPOSE4_PS(u0, v0, n0, f0);
        _MM_TRANSPOSE4_PS(u1, v1, n1, f1);
        __m128* p = (__m128*)(projected + 4 * i);
        p[0] = u0; p[1] = v0; p[2] = n0; p[3] = f0;
        p[4] = u1; p[5] = v1; p[6] = n1; p[7] = f1;
    }
    for (; i < b->padded; i += 4) {
        __m128 x, y, z;
        load4(ls + b->pos + 16 * i, &x, &y, &z);
        __m128 w = dot(m.row[3], x, y, z), depth = dot(m.row[2], x, y, z);
        __m128 aw = _mm_andnot_ps(_mm_set1_ps(-0.0f), w);
        __m128 inv = reciprocal(aw);
        __m128 behind = _mm_blendv_ps(_mm_setzero_ps(), _mm_set1_ps(1), w);
        __m128 u = madd(behind, sk_splat(ext, 0), madd(dot(m.row[0], x, y, z), inv, _mm_set1_ps(-0.015625f)));
        __m128 v = madd(behind, sk_splat(ext, 2), madd(dot(m.row[1], x, y, z), inv, _mm_set1_ps(-0.015625f)));
        if (_mm_movemask_ps(_mm_cmpunord_ps(u, v))) return 0;
        __m128 near_clip = _mm_cmpgt_ps(neg(aw), depth), far_clip = _mm_cmpgt_ps(depth, aw);
        _MM_TRANSPOSE4_PS(u, v, near_clip, far_clip);
        __m128* p = (__m128*)(projected + 4 * i);
        p[0] = u;
        p[1] = v;
        p[2] = near_clip;
        p[3] = far_clip;
    }
    nc_consts k = {0.03125f,
                   0x1p-23f,
                   0x1p-46f,
                   _mm_cvtss_f32(ext),
                   _mm_cvtss_f32(sk_splat(ext, 2)),
                   (int8_t)view[1] > 0 ? 0x80000000u : 0,
                   0,
                   view[0] ? ~0u : ~1u,
                   (int8_t)view[2] > 0 ? ~0u : 0,
                   keep_small};
    int kept = nc_decide(ls, b->list, b->scratch, b->nt, b->nv, &k, keep, fma, view[0] == 5 ? ls + 0x10d40 : NULL,
                         projected);
    if (kept < 0) return 0;
    /* b->scratch is ephemeral above w4_ctx->bump (restored on exit); skip dead write-back. */
    nc_compact(ls + b->list, keep, b->nt);
    put(ls + base + 0x114, 3u * kept);
    return 1;
}

int gt5p_w4_op_25_cull(spu_context* ctx, uint32_t w4_ctx)
{
    Batch b;
    uint32_t limit = 0;
    if (!ready(ctx, w4_ctx, &limit)) { _InterlockedIncrement64(&g_w4_25_fail[0]); return 0; }
    if (!batch(ctx->ls + w4_ctx, w4_ctx, limit, &b)) { _InterlockedIncrement64(&g_w4_25_fail[1]); return 0; }
    if (word(ctx->ls + w4_ctx + 0x240)) { _InterlockedIncrement64(&g_w4_25_fail[2]); return 0; }
    if (!b.nt) return 1;
    int r = cull(ctx->ls, w4_ctx, &b);
    if (!r) { _InterlockedIncrement64(&g_w4_25_fail[3]); _InterlockedIncrement64(&g_w4_25_pat[ctx->ls[b.view] & 15u]); }
    return r;
}

/* GT5P_W4_CULL_CHECK=1: every batch is culled here on a copy of the local store and by the game's own code
 * on the real one; the kept lists must be the same. For an exact comparison run with GT5P_W4_VM_FMA=0 and
 * GT5P_NATIVE_CULL=0 (the older hooks inside the game's code). Slow; says what it found every 100,000 batches. */
int gt5p_w4_cull_check_on(void)
{
    static int on = -1;
    if (__builtin_expect(on < 0, 0)) { const char* e = getenv("GT5P_W4_CULL_CHECK"); on = e && e[0] == '1'; }
    return on;
}
void gt5p_w4_cull_check(spu_context* ctx, uint32_t base, uint32_t pc, void (*lifted)(spu_context*, uint32_t, uint32_t))
{
    static volatile long long n[16], same[16], tris, bad_tris, declined;
    static __declspec(thread) uint8_t* copy;
    static __declspec(thread) spu_context* c;
    if (!copy) { copy = _aligned_malloc(SPU_LS_SIZE + 64, 64); c = _aligned_malloc(sizeof *c, 64); }
    Batch b; uint32_t limit = 0; int r = 0; const int pat = ready(ctx, base, &limit) && batch(ctx->ls + base, base, limit, &b) && b.nt ? ctx->ls[b.view] & 15 : -1;
    if (pat >= 0 && copy && c) {
        memcpy(copy, ctx->ls, SPU_LS_SIZE); memcpy(c, ctx, sizeof *c); c->ls = copy;
        r = gt5p_w4_op_25_cull(c, base);
    }
    lifted(ctx, base, pc);
    if (pat < 0) return;
    if (!r) { _InterlockedIncrement64(&declined); return; }
    const uint32_t mine = word(copy + base + 0x114), its = word(ctx->ls + base + 0x114);
    const int ok = mine == its && !memcmp(copy + b.list, ctx->ls + b.list, 8u * (its / 3u));
    _InterlockedExchangeAdd64(&tris, b.nt); if (ok) _InterlockedIncrement64(&same[pat]);
    if (!ok && _InterlockedExchangeAdd64(&bad_tris, mine > its ? (mine - its) / 3 : (its - mine) / 3) < 40)
        fprintf(stderr, "[w4-cull-check] pattern %d differs: %u triangles, ours keeps %u, the game's %u\n", pat, b.nt, mine / 3, its / 3);
    if (_InterlockedIncrement64(&n[pat]) % 100000 == 0) {
        fprintf(stderr, "[w4-cull-check]");
        for (int i = 0; i < 16; i++) if (n[i]) fprintf(stderr, " pattern %d: %lld of %lld the same;", i, same[i], n[i]);
        fprintf(stderr, " %lld triangles, kept counts differ by %lld, declined %lld\n", tris, bad_tris, declined);
    }
}

/* F828 projects the four world-space corners of each occluder. F970
 * projects model vertices, with an absolute reciprocal only for these. */
typedef struct {
    __m128 x, y, z, mask;
} Quad;

INLINE int invalid(Quad q)
{
    return _mm_movemask_ps(_mm_or_ps(_mm_cmpunord_ps(q.x, q.y), _mm_cmpunord_ps(q.z, q.z)));
}

INLINE Quad project(const Matrix* m, const uint8_t* p, int vertex)
{
    __m128 x, y, z;
    load4(p, &x, &y, &z);
    __m128 inv = reciprocal(dot(m->row[3], x, y, z));
    if (vertex) inv = _mm_andnot_ps(_mm_set1_ps(-0.0f), inv);
    __m128 bias = _mm_set1_ps(-0x1p-23f);
    return (Quad){madd(dot(m->row[0], x, y, z), inv, bias), madd(dot(m->row[1], x, y, z), inv, bias),
                  madd(dot(m->row[2], x, y, z), inv, bias), _mm_setzero_ps()};
}

INLINE void store4(uint8_t* p, Quad q)
{
    _MM_TRANSPOSE4_PS(q.x, q.y, q.z, q.mask);
    sk_st(p, q.x);
    sk_st(p + 16, q.y);
    sk_st(p + 32, q.z);
    sk_st(p + 48, q.mask);
}

INLINE __m128 edge(__m128 x, __m128 y, __m128 dx, __m128 dy)
{
    return madd(y, neg(dx), _mm_mul_ps(x, dy));
}

INLINE __m128 same_sign(__m128 a, __m128 b, __m128 c, __m128 d)
{
    __m128 diff = _mm_or_ps(_mm_xor_ps(a, b), _mm_or_ps(_mm_xor_ps(b, c), _mm_xor_ps(c, d)));
    return _mm_castsi128_ps(_mm_srai_epi32(_mm_castps_si128(neg(diff)), 31));
}

enum Occlusion { MISS, PARTIAL, FULL, EARLY_OUT };

/* FB40: compare the four corners of the screen-space bounding box with
 * each directed edge. FD60 tests the remaining vertices against the
 * edges and the plane. A common bit on all three corners drops a triangle. */
static inline AVX enum Occlusion occlude_impl(Quad* v, uint32_t groups, Quad q, __m128 lo, __m128 hi, uint32_t bit,
                                              const int fma)
{
    const __m128 eps = _mm_set1_ps(0x1p-23f);
    if (!_mm_movemask_ps(_mm_cmpgt_ps(sk_splat(hi, 2), _mm_sub_ps(q.z, eps)))) return MISS;
    __m128 dx = _mm_sub_ps(_mm_shuffle_ps(q.x, q.x, 0x39), q.x);
    __m128 dy = _mm_sub_ps(_mm_shuffle_ps(q.y, q.y, 0x39), q.y);
    __m128 dz = _mm_sub_ps(_mm_shuffle_ps(q.z, q.z, 0x39), q.z);
    __m128 bx = _mm_shuffle_ps(lo, hi, _MM_SHUFFLE(0, 0, 0, 0));
    __m128 by = _mm_shuffle_ps(lo, hi, _MM_SHUFFLE(1, 1, 1, 1));
    by = _mm_shuffle_ps(by, by, _MM_SHUFFLE(0, 2, 2, 0));
    __m128 e[4];
    int uniform = 0;
    for (int j = 0; j < 4; ++j) {
        e[j] = edge(_mm_sub_ps(bx, sk_splat(q.x, j)), _mm_sub_ps(by, sk_splat(q.y, j)), sk_splat(dx, j),
                    sk_splat(dy, j));
        int signs = _mm_movemask_ps(e[j]);
        uniform |= signs == 0 || signs == 15;
    }
    int inside = _mm_movemask_ps(same_sign(e[0], e[1], e[2], e[3]));
    if (!inside && !(uniform && _mm_movemask_ps(_mm_cmpgt_ps(sk_splat(hi, 0), q.x)) &&
                     _mm_movemask_ps(_mm_cmpgt_ps(q.x, sk_splat(lo, 0))) &&
                     _mm_movemask_ps(_mm_cmpgt_ps(sk_splat(hi, 1), q.y)) &&
                     _mm_movemask_ps(_mm_cmpgt_ps(q.y, sk_splat(lo, 1)))))
        return MISS;
    if (inside == 15 && !_mm_movemask_ps(_mm_cmpgt_ps(_mm_add_ps(q.z, eps), sk_splat(lo, 2))))
        return EARLY_OUT;

    __m128 nx = edge(sk_splat(dz, 1), sk_splat(dz, 0), sk_splat(dy, 1), sk_splat(dy, 0));
    __m128 ny = edge(sk_splat(dz, 0), sk_splat(dz, 1), sk_splat(dx, 0), sk_splat(dx, 1));
    __m128 nz = edge(sk_splat(dx, 0), sk_splat(dx, 1), sk_splat(dy, 0), sk_splat(dy, 1));
    const __m256 qx0 = _mm256_broadcast_ss((const float*)&q.x + 0);
    const __m256 qx1 = _mm256_broadcast_ss((const float*)&q.x + 1);
    const __m256 qx2 = _mm256_broadcast_ss((const float*)&q.x + 2);
    const __m256 qx3 = _mm256_broadcast_ss((const float*)&q.x + 3);
    const __m256 qy0 = _mm256_broadcast_ss((const float*)&q.y + 0);
    const __m256 qy1 = _mm256_broadcast_ss((const float*)&q.y + 1);
    const __m256 qy2 = _mm256_broadcast_ss((const float*)&q.y + 2);
    const __m256 qy3 = _mm256_broadcast_ss((const float*)&q.y + 3);
    const __m256 qz0 = _mm256_broadcast_ss((const float*)&q.z + 0);
    const __m256 ndx0 = _mm256_xor_ps(_mm256_broadcast_ss((const float*)&dx + 0), _mm256_set1_ps(-0.0f));
    const __m256 ndx1 = _mm256_xor_ps(_mm256_broadcast_ss((const float*)&dx + 1), _mm256_set1_ps(-0.0f));
    const __m256 ndx2 = _mm256_xor_ps(_mm256_broadcast_ss((const float*)&dx + 2), _mm256_set1_ps(-0.0f));
    const __m256 ndx3 = _mm256_xor_ps(_mm256_broadcast_ss((const float*)&dx + 3), _mm256_set1_ps(-0.0f));
    const __m256 dy0 = _mm256_broadcast_ss((const float*)&dy + 0);
    const __m256 dy1 = _mm256_broadcast_ss((const float*)&dy + 1);
    const __m256 dy2 = _mm256_broadcast_ss((const float*)&dy + 2);
    const __m256 dy3 = _mm256_broadcast_ss((const float*)&dy + 3);
    const __m256 vnx = _mm256_broadcast_ss((const float*)&nx);
    const __m256 vny = _mm256_broadcast_ss((const float*)&ny);
    const __m256 vnz = _mm256_broadcast_ss((const float*)&nz);
    const __m256i vbit = _mm256_set1_epi32((int)bit);
    const __m256 sgn = _mm256_set1_ps(-0.0f);

    int all = 15, any = 0;
    uint32_t i = 0;
    for (; i + 1 < groups; i += 2) {
        __m256 x = _mm256_set_m128(v[i + 1].x, v[i].x);
        __m256 y = _mm256_set_m128(v[i + 1].y, v[i].y);
        __m256 z = _mm256_set_m128(v[i + 1].z, v[i].z);
        __m256 e0 = nc_fma(_mm256_sub_ps(y, qy0), ndx0, _mm256_mul_ps(_mm256_sub_ps(x, qx0), dy0), fma);
        __m256 e1 = nc_fma(_mm256_sub_ps(y, qy1), ndx1, _mm256_mul_ps(_mm256_sub_ps(x, qx1), dy1), fma);
        __m256 e2 = nc_fma(_mm256_sub_ps(y, qy2), ndx2, _mm256_mul_ps(_mm256_sub_ps(x, qx2), dy2), fma);
        __m256 e3 = nc_fma(_mm256_sub_ps(y, qy3), ndx3, _mm256_mul_ps(_mm256_sub_ps(x, qx3), dy3), fma);
        __m256 diff = _mm256_or_ps(_mm256_xor_ps(e0, e1), _mm256_or_ps(_mm256_xor_ps(e1, e2), _mm256_xor_ps(e2, e3)));
        __m256 ss = _mm256_castsi256_ps(_mm256_srai_epi32(_mm256_castps_si256(_mm256_xor_ps(diff, sgn)), 31));
        __m256 plane = nc_fma(_mm256_sub_ps(z, qz0), vnz,
                              nc_fma(vny, _mm256_sub_ps(y, qy0), _mm256_mul_ps(_mm256_sub_ps(x, qx0), vnx), fma), fma);
        __m256 match = _mm256_andnot_ps(_mm256_or_ps(z, _mm256_xor_ps(plane, vnz)), ss);
        int hits = _mm256_movemask_ps(match);
        all &= (hits & 15) & (hits >> 4);
        any |= hits;
        __m256i msk = _mm256_and_si256(_mm256_srai_epi32(_mm256_castps_si256(match), 31), vbit);
        v[i].mask     = _mm_or_ps(v[i].mask, _mm_castsi128_ps(_mm256_castsi256_si128(msk)));
        v[i + 1].mask = _mm_or_ps(v[i + 1].mask, _mm_castsi128_ps(_mm256_extracti128_si256(msk, 1)));
    }
    for (; i < groups; ++i) {
        __m128 x = v[i].x, y = v[i].y, z = v[i].z;
        for (int j = 0; j < 4; ++j)
            e[j] = edge(_mm_sub_ps(x, sk_splat(q.x, j)), _mm_sub_ps(y, sk_splat(q.y, j)), sk_splat(dx, j),
                        sk_splat(dy, j));
        __m128 plane =
            madd(_mm_sub_ps(z, sk_splat(q.z, 0)), nz,
                 madd(ny, _mm_sub_ps(y, sk_splat(q.y, 0)), _mm_mul_ps(_mm_sub_ps(x, sk_splat(q.x, 0)), nx)));
        __m128 match = _mm_andnot_ps(_mm_or_ps(z, _mm_xor_ps(plane, nz)), same_sign(e[0], e[1], e[2], e[3]));
        int hits = _mm_movemask_ps(match);
        all &= hits;
        any |= hits;
        __m128i mask = _mm_srai_epi32(_mm_castps_si128(match), 31);
        v[i].mask = _mm_or_ps(v[i].mask, _mm_castsi128_ps(_mm_and_si128(mask, _mm_set1_epi32(bit))));
    }
    return all == 15 ? FULL : any ? PARTIAL : MISS;
}

static AVX enum Occlusion occlude(Quad* v, uint32_t groups, Quad q, __m128 lo, __m128 hi, uint32_t bit)
{
    if (__builtin_expect(w4_vm_fma_on(), 1))
        return occlude_impl(v, groups, q, lo, hi, bit, 1);
    return occlude_impl(v, groups, q, lo, hi, bit, 0);
}

static inline AVX int dynamic_pass_impl(uint8_t* ls, uint32_t base, const Batch* b, uint32_t addr, uint32_t count,
                                        const int fma)
{
    Matrix m = product(ls + b->view, ls + b->model);
    Matrix world;
    for (unsigned i = 0; i < 4; ++i) world.row[i] = sk_ld(ls + b->view + 16 + 16 * i);
    Quad vertices[512], occluders[31];
    __m128 lo = _mm_set1_ps(0x1p127f), hi = neg(lo);
    for (uint32_t i = 0; i < count; ++i) {
        occluders[i] = project(&world, ls + addr + 16 + 64 * i, 0);
        if (invalid(occluders[i])) return 0;
    }
    const __m256 sgn8 = _mm256_set1_ps(-0.0f);
    const __m256 bias8 = _mm256_set1_ps(-0x1p-23f);
    uint32_t vi = 0;
    for (; vi + 8 <= b->nv; vi += 8) {
        __m128 x0, y0, z0, x1, y1, z1;
        load4(ls + b->pos + 16 * vi, &x0, &y0, &z0);
        load4(ls + b->pos + 16 * (vi + 4), &x1, &y1, &z1);
        __m256 x = _mm256_set_m128(x1, x0);
        __m256 y = _mm256_set_m128(y1, y0);
        __m256 z = _mm256_set_m128(z1, z0);
        __m256 inv = _mm256_andnot_ps(sgn8, reciprocal8_f(dot8(m.row[3], x, y, z, fma), fma));
        __m256 px = nc_fma(dot8(m.row[0], x, y, z, fma), inv, bias8, fma);
        __m256 py = nc_fma(dot8(m.row[1], x, y, z, fma), inv, bias8, fma);
        __m256 pz = nc_fma(dot8(m.row[2], x, y, z, fma), inv, bias8, fma);
        if (_mm256_movemask_ps(_mm256_or_ps(_mm256_cmp_ps(px, py, _CMP_UNORD_Q),
                                            _mm256_cmp_ps(pz, pz, _CMP_UNORD_Q))))
            return 0;
        Quad q0 = { _mm256_castps256_ps128(px), _mm256_castps256_ps128(py),
                    _mm256_castps256_ps128(pz), _mm_setzero_ps() };
        Quad q1 = { _mm256_extractf128_ps(px, 1), _mm256_extractf128_ps(py, 1),
                    _mm256_extractf128_ps(pz, 1), _mm_setzero_ps() };
        vertices[vi / 4] = q0;
        vertices[vi / 4 + 1] = q1;
        _MM_TRANSPOSE4_PS(q0.x, q0.y, q0.z, q0.mask);
        _MM_TRANSPOSE4_PS(q1.x, q1.y, q1.z, q1.mask);
        lo = _mm_min_ps(lo, _mm_min_ps(_mm_min_ps(q0.x, q0.y), _mm_min_ps(q0.z, q0.mask)));
        hi = _mm_max_ps(hi, _mm_max_ps(_mm_max_ps(q0.x, q0.y), _mm_max_ps(q0.z, q0.mask)));
        lo = _mm_min_ps(lo, _mm_min_ps(_mm_min_ps(q1.x, q1.y), _mm_min_ps(q1.z, q1.mask)));
        hi = _mm_max_ps(hi, _mm_max_ps(_mm_max_ps(q1.x, q1.y), _mm_max_ps(q1.z, q1.mask)));
    }
    for (uint32_t i = vi; i < b->padded; i += 4) {
        Quad q = project(&m, ls + b->pos + 16 * i, 1);
        if (i + 4 > b->nv) {
            __m128 pad =
                _mm_castsi128_ps(_mm_cmpgt_epi32(_mm_setr_epi32(1, 2, 3, 4), _mm_set1_epi32(b->nv - i)));
            q.x = _mm_blendv_ps(q.x, sk_splat(q.x, 0), pad);
            q.y = _mm_blendv_ps(q.y, sk_splat(q.y, 0), pad);
            q.z = _mm_blendv_ps(q.z, sk_splat(q.z, 0), pad);
        }
        if (invalid(q)) return 0;
        vertices[i / 4] = q;
        _MM_TRANSPOSE4_PS(q.x, q.y, q.z, q.mask);
        lo = _mm_min_ps(lo, _mm_min_ps(_mm_min_ps(q.x, q.y), _mm_min_ps(q.z, q.mask)));
        hi = _mm_max_ps(hi, _mm_max_ps(_mm_max_ps(q.x, q.y), _mm_max_ps(q.z, q.mask)));
    }
    enum Occlusion hit = MISS;
    for (uint32_t i = 0; i < count; ++i) {
        enum Occlusion r = occlude_impl(vertices, b->padded / 4, occluders[i], lo, hi, 1u << i, fma);
        /* A plane covering all vertices suppresses the triangle loop, but
         * later planes still update the scratch masks unless FB40 exits. */
        if (r > hit) hit = r;
        if (r == EARLY_OUT) break;
    }
    uint8_t keep[8192 / 8];
    uint32_t kept = b->nt;
    if (hit >= FULL) kept = 0;
    if (hit == PARTIAL) {
        uint32_t masks[2048];
        for (uint32_t i = 0; i < b->padded; i += 4)
            _mm_storeu_si128((__m128i*)(masks + i), _mm_castps_si128(vertices[i / 4].mask));
        kept = 0;
        memset(keep, 0, (b->nt + 7) / 8);
        for (uint32_t t = 0; t < b->nt; ++t) {
            uint32_t mask = ~0u;
            for (int j = 0; j < 3; ++j) {
                uint32_t ix = sk_hw(ls, b->list + 8 * t + 2 * j);
                if (ix >= b->padded) return 0;
                mask &= masks[ix];
            }
            if (!mask) {
                keep[t >> 3] |= 1u << (t & 7);
                ++kept;
            }
        }
        nc_compact(ls + b->list, keep, b->nt);
    }
    /* b->scratch and occluder corners are ephemeral and unread after op 0x2C; skip dead write-backs. */
    put(ls + base + 0x114, 3 * kept);
    return 1;
}

static AVX int dynamic_pass(uint8_t* ls, uint32_t base, const Batch* b, uint32_t addr, uint32_t count)
{
    if (__builtin_expect(w4_vm_fma_on(), 1))
        return dynamic_pass_impl(ls, base, b, addr, count, 1);
    return dynamic_pass_impl(ls, base, b, addr, count, 0);
}

int gt5p_w4_op_2c_dyn(spu_context* ctx, uint32_t w4_ctx)
{
    Batch b;
    uint32_t limit = 0;
    if (!ready(ctx, w4_ctx, &limit)) { _InterlockedIncrement64(&g_w4_2c_fail[0]); return 0; }
    if (!batch(ctx->ls + w4_ctx, w4_ctx, limit, &b)) { _InterlockedIncrement64(&g_w4_2c_fail[1]); return 0; }
    uint32_t addr = word(ctx->ls + w4_ctx + 0x244);
    if (!span(w4_ctx + 0x500, b.scratch, addr, 16)) { _InterlockedIncrement64(&g_w4_2c_fail[2]); return 0; }
    uint32_t n = word(ctx->ls + addr);
    if (!n) return 1;
    if (n > 31 || !b.nt || word(ctx->ls + addr + 4) || !span(w4_ctx + 0x500, b.scratch, addr, 16 + n * 64)) {
        _InterlockedIncrement64(&g_w4_2c_fail[3]); return 0;
    }
    uint32_t end = addr + 16 + n * 64;
    if ((addr < b.pos + b.padded * 16 && b.pos < end) ||
        (addr < b.list + ((b.nt + 3) & ~3u) * 8 && b.list < end)) {
        _InterlockedIncrement64(&g_w4_2c_fail[4]); return 0;
    }
    int r = dynamic_pass(ctx->ls, w4_ctx, &b, addr, n);
    if (!r) _InterlockedIncrement64(&g_w4_2c_fail[5]);
    return r;
}
