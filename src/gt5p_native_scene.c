/*
 * Native SPU hooks for the GT5 scene command producer (workload 6):
 *   - 01.04 b0173BF00: 0x23340..0x23380 (DMA) and 0x1105C..0x110DC (sparse gather)
 *   - 02.11 b01599C80: 0x238F0..0x23930 (DMA) and 0x11114..0x11194 (sparse gather)
 *
 * The blocking single-DMA helper is called ~39,500 times per Monza frame
 * (80% of w6's GETs, 40% of its PUTs, mean ~65 bytes). In lifted form each call
 * pays four trampoline hops (brsl + bid spu_idisable + spu_indirect_branch +
 * bie SPU_RET), 14 one-instruction functions, and out-of-line MFC_Cmd /
 * WrTagUpdate / RdTagStat calls.
 *
 * GT5P_NATIVE_SCENE_DMA=0 and GT5P_NATIVE_SCENE_GATHER=0 roll back to lifted
 * (both default on for 01.04 and 02.11).
 */
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <intrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "ps3emu/chainrec.h"

static volatile long s_scene_stats_on = -1;
static volatile long long s_dma_hits, s_dma_bails;
static volatile long long s_gat_hits, s_gat_bails, s_gat_elems;

static void scene_stats_dump(void)
{
    fprintf(stderr, "[scene-native] dma: hits=%lld bails=%lld; gather: hits=%lld bails=%lld elems=%lld\n",
            s_dma_hits, s_dma_bails, s_gat_hits, s_gat_bails, s_gat_elems);
    fflush(stderr);
}

static int scene_stats_enabled(void)
{
    long v = s_scene_stats_on;
    if (__builtin_expect(v < 0, 0)) {
        const char* e = getenv("GT5P_SCENE_STATS");
        v = (e && e[0] == '1') ? 1 : 0;
        if (_InterlockedCompareExchange(&s_scene_stats_on, v, -1) == -1 && v)
            atexit(scene_stats_dump);
    }
    return (int)v;
}

static volatile long s_scene_dma_on = -1;

static int scene_dma_enabled(void)
{
    long v = s_scene_dma_on;
    if (__builtin_expect(v < 0, 0)) {
        const char* e = getenv("GT5P_NATIVE_SCENE_DMA");
        v = !(e && e[0] == '0') ? 1 : 0;   /* default on; =0 rolls back */
        _InterlockedExchange(&s_scene_dma_on, v);
    }
    return (int)v;
}

static int scene_dma_common(spu_context* ctx, uint32_t issue_pc)
{
    if (!scene_dma_enabled() || __builtin_expect(g_ps3_mfc_trace != NULL, 0)) return 0;

    const uint32_t lsa  = ctx->gpr[3]._u32[0];
    const uint32_t eal  = ctx->gpr[4]._u32[0];
    const uint32_t size = ctx->gpr[5]._u32[0];
    const uint32_t tag  = ctx->gpr[6]._u32[0];
    const uint32_t cmd  = ctx->gpr[7]._u32[0];

    if (!spu_mfc_blocking_xfer_fast(ctx, lsa, eal, size, tag, cmd, issue_pc)) {
        if (__builtin_expect(scene_stats_enabled(), 0)) _InterlockedIncrement64(&s_dma_bails);
        return 0;
    }
    if (__builtin_expect(scene_stats_enabled(), 0)) {
        long long h = _InterlockedIncrement64(&s_dma_hits);
        if ((h & 0xFFFFFLL) == 0) scene_stats_dump();
    }

    const u128 one = spu_il(1);
    ctx->gpr[10] = one;
    ctx->gpr[2]  = spu_il(2);
    ctx->gpr[9]  = ctx->gpr[6];
    ctx->gpr[8]  = spu_shl(one, ctx->gpr[6]);
    {
        u128 r3 = {0};
        r3._u32[0] = ctx->mfc_tag_status;
        ctx->gpr[3] = r3;
    }
    ctx->int_enable = 1;
    return 1;
}

/* 01.04 b0173BF00 0x23340 (wrch $MFC_Cmd at 0x23370) */
int gt5p_scene_23340(spu_context* ctx, int fused)
{
    (void)fused;
    return scene_dma_common(ctx, 0x23370u);
}

/* 02.11 b01599C80 0x238F0 (wrch $MFC_Cmd at 0x23920; byte-identical to 01.04 0x23340) */
int gt5p_scene_238f0(spu_context* ctx, int fused)
{
    (void)fused;
    return scene_dma_common(ctx, 0x23920u);
}

/*
 * Sparse 192-slot 16-byte constant/matrix gather:
 *   - 01.04 b0173BF00 0x1105C..0x110DC (tag @ LS 0x273A0, issue 0x110A8, resume 0x110B8)
 *   - 02.11 b01599C80 0x11114..0x11194 (tag @ LS 0x27AA0, issue 0x11160, resume 0x11170)
 * Walks 6 big-endian 32-bit bitmask words at LS[r80..r80+24), issuing a 16-byte
 * MFC_GET_CMD from sequential EA (r7 += 16) into LS[r82 + slot*16] for each set bit.
 *
 * GT5P_NATIVE_SCENE_GATHER=0 rolls back to the lifted path (default on).
 */
static volatile long s_scene_gather_on = -1;

static int scene_gather_enabled(void)
{
    long v = s_scene_gather_on;
    if (__builtin_expect(v < 0, 0)) {
        const char* e = getenv("GT5P_NATIVE_SCENE_GATHER");
        v = !(e && e[0] == '0') ? 1 : 0;   /* default on; =0 rolls back */
        _InterlockedExchange(&s_scene_gather_on, v);
    }
    return (int)v;
}

static int scene_gather_common(spu_context* ctx, uint32_t tag_lsa,
                               uint32_t issue_pc, uint32_t resume_pc)
{
    if (!scene_gather_enabled() || __builtin_expect(g_ps3_mfc_trace != NULL, 0)) return 0;

    /* Guard that r10 == r80 + 24, r9 == 0, r11 == 64 (MFC_GET_CMD), r12 == 16 */
    const uint32_t mask_lsa = ctx->gpr[80]._u32[0];
    if (ctx->gpr[10]._u32[0] != mask_lsa + 24u ||
        ctx->gpr[9]._u32[0] != 0u ||
        ctx->gpr[11]._u32[0] != 64u ||
        ctx->gpr[12]._u32[0] != 16u)
        return 0;

    const uint32_t dst_base = ctx->gpr[82]._u32[0];
    const uint32_t ea_start = ctx->gpr[7]._u32[0];
    uint32_t count = 0;

    const int rc = spu_mfc_sparse_get16_batch(ctx, mask_lsa, dst_base, ea_start,
                                              tag_lsa, issue_pc, resume_pc, &count);
    if (!rc) {
        if (__builtin_expect(scene_stats_enabled(), 0)) _InterlockedIncrement64(&s_gat_bails);
        return 0;
    }
    if (__builtin_expect(scene_stats_enabled(), 0)) {
        _InterlockedIncrement64(&s_gat_hits);
        _InterlockedExchangeAdd64(&s_gat_elems, (long long)count);
    }
    if (rc == 2) {
        /* Interrupted at per-element boundary: ctx->pc == resume_pc and registers
         * are reconstructed for resume_pc; trampoline delivers IRQ then resumes lifted. */
        return -1;
    }

    const uint32_t delta = count * 16u;
    for (int w = 0; w < 4; ++w) {
        ctx->gpr[7]._u32[w]  += delta;
        ctx->gpr[80]._u32[w] += 24u;
        ctx->gpr[9]._u32[w]  += 192u;
    }
    return 1;
}

int gt5p_scene_gather_1105c(spu_context* ctx, int fused)
{
    (void)fused;
    return scene_gather_common(ctx, 0x273A0u, 0x110A8u, 0x110B8u);
}

int gt5p_scene_gather_11114(spu_context* ctx, int fused)
{
    (void)fused;
    return scene_gather_common(ctx, 0x27AA0u, 0x11160u, 0x11170u);
}
