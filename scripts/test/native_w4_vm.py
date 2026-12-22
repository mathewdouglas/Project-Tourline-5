#!/usr/bin/env python3
r"""Offline whole-job differential oracle + per-opcode cycle profiler for b0196FF40 (W4).

Replays all 384 pre-0x1F real Monza captures in D:\pt5-geom104\unpackcap\{9400,9500,96A0,9E10}-*.bin
from func_00005340 entry all the way through op 0x00 (func_0001036C publication),
comparing lifted b0196FF40 (with all existing native hooks) vs src/gt5p_native_w4_vm.c
byte-for-byte on every emitted geometry PUT and RSX command block PUT.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", "D:/pt5-release/rt-perf"))
_default_lift = Path("D:/pt5-release/0.5.1-rc-104-gen/src/generated/spu_lifted/b0196FF40")
if not _default_lift.exists():
    _default_lift = Path("D:/pt5-release/061-perf/rc-104/src/generated/spu_lifted/b0196FF40")
LIFT_DIR = Path(os.environ.get("W4_LIFT_DIR", str(_default_lift)))
LIFT_C = LIFT_DIR / "spu_recomp.c"
CAP_DIR = Path("D:/pt5-geom104/unpackcap")

HARNESS = r"""
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#define SPU_LS_NO_PROBES 1
#define SPU_CODEGEN_HELPERS 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <intrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "spu_interp.h"

/* Runtime globals required by lifted b0196FF40/spu_recomp.c */
int g_spu_ib_direct = 1;
volatile int g_spu_fast = 1;
volatile int g_yz_lockstep_on = 0;
volatile int g_spu_tlc_fast = 1;
unsigned g_spu_stack_reset_n = 0;
volatile unsigned g_spu_gate = 1; /* the separate tests run */
void* volatile g_pm_flow_ctx = NULL;
volatile int g_spu_task_any = 0;
volatile int g_spu_chain_back = 0;
int g_spu_drain_ret_fast = 1;
int g_gt5p_spu_regpromo = 0;
volatile int g_spu_exp = 0;
int g_ps3_geotrace = 0;
SPU_THREAD_LOCAL unsigned g_spu_irq_takes = 0;
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*) = NULL;
SPU_THREAD_LOCAL uint32_t g_spu_recent[256];
SPU_THREAD_LOCAL uint32_t g_spu_recent_n;
uint8_t* vm_base = NULL;

int spu_ib_direct_init(void) { return 1; }
int gt5p_spu_regpromo_init(void) { return 0; }
int gt5p_spu_regpromo_check(spu_context* ctx, uint32_t pc) { (void)ctx; (void)pc; return 0; }
void gt5p_geotrace_batch(spu_context* ctx, uint32_t kind) { (void)ctx; (void)kind; }
void spu_set_image(spu_context* ctx, int32_t img) { ctx->image_id = (uint32_t)img; }
void spu_stop(spu_context* ctx) { ctx->status = SPU_STATUS_STOPPED_BY_STOP; }
int spu_spurs_taskset_syscall(spu_context* ctx, uint32_t code) { (void)ctx; (void)code; return 0; }

/* Function table registered by b0196FF40/spu_recomp.c */
typedef void (*spu_fn_t)(spu_context*);
static spu_fn_t s_fn_tab[0x10000];
void spu_register_function(uint32_t addr, spu_fn_t fn) {
    s_fn_tab[(addr >> 2) & 0xFFFFu] = fn;
}
spu_lifted_fn spu_lifted_lookup(const spu_context* ctx, uint32_t lsa) {
    (void)ctx;
    return s_fn_tab[(lsa >> 2) & 0xFFFFu];
}

/* Mock WWS callback addresses (in LS 0x1330 vtable, < 0x4000) */
static int s_wws_release_calls = 0;
static int s_wws_notify_calls = 0;
static uint32_t s_step_guard = 0;
static uint32_t s_get_guard = 0;

/* Per-opcode profiler hooks */
static uint64_t s_op_cyc[48];
static uint32_t s_op_cnt[48];
static int s_profile_ops = 0;
int g_w4_vm_bypass = 0;

/* Mock MFC DMA & guest-RAM capture buffer */
typedef struct {
    uint32_t ea;
    uint32_t size;
    uint32_t offset; /* offset into data[] */
    uint8_t  cmd;
} PutRec;

typedef struct {
    PutRec   puts[64];
    int      n_puts;
    uint8_t* data;
    uint32_t data_used;
    uint32_t data_cap;
    uint32_t ring_cur;
    uint32_t ring_base;
    uint32_t ring_limit;
    uint32_t mfc_lsa;
    uint32_t mfc_eal;
    uint32_t mfc_size;
    uint32_t mfc_tag;
    uint32_t tag_mask;
    uint32_t atomic_stat;
} MockBus;

static MockBus s_bus;

static void bus_reset(uint32_t ring_base, uint32_t ring_limit) {
    s_bus.n_puts = 0;
    s_bus.data_used = 0;
    s_bus.ring_base = ring_base;
    s_bus.ring_limit = ring_limit;
    s_bus.ring_cur = ring_base;
    s_bus.mfc_lsa = s_bus.mfc_eal = s_bus.mfc_size = s_bus.mfc_tag = 0;
    s_bus.tag_mask = 0;
    s_bus.atomic_stat = 0;
    s_wws_release_calls = 0;
    s_wws_notify_calls = 0;
    s_step_guard = 0;
    s_get_guard = 0;
}

static inline uint32_t rd32_be(const uint8_t* p) {
    uint32_t v; memcpy(&v, p, 4); return _byteswap_ulong(v);
}
static inline void wr32_be(uint8_t* p, uint32_t v) {
    v = _byteswap_ulong(v); memcpy(p, &v, 4);
}
static inline uint16_t rd16_be(const uint8_t* p) {
    uint16_t v; memcpy(&v, p, 2); return _byteswap_ushort(v);
}

void spu_wrch_impl(spu_context* ctx, uint32_t ch, u128 val) {
    uint32_t v = val._u32[0];
    switch (ch) {
    case MFC_LSA:   s_bus.mfc_lsa = v & 0x3FFFFu; break;
    case MFC_EAL:   s_bus.mfc_eal = v; break;
    case MFC_Size:  s_bus.mfc_size = v; break;
    case MFC_TagID: s_bus.mfc_tag = v; break;
    case MFC_WrTagMask: s_bus.tag_mask = v; break;
    case MFC_WrTagUpdate: break;
    case MFC_Cmd: {
        uint8_t cmd = (uint8_t)v;
        uint32_t lsa = (s_bus.mfc_lsa ? s_bus.mfc_lsa : ctx->mfc_lsa) & 0x3FFFFu;
        uint32_t ea  = s_bus.mfc_eal ? s_bus.mfc_eal : ctx->mfc_eal;
        uint32_t sz  = s_bus.mfc_size ? s_bus.mfc_size : ctx->mfc_size;
        static int s_mfc_dbg = 0; (void)s_mfc_dbg;
        s_bus.mfc_lsa = s_bus.mfc_eal = s_bus.mfc_size = 0;
        if (cmd == 0x20 || cmd == 0x21 || cmd == 0x22 || cmd == 0x24 || cmd == 0x28) {
            /* MFC_PUT / PUTB / PUTF */
            if (s_bus.n_puts < 64 && s_bus.data_used + sz <= s_bus.data_cap) {
                PutRec* r = &s_bus.puts[s_bus.n_puts++];
                r->ea = ea;
                r->size = sz;
                r->offset = s_bus.data_used;
                r->cmd = cmd;
                memcpy(s_bus.data + s_bus.data_used, ctx->ls + lsa, sz);
                s_bus.data_used += sz;
            }
        } else if (cmd == 0x40 || cmd == 0x41 || cmd == 0x42 || cmd == 0x44) {
            /* MFC_GET: RSX GET label or poll_ea -> return safe ready value */
            if (++s_get_guard > 200u) {
                printf("GET_SPIN pc=0x%05X ea=0x%08X lsa=0x%05X sz=%u\n", ctx->pc, ea, lsa, sz);
                fflush(stdout);
                ctx->status = SPU_STATUS_STOPPED_BY_STOP;
                return;
            }
            if (sz == 4) {
                /* RSX GET label: far ahead of ring_cur so ring has ample space */
                wr32_be(ctx->ls + lsa, s_bus.ring_limit - 0x1000u);
            } else if (sz == 16 && (lsa & 0xFFFu) == 0x080u) {
                /* Per-lane ring descriptor into w4_ctx + 0x80: base, limit, cur, get_label_ea */
                wr32_be(ctx->ls + lsa + 0,  s_bus.ring_base);
                wr32_be(ctx->ls + lsa + 4,  s_bus.ring_limit);
                wr32_be(ctx->ls + lsa + 8,  s_bus.ring_base);
                wr32_be(ctx->ls + lsa + 12, 0x40000100u);
            } else if (sz == 16) {
                memset(ctx->ls + lsa, 0, 16);
                wr32_be(ctx->ls + lsa + 8, 1); /* poll ready */
            } else if (sz <= 16384) {
                memset(ctx->ls + lsa, 0, sz);
            }
        } else if (cmd == 0xD0) {
            if (++s_get_guard > 200u) {
                printf("LLAR_SPIN pc=0x%05X ea=0x%08X lsa=0x%05X\n", ctx->pc, ea, lsa);
                fflush(stdout);
                ctx->status = SPU_STATUS_STOPPED_BY_STOP;
                return;
            }
            /* MFC_GETLLAR (128B atomic ring allocator line) */
            memset(ctx->ls + lsa, 0, 128);
            wr32_be(ctx->ls + lsa + 0, s_bus.ring_cur);
            wr32_be(ctx->ls + lsa + 4, s_bus.ring_limit);
            wr32_be(ctx->ls + lsa + 8, s_bus.ring_base);
            s_bus.atomic_stat = 0;
        } else if (cmd == 0xB4) {
            /* MFC_PUTLLC (succeeds immediately) */
            s_bus.ring_cur = rd32_be(ctx->ls + lsa + 0);
            s_bus.atomic_stat = 0;
        }
        break;
    }
    default: break;
    }
}

u128 spu_rdch_impl(spu_context* ctx, uint32_t ch) {
    (void)ctx;
    u128 r; memset(&r, 0, sizeof(r));
    switch (ch) {
    case MFC_RdTagStat:    r._u32[0] = ctx->mfc_tag_mask ? ctx->mfc_tag_mask : (s_bus.tag_mask ? s_bus.tag_mask : 1u); break;
    case MFC_RdAtomicStat: r._u32[0] = s_bus.atomic_stat; break;
    case SPU_RdDec: {
        static uint32_t s_dec = 0x7FFFFFFFu;
        s_dec -= 4096u;
        r._u32[0] = s_dec;
        break;
    }
    default: break;
    }
    return r;
}

u128 spu_rchcnt_impl(spu_context* ctx, uint32_t ch) {
    (void)ctx; (void)ch;
    u128 r; memset(&r, 0, sizeof(r));
    r._u32[0] = 1;
    return r;
}

#ifndef spu_wrch
void spu_wrch(spu_context* ctx, uint32_t ch, u128 val) { spu_wrch_impl(ctx, ch, val); }
#endif
#ifndef spu_rdch
u128 spu_rdch(spu_context* ctx, uint32_t ch) { return spu_rdch_impl(ctx, ch); }
#endif
#ifndef spu_rchcnt
u128 spu_rchcnt(spu_context* ctx, uint32_t ch) { return spu_rchcnt_impl(ctx, ch); }
#endif

/* Stub W4 publication observer hooks (diagnostic-only, not active here) */
void gt5p_w4_pub_put16k(spu_context* ctx) { (void)ctx; }
void gt5p_w4_pub_put_tail(spu_context* ctx) { (void)ctx; }
void gt5p_w4_pub_put_done(spu_context* ctx) { (void)ctx; }
void gt5p_w4_pub_geom_begin(spu_context* ctx) { (void)ctx; }
void gt5p_w4_pub_enter(spu_context* ctx) { (void)ctx; }
void gt5p_w4_pub_cmd_prep(spu_context* ctx) { (void)ctx; }
void gt5p_w4_pub_exit(spu_context* ctx) { (void)ctx; }
void gt5p_w4_pub_abort(spu_context* ctx) { (void)ctx; }
void gt5p_spu_clear_words(spu_context* ctx) {
    uint32_t base = ctx->gpr[83]._u32[0];
    uint32_t cur = ctx->gpr[15]._u32[0];
    uint32_t end = ctx->gpr[6]._u32[0];
    if (cur < end && base + end <= SPU_LS_SIZE) {
        memset(ctx->ls + base + cur, 0, end - cur);
        ctx->gpr[15]._u32[0] = end;
    }
}

void spu_indirect_branch(spu_context* ctx) {
    uint32_t target = ctx->pc & 0x3FFFCu;
    if (++s_step_guard > 200000u) {
        printf("IB_SPIN target=0x%05X lr=0x%05X\n", target, ctx->gpr[0]._u32[0]);
        ctx->status = SPU_STATUS_STOPPED_BY_STOP;
        return;
    }
    if (target < 0x4000u) {
        /* WWS callback: 0x2008=fn_30(cfg), 0x200C=fn_34(acquire), 0x2000=fn_44(notify), 0x2004=fn_48(release) */
        if (target == 0x200Cu) {
            /* Acquire staging buffer (slot 3 -> LS 0x2F000, tag 3; slot 4 -> LS 0x37000, tag 4) */
            uint32_t slot = ctx->gpr[4]._u32[0];
            uint32_t buf_ls = (slot == 3u) ? 0x2F000u : 0x37000u;
            memset(&ctx->gpr[3], 0, 16);
            ctx->gpr[3]._u32[0] = slot & 0xFFFFu;
            ctx->gpr[3]._u32[1] = ((buf_ls >> 2) & 0xFFFFu) << 16;
        } else if (ctx->gpr[0]._u32[0] == 0x7500u) s_wws_release_calls++;
        else if (ctx->gpr[0]._u32[0] == 0x7530u) s_wws_notify_calls++;
        ctx->pc = ctx->gpr[0]._u32[0];
        return;
    }
    spu_fn_t fn = s_fn_tab[(target >> 2) & 0xFFFFu];
    if (!fn) {
        if (target >= 0x12000u) {
            printf("BAD_TARGET 0x%05X (lr=0x%05X sp=0x%05X)\n", target, ctx->gpr[0]._u32[0], ctx->gpr[1]._u32[0]);
            ctx->status = SPU_STATUS_STOPPED_BY_STOP;
            return;
        }
        /* Mid-function computed jump (e.g. 0x8FBC..0x8FD4 Duff's memcpy): interpret until return or lifted entry */
        spu_interp_run_until(ctx, target, ctx->gpr[0]._u32[0] & 0x3FFFCu);
        return;
    }
    /* Profile top-level bytecode opcode calls from 0x53D8 (lr == 0x5548) */
    if (s_profile_ops && ctx->gpr[0]._u32[0] == 0x5548u) {
        uint8_t op = (uint8_t)(ctx->gpr[80]._u32[0] & 0xFFu);
        static int s_dbg = 0;
        (void)s_dbg;
        uint64_t t0 = __rdtsc();
        fn(ctx);
        uint32_t tr_n = 0;
        while (g_spu_trampoline_fn) {
            spu_fn_t tf = g_spu_trampoline_fn;
            g_spu_trampoline_fn = NULL;
            tf(ctx);
            if (++tr_n > 200000u) {
                printf("TRAMP_SPIN op=0x%02X pc=0x%05X\n", op, ctx->pc);
                fflush(stdout);
                ctx->status = SPU_STATUS_STOPPED_BY_STOP;
                return;
            }
        }
        s_op_cyc[op] += __rdtsc() - t0;
        s_op_cnt[op]++;
        return;
    }
    fn(ctx);
}

void spu_drain_call_impl(spu_context* ctx, uint32_t ret_pc) {
    while (g_spu_trampoline_fn) {
        spu_fn_t tf = g_spu_trampoline_fn;
        g_spu_trampoline_fn = NULL;
        tf(ctx);
        if (ctx->status == SPU_STATUS_STOPPED_BY_STOP) break;
    }
    if ((ctx->pc & 0x3FFFCu) != (ret_pc & 0x3FFFCu) && ctx->status != SPU_STATUS_STOPPED_BY_STOP) {
        /* continue until return pc */
        int guard = 0;
        while ((ctx->pc & 0x3FFFCu) != (ret_pc & 0x3FFFCu) && guard++ < 100000) {
            uint32_t pc = ctx->pc & 0x3FFFCu;
            spu_fn_t fn = s_fn_tab[(pc >> 2) & 0xFFFFu];
            if (!fn) break;
            fn(ctx);
            while (g_spu_trampoline_fn) {
                spu_fn_t tf = g_spu_trampoline_fn;
                g_spu_trampoline_fn = NULL;
                tf(ctx);
            }
            if (ctx->status == SPU_STATUS_STOPPED_BY_STOP) break;
        }
    }
}

extern void gt5p_b0196FF40_spu_recomp_register(void);
extern void gt5p_b0196FF40_spu_func_00005340(spu_context* ctx);
extern int gt5p_native_w4_vm(spu_context* ctx);
extern int gt5p_w4_vm_prescan(const uint8_t* ls, uint32_t cmd_buf, uint64_t mask);
extern uint64_t g_w4_nat_op_cyc[48];
extern uint32_t g_w4_nat_op_cnt[48];

/* Initialize a clean 0x05340 entry state from a pre-0x1F unpackcap snapshot */
static int init_job_from_cap(const char* path, spu_context* ctx) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    char hdr[24];
    if (fread(hdr, 1, 24, f) != 24 || memcmp(hdr, "SPUCAP1", 7) != 0) { fclose(f); return 0; }
    memset(ctx, 0, sizeof(*ctx));
    ctx->ls = ctx->ls_store;
    if (fread(ctx->gpr, 1, 2048, f) != 2048 || fread(ctx->ls, 1, 262144, f) != 262144) { fclose(f); return 0; }
    fclose(f);

    /* Find w4_ctx (0x1F000) and verify in_buf (0x17000) */
    uint32_t w4_ctx = 0x1F000u;
    if (rd32_be(ctx->ls + w4_ctx + 0xB0u) != w4_ctx + 0x10000u) return 0;
    uint32_t in_buf = rd32_be(ctx->ls + w4_ctx + 0x90u);
    uint32_t tag1 = rd32_be(ctx->ls + w4_ctx + 0x94u);
    uint32_t tag2 = rd32_be(ctx->ls + w4_ctx + 0x98u);
    if (in_buf != 0x17000u) return 0;

    /* Preserve ring geometry from existing w4_ctx +0x80..+0x8C if any, or use mock ring */
    uint32_t ring_base  = rd32_be(ctx->ls + w4_ctx + 0x80u);
    uint32_t ring_limit = rd32_be(ctx->ls + w4_ctx + 0x84u);
    if (!ring_base || ring_limit <= ring_base) {
        ring_base  = 0x41000000u;
        ring_limit = 0x41800000u;
    }

    /* Reset w4_ctx[0x000..0x10000) freshly like 0x04C14 */
    memset(ctx->ls + w4_ctx, 0, 0x10000u);
    wr32_be(ctx->ls + w4_ctx + 0x80u, ring_base);
    wr32_be(ctx->ls + w4_ctx + 0x84u, ring_limit);
    wr32_be(ctx->ls + w4_ctx + 0x88u, ring_base);
    wr32_be(ctx->ls + w4_ctx + 0x8Cu, 0x40000100u);
    wr32_be(ctx->ls + w4_ctx + 0x90u, in_buf);
    wr32_be(ctx->ls + w4_ctx + 0x94u, tag1);
    wr32_be(ctx->ls + w4_ctx + 0x98u, tag2);
    wr32_be(ctx->ls + w4_ctx + 0xB0u, w4_ctx + 0x10000u);

    uint16_t cmd_len = rd16_be(ctx->ls + in_buf + 0x0Eu);
    uint32_t cmd_al  = ((uint32_t)cmd_len + 15u) & ~15u;
    uint32_t cmd_dst = w4_ctx + 0x500u;
    memcpy(ctx->ls + cmd_dst, ctx->ls + in_buf, cmd_al);
    wr32_be(ctx->ls + w4_ctx + 0x1C0u, cmd_dst);
    wr32_be(ctx->ls + w4_ctx + 0xA0u, cmd_dst + cmd_al);

    /* Ensure 0x118A0 points to a valid wws_ctx with fn_30/fn_34/fn_44/fn_48 < 0x4000 */
    wr32_be(ctx->ls + 0x118A0u, 0x1330u);
    wr32_be(ctx->ls + 0x1330u + 48u, 0x2008u);
    wr32_be(ctx->ls + 0x1330u + 52u, 0x200Cu);
    wr32_be(ctx->ls + 0x1330u + 68u, 0x2000u);
    wr32_be(ctx->ls + 0x1330u + 72u, 0x2004u);

    /* Entry registers for func_00005340(w4_ctx) */
    memset(ctx->gpr, 0, sizeof(ctx->gpr));
    ctx->gpr[0]._u32[0] = 0x4CF0u;
    ctx->gpr[1]._u32[0] = 0x3F890u;
    ctx->gpr[3]._u32[0] = w4_ctx;
    ctx->pc = 0x5340u;
    ctx->status = SPU_STATUS_RUNNING;
    ctx->resident_code[0].image_id = 1;
    ctx->resident_code[0].lsa = 0x4000;
    ctx->resident_code[0].size = 0x20000;
    return 1;
}

static void run_lifted_5340(spu_context* ctx) {
    g_spu_trampoline_fn = NULL;
    gt5p_b0196FF40_spu_func_00005340(ctx);
    spu_drain_call(ctx, 0x4CF0u);
}

int main(void) {
    _putenv("GT5P_NATIVE_W4_UNPACK=1");
    _putenv("GT5P_NATIVE_W4_PACK=1");
    _putenv("GT5P_NATIVE_W4_VM=1");
    gt5p_b0196FF40_spu_recomp_register();

    s_bus.data_cap = 4 * 1024 * 1024;
    s_bus.data = (uint8_t*)malloc(s_bus.data_cap);
    uint8_t* ref_data = (uint8_t*)malloc(s_bus.data_cap);
    PutRec ref_puts[64];

    static spu_context orig, a, b;
    const char* prefs[4] = { "9400", "9500", "96A0", "9E10" };
    int total = 0, ok_lift = 0, nat_handled = 0, bad = 0;
    uint64_t total_lift_cyc = 0, total_nat_cyc = 0;
    uint64_t total_geom_bytes = 0, total_cmd_bytes = 0;

    for (int pi = 0; pi < 4; pi++) {
        for (int i = 0; i < 96; i++) {
            char path[260];
            snprintf(path, sizeof(path), "D:/pt5-geom104/unpackcap/%s-%03d.bin", prefs[pi], i);
            if (!init_job_from_cap(path, &orig)) continue;
            total++;

            /* 1. Lifted reference run (with per-opcode profiling) */
            a = orig; a.ls = a.ls_store;
            bus_reset(0x41000000u, 0x41800000u);
            s_profile_ops = 1;
            g_w4_vm_bypass = 1;
            uint64_t t0 = __rdtsc();
            run_lifted_5340(&a);
            uint64_t dt_lift = __rdtsc() - t0;
            g_w4_vm_bypass = 0;
            s_profile_ops = 0;

            if (a.status == SPU_STATUS_STOPPED_BY_STOP || s_bus.n_puts == 0) {
                printf("LIFT_ERR %s-%03d: status=%d puts=%d\n", prefs[pi], i, a.status, s_bus.n_puts);
                bad++;
                if (bad >= 5) goto done;
                continue;
            }
            ok_lift++;
            total_lift_cyc += dt_lift;
            int ref_n = s_bus.n_puts;
            uint32_t ref_bytes = s_bus.data_used;
            memcpy(ref_puts, s_bus.puts, sizeof(PutRec) * ref_n);
            memcpy(ref_data, s_bus.data, ref_bytes);
            if (ref_n >= 2) {
                total_geom_bytes += ref_puts[0].size;
                total_cmd_bytes  += ref_puts[ref_n - 1].size;
            }

            /* 2. Native VM candidate run */
            b = orig; b.ls = b.ls_store;
            bus_reset(0x41000000u, 0x41800000u);
            uint64_t t1 = __rdtsc();
            int handled = gt5p_native_w4_vm(&b);
            uint64_t dt_nat = __rdtsc() - t1;
            if (handled) {
                nat_handled++;
                total_nat_cyc += dt_nat;
                int diff = (s_bus.n_puts != ref_n) || (s_bus.data_used != ref_bytes) ||
                           (memcmp(s_bus.data, ref_data, ref_bytes) != 0);
                for (int k = 0; !diff && k < ref_n; k++) {
                    if (s_bus.puts[k].ea != ref_puts[k].ea || s_bus.puts[k].size != ref_puts[k].size)
                        diff = 1;
                }
                if (diff) {
                    bad++;
                    printf("MISMATCH %s-%03d: ref_puts=%d(%uB) nat_puts=%d(%uB)\n",
                        prefs[pi], i, ref_n, ref_bytes, s_bus.n_puts, s_bus.data_used);
                    for (int k = 0; k < ref_n && k < s_bus.n_puts; k++) {
                        int dsz = (ref_puts[k].ea != s_bus.puts[k].ea || ref_puts[k].size != s_bus.puts[k].size);
                        int foff = -1;
                        if (!dsz) {
                            for (uint32_t j = 0; j < ref_puts[k].size; j++) {
                                if (ref_data[ref_puts[k].offset + j] != s_bus.data[s_bus.puts[k].offset + j]) { foff = (int)j; break; }
                            }
                        }
                        if (dsz || foff >= 0) {
                            printf("  put[%d] ref=(ea=0x%08X sz=%u) nat=(ea=0x%08X sz=%u) first_diff=%d",
                                k, ref_puts[k].ea, ref_puts[k].size, s_bus.puts[k].ea, s_bus.puts[k].size, foff);
                            if (foff >= 0) printf(" ref=0x%02X nat=0x%02X",
                                ref_data[ref_puts[k].offset + foff], s_bus.data[s_bus.puts[k].offset + foff]);
                            printf("\n");
                        }
                    }
                    if (bad >= 5) goto done;
                }
            }
        }
    }
done:
    printf("WHOLE_JOB_ORACLE: total=%d lifted_ok=%d native_handled=%d bad=%d\n",
        total, ok_lift, nat_handled, bad);
    printf("  avg_lifted=%.1f cyc/job  avg_geom=%.0f B  avg_cmd=%.0f B\n",
        ok_lift ? (double)total_lift_cyc / ok_lift : 0.0,
        ok_lift ? (double)total_geom_bytes / ok_lift : 0.0,
        ok_lift ? (double)total_cmd_bytes / ok_lift : 0.0);
    if (nat_handled > 0) {
        printf("  avg_native=%.1f cyc/job  speedup=%.2fx\n",
            (double)total_nat_cyc / nat_handled,
            total_nat_cyc ? (double)total_lift_cyc / (double)total_nat_cyc : 0.0);
    }
    printf("\n=== PER-OPCODE LIFTED vs NATIVE CYCLE BREAKDOWN (across %d Monza jobs) ===\n", ok_lift);
    uint64_t op_sum = 0, nat_sum = 0;
    for (int op = 0; op < 48; op++) { op_sum += s_op_cyc[op]; nat_sum += g_w4_nat_op_cyc[op]; }
    for (int op = 0; op < 48; op++) {
        if (s_op_cnt[op] > 0 || g_w4_nat_op_cnt[op] > 0) {
            double l_avg = s_op_cnt[op] ? (double)s_op_cyc[op] / s_op_cnt[op] : 0.0;
            double n_avg = g_w4_nat_op_cnt[op] ? (double)g_w4_nat_op_cyc[op] / g_w4_nat_op_cnt[op] : 0.0;
            printf("  op 0x%02X: cnt=%4u  lift=%7.0f (%4.1f%%)  nat=%7.0f (%4.1f%%)  spd=%4.2fx\n",
                op, g_w4_nat_op_cnt[op] ? g_w4_nat_op_cnt[op] : s_op_cnt[op],
                l_avg, op_sum ? 100.0 * (double)s_op_cyc[op] / (double)op_sum : 0.0,
                n_avg, nat_sum ? 100.0 * (double)g_w4_nat_op_cyc[op] / (double)nat_sum : 0.0,
                n_avg > 0 ? l_avg / n_avg : 0.0);
        }
    }
    free(s_bus.data);
    free(ref_data);
    return (bad == 0 && ok_lift == total) ? 0 : 1;
}
"""


def main():
    cc = r"C:\Program Files\LLVM\bin\clang-cl.exe"
    cache_dir = Path("D:/pt5-geom104/w4_vm_obj")
    cache_dir.mkdir(parents=True, exist_ok=True)
    common = [
        cc, "/O2", "/clang:-mavx2", "/clang:-msse4.1",
        "/clang:-ffp-contract=off", "/clang:-fno-strict-aliasing",
        "/D_CRT_SECURE_NO_WARNINGS", "/DSPU_LS_NO_PROBES", "/DSPU_CODEGEN_HELPERS",
        f"/I{RT / 'runtime/spu'}", f"/I{RT / 'include'}", f"/I{LIFT_DIR}",
    ]
    # Cache heavy static objs so re-runs take ~1s
    cached_srcs = [
        (LIFT_C, cache_dir / "b0196FF40_spu_recomp.obj"),
        (RT / "runtime/spu/spu_interp.c", cache_dir / "spu_interp.obj"),
        (ROOT / "src/gt5p_native_cull.c", cache_dir / "gt5p_native_cull.obj"),
        (ROOT / "src/gt5p_native_w4_unpack.c", cache_dir / "gt5p_native_w4_unpack.obj"),
        (ROOT / "src/gt5p_native_w4_pack.c", cache_dir / "gt5p_native_w4_pack.obj"),
    ]
    objs = []
    for src, obj in cached_srcs:
        if not obj.exists() or obj.stat().st_mtime < src.stat().st_mtime:
            r = subprocess.run(common + ["/c", str(src), f"/Fo:{obj}"], capture_output=True, text=True)
            if r.returncode != 0:
                print(r.stdout + r.stderr)
                sys.exit(r.returncode)
        objs.append(str(obj))

    with tempfile.TemporaryDirectory() as td:
        hpath = Path(td) / "test_w4_vm.c"
        epath = Path(td) / "test_w4_vm.exe"
        hpath.write_text(HARNESS)
        cmd = common + ["/DW4_VM_PROF", str(hpath), str(ROOT / "src/gt5p_native_w4_vm.c"), str(ROOT / "src/gt5p_native_w4_op2a.c"), str(ROOT / "src/gt5p_native_w4_geom.c")] + objs + [f"/Fe:{epath}"]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout + r.stderr)
            sys.exit(r.returncode)
        r2 = subprocess.run([str(epath)], timeout=10)
        sys.exit(r2.returncode)


if __name__ == "__main__":
    main()
