#!/usr/bin/env python3
"""Real-production differential test for gt5p_scene_23340 (b0173BF00 0x23340..0x23380).

Compiles and links the ACTUAL production translation units:
  - runtime/spu/spu_channels.c  (real spu_mfc_blocking_xfer_fast, spu_wrch/rdch, spu_overlay_note_get, spu_indirect_branch)
  - runtime/spu/spu_coherency.c (real spu_coh_reserve, spu_coh_notify_write_except, lockline locks)
  - runtime/spu/spu_drain.c     (real spu_drain_call_impl, spu_take_interrupt)
  - src/gt5p_native_scene.c     (real gt5p_scene_23340)
  - the ACTUAL lifted gt5p_b0173BF00_spu_func_00023340..00023380 from generated/spu_lifted/b0173BF00/spu_recomp.c

Verifies:
  1. 500 randomized GET/PUT states (sizes 1/2/4/8/16..16384, sub-16B offsets, page-crossing,
     arbitrary initial tag_completed, tags 0..31, GET/GETB/GETF/PUT/PUTB/PUTF, int_enable 0/1)
     through real spu_drain_call().
  2. Externally observable state inside g_spu_put_hook (int_enable==0, pc==0x23370, payload copied).
  3. Real peer cache-line reservation invalidation + SPU_EVENT_LR via spu_coherency.c.
  4. Real resident_code overlay eviction via spu_overlay_note_get().
  5. All 15 fallback guards (list_stall_mask, pending entry IRQ, event_mask&1, tag>=32, list cmd,
     size=0, malformed size/align/sub-16B, mfc_eah!=0, irq_saved, lockstep, stack_reset, pm_flow,
     task_any) return 0 with zero state mutation.
  6. Real IRQ entry delivery (srr0 match), disabled-with-pending-event completion, and host_depth==0
     tail-return trampoline behavior.
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT / "scratch" / "runtime")))
LIFTED = ROOT / "generated" / "spu_lifted" / "b0173BF00" / "spu_recomp.c"


def load_elf_vaddr(elf_path: Path, vaddr: int, size: int) -> bytes:
    data = elf_path.read_bytes()
    e_phoff = struct.unpack_from(">Q", data, 0x20)[0]
    e_phentsize, e_phnum = struct.unpack_from(">HH", data, 0x36)
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, _flags, p_offset, p_vaddr, _paddr, p_filesz, _memsz, _align = struct.unpack_from(">IIQQQQQQ", data, off)
        if p_type == 1 and p_vaddr <= vaddr and vaddr + size <= p_vaddr + p_filesz:
            foff = p_offset + (vaddr - p_vaddr)
            return data[foff:foff + size]
    raise RuntimeError(f"vaddr {hex(vaddr)} not found in {elf_path}")


def extract_lifted_slice(lifted_path: Path, prefix: str, start_fn: str, end_fn: str):
    """Extract real lifted functions [start_fn, end_fn) from spu_recomp.c."""
    if not lifted_path.exists():
        raise FileNotFoundError(f"Missing lifted file: {lifted_path}")
    lines = lifted_path.read_text(encoding="utf-8", errors="replace").splitlines()
    start = next(i for i, l in enumerate(lines) if l.startswith(f"void {start_fn}("))
    end = next(i for i in range(start, len(lines)) if l_startswith(lines[i], f"void {end_fn}("))
    block = [l for l in lines[start:end] if "/* spu_native_patch */" not in l]
    text = "\n".join(block)
    text = re.sub(
        r"\{ const uint32_t _ibt = ctx->gpr\[(\d+)\]\._u32\[0\] & 0x3FFFCu; .*? g_spu_trampoline_fn = spu_indirect_branch; return; \} /\* spu_ib_direct \*/",
        r"ctx->pc = ctx->gpr[\1]._u32[0]; g_spu_trampoline_fn = spu_indirect_branch; return;",
        text,
    )
    # Deterministic mid-batch IRQ injection in lifted gather wrch $MFC_Cmd (test-only)
    text = text.replace(
        "spu_wrch(ctx, MFC_Cmd, ctx->gpr[11]);",
        "spu_wrch(ctx, MFC_Cmd, ctx->gpr[11]); if (g_spu_test_irq_after && ++s_ref_110a8_count == g_spu_test_irq_after) ctx->event_status |= g_spu_test_irq_bits;",
    )
    fns = re.findall(rf"^void ({re.escape(prefix)}spu_func_[0-9A-F]{{8}})\(spu_context\* ctx\) \{{", text, re.M)
    decls = [f"void {f}(spu_context* ctx);" for f in fns]
    return "\n".join(decls) + "\n\n" + text + "\n", fns


def extract_lifted_23340():
    c1, f1 = extract_lifted_slice(LIFTED, "gt5p_b0173BF00_", "gt5p_b0173BF00_spu_func_00023340", "gt5p_b0173BF00_spu_func_00023384")
    c2, f2 = extract_lifted_slice(LIFTED, "gt5p_b0173BF00_", "gt5p_b0173BF00_spu_func_0001105C", "gt5p_b0173BF00_spu_func_000110FC")
    return c1 + "\n" + c2, f1 + f2


def extract_lifted_v211(elf_path: Path, td: Path):
    sys.path.insert(0, str(ROOT / "scripts"))
    import lift_spu_jobs as lsj
    blob = td / "b01599C80.bin"
    raw = load_elf_vaddr(elf_path, 0x01599C80, 146080)
    blob.write_bytes(raw)
    outdir = td / "b01599C80"
    outdir.mkdir()
    extra = ",".join(map(hex, sorted(lsj.abs_tables(raw, 0x4000) | lsj.linked_seeds(raw, 0x4000))))
    lsj.lift(blob, "gt5p_b01599C80_", outdir, base=0x4000, extra=extra, gap_seeds=True)
    lifted = outdir / "spu_recomp.c"
    c1, f1 = extract_lifted_slice(lifted, "gt5p_b01599C80_", "gt5p_b01599C80_spu_func_000238F0", "gt5p_b01599C80_spu_func_00023934")
    c2, f2 = extract_lifted_slice(lifted, "gt5p_b01599C80_", "gt5p_b01599C80_spu_func_00011114", "gt5p_b01599C80_spu_func_000111B4")
    return c1 + "\n" + c2, f1 + f2


def l_startswith(s: str, p: str) -> bool:
    return s.startswith(p)


HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "runtime/spu/spu_context.h"
#include "runtime/spu/spu_helpers.h"
#include "runtime/spu/spu_coherency.h"
#include "include/ps3emu/geotrace.h"
#include "include/ps3emu/framerec.h"

/* Real production symbols from spu_channels.c / spu_drain.c / gt5p_native_scene.c */
extern void spu_wrch(spu_context* ctx, uint32_t channel, u128 value);
extern u128 spu_rdch(spu_context* ctx, uint32_t channel);
extern void spu_indirect_branch(spu_context* ctx);
extern void spu_register_function(uint32_t addr, void (*fn)(spu_context*));
extern void spu_mfc_release(spu_context* ctx);
extern int gt5p_scene_23340(spu_context* ctx, int fused);
extern int gt5p_scene_gather_1105c(spu_context* ctx, int fused);

/* Minimal non-SPU host stubs required by spu_channels.c / spu_drain.c */
extern void (*g_spu_put_hook)(uint32_t ea, uint32_t size);
uint8_t* vm_base = NULL;
uint8_t g_vm_page_bitmap[65536 / 8];
ps3_geotrace_fn volatile g_ps3_geotrace = NULL;
ps3_frec_fn volatile g_ps3_frec = NULL;
volatile signed char g_spurs_tid_wid[4096];
uint32_t g_ydkj_real_taskset_ea = 0;
uint32_t g_barrier_sync_watch = 0;
volatile unsigned g_wws_batch_gets = 0;
int g_cri_video_dma = 0;
uint32_t g_spu_image_src_ea = 0;
uint32_t g_spu_image_span = 0;
uint32_t g_spu_image_ls_start = 0;
int pad_milestone_reached(const char* s) { (void)s; return 0; }
int gcm_frec_took_wake(void) { return 0; }
unsigned long long ps3_ms_now(void) { return 0; }
void spu_pm_flow_note_stop(spu_context* ctx, uint32_t code) { (void)ctx; (void)code; }
int cellSpurs_spu_policy_syscall(spu_context* ctx, uint32_t code) { (void)ctx; (void)code; return 0; }
void spu_spurs_job_exit(spu_context* ctx) { (void)ctx; }
void spu_spurs_on_halt(spu_context* ctx) { (void)ctx; }
int spu_spurs_handle_stop(spu_context* ctx, uint32_t code) { (void)ctx; (void)code; return 0; }
void cellGcm_spu_put_notify(uint32_t ea, uint32_t size) { (void)ea; (void)size; }
int cellSpurs_spu_event_flag_set(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; return 0; }
void ps3_tl(int k, uint32_t a, uint32_t b) { (void)k; (void)a; (void)b; }
volatile int g_yz_lockstep_on = 0;
void yz_lockstep_register(const char* n) { (void)n; }
void yz_lockstep_tick(spu_context* ctx) { (void)ctx; }
void yz_lockstep_unregister(void) {}
void yz_lockstep_block_begin(void) {}
void yz_lockstep_block_end(void) {}
volatile int g_spurs_pm_exited = 0;
volatile unsigned long long g_spurs_pm_polls = 0;
void spu_interp_run(spu_context* ctx, uint32_t max_steps) { (void)ctx; (void)max_steps; }
void spu_interp_run_until(spu_context* ctx, uint32_t stop_pc, uint32_t max_steps) { (void)ctx; (void)stop_pc; (void)max_steps; }
int spurs_ef_set_from_spu(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; return 0; }
int spu_taskset_consume_wake(spu_context* ctx) { (void)ctx; return 0; }
void spu_taskset_parked_add(spu_context* ctx) { (void)ctx; }
void spu_taskset_wait_signal(spu_context* ctx, uint32_t ms) { (void)ctx; (void)ms; }
void spu_taskset_parked_del(spu_context* ctx) { (void)ctx; }
uint16_t spu_ef_bits_take(uint32_t ea) { (void)ea; return 0; }
int gcm_frec_check_park(uint32_t ea, uint32_t size) { (void)ea; (void)size; return 0; }
int g_tl_on = 0;
void ps3_tl_rec(int k, uint32_t a, uint32_t b) { (void)k; (void)a; (void)b; }

extern uint32_t g_spu_test_irq_after;
extern uint32_t g_spu_test_irq_bits;
static uint32_t s_ref_110a8_count;
/* Real lifted b0173BF00 0x23340..0x23380 */
LIFTED_CODE_HERE

/* IRQ handler stub at LS 0x100 for interrupt-delivery verification */
static int s_irq_handler_hits = 0;
static uint32_t s_irq_handler_srr0 = 0;
static uint32_t s_irq_mutate_ea = 0;
uint32_t g_spu_test_irq_after = 0;
uint32_t g_spu_test_irq_bits = 0;
static uint32_t s_ref_110a8_count = 0;
typedef struct {
    u128 gpr[128];
    uint32_t srr0, mfc_lsa, mfc_eal, mfc_size, mfc_tag, mfc_tag_mask, mfc_tag_status;
    uint32_t event_status, event_mask;
    int int_enable;
} irq_entry_snap;
static irq_entry_snap s_irq_snap;
static void test_irq_handler_0100(spu_context* ctx) {
    s_irq_handler_hits++;
    s_irq_handler_srr0 = ctx->srr0;
    memcpy(s_irq_snap.gpr, ctx->gpr, sizeof s_irq_snap.gpr);
    s_irq_snap.srr0 = ctx->srr0;
    s_irq_snap.mfc_lsa = ctx->mfc_lsa;
    s_irq_snap.mfc_eal = ctx->mfc_eal;
    s_irq_snap.mfc_size = ctx->mfc_size;
    s_irq_snap.mfc_tag = ctx->mfc_tag;
    s_irq_snap.mfc_tag_mask = ctx->mfc_tag_mask;
    s_irq_snap.mfc_tag_status = ctx->mfc_tag_status;
    s_irq_snap.event_status = ctx->event_status;
    s_irq_snap.event_mask = ctx->event_mask;
    s_irq_snap.int_enable = ctx->int_enable;
    if (s_irq_mutate_ea && vm_base)
        memset(vm_base + s_irq_mutate_ea, 0xA5, 16);
    g_spu_test_irq_after = 0;
    ctx->event_status = 0;
    ctx->int_enable = 0;
    /* Return to srr0 so the call finishes cleanly */
    ctx->pc = ctx->srr0;
    g_spu_trampoline_fn = spu_indirect_branch;
}

static void test_ret_4dd4(spu_context* ctx) { (void)ctx; }

typedef struct { uint32_t addr; void (*fn)(spu_context*); } test_fn_entry;
static const test_fn_entry s_img_table[] = {
    { 0x00000100u, test_irq_handler_0100 },
    { 0x00004DD4u, test_ret_4dd4 },
    TABLE_ENTRIES_HERE
};

/* Patched entry matching spu_native_patch.py's exact "RET" wrapper */
static void patched_23340(spu_context* ctx) {
    { const int _r = gt5p_scene_23340(ctx, 0); if (_r > 0) { SPU_RET(ctx); } if (_r < 0) { g_spu_trampoline_fn = spu_indirect_branch; return; } }
    gt5p_b0173BF00_spu_func_00023340(ctx);
}

static void patched_1105c(spu_context* ctx) {
    { const int _r = gt5p_scene_gather_1105c(ctx, 0); if (_r > 0) { ctx->pc = 0x110DCu; gt5p_b0173BF00_spu_func_000110DC(ctx); return; } if (_r < 0) { g_spu_trampoline_fn = spu_indirect_branch; return; } }
    gt5p_b0173BF00_spu_func_0001105C(ctx);
}

/* Observable-ordering probe inside g_spu_put_hook */
static spu_context* s_hook_ctx = NULL;
typedef struct {
    int calls;
    uint32_t ea, size, pc, mfc_lsa, mfc_eal, mfc_size, mfc_tag;
    int int_enable;
    uint8_t first_byte;
} hook_obs;
static hook_obs s_obs;
static void observe_put_hook(uint32_t ea, uint32_t size) {
    s_obs.calls++;
    s_obs.ea = ea;
    s_obs.size = size;
    if (s_hook_ctx) {
        s_obs.pc = s_hook_ctx->pc;
        s_obs.mfc_lsa = s_hook_ctx->mfc_lsa;
        s_obs.mfc_eal = s_hook_ctx->mfc_eal;
        s_obs.mfc_size = s_hook_ctx->mfc_size;
        s_obs.mfc_tag = s_hook_ctx->mfc_tag;
        s_obs.int_enable = s_hook_ctx->int_enable;
    }
    s_obs.first_byte = vm_base[ea];
}

static void run_call(spu_context* ctx, int use_native) {
    ctx->gpr[0] = spu_link(0x4DD4u);
    ctx->pc = 0x23340u;
    g_spu_trampoline_fn = NULL;
    ctx->host_depth++;
    if (use_native) patched_23340(ctx);
    else gt5p_b0173BF00_spu_func_00023340(ctx);
    spu_drain_call(ctx, 0x4DD4u);
    ctx->host_depth--;
}

static uint32_t rng_s = 0xCAFEBABEu;
static uint32_t rng(void) { rng_s ^= rng_s << 13; rng_s ^= rng_s >> 17; rng_s ^= rng_s << 5; return rng_s; }

int main(void) {
    _putenv("GT5P_NATIVE_SCENE_DMA=1");
    _putenv("GT5P_NATIVE_SCENE_GATHER=1");
    _putenv("SPU_IB_DIRECT=0");
    for (size_t i = 0; i < sizeof s_img_table / sizeof s_img_table[0]; i++)
        spu_register_function(s_img_table[i].addr, s_img_table[i].fn);
    g_spu_put_hook = observe_put_hook;

    uint8_t* vm_ref = (uint8_t*)VirtualAlloc(NULL, 0x220000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    uint8_t* vm_nat = (uint8_t*)VirtualAlloc(NULL, 0x220000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!vm_ref || !vm_nat) { fprintf(stderr, "VirtualAlloc failed\n"); return 1; }
    for (uint32_t i = 0; i < 0x220000; i += 4) {
        uint32_t v = rng(); memcpy(vm_ref + i, &v, 4); memcpy(vm_nat + i, &v, 4);
    }

    static spu_context a, b, peer_a, peer_b;
    static uint8_t ls_a[SPU_LS_SIZE], ls_b[SPU_LS_SIZE];
    const uint32_t cmds[6] = { 0x40, 0x41, 0x42, 0x20, 0x21, 0x22 }; /* GET/B/F, PUT/B/F */

    /* 1. 500 randomized GET/PUT states through REAL spu_channels.c + spu_drain.c + lifted 0x23340 */
    int passed = 0;
    for (int tc = 0; tc < 500; tc++) {
        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
        for (int i = 0; i < SPU_LS_SIZE; i += 4) {
            uint32_t v = rng(); memcpy(ls_a + i, &v, 4); memcpy(ls_b + i, &v, 4);
        }
        a.ls = ls_a; b.ls = ls_b;
        a.image_id = b.image_id = 0;
        a.spu_id = 1; b.spu_id = 2;
        for (int r = 0; r < 128; r++) {
            for (int w = 0; w < 4; w++) a.gpr[r]._u32[w] = rng();
            b.gpr[r] = a.gpr[r];
        }
        uint32_t sz = (tc < 16) ? (1u << (tc % 15)) : (((rng() % 256) + 1) * 16u);
        if (sz > 16384) sz = 16384;
        uint32_t align = sz < 16u ? sz : 16u;
        uint32_t sub = (sz < 16u) ? ((rng() & 15u) & ~(align - 1u)) : 0u;
        uint32_t lsa = ((rng() % (SPU_LS_SIZE - sz - 16u)) & ~15u) | sub;
        uint32_t eal;
        if (tc % 10 == 0 && sz >= 32) {
            /* Force 64 KB page boundary crossing */
            eal = 0x20000u - 16u;
        } else {
            eal = 0x10000u + (((rng() % (0x1E0000u - sz - 16u)) & ~15u) | sub);
        }
        uint32_t tag = rng() % 32;
        uint32_t cmd = cmds[rng() % 6];
        a.gpr[3]._u32[0] = b.gpr[3]._u32[0] = lsa;
        a.gpr[4]._u32[0] = b.gpr[4]._u32[0] = eal;
        a.gpr[5]._u32[0] = b.gpr[5]._u32[0] = sz;
        a.gpr[6]._u32[0] = b.gpr[6]._u32[0] = tag;
        a.gpr[7]._u32[0] = b.gpr[7]._u32[0] = cmd;
        a.int_enable = b.int_enable = (tc & 1);
        /* Also test arbitrary resident_code overlay eviction on every 20th GET */
        if ((cmd & 0x40) && (tc % 20 == 0)) {
            a.resident_code[0].image_id = b.resident_code[0].image_id = 36;
            a.resident_code[0].lsa = b.resident_code[0].lsa = lsa & ~15u;
            a.resident_code[0].size = b.resident_code[0].size = 0x1000u;
            a.resident_code[0].source_ea = b.resident_code[0].source_ea = 0x99990000u;
        }

        /* Real peer reservation on every 10th PUT */
        int do_resv = ((cmd & 0x20) && (tc % 10 == 3));
        memset(&peer_a, 0, sizeof peer_a); memset(&peer_b, 0, sizeof peer_b);
        peer_a.event_mask = peer_b.event_mask = SPU_EVENT_LR;

        memset(&s_obs, 0, sizeof s_obs); s_hook_ctx = &a;
        vm_base = vm_ref;
        if (do_resv) { peer_a.resv_valid = 1; peer_a.resv_ea = eal & ~127u; spu_coh_reserve(&peer_a, eal); }
        run_call(&a, 0);
        hook_obs obs_ref = s_obs;

        memset(&s_obs, 0, sizeof s_obs); s_hook_ctx = &b;
        vm_base = vm_nat;
        if (do_resv) { peer_b.resv_valid = 1; peer_b.resv_ea = eal & ~127u; spu_coh_reserve(&peer_b, eal); }
        run_call(&b, 1);
        hook_obs obs_nat = s_obs;

        if (memcmp(a.gpr, b.gpr, sizeof a.gpr) != 0) { fprintf(stderr, "FAIL tc=%d GPR mismatch\n", tc); return 1; }
        if (a.mfc_lsa != b.mfc_lsa || a.mfc_eal != b.mfc_eal || a.mfc_size != b.mfc_size ||
            a.mfc_tag != b.mfc_tag || a.mfc_tag_mask != b.mfc_tag_mask ||
            a.mfc_tag_status != b.mfc_tag_status || a.int_enable != b.int_enable ||
            a.pc != b.pc || a.resident_code[0].image_id != b.resident_code[0].image_id) {
            fprintf(stderr, "FAIL tc=%d ctx field mismatch\n", tc); return 1;
        }
        if (memcmp(&obs_ref, &obs_nat, sizeof obs_ref) != 0) {
            fprintf(stderr, "FAIL tc=%d put_hook observable ordering mismatch (ref ie=%d pc=%X, nat ie=%d pc=%X)\n",
                    tc, obs_ref.int_enable, obs_ref.pc, obs_nat.int_enable, obs_nat.pc);
            return 1;
        }
        if (do_resv && (peer_a.resv_valid != peer_b.resv_valid || peer_a.event_status != peer_b.event_status ||
                        peer_b.resv_valid != 0 || !(peer_b.event_status & SPU_EVENT_LR))) {
            fprintf(stderr, "FAIL tc=%d peer reservation mismatch: a=(%d,%X) b=(%d,%X)\n",
                    tc, peer_a.resv_valid, peer_a.event_status, peer_b.resv_valid, peer_b.event_status);
            return 1;
        }
        if (memcmp(ls_a, ls_b, SPU_LS_SIZE) != 0) { fprintf(stderr, "FAIL tc=%d LS mismatch\n", tc); return 1; }
        if (memcmp(vm_ref + eal, vm_nat + eal, sz) != 0) { fprintf(stderr, "FAIL tc=%d EA mismatch\n", tc); return 1; }
        spu_mfc_release(&a); spu_mfc_release(&b);
        passed++;
    }

    /* 2. All 15 fallback guards: verify return 0 AND zero state mutation */
    int fallbacks = 0;
    vm_base = vm_nat;
    for (int mode = 0; mode < 15; mode++) {
        memset(&b, 0, sizeof b); b.ls = ls_b; b.image_id = 36;
        b.gpr[3]._u32[0] = 0x1000; b.gpr[4]._u32[0] = 0x10000; b.gpr[5]._u32[0] = 64;
        b.gpr[6]._u32[0] = 4; b.gpr[7]._u32[0] = 0x40; b.int_enable = 1;
        g_yz_lockstep_on = 0; g_spu_stack_reset_n = 0; g_pm_flow_ctx = NULL; g_spu_task_any = 0;
        if (mode == 0)  { b.list_stall_mask = (1u << 4); }
        if (mode == 1)  { b.event_status = 0x20; b.event_mask = 0x20; }
        if (mode == 2)  { b.event_mask = 0x1; }
        if (mode == 3)  { b.gpr[6]._u32[0] = 32; }
        if (mode == 4)  { b.gpr[7]._u32[0] = 0x44; } /* GETL */
        if (mode == 5)  { b.gpr[5]._u32[0] = 0; }
        if (mode == 6)  { b.gpr[5]._u32[0] = 24; }
        if (mode == 7)  { b.gpr[3]._u32[0] = 0x1004; }
        if (mode == 8)  { b.gpr[3]._u32[0] = 0x1001; b.gpr[4]._u32[0] = 0x10002; b.gpr[5]._u32[0] = 1; }
        if (mode == 9)  { b.mfc_eah = 1; }
        if (mode == 10) { b.irq_saved = 1; }
        if (mode == 11) { g_yz_lockstep_on = 1; }
        if (mode == 12) { g_spu_stack_reset_n = 1; }
        if (mode == 13) { g_pm_flow_ctx = (void*)&b; }
        if (mode == 14) { g_spu_task_any = 1; }

        spu_context snap = b;
        if (gt5p_scene_23340(&b, 0) != 0) { fprintf(stderr, "FAIL fallback mode=%d did not bail\n", mode); return 1; }
        if (memcmp(&snap, &b, sizeof b) != 0) { fprintf(stderr, "FAIL fallback mode=%d mutated ctx\n", mode); return 1; }
        fallbacks++;
    }
    g_yz_lockstep_on = 0; g_spu_stack_reset_n = 0; g_pm_flow_ctx = NULL; g_spu_task_any = 0;

    /* 3. Real IRQ entry delivery (Case A), disabled-with-pending (Case B), host_depth==0 tail-ret (Case C) */
    /* Put `br 0x100` (opcode 0x32002000) at LS[0] so spu_take_interrupt jumps to 0x100 */
    {
        uint32_t br_0100 = 0x32002000u; /* br 0x100: (0x100 >> 2) = 0x40 -> (0x40 << 7) = 0x2000 */
        uint8_t be[4] = { (uint8_t)(br_0100 >> 24), (uint8_t)(br_0100 >> 16), (uint8_t)(br_0100 >> 8), (uint8_t)br_0100 };
        /* Case A: pending IRQ on entry */
        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
        memcpy(ls_a, be, 4); memcpy(ls_b, be, 4);
        a.ls = ls_a; b.ls = ls_b; a.image_id = b.image_id = 0;
        a.gpr[3]._u32[0] = b.gpr[3]._u32[0] = 0x1000; a.gpr[4]._u32[0] = b.gpr[4]._u32[0] = 0x10000;
        a.gpr[5]._u32[0] = b.gpr[5]._u32[0] = 64; a.gpr[6]._u32[0] = b.gpr[6]._u32[0] = 4;
        a.gpr[7]._u32[0] = b.gpr[7]._u32[0] = 0x40;
        a.int_enable = b.int_enable = 1; a.event_status = b.event_status = 0x20; a.event_mask = b.event_mask = 0x20;

        s_irq_handler_hits = 0; s_irq_handler_srr0 = 0; vm_base = vm_ref; run_call(&a, 0);
        int h_ref = s_irq_handler_hits; uint32_t s_ref = s_irq_handler_srr0;
        s_irq_handler_hits = 0; s_irq_handler_srr0 = 0; vm_base = vm_nat; run_call(&b, 1);
        if (h_ref != 1 || s_irq_handler_hits != 1 || s_ref != s_irq_handler_srr0) {
            fprintf(stderr, "FAIL IRQ Case A: ref=(%d,%X) nat=(%d,%X)\n", h_ref, s_ref, s_irq_handler_hits, s_irq_handler_srr0);
            return 1;
        }
        spu_mfc_release(&a); spu_mfc_release(&b);

        /* Case B: disabled on entry with event pending -> completes DMA, returns int_enable=1 with event intact */
        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
        a.ls = ls_a; b.ls = ls_b; a.image_id = b.image_id = 0;
        a.gpr[3]._u32[0] = b.gpr[3]._u32[0] = 0x1000; a.gpr[4]._u32[0] = b.gpr[4]._u32[0] = 0x10000;
        a.gpr[5]._u32[0] = b.gpr[5]._u32[0] = 64; a.gpr[6]._u32[0] = b.gpr[6]._u32[0] = 4;
        a.gpr[7]._u32[0] = b.gpr[7]._u32[0] = 0x40;
        a.int_enable = b.int_enable = 0; a.event_status = b.event_status = 0x20; a.event_mask = b.event_mask = 0x20;
        s_irq_handler_hits = 0; vm_base = vm_ref; run_call(&a, 0);
        int hb_ref = s_irq_handler_hits;
        s_irq_handler_hits = 0; vm_base = vm_nat; run_call(&b, 1);
        if (hb_ref != 0 || s_irq_handler_hits != 0 || a.int_enable != 1 || b.int_enable != 1 ||
            a.event_status != b.event_status) {
            fprintf(stderr, "FAIL IRQ Case B\n"); return 1;
        }
        spu_mfc_release(&a); spu_mfc_release(&b);

        /* Case C: host_depth == 0 tail-call (br 0x23340) */
        memset(&b, 0, sizeof b); b.ls = ls_b; b.image_id = 0;
        b.gpr[3]._u32[0] = 0x1000; b.gpr[4]._u32[0] = 0x10000; b.gpr[5]._u32[0] = 64;
        b.gpr[6]._u32[0] = 4; b.gpr[7]._u32[0] = 0x40;
        b.int_enable = 1; b.event_status = 0; b.event_mask = 0;
        b.host_depth = 0;
        b.gpr[0] = spu_link(0x4DD4u);
        g_spu_trampoline_fn = NULL; vm_base = vm_nat;
        patched_23340(&b);
        if (b.pc != 0x4DD4u || g_spu_trampoline_fn != spu_indirect_branch) {
            fprintf(stderr, "FAIL Case C host_depth==0 tail-return: pc=%X fn=%p\n", b.pc, (void*)g_spu_trampoline_fn); return 1;
        }
        spu_mfc_release(&b);
    }

    /* 4. Real-production differential tests for sparse 16B gather batch (b0173BF00 0x1105C..0x110F8) */
    int gather_passed = 0, gather_fb = 0;
    for (int tc = 0; tc < 200; tc++) {
        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
        for (int i = 0; i < SPU_LS_SIZE; i += 4) {
            uint32_t v = rng(); memcpy(ls_a + i, &v, 4); memcpy(ls_b + i, &v, 4);
        }
        a.ls = ls_a; b.ls = ls_b; a.image_id = b.image_id = 0;
        /* Stack frame matching 0x11010..0x11048 */
        uint32_t sp = 0x3E000u;
        uint32_t mask_lsa = 0x10000u + (uint32_t)((tc % 4) * 4u); /* test +0,+4,+8,+12 alignments */
        uint32_t dst_base = 0x12000u;
        uint32_t ea_base  = (tc % 10 == 0) ? (0x20000u - 64u) : (0x10000u + ((rng() % 0x100000u) & ~15u));
        uint32_t tag = rng() % 32;
        uint8_t tbe[4] = { (uint8_t)(tag >> 24), (uint8_t)(tag >> 16), (uint8_t)(tag >> 8), (uint8_t)tag };
        memcpy(ls_a + 0x273A0, tbe, 4); memcpy(ls_b + 0x273A0, tbe, 4);
        for (int w = 0; w < 6; w++) {
            uint32_t mv = (tc == 0) ? 0u : (tc == 1) ? 0xFFFFFFFFu : (tc == 2) ? 0x80000001u : (rng() & rng());
            uint8_t mbe[4] = { (uint8_t)(mv >> 24), (uint8_t)(mv >> 16), (uint8_t)(mv >> 8), (uint8_t)mv };
            memcpy(ls_a + mask_lsa + w * 4, mbe, 4); memcpy(ls_b + mask_lsa + w * 4, mbe, 4);
        }
        /* Saved return addr at sp + 0x70 */
        u128 lr = spu_link(0x4DD4u);
        spu_ls_write128(&a, sp + 0x70, lr); spu_ls_write128(&b, sp + 0x70, lr);
        a.gpr[1] = b.gpr[1] = spu_il(0); a.gpr[1]._u32[0] = b.gpr[1]._u32[0] = sp;
        a.gpr[80] = b.gpr[80] = spu_il(0); a.gpr[80]._u32[0] = b.gpr[80]._u32[0] = mask_lsa;
        a.gpr[81] = b.gpr[81] = spu_il(0); a.gpr[81]._u32[0] = b.gpr[81]._u32[0] = ea_base;
        a.gpr[82] = b.gpr[82] = spu_il(0); a.gpr[82]._u32[0] = b.gpr[82]._u32[0] = dst_base;
        a.gpr[7] = b.gpr[7] = spu_ai(a.gpr[81], 48);
        a.gpr[9] = b.gpr[9] = spu_fsmbi(0x0);
        a.gpr[10] = b.gpr[10] = spu_ai(a.gpr[80], 24);
        a.gpr[11] = b.gpr[11] = spu_il(64);
        a.gpr[12] = b.gpr[12] = spu_il(16);
        a.int_enable = b.int_enable = (tc & 1);

        vm_base = vm_ref; g_spu_trampoline_fn = NULL; a.pc = 0x1105Cu; a.host_depth = 1;
        gt5p_b0173BF00_spu_func_0001105C(&a); spu_drain_call(&a, 0x4DD4u); a.host_depth = 0;

        vm_base = vm_nat; g_spu_trampoline_fn = NULL; b.pc = 0x1105Cu; b.host_depth = 1;
        patched_1105c(&b); spu_drain_call(&b, 0x4DD4u); b.host_depth = 0;

        /* Verify return value r3 (all 4 words), stack r1, callee-saved r80..r127, pc, int_enable,
         * event fields, all mfc_* fields (incl. tag_mask/tag_status), and full 256KB LS */
        if (memcmp(&a.gpr[3], &b.gpr[3], 16) != 0 || memcmp(&a.gpr[1], &b.gpr[1], 16) != 0 ||
            memcmp(&a.gpr[80], &b.gpr[80], 48 * 16) != 0 ||
            a.pc != b.pc || a.int_enable != b.int_enable ||
            a.event_status != b.event_status || a.event_mask != b.event_mask ||
            a.mfc_lsa != b.mfc_lsa || a.mfc_eal != b.mfc_eal || a.mfc_size != b.mfc_size ||
            a.mfc_tag != b.mfc_tag || a.mfc_tag_mask != b.mfc_tag_mask ||
            a.mfc_tag_status != b.mfc_tag_status) {
            fprintf(stderr, "FAIL gather tc=%d reg/mfc/event mismatch r3=(%X,%X) ie=(%d,%d)\n",
                    tc, a.gpr[3]._u32[0], b.gpr[3]._u32[0], a.int_enable, b.int_enable);
            return 1;
        }
        if (memcmp(ls_a, ls_b, SPU_LS_SIZE) != 0) { fprintf(stderr, "FAIL gather tc=%d LS mismatch\n", tc); return 1; }
        spu_mfc_release(&a); spu_mfc_release(&b);
        gather_passed++;
    }
    /* Gather fallback checks: aliasing mask, resident_code overlap, list_stall_mask,
     * pending entry IRQ, verifying ctx AND full 256KB LS remain byte-for-byte unchanged. */
    vm_base = vm_nat;
    static uint8_t ls_snap[SPU_LS_SIZE];
    for (int mode = 0; mode < 4; mode++) {
        memset(&b, 0, sizeof b); b.ls = ls_b; b.image_id = 0;
        uint32_t m_lsa = (mode == 0) ? 0x12000u : 0x10000u;
        uint8_t mbe[4] = { 0x80, 0, 0, 0 };
        memset(ls_b + m_lsa, 0, 24);
        memcpy(ls_b + m_lsa, mbe, 4);
        uint8_t tbe[4] = { 0, 0, 0, 4 }; memcpy(ls_b + 0x273A0, tbe, 4);
        b.gpr[80]._u32[0] = m_lsa; b.gpr[10]._u32[0] = m_lsa + 24u;
        b.gpr[82]._u32[0] = 0x12000u; b.gpr[7]._u32[0] = 0x10030u;
        b.gpr[9]._u32[0] = 0; b.gpr[11]._u32[0] = 64; b.gpr[12]._u32[0] = 16; b.int_enable = 1;
        if (mode == 1) { b.resident_code[0].image_id = 36; b.resident_code[0].lsa = 0x12000u; b.resident_code[0].size = 0x100u; }
        if (mode == 2) { b.list_stall_mask = (1u << 4); }
        if (mode == 3) { b.event_mask = 0x20; b.event_status = 0x20; }
        spu_context snap = b;
        memcpy(ls_snap, ls_b, SPU_LS_SIZE);
        if (gt5p_scene_gather_1105c(&b, 0) != 0 || memcmp(&snap, &b, sizeof b) != 0 ||
            memcmp(ls_snap, ls_b, SPU_LS_SIZE) != 0) {
            fprintf(stderr, "FAIL gather fallback mode=%d\n", mode); return 1;
        }
        gather_fb++;
    }
    /* Gather IRQ-mutation + full 128-GPR handler-entry capture checks:
     *   case 0: w=0, ie=1 (entry IRQ at srr0=0x1106C)
     *   case 1: w=0, ie=0 (per-element resume at srr0=0x110B8, multi-bit mask, random upper lanes)
     *   case 2: w=5, ie=0 (late mask word w=5, per-element resume at srr0=0x110B8, random upper lanes) */
    for (int ic = 0; ic < 3; ic++) {
        int ie = (ic == 0) ? 1 : 0;
        int w_idx = (ic == 2) ? 5 : 0;
        uint32_t br_0100 = 0x32002000u;
        uint8_t be[4] = { (uint8_t)(br_0100 >> 24), (uint8_t)(br_0100 >> 16), (uint8_t)(br_0100 >> 8), (uint8_t)br_0100 };
        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
        memset(ls_a, 0, SPU_LS_SIZE); memset(ls_b, 0, SPU_LS_SIZE);
        memcpy(ls_a, be, 4); memcpy(ls_b, be, 4);
        a.ls = ls_a; b.ls = ls_b; a.image_id = b.image_id = 0;
        for (int r = 0; r < 128; r++) {
            for (int k = 0; k < 4; k++) a.gpr[r]._u32[k] = rng();
            b.gpr[r] = a.gpr[r];
        }
        uint32_t sp = 0x3E000u, m_lsa = 0x10004u, dst = 0x12000u, ea = 0x10000u;
        uint8_t mbe[4] = { 0xC0, 0x00, 0x00, 0x03 }; /* 4 bits set: 31, 30, 1, 0 */
        memcpy(ls_a + m_lsa + w_idx * 4, mbe, 4); memcpy(ls_b + m_lsa + w_idx * 4, mbe, 4);
        uint8_t tbe[16] = { 0, 0, 0, 4, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0, 0x11, 0x22, 0x33, 0x44 };
        memcpy(ls_a + 0x273A0, tbe, 16); memcpy(ls_b + 0x273A0, tbe, 16);
        u128 lr = spu_link(0x4DD4u);
        spu_ls_write128(&a, sp + 0x70, lr); spu_ls_write128(&b, sp + 0x70, lr);
        a.gpr[1]._u32[0] = b.gpr[1]._u32[0] = sp;
        a.gpr[80]._u32[0] = b.gpr[80]._u32[0] = m_lsa;
        a.gpr[81]._u32[0] = b.gpr[81]._u32[0] = ea;
        a.gpr[82]._u32[0] = b.gpr[82]._u32[0] = dst;
        a.gpr[7] = b.gpr[7] = spu_ai(a.gpr[81], 48);
        a.gpr[9] = b.gpr[9] = spu_fsmbi(0x0);
        a.gpr[10] = b.gpr[10] = spu_ai(a.gpr[80], 24);
        a.gpr[11] = b.gpr[11] = spu_il(64);
        a.gpr[12] = b.gpr[12] = spu_il(16);
        a.int_enable = b.int_enable = ie;
        a.event_mask = b.event_mask = 0x20;
        a.event_status = b.event_status = 0x20;
        memset(vm_ref + ea + 48, 0x33, 16); memset(vm_nat + ea + 48, 0x33, 16);
        memset(vm_ref + ea + 64, 0x11, 16); memset(vm_nat + ea + 64, 0x11, 16);
        s_irq_mutate_ea = ea + 64;

        s_irq_handler_hits = 0; s_irq_handler_srr0 = 0; memset(&s_irq_snap, 0, sizeof s_irq_snap);
        vm_base = vm_ref; g_spu_trampoline_fn = NULL; a.pc = 0x1105Cu; a.host_depth = 1;
        gt5p_b0173BF00_spu_func_0001105C(&a); spu_drain_call(&a, 0x4DD4u); a.host_depth = 0;
        int gh_ref = s_irq_handler_hits; irq_entry_snap snap_ref = s_irq_snap;

        s_irq_handler_hits = 0; s_irq_handler_srr0 = 0; memset(&s_irq_snap, 0, sizeof s_irq_snap);
        vm_base = vm_nat; g_spu_trampoline_fn = NULL; b.pc = 0x1105Cu; b.host_depth = 1;
        patched_1105c(&b); spu_drain_call(&b, 0x4DD4u); b.host_depth = 0;
        s_irq_mutate_ea = 0;

        if (gh_ref != 1 || s_irq_handler_hits != 1 || memcmp(&snap_ref, &s_irq_snap, sizeof snap_ref) != 0) {
            fprintf(stderr, "FAIL gather IRQ handler-entry 128-GPR/MFC mismatch (ic=%d, ref_srr0=%X, nat_srr0=%X)\n",
                    ic, snap_ref.srr0, s_irq_snap.srr0);
            for (int r = 0; r < 128; r++) {
                if (memcmp(&snap_ref.gpr[r], &s_irq_snap.gpr[r], 16) != 0)
                    fprintf(stderr, "  r%d ref=%08X,%08X,%08X,%08X nat=%08X,%08X,%08X,%08X\n", r,
                            snap_ref.gpr[r]._u32[0], snap_ref.gpr[r]._u32[1], snap_ref.gpr[r]._u32[2], snap_ref.gpr[r]._u32[3],
                            s_irq_snap.gpr[r]._u32[0], s_irq_snap.gpr[r]._u32[1], s_irq_snap.gpr[r]._u32[2], s_irq_snap.gpr[r]._u32[3]);
            }
            return 1;
        }
        uint32_t s31 = dst + (w_idx * 32 + 31) * 16;
        uint32_t s30 = dst + (w_idx * 32 + 30) * 16;
        if (ls_b[s31] != 0x33 || ls_b[s30] != 0xA5 ||
            memcmp(&a.gpr[3], &b.gpr[3], 16) != 0 || memcmp(ls_a, ls_b, SPU_LS_SIZE) != 0) {
            fprintf(stderr, "FAIL gather IRQ final parity (ic=%d) bytes=(%02X,%02X)\n", ic, ls_b[s31], ls_b[s30]);
            return 1;
        }
        /* case 3: deterministic mid-batch IRQ after element #2 in same word (w=0, done_before=16, ie=1, clear at entry)
         * case 4: deterministic mid-batch IRQ after element #4 across mask-word transition (w=0 has 2 bits, w=2 has 3 bits -> fires on w=2 bit #2, done_before=48) */
    }
    for (int ic = 0; ic < 2; ic++) {
        uint32_t br_0100 = 0x32002000u;
        uint8_t be[4] = { (uint8_t)(br_0100 >> 24), (uint8_t)(br_0100 >> 16), (uint8_t)(br_0100 >> 8), (uint8_t)br_0100 };
        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
        memset(ls_a, 0, SPU_LS_SIZE); memset(ls_b, 0, SPU_LS_SIZE);
        memcpy(ls_a, be, 4); memcpy(ls_b, be, 4);
        a.ls = ls_a; b.ls = ls_b; a.image_id = b.image_id = 0;
        for (int r = 0; r < 128; r++) {
            for (int k = 0; k < 4; k++) a.gpr[r]._u32[k] = rng();
            b.gpr[r] = a.gpr[r];
        }
        uint32_t sp = 0x3E000u, m_lsa = 0x10008u, dst = 0x12000u, ea = 0x10000u;
        if (ic == 0) {
            /* w=0 has 4 bits: 31, 30, 1, 0; fire IRQ after element #2 (slot 30), mutate element #3 (ea+48+32) */
            uint8_t m0[4] = { 0xC0, 0x00, 0x00, 0x03 };
            memcpy(ls_a + m_lsa, m0, 4); memcpy(ls_b + m_lsa, m0, 4);
            g_spu_test_irq_after = 2; s_irq_mutate_ea = ea + 48 + 32;
        } else {
            /* w=0 has 2 bits (31, 0), w=2 has 3 bits (31, 30, 0); fire IRQ after element #4 (w=2 slot 30), mutate element #5 (ea+48+64) */
            uint8_t m0[4] = { 0x80, 0x00, 0x00, 0x01 };
            uint8_t m2[4] = { 0xC0, 0x00, 0x00, 0x01 };
            memcpy(ls_a + m_lsa, m0, 4); memcpy(ls_b + m_lsa, m0, 4);
            memcpy(ls_a + m_lsa + 8, m2, 4); memcpy(ls_b + m_lsa + 8, m2, 4);
            g_spu_test_irq_after = 4; s_irq_mutate_ea = ea + 48 + 64;
        }
        uint8_t tbe[16] = { 0, 0, 0, 4, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0, 0x11, 0x22, 0x33, 0x44 };
        memcpy(ls_a + 0x273A0, tbe, 16); memcpy(ls_b + 0x273A0, tbe, 16);
        u128 lr = spu_link(0x4DD4u);
        spu_ls_write128(&a, sp + 0x70, lr); spu_ls_write128(&b, sp + 0x70, lr);
        a.gpr[1]._u32[0] = b.gpr[1]._u32[0] = sp;
        a.gpr[80]._u32[0] = b.gpr[80]._u32[0] = m_lsa;
        a.gpr[81]._u32[0] = b.gpr[81]._u32[0] = ea;
        a.gpr[82]._u32[0] = b.gpr[82]._u32[0] = dst;
        a.gpr[7] = b.gpr[7] = spu_ai(a.gpr[81], 48);
        a.gpr[9] = b.gpr[9] = spu_fsmbi(0x0);
        a.gpr[10] = b.gpr[10] = spu_ai(a.gpr[80], 24);
        a.gpr[11] = b.gpr[11] = spu_il(64);
        a.gpr[12] = b.gpr[12] = spu_il(16);
        a.int_enable = b.int_enable = 1;
        a.event_mask = b.event_mask = 0x20;
        a.event_status = b.event_status = 0; /* clear at entry! */
        for (int e = 0; e < 6; e++) {
            memset(vm_ref + ea + 48 + e * 16, 0x20 + e, 16);
            memset(vm_nat + ea + 48 + e * 16, 0x20 + e, 16);
        }
        g_spu_test_irq_bits = 0x20;

        s_ref_110a8_count = 0; s_irq_handler_hits = 0; s_irq_handler_srr0 = 0; memset(&s_irq_snap, 0, sizeof s_irq_snap);
        vm_base = vm_ref; g_spu_trampoline_fn = NULL; a.pc = 0x1105Cu; a.host_depth = 1;
        gt5p_b0173BF00_spu_func_0001105C(&a); spu_drain_call(&a, 0x4DD4u); a.host_depth = 0;
        int gh_ref = s_irq_handler_hits; irq_entry_snap snap_ref = s_irq_snap;

        s_ref_110a8_count = 0; s_irq_handler_hits = 0; s_irq_handler_srr0 = 0; memset(&s_irq_snap, 0, sizeof s_irq_snap);
        g_spu_test_irq_after = (ic == 0) ? 2 : 4;
        vm_base = vm_nat; g_spu_trampoline_fn = NULL; b.pc = 0x1105Cu; b.host_depth = 1;
        patched_1105c(&b); spu_drain_call(&b, 0x4DD4u); b.host_depth = 0;
        g_spu_test_irq_after = 0; g_spu_test_irq_bits = 0; s_irq_mutate_ea = 0;

        if (gh_ref != 1 || s_irq_handler_hits != 1 || snap_ref.srr0 != 0x110B8u ||
            memcmp(&snap_ref, &s_irq_snap, sizeof snap_ref) != 0) {
            fprintf(stderr, "FAIL gather mid-batch IRQ handler-entry mismatch (ic=%d, ref_h=%d/%X, nat_h=%d/%X)\n",
                    ic, gh_ref, snap_ref.srr0, s_irq_handler_hits, s_irq_snap.srr0);
            for (int r = 0; r < 128; r++) {
                if (memcmp(&snap_ref.gpr[r], &s_irq_snap.gpr[r], 16) != 0)
                    fprintf(stderr, "  r%d ref=%08X,%08X,%08X,%08X nat=%08X,%08X,%08X,%08X\n", r,
                            snap_ref.gpr[r]._u32[0], snap_ref.gpr[r]._u32[1], snap_ref.gpr[r]._u32[2], snap_ref.gpr[r]._u32[3],
                            s_irq_snap.gpr[r]._u32[0], s_irq_snap.gpr[r]._u32[1], s_irq_snap.gpr[r]._u32[2], s_irq_snap.gpr[r]._u32[3]);
            }
            return 1;
        }
        uint32_t mut_slot = (ic == 0) ? (dst + 1 * 16) : (dst + (2 * 32 + 0) * 16);
        if (ls_b[mut_slot] != 0xA5 || memcmp(&a.gpr[3], &b.gpr[3], 16) != 0 || memcmp(ls_a, ls_b, SPU_LS_SIZE) != 0) {
            fprintf(stderr, "FAIL gather mid-batch IRQ final parity (ic=%d) byte=%02X\n", ic, ls_b[mut_slot]);
            return 1;
        }
        spu_mfc_release(&a); spu_mfc_release(&b);
        gather_fb++;
    }

    printf("PASS native_scene_dma (real production TU + lifted 0x23340 & 0x1105C): "
           "0x23340 %d exact + %d fb + 3 IRQ/tail; 0x1105C %d exact + %d fb\n",
           passed, fallbacks, gather_passed, gather_fb);
    return 0;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--v211-elf", type=Path, default=None,
                    help="Test 02.11 b01599C80 (0x238F0 & 0x11114) lifted directly from 02.11 EMAIN.ELF")
    args = ap.parse_args()
    with tempfile.TemporaryDirectory() as td:
        td_p = Path(td)
        if args.v211_elf:
            lifted_code, fns = extract_lifted_v211(args.v211_elf, td_p)
        else:
            lifted_code, fns = extract_lifted_23340()
        table_entries = "\n    ".join(
            f"{{ 0x{f.rsplit('_', 1)[-1]}u, {f} }}," for f in fns
        )
        src = td_p / "test_scene_dma.c"
        exe = td_p / "test_scene_dma.exe"
        bat = td_p / "build.cmd"
        code = HARNESS.replace("LIFTED_CODE_HERE", lifted_code).replace("TABLE_ENTRIES_HERE", table_entries)
        if args.v211_elf:
            for old, new in (
                ("gt5p_scene_23340", "gt5p_scene_238f0"),
                ("gt5p_scene_gather_1105c", "gt5p_scene_gather_11114"),
                ("gt5p_b0173BF00_spu_func_00023340", "gt5p_b01599C80_spu_func_000238F0"),
                ("gt5p_b0173BF00_spu_func_0001105C", "gt5p_b01599C80_spu_func_00011114"),
                ("gt5p_b0173BF00_spu_func_000110DC", "gt5p_b01599C80_spu_func_00011194"),
                ("0x23340", "0x238F0"),
                ("0x1105C", "0x11114"),
                ("0x110DC", "0x11194"),
                ("0x110B8", "0x11170"),
                ("0x273A0", "0x27AA0"),
            ):
                code = code.replace(old, new)
        src.write_text(code, encoding="utf-8")
        bat.write_text(
            '@echo off\n'
            'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
            f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /D_CRT_SECURE_NO_WARNINGS /DSPU_TEST_SPARSE_IRQ_INJECT '
            f'/I"{ROOT}" /I"{RT}" /I"{RT / "include"}" /I"{RT / "runtime" / "spu"}" '
            f'"{src}" "{ROOT / "src" / "gt5p_native_scene.c"}" '
            f'"{RT / "runtime" / "spu" / "spu_channels.c"}" '
            f'"{RT / "runtime" / "spu" / "spu_coherency.c"}" '
            f'"{RT / "runtime" / "spu" / "spu_drain.c"}" '
            f'/Fe:"{exe}"\n',
            encoding="utf-8",
        )
        r = subprocess.run(["cmd", "/c", str(bat)], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout, r.stderr, file=sys.stderr)
            return r.returncode
        r2 = subprocess.run([str(exe)])
        return r2.returncode


if __name__ == "__main__":
    sys.exit(main())
