/* 01.04 b0196FF40, opcodes called by the whole-job VM. The boundary is
 * the W4 workspace, not the SPU register file or the lifted stack frame.
 * No channel operations or hook switches. Use the caller's rounding mode.
 * Build with -ffp-contract=off. */
#include "spu_context.h"
#include "spu_helpers.h"
#include <immintrin.h>
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#define NC_DOUBLE_ONLY
#include "gt5p_native_cull_kernel.h"
#undef NC_DOUBLE_ONLY
#include "gt5p_native_skin_stream.h"

#define AVX __attribute__((target("avx2")))
#define INLINE static inline AVX __attribute__((always_inline))

static int cpu_mode;

__attribute__((target("xsave"), noinline)) static int check_cpu(void)
{
    int r[4], ok = 0;
    __cpuid(r, 0);
    if (r[0] >= 7) {
        __cpuidex(r, 1, 0);
        if ((r[2] & 0x18000000) == 0x18000000 && (_xgetbv(0) & 6) == 6) {
            __cpuidex(r, 7, 0);
            ok = r[1] & 32;
        }
    }
    __atomic_store_n(&cpu_mode, ok ? 1 : -1, __ATOMIC_RELAXED);
    return ok;
}

static int ready(const spu_context* ctx, uint32_t base)
{
    if (!ctx || !ctx->ls || (((uintptr_t)ctx->ls | base) & 15) || base < 0x11900 ||
        base > SPU_LS_SIZE - 0x10000 || (ctx->int_enable && (ctx->event_status & ctx->event_mask)))
        return 0;
    uint32_t limit;
    memcpy(&limit, ctx->ls + base + 0xb0, 4);
    if (__builtin_bswap32(limit) != base + 0x10000) return 0;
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

/* Four single-precision products are exact in double. Round once back
 * to float at each SPU instruction, including in nested expressions. */
INLINE __m128 madd(__m128 a, __m128 b, __m128 c)
{
    return _mm256_cvtpd_ps(
        _mm256_add_pd(_mm256_mul_pd(_mm256_cvtps_pd(a), _mm256_cvtps_pd(b)), _mm256_cvtps_pd(c)));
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

#define SK_VM
#define SK_TARGET AVX
#define SK_FMA(a, b, c) madd((a), (b), (c))
#define SK_NAME skin
#include "gt5p_native_skin_kernel.h"
#undef SK_NAME
#undef SK_TARGET
#undef SK_FMA
#undef SK_VM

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
static AVX int skin_op(uint8_t* ls, uint32_t base, unsigned streams)
{
    uint8_t* w = ls + base;
    uint32_t lo = base + 0x500, hi = word(w + 0xa0);
    uint32_t n = word(w + 0x104);
    if (!n || n > 2048 || hi > base + 0x10000 || hi < lo) return 0;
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
        !span(lo, hi, a.r6, 0) || !span(lo, hi, a.r7, (n + 3) / 4 + 1))
        return 0;
    sk_plan plan;
    if (!plan_skin(ls, &a, (n + 3) / 4, hi, &plan)) return 0;
    const uint32_t size = plan.groups * 64;
    uint32_t out[3] = {a.r8, a.r9, a.r10};
    for (unsigned i = 0; i < streams; ++i) {
        if (!span(lo, a.r7, out[i], size)) return 0;
        for (unsigned j = 0; j < i; ++j)
            if (out[i] < out[j] + size && out[j] < out[i] + size) return 0;
    }
    /* A NaN may have a compiler-dependent sign/payload. Restore the
     * original streams before declining, just as the leaf hooks do. */
    static _Thread_local uint8_t save[65536];
    for (unsigned i = 0; i < streams; ++i) memcpy(save + i * size, ls + out[i], size);
    if (skin(ls, &a, &plan)) {
        for (unsigned i = 0; i < streams; ++i) memcpy(ls + out[i], save + i * size, size);
        return 0;
    }
    /* 8EE8 selects all four lanes of the bump checkpoint independently. */
    for (unsigned i = 0; i < 16; i += 4)
        memcpy(w + 0xa0 + i, w + (word(w + 0x230 + i) ? 0x210 : 0x150) + i, 4);
    return 1;
}

int gt5p_w4_op_21_skin(spu_context* ctx, uint32_t w4_ctx, uint32_t cmd_w0)
{
    unsigned mode = (cmd_w0 >> 16) & 7;
    if (cmd_w0 >> 24 != 0x21 || (mode != 1 && mode != 3 && mode != 7) || !ready(ctx, w4_ctx)) return 0;
    return skin_op(ctx->ls, w4_ctx, mode == 7 ? 3 : mode == 3 ? 2 : 1);
}

typedef struct {
    uint32_t nv, padded, nt, scratch, list, pos, view, model;
} Batch;

/* Both opcodes allocate a rounded vertex array at the bump pointer,
 * then restore the pointer. The triangle records are four BE halfwords. */
static int batch(const uint8_t* w, uint32_t base, Batch* b)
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
           span(lo, base + 0x10000, end, b->padded * 16) && span(lo, end, b->list, ((b->nt + 3) & ~3u) * 8) &&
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

INLINE void load4(const uint8_t* p, __m128* x, __m128* y, __m128* z)
{
    __m128 a = sk_ld(p), b = sk_ld(p + 16), c = sk_ld(p + 32), d = sk_ld(p + 48);
    _MM_TRANSPOSE4_PS(a, b, c, d);
    *x = a;
    *y = b;
    *z = c;
}

/* AD30: project into host order until the decision pass has validated all
 * indices. Commit scratch only after the last possible decline. */
static AVX int cull(uint8_t* ls, uint32_t base, const Batch* b)
{
    const uint8_t* view = ls + b->view;
    if (view[0] != 5 && view[0] != 0) return 0;
    Matrix m = product(view, ls + b->model);
    __m128 bounds =
        _mm_cvtepi32_ps(_mm_setr_epi32(sk_hw(view, 8), sk_hw(view, 10), sk_hw(view, 12), sk_hw(view, 14)));
    __m128 origin =
        _mm_blend_ps(_mm_castsi128_ps(_mm_slli_si128(_mm_castps_si128(bounds), 4)), _mm_setzero_ps(), 5);
    __m128 ext = _mm_sub_ps(_mm_castsi128_ps(_mm_srli_si128(_mm_castps_si128(bounds), 4)), bounds);
    /* AB00 forms a bias from ilh 0xBE80 and the sample pattern. */
    __m128 bias = view[0] ? _mm_add_ps(_mm_set1_ps(0.3125f), _mm_castsi128_ps(_mm_set1_epi32(0xbe80be80)))
                          : _mm_set1_ps(0.5f);
    __m128 scale = _mm_add_ps(_mm_sub_ps(sk_ld(view + 80), origin), _mm_blend_ps(bias, _mm_setzero_ps(), 5));
    for (int i = 0; i < 2; ++i)
        m.row[i] = madd(m.row[3], sk_splat(scale, 2 * i + 1), _mm_mul_ps(m.row[i], sk_splat(scale, 2 * i)));

    _Alignas(32) uint32_t projected[2048 * 4];
    uint8_t keep[8192 / 8];
    for (uint32_t i = 0; i < b->padded; i += 4) {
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
                   (int8_t)view[2] > 0 ? ~0u : 0};
    int kept = nc_decide(ls, b->list, b->scratch, b->nt, b->nv, &k, keep, 0, view[0] ? ls + 0x10d40 : NULL,
                         projected);
    if (kept < 0) return 0;
    for (uint32_t i = 0; i < b->padded; ++i)
        sk_st(ls + b->scratch + 16 * i, _mm_load_ps((const float*)(projected + 4 * i)));
    nc_compact(ls + b->list, keep, b->nt);
    put(ls + base + 0x114, 3u * kept);
    return 1;
}

int gt5p_w4_op_25_cull(spu_context* ctx, uint32_t w4_ctx)
{
    Batch b;
    if (!ready(ctx, w4_ctx) || !batch(ctx->ls + w4_ctx, w4_ctx, &b) || word(ctx->ls + w4_ctx + 0x240))
        return 0;
    return !b.nt || cull(ctx->ls, w4_ctx, &b);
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
static AVX enum Occlusion occlude(Quad* v, uint32_t groups, Quad q, __m128 lo, __m128 hi, uint32_t bit)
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
    int all = 15, any = 0;
    for (uint32_t i = 0; i < groups; ++i) {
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

static AVX int dynamic_pass(uint8_t* ls, uint32_t base, const Batch* b, uint32_t addr, uint32_t count)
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
    for (uint32_t i = 0; i < b->padded; i += 4) {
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
        enum Occlusion r = occlude(vertices, b->padded / 4, occluders[i], lo, hi, 1u << i);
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
    for (uint32_t i = 0; i < count; ++i) store4(ls + addr + 16 + 64 * i, occluders[i]);
    for (uint32_t i = 0; i < b->padded / 4; ++i) store4(ls + b->scratch + 64 * i, vertices[i]);
    put(ls + base + 0x114, 3 * kept);
    return 1;
}

int gt5p_w4_op_2c_dyn(spu_context* ctx, uint32_t w4_ctx)
{
    Batch b;
    if (!ready(ctx, w4_ctx) || !batch(ctx->ls + w4_ctx, w4_ctx, &b)) return 0;
    uint32_t addr = word(ctx->ls + w4_ctx + 0x244);
    if (!span(w4_ctx + 0x500, b.scratch, addr, 16)) return 0;
    uint32_t n = word(ctx->ls + addr);
    if (!n) return 1;
    if (n > 31 || !b.nt || word(ctx->ls + addr + 4) || !span(w4_ctx + 0x500, b.scratch, addr, 16 + n * 64))
        return 0;
    /* F828 overwrites the corners before F970 reads the vertex stream
     * and before FF00 compacts the list. Decline overlapping inputs. */
    uint32_t end = addr + 16 + n * 64;
    if ((addr < b.pos + b.padded * 16 && b.pos < end) ||
        (addr < b.list + ((b.nt + 3) & ~3u) * 8 && b.list < end))
        return 0;
    return dynamic_pass(ctx->ls, w4_ctx, &b, addr, n);
}
