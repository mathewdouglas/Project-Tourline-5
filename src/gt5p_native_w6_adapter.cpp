/*
 * Offline adapter between the runtime's SPU context and the native W6 pass
 * (gt5p_native_w6.cpp). Not in the build: scripts/test/native_w6_runtime.py
 * links it with the real runtime and the real lifted job.
 *
 * Shared memory is changed only by real MFC commands issued through spu_wrch(),
 * so reservations, coherence notifications, put hooks and the atomic status are
 * the runtime's own. Reads come straight from committed guest pages.
 */
#include "gt5p_native_w6.h"
#include "spu_context.h"

extern "C" {
void (spu_wrch)(spu_context* ctx, uint32_t channel, u128 value);
void spu_indirect_branch(spu_context* ctx);
u128 spu_rdch(spu_context* ctx, uint32_t channel);
extern uint8_t* vm_base;
int gt5p_w6_ea_readable(uint32_t ea, uint32_t size); /* every page committed and readable */
}

#include <cstring>

namespace {

struct GuestMem : W6GuestMem {
    bool read(uint32_t ea, void* dst, uint32_t n) override {
        if (!gt5p_w6_ea_readable(ea, n)) return false;
        std::memcpy(dst, vm_base + ea, n);
        return true;
    }
};

struct MfcSink : W6EffectSink {
    spu_context* ctx;
    explicit MfcSink(spu_context* c) : ctx(c) {}
    uint32_t cmd(uint32_t c, uint32_t lsa, uint32_t ea) {
        ctx->mfc_lsa = lsa;
        ctx->mfc_eah = 0;
        ctx->mfc_eal = ea;
        u128 v;
        std::memset(&v, 0, sizeof v);
        v._u32[0] = c;
        (spu_wrch)(ctx, MFC_Cmd, v);
        return 0;
    }
    bool getllar(uint32_t lsa, uint32_t ea, uint32_t tag) override {
        ctx->mfc_tag = tag;
        cmd(MFC_GETLLAR_CMD, lsa, ea);
        return spu_rdch(ctx, MFC_RdAtomicStat)._u32[0] == 4u;
    }
    int putllc(uint32_t lsa, uint32_t ea, uint32_t tag) override {
        ctx->mfc_tag = tag;
        cmd(MFC_PUTLLC_CMD, lsa, ea);
        return spu_rdch(ctx, MFC_RdAtomicStat)._u32[0] == 0u ? 1 : 0;
    }
    bool put(uint32_t lsa, uint32_t ea, uint32_t n, uint32_t tag) override {
        ctx->mfc_size = n;
        ctx->mfc_tag = tag;
        cmd(0x20u, lsa, ea);
        return true;
    }
};

} /* namespace */

static W6Status s_last = W6Status::kOk;
static W6CompileStats s_stats;

extern "C" const char* gt5p_w6_last_status(void) { return gt5p_native_w6_status_str(s_last); }
extern "C" uint32_t gt5p_w6_last_reads(uint32_t* bytes) { *bytes = s_stats.guest_read_bytes; return s_stats.guest_reads; }

/* At the pass function's entry: 1 = done (return to r0), 0 = run the lifted pass,
 * -1 = stopped after effects. Declines, with no state changed, whenever the lifted
 * code could take an interrupt or a trace is watching its transfers. */
static bool entry_supported(const spu_context* ctx) {
    /* This offline adapter relies on the current synchronous-list runtime:
     * only stall-and-notify is enabled, no list is parked, and the native pass
     * issues no list commands. In particular, a peer may raise reservation-loss
     * while this pass runs, so accepting a mask that enables it is not safe. */
    return !((ctx->gpr[0]._u32[0] & 0x3FFFCu) != 0x42FCu || ctx->irq_saved || ctx->mfc_eah != 0 ||
        ctx->event_mask != 0x2u || ctx->list_stall_mask != 0 || (ctx->event_status & ctx->event_mask) != 0);
}

extern "C" int gt5p_w6_pass_5158(spu_context* ctx) {
    if (!entry_supported(ctx)) return 0;
    GuestMem mem;
    MfcSink sink(ctx);
    W6PassEntry en;
    en.pass_ea = ctx->gpr[3]._u32[0];
    en.model_ls = ctx->gpr[4]._u32[0];
    en.mfc_tag = ctx->mfc_tag;
    s_last = gt5p_native_w6_pass(ctx->ls, en, mem, sink, &s_stats);
    if (s_last == W6Status::kOk) {
        ctx->mfc_tag = en.mfc_tag;
        return 1;
    }
    return s_stats.effects_started ? -1 : 0;
}

/* Continuation study: the native prefix up to list entry `stop_at`, then the lifted pass from its registered entry.
 * 3 = the caller must leave through the trampoline set here, to the drain loop of the pass's call site. */
extern "C" int gt5p_w6_pass_5158_handoff(spu_context* ctx, uint32_t stop_at, uint32_t stop_visit, uint32_t stop_index, uint32_t stop_material, uint32_t stop_texture) {
    if (!entry_supported(ctx)) return 0;
    GuestMem mem;
    MfcSink sink(ctx);
    W6PassEntry en;
    en.pass_ea = ctx->gpr[3]._u32[0];
    en.model_ls = ctx->gpr[4]._u32[0];
    en.mfc_tag = ctx->mfc_tag;
    static thread_local W6Handoff ho;
    ho = W6Handoff{};
    ho.stop_at = stop_at;
    ho.stop_visit = stop_visit;
    ho.stop_index = stop_index;
    ho.stop_material = stop_material;
    ho.stop_texture = stop_texture;
    std::memcpy(ho.gpr, ctx->gpr, sizeof ho.gpr);
    s_last = gt5p_native_w6_pass_handoff(ctx->ls, en, mem, sink, ho, &s_stats);
    if (s_last != W6Status::kOk) return s_stats.effects_started ? -1 : 0;
    ctx->mfc_tag = en.mfc_tag;
    if (!ho.taken) return 1;
    std::memcpy(ctx->gpr, ho.gpr, sizeof ho.gpr);
    ctx->pc = ho.pc;
    g_spu_trampoline_fn = spu_indirect_branch;
    return 3;
}
