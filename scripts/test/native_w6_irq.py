#!/usr/bin/env python3
"""
Interrupt feasibility of the native W6 prefix and its three hand-off states, offline (trk_05), on the real spu_drain.c,
spu_channels.c, spu_coherency.c, the real lifted manager and its real interrupt handler.

    python scripts/test/native_w6_irq.py scratch/pv/w6_fixtures_trk/w6_job_05.bin

The event is the job's own: the manager issues a DMA list whose first element is a stall-and-notify sentinel (tag 0) just
before the body starts. The runtime runs lists inline and raises the event there; an MFC may reach the sentinel later. The
harness holds the parked list and the event as "not reached yet" and lets it be reached at a named semantic point, the
same one in both arms: after the nth ordered effect of the pass, or exactly at a boundary. Nothing is synthesised: the
list, its tag, the parked remainder, the event bit and the handler are the job's. Observers live in temporary copies.
"""
from __future__ import annotations
import argparse
import pathlib
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import native_w6  # noqa: E402
import native_w6_runtime as rt  # noqa: E402


def swap(text: str, old: str, new: str) -> str:
    assert text.count(old) == 1, (text.count(old), old[:90])
    return text.replace(old, new)


OBSERVERS = r'''
/* ---- the job's own stall-and-notify, reached at a named point ------------ */
extern SPU_THREAD_LOCAL void* g_sn_defer_ctx;
extern SPU_THREAD_LOCAL unsigned g_sn_defer;
extern SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
enum { kNatural, kAtEffect, kAtBoundary, kEndOfPass };
enum { T_ISSUE = 'I', T_HOLD = 'H', T_REACH = 'R', T_TAKE = 'T', T_CMD = 'C', T_IRET = 'r', T_EFFECT = 'E', T_PASS = 'P', T_LEAVE = 'L', T_HANDOFF = 'h' };
typedef struct { int kind; uint32_t a, b, c, d; } Ev;
static Ev s_ev[4096]; static int s_nev;
static void ev(int k, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { if (s_nev < 4096) { Ev e = { k, a, b, c, d }; s_ev[s_nev++] = e; } }
static int s_when, s_kind, s_index;       /* kAtEffect: effect number; kAtBoundary: boundary kind and visit */
static int s_held, s_in_pass, s_effects, s_skip, s_takes, s_irets, s_visit[3], s_in_handler;
static uint32_t s_h_mask, s_h_stat;
static uint8_t s_take_ls[262144], s_take_gpr[2048], s_iret_ls[262144];
static uint8_t s_rd[16384], s_wr[16384];  /* quadwords the lifted handler read and wrote */
static uint32_t s_take_sp;
static uint8_t s_prd[16384], s_pwr[16384]; /* the lifted pass's own quadwords, its DMA included */
static int s_hops, s_hops_enabled;
static int s_plant; /* negative controls, native arm: 1 event lost, 2 reached twice, 3 the kept record changed by the handler,
                     * 4 a live register changed by the handler, 5 the event reached before its boundary is built (no SRR0 match) */
static uint8_t s_pass_ls[262144];
static uint8_t s_at_effects[4096]; /* ordered-effect counts at which the lifted pass stands on one of the three boundaries */
static void mark(uint8_t* m, uint32_t a, uint32_t n) { for (uint32_t q = (a & 0x3FFFFu) >> 4; n && q <= ((a + n - 1) & 0x3FFFFu) >> 4; ++q) m[q] = 1; }
void w6_hop(spu_context* ctx) { if (s_in_pass && !s_in_handler) { ++s_hops; s_hops_enabled += ctx->int_enable != 0; } }
static void hold(spu_context* ctx) {
    if (s_when == kNatural || s_held || !(ctx->event_status & 2u) || !ctx->list_stall_mask) return;
    s_h_mask = ctx->list_stall_mask; s_h_stat = ctx->list_stall_stat;
    ctx->list_stall_mask = 0; ctx->list_stall_stat = 0; ctx->event_status &= ~2u;
    g_sn_defer = 0; g_sn_defer_ctx = 0;
    s_held = 1;
    ev(T_HOLD, s_h_mask, s_h_stat, ctx->pc & 0x3FFFFu, 0);
}
static void reach(spu_context* ctx) {
    if (s_held != 1) return;
    ctx->list_stall_mask |= s_h_mask; ctx->list_stall_stat |= s_h_stat; ctx->event_status |= 2u;
    s_held = 2;
    ev(T_REACH, ctx->pc & 0x3FFFFu, (uint32_t)s_effects, (uint32_t)ctx->int_enable, 0);
}
static void mfc_seen(void* vc, int phase, uint32_t cmd, uint32_t lsa, uint32_t ea, uint32_t size, uint32_t tag, uint32_t stat) {
    spu_context* ctx = (spu_context*)vc;
    const uint32_t c = cmd & 0xFFu;
    if (!phase) return;
    if (s_in_pass && !s_in_handler) {
        if (c >= 0x40 && c <= 0x42) mark(s_pwr, lsa, size);
        if (c >= 0x20 && c <= 0x22) mark(s_prd, lsa, size);
        if (c == 0xD0) mark(s_pwr, lsa & 0x3FF80u, 128);
        if (c == 0xB4) mark(s_prd, lsa & 0x3FF80u, 128);
    }
    if (s_in_handler) { ev(T_CMD, c, lsa, ea, size); return; }
    if (c == 0x44 || c == 0x45 || c == 0x46 || c == 0x24 || c == 0x25 || c == 0x26) { ev(T_ISSUE, c, lsa, ea, (size << 8) | tag); hold(ctx); }
    if (s_in_pass && (c == 0x20 || c == 0x21 || c == 0x22 || c == 0xD0 || c == 0xB4)) {
        ev(T_EFFECT, c, ea, stat, (uint32_t)s_effects);
        if (s_when == kAtEffect && s_effects == s_index) reach(ctx);
        ++s_effects;
    }
}
void w6_irq_take(spu_context* ctx) {
    ++s_takes; s_in_handler = 1;
    memcpy(s_take_ls, ctx->ls, 262144); memcpy(s_take_gpr, ctx->gpr, 2048);
    s_take_sp = ctx->gpr[1]._u32[0] & 0x3FFFFu;
    ev(T_TAKE, ctx->srr0 & 0x3FFFFu, s_take_sp, ctx->list_stall_stat, (uint32_t)s_effects);
}
void w6_irq_iret(spu_context* ctx) {
    ++s_irets; s_in_handler = 0;
    if (s_mode && s_plant == 3) ctx->ls[0x29E70 + 0x17] ^= 4u;
    if (s_mode && s_plant == 4) ctx->gpr[(ctx->pc & 0x3FFFFu) == 0x15334u ? 98 : 1]._u32[0] ^= 16u;
    if (s_mode && s_plant == 2 && s_irets == 1) { ctx->list_stall_mask |= s_h_mask; ctx->list_stall_stat |= s_h_stat; ctx->event_status |= 2u; }
    memcpy(s_iret_ls, ctx->ls, 262144);
    ev(T_IRET, ctx->pc & 0x3FFFFu, ctx->list_stall_mask, ctx->event_status, (uint32_t)(memcmp(ctx->irq_gpr, s_take_gpr, 2048) != 0));
}
u128 w6_rd128(const spu_context* ctx, uint32_t a) { if (s_in_handler) s_rd[(a & 0x3FFF0u) >> 4] = 1; else if (s_in_pass) s_prd[(a & 0x3FFF0u) >> 4] = 1; return (spu_ls_read128)(ctx, a); }
void w6_wr128(spu_context* ctx, uint32_t a, u128 v) { if (s_in_handler) s_wr[(a & 0x3FFF0u) >> 4] = 1; else if (s_in_pass) s_pwr[(a & 0x3FFF0u) >> 4] = 1; (spu_ls_write128)(ctx, a, v); }
/* A boundary in the lifted code. At the named visit the event is reached and the code leaves through a hop to itself, so
 * the drain loop of the enclosing call delivers it with SRR0 exactly here. */
int w6_point(spu_context* ctx, int kind) {
    (void)ctx;
    if (s_skip) { s_skip = 0; return 0; }
    const int v = s_visit[kind]++;
    if (s_in_pass && !s_in_handler) s_at_effects[s_effects & 4095] = 1;
    if (!s_mode && s_when == kAtBoundary && s_kind == kind && s_index == v && s_held == 1) { reach(ctx); s_skip = 1; return 1; }
    return 0;
}
static void point_reset(void) {
    s_nev = 0; s_held = 0; s_in_pass = 0; s_effects = 0; s_skip = 0; s_takes = 0; s_irets = 0; s_in_handler = 0;
    s_visit[0] = s_visit[1] = s_visit[2] = 0;
    memset(s_rd, 0, sizeof s_rd); memset(s_wr, 0, sizeof s_wr); memset(s_prd, 0, sizeof s_prd); memset(s_pwr, 0, sizeof s_pwr);
    s_hops = s_hops_enabled = 0;
    memset(s_at_effects, 0, sizeof s_at_effects);
    g_sn_defer = 0; g_sn_defer_ctx = 0;
    g_ps3_mfc_trace = mfc_seen;
}
static void print_trace(const char* indent) {
    for (int i = 0; i < s_nev; ++i) {
        const Ev* e = &s_ev[i];
        switch (e->kind) {
        case T_ISSUE: printf("%sissue list %02X, list at LS %05X, tag %u\n", indent, e->a, e->c & 0x3FFFF, e->d & 31); break;
        case T_HOLD: printf("%s  its sentinel is not reached yet (parked mask %X, notify %X)\n", indent, e->a, e->b); break;
        case T_REACH: printf("%sreached: pending at pc %05X after %u effects of the pass, interrupts %s\n", indent, e->a, e->b, e->c ? "enabled" : "disabled"); break;
        case T_TAKE: printf("%sTAKEN srr0 %05X sp %05X notify %X after %u effects of the pass\n", indent, e->a, e->b, e->c, e->d); break;
        case T_CMD: printf("%s  handler MFC command %02X lsa %05X ea %08X size %X\n", indent, e->a, e->b, e->c, e->d); break;
        case T_IRET: printf("%sIRET to %05X, parked mask %X, event status %X, saved registers %s\n", indent, e->a, e->b, e->c, e->d ? "CHANGED" : "unchanged"); break;
        case T_EFFECT: printf("%seffect %u: %02X %08X\n", indent, e->d, e->a, e->b); break;
        case T_PASS: printf("%spass entry: int %u, event status %X & %X, parked mask %X\n", indent, e->a, e->b, e->c, e->d); break;
        case T_HANDOFF: printf("%snative prefix hands over at %05X\n", indent, e->a); break;
        case T_LEAVE: printf("%spass returns\n", indent); break;
        }
    }
}
static void ranges(const char* what, const uint8_t* m) {
    printf("%s", what);
    for (int q = 0; q < 16384; ++q) if (m[q]) { int e = q; while (e + 1 < 16384 && m[e + 1]) ++e; printf(" %05X-%05X", q * 16, e * 16 + 15); q = e; }
    printf("\n");
}
'''

IRQ_MAIN = r'''
static const uint32_t kPc[3] = { 0x157E0u, 0x15334u, 0x11F40u };
/* 1530 is where the handler's first instructions spill r78 of the interrupted code and its last ones reload it: written
 * before it is read in every handler. r78 is a scratch register with no value at these points, so only the spill differs. */
static int final_same(Snap* a, Snap* b, int status_at_pass_exit, char* why) {
    memcpy(b->end_ls + 0x1530, a->end_ls + 0x1530, 16);
    if (!status_at_pass_exit) b->x[2] = a->x[2];
    return !diff(a, b, why);
}
static int run_at(int native, int when, int kind, int index, Snap* s) {
    s_when = when; s_kind = kind; s_index = index;
    s_stop_at = s_stop_index = s_stop_visit = -1;
    if (native) {
        if (kind == 0) s_stop_at = index; else if (kind == 1) s_stop_index = index; else if (kind == 2) s_stop_visit = index;
    }
    return one(native, 0, s_hdr.init_event_mask, 0, s);
}
static int irq(void) {
    static Snap a, b;
    static Ev ra[4096]; static int nra;
    static uint8_t rd[16384], lsa[262144];
    char why[200];
    int bad = 0;
    a.mem = (uint8_t*)malloc((size_t)s_npages << 16); b.mem = (uint8_t*)malloc((size_t)s_npages << 16);

    printf("-- natural delivery in the lifted job (SPU_SN_DEFER=4)\n");
    s_stop_at = s_stop_index = s_stop_visit = -1;
    one(0, 0, s_hdr.init_event_mask, 0, &a);
    print_trace("   ");
    ranges("   lifted handler reads:", s_rd);
    ranges("   lifted handler writes:", s_wr);
    { static uint8_t ch[16384]; for (int q = 0; q < 16384; ++q) ch[q] = memcmp(s_take_ls + q * 16, s_iret_ls + q * 16, 16) != 0;
      ranges("   local store changed across the handler:", ch); }
    printf("   job state at 12A0 before %08X, after %08X\n", be(s_take_ls + 0x12A0), be(s_iret_ls + 0x12A0));
    memcpy(rd, s_rd, sizeof rd);
    for (int q = 0; q < 16384; ++q) if (memcmp(s_pass_ls + q * 16, s_x_ls + q * 16, 16)) s_pwr[q] = 1; /* whatever wrote it */
    {   /* does the handler touch anything the pass touches? */
        static uint8_t hw[16384], both[16384];
        int n_rw = 0, n_wr = 0;
        for (int q = 0; q < 16384; ++q) {
            hw[q] = s_wr[q] || memcmp(s_take_ls + q * 16, s_iret_ls + q * 16, 16) != 0;
            both[q] = (hw[q] && (s_prd[q] || s_pwr[q])) || (s_rd[q] && s_pwr[q]);
            n_rw += s_prd[q]; n_wr += s_pwr[q];
        }
        printf("   lifted pass: %d quadwords read, %d written (DMA included); shared with the handler's reads or writes", n_rw, n_wr);
        ranges(":", both);
        printf("   drain hops in the lifted pass %d, with interrupts enabled %d\n", s_hops, s_hops_enabled);
        printf("   loader buffer masks at 1270/1280 when the handler runs: %08X %08X %08X %08X / %08X %08X %08X %08X; store slot at 12F0 %08X\n", be(s_take_ls + 0x1270), be(s_take_ls + 0x1274), be(s_take_ls + 0x1278), be(s_take_ls + 0x127C),
               be(s_take_ls + 0x1280), be(s_take_ls + 0x1284), be(s_take_ls + 0x1288), be(s_take_ls + 0x128C), be(s_take_ls + 0x12F0));
    }
    if (s_natural_only) return 0;

    printf("-- conservative declines at the pass's entry\n");
    {   /* pending at entry: event and parked list are the job's own, not yet taken */
        s_when = kNatural; s_kind = -1;
        s_keep_pending = 1;
        static const char* names[] = { "list parked and event pending", "list parked, event acknowledged elsewhere",
            "reservation-loss enabled, nothing pending", "tag-update enabled, nothing pending", "event mask zero" };
        for (int which = 0; which < 5; ++which) {
            s_keep_pending = 1 + which; /* 1/2: parked; 3/4/5: unsupported event mask, no pending event */
            s_decline_changed = -1;
            const int r = one(1, 0, s_hdr.init_event_mask, 0, &b);
            const int ok = s_taken == 0 && s_decline_changed == 0 && s_entry_state_ok;
            printf("[%s] %s: job end %d, native %s, local store, registers and effects at the decline %s\n", ok ? "PASS" : "FAIL",
                   names[which], r, s_taken == 0 ? "declined" : "taken", s_decline_changed ? "changed" : "unchanged");
            bad += !ok;
        }
        s_keep_pending = 0;
    }

    printf("-- exactly at each boundary: the event is reached and delivered with SRR0 there, in both arms\n");
    static const int counts[3] = { 75, 74, 23 };
    for (int kind = 0; kind < 3; ++kind) {
        int same = 0, total = 0, exact = 0;
        for (int n = 0; n < counts[kind]; ++n) {
            const int r0 = run_at(0, kAtBoundary, kind, n, &a);
            nra = s_nev; memcpy(ra, s_ev, sizeof ra); memcpy(lsa, s_take_ls, sizeof lsa);
            const int ta = s_takes, ia = s_irets;
            uint32_t srr_a = 0, cmds_a = 0, mask_a = 99;
            for (int i = 0; i < nra; ++i) { if (ra[i].kind == T_TAKE) srr_a = ra[i].a; if (ra[i].kind == T_CMD) ++cmds_a; if (ra[i].kind == T_IRET) mask_a = ra[i].b; }
            const int r1 = run_at(1, kAtBoundary, kind, n, &b);
            uint32_t srr_b = 0, cmds_b = 0, mask_b = 99, regs = 0;
            for (int i = 0; i < s_nev; ++i) { if (s_ev[i].kind == T_TAKE) srr_b = s_ev[i].a; if (s_ev[i].kind == T_CMD) ++cmds_b; if (s_ev[i].kind == T_IRET) { mask_b = s_ev[i].b; regs = s_ev[i].d; } }
            ++total;
            int rdsame = 1;
            for (int q = 0; q < 16384; ++q) if (rd[q] && q * 16 < 0x4000 && memcmp(lsa + q * 16, s_take_ls + q * 16, 16)) rdsame = 0;
            /* the kept bytes: r98 or the record, in the saved registers and local store, across the handler */
            const int kept = kind == 2 ? !memcmp(s_take_ls + 0x29E70, s_iret_ls + 0x29E70, 48) && !memcmp(lsa + 0x29E70, s_take_ls + 0x29E70, 48)
                           : kind == 1 ? !memcmp(s_take_gpr + 98 * 16, s_c.irq_gpr + 98, 4) : 1;
            const int st = r0 == 1 && r1 == 1 && b.taken == 3 && final_same(&a, &b, 1, why);
            const int once = ta == 1 && ia == 1 && s_takes == 1 && s_irets == 1 && mask_a == 0 && mask_b == 0 && !regs;
            exact += srr_a == kPc[kind] && srr_b == kPc[kind];
            if (st && once && srr_a == srr_b && cmds_a == cmds_b && rdsame && kept) ++same;
            else if (same + 3 > total - 1) printf("    %05X visit %d: %s; takes %d/%d irets %d/%d srr0 %05X/%05X handler commands %u/%u, handler inputs %s, kept bytes %s\n", kPc[kind], n,
                        r0 == 1 && r1 == 1 ? (b.taken == 3 ? (st ? "state same" : why) : "not handed over") : "job end", ta, s_takes, ia, s_irets, srr_a, srr_b, cmds_a, cmds_b, rdsame ? "same" : "differ", kept ? "kept" : "lost");
        }
        printf("[%s] SRR0 %05X: %d of %d identical, one take, one return, list drained, kept bytes untouched; SRR0 exact in both arms %d\n", same == total ? "PASS" : "FAIL", kPc[kind], same, total, exact);
        bad += same != total || exact != total;
    }
    printf("-- one trace per boundary (lifted, then native prefix)\n");
    for (int kind = 0; kind < 3; ++kind) {
        const int n = kind == 2 ? 14 : 51;
        for (int nat = 0; nat < 2; ++nat) { run_at(nat, kAtBoundary, kind, n, nat ? &b : &a); printf("   %05X visit %d, %s\n", kPc[kind], n, nat ? "native prefix" : "lifted"); print_trace("     "); }
    }

    printf("-- negative controls at the boundaries (native arm)\n");
    {
        static const char* names[] = { "", "the event is lost", "the event is delivered twice", "the handler changes the kept record", "the handler changes a live register", "the resume address is another entry" };
        for (s_plant = 1; s_plant <= 5; ++s_plant)
            for (int kind = 0; kind < 3; ++kind) {
                if ((s_plant == 3 && kind != 2) || (s_plant == 5 && kind == 2)) continue; /* another entry inside the entry runs on a wrong frame and need not end */
                const int n = kind == 2 ? 14 : 50;
                const int keep = s_plant;
                s_plant = 0;
                const int r0 = run_at(0, kAtBoundary, kind, n, &a);
                const int ta = s_takes;
                s_plant = keep;
                const int r1 = run_at(1, kAtBoundary, kind, n, &b);
                uint32_t srr = 0;
                for (int i = 0; i < s_nev; ++i) if (s_ev[i].kind == T_TAKE) srr = s_ev[i].a;
                const int caught = r0 != r1 || s_takes != ta || s_takes != 1 || srr != kPc[kind] || !final_same(&a, &b, 1, why);
                printf("[%s] %s, %05X: takes %d, srr0 %05X\n", caught ? "PASS" : "FAIL", names[s_plant], kPc[kind], s_takes, srr);
                bad += !caught;
            }
        s_plant = 0;
    }
    printf("-- earlier: reached after each effect of the native segment, delivered later there\n");
    {
        run_at(0, kNatural, -1, -1, &a);
        int neff = 0;
        run_at(0, kAtEffect, -1, 9999, &a);
        neff = s_effects;
        printf("   the pass has %d ordered effects\n", neff);
        static const struct { int kind, index; const char* name; } stops[] = { { -1, -1, "no hand-off (pass end)" }, { 0, 52, "157E0, entry 52" }, { 1, 51, "15334, entry 51" }, { 2, 14, "11F40, operation 14" } };
        for (int st = 0; st < 4; ++st) {
            for (int n = 0; n < neff; ++n) {
                const int r0 = run_at(0, kAtEffect, -1, n, &a);
                uint32_t srr_a = 0, at_a = 0, srr_b = 0, at_b = 0, cmds_a = 0, cmds_b = 0;
                const int ta = s_takes;
                for (int i = 0; i < s_nev; ++i) { if (s_ev[i].kind == T_TAKE) { srr_a = s_ev[i].a; at_a = s_ev[i].d; } if (s_ev[i].kind == T_CMD) ++cmds_a; }
                s_when = kAtEffect; s_index = n; s_kind = -1;
                s_stop_at = s_stop_index = s_stop_visit = -1;
                if (stops[st].kind == 0) s_stop_at = stops[st].index; else if (stops[st].kind == 1) s_stop_index = stops[st].index; else if (stops[st].kind == 2) s_stop_visit = stops[st].index;
                const int r1 = one(1, 0, s_hdr.init_event_mask, 0, &b);
                for (int i = 0; i < s_nev; ++i) { if (s_ev[i].kind == T_TAKE) { srr_b = s_ev[i].a; at_b = s_ev[i].d; } if (s_ev[i].kind == T_CMD) ++cmds_b; }
                const int same = r0 == 1 && r1 == 1 && final_same(&a, &b, 0, why);
                bad += !same || ta != 1 || s_takes != 1;
                const int late_status = b.x[2] != a.x[2];
                (void)late_status;
                printf("   %s, reached after effect %d: lifted takes at %05X after %u effects; native at %05X after %u effects; takes %d/%d; handler commands %u/%u; final state %s%s\n",
                       stops[st].name, n, srr_a, at_a, srr_b, at_b, ta, s_takes, cmds_a, cmds_b, same ? "same" : "DIFFERENT: ", same ? "" : (r0 == 1 && r1 == 1 ? why : "job end"));
            }
        }
    }
    printf("-- a yield at the first boundary after the event is reached: ordered effects before the handler\n");
    {
        for (int n = 0; n < 5; ++n) {
            uint32_t at_a = 0, best = 9999, best_pc = 0;
            run_at(0, kAtEffect, -1, n, &a);
            for (int i = 0; i < s_nev; ++i) if (s_ev[i].kind == T_TAKE) at_a = s_ev[i].d;
            for (int kind = 1; kind < 3; ++kind)
                for (int k = 0; k < counts[kind]; ++k) {
                    s_when = kAtEffect; s_index = n; s_kind = -1;
                    s_stop_at = s_stop_index = s_stop_visit = -1;
                    if (kind == 1) s_stop_index = k; else s_stop_visit = k;
                    if (one(1, 0, s_hdr.init_event_mask, 0, &b) != 1) continue;
                    uint32_t srr = 0, at = 0;
                    for (int i = 0; i < s_nev; ++i) if (s_ev[i].kind == T_TAKE) { srr = s_ev[i].a; at = s_ev[i].d; }
                    if (srr == kPc[kind] && at < best) { best = at; best_pc = srr; }
                }
            if (best == 9999) printf("   reached after effect %d: lifted takes after %u effects; no boundary of the pass follows\n", n, at_a);
            else { printf("   reached after effect %d: lifted takes after %u effects, first boundary (%05X) after %u\n", n, at_a, best_pc, best); bad += best != at_a; }
        }
    }
    printf("-- operations with several ordered effects: the captured job with a smaller first slab, lifted code only\n");
    {
        const uint32_t alloc = be(s_fx + sizeof(Hdr) + 0x39BCC);
        uint8_t* line = NULL;
        for (uint32_t k = 0; k < s_npages; ++k) if (s_pages[k] == alloc >> 16) line = s_img + ((size_t)k << 16) + (alloc & 0xFFFFu);
        const uint32_t n_free = line ? be(line + 0x48) : 0;
        int jobs = 0, gaps = 0, shown = 0;
        if (n_free && n_free <= 6) {
            uint8_t* size = line + 0x54 + (n_free - 1) * 8;
            uint8_t keep[4];
            memcpy(keep, size, 4);
            for (uint32_t v = 0x100; v <= 0x1200; v += 0x40) {
                size[0] = 0; size[1] = 0; size[2] = (uint8_t)(v >> 8); size[3] = (uint8_t)v;
                s_natural_only = 0;
                if (run_at(0, kAtEffect, -1, 9999, &a) != 1) continue;
                const int neff = s_effects;
                static uint8_t at[4096];
                static Ev all[4096];
                memcpy(at, s_at_effects, sizeof at);
                memcpy(all, s_ev, sizeof all);
                const int nall = s_nev;
                ++jobs;
                for (int n = 0; n < neff; ++n) {
                    if (run_at(0, kAtEffect, -1, n, &b) != 1) continue;
                    uint32_t taken = 0, srr = 0;
                    for (int i = 0; i < s_nev; ++i) if (s_ev[i].kind == T_TAKE) { srr = s_ev[i].a; taken = s_ev[i].d; }
                    if (taken > (uint32_t)neff || at[taken & 4095]) continue;
                    int later = 0; /* a boundary after it in the pass? */
                    for (int q = (int)taken + 1; q <= neff; ++q) later |= at[q];
                    if (!later) continue;
                    ++gaps;
                    if (shown++ < 1) {
                        printf("   first slab %X bytes, %d effects: reached after effect %d, the lifted code takes it at %05X after %u effects\n", v, neff, n, srr, taken);
                        for (int i = 0; i < nall; ++i) if (all[i].kind == T_EFFECT && (int)all[i].d + 4 > n && (int)all[i].d < n + 6)
                            printf("     effect %u: %02X %08X%s\n", all[i].d, all[i].a, all[i].b, at[(all[i].d + 1) & 4095] ? "   <- a boundary stands after it" : "");
                    }
                }
            }
            memcpy(size, keep, 4);
        }
        printf("   %d slab sizes; deliveries the lifted code makes between ordered effects where none of the three boundaries stands: %d\n", jobs, gaps);
    }
    free(a.mem); free(b.mem);
    return bad;
}
'''


def build(t: pathlib.Path) -> pathlib.Path:
    RT, REPO = rt.RT, rt.REPO
    m = rt.MAIN
    m = swap(m, 'static int s_mode, s_taken', 'static int s_natural_only, s_keep_pending, s_decline_changed, s_entry_state_ok;\nstatic int s_mode, s_taken')
    m = swap(m, 'static uint32_t s_inject;', OBSERVERS.replace('\\\n', '\\\n') + '\nstatic uint32_t s_inject;')
    # the pass's entry and return
    m = swap(m, '    ctx->event_status |= s_inject;\n', '''    ctx->event_status |= s_inject;
    ev(T_PASS, (uint32_t)ctx->int_enable, ctx->event_status, ctx->event_mask, ctx->list_stall_mask);
    s_in_pass = 1;
    memcpy(s_pass_ls, ctx->ls, 262144);
    if (s_keep_pending >= 3) {
        ctx->event_mask = s_keep_pending == 3 ? 0x402u : s_keep_pending == 4 ? 0x3u : 0u;
    } else if (s_keep_pending && !ctx->list_stall_mask) { /* the job's own list as it was parked before the body */
        ctx->list_stall_mask = 1u; if (s_keep_pending == 1) { ctx->list_stall_stat = 1u; ctx->event_status |= 2u; }
    }
    static uint8_t w6_ls0[262144]; static spu_context w6_ctx0; const int w6_n0 = s_nev;
    memcpy(w6_ls0, ctx->ls, 262144); memcpy(&w6_ctx0, ctx, sizeof *ctx);
''')
    m = swap(m, '    s_taken = r;\n', '''    s_taken = r;
    if (r == 0) { s_decline_changed = memcmp(w6_ls0, ctx->ls, 262144) != 0 || memcmp(&w6_ctx0, ctx, sizeof *ctx) != 0 || s_nev != w6_n0; s_entry_state_ok = s_keep_pending >= 3 ? ctx->list_stall_mask == 0u : ctx->list_stall_mask == 1u; if (s_keep_pending) longjmp(s_end, 4); }
    if (r == 3) { ev(T_HANDOFF, ctx->pc & 0x3FFFFu, 0, 0, 0); if (s_when == kAtBoundary && s_plant != 1) reach(ctx); if (s_plant == 5) ctx->pc = 0x157BCu; }
''')
    m = swap(m, '    QueryPerformanceCounter(&s_t1);\n', '    QueryPerformanceCounter(&s_t1);\n    ev(T_LEAVE, 0, 0, 0, 0); s_in_pass = 0;\n')
    m = swap(m, '    s_mode = native; s_taken = 0;', '    point_reset();\n    s_mode = native; s_taken = 0;')
    m = swap(m, 'static int cmp_d(', IRQ_MAIN + '\nstatic int cmp_d(')
    m = swap(m, '    const int bad = check();\n', '    { setvbuf(stdout, NULL, _IONBF, 0); s_natural_only = argc > 2; const int b = irq(); printf("=== INTERRUPT STUDY %s ===\\n", b ? "FAIL" : "DONE"); return b != 0; }\n    const int bad = check();\n')
    (t / 'main.c').write_text(m, encoding='utf-8')

    def fixed_timer(text: str) -> str:
        return '#include "spu_context.h"\nu128 w6_test_dec(void);\n' + text.replace('spu_rdch(ctx, SPU_RdDec)', 'w6_test_dec()')
    body = native_w6.patched_body()
    body = swap(body, 'if (w6_entry_hook(ctx)) { SPU_RET(ctx); }', '{ int _h = w6_entry_hook(ctx); if (_h == 3) return; if (_h) { SPU_RET(ctx); } }')
    for k, pc in enumerate(('157E0', '15334', '11F40')):
        e = f'void gt5p_b0173BF00_spu_func_000{pc}(spu_context* ctx) {{\n'
        body = swap(body, e, e + f'        if (w6_point(ctx, {k})) {{ ctx->pc = 0x{pc}; g_spu_trampoline_fn = gt5p_b0173BF00_spu_func_000{pc}; return; }}\n')
    body = swap(body, 'int w6_entry_hook(spu_context*);', 'u128 w6_rd128(const spu_context*, uint32_t); void w6_wr128(spu_context*, uint32_t, u128);\n#define spu_ls_read128 w6_rd128\n#define spu_ls_write128 w6_wr128\nint w6_entry_hook(spu_context*); int w6_point(spu_context*, int);')
    (t / 'body.c').write_text(fixed_timer(body), encoding='utf-8')
    # the manager, with the quadwords its handler touches observed
    shutil.copytree(native_w6.LIFTED_WWS.parent, t / 'wws', ignore=lambda d, n: [x for x in n if not x.endswith('.h')])
    wws = fixed_timer(native_w6.LIFTED_WWS.read_text(encoding='utf-8'))
    inc = '#include "../../runtime/spu/spu_helpers.h"'
    wws = swap(wws, inc, inc + '\nu128 w6_rd128(const spu_context*, uint32_t); void w6_wr128(spu_context*, uint32_t, u128);\n#define spu_ls_read128 w6_rd128\n#define spu_ls_write128 w6_wr128')
    (t / 'wws' / 'wws.c').write_text(wws, encoding='utf-8')
    # the drain, with its take and its return observed
    d = (RT / 'runtime' / 'spu' / 'spu_drain.c').read_text(encoding='utf-8')
    d = swap(d, '    spu_irq_regs_save(ctx);          /* hardware contract: handler preserves regs */\n', '    spu_irq_regs_save(ctx);\n    w6_irq_take(ctx);\n')
    d = swap(d, '                memcpy(ctx->gpr, ctx->irq_gpr, sizeof ctx->irq_gpr);\n', '                memcpy(ctx->gpr, ctx->irq_gpr, sizeof ctx->irq_gpr);\n                w6_irq_iret(ctx);\n')
    d = swap(d, '            if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) {\n                void (*vf)', '            w6_hop(ctx);\n            if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) {\n                void (*vf)')
    i = d.index('#include "spu_context.h"')
    d = d[:i] + '#include "spu_context.h"\nvoid w6_irq_take(spu_context*); void w6_irq_iret(spu_context*); void w6_hop(spu_context*);\n' + d[i + len('#include "spu_context.h"'):]
    (t / 'drain.c').write_text(d, encoding='utf-8')
    incs = ' '.join(f'/I"{x}"' for x in (REPO / 'src', REPO / 'generated' / 'spu_lifted' / 'b0173BF00', RT, RT / 'include', RT / 'runtime' / 'spu', RT / 'runtime' / 'ppu'))
    flags = f'/nologo /O2 /Ob2 /DNDEBUG /MD /W0 -msse4.1 /D_CRT_SECURE_NO_WARNINGS {incs}'
    jobs = [(t / 'body.c', '/std:c17 /DSPU_CODEGEN_HELPERS /DSPU_LS_NO_PROBES'), (t / 'wws' / 'wws.c', '/std:c17 /DSPU_CODEGEN_HELPERS /DSPU_LS_NO_PROBES'),
            (RT / 'runtime' / 'spu' / 'spu_channels.c', ''), (RT / 'runtime' / 'spu' / 'spu_coherency.c', ''), (t / 'drain.c', ''), (RT / 'runtime' / 'spu' / 'spu_interp.c', ''),
            (REPO / 'src' / 'gt5p_native_scene.c', '/DSPU_LS_NO_PROBES'), (REPO / 'src' / 'gt5p_native_w6.cpp', '/std:c++17 /EHsc -ffp-contract=off'),
            (REPO / 'src' / 'gt5p_native_w6_adapter.cpp', '/std:c++17 /EHsc'), (t / 'main.c', '')]
    clang = r'C:\Program Files\LLVM\bin\clang-cl.exe'
    lines = ['@echo off', f'call "{native_w6.find_vs_vcvars()}" >nul 2>&1']
    objs = []
    for k, (src, fl) in enumerate(jobs):
        o = t / f'o{k}.obj'
        objs.append(f'"{o}"')
        lines.append(f'"{clang}" {flags} {fl} /c "{src}" /Fo"{o}" || exit /b 1')
    exe = t / 'w6irq.exe'
    lines.append(f'"{clang}" /nologo /MD {" ".join(objs)} /Fe"{exe}" || exit /b 1')
    (t / 'b.cmd').write_text('\r\n'.join(lines), encoding='utf-8')
    r = subprocess.run(['cmd', '/c', str(t / 'b.cmd')], capture_output=True, text=True)
    if r.returncode:
        sys.exit('BUILD FAILED\n' + r.stdout[-5000:] + r.stderr[-5000:])
    return exe


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('fixture')
    ap.add_argument('--timeout', type=int, default=900)
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix='native_w6_irq_') as td:
        exe = build(pathlib.Path(td))
        out = subprocess.run([str(exe), args.fixture], timeout=args.timeout, capture_output=True, text=True)
        print(out.stdout, end='')
        if out.returncode not in (0, 1):
            print(f'harness exit {out.returncode & 0xFFFFFFFF:#x}', out.stderr[-1500:])
        return out.returncode


if __name__ == '__main__':
    raise SystemExit(main())
