/* 01.04 b0196FF40, no-probe, double-intermediate lift only. Insert after
 * regpromo/skin hooks with "if (gt5p_native_w4_...(ctx)) return;".
 * Both leave the next indirect branch queued. Only a runtime-approved
 * C318 -> C318 direct branch may stay inside the kernel.
 * GT5P_NATIVE_W4_PACK=1 at startup. See scripts/test/native_w4_pack.py. */
#include "spu_context.h"
#include "spu_helpers.h"
#include <immintrin.h>
#include <intrin.h>

#define AVX __attribute__((target("avx2,no-fma")))
#define INLINE static inline AVX __attribute__((always_inline))

static int pack_mode;

__attribute__((target("xsave"), noinline))
static int supported(void)
{
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return 0;
    __cpuidex(r, 1, 0);
    if ((r[2] & 0x18000000) != 0x18000000 || (_xgetbv(0) & 6) != 6) return 0;
    __cpuidex(r, 7, 0);
    return (r[1] & 32) != 0;
}

static __declspec(noinline) int init_pack(void)
{
    const char *e = getenv("GT5P_NATIVE_W4_PACK");
    int mode = e && !strcmp(e, "1") && supported() ? 1 : -1;
    __atomic_store_n(&pack_mode, mode, __ATOMIC_RELAXED);
    return mode;
}

static inline int enabled(void)
{
    int mode = __atomic_load_n(&pack_mode, __ATOMIC_RELAXED);
    return (mode ? mode : init_pack()) > 0;
}

INLINE __m128i bits(u128 v) { __m128i x; memcpy(&x, &v, 16); return x; }
INLINE u128 reg(__m128i x) { u128 v; memcpy(&v, &x, 16); return v; }
INLINE __m128 floats(u128 v) { return _mm_castsi128_ps(bits(v)); }
INLINE u128 vec(__m128 x) { return reg(_mm_castps_si128(x)); }
INLINE __m128i swap32(__m128i x)
{
    return _mm_shuffle_epi8(x, _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12));
}
INLINE __m128i raw(const uint8_t *ls, uint32_t a)
{
    return _mm_loadu_si128((const __m128i *)(ls + (a & 0x3fff0)));
}
INLINE __m128i load(const uint8_t *ls, uint32_t a) { return swap32(raw(ls, a)); }
INLINE void store(uint8_t *ls, uint32_t a, __m128i x)
{
    _mm_storeu_si128((__m128i *)(ls + (a & 0x3fff0)), swap32(x));
}
INLINE __m128i merge(__m128i a, __m128i b, __m128i mask)
{
    return _mm_or_si128(_mm_andnot_si128(mask, a), _mm_and_si128(mask, b));
}
INLINE __m128 madd(__m128 a, __m128 b, __m128 c)
{
    __m256d p = _mm256_mul_pd(_mm256_cvtps_pd(a), _mm256_cvtps_pd(b));
    return _mm256_cvtpd_ps(_mm256_add_pd(p, _mm256_cvtps_pd(c)));
}

/* C318..C35C. Four pending stores, four RGBA vectors to quantize, and
 * two pairs of big-endian halfword offsets for the next four colours.
 * Only the top byte of sat_u32(float(255*c + .5) * 2^24) survives.
 * Truncating the clamped float gives that byte directly. */
INLINE __m256i rgba_pair(__m128i a, __m128i b, __m128i placement)
{
    const __m128 scale = _mm_set1_ps(255), half = _mm_set1_ps(.5f);
    __m128 lo = madd(_mm_castsi128_ps(a), scale, half);
    __m128 hi = madd(_mm_castsi128_ps(b), scale, half);
    __m256 x = _mm256_insertf128_ps(_mm256_castps128_ps256(lo), hi, 1);
    /* Pipeline drain can fetch NaNs from unused lanes. The SSE4.1
     * clang-cl lift converts those to the indefinite word 0x80000000. */
    x = _mm256_blendv_ps(x, _mm256_set1_ps(128), _mm256_cmp_ps(x, x, _CMP_UNORD_Q));
    x = _mm256_min_ps(_mm256_max_ps(x, _mm256_setzero_ps()), _mm256_set1_ps(255));
    return _mm256_shuffle_epi8(_mm256_cvttps_epi32(x), _mm256_broadcastsi128_si256(placement));
}

INLINE __m128i offsets(const uint8_t *ls, uint32_t a, uint32_t step, __m128i sel)
{
    /* Work on LS bytes. Selector bit 4 chooses the second quadword. */
    return _mm_blendv_epi8(_mm_shuffle_epi8(raw(ls, a), sel),
                           _mm_shuffle_epi8(raw(ls, a + step), sel), _mm_slli_epi16(sel, 3));
}

#define X(i) (r[i]._u32[0])
#define I(i) bits(r[i])
#define F(i) floats(r[i])
INLINE int pack_colours(spu_context *ctx, int direct)
{
    u128 *r = ctx->gpr;
    uint8_t *restrict ls = ctx->ls;
    const uint32_t step = X(21), base = X(3), count = X(39);
    const __m128i sel1 = I(41), mask = I(37), place = I(34);
    const uint32_t field = X(54) & 15;
    const uint32_t ab_selector = 0x00010001 + field*0x01010101 + step*0x0101;
    const __m128i assign = _mm_cmpeq_epi32(place, _mm_set1_epi32(0x0004080c));
    const __m128i pad = _mm_cmpeq_epi32(place, _mm_set1_epi32(0x80808080));
    if (!count || count > 4096 || X(50) != 0xc318 ||
        (step != 4 && step != 8 && step != 16) || X(22) != 2*step ||
        X(19) != 3*step || X(2) != 4*step || (base & 15) || base >= SPU_LS_SIZE ||
        X(54) >= SPU_LS_SIZE || X(4) >= SPU_LS_SIZE ||
        field+2 > step || X(26) != ab_selector || X(41) != ab_selector + 0x02020202*step ||
        _mm_movemask_epi8(sel1) ||
        _mm_movemask_epi8(_mm_or_si128(assign, pad)) != 65535 ||
        !_mm_testz_si128(I(28), I(28)) ||
        _mm_movemask_epi8(_mm_cmpeq_epi8(mask, _mm_cmpgt_epi8(_mm_setzero_si128(), mask))) != 65535 ||
        _mm_movemask_epi8(_mm_cmpeq_epi32(I(9), _mm_set1_epi32(0x437f0000))) != 65535 ||
        _mm_movemask_epi8(_mm_cmpeq_epi32(I(10), _mm_set1_epi32(0x3f000000))) != 65535)
        return 0;

    __m128i prev = I(27), dst = I(32), next = I(35), src = I(54);
    __m128i out0 = I(29), out1 = I(36), out2 = I(44), out3 = I(48);
    __m128i c0 = I(56), c1 = I(57), c2 = I(58), c3 = I(59);
    __m128i packed0, packed2 = I(60), packed3, pair, hi, old0;
    uint32_t done = 0;
    do {
        uint32_t a = _mm_cvtsi128_si32(src), w = _mm_cvtsi128_si32(prev);
        uint32_t d = _mm_cvtsi128_si32(dst);
        /* The first pair only supplies two halfword offsets. The second
         * pair is also live as a full vector in r70 and r71. */
        uint16_t first, second;
        memcpy(&first, ls + (a & SPU_LS_MASK), 2);
        memcpy(&second, ls + ((a + step) & SPU_LS_MASK), 2);
        uint32_t ab = ((uint32_t)_byteswap_ushort(first) << 16) | _byteswap_ushort(second);
        pair = offsets(ls, a + 2*step, step, sel1);
        hi = _mm_srli_epi32(pair, 16);
        src = _mm_add_epi32(src, I(2));

        /* Pipeline fill may alias the read and write groups. */
        store(ls, X(68) + w, out3);
        store(ls, X(62) + w, _mm_blendv_epi8(out2, packed2, mask));
        __m128i old3 = load(ls, X(43) + d);
        out2 = load(ls, X(40) + d);
        store(ls, X(63) + w, out1);
        store(ls, X(4) + w, out0);
        __m128i old1 = load(ls, X(33) + d);
        old0 = load(ls, X(4) + d);

        __m256i p01 = rgba_pair(c0, c1, place), p23 = rgba_pair(c2, c3, place);
        packed0 = _mm256_castsi256_si128(p01);
        out0 = _mm_blendv_epi8(old0, packed0, mask);
        out1 = _mm_blendv_epi8(old1, _mm256_extracti128_si256(p01, 1), mask);
        packed2 = _mm256_castsi256_si128(p23);
        packed3 = _mm256_extracti128_si256(p23, 1);
        out3 = _mm_blendv_epi8(old3, packed3, mask);
        uint32_t cd = _mm_cvtsi128_si32(pair);
        c0 = load(ls, base + (ab >> 16));
        c1 = load(ls, base + ab);
        c2 = load(ls, base + (cd >> 16));
        c3 = load(ls, base + cd);
        prev = dst;
        dst = next;
        next = _mm_add_epi32(next, I(17));
    } while (++done != count && direct && spu_ib_direct_ok(ctx, 0xc35c, 0xc318));

    __m128i tail = _mm_and_si128(I(30), _mm_set1_epi32(3));
    r[27] = reg(prev); r[32] = reg(dst); r[35] = reg(next);
    r[39] = reg(_mm_sub_epi32(I(39), _mm_set1_epi32(done)));
    r[54] = reg(src);
    r[29] = reg(out0); r[36] = reg(out1); r[44] = reg(out2); r[48] = reg(out3);
    r[46] = r[66]; r[49] = r[64];
    r[56] = reg(c0); r[57] = reg(c1); r[58] = reg(c2); r[59] = reg(c3);
    r[60] = reg(packed2); r[61] = reg(packed3);
    r[65] = reg(tail); r[69] = reg(_mm_cmpeq_epi32(tail, _mm_set1_epi32(1)));
    r[70] = reg(pair); r[71] = reg(hi); r[72] = reg(old0); r[73] = reg(packed0);
    ctx->pc = 0xc318;
    if (done == count) {
        /* Drain 1..4 vertices. Even a zero secondary mask leaves stores. */
        const uint32_t d = X(27), n = X(65);
        r[26] = reg(merge(I(13), I(0), I(67)));
        ctx->pc = X(26);
        store(ls, X(42) + d, I(46));
        store(ls, X(4) + d, out0);
        r[7] = reg(_mm_add_epi32(I(7), _mm_set1_epi32(2)));
        r[4] = reg(_mm_add_epi32(I(4), I(5)));
        if (n != 1) {
            r[29] = reg(_mm_cmpeq_epi32(tail, _mm_set1_epi32(n == 2 ? 2 : 3)));
            r[30] = r[51];
            r[31] = reg(_mm_blendv_epi8(out2, packed2, mask));
            store(ls, X(45) + d, I(49));
            store(ls, X(33) + d, out1);
            if (n != 2) {
                r[28] = r[53];
                store(ls, X(47) + d, I(30));
                store(ls, X(40) + d, I(31));
                if (!n) {
                    store(ls, X(38) + d, I(28));
                    store(ls, X(43) + d, out3);
                }
            }
        }
    }
    g_spu_trampoline_fn = spu_indirect_branch;
    return 1;
}

/* Specialize the single-hop path so its live vectors need not spill
 * around a potential call into the runtime's direct-branch gate. */
static AVX int pack_one(spu_context *ctx) { return pack_colours(ctx, 0); }
static AVX int pack_loop(spu_context *ctx) { return pack_colours(ctx, 1); }

int gt5p_native_w4_c318(spu_context *ctx)
{
    if (!ctx || !ctx->ls || ctx->pc != 0xc318 || ctx->int_enable || !enabled()) return 0;
    return g_spu_ib_direct ? pack_loop(ctx) : pack_one(ctx);
}

/* CD30. Four independent affine matrices, one per vertex. Transpose
 * each row across vertices, so all four determinants and transforms
 * run in parallel. The second product in each cofactor rounds to float
 * BEFORE subtraction. Reversing the two terms changes the rounding. */
INLINE __m128 minor4(__m128 a, __m128 b, __m128 c, __m128 d)
{
    __m256d p = _mm256_mul_pd(_mm256_cvtps_pd(a), _mm256_cvtps_pd(b));
    return _mm256_cvtpd_ps(_mm256_sub_pd(p, _mm256_cvtps_pd(_mm_mul_ps(c, d))));
}
INLINE __m128 reverse_minor4(__m128 a, __m128 b, __m128 c, __m128 d)
{
    __m256d p = _mm256_mul_pd(_mm256_cvtps_pd(c), _mm256_cvtps_pd(d));
    return _mm256_cvtpd_ps(_mm256_sub_pd(_mm256_cvtps_pd(_mm_mul_ps(a, b)), p));
}

/* Check every constant folded into the transposes, lane blends and
 * address update. Masks reside in guest registers, not in the code. */
INLINE int skin_layout(const u128 *r)
{
    __m128i diff = _mm_setzero_si128();
#define CHECK(i,a,b,c,d) diff = _mm_or_si128(diff, _mm_xor_si128(I(i), _mm_setr_epi32(a,b,c,d)))
    CHECK(16, 0x04050607,0x18191a1b,0x0c0d0e0f,0x10111213);
    CHECK(34, 0x04050607,0x08090a0b,0x0c0d0e0f,0x0c0d0e0f);
    CHECK(35, 0x04050607,0x14151617,0x00010203,0x10111213);
    CHECK(37, 0x0c0d0e0f,0x00010203,0x10111213,0x1c1d1e1f);
    CHECK(46, 0,0,-1,-1);
    CHECK(51, 0,-1,-1,0);
    CHECK(52, -1,0,-1,0);
    CHECK(54, 0,0,0,-1);
    CHECK(75, 0x04050607,0x14151617,0x08090a0b,0x18191a1b);
    CHECK(110,0x08090a0b,0x18191a1b,0x00010203,0x10111213);
    CHECK(112,0x1c1d1e1f,0x00010203,0x0c0d0e0f,0x80808080);
    CHECK(113,0x00010203,0x08090a0b,0x10111213,0x18191a1b);
    CHECK(117,0x04050607,0x0c0d0e0f,0x14151617,0x1c1d1e1f);
    CHECK(119,0x00010203,0x10111213,0x04050607,0x14151617);
    CHECK(123,0x08090a0b,0x18191a1b,0x08090a0b,0x18191a1b);
    CHECK(125,0x04050607,0x08090a0b,0x14151617,0x18191a1b);
    CHECK(127,0x18191a1b,0x1c1d1e1f,0x00010203,0x04050607);
#undef CHECK
    return _mm_testz_si128(diff, diff);
}

/* Recover the four interleaved vertices of the previous group.
 * Position W carries x3, y3, y0, 0. Normal W comes from the input. */
INLINE void interleave(__m128 x, __m128 y, __m128 z, __m128 *v)
{
    __m128 w = _mm_blend_ps(_mm_shuffle_ps(x, y, _MM_SHUFFLE(0,0,3,3)),
                             _mm_shuffle_ps(y, y, 0xff), 2);
    w = _mm_blend_ps(w, _mm_setzero_ps(), 8);
    _MM_TRANSPOSE4_PS(x, y, z, w);
    v[0] = x; v[1] = y; v[2] = z; v[3] = w;
}

static AVX int transform(spu_context *ctx)
{
    u128 *r = ctx->gpr;
    uint8_t *restrict ls = ctx->ls;
    const uint32_t pos = X(8), norm = X(9), src = X(18), dst = X(24) + X(50);
    if (!skin_layout(r) || ((pos | norm | src | dst) & 15) ||
        pos > SPU_LS_SIZE-128 || norm > SPU_LS_SIZE-128 ||
        src > SPU_LS_SIZE-128 || pos+src > SPU_LS_SIZE-128 || norm+src > SPU_LS_SIZE-64 ||
        X(24) >= SPU_LS_SIZE || (X(50) && X(50) != 64) || (dst != src && dst+64 != src) ||
        X(22) != pos+16 || X(20) != pos+32 || X(21) != pos+48 ||
        X(23) != norm+16 || X(26) != norm+32 || X(30) != norm+48 ||
        X(6) >= SPU_LS_SIZE || X(7) >= SPU_LS_SIZE-3 || X(17) != 3)
        return 0;
    unsigned control = ls[X(7)+3] & 15;
    if (control & 1) return 0;

    /* Complete the previous group's length and use the runtime's exact
     * SPU reciprocal-square-root table and interpolation. */
    u128 len2 = vec(madd(F(64), F(64), F(103)));
    __m128 inv = floats(spu_fi(len2, spu_frsqest(len2)));
    __m128 p[4], n[4];
    interleave(F(59), F(60), F(61), p);
    interleave(_mm_mul_ps(inv, F(62)), _mm_mul_ps(inv, F(63)), _mm_mul_ps(inv, F(64)), n);
    for (int i = 0; i < 4; ++i) n[i] = _mm_blend_ps(n[i], F(42+i), 8);
    r[108] = r[45];

    __m128 px = F(101), py = F(120), pz = F(116), pw = F(104);
    _MM_TRANSPOSE4_PS(px, py, pz, pw);
    __m128 nx, ny, nz, nw;
    for (int i = 0; i < 4; ++i) r[42+i] = reg(load(ls, norm+src+16*i));
    nx = F(42); ny = F(43); nz = F(44); nw = F(45);
    r[57] = vec(_mm_unpacklo_ps(nx, ny));
    _MM_TRANSPOSE4_PS(nx, ny, nz, nw);

    /* Preserve the guest's order across the in-place stream writes and
     * lookahead loads, including the very first group (dst == src). */
    store(ls, pos+dst+16, _mm_castps_si128(p[1]));
    r[101] = reg(load(ls, pos+src+64));
    r[120] = reg(load(ls, pos+src+80));
    store(ls, pos+dst, _mm_castps_si128(p[0]));
    r[116] = reg(load(ls, pos+src+96));
    r[12] = reg(load(ls, X(6)));
    store(ls, norm+dst+16, _mm_castps_si128(n[1]));
    r[104] = reg(load(ls, pos+src+112));
    store(ls, pos+dst+32, _mm_castps_si128(p[2]));
    store(ls, pos+dst+48, _mm_castps_si128(p[3]));
    store(ls, norm+dst, _mm_castps_si128(n[0]));
    store(ls, norm+dst+32, _mm_castps_si128(n[2]));
    store(ls, norm+dst+48, _mm_castps_si128(n[3]));

    /* The next dispatch can reuse the matrix, cofactors, partial lengths
     * and intermediate vectors. Materialize the entire register file. */
    r[7] = reg(_mm_add_epi32(I(7), _mm_set1_epi32(1)));
    r[18] = reg(_mm_add_epi32(I(18), _mm_set1_epi32(64)));
    r[24] = reg(_mm_add_epi32(I(24), I(50)));
    r[50] = reg(_mm_shuffle_epi32(I(50), _MM_SHUFFLE(3,3,2,1)));
    r[28] = vec(n[0]); r[29] = vec(_mm_blend_ps(n[3], _mm_setzero_ps(), 8));
    r[55] = vec(p[2]); r[58] = vec(pz); r[65] = vec(nx); r[66] = vec(py);
    r[105] = vec(ny); r[107] = vec(n[3]); r[109] = vec(n[2]);

    /* Finish a matrix row at a time to shorten SIMD live ranges. */
    __m128 ax = F(83), ay = F(84), az = F(93), at = F(94);
    _MM_TRANSPOSE4_PS(ax, ay, az, at);
    const __m128 xz = madd(az, pz, madd(ax, px, at));
    r[27] = vec(xz); r[59] = vec(madd(py, ay, xz));
    r[91] = vec(ax); r[84] = vec(ay); r[81] = vec(az); r[99] = vec(at);

    __m128 bx = F(85), by = F(86), bz = F(95), bt = F(96);
    _MM_TRANSPOSE4_PS(bx, by, bz, bt);
    const __m128 yz = madd(bz, pz, madd(bx, px, bt));
    r[106] = vec(yz); r[60] = vec(madd(by, py, yz));
    r[86] = vec(bx); r[80] = vec(by); r[83] = vec(bz); r[102] = vec(bt);

    __m128 cx = F(87), cy = F(88), cz = F(89), ct = F(90);
    _MM_TRANSPOSE4_PS(cx, cy, cz, ct);
    const __m128 zz = madd(cz, pz, madd(cx, px, ct));
    r[10] = vec(zz); r[61] = vec(madd(cy, py, zz));
    r[82] = vec(cx); r[89] = vec(cy); r[92] = vec(cz); r[96] = vec(ct);

    const __m128 cxx = reverse_minor4(cz, by, cy, bz);
    const __m128 cxy = reverse_minor4(bz, cx, cz, bx);
    const __m128 cxz = minor4(cy, bx, cx, by);
    const __m128 u = madd(cxz, nz, _mm_mul_ps(cxx, nx));
    const __m128 tx = madd(ny, cxy, u);
    r[95] = vec(cxx); r[93] = vec(cxy); r[94] = vec(cxz); r[62] = vec(tx);

    const __m128 cyx = minor4(cy, az, cz, ay);
    const __m128 cyy = minor4(cz, ax, cx, az);
    const __m128 cyz = reverse_minor4(ay, cx, ax, cy);
    const __m128 v = madd(cyz, nz, _mm_mul_ps(nx, cyx));
    const __m128 ty = madd(ny, cyy, v);
    r[97] = vec(cyx); r[85] = vec(cyy); r[98] = vec(cyz); r[63] = vec(ty);
    r[56] = vec(v); r[103] = vec(madd(ty, ty, _mm_mul_ps(tx, tx)));

    const __m128 czx = minor4(bz, ay, by, az);
    const __m128 czy = minor4(bx, az, ax, bz);
    const __m128 czz = reverse_minor4(ax, by, bx, ay);
    const __m128 w = madd(czz, nz, _mm_mul_ps(czx, nx));
    r[87] = vec(czx); r[90] = vec(czy); r[88] = vec(czz);
    r[11] = vec(w); r[64] = vec(madd(ny, czy, w));

    const __m128i seq = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    r[100] = reg(_mm_shuffle_epi8(swap32(I(32)), _mm_add_epi8(seq, _mm_set1_epi8((char)control))));
    ctx->pc = X(100);
    g_spu_trampoline_fn = spu_indirect_branch;
    return 1;
}

int gt5p_native_w4_cd30(spu_context *ctx)
{
    return ctx && ctx->ls && ctx->pc == 0xcd30 && !ctx->int_enable && enabled() && transform(ctx);
}
