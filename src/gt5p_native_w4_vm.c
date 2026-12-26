/*
 * Native whole-job AVX2 bytecode VM for GT5 01.04 W4 car-render SPU job (b0196FF40).
 * Hooked at func_00005340(w4_ctx); opt-in via GT5P_NATIVE_W4_VM=1 (=0 rollback).
 *
 * Contract: docs/w4-whole-job-contract.md
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "spu_interp.h"
extern u128 spu_rdch(spu_context* ctx, uint32_t ch);
extern void spu_wrch(spu_context* ctx, uint32_t ch, u128 val);

/* Native opcode modules */
extern int gt5p_w4_op_2a_pack(spu_context* ctx, uint32_t w4_ctx);
extern int gt5p_w4_op_21_skin(spu_context* ctx, uint32_t w4_ctx, uint32_t cmd_w0);
extern int gt5p_w4_op_25_cull(spu_context* ctx, uint32_t w4_ctx);
extern int gt5p_w4_op_2c_dyn(spu_context* ctx, uint32_t w4_ctx);

/* Lifted W4 image functions used for fallback / WWS callbacks.
 * 01.04 b0196FF40 and 02.11 b017BD780 are byte-for-byte identical (0x76FF30204F3B9A9E, 55488 B). */
#ifndef GT5P_W4_IMG
#define GT5P_W4_IMG b0196FF40
#endif
#define W4_CAT3_(a, b, c) a##b##c
#define W4_CAT3(a, b, c)  W4_CAT3_(a, b, c)
#define W4_SPU_FN(addr)   W4_CAT3(gt5p_, GT5P_W4_IMG, _spu_func_##addr)

extern void W4_SPU_FN(00004650)(spu_context* ctx);
extern void W4_SPU_FN(00005AE0)(spu_context* ctx);
extern void W4_SPU_FN(000069E0)(spu_context* ctx);
extern void W4_SPU_FN(00006ED0)(spu_context* ctx);
extern void W4_SPU_FN(000072A0)(spu_context* ctx);
extern void W4_SPU_FN(000074A0)(spu_context* ctx);
extern void W4_SPU_FN(00007608)(spu_context* ctx);
extern void W4_SPU_FN(00007610)(spu_context* ctx);
extern void W4_SPU_FN(00007B08)(spu_context* ctx);
extern void W4_SPU_FN(00007C98)(spu_context* ctx);
extern void W4_SPU_FN(00008800)(spu_context* ctx);
extern void W4_SPU_FN(00008880)(spu_context* ctx);
extern void W4_SPU_FN(00008C40)(spu_context* ctx);
extern void W4_SPU_FN(00008E80)(spu_context* ctx);

/* Opcode halfword lengths (matching b0196FF40 LS 0x10A00) */
static const uint8_t k_w4_op_hw[45] = {
    1, 0, 0, 0, 2, 2, 4, 4, 3, 4, 2, 3, 4, 7, 2, 2,
    2, 3, 2, 2, 3, 4, 2, 3, 10, 3, 4, 3, 2, 3, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 2, 1
};

/* Bitmask of the 21 Monza opcodes supported by the native VM */
static const uint64_t k_w4_monza_mask =
    (1ULL << 0x00) | (1ULL << 0x04) | (1ULL << 0x07) | (1ULL << 0x08) |
    (1ULL << 0x09) | (1ULL << 0x0A) | (1ULL << 0x0C) | (1ULL << 0x0E) |
    (1ULL << 0x0F) | (1ULL << 0x13) | (1ULL << 0x14) | (1ULL << 0x18) |
    (1ULL << 0x19) | (1ULL << 0x1F) | (1ULL << 0x21) | (1ULL << 0x23) |
    (1ULL << 0x25) | (1ULL << 0x27) | (1ULL << 0x2A) | (1ULL << 0x2B) |
    (1ULL << 0x2C);

static inline uint32_t w4_rd32(const uint8_t* ls, uint32_t addr) {
    uint32_t v;
    memcpy(&v, ls + (addr & 0x3FFFFu), 4);
    return _byteswap_ulong(v);
}

static inline void w4_wr32(uint8_t* ls, uint32_t addr, uint32_t v) {
    v = _byteswap_ulong(v);
    memcpy(ls + (addr & 0x3FFFFu), &v, 4);
}

static inline uint16_t w4_rd16(const uint8_t* ls, uint32_t addr) {
    uint16_t v;
    memcpy(&v, ls + (addr & 0x3FFFFu), 2);
    return _byteswap_ushort(v);
}

/* Scratch bump allocator matching func_00004040(w4_ctx, size) */
static inline uint32_t w4_bump_alloc(uint8_t* ls, uint32_t w4_ctx, uint32_t size) {
    uint32_t cur = w4_rd32(ls, w4_ctx + 0xA0u);
    uint32_t al  = (size + 15u) & ~15u;
    w4_wr32(ls, w4_ctx + 0xA0u, cur + al);
    return cur;
}

/* Copy descriptor from in_buf + in_off into bump-allocated LS buffer,
 * storing LS ptr at w4_ctx + dst_field_off (matches func_00006680). */
static inline uint32_t w4_copy_desc(uint8_t* ls, uint32_t w4_ctx,
                                    uint32_t in_off, uint32_t size,
                                    uint32_t dst_field_off) {
    uint32_t al = ((size & 0xFFFFu) + 15u) & ~15u;
    uint32_t dst = w4_bump_alloc(ls, w4_ctx, al);
    uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
    w4_wr32(ls, w4_ctx + dst_field_off, dst);
    uint32_t s_addr = (in_buf + (in_off & 0xFFFFu)) & 0x3FFF0u;
    uint32_t d_addr = dst & 0x3FFF0u;
    if (al > 0 && s_addr + al <= 0x40000u && d_addr + al <= 0x40000u) {
        memcpy(ls + d_addr, ls + s_addr, al);
    }
    return dst;
}

/* Load 32 bytes from bytecode stream into SPU r4 (lo16) and r5 (hi16) */
static inline void w4_load_cmd_regs(spu_context* ctx, uint32_t pc) {
    const uint8_t* p = ctx->ls + (pc & 0x3FFFFu);
    /* SPU u128 words are big-endian word-swapped in host u32[0..3] */
    for (int i = 0; i < 4; i++) {
        uint32_t v0, v1;
        memcpy(&v0, p + i * 4, 4);
        memcpy(&v1, p + 16 + i * 4, 4);
        ctx->gpr[4]._u32[i] = _byteswap_ulong(v0);
        ctx->gpr[5]._u32[i] = _byteswap_ulong(v1);
    }
}

/* Invoke a lifted b0196FF40 opcode handler cleanly with w4_ctx in r3 */
static inline void w4_call_lifted(spu_context* ctx, uint32_t w4_ctx,
                                  uint32_t pc, void (*fn)(spu_context*)) {
    memset(&ctx->gpr[3], 0, 16);
    ctx->gpr[3]._u32[0] = w4_ctx;
    w4_load_cmd_regs(ctx, pc);
    ctx->gpr[0]._u32[0] = 0x5548u;
    int32_t si = (int32_t)ctx->image_id;
    ctx->host_depth++;
    fn(ctx);
    spu_drain_call(ctx, 0x5548u);
    ctx->host_depth--;
    spu_img_restore(ctx, si);
}

/* Native op 0x04 (0x069E0): copy 144B job_desc -> +0x1D0, init +0x488=1, prefetch per-lane ring */
static inline void w4_op_04(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) {
    uint8_t* ls = ctx->ls;
    uint32_t in_off = w4_rd16(ls, pc + 2u);
    uint32_t jd = w4_copy_desc(ls, w4_ctx, in_off, 144u, 0x1D0u);
    w4_wr32(ls, w4_ctx + 0x488u, 1u);
    uint32_t poll_ea = w4_rd32(ls, jd + 0x18u);
    if (poll_ea != 0u) {
        /* Rare poll_ea != 0 path: undo bump and let lifted 0x069E0 handle async DMA kick */
        w4_wr32(ls, w4_ctx + 0xA0u, jd);
        w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(000069E0));
        return;
    }
    if (w4_rd32(ls, jd + 0x28u) != 0u) {
        /* 0x06A58 -> 0x06A90: prefetch 16B per-lane ring descriptor into w4_ctx + 0x80 */
        uint32_t wws_ctx = w4_rd32(ls, 0x118A0u);
        uint32_t lane_id = w4_rd32(ls, wws_ctx + 0x0u);
        uint32_t ring_ea = w4_rd32(ls, jd + 0x10u) + (lane_id << 4);
        uint32_t tag = w4_rd32(ls, w4_ctx + 0x98u);
        u128 v; memset(&v, 0, 16);
        v._u32[0] = w4_ctx + 0x80u; spu_wrch(ctx, MFC_LSA, v);
        v._u32[0] = ring_ea;        spu_wrch(ctx, MFC_EAL, v);
        v._u32[0] = 16u;            spu_wrch(ctx, MFC_Size, v);
        v._u32[0] = tag;            spu_wrch(ctx, MFC_TagID, v);
        v._u32[0] = 0x40u;          spu_wrch(ctx, MFC_Cmd, v);
    }
}

/* Native op 0x07 (0x06538): copy 64B stream header -> +0x370, set +0x360/+0x100/+0x104/+0x108 */
static inline void w4_op_07(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) {
    uint8_t* ls = ctx->ls;
    uint32_t in_off = w4_rd16(ls, pc + 2u);
    uint32_t stream_idx = w4_rd16(ls, pc + 4u);
    uint32_t extra_vtx = w4_rd16(ls, pc + 6u);
    uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
    w4_wr32(ls, w4_ctx + 0x360u, stream_idx);
    memcpy(ls + ((w4_ctx + 0x370u) & 0x3FFF0u),
           ls + ((in_buf + in_off) & 0x3FFF0u), 64u);
    uint32_t ent = w4_ctx + 0x370u + (stream_idx << 3);
    uint32_t v0 = w4_rd16(ls, ent + 0u);
    uint32_t v1 = w4_rd16(ls, ent + 2u);
    uint32_t v2 = w4_rd16(ls, ent + 4u);
    uint32_t total = v0 + v1;
    uint32_t min_v = extra_vtx + 16u;
    uint32_t cap = (min_v > total) ? min_v : total;
    uint32_t alloc_bytes = ((cap + 7u) & ~3u) << 4;
    w4_wr32(ls, w4_ctx + 0x100u, total);
    w4_wr32(ls, w4_ctx + 0x104u, total - v2);
    w4_wr32(ls, w4_ctx + 0x108u, alloc_bytes);
}

/* Native op 0x08 (0x068F8): copy self-sized descriptors -> +0x2D0 and +0x2D4 */
static inline void w4_op_08(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) {
    uint8_t* ls = ctx->ls;
    uint32_t off0 = w4_rd16(ls, pc + 2u);
    uint32_t off1 = w4_rd16(ls, pc + 4u);
    uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
    if (off0 != 0u) {
        uint32_t sz0 = w4_rd16(ls, in_buf + off0);
        w4_copy_desc(ls, w4_ctx, off0, sz0, 0x2D0u);
    }
    if (off1 != 0u) {
        uint32_t sz1 = w4_rd16(ls, in_buf + off1);
        w4_copy_desc(ls, w4_ctx, off1, sz1, 0x2D4u);
    }
}

/* Native op 0x14 (0x06428): allocate + optional copy morph/blend slot -> +0x170 + slot*4 */
static inline void w4_op_14(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) {
    uint8_t* ls = ctx->ls;
    uint8_t  flags = ls[(pc + 1u) & 0x3FFFFu];
    uint32_t slot = (flags >> 4) & 0xFu;
    uint32_t in_off = w4_rd16(ls, pc + 2u);
    uint32_t count = w4_rd16(ls, pc + 4u);
    uint32_t sz = ((count + 7u) & ~7u) * 2u;
    if (sz == 0u) return;
    uint32_t desc220 = w4_rd32(ls, w4_ctx + 0x220u);
    if (desc220 != 0u && slot > w4_rd32(ls, desc220)) return;
    uint32_t dst = w4_bump_alloc(ls, w4_ctx, sz);
    w4_wr32(ls, w4_ctx + 0x170u + (slot << 2), dst);
    if ((flags & 0xFu) == 0u) {
        uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
        memcpy(ls + (dst & 0x3FFF0u), ls + ((in_buf + in_off) & 0x3FFF0u), sz);
    }
}

static inline float w4_rd_f32(const uint8_t* ls, uint32_t addr) {
    uint32_t u = w4_rd32(ls, addr);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static inline void w4_wr_f32(uint8_t* ls, uint32_t addr, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    w4_wr32(ls, addr, u);
}

static inline float w4_fma_exact(float a, float b, float c) {
    return (float)((double)a * (double)b + (double)c);
}

static int w4_vm_fma_on_vm(void);

static int w4_vm_wide_on(void) {
    static int s_wide = -1;
    if (__builtin_expect(s_wide < 0, 0)) {
        const char* e = getenv("GT5P_W4_VM_AVX2_WIDE");
        s_wide = !(e && e[0] == '0');
    }
    return s_wide;
}

static int s_w4_vm_avx2_fma;
__attribute__((target("xsave"), noinline))
static int w4_check_avx2_fma(void) {
    int r[4], ok = 0;
    __cpuid(r, 0);
    if (r[0] >= 7) {
        __cpuidex(r, 1, 0);
        if ((r[2] & 0x18001000) == 0x18001000 && (_xgetbv(0) & 6) == 6) {
            __cpuidex(r, 7, 0);
            ok = (r[1] >> 5) & 1;
        }
    }
    __atomic_store_n(&s_w4_vm_avx2_fma, ok ? 1 : -1, __ATOMIC_RELAXED);
    return ok;
}
static inline int w4_cpu_has_avx2_fma(void) {
    int m = __atomic_load_n(&s_w4_vm_avx2_fma, __ATOMIC_RELAXED);
    return m ? m > 0 : w4_check_avx2_fma();
}

__attribute__((target("avx2,fma")))
static void w4_unpack_dec3n_avx2(const uint8_t* ls, uint32_t src_addr, uint32_t stride,
                                 uint8_t* dst, uint32_t vtx_al4,
                                 const float dsc[4], const float dbi[4]) {
    const __m128i bswap32 = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const __m128i sh_le   = _mm_setr_epi8(-1,-1,3,2, -1,-1,2,1, -1,-1,1,0, -1,-1,-1,-1);
    const __m128i v_shl   = _mm_setr_epi32(5, 2, 0, 0);
    const __m128i v_mask  = _mm_setr_epi32((int)0xFFE00000u, (int)0xFFE00000u, (int)0xFFC00000u, 0);
    const __m128  inv2p31 = _mm_set1_ps(1.0f / 2147483648.0f);
    if (w4_vm_fma_on_vm()) {
        const __m128 v_sc = _mm_loadu_ps(dsc);
        const __m128 v_bi = _mm_loadu_ps(dbi);
        for (uint32_t v = 0; v < vtx_al4; v++) {
            uint32_t raw;
            memcpy(&raw, ls + ((src_addr + v * stride) & 0x3FFFFu), 4u);
            __m128i le = _mm_shuffle_epi8(_mm_cvtsi32_si128((int)raw), sh_le);
            __m128i iv = _mm_and_si128(_mm_sllv_epi32(le, v_shl), v_mask);
            __m128  fv = _mm_mul_ps(_mm_cvtepi32_ps(iv), inv2p31);
            __m128  ov = _mm_fmadd_ps(fv, v_sc, v_bi);
            _mm_storeu_si128((__m128i*)(dst + v * 16u), _mm_shuffle_epi8(_mm_castps_si128(ov), bswap32));
        }
        return;
    }
    const __m256d v_sc = _mm256_cvtps_pd(_mm_loadu_ps(dsc));
    const __m256d v_bi = _mm256_cvtps_pd(_mm_loadu_ps(dbi));

    for (uint32_t v = 0; v < vtx_al4; v++) {
        uint32_t raw;
        memcpy(&raw, ls + ((src_addr + v * stride) & 0x3FFFFu), 4u);
        __m128i le = _mm_shuffle_epi8(_mm_cvtsi32_si128((int)raw), sh_le);
        __m128i iv = _mm_and_si128(_mm_sllv_epi32(le, v_shl), v_mask);
        __m128  fv = _mm_mul_ps(_mm_cvtepi32_ps(iv), inv2p31);
        __m256d dv = _mm256_add_pd(_mm256_mul_pd(_mm256_cvtps_pd(fv), v_sc), v_bi);
        __m128  ov = _mm256_cvtpd_ps(dv);
        _mm_storeu_si128((__m128i*)(dst + v * 16u), _mm_shuffle_epi8(_mm_castps_si128(ov), bswap32));
    }
}

__attribute__((target("avx2,fma")))
static void w4_unpack_s16_avx2(const uint8_t* ls, uint32_t src_addr, uint32_t stride,
                               uint32_t comp_cnt, uint8_t* dst, uint32_t vtx_al4,
                               const float sc[4], const float bi[4]) {
    const __m128i bswap32 = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const __m128i bswap16 = _mm_setr_epi8(1,0, 3,2, 5,4, 7,6, -1,-1,-1,-1, -1,-1,-1,-1);
    const __m128i lane_m  = _mm_setr_epi32(comp_cnt > 0 ? -1 : 0, comp_cnt > 1 ? -1 : 0,
                                           comp_cnt > 2 ? -1 : 0, comp_cnt > 3 ? -1 : 0);
    if (w4_vm_fma_on_vm()) {
        if (w4_vm_wide_on()) {
            const __m256i bswap32_2 = _mm256_broadcastsi128_si256(bswap32);
            const __m128i bswap16_8 = _mm_setr_epi8(1,0, 3,2, 5,4, 7,6, 9,8, 11,10, 13,12, 15,14);
            const __m256i lane_m2   = _mm256_broadcastsi128_si256(lane_m);
            const __m256  v_sc2     = _mm256_broadcast_ps((const __m128*)sc);
            const __m256  v_bi2     = _mm256_broadcast_ps((const __m128*)bi);
            uint32_t v = 0;
            for (; v + 2u <= vtx_al4; v += 2u) {
                uint64_t raw0 = 0, raw1 = 0;
                memcpy(&raw0, ls + ((src_addr + v * stride) & 0x3FFFFu), 8u);
                memcpy(&raw1, ls + ((src_addr + (v + 1u) * stride) & 0x3FFFFu), 8u);
                __m128i x01 = _mm_shuffle_epi8(_mm_set_epi64x((long long)raw1, (long long)raw0), bswap16_8);
                __m256i iv  = _mm256_and_si256(_mm256_cvtepi16_epi32(x01), lane_m2);
                __m256  ov  = _mm256_fmadd_ps(_mm256_cvtepi32_ps(iv), v_sc2, v_bi2);
                _mm256_storeu_si256((__m256i*)(dst + v * 16u), _mm256_shuffle_epi8(_mm256_castps_si256(ov), bswap32_2));
            }
            for (; v < vtx_al4; v++) {
                uint64_t raw = 0;
                memcpy(&raw, ls + ((src_addr + v * stride) & 0x3FFFFu), 8u);
                __m128i x = _mm_shuffle_epi8(_mm_cvtsi64_si128((long long)raw), bswap16);
                __m128i iv = _mm_and_si128(_mm_cvtepi16_epi32(x), lane_m);
                __m128  ov = _mm_fmadd_ps(_mm_cvtepi32_ps(iv), _mm_loadu_ps(sc), _mm_loadu_ps(bi));
                _mm_storeu_si128((__m128i*)(dst + v * 16u), _mm_shuffle_epi8(_mm_castps_si128(ov), bswap32));
            }
            return;
        }
        const __m128 v_sc = _mm_loadu_ps(sc);
        const __m128 v_bi = _mm_loadu_ps(bi);
        for (uint32_t v = 0; v < vtx_al4; v++) {
            uint64_t raw = 0;
            memcpy(&raw, ls + ((src_addr + v * stride) & 0x3FFFFu), 8u);
            __m128i x = _mm_shuffle_epi8(_mm_cvtsi64_si128((long long)raw), bswap16);
            __m128i iv = _mm_and_si128(_mm_cvtepi16_epi32(x), lane_m);
            __m128  ov = _mm_fmadd_ps(_mm_cvtepi32_ps(iv), v_sc, v_bi);
            _mm_storeu_si128((__m128i*)(dst + v * 16u), _mm_shuffle_epi8(_mm_castps_si128(ov), bswap32));
        }
        return;
    }
    const __m256d v_sc = _mm256_cvtps_pd(_mm_loadu_ps(sc));
    const __m256d v_bi = _mm256_cvtps_pd(_mm_loadu_ps(bi));

    for (uint32_t v = 0; v < vtx_al4; v++) {
        uint64_t raw = 0;
        memcpy(&raw, ls + ((src_addr + v * stride) & 0x3FFFFu), 8u);
        __m128i x = _mm_shuffle_epi8(_mm_cvtsi64_si128((long long)raw), bswap16);
        __m128i iv = _mm_and_si128(_mm_cvtepi16_epi32(x), lane_m);
        __m256d dv = _mm256_add_pd(_mm256_mul_pd(_mm256_cvtps_pd(_mm_cvtepi32_ps(iv)), v_sc), v_bi);
        __m128  ov = _mm256_cvtpd_ps(dv);
        _mm_storeu_si128((__m128i*)(dst + v * 16u), _mm_shuffle_epi8(_mm_castps_si128(ov), bswap32));
    }
}

__attribute__((target("avx2,fma")))
static void w4_unpack_u8_avx2(const uint8_t* ls, uint32_t src_addr, uint32_t stride,
                              uint32_t comp_cnt, uint8_t* dst, uint32_t vtx_al4,
                              const float sc[4], const float bi[4]) {
    const __m128i bswap32 = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const __m128i lane_m  = _mm_setr_epi32(comp_cnt > 0 ? -1 : 0, comp_cnt > 1 ? -1 : 0,
                                           comp_cnt > 2 ? -1 : 0, comp_cnt > 3 ? -1 : 0);
    if (w4_vm_fma_on_vm()) {
        if (w4_vm_wide_on()) {
            const __m256i bswap32_2 = _mm256_broadcastsi128_si256(bswap32);
            const __m256i lane_m2   = _mm256_broadcastsi128_si256(lane_m);
            const __m256  v_sc2     = _mm256_broadcast_ps((const __m128*)sc);
            const __m256  v_bi2     = _mm256_broadcast_ps((const __m128*)bi);
            uint32_t v = 0;
            for (; v + 2u <= vtx_al4; v += 2u) {
                uint32_t raw0, raw1;
                memcpy(&raw0, ls + ((src_addr + v * stride) & 0x3FFFFu), 4u);
                memcpy(&raw1, ls + ((src_addr + (v + 1u) * stride) & 0x3FFFFu), 4u);
                uint64_t r01 = (uint64_t)raw0 | ((uint64_t)raw1 << 32);
                __m256i iv = _mm256_and_si256(_mm256_cvtepu8_epi32(_mm_cvtsi64_si128((long long)r01)), lane_m2);
                __m256  ov = _mm256_fmadd_ps(_mm256_cvtepi32_ps(iv), v_sc2, v_bi2);
                _mm256_storeu_si256((__m256i*)(dst + v * 16u), _mm256_shuffle_epi8(_mm256_castps_si256(ov), bswap32_2));
            }
            for (; v < vtx_al4; v++) {
                uint32_t raw;
                memcpy(&raw, ls + ((src_addr + v * stride) & 0x3FFFFu), 4u);
                __m128i iv = _mm_and_si128(_mm_cvtepu8_epi32(_mm_cvtsi32_si128((int)raw)), lane_m);
                __m128  ov = _mm_fmadd_ps(_mm_cvtepi32_ps(iv), _mm_loadu_ps(sc), _mm_loadu_ps(bi));
                _mm_storeu_si128((__m128i*)(dst + v * 16u), _mm_shuffle_epi8(_mm_castps_si128(ov), bswap32));
            }
            return;
        }
        const __m128 v_sc = _mm_loadu_ps(sc);
        const __m128 v_bi = _mm_loadu_ps(bi);
        for (uint32_t v = 0; v < vtx_al4; v++) {
            uint32_t raw;
            memcpy(&raw, ls + ((src_addr + v * stride) & 0x3FFFFu), 4u);
            __m128i iv = _mm_and_si128(_mm_cvtepu8_epi32(_mm_cvtsi32_si128((int)raw)), lane_m);
            __m128  ov = _mm_fmadd_ps(_mm_cvtepi32_ps(iv), v_sc, v_bi);
            _mm_storeu_si128((__m128i*)(dst + v * 16u), _mm_shuffle_epi8(_mm_castps_si128(ov), bswap32));
        }
        return;
    }
    const __m256d v_sc = _mm256_cvtps_pd(_mm_loadu_ps(sc));
    const __m256d v_bi = _mm256_cvtps_pd(_mm_loadu_ps(bi));

    for (uint32_t v = 0; v < vtx_al4; v++) {
        uint32_t raw;
        memcpy(&raw, ls + ((src_addr + v * stride) & 0x3FFFFu), 4u);
        __m128i iv = _mm_and_si128(_mm_cvtepu8_epi32(_mm_cvtsi32_si128((int)raw)), lane_m);
        __m256d dv = _mm256_add_pd(_mm256_mul_pd(_mm256_cvtps_pd(_mm_cvtepi32_ps(iv)), v_sc), v_bi);
        __m128  ov = _mm256_cvtpd_ps(dv);
        _mm_storeu_si128((__m128i*)(dst + v * 16u), _mm_shuffle_epi8(_mm_castps_si128(ov), bswap32));
    }
}

/* Native op 0x09 (0x08880): Vertex Unpack (formats 0=f32, 1=f16, 2/3=s16, 4=DEC3N, 5/6=u8).
 * Returns 1 if handled natively, 0 to fall back untouched to lifted 0x08880. */
static int w4_op_09(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) {
    if (!w4_cpu_has_avx2_fma()) return 0;
    uint8_t* ls = ctx->ls;
    uint32_t w0 = w4_rd32(ls, pc);
    uint32_t w1 = w4_rd32(ls, pc + 4u);
    uint32_t copy_raw = (w0 >> 16) & 1u;
    int16_t  pm_val   = (int16_t)(w1 & 0xFFFFu);
    if (copy_raw != 0u || pm_val > 0) return 0; /* rare raw-copy or packed mode -> fallback */

    uint32_t attr_mask = (w1 >> 16) & 0xFFFFu;
    if (attr_mask == 0u) return 1;

    uint32_t d2d0   = w4_rd32(ls, w4_ctx + 0x2D0u);
    uint32_t d2d4   = w4_rd32(ls, w4_ctx + 0x2D4u);
    uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
    uint32_t vtx_cnt = w4_rd32(ls, w4_ctx + 0x100u);
    uint32_t vtx_al4 = (vtx_cnt + 3u) & ~3u;
    uint32_t slot2  = (w0 >> 19) & 14u;
    uint32_t in_off = w0 & 0xFFFFu;
    uint32_t base_src = in_buf + in_off;

    uint32_t hdr_off = w4_rd16(ls, d2d0 + slot2 + 2u);
    uint32_t hdr     = d2d0 + hdr_off;
    uint32_t hdr_w0  = w4_rd32(ls, hdr);
    uint32_t n_attrs = hdr_w0 >> 16;
    uint32_t stride  = hdr_w0 & 0xFFFFu;
    uint32_t tbl     = hdr + 4u;
    uint32_t q_tbl   = tbl + (n_attrs << 2);

    static const uint32_t k_fmt_scale_u[8] = {
        0x3F800000u, 0x3F800000u, 0x38000080u, 0x3F800000u,
        0x3F800000u, 0x3B808081u, 0x3F800000u, 0x3F800000u
    };
    static const uint32_t k_fmt_bias_u[8] = {
        0x00000000u, 0x00000000u, 0x37800080u, 0x00000000u,
        0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u
    };
    uint32_t alloc_bytes = (w4_rd32(ls, w4_ctx + 0x108u) + 3u) & ~3u;
    static const uint32_t k_dec3n_scale_u[4] = { 0x3F801002u, 0x3F801002u, 0x3F802008u, 0x00000000u };
    static const uint32_t k_dec3n_bias_u[4]  = { 0x3A001002u, 0x3A001002u, 0x3A802008u, 0x3F800000u };

    /* Pre-check all formats in attr_mask before mutating state */
    uint32_t chk = attr_mask;
    while (chk) {
        unsigned long bit;
        _BitScanReverse(&bit, chk);
        uint32_t aw = w4_rd32(ls, tbl + (bit << 2));
        uint32_t fmt = (aw >> 20) & 0xFu;
        if (fmt > 6u) return 0;
        chk ^= (1u << bit);
    }

    uint32_t mask = attr_mask;
    while (mask) {
        unsigned long bit;
        _BitScanReverse(&bit, mask);
        mask ^= (1u << bit);

        uint32_t aw = w4_rd32(ls, tbl + (bit << 2));
        uint32_t sem      = (aw >> 24) & 0xFFu;
        uint32_t fmt      = (aw >> 20) & 0xFu;
        uint32_t comp_cnt = (aw >> 16) & 0xFu;
        uint32_t q_flags  = (aw >> 8)  & 0xFFu;
        uint32_t attr_off = aw & 0xFFu;

        uint32_t out_idx = w4_rd32(ls, w4_ctx + 0x250u);
        uint32_t dst_ls  = w4_rd32(ls, w4_ctx + 0xA0u);
        w4_wr32(ls, w4_ctx + 0xA0u, dst_ls + alloc_bytes);
        w4_wr32(ls, w4_ctx + 0x250u, out_idx + 1u);
        w4_wr32(ls, w4_ctx + 0x260u + (out_idx << 2), dst_ls);
        ls[(w4_ctx + 0x2A0u + out_idx) & 0x3FFFFu] = (uint8_t)sem;
        if (sem >= 1u && sem <= 16u) {
            w4_wr32(ls, w4_ctx + 0x2B0u + ((sem - 1u) << 2), dst_ls);
        }

        /* Compute per-lane scale (sc[4]) and bias (bi[4]) matching 0x89CC */
        float sc[4], bi[4];
        float f_sc, f_bi;
        memcpy(&f_sc, &k_fmt_scale_u[fmt], 4);
        memcpy(&f_bi, &k_fmt_bias_u[fmt], 4);
        if (q_flags & 0x80u) {
            uint32_t q_base = (q_flags & 0x40u) ? d2d4 : d2d0;
            uint32_t q_idx  = q_flags & 0xFu;
            uint32_t q_off  = w4_rd16(ls, q_tbl + (q_idx << 1));
            uint32_t sc_addr = q_base + q_off;
            uint32_t bi_addr = sc_addr + (comp_cnt << 2);
            for (int k = 0; k < 4; k++) {
                float s = w4_rd_f32(ls, sc_addr + (uint32_t)k * 4u);
                float b = w4_rd_f32(ls, bi_addr + (uint32_t)k * 4u);
                sc[k] = s * f_sc;
                bi[k] = w4_fma_exact(s, f_bi, b);
            }
        } else {
            for (int k = 0; k < 4; k++) {
                sc[k] = f_sc;
                bi[k] = f_bi;
            }
        }

        uint32_t src_addr = base_src + attr_off;
        uint8_t* dst = ls + (dst_ls & 0x3FFF0u);

        if (fmt == 0u) {
            /* float4 (0x9080 -> 0x9138): direct copy of comp_cnt floats, pad 0/0/0/1 */
            if (w4_vm_wide_on() && comp_cnt >= 4u) {
                for (uint32_t v = 0; v < vtx_al4; v++) {
                    uint32_t sa = (src_addr + v * stride) & 0x3FFFFu;
                    if (sa + 16u <= 0x40000u) memcpy(dst + v * 16u, ls + sa, 16u);
                    else for (uint32_t k = 0; k < 4u; k++) memcpy(dst + v * 16u + k * 4u, ls + ((sa + k * 4u) & 0x3FFFFu), 4u);
                }
            } else if (w4_vm_wide_on() && comp_cnt == 3u) {
                const uint32_t one_be = _byteswap_ulong(0x3F800000u);
                for (uint32_t v = 0; v < vtx_al4; v++) {
                    uint32_t sa = (src_addr + v * stride) & 0x3FFFFu;
                    uint8_t* d = dst + v * 16u;
                    if (sa + 12u <= 0x40000u) memcpy(d, ls + sa, 12u);
                    else for (uint32_t k = 0; k < 3u; k++) memcpy(d + k * 4u, ls + ((sa + k * 4u) & 0x3FFFFu), 4u);
                    memcpy(d + 12u, &one_be, 4u);
                }
            } else {
                for (uint32_t v = 0; v < vtx_al4; v++) {
                    uint32_t sa = (src_addr + v * stride) & 0x3FFFFu;
                    uint8_t* d = dst + v * 16u;
                    for (uint32_t k = 0; k < 4u; k++) {
                        if (k < comp_cnt) {
                            memcpy(d + k * 4u, ls + ((sa + k * 4u) & 0x3FFFFu), 4u);
                        } else {
                            uint32_t pad = (k == 3u) ? 0x3F800000u : 0u;
                            w4_wr32(d, k * 4u, pad);
                        }
                    }
                }
            }
        } else if (fmt == 1u) {
            /* float16 (0x9200 -> 0x9300) */
            for (uint32_t v = 0; v < vtx_al4; v++) {
                uint32_t sa = (src_addr + v * stride) & 0x3FFFFu;
                uint8_t* d = dst + v * 16u;
                for (uint32_t k = 0; k < 4u; k++) {
                    if (k < comp_cnt) {
                        uint16_t h = w4_rd16(ls, sa + k * 2u);
                        uint32_t w = (uint32_t)h << 16;
                        uint32_t out_u = ((uint32_t)((int32_t)w >> 3)) & ~0x70000000u;
                        if ((h & 0x7FFFu) != 0u) out_u += 0x38000000u;
                        w4_wr32(d, k * 4u, out_u);
                    } else {
                        uint32_t pad = (k == 3u) ? 0x3F800000u : 0u;
                        w4_wr32(d, k * 4u, pad);
                    }
                }
            }
        } else if (fmt == 2u || fmt == 3u) {
            /* snorm16 / s16 (0x9410 -> 0x9500) */
            w4_unpack_s16_avx2(ls, src_addr, stride, comp_cnt, dst, vtx_al4, sc, bi);
        } else if (fmt == 4u) {
            /* DEC3N 11_11_10 (0x95C0 -> 0x96A0) */
            float dsc[4], dbi[4];
            for (int k = 0; k < 4; k++) {
                float ks, kb;
                memcpy(&ks, &k_dec3n_scale_u[k], 4);
                memcpy(&kb, &k_dec3n_bias_u[k], 4);
                dbi[k] = w4_fma_exact(kb, sc[k], bi[k]);
                dsc[k] = sc[k] * ks;
            }
            w4_unpack_dec3n_avx2(ls, src_addr, stride, dst, vtx_al4, dsc, dbi);
        } else {
            /* fmt 5/6: ubyte4 (0x9400 -> 0x9500) */
            w4_unpack_u8_avx2(ls, src_addr, stride, comp_cnt, dst, vtx_al4, sc, bi);
        }
    }
    return 1;
}

/* AVX2 weight blend matching 0xA4C0: dst[i] = fma(b[i], 1-t, a[i]*t) in big-endian float4.
 * Uses double intermediate for exact match to spu_fma(b, 1-t, spu_fm(a, t)). */
__attribute__((target("avx2,fma")))
static void w4_blend_weights_avx2(uint8_t* dst, const uint8_t* b_src, uint32_t n_qwords,
                                  float t, float one_minus_t) {
    const __m128i bswap = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const __m256d vt = _mm256_set1_pd((double)t);
    const __m256d v1mt = _mm256_set1_pd((double)one_minus_t);
    uint32_t n4 = (n_qwords + 3u) & ~3u;
    for (uint32_t i = 0; i < n4; i++) {
        __m128i ai = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(dst + i * 16u)), bswap);
        __m128i bi = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(b_src + i * 16u)), bswap);
        __m256d ad = _mm256_cvtps_pd(_mm_castsi128_ps(ai));
        __m256d bd = _mm256_cvtps_pd(_mm_castsi128_ps(bi));
        /* Match spu_fm(a, t) rounded to float32, then spu_fma(b, 1-t, prod) */
        __m256d prod = _mm256_cvtps_pd(_mm256_cvtpd_ps(_mm256_mul_pd(ad, vt)));
        __m128 res = _mm256_cvtpd_ps(_mm256_fmadd_pd(bd, v1mt, prod));
        _mm_storeu_si128((__m128i*)(dst + i * 16u), _mm_shuffle_epi8(_mm_castps_si128(res), bswap));
    }
}

/* Native op 0x18 (0x08C40): copy skinning control/bone/step streams + AVX2 u8 weight unpack -> +0x150 */
static int w4_op_18(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) {
    if (!w4_cpu_has_avx2_fma()) return 0;
    uint8_t* ls = ctx->ls;
    uint8_t flags = ls[(pc + 1u) & 0x3FFFFu] & 0xFu;
    uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
    uint32_t off0 = w4_rd16(ls, pc +  2u), len0 = w4_rd16(ls, pc +  4u);
    uint32_t off1 = w4_rd16(ls, pc +  6u), len1 = w4_rd16(ls, pc +  8u);
    uint32_t off2 = w4_rd16(ls, pc + 10u), len2 = w4_rd16(ls, pc + 12u);
    uint32_t off3 = w4_rd16(ls, pc + 14u);
    uint32_t off4 = w4_rd16(ls, pc + 16u), len3 = w4_rd16(ls, pc + 18u);

    uint32_t al0 = (len0 + 16u) & ~15u;
    uint32_t al1 = (len1 + 15u) & ~15u;
    uint32_t al2 = (len2 + 15u) & ~15u;
    uint32_t len3_adj = (flags == 0u) ? len3 : (len3 >> 2);
    uint32_t al3 = (len3_adj + 15u) & ~15u;

    uint32_t dst0 = w4_rd32(ls, w4_ctx + 0xA0u);
    uint32_t dst1 = dst0 + al0;
    uint32_t dst2 = dst1 + al1;
    uint32_t dst3 = dst2 + al2;
    uint32_t end  = dst3 + (al3 << 2);
    if (off4 != 0u && end + (al3 << 2) > SPU_LS_SIZE) return 0;
    w4_wr32(ls, w4_ctx + 0xA0u, end);
    w4_wr32(ls, w4_ctx + 0x150u, dst0);
    w4_wr32(ls, w4_ctx + 0x154u, dst1);
    w4_wr32(ls, w4_ctx + 0x158u, dst2);
    w4_wr32(ls, w4_ctx + 0x15Cu, dst3);

    /* Copy control bytes (al0 - 16 bytes) + write sentinel 0x08 at dst0 + len0 */
    if (al0 > 16u) {
        memcpy(ls + (dst0 & 0x3FFF0u), ls + ((in_buf + off0) & 0x3FFF0u), al0 - 16u);
    }
    /* Last 16B quad at dst1 - 16 comes from src0 + (len0 & ~15) with byte (len0 & 15) = 8 */
    uint32_t tail_off = len0 & ~15u;
    memcpy(ls + ((dst1 - 16u) & 0x3FFF0u), ls + ((in_buf + off0 + tail_off) & 0x3FFF0u), 16u);
    ls[((dst1 - 16u) + (len0 & 15u)) & 0x3FFFFu] = 8u;

    if (al1 > 0u) memcpy(ls + (dst1 & 0x3FFF0u), ls + ((in_buf + off1) & 0x3FFF0u), al1);
    if (al2 > 0u) memcpy(ls + (dst2 & 0x3FFF0u), ls + ((in_buf + off2) & 0x3FFF0u), al2);

    if (al3 > 0u) {
        if (flags == 0u) {
            float sc[4], bi[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            uint32_t sc_u = 0x3B808081u;
            float f_sc; memcpy(&f_sc, &sc_u, 4);
            sc[0] = sc[1] = sc[2] = sc[3] = f_sc;
            w4_unpack_u8_avx2(ls, in_buf + off3, 4u, 4u, ls + (dst3 & 0x3FFF0u), al3 >> 2, sc, bi);
        } else {
            memcpy(ls + (dst3 & 0x3FFF0u), ls + ((in_buf + off3) & 0x3FFF0u), al3 << 2);
        }
        if (off4 != 0u) {
            if (flags == 0u) {
                float sc[4], bi[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                uint32_t sc_u = 0x3B808081u;
                float f_sc; memcpy(&f_sc, &sc_u, 4);
                sc[0] = sc[1] = sc[2] = sc[3] = f_sc;
                w4_unpack_u8_avx2(ls, in_buf + off4, 4u, 4u, ls + (end & 0x3FFF0u), al3 >> 2, sc, bi);
            } else {
                memcpy(ls + (end & 0x3FFF0u), ls + ((in_buf + off4) & 0x3FFF0u), al3 << 2);
            }
            uint32_t p210 = w4_rd32(ls, w4_ctx + 0x210u);
            uint32_t p230 = w4_rd32(ls, w4_ctx + 0x230u);
            uint32_t tu = p230 ? w4_rd32(ls, p230) : (p210 ? w4_rd32(ls, p210) : 0u);
            float t; memcpy(&t, &tu, 4);
            w4_blend_weights_avx2(ls + (dst3 & 0x3FFF0u), ls + (end & 0x3FFF0u),
                                  al3 >> 2, t, 1.0f - t);
        }
    }
    return 1;
}

/* Native op 0x19 (0x08800): copy skinning bone matrices (count*48B) -> +0x160 */
static int w4_op_19(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) {
    uint8_t* ls = ctx->ls;
    uint8_t flags = ls[(pc + 1u) & 0x3FFFFu] & 0xFu;
    if (flags == 0u) return 0; /* 0x9780 transpose mode -> fallback */
    uint32_t in_off = w4_rd16(ls, pc + 2u);
    uint32_t count  = w4_rd16(ls, pc + 4u);
    uint32_t sz     = ((count + 1u) & ~1u) * 48u;
    uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
    uint32_t dst    = w4_bump_alloc(ls, w4_ctx, sz);
    w4_wr32(ls, w4_ctx + 0x160u, dst);
    if (sz > 0u) {
        memcpy(ls + (dst & 0x3FFF0u), ls + ((in_buf + in_off) & 0x3FFF0u), sz);
    }
    return 1;
}

__attribute__((target("ssse3")))
static void w4_pack_tris_64to48_ssse3(uint8_t* dst, const uint8_t* src, uint32_t groups8) {
    const __m128i sh = _mm_setr_epi8(0,1,2,3,4,5, 8,9,10,11,12,13, -1,-1,-1,-1);
    for (uint32_t g = 0; g < groups8; g++) {
        const uint8_t* s = src + g * 64u;
        uint8_t* d = dst + g * 48u;
        __m128i c0 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(s +  0)), sh);
        __m128i c1 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(s + 16)), sh);
        __m128i c2 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(s + 32)), sh);
        __m128i c3 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(s + 48)), sh);
        _mm_storeu_si128((__m128i*)(d +  0), _mm_or_si128(c0, _mm_slli_si128(c1, 12)));
        _mm_storeu_si128((__m128i*)(d + 16), _mm_or_si128(_mm_srli_si128(c1, 4), _mm_slli_si128(c2, 8)));
        _mm_storeu_si128((__m128i*)(d + 32), _mm_or_si128(_mm_srli_si128(c2, 8), _mm_slli_si128(c3, 4)));
    }
}

/* Native op 0x27 (0x062F0 + 0x0DF00): set +0x410=1, alloc output staging, pack 64B->48B u16 tris */
static inline void w4_op_27(spu_context* ctx, uint32_t w4_ctx) {
    uint8_t* ls = ctx->ls;
    uint32_t end   = w4_rd32(ls, w4_ctx + 0x114u);
    uint32_t start = w4_rd32(ls, w4_ctx + 0x118u);
    w4_wr32(ls, w4_ctx + 0x410u, 1u);
    /* tri_count = (end - start) / 3 using exact SPU mpyu(diff, 0xAAAB) >> 17 */
    uint32_t diff = (end - start) & 0xFFFFu;
    uint32_t tri_cnt = ((diff * 0xAAABu) >> 17) & 0xFFFFu;
    uint32_t groups8 = (tri_cnt + 7u) >> 3;
    uint32_t out_bytes = (groups8 * 3u) << 4; /* 48 B per 8 triangles */

    /* Call lifted 0x04650(w4_ctx, out_bytes, 128, w4_ctx+0x11C, 0) to allocate in output staging */
    memset(&ctx->gpr[3], 0, 16);
    memset(&ctx->gpr[4], 0, 16);
    memset(&ctx->gpr[5], 0, 16);
    memset(&ctx->gpr[6], 0, 16);
    memset(&ctx->gpr[7], 0, 16);
    ctx->gpr[3]._u32[0] = w4_ctx;
    ctx->gpr[4]._u32[0] = out_bytes;
    ctx->gpr[5]._u32[0] = 128u;
    ctx->gpr[6]._u32[0] = w4_ctx + 0x11Cu;
    ctx->gpr[7]._u32[0] = 0u;
    ctx->gpr[0]._u32[0] = 0x637Cu;
    int32_t si = (int32_t)ctx->image_id;
    ctx->host_depth++;
    W4_SPU_FN(00004650)(ctx);
    spu_drain_call(ctx, 0x637Cu);
    ctx->host_depth--;
    spu_img_restore(ctx, si);

    uint32_t dst_ls = ctx->gpr[3]._u32[0] & 0x3FFF0u;
    uint32_t src_ls = w4_rd32(ls, w4_ctx + 0x110u) & 0x3FFF0u;
    if (tri_cnt == 0u) return;

    /* Exact 0xDF00/0xDF20 pipeline: strip 4th u16 pad from every 8-byte triangle (64B -> 48B) */
    uint32_t iters = (tri_cnt + 15u) >> 3;
    const uint8_t* src = ls + src_ls;
    uint8_t* dst = ls + dst_ls;
    /* Note: lifted 0xDF20 is software-pipelined (writes previous iter's r9/r10/r11 on iter 0,
     * then advances dst by 48 starting on iter 1). Match exact written bytes for groups8 groups! */
    if (w4_vm_wide_on() && w4_cpu_has_avx2_fma()) {
        w4_pack_tris_64to48_ssse3(dst, src, groups8);
    } else {
        for (uint32_t g = 0; g < groups8; g++) {
            const uint8_t* s = src + g * 64u;
            uint8_t* d = dst + g * 48u;
            memcpy(d +  0, s +  0, 6);
            memcpy(d +  6, s +  8, 6);
            memcpy(d + 12, s + 16, 6);
            memcpy(d + 18, s + 24, 6);
            memcpy(d + 24, s + 32, 6);
            memcpy(d + 30, s + 40, 6);
            memcpy(d + 36, s + 48, 6);
            memcpy(d + 42, s + 56, 6);
        }
    }
    (void)iters;
}

static int w4_vm_fma_on_vm(void) {
    static int s_fma = -1;
    if (__builtin_expect(s_fma < 0, 0)) {
        const char* e = getenv("GT5P_W4_VM_FMA");
        s_fma = (e && e[0] == '1') ? 1 : 0;
    }
    return s_fma;
}

/* Native op 0x0A (0x06ED0 -> 0x06B40 -> 0x06D20 -> 0x09900):
 * Bit-packed quantized vertex attribute decompressor (AVX2+FMA exact double-rounded FMA). */
static __attribute__((target("avx2,fma"))) void w4_op_0a_avx2(
    const uint8_t* src, uint8_t* dst, uint32_t count8,
    uint32_t b0, uint32_t b1, uint32_t b2, uint32_t b3,
    const uint32_t off_u32[4], const float scale_f[4], const float bias_f[4])
{
    const int fma = w4_vm_fma_on_vm();
    const int wide = fma && w4_vm_wide_on();
    const __m128  vs_f = _mm_loadu_ps(scale_f);
    const __m128  vb_f = _mm_loadu_ps(bias_f);
    const __m256d v_scale = _mm256_cvtps_pd(vs_f);
    const __m256d v_bias  = _mm256_cvtps_pd(vb_f);
    const __m128i bsw = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const __m256i bsw2 = _mm256_broadcastsi128_si256(bsw);
    const __m256  vs_f2 = _mm256_broadcast_ps((const __m128*)scale_f);
    const __m256  vb_f2 = _mm256_broadcast_ps((const __m128*)bias_f);

    const uint32_t m0 = (b0 ? ((1u << b0) - 1u) : 0u);
    const uint32_t m1 = (b1 ? ((1u << b1) - 1u) : 0u);
    const uint32_t m2 = (b2 ? ((1u << b2) - 1u) : 0u);
    const uint32_t m3 = (b3 ? ((1u << b3) - 1u) : 0u);
    const uint32_t o0 = 0u, o1 = b0, o2 = b0 + b1, o3 = b0 + b1 + b2;
    const uint32_t stride_bits = o3 + b3;
    const uint32_t s0 = 32u - b0, s1 = 32u - b1, s2 = 32u - b2, s3 = 32u - b3;

    uint32_t bitpos = 0;
    if (b3 == 0u && stride_bits <= 56u) {
        const uint32_t sh0 = 64u - b0, sh1 = 64u - b1, sh2 = 64u - b2;
        if (wide) {
            uint32_t i = 0;
            for (; i + 2u <= count8; i += 2u) {
                uint64_t raw0, raw1;
                memcpy(&raw0, src + (bitpos >> 3), 8);
                uint64_t v0 = _byteswap_uint64(raw0) << (bitpos & 7u);
                uint32_t u0a = b0 ? (uint32_t)(v0 >> sh0) : 0u; v0 <<= b0;
                uint32_t u1a = b1 ? (uint32_t)(v0 >> sh1) : 0u; v0 <<= b1;
                uint32_t u2a = b2 ? (uint32_t)(v0 >> sh2) : 0u;
                bitpos += stride_bits;

                memcpy(&raw1, src + (bitpos >> 3), 8);
                uint64_t v1 = _byteswap_uint64(raw1) << (bitpos & 7u);
                uint32_t u0b = b0 ? (uint32_t)(v1 >> sh0) : 0u; v1 <<= b0;
                uint32_t u1b = b1 ? (uint32_t)(v1 >> sh1) : 0u; v1 <<= b1;
                uint32_t u2b = b2 ? (uint32_t)(v1 >> sh2) : 0u;
                bitpos += stride_bits;

                __m256i xi = _mm256_setr_epi32(
                    (int)((0x3F800000u | (u0a << 2)) + off_u32[0]),
                    (int)((0x3F800000u | (u1a << 2)) + off_u32[1]),
                    (int)((0x3F800000u | (u2a << 2)) + off_u32[2]),
                    (int)(0x3F800000u + off_u32[3]),
                    (int)((0x3F800000u | (u0b << 2)) + off_u32[0]),
                    (int)((0x3F800000u | (u1b << 2)) + off_u32[1]),
                    (int)((0x3F800000u | (u2b << 2)) + off_u32[2]),
                    (int)(0x3F800000u + off_u32[3]));
                __m256 yf = _mm256_fmadd_ps(_mm256_castsi256_ps(xi), vs_f2, vb_f2);
                _mm256_storeu_si256((__m256i*)(dst + i * 16u), _mm256_shuffle_epi8(_mm256_castps_si256(yf), bsw2));
            }
            for (; i < count8; i++) {
                uint64_t raw;
                memcpy(&raw, src + (bitpos >> 3), 8);
                uint64_t v = _byteswap_uint64(raw) << (bitpos & 7u);
                uint32_t u0 = b0 ? (uint32_t)(v >> sh0) : 0u; v <<= b0;
                uint32_t u1 = b1 ? (uint32_t)(v >> sh1) : 0u; v <<= b1;
                uint32_t u2 = b2 ? (uint32_t)(v >> sh2) : 0u;
                bitpos += stride_bits;
                __m128i xi = _mm_setr_epi32(
                    (int)((0x3F800000u | (u0 << 2)) + off_u32[0]),
                    (int)((0x3F800000u | (u1 << 2)) + off_u32[1]),
                    (int)((0x3F800000u | (u2 << 2)) + off_u32[2]),
                    (int)(0x3F800000u + off_u32[3]));
                __m128 yf = _mm_fmadd_ps(_mm_castsi128_ps(xi), vs_f, vb_f);
                _mm_store_si128((__m128i*)(dst + i * 16u), _mm_shuffle_epi8(_mm_castps_si128(yf), bsw));
            }
            return;
        }
        for (uint32_t i = 0; i < count8; i++) {
            uint64_t raw;
            memcpy(&raw, src + (bitpos >> 3), 8);
            uint64_t v = _byteswap_uint64(raw) << (bitpos & 7u);
            uint32_t u0 = b0 ? (uint32_t)(v >> sh0) : 0u; v <<= b0;
            uint32_t u1 = b1 ? (uint32_t)(v >> sh1) : 0u; v <<= b1;
            uint32_t u2 = b2 ? (uint32_t)(v >> sh2) : 0u;
            bitpos += stride_bits;

            __m128i xi = _mm_setr_epi32(
                (int)((0x3F800000u | (u0 << 2)) + off_u32[0]),
                (int)((0x3F800000u | (u1 << 2)) + off_u32[1]),
                (int)((0x3F800000u | (u2 << 2)) + off_u32[2]),
                (int)(0x3F800000u + off_u32[3]));
            __m256d xd = _mm256_cvtps_pd(_mm_castsi128_ps(xi));
            __m256d yd = _mm256_fmadd_pd(xd, v_scale, v_bias);
            __m128i out = _mm_shuffle_epi8(_mm_castps_si128(_mm256_cvtpd_ps(yd)), bsw);
            _mm_store_si128((__m128i*)(dst + i * 16u), out);
        }
        return;
    }
    if (wide) {
        uint32_t i = 0;
        for (; i + 2u <= count8; i += 2u) {
            uint32_t w0, w1, w2, w3;
            uint32_t p0 = bitpos + o0; memcpy(&w0, src + (p0 >> 3), 4);
            uint32_t u0a = b0 ? ((_byteswap_ulong(w0) >> (s0 - (p0 & 7u))) & m0) : 0u;
            uint32_t p1 = bitpos + o1; memcpy(&w1, src + (p1 >> 3), 4);
            uint32_t u1a = b1 ? ((_byteswap_ulong(w1) >> (s1 - (p1 & 7u))) & m1) : 0u;
            uint32_t p2 = bitpos + o2; memcpy(&w2, src + (p2 >> 3), 4);
            uint32_t u2a = b2 ? ((_byteswap_ulong(w2) >> (s2 - (p2 & 7u))) & m2) : 0u;
            uint32_t p3 = bitpos + o3; memcpy(&w3, src + (p3 >> 3), 4);
            uint32_t u3a = b3 ? ((_byteswap_ulong(w3) >> (s3 - (p3 & 7u))) & m3) : 0u;
            bitpos += stride_bits;

            p0 = bitpos + o0; memcpy(&w0, src + (p0 >> 3), 4);
            uint32_t u0b = b0 ? ((_byteswap_ulong(w0) >> (s0 - (p0 & 7u))) & m0) : 0u;
            p1 = bitpos + o1; memcpy(&w1, src + (p1 >> 3), 4);
            uint32_t u1b = b1 ? ((_byteswap_ulong(w1) >> (s1 - (p1 & 7u))) & m1) : 0u;
            p2 = bitpos + o2; memcpy(&w2, src + (p2 >> 3), 4);
            uint32_t u2b = b2 ? ((_byteswap_ulong(w2) >> (s2 - (p2 & 7u))) & m2) : 0u;
            p3 = bitpos + o3; memcpy(&w3, src + (p3 >> 3), 4);
            uint32_t u3b = b3 ? ((_byteswap_ulong(w3) >> (s3 - (p3 & 7u))) & m3) : 0u;
            bitpos += stride_bits;

            __m256i xi = _mm256_setr_epi32(
                (int)((0x3F800000u | (u0a << 2)) + off_u32[0]),
                (int)((0x3F800000u | (u1a << 2)) + off_u32[1]),
                (int)((0x3F800000u | (u2a << 2)) + off_u32[2]),
                (int)((0x3F800000u | (u3a << 2)) + off_u32[3]),
                (int)((0x3F800000u | (u0b << 2)) + off_u32[0]),
                (int)((0x3F800000u | (u1b << 2)) + off_u32[1]),
                (int)((0x3F800000u | (u2b << 2)) + off_u32[2]),
                (int)((0x3F800000u | (u3b << 2)) + off_u32[3]));
            __m256 yf = _mm256_fmadd_ps(_mm256_castsi256_ps(xi), vs_f2, vb_f2);
            _mm256_storeu_si256((__m256i*)(dst + i * 16u), _mm256_shuffle_epi8(_mm256_castps_si256(yf), bsw2));
        }
        for (; i < count8; i++) {
            uint32_t w0, w1, w2, w3;
            uint32_t p0 = bitpos + o0; memcpy(&w0, src + (p0 >> 3), 4);
            uint32_t u0 = b0 ? ((_byteswap_ulong(w0) >> (s0 - (p0 & 7u))) & m0) : 0u;
            uint32_t p1 = bitpos + o1; memcpy(&w1, src + (p1 >> 3), 4);
            uint32_t u1 = b1 ? ((_byteswap_ulong(w1) >> (s1 - (p1 & 7u))) & m1) : 0u;
            uint32_t p2 = bitpos + o2; memcpy(&w2, src + (p2 >> 3), 4);
            uint32_t u2 = b2 ? ((_byteswap_ulong(w2) >> (s2 - (p2 & 7u))) & m2) : 0u;
            uint32_t p3 = bitpos + o3; memcpy(&w3, src + (p3 >> 3), 4);
            uint32_t u3 = b3 ? ((_byteswap_ulong(w3) >> (s3 - (p3 & 7u))) & m3) : 0u;
            bitpos += stride_bits;
            __m128i xi = _mm_setr_epi32(
                (int)((0x3F800000u | (u0 << 2)) + off_u32[0]),
                (int)((0x3F800000u | (u1 << 2)) + off_u32[1]),
                (int)((0x3F800000u | (u2 << 2)) + off_u32[2]),
                (int)((0x3F800000u | (u3 << 2)) + off_u32[3]));
            __m128 yf = _mm_fmadd_ps(_mm_castsi128_ps(xi), vs_f, vb_f);
            _mm_store_si128((__m128i*)(dst + i * 16u), _mm_shuffle_epi8(_mm_castps_si128(yf), bsw));
        }
        return;
    }
    for (uint32_t i = 0; i < count8; i++) {
        uint32_t w0, w1, w2, w3;
        uint32_t p0 = bitpos + o0;
        memcpy(&w0, src + (p0 >> 3), 4);
        uint32_t u0 = b0 ? ((_byteswap_ulong(w0) >> (s0 - (p0 & 7u))) & m0) : 0u;

        uint32_t p1 = bitpos + o1;
        memcpy(&w1, src + (p1 >> 3), 4);
        uint32_t u1 = b1 ? ((_byteswap_ulong(w1) >> (s1 - (p1 & 7u))) & m1) : 0u;

        uint32_t p2 = bitpos + o2;
        memcpy(&w2, src + (p2 >> 3), 4);
        uint32_t u2 = b2 ? ((_byteswap_ulong(w2) >> (s2 - (p2 & 7u))) & m2) : 0u;

        uint32_t p3 = bitpos + o3;
        memcpy(&w3, src + (p3 >> 3), 4);
        uint32_t u3 = b3 ? ((_byteswap_ulong(w3) >> (s3 - (p3 & 7u))) & m3) : 0u;

        bitpos += stride_bits;

        __m128i xi = _mm_setr_epi32(
            (int)((0x3F800000u | (u0 << 2)) + off_u32[0]),
            (int)((0x3F800000u | (u1 << 2)) + off_u32[1]),
            (int)((0x3F800000u | (u2 << 2)) + off_u32[2]),
            (int)((0x3F800000u | (u3 << 2)) + off_u32[3]));
        __m256d xd = _mm256_cvtps_pd(_mm_castsi128_ps(xi));
        __m256d yd = _mm256_fmadd_pd(xd, v_scale, v_bias);
        __m128i out = _mm_shuffle_epi8(_mm_castps_si128(_mm256_cvtpd_ps(yd)), bsw);
        _mm_store_si128((__m128i*)(dst + i * 16u), out);
    }
}

static int w4_op_0a(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) {
    if (!w4_cpu_has_avx2_fma()) return 0;

    uint8_t* ls = ctx->ls;
    uint8_t flags = ls[(pc + 1u) & 0x3FFFFu];
    uint32_t slot = (flags >> 1) & 15u;
    uint32_t in_off = w4_rd16(ls, pc + 2u);
    uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
    uint32_t src = (in_buf + in_off) & 0x3FFFFu;
    uint32_t desc2d4 = w4_rd32(ls, w4_ctx + 0x2D4u);
    uint32_t ent = (desc2d4 + 8u + slot * 8u) & 0x3FFFFu;
    if (ent + 8u > 0x40000u) return 0;

    uint8_t attr_type = ls[ent];
    uint8_t b1_byte = ls[ent + 1u];
    uint32_t sub_flags = (b1_byte >> 4) & 0xFu;
    uint32_t n_comps = b1_byte & 0xFu;
    uint32_t bits0 = ls[ent + 4u];
    uint32_t bits1 = ls[ent + 5u];
    uint32_t bits2 = ls[ent + 6u];
    uint32_t bits3 = ls[ent + 7u];
    if (bits0 > 16u || bits1 > 16u || bits2 > 16u || bits3 > 16u) return 0;

    uint32_t nv = w4_rd32(ls, w4_ctx + 0x100u);
    uint32_t nv4 = (nv + 3u) & ~3u;
    uint32_t count = ((uint16_t)(nv4 - 1u) <= 7u) ? 12u : nv4;
    uint32_t count8 = (count + 7u) & ~7u;
    uint32_t alloc_bytes = w4_rd32(ls, w4_ctx + 0x108u);
    uint32_t cur_a0 = w4_rd32(ls, w4_ctx + 0xA0u);
    if (cur_a0 + alloc_bytes > 0x40000u || cur_a0 + count8 * 16u > 0x40000u) return 0;
    uint32_t stride_bits = bits0 + bits1 + bits2 + bits3;
    if (src + ((count8 * stride_bits + 31u) >> 3) + 4u > 0x40000u) return 0;

    uint32_t q_base = ((sub_flags & 4u) == 0u) ? w4_rd32(ls, w4_ctx + 0x2D0u) : desc2d4;
    uint32_t q_off = w4_rd16(ls, ent + 2u);
    uint32_t p_scale = (q_base + q_off) & 0x3FFFFu;
    uint32_t p_bias  = (p_scale + n_comps * 4u) & 0x3FFFFu;
    uint32_t p_off   = (p_bias + n_comps * 4u) & 0x3FFFFu;
    if (p_scale + 16u > 0x40000u || p_bias + 16u > 0x40000u) return 0;
    if ((sub_flags & 2u) && p_off + 16u > 0x40000u) return 0;

    float scale_f[4], bias_f[4];
    uint32_t off_u32[4] = { 0u, 0u, 0u, 0u };
    for (int c = 0; c < 4; c++) {
        uint32_t su = w4_rd32(ls, p_scale + (uint32_t)c * 4u);
        uint32_t bu = w4_rd32(ls, p_bias + (uint32_t)c * 4u);
        memcpy(&scale_f[c], &su, 4);
        memcpy(&bias_f[c], &bu, 4);
        if (sub_flags & 2u)
            off_u32[c] = w4_rd32(ls, p_off + (uint32_t)c * 4u);
    }

    uint32_t dst = w4_bump_alloc(ls, w4_ctx, alloc_bytes);
    uint32_t attr_idx = w4_rd32(ls, w4_ctx + 0x250u);
    w4_wr32(ls, w4_ctx + 0x250u, attr_idx + 1u);
    if (attr_type >= 1u && attr_type <= 5u)
        w4_wr32(ls, w4_ctx + 0x2B0u + (attr_type - 1u) * 4u, dst);
    w4_wr32(ls, w4_ctx + 0x260u + attr_idx * 4u, dst);
    ls[(w4_ctx + 0x2A0u + attr_idx) & 0x3FFFFu] = attr_type;

    if (count > 0u) {
        w4_op_0a_avx2(ls + src, ls + (dst & 0x3FFF0u), count8,
                      bits0, bits1, bits2, bits3, off_u32, scale_f, bias_f);
    }
    return 1;
}

/* Native op 0x0C (0x072A0 -> 0x07138 -> 0x06F10 -> 0xA178/0xA280/0xA3C0):
 * Fused bit-packed index decompressor + bitmap expander + strip unpacker. */
static __attribute__((target("sse4.1"))) int w4_op_0c(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) {
    uint8_t* ls = ctx->ls;
    uint8_t flags = ls[(pc + 1u) & 0x3FFFFu];
    uint32_t mode = flags & 0xFu;
    if (mode != 1u) return 0;

    uint32_t in_off  = w4_rd16(ls, pc + 2u);
    uint32_t n_tris  = w4_rd16(ls, pc + 4u);
    uint32_t n_tris2 = w4_rd16(ls, pc + 6u);
    if (n_tris == 0u || n_tris > 16384u) return 0;

    uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
    uint32_t src = (in_buf + in_off) & 0x3FFFFu;
    if (src + 8u > 0x40000u) return 0;

    uint32_t bits   = w4_rd16(ls, src + 0u);
    uint32_t n_vals = w4_rd16(ls, src + 2u);
    if (bits == 0u || bits > 16u || n_vals > 32768u) return 0;

    uint32_t nblocks = (n_tris + 3u) >> 2;
    uint32_t bs_off = src + 8u;
    uint32_t val_bytes = ((bits * n_vals + 15u) & ~15u) >> 3;
    uint32_t ctrl_off = bs_off + val_bytes;
    if (ctrl_off + nblocks > 0x40000u) return 0;
    if ((ls[ctrl_off] >> 4) < 8u) return 0;

    uint32_t alloc_sz = ((n_tris + 7u) & ~7u) * 8u;
    uint32_t cur_a0 = w4_rd32(ls, w4_ctx + 0xA0u);
    if (cur_a0 + alloc_sz > 0x40000u || cur_a0 + nblocks * 32u > 0x40000u) return 0;
    uint32_t dst = w4_bump_alloc(ls, w4_ctx, alloc_sz);

    /* Unpack n_vals bits-bit big-endian unsigned ints into TLS BE u16 array (0xA178).
     * Lazily allocated per W4 thread so non-W4 threads do not commit 64 KB of TLS.
     * bits <= 16, bit_sh <= 7 => bits + bit_sh <= 23 <= 32: branchless 32-bit load! */
    static _Thread_local uint16_t* t_idx_be;
    if (__builtin_expect(!t_idx_be, 0)) {
        t_idx_be = (uint16_t*)malloc(32784u * sizeof(uint16_t));
        if (!t_idx_be) return 0;
    }
    const uint8_t* bs = ls + bs_off;
    uint32_t bitpos = 0;
    const uint32_t mask = (1u << bits) - 1u;
    const uint32_t base_sh = 32u - bits;
    uint32_t out_n = (n_vals + 31u) & ~31u;
    for (uint32_t i = 0; i < out_n; i++) {
        uint32_t w;
        memcpy(&w, bs + (bitpos >> 3), 4);
        uint32_t v = (_byteswap_ulong(w) >> (base_sh - (bitpos & 7u))) & mask;
        t_idx_be[i] = _byteswap_ushort((uint16_t)v);
        bitpos += bits;
    }
    memset(t_idx_be + out_n, 0, 32u);

    /* Inline 0xA3C0 strip unpacker (identical to nc_a3c0_run) */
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
    const uint8_t* sp = (const uint8_t*)t_idx_be;
    const uint8_t* cp = ls + ctrl_off;
    uint8_t* dp = ls + (dst & 0x3FFF0u);
    for (uint32_t k = 0; k < nblocks; k++) {
        const uint8_t b = cp[k];
        const unsigned hi = b >> 4;
        const unsigned lo = b & 15u;

        __m128i cur0 = _mm_loadu_si128((const __m128i*)sp);
        __m128i win0 = (hi < 8u) ? _mm_alignr_epi8(cur0, prev, 8) : cur0;
        __m128i out0 = _mm_shuffle_epi8(win0, _mm_loadu_si128((const __m128i*)lut[hi]));
        sp += adv[hi];

        __m128i cur1 = _mm_loadu_si128((const __m128i*)sp);
        __m128i win1 = (lo < 8u) ? _mm_alignr_epi8(cur1, out0, 8) : cur1;
        __m128i out1 = _mm_shuffle_epi8(win1, _mm_loadu_si128((const __m128i*)lut[lo]));
        sp += adv[lo];

        _mm_store_si128((__m128i*)(dp + 0), out0);
        _mm_store_si128((__m128i*)(dp + 16), out1);
        dp += 32;
        prev = out1;
    }

    w4_wr32(ls, w4_ctx + 0x110u, dst);
    w4_wr32(ls, w4_ctx + 0x114u, n_tris * 3u);
    w4_wr32(ls, w4_ctx + 0x118u, n_tris2 * 3u);
    w4_wr32(ls, w4_ctx + 0x11Cu, 0u);
    return 1;
}

/* Native op 0x23 (0x07610 -> 0x782C -> 0xE780):
 * LOD vertex morph/blend pass (AVX2+FMA exact double-rounded FMA). */
static __attribute__((target("avx2,fma"))) void w4_op_23_avx2(
    uint8_t* ls, uint32_t idx_ptr, uint32_t n_attrs,
    const uint32_t* attr_ptrs, uint32_t v0, uint32_t v1_4, float t_f)
{
    const __m128i bsw = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const int fma = w4_vm_fma_on_vm();
    const __m128  vtf = _mm_set1_ps(t_f);
    const __m256d vt = _mm256_set1_pd((double)t_f);
    const uint8_t* ip = ls + (idx_ptr & 0x3FFFFu);

    for (uint32_t a = 0; a < n_attrs; a++) {
        uint8_t* base = ls + (attr_ptrs[a] & 0x3FFF0u);
        uint8_t* dst = base + v0 * 16u;
        if (fma) {
            if (w4_vm_wide_on()) {
                const __m256i bsw2 = _mm256_broadcastsi128_si256(bsw);
                const __m256  vtf2 = _mm256_set1_ps(t_f);
                uint32_t j = 0;
                for (; j + 2u <= v1_4; j += 2u) {
                    uint16_t raw0, raw1;
                    memcpy(&raw0, ip + j * 2u, 2);
                    memcpy(&raw1, ip + (j + 1u) * 2u, 2);
                    uint32_t s0 = (uint32_t)_byteswap_ushort(raw0);
                    uint32_t s1 = (uint32_t)_byteswap_ushort(raw1);
                    __m256 cur = _mm256_castsi256_ps(_mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(dst + j * 16u)), bsw2));
                    __m256i tg_raw = _mm256_set_m128i(
                        _mm_load_si128((const __m128i*)(base + s1 * 16u)),
                        _mm_load_si128((const __m128i*)(base + s0 * 16u)));
                    __m256 tgt = _mm256_castsi256_ps(_mm256_shuffle_epi8(tg_raw, bsw2));
                    __m256 res = _mm256_fmadd_ps(_mm256_sub_ps(tgt, cur), vtf2, cur);
                    _mm256_storeu_si256((__m256i*)(dst + j * 16u), _mm256_shuffle_epi8(_mm256_castps_si256(res), bsw2));
                }
                for (; j < v1_4; j++) {
                    uint16_t raw_idx;
                    memcpy(&raw_idx, ip + j * 2u, 2);
                    uint32_t src_idx = (uint32_t)_byteswap_ushort(raw_idx);
                    __m128 cur = _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)(dst + j * 16u)), bsw));
                    __m128 tgt = _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)(base + src_idx * 16u)), bsw));
                    __m128 res = _mm_fmadd_ps(_mm_sub_ps(tgt, cur), vtf, cur);
                    _mm_store_si128((__m128i*)(dst + j * 16u), _mm_shuffle_epi8(_mm_castps_si128(res), bsw));
                }
                continue;
            }
            for (uint32_t j = 0; j < v1_4; j++) {
                uint16_t raw_idx;
                memcpy(&raw_idx, ip + j * 2u, 2);
                uint32_t src_idx = (uint32_t)_byteswap_ushort(raw_idx);
                __m128 cur = _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)(dst + j * 16u)), bsw));
                __m128 tgt = _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)(base + src_idx * 16u)), bsw));
                __m128 res = _mm_fmadd_ps(_mm_sub_ps(tgt, cur), vtf, cur);
                _mm_store_si128((__m128i*)(dst + j * 16u), _mm_shuffle_epi8(_mm_castps_si128(res), bsw));
            }
        } else {
            for (uint32_t j = 0; j < v1_4; j++) {
                uint16_t raw_idx;
                memcpy(&raw_idx, ip + j * 2u, 2);
                uint32_t src_idx = (uint32_t)_byteswap_ushort(raw_idx);
                __m128 cur = _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)(dst + j * 16u)), bsw));
                __m128 tgt = _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)(base + src_idx * 16u)), bsw));
                __m128 diff = _mm_sub_ps(tgt, cur);
                __m256d res = _mm256_fmadd_pd(_mm256_cvtps_pd(diff), vt, _mm256_cvtps_pd(cur));
                __m128i out = _mm_shuffle_epi8(_mm_castps_si128(_mm256_cvtpd_ps(res)), bsw);
                _mm_store_si128((__m128i*)(dst + j * 16u), out);
            }
        }
    }
}

static int w4_op_23(spu_context* ctx, uint32_t w4_ctx) {
    if (!w4_cpu_has_avx2_fma()) return 0;

    uint8_t* ls = ctx->ls;
    if (w4_rd32(ls, w4_ctx + 0x220u) != 0u) return 0;
    uint32_t morph_w_ptr = w4_rd32(ls, w4_ctx + 0x210u);
    uint32_t idx_ptr = w4_rd32(ls, w4_ctx + 0x170u);

    if (idx_ptr != 0u) {
        uint32_t wu = w4_rd32(ls, morph_w_ptr);
        float w;
        memcpy(&w, &wu, 4);
        if (w < 0.0f) w = 0.0f;
        if (w < 1.0f) {
            float t = 1.0f - w;
            uint32_t stream_idx = w4_rd32(ls, w4_ctx + 0x360u);
            uint32_t ent = w4_ctx + 0x370u + stream_idx * 8u;
            uint32_t v0 = w4_rd16(ls, ent + 0u);
            uint32_t v1 = w4_rd16(ls, ent + 2u);
            uint32_t n_attrs = w4_rd32(ls, w4_ctx + 0x250u);
            if (n_attrs > 0u && n_attrs <= 12u && v1 > 0u) {
                uint32_t attr_ptrs[12];
                for (uint32_t a = 0; a < n_attrs; a++)
                    attr_ptrs[a] = w4_rd32(ls, w4_ctx + 0x260u + a * 4u);
                uint32_t v1_4 = (v1 + 3u) & ~3u;
                w4_op_23_avx2(ls, idx_ptr, n_attrs, attr_ptrs, v0, v1_4, t);
            } else if (n_attrs > 12u) {
                return 0;
            }
        }
    }

    w4_wr32(ls, w4_ctx + 0xA0u, morph_w_ptr);
    return 1;
}

static int w4_vm_stats_on(void) {
    static int s_st = -1;
    if (__builtin_expect(s_st < 0, 0)) {
        const char* e = getenv("GT5P_W4_VM_STATS");
        s_st = (e && e[0] == '1') ? 1 : 0;
    }
    return s_st;
}

static volatile long long s_vm_hits, s_vm_decl_range, s_vm_decl_op[64];
static volatile long long s_op_nat_hit[48], s_op_nat_fb[48];

static void w4_vm_stats_dump(void) {
    fprintf(stderr, "[w4-vm] jobs: handled=%lld decl_range=%lld", s_vm_hits, s_vm_decl_range);
    long long tot_do = 0;
    for (int i = 0; i < 64; i++) tot_do += s_vm_decl_op[i];
    fprintf(stderr, " decl_prescan=%lld\n", tot_do);
    if (tot_do) {
        fprintf(stderr, "[w4-vm] prescan decline ops:");
        for (int i = 0; i < 64; i++)
            if (s_vm_decl_op[i]) fprintf(stderr, " 0x%02X=%lld", i, s_vm_decl_op[i]);
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "[w4-vm] per-op native/fb:");
    for (int i = 0; i < 48; i++)
        if (s_op_nat_hit[i] || s_op_nat_fb[i])
            fprintf(stderr, " 0x%02X=%lld/%lld", i, s_op_nat_hit[i], s_op_nat_fb[i]);
    fprintf(stderr, "\n");
    extern volatile long long g_w4_21_fail[12], g_w4_25_fail[8], g_w4_2c_fail[8];
    fprintf(stderr, "[w4-vm] 21_fail: mode=%lld rdy=%lld n/hi=%lld spn=%lld plan=%lld out=%lld ovl=%lld nan=%lld\n",
            g_w4_21_fail[0], g_w4_21_fail[1], g_w4_21_fail[2], g_w4_21_fail[3],
            g_w4_21_fail[4], g_w4_21_fail[5], g_w4_21_fail[6], g_w4_21_fail[7]);
    fprintf(stderr, "[w4-vm] 25_fail: rdy=%lld bat=%lld f240=%lld cull=%lld | 2c_fail: rdy=%lld bat=%lld spn=%lld n=%lld ovl=%lld dyn=%lld\n",
            g_w4_25_fail[0], g_w4_25_fail[1], g_w4_25_fail[2], g_w4_25_fail[3],
            g_w4_2c_fail[0], g_w4_2c_fail[1], g_w4_2c_fail[2], g_w4_2c_fail[3], g_w4_2c_fail[4], g_w4_2c_fail[5]);
    extern volatile long long g_w4_25_pat[16];
    fprintf(stderr, "[w4-vm] 25 declined by sample pattern:");
    for (int i = 0; i < 16; i++) if (g_w4_25_pat[i]) fprintf(stderr, " %d=%lld", i, g_w4_25_pat[i]);
    fprintf(stderr, "\n");
    fflush(stderr);
}

static int w4_vm_pub_enabled(void) {
    static int s_init = 0;
    static int s_on = 1;
    if (!s_init) {
        const char* e = getenv("GT5P_W4_VM_PUB");
        int diag = (getenv("GT5P_W4_PUB_SHADOW") != NULL) || (getenv("GT5P_W4_DRAWREC") != NULL);
        s_on = ((e && e[0] == '0' && !e[1]) || diag) ? 0 : 1;
        s_init = 1;
    }
    return s_on;
}

static inline void w4_mfc_put(spu_context* ctx, uint32_t lsa, uint32_t eal,
                              uint32_t size, uint32_t tag) {
    u128 v = {0};
    while (size > 0u) {
        uint32_t chunk = size > 16384u ? 16384u : size;
        v._u32[0] = lsa;   spu_wrch(ctx, MFC_LSA, v);
        v._u32[0] = eal;   spu_wrch(ctx, MFC_EAL, v);
        v._u32[0] = chunk; spu_wrch(ctx, MFC_Size, v);
        v._u32[0] = tag;   spu_wrch(ctx, MFC_TagID, v);
        v._u32[0] = 0x20u; spu_wrch(ctx, MFC_Cmd, v); /* MFC_PUT_CMD */
        lsa  += chunk;
        eal  += chunk;
        size -= chunk;
    }
}

/* Native op 0x00 (func_00007608 -> func_0001036C Publish & Halt).
 * Replaces lifted ring-alloc, 16-entry fixup loop, geometry MFC_PUT,
 * MFC_BARRIER, RSX command-block assembly, and command-block MFC_PUT.
 * Falls back cleanly to lifted 0x07608 before any side effect on rare flags
 * (poll_ea, aux_sem_ea, fp_patch, abort_flag, or empty geometry). */
static int w4_op_00_publish(spu_context* ctx, uint32_t w4_ctx) {
    if (!w4_vm_pub_enabled()) return 0;
    uint8_t* ls = ctx->ls;
    uint32_t job_desc = w4_rd32(ls, w4_ctx + 0x1D0u);
    if (job_desc < 0x10000u || job_desc >= 0x3FF00u) return 0;

    uint32_t poll_ea    = w4_rd32(ls, job_desc + 0x18u);
    uint32_t aux_sem_ea = w4_rd32(ls, job_desc + 0x28u);
    uint32_t abort_flag = w4_rd32(ls, w4_ctx + 0x420u);
    uint32_t fp_patch   = w4_rd32(ls, w4_ctx + 0x1A0u);
    uint32_t has_idx    = w4_rd32(ls, w4_ctx + 0x340u);
    if (poll_ea || abort_flag || fp_patch || !has_idx) return 0;

    uint32_t ls_start = w4_rd32(ls, w4_ctx + 0xE0u);
    uint32_t ls_cur   = w4_rd32(ls, w4_ctx + 0xD0u);
    uint32_t geom_sz  = ls_cur - ls_start;
    if (geom_sz == 0u || geom_sz > 0x30000u) return 0;

    uint32_t cmd_slot_ea   = w4_rd32(ls, job_desc + 0x20u);
    uint32_t cmd_slot_size = w4_rd32(ls, job_desc + 0x24u);
    if (cmd_slot_size == 0u || cmd_slot_size > 0x1000u || (cmd_slot_size & 3u)) return 0;

    uint32_t alloc_sz = (geom_sz + 127u) & ~127u;
    uint32_t ring_alloc_ea = w4_rd32(ls, job_desc + 0x10u);
    uint32_t geom_ea = 0u;
    u128 v = {0};

    /* 1. Ring allocation: per-lane ring (aux_sem_ea != 0, 0x4460) or atomic (0x41E8). */
    if (aux_sem_ea != 0u) {
        uint32_t tag2 = w4_rd32(ls, w4_ctx + 0x98u);
        uint32_t tmask = 1u << (tag2 & 31u);
        v._u32[0] = tmask; spu_wrch(ctx, MFC_WrTagMask, v);
        v._u32[0] = 0u;    spu_wrch(ctx, MFC_WrTagUpdate, v);
        while (spu_rdch(ctx, MFC_RdTagStat)._u32[0] != tmask) {}

        uint32_t base     = w4_rd32(ls, w4_ctx + 0x80u);
        uint32_t limit    = w4_rd32(ls, w4_ctx + 0x84u);
        uint32_t cur      = w4_rd32(ls, w4_ctx + 0x88u);
        uint32_t label_ea = w4_rd32(ls, w4_ctx + 0x8Cu);
        uint32_t next_cur = cur + alloc_sz;
        uint32_t wrapped  = (next_cur > limit) ? 1u : 0u;
        uint32_t wrap_nxt = base + alloc_sz;

        for (int tries = 0; ; tries++) {
            v._u32[0] = w4_ctx;   spu_wrch(ctx, MFC_LSA, v);
            v._u32[0] = label_ea; spu_wrch(ctx, MFC_EAL, v);
            v._u32[0] = 4u;       spu_wrch(ctx, MFC_Size, v);
            v._u32[0] = tag2;     spu_wrch(ctx, MFC_TagID, v);
            v._u32[0] = 0x40u;    spu_wrch(ctx, MFC_Cmd, v); /* MFC_GET_CMD */
            v._u32[0] = tmask;    spu_wrch(ctx, MFC_WrTagMask, v);
            v._u32[0] = 0u;       spu_wrch(ctx, MFC_WrTagUpdate, v);
            while (spu_rdch(ctx, MFC_RdTagStat)._u32[0] != tmask) {}

            uint32_t lbl = w4_rd32(ls, w4_ctx + 0x00u);
            int collide = ((lbl > cur) && (lbl <= next_cur)) ||
                          (wrapped && (lbl <= wrap_nxt));
            if (!collide) break;
            if (tries >= 2) return 0; /* rare RSX ring backpressure: fall back cleanly */
            for (int d = 0; d < 2400; d++) (void)spu_rdch(ctx, SPU_RdDec);
        }
        if (wrapped) {
            geom_ea = base;
            w4_wr32(ls, w4_ctx + 0x88u, wrap_nxt);
        } else {
            geom_ea = cur;
            w4_wr32(ls, w4_ctx + 0x88u, next_cur);
        }
    } else {
        for (;;) {
            v._u32[0] = w4_ctx;        spu_wrch(ctx, MFC_LSA, v);
            v._u32[0] = ring_alloc_ea; spu_wrch(ctx, MFC_EAL, v);
            v._u32[0] = 0xD0u;         spu_wrch(ctx, MFC_Cmd, v); /* GETLLAR */
            (void)spu_rdch(ctx, MFC_RdAtomicStat);

            uint32_t cur = w4_rd32(ls, w4_ctx + 0x00u);
            uint32_t lim = w4_rd32(ls, w4_ctx + 0x10u);
            if (cur + alloc_sz > lim) {
                geom_ea = 0u;
                w4_wr32(ls, w4_ctx + 0x20u, w4_rd32(ls, w4_ctx + 0x20u) + alloc_sz);
            } else {
                geom_ea = cur;
                w4_wr32(ls, w4_ctx + 0x00u, cur + alloc_sz);
            }
            v._u32[0] = w4_ctx;        spu_wrch(ctx, MFC_LSA, v);
            v._u32[0] = ring_alloc_ea; spu_wrch(ctx, MFC_EAL, v);
            v._u32[0] = 0xB4u;         spu_wrch(ctx, MFC_Cmd, v); /* PUTLLC */
            u128 st = spu_rdch(ctx, MFC_RdAtomicStat);
            if ((st._u32[0] & 1u) == 0u) break;
        }
        if (geom_ea == 0u) {
            w4_wr32(ls, w4_ctx + 0x420u, 0xFFFFFFFFu);
            return 0;
        }
    }

    /* 2. 16-entry LS fixup loop (matches 0x43A8/0x43F0). */
    uint32_t io_base_ea = w4_rd32(ls, job_desc + 0x14u);
    uint32_t delta = geom_ea - io_base_ea;
    for (uint32_t i = 0; i < 16u; i++) {
        uint32_t fslot = w4_ctx + 0x440u + i * 4u;
        uint32_t ptr = w4_rd32(ls, fslot);
        if (ptr != 0u) {
            w4_wr32(ls, ptr, w4_rd32(ls, ptr) + delta);
            w4_wr32(ls, fslot, 0u);
        }
    }
    w4_wr32(ls, w4_ctx + 0x430u, 0u);

    /* 3. Write 1: Geometry MFC_PUT (matches 0x40A0). */
    uint32_t aligned_end = (ls_cur + 127u) & ~127u;
    w4_wr32(ls, w4_ctx + 0xD0u, aligned_end);
    w4_wr32(ls, w4_ctx + 0xE0u, aligned_end);
    uint32_t c0 = w4_rd32(ls, w4_ctx + 0xC0u);
    uint32_t tag = ls[(w4_ctx + (c0 & ~3u) + 0xC4u) & 0x3FFFFu];
    w4_mfc_put(ctx, ls_start, geom_ea, geom_sz, tag);

    /* 3b. Write 2: Optional per-lane ring + semaphore release (0x10440..0x104B4). */
    if (aux_sem_ea != 0u) {
        uint32_t wws_ctx  = w4_rd32(ls, 0x118A0u);
        uint32_t lane_idx = w4_rd32(ls, wws_ctx);
        /* 16 B updated ring state to ring_alloc_ea + (lane_idx << 4) */
        w4_mfc_put(ctx, w4_ctx + 0x80u, ring_alloc_ea + (lane_idx << 4), 16u, tag);
        /* 16 B semaphore release to aux_sem_ea */
        uint32_t sem_ls = aligned_end;
        if (sem_ls + 16u > SPU_LS_SIZE) sem_ls = (w4_rd32(ls, w4_ctx + 0xA0u) + 15u) & ~15u;
        w4_wr32(ls, sem_ls + 0u,  0x00041D6Cu);
        w4_wr32(ls, sem_ls + 4u,  w4_rd32(ls, w4_ctx + 0x8Cu) & 0xFF0u);
        w4_wr32(ls, sem_ls + 8u,  0x00041D74u);
        w4_wr32(ls, sem_ls + 12u, w4_rd32(ls, w4_ctx + 0x88u));
        w4_mfc_put(ctx, sem_ls, aux_sem_ea, 16u, tag);
        aligned_end = (sem_ls + 16u + 127u) & ~127u;
        w4_wr32(ls, w4_ctx + 0xD0u, aligned_end);
        w4_wr32(ls, w4_ctx + 0xE0u, aligned_end);
    }

    /* 4. MFC_BARRIER (matches 0x104B4/0x104D4). */
    uint32_t tag_b = ls[((w4_ctx + 0xC0u) & 0x3FFF0u) + ((c0 + 4u) & 15u)];
    v._u32[0] = tag_b; spu_wrch(ctx, MFC_TagID, v);
    v._u32[0] = 0xC0u; spu_wrch(ctx, MFC_Cmd, v); /* MFC_BARRIER_CMD */

    /* 5. Assemble RSX command block in LS (matches 0x104E4..0x10754).
     * Align command buffer to match cmd_slot_ea & 127 so 128B batch boundaries
     * in 0x1011C/0x72A8 are identical to lifted execution. */
    uint32_t cmd_base = ((aligned_end + 15u) & ~15u);
    uint32_t cmd_off  = (cmd_slot_ea - cmd_base) & 127u;
    uint32_t cmd_ls   = (cmd_base + cmd_off) & 0x3FFFFu;
    uint32_t cmd_end  = cmd_ls + cmd_slot_size;
    if (cmd_end > SPU_LS_SIZE) {
        cmd_ls  = (w4_rd32(ls, w4_ctx + 0xA0u) + 15u) & ~15u;
        cmd_ls += (cmd_slot_ea - cmd_ls) & 127u;
        cmd_end = cmd_ls + cmd_slot_size;
    }
    w4_wr32(ls, w4_ctx + 0xE0u, cmd_ls);
    w4_wr32(ls, w4_ctx + 0xD0u, cmd_end);
    uint32_t p = cmd_ls;

    if (aux_sem_ea != 0u) {
        w4_wr32(ls, p,      0x00041710u); /* NV4097_INVALIDATE_VERTEX_CACHE_FILE */
        w4_wr32(ls, p + 4u, 0x00000000u);
        p += 8u;
    }

    /* 5a. Vertex attribute VTXBUF_OFFSET pairs (0x1680 + 4*attr). */
    uint32_t attr_tab = w4_rd32(ls, w4_ctx + 0x2D0u);
    const uint8_t* sem_map = ls + (job_desc & 0x3FFFFu);
    for (uint32_t s = 0; s < 8u; s++) {
        uint32_t s_base = w4_rd32(ls, w4_ctx + 0x300u + s * 4u);
        if (s_base == 0u) continue;
        uint32_t ap = attr_tab + w4_rd16(ls, attr_tab + 2u + s * 2u);
        uint32_t cnt = w4_rd16(ls, ap);
        ap += 4u;
        for (uint32_t k = 0; k < cnt; k++) {
            uint32_t ent = w4_rd32(ls, ap);
            ap += 4u;
            uint8_t sem = (uint8_t)(ent >> 24);
            uint32_t attr_idx = 32u;
            for (uint32_t j = 0; j < 16u; j++) {
                if (sem_map[j] == sem) { attr_idx = j; break; }
            }
            if (attr_idx < 16u) {
                w4_wr32(ls, p,      0x00041680u + (attr_idx << 2));
                w4_wr32(ls, p + 4u, s_base + (ent & 0xFFu));
                p += 8u;
            }
        }
    }

    /* 5b. Indexed draw commands (0x10690 + 0x1011C + 0x72A8). */
    if (w4_rd32(ls, w4_ctx + 0x410u) != 0u) {
        uint32_t idx_end   = w4_rd32(ls, w4_ctx + 0x114u);
        uint32_t idx_start = w4_rd32(ls, w4_ctx + 0x118u);
        uint32_t idx_off   = w4_rd32(ls, w4_ctx + 0x11Cu);
        uint32_t idx_cnt   = idx_end - idx_start;

        w4_wr32(ls, p,       0x0004181Cu);
        w4_wr32(ls, p + 4u,  idx_off & 0x7FFFFFFFu);
        w4_wr32(ls, p + 8u,  0x00041820u);
        w4_wr32(ls, p + 12u, 0x10u | (idx_off >> 31));
        p += 16u;

        if (idx_cnt != 0u) {
            w4_wr32(ls, p,      0x00041808u);
            w4_wr32(ls, p + 4u, 5u); /* TRIANGLES */
            p += 8u;

            uint32_t first = 0u;
            uint32_t rem = idx_cnt;
            while (rem > 0u) {
                /* 128-byte boundary limit matching 0x10190:
                 * max_words_in_chunk = (((p + 128) & ~127) - p - 4) / 4; max_idx = max_words * 256. */
                uint32_t next128 = (p + 128u) & ~127u;
                uint32_t max_idx = (next128 - p - 4u) << 6;
                uint32_t take = rem > max_idx ? max_idx : rem;

                uint32_t n_words = (take + 255u) >> 8;
                uint32_t n_full  = take >> 8;
                uint32_t tail    = take & 255u;

                w4_wr32(ls, p, 0x40001824u | (n_words << 18));
                p += 4u;
                uint32_t f = first;
                for (uint32_t w = 0; w < n_full; w++) {
                    w4_wr32(ls, p, 0xFF000000u | f);
                    p += 4u;
                    f += 256u;
                }
                if (tail != 0u) {
                    w4_wr32(ls, p, ((tail - 1u) << 24) | (f & 0x00FFFFFFu));
                    p += 4u;
                }
                first += take;
                rem   -= take;
            }
            /* End primitive with 124-byte-boundary NOP check (matches 0x10190 tail). */
            if ((p & 124u) == 124u) {
                w4_wr32(ls, p, 0u);
                p += 4u;
            }
            w4_wr32(ls, p,      0x00041808u);
            w4_wr32(ls, p + 4u, 0u); /* END */
            p += 8u;
        }
    }

    /* 5c. NOP pad to exact cmd_slot_size (matches 0x10734). */
    if (p < cmd_end) {
        memset(ls + (p & 0x3FFFFu), 0, cmd_end - p);
    }

    /* 6. Write 3: Command-block MFC_PUT (matches 0x10754 -> 0x40A0). */
    uint32_t cmd_aligned_end = (cmd_end + 127u) & ~127u;
    w4_wr32(ls, w4_ctx + 0xD0u, cmd_aligned_end);
    w4_wr32(ls, w4_ctx + 0xE0u, cmd_aligned_end);
    w4_mfc_put(ctx, cmd_ls, cmd_slot_ea, cmd_slot_size, tag);
    return 1;
}

static int w4_vm_enabled(void) {
    static int s_init = 0;
    static int s_on = 0;
    if (!s_init) {
        const char* e = getenv("GT5P_NATIVE_W4_VM");
        s_on = (e && e[0] == '1') ? 1 : 0;
        if (s_on && w4_vm_stats_on()) atexit(w4_vm_stats_dump);
        s_init = 1;
    }
    return s_on;
}

/* Pre-scan bytecode program at cmd_buf+2: returns opcode count (>0) if all
 * opcodes are in supported_mask and straight-line terminated by op 0x00. */
int gt5p_w4_vm_prescan(const uint8_t* ls, uint32_t cmd_buf, uint64_t supported_mask) {
    uint32_t pc = (cmd_buf + 2u) & 0x3FFFFu;
    for (int n = 0; n < 48; n++) {
        uint8_t op = ls[pc];
        if (op >= 45) return 0;
        if (((supported_mask >> op) & 1ULL) == 0) return 0;
        uint8_t hw = k_w4_op_hw[op];
        if (op == 0) return n + 1;
        if (hw == 0) return 0;
        pc = (pc + (uint32_t)hw * 2u) & 0x3FFFFu;
    }
    return 0;
}

#ifdef GT5P_W4_REUSE_PROBE
#include "gt5p_w4_reuse_probe.h"
#endif

#include "gt5p_native_carkeep.h"

#ifdef W4_VM_PROF
uint64_t g_w4_nat_op_cyc[48];
uint32_t g_w4_nat_op_cnt[48];
#endif

extern volatile int g_gt5p_keep_small;   /* gt5p_native_cull_kernel.h */
/* GT5P_W4_TRI_CULL=0: leave op 0x25 out. It only shortens the index list (triangles facing away
 * or out of view), which the GPU rejects by itself; the game's own programs without 0x25 publish
 * the same way. Default 1: as the game does. */
static int w4_tri_cull_on(void) {
    static int on = -1;
    if (__builtin_expect(on < 0, 0)) {
        const char* e = getenv("GT5P_W4_TRI_CULL");
        on = !(e && e[0] == '0');
    }
    return on;
}

static void w4_lifted_25(spu_context* ctx, uint32_t w4_ctx, uint32_t pc) { w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00007B08)); }
int gt5p_w4_cull_check_on(void);   /* gt5p_native_w4_geom.c */
void gt5p_w4_cull_check(spu_context* ctx, uint32_t base, uint32_t pc, void (*lifted)(spu_context*, uint32_t, uint32_t));

/* Entry hook for b0196FF40 func_00005340(w4_ctx).
 * Returns 1 if handled natively, 0 to fall back untouched to lifted 0x05340. */
int gt5p_native_w4_vm(spu_context* ctx) {
    if (!w4_vm_enabled()) return 0;
    uint32_t w4_ctx = ctx->gpr[3]._u32[0] & 0x3FFF0u;
    uint8_t* ls = ctx->ls;
    uint32_t cmd_buf = w4_rd32(ls, w4_ctx + 0x1C0u);
    if (cmd_buf < 0x10000u || cmd_buf >= 0x3FF00u) {
        if (__builtin_expect(w4_vm_stats_on(), 0)) _InterlockedIncrement64(&s_vm_decl_range);
        return 0;
    }
    int n_ops = gt5p_w4_vm_prescan(ls, cmd_buf, k_w4_monza_mask);
    if (n_ops <= 0) {
        if (__builtin_expect(w4_vm_stats_on(), 0)) {
            uint32_t p2 = (cmd_buf + 2u) & 0x3FFFFu;
            int found = 63;
            for (int n = 0; n < 48; n++) {
                uint8_t op = ls[p2];
                if (op >= 45 || ((k_w4_monza_mask >> op) & 1ULL) == 0 || (op != 0 && k_w4_op_hw[op] == 0)) {
                    found = op < 63 ? op : 63; break;
                }
                if (op == 0) break;
                p2 = (p2 + (uint32_t)k_w4_op_hw[op] * 2u) & 0x3FFFFu;
            }
            _InterlockedIncrement64(&s_vm_decl_op[found]);
        }
        return 0;
    }
    const int st = __builtin_expect(w4_vm_stats_on(), 0);
    if (st) {
        long long h = _InterlockedIncrement64(&s_vm_hits);
        if ((h & 0xFFFFLL) == 0) w4_vm_stats_dump();
    }

    u128 saved_r0 = ctx->gpr[0];
    uint32_t pc = (cmd_buf + 2u) & 0x3FFFFu;
    w4_wr32(ls, w4_ctx + 0xF0u, pc);

#ifdef GT5P_W4_REUSE_PROBE
    const int rp = rp_on();
    RpJob rpj;
    if (rp) { memset(&rpj, 0, sizeof rpj); QueryThreadCycleTime(GetCurrentThread(), &rpj.cpu0); }
#endif
    const int keep_m = ck_mode(), keep = keep_m && (keep_m != CK_AB || g_ps3_ab != 0);
    CkRun kr;
    uint64_t keep_t0 = 0;
    if (keep) { keep_t0 = __rdtsc(); memset(&kr, 0, sizeof kr); ck_enter(ls, w4_ctx, &kr, keep_m); }
    const int keep_again = keep && kr.state == CKR_CHECK;
    for (int step = 0; step < n_ops; step++) {
        uint8_t op = ls[pc];
        if (__builtin_expect(keep && kr.state, 0)) {
            if (kr.state == CKR_DRAW) {
                if (step && ck_draw(ctx, w4_ctx, &kr)) { CK_ADD(CKS_CYC_DRAWN, __rdtsc() - keep_t0); ctx->gpr[0] = saved_r0; return 1; }
                if (step) kr.state = CKR_NONE;
            } else if (!kr.lists && (op == 0x2C || op == 0x25 || op == 0x27)) ck_list(ls, w4_ctx, &kr);
            else if (op == 0x2A) { kr.packs++; kr.slot = (w4_rd32(ls, pc) >> 20) & 7u; }
            else if (op == 0x00) ck_done(ls, w4_ctx, &kr);
        }
#ifdef GT5P_W4_REUSE_PROBE
        const uint32_t rp_streams = rp ? w4_rd32(ls, w4_ctx + 0x250u) : 0u;
        const uint64_t rp_t0 = rp ? __rdtsc() : 0u;
#endif
#ifdef W4_VM_PROF
        uint64_t _t0 = __rdtsc();
#endif
        switch (op) {
        case 0x04: w4_op_04(ctx, w4_ctx, pc); break;
        case 0x07: w4_op_07(ctx, w4_ctx, pc); break;
        case 0x08: w4_op_08(ctx, w4_ctx, pc); break;
        case 0x0E: w4_copy_desc(ls, w4_ctx, w4_rd16(ls, pc + 2u), 112u, 0x1E0u); break;
        case 0x0F: w4_copy_desc(ls, w4_ctx, w4_rd16(ls, pc + 2u),  64u, 0x1F0u); break;
        case 0x13: w4_copy_desc(ls, w4_ctx, w4_rd16(ls, pc + 2u),  16u, 0x210u); break;
        case 0x14: w4_op_14(ctx, w4_ctx, pc); break;
        case 0x2B: {
            uint32_t in_off = w4_rd16(ls, pc + 2u);
            uint32_t in_buf = w4_rd32(ls, w4_ctx + 0x90u);
            uint32_t cnt = w4_rd32(ls, in_buf + in_off);
            w4_copy_desc(ls, w4_ctx, in_off, (cnt << 6) + 16u, 0x244u);
            break;
        }
        case 0x27: w4_op_27(ctx, w4_ctx); break;

        /* Compute & sync ops */
        case 0x09:
            if (w4_op_09(ctx, w4_ctx, pc)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x09]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x09]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00008880)); }
            break;
        case 0x0A:
            if (w4_op_0a(ctx, w4_ctx, pc)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x0A]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x0A]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00006ED0)); }
            break;
        case 0x0C:
            if (w4_op_0c(ctx, w4_ctx, pc)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x0C]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x0C]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(000072A0)); }
            break;
        case 0x18:
            if (w4_op_18(ctx, w4_ctx, pc)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x18]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x18]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00008C40)); }
            break;
        case 0x19:
            if (w4_op_19(ctx, w4_ctx, pc)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x19]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x19]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00008800)); }
            break;
        case 0x1F: w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(000074A0)); break;
        case 0x21:
            if (gt5p_w4_op_21_skin(ctx, w4_ctx, w4_rd32(ls, pc))) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x21]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x21]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00008E80)); }
            break;
        case 0x23:
            if (w4_op_23(ctx, w4_ctx)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x23]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x23]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00007610)); }
            break;
        case 0x25:
            if (!w4_tri_cull_on()) break;
            if (__builtin_expect(gt5p_w4_cull_check_on(), 0)) { gt5p_w4_cull_check(ctx, w4_ctx, pc, w4_lifted_25); break; }
            if (gt5p_w4_op_25_cull(ctx, w4_ctx)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x25]); }
            /* What our own cull does not know would run the game's, which drops the small
             * triangles: leave the step out, as above. */
            else if (g_gt5p_keep_small) { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x25]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x25]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00007B08)); }
            break;
        case 0x2A:
            w4_load_cmd_regs(ctx, pc);
            if (gt5p_w4_op_2a_pack(ctx, w4_ctx)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x2A]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x2A]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00005AE0)); }
            break;
        case 0x2C:
            if (gt5p_w4_op_2c_dyn(ctx, w4_ctx)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x2C]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x2C]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00007C98)); }
            break;
        case 0x00:
            if (w4_op_00_publish(ctx, w4_ctx)) { if (st) _InterlockedIncrement64(&s_op_nat_hit[0x00]); }
            else { if (st) _InterlockedIncrement64(&s_op_nat_fb[0x00]); w4_call_lifted(ctx, w4_ctx, pc, W4_SPU_FN(00007608)); }
            break;
        default: break;
        }
#ifdef W4_VM_PROF
        g_w4_nat_op_cyc[op] += __rdtsc() - _t0;
        g_w4_nat_op_cnt[op]++;
#endif
#ifdef GT5P_W4_REUSE_PROBE
        if (rp) {
            const uint64_t rp_dt = __rdtsc() - rp_t0;
            rpj.cyc[rp_group(op)] += rp_dt;
            if (op < 45u) rpj.op[op] += rp_dt;
            rp_after(&rpj, ls, w4_ctx, pc, op, rp_streams);
        }
        if (op == 0x04 && rp_skip_now() && rp_publish_none(ctx, w4_ctx)) { ctx->gpr[0] = saved_r0; return 1; }
#endif
        pc = (pc + (uint32_t)k_w4_op_hw[op] * 2u) & 0x3FFFFu;
        w4_wr32(ls, w4_ctx + 0xF0u, pc);
        if (op == 0x00) break;
    }
#ifdef GT5P_W4_REUSE_PROBE
    if (rp) rp_finish(&rpj);
#endif
    if (keep) { const uint64_t t = __rdtsc() - keep_t0; CK_ADD(CKS_CYC, t); if (keep_again) CK_ADD(CKS_CYC_AGAIN, t); }
    ctx->gpr[0] = saved_r0;
    return 1;
}

int gt5p_native_w4_vm_hook(spu_context* ctx, int fused) {
    (void)fused;
#ifdef W4_VM_PROF
    extern int g_w4_vm_bypass;
    if (g_w4_vm_bypass) return 0;
#endif
    return gt5p_native_w4_vm(ctx);
}
