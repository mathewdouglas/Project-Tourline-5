/*
 * Native SPU hooks for the GT5 01.04 scene command producer (b0173BF00, workload 6).
 *
 * b0173BF00 0x23340..0x23380 is the blocking single-DMA helper called ~39,500 times
 * per Monza frame (80% of w6's GETs, 40% of its PUTs, mean ~65 bytes). In lifted
 * form each call pays four trampoline hops (brsl + bid spu_idisable + spu_indirect_branch
 * + bie SPU_RET), 14 one-instruction functions, and out-of-line MFC_Cmd / WrTagUpdate /
 * RdTagStat calls.
 *
 * GT5P_NATIVE_SCENE_DMA=0 rolls back to the lifted path (default on).
 */
#include <stdlib.h>
#include <stdint.h>
#include "spu_context.h"
#include "spu_helpers.h"

int gt5p_scene_23340(spu_context* ctx, int fused)
{
    (void)fused;
    static int on = -1;
    if (__builtin_expect(on < 0, 0)) {
        const char* e = getenv("GT5P_NATIVE_SCENE_DMA");
        on = !(e && e[0] == '0');
    }
    if (!on) return 0;

    const uint32_t lsa  = ctx->gpr[3]._u32[0];
    const uint32_t eal  = ctx->gpr[4]._u32[0];
    const uint32_t size = ctx->gpr[5]._u32[0];
    const uint32_t tag  = ctx->gpr[6]._u32[0];
    const uint32_t cmd  = ctx->gpr[7]._u32[0];

    if (!spu_mfc_blocking_xfer_fast(ctx, lsa, eal, size, tag, cmd, 0x23370u))
        return 0;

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
