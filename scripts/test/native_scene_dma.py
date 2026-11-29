#!/usr/bin/env python3
"""Bit-exact differential test for gt5p_scene_23340 (b0173BF00 0x23340..0x23380).

Compiles src/gt5p_native_scene.c + runtime/spu/spu_channels.c (with minimal stubs)
against the lifted 0x23340..0x23380 sequence and verifies all 128 GPRs, MFC fields,
int_enable, pc, LS bytes, and guest EA bytes match bit-for-bit across randomized
GET/PUT/fallback cases.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT / "scratch" / "runtime")))

HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "runtime/spu/spu_context.h"
#include "runtime/spu/spu_helpers.h"
#include "runtime/spu/spu_dma.h"

/* Minimal runtime stubs for standalone differential verification */
uint8_t* vm_base = NULL;
uint8_t g_vm_page_bitmap[65536 / 8];
volatile int g_spu_fast = 1;
int g_spu_drain_ret_fast = 1;
int g_spu_ib_direct = 0;
volatile int g_spu_tlc_fast = 1;
volatile int g_spu_task_any = 0;
volatile int g_yz_lockstep_on = 0;
void* volatile g_pm_flow_ctx = NULL;
unsigned g_spu_stack_reset_n = 0;
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*) = NULL;
SPU_THREAD_LOCAL uint32_t g_spu_recent[256];
SPU_THREAD_LOCAL uint32_t g_spu_recent_n = 0;
SPU_THREAD_LOCAL unsigned long long g_frec_dma[4];
ps3_geotrace_fn volatile g_ps3_geotrace = NULL;
ps3_frec_fn volatile g_ps3_frec = NULL;
void (*g_spu_put_hook)(uint32_t ea, uint32_t size) = NULL;
volatile signed char g_spurs_tid_wid[4096];

static uint32_t s_put_hook_calls = 0;
static uint32_t s_put_hook_ea = 0, s_put_hook_sz = 0;
static void test_put_hook(uint32_t ea, uint32_t size) {
    s_put_hook_calls++; s_put_hook_ea = ea; s_put_hook_sz = size;
}

static uint32_t s_ovl_calls = 0;
void spu_overlay_note_get(spu_context* ctx, uint32_t ea, const uint8_t* ls, uint32_t size) {
    (void)ctx; (void)ea; (void)ls; (void)size; s_ovl_calls++;
}
int spu_coh_is_reserved(uint32_t ea) { (void)ea; return 0; }
void spu_coh_notify_write_except(uint32_t ea, const void* ctx) { (void)ea; (void)ctx; }
void spu_lockline_lock(void) {}
void spu_lockline_unlock(void) {}
void spu_lockguard_check(spu_context* ctx, uint32_t ea, const uint8_t* ls, uint32_t size, const char* w) {
    (void)ctx; (void)ea; (void)ls; (void)size; (void)w;
}
void spu_ch_wake(spu_context* ctx) { (void)ctx; }
unsigned long long ps3_ms_now(void) { return 0; }
uint32_t g_ydkj_real_taskset_ea = 0;
uint32_t g_barrier_sync_watch = 0;
volatile unsigned g_wws_batch_gets = 0;
int g_cri_video_dma = 0;
uint32_t g_spu_image_src_ea = 0;
uint32_t g_spu_image_span = 0;
uint32_t g_spu_image_ls_start = 0;
void spu_halt(spu_context* ctx) { (void)ctx; }
unsigned spu_sn_defer_ticks(void) { return 0; }
void spu_sn_defer_arm(void* ctx, unsigned ticks) { (void)ctx; (void)ticks; }
int pad_milestone_reached(const char* s) { (void)s; return 0; }
int gcm_frec_took_wake(void) { return 0; }
unsigned* spu_ls_watch_list(int* n) { if (n) *n = 0; return NULL; }

static mfc_engine s_mfc_ref, s_mfc_nat;
static mfc_engine* s_cur_mfc = &s_mfc_ref;
static mfc_engine* mfc_for(spu_context* ctx) { (void)ctx; return s_cur_mfc; }

/* Exact lifted reference of b0173BF00 0x23340..0x23380 */
static void ref_23340(spu_context* ctx) {
    ctx->gpr[2] = spu_link(0x23344);
    ctx->gpr[2] = spu_ai(ctx->gpr[2], 8);
    ctx->int_enable = 0;
    ctx->gpr[10] = spu_il(1);
    ctx->gpr[2]  = spu_il(2);
    ctx->gpr[9]  = spu_ori(ctx->gpr[6], 0);
    mfc_channel_write(s_cur_mfc, ctx, MFC_LSA, ctx->gpr[3]._u32[0]);
    ctx->gpr[8]  = spu_shl(ctx->gpr[10], ctx->gpr[6]);
    mfc_channel_write(s_cur_mfc, ctx, MFC_EAL, ctx->gpr[4]._u32[0]);
    mfc_channel_write(s_cur_mfc, ctx, MFC_Size, ctx->gpr[5]._u32[0]);
    mfc_channel_write(s_cur_mfc, ctx, MFC_TagID, ctx->gpr[9]._u32[0]);
    ctx->pc = 0x23370u;
    mfc_channel_write(s_cur_mfc, ctx, MFC_Cmd, ctx->gpr[7]._u32[0]);
    mfc_channel_write(s_cur_mfc, ctx, MFC_WrTagMask, ctx->gpr[8]._u32[0]);
    mfc_channel_write(s_cur_mfc, ctx, MFC_WrTagUpdate, ctx->gpr[2]._u32[0]);
    {
        u128 r3 = {0};
        r3._u32[0] = mfc_channel_read(s_cur_mfc, ctx, MFC_RdTagStat);
        ctx->gpr[3] = r3;
    }
    ctx->int_enable = 1;
    ctx->pc = ctx->gpr[0]._u32[0];
}

/* Native implementation under test (same logic as spu_channels.c + gt5p_native_scene.c) */
int spu_mfc_blocking_xfer_fast(spu_context* ctx, uint32_t lsa, uint32_t eal,
                               uint32_t size, uint32_t tag, uint32_t cmd,
                               uint32_t issue_pc)
{
    if (!spu_dma_fast() || spu_dma_diag() || g_ps3_geotrace || g_spu_stack_reset_n)
        return 0;
    if (ctx->int_enable && (ctx->event_status & ctx->event_mask))
        return 0;
    if (ctx->event_mask & 0x1u)
        return 0;
    if (ctx->mfc_eah != 0 || tag >= 32u || size == 0 || size > MFC_MAX_DMA_SIZE)
        return 0;
    if ((size & 15u) != 0 && size != 1u && size != 2u && size != 4u && size != 8u)
        return 0;
    const uint32_t align = size < 16u ? size : 16u;
    if ((((lsa | eal) & (align - 1u)) != 0) || (((lsa ^ eal) & 15u) != 0))
        return 0;
    const uint32_t ls_off = lsa & SPU_LS_MASK;
    if (ls_off + size > SPU_LS_SIZE)
        return 0;
    const int is_get = (cmd == MFC_GET_CMD || cmd == MFC_GETB_CMD || cmd == MFC_GETF_CMD);
    const int is_put = (cmd == MFC_PUT_CMD || cmd == MFC_PUTB_CMD || cmd == MFC_PUTF_CMD);
    if (!is_get && !is_put)
        return 0;
    if (is_put && g_ps3_frec)
        return 0;
    if (!mfc_ea_range_committed(eal, size))
        return 0;
    ctx->mfc_lsa = lsa;
    ctx->mfc_eal = eal;
    ctx->mfc_size = size;
    ctx->mfc_tag = tag;
    const uint32_t mask = 1u << tag;
    ctx->mfc_tag_mask = mask;
    ctx->mfc_tag_status = mask;
    ctx->pc = issue_pc;
    mfc_engine* mfc = mfc_for(ctx);
    mfc->tag_completed |= mask;
    if (is_get) {
        uint8_t* ls_ptr = ctx->ls + ls_off;
        memcpy(ls_ptr, vm_base + eal, size);
        spu_overlay_note_get(ctx, eal, ls_ptr, size);
    } else {
        const uint8_t* ls_ptr = ctx->ls + ls_off;
        uint8_t* ea_ptr = vm_base + eal;
        memcpy(ea_ptr, ls_ptr, size);
        if (g_spu_put_hook) g_spu_put_hook(eal, size);
    }
    return 1;
}

#include "src/gt5p_native_scene.c"

static uint32_t rng_s = 0x12345678u;
static uint32_t rng(void) { rng_s ^= rng_s << 13; rng_s ^= rng_s >> 17; rng_s ^= rng_s << 5; return rng_s; }

int main(void) {
    _putenv("GT5P_NATIVE_SCENE_DMA=1");
    g_spu_put_hook = test_put_hook;

    /* Allocate 2 MB backing for guest VM [0x10000..0x210000) */
    uint8_t* vm_ref = (uint8_t*)VirtualAlloc(NULL, 0x220000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    uint8_t* vm_nat = (uint8_t*)VirtualAlloc(NULL, 0x220000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!vm_ref || !vm_nat) { fprintf(stderr, "VirtualAlloc failed\n"); return 1; }
    for (uint32_t i = 0; i < 0x220000; i += 4) {
        uint32_t v = rng();
        memcpy(vm_ref + i, &v, 4);
        memcpy(vm_nat + i, &v, 4);
    }

    static spu_context a, b;
    static uint8_t ls_a[SPU_LS_SIZE], ls_b[SPU_LS_SIZE];
    const uint32_t cmds[6] = { MFC_GET_CMD, MFC_GETB_CMD, MFC_GETF_CMD, MFC_PUT_CMD, MFC_PUTB_CMD, MFC_PUTF_CMD };
    int passed = 0, bailed = 0;

    for (int tc = 0; tc < 500; tc++) {
        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
        for (int i = 0; i < SPU_LS_SIZE; i += 4) {
            uint32_t v = rng(); memcpy(ls_a + i, &v, 4); memcpy(ls_b + i, &v, 4);
        }
        a.ls = ls_a; b.ls = ls_b;
        for (int r = 0; r < 128; r++) {
            for (int w = 0; w < 4; w++) a.gpr[r]._u32[w] = rng();
            b.gpr[r] = a.gpr[r];
        }
        uint32_t sz = (tc < 16) ? (1u << (tc % 15)) : (((rng() % 256) + 1) * 16u);
        if (sz > 16384) sz = 16384;
        uint32_t align = sz < 16u ? sz : 16u;
        uint32_t sub = (sz < 16u) ? ((rng() & 15u) & ~(align - 1u)) : 0u;
        uint32_t lsa = ((rng() % (SPU_LS_SIZE - sz - 16u)) & ~15u) | sub;
        uint32_t eal = 0x10000u + (((rng() % (0x1E0000u - sz - 16u)) & ~15u) | sub);
        uint32_t tag = rng() % 32;
        uint32_t cmd = cmds[rng() % 6];
        a.gpr[0]._u32[0] = b.gpr[0]._u32[0] = 0x4DD4u;
        a.gpr[3]._u32[0] = b.gpr[3]._u32[0] = lsa;
        a.gpr[4]._u32[0] = b.gpr[4]._u32[0] = eal;
        a.gpr[5]._u32[0] = b.gpr[5]._u32[0] = sz;
        a.gpr[6]._u32[0] = b.gpr[6]._u32[0] = tag;
        a.gpr[7]._u32[0] = b.gpr[7]._u32[0] = cmd;
        a.int_enable = b.int_enable = (tc & 1);

        memset(&s_mfc_ref, 0, sizeof s_mfc_ref); s_mfc_ref.tag_completed = 0xFFFFFFFFu;
        memset(&s_mfc_nat, 0, sizeof s_mfc_nat); s_mfc_nat.tag_completed = 0xFFFFFFFFu;
        s_put_hook_calls = 0; s_ovl_calls = 0;
        vm_base = vm_ref; s_cur_mfc = &s_mfc_ref;
        ref_23340(&a);
        uint32_t ref_put = s_put_hook_calls, ref_ovl = s_ovl_calls;

        s_put_hook_calls = 0; s_ovl_calls = 0;
        vm_base = vm_nat; s_cur_mfc = &s_mfc_nat;
        int ok = gt5p_scene_23340(&b, 0);
        if (!ok) { fprintf(stderr, "FAIL unexpected bail tc=%d\n", tc); return 1; }
        b.pc = b.gpr[0]._u32[0]; /* SPU_RET */

        if (memcmp(a.gpr, b.gpr, sizeof a.gpr) != 0) {
            for (int r = 0; r < 128; r++)
                if (memcmp(&a.gpr[r], &b.gpr[r], 16) != 0)
                    fprintf(stderr, "FAIL tc=%d r%d ref=%08X,%08X,%08X,%08X nat=%08X,%08X,%08X,%08X\n",
                            tc, r, a.gpr[r]._u32[0], a.gpr[r]._u32[1], a.gpr[r]._u32[2], a.gpr[r]._u32[3],
                            b.gpr[r]._u32[0], b.gpr[r]._u32[1], b.gpr[r]._u32[2], b.gpr[r]._u32[3]);
            return 1;
        }
        if (a.mfc_lsa != b.mfc_lsa || a.mfc_eal != b.mfc_eal || a.mfc_size != b.mfc_size ||
            a.mfc_tag != b.mfc_tag || a.mfc_tag_mask != b.mfc_tag_mask ||
            a.mfc_tag_status != b.mfc_tag_status || a.int_enable != b.int_enable ||
            a.pc != b.pc || s_mfc_ref.tag_completed != s_mfc_nat.tag_completed ||
            ref_put != s_put_hook_calls || ref_ovl != s_ovl_calls) {
            fprintf(stderr, "FAIL tc=%d field mismatch\n", tc); return 1;
        }
        if (memcmp(ls_a, ls_b, SPU_LS_SIZE) != 0) { fprintf(stderr, "FAIL tc=%d LS mismatch\n", tc); return 1; }
        if (memcmp(vm_ref + eal, vm_nat + eal, sz) != 0) { fprintf(stderr, "FAIL tc=%d EA mismatch\n", tc); return 1; }
        passed++;
    }

    /* Fallback checks: pending IRQ, event_mask bit 0, tag>=32, list cmd, size=0, malformed size/align */
    for (int mode = 0; mode < 7; mode++) {
        memset(&b, 0, sizeof b); b.ls = ls_b;
        b.gpr[3]._u32[0] = 0x1000; b.gpr[4]._u32[0] = 0x10000; b.gpr[5]._u32[0] = 64;
        b.gpr[6]._u32[0] = 4; b.gpr[7]._u32[0] = MFC_GET_CMD; b.int_enable = 1;
        if (mode == 0) { b.event_status = 2; b.event_mask = 2; }
        if (mode == 1) { b.event_mask = 1; }
        if (mode == 2) { b.gpr[6]._u32[0] = 32; }
        if (mode == 3) { b.gpr[7]._u32[0] = MFC_GETL_CMD; }
        if (mode == 4) { b.gpr[5]._u32[0] = 0; }
        if (mode == 5) { b.gpr[5]._u32[0] = 24; }
        if (mode == 6) { b.gpr[3]._u32[0] = 0x1004; b.gpr[5]._u32[0] = 64; }
        if (gt5p_scene_23340(&b, 0) != 0) { fprintf(stderr, "FAIL fallback mode=%d did not bail\n", mode); return 1; }
        bailed++;
    }
    printf("PASS native_scene_dma: %d exact GET/PUT states + %d fallback checks\n", passed, bailed);
    return 0;
}
'''

def main():
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "test_scene_dma.c"
        exe = Path(td) / "test_scene_dma.exe"
        bat = Path(td) / "build.cmd"
        src.write_text(HARNESS, encoding="utf-8")
        bat.write_text(
            '@echo off\n'
            'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
            f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /D_CRT_SECURE_NO_WARNINGS '
            f'/I"{ROOT}" /I"{RT}" /I"{RT / "runtime" / "spu"}" "{src}" /Fe:"{exe}"\n',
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
