#!/usr/bin/env python3
"""Offline unit & parity tests for the 0.6.2 GT6-inspired RSX optimizations:
  1. RSX_VC_COOLDOWN  (adaptive volatile vertex-cache cooldown & rehabilitation)
  2. RSX_FP_CB_DEDUP  (per-frame b1/vp_fpcb deduplication + copy-on-write on RT patch)
  3. RSX_SMP_COMPACT  (subset SRV table reuse + 16-entry recent-owner ring)

Extracts and compiles the ACTUAL production functions from
libs/video/rsx_d3d12_backend.c.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT.parent / "ps3recomp-tourline5")))
BACKEND = RT / "libs" / "video" / "rsx_d3d12_backend.c"
CLANG = Path(r"C:\Program Files\LLVM\bin\clang-cl.exe")


def extract_between(src: str, start_marker: str, end_marker: str) -> str:
    i = src.index(start_marker)
    j = src.index(end_marker, i)
    return src[i:j]


def build_harness(src: str) -> str:
    vc_fn = extract_between(
        src,
        "static VcEnt* vc_get(u64 key)",
        "/* The per-frame ring for one stream:",
    )
    fpcb_fn = extract_between(
        src,
        "/* RSX_FP_CB_DEDUP=1:",
        "static u32 vp_record_cb(u32 slot, int vs_idx, const D3D12DrawRecord* dr)",
    )
    smp_fn = extract_between(
        src,
        "static int srv_share_inputs_match_ex(",
        "static int srv_share_view_same(",
    )
    return rf'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define RSX_TEX_UNITS 16
#define FP_CB_CONSTS 64
#define VP_FPCB_BASE 1280u
#define VP_FPCB_STRIDE 1536u
#define VRAW_BYTES (4u << 20)
#define VPER_BYTES (4u << 20)
#define VC_N 8192u
#define SSH_RING_N 16u

typedef struct {{ u32 stamp; }} RsxWwSnapshot;
typedef struct {{ u32 S, loc, lo, hi; }} GfStream;
typedef struct {{ u32 dst, src_lo, base, region; int reused, cached; }} GfPlace;
typedef struct {{ u64 key; u32 seen, streak, gen, vmin, vmax, hib;
                 u32 cvmin, cvmax, chib, dst, src_lo, len, region, clean, vframe, cool_until; u8 used, copy, vol, miss;
                 RsxWwSnapshot watch; }} VcEnt;

typedef struct {{
    u32 raw, off, w, h, fmt, ctrl1;
    u8 set, local, depth, cube;
}} TexRec;

typedef struct {{
    u32 cb_slot, vcb_slot, fpcb_slot;
    u32 rt_off, rt_mrt[3], stencil, inv_epoch, fp_addr;
    u64 samp_key;
    u32 srv_src1;
    u8 tex_sc, tex_dz, tex_disp, tex_mip, tex_rtcube;
    u16 tex_self, dz_sel, tex_shd;
    u32 self_tgt;
    int tex_rt[RSX_TEX_UNITS];
    TexRec tex[RSX_TEX_UNITS];
}} D3D12DrawRecord;

typedef struct {{
    int valid;
    u32 owner, mask, rt_off, rt_mrt[3], sten26, has_cb;
    u32 rtm_gen; int subvp_n; const void* scr; const void* dep;
    u8 tex_sc, tex_dz, tex_disp, tex_mip, tex_rtcube;
    u16 tex_self, dz_sel, tex_shd;
    u32 self_tgt;
    int tex_rt[RSX_TEX_UNITS];
    u8 tsm; float ts[4][4];
    TexRec tex[RSX_TEX_UNITS];
}} MaterialViews;

typedef struct {{
    u64 epoch;
    u32 invalidation;
    MaterialViews views;
}} MaterialSlot;

typedef struct {{
    int parity;
    u32 fpcb_count;
    struct {{ int n; u32 disp; }} mv;
}} FrameSet;

static FrameSet s_frs[2];
static FrameSet* FR = &s_frs[0];
static u32 s_draw_cap = 256;

static struct {{
    void* vp_fpcb_mapped;
}} s_d3d;

/* --- VC mocks --- */
static VcEnt s_vc_buf[VC_N];
static VcEnt* s_vc = s_vc_buf;
static u32 s_vc_count = 0;
static u8 s_vper_mirror_buf[VPER_BYTES];
static u8* s_vper_mirror = s_vper_mirror_buf;
static u8 s_vraw_mapped_buf[VRAW_BYTES * 3u];
static u8* s_vraw_mapped = s_vraw_mapped_buf;
static u8 s_guest_mem[65536];
static u32 s_vper_off = 0, s_vc_frame = 1, s_vper_resume = 0, s_vper_gen = 1, s_vc_max = 1u << 20;
static u32 s_vper_dirty_lo = ~0u, s_vper_dirty_hi = 0, s_gf_region = 0;
static u64 s_vs_vchit, s_vs_vccopy, s_vs_vccopyb, s_vs_vcmiss, s_vs_vcflush, s_vs_vchitb, s_vs_vcfree;
static int g_ps3_w4_pub_shadow_open = 0;
static struct {{ void (*on_vtx_cache_hit)(u32, u32, u32); }} g_ps3_w4_pub_shadow;

static int vc_watch_mode(void) {{ return 0; }}
static int vc_watch_reuse(VcEnt* e, u32 loc, int strict) {{ (void)e; (void)loc; (void)strict; return 0; }}
static void vraw_watch_begin(u32 loc, u32 lo, u32 len, RsxWwSnapshot* s) {{ (void)loc; (void)lo; (void)len; s->stamp = 0; }}
static int vraw_cmp(const u8* m, u32 loc, u32 so, u32 n) {{ (void)loc; return memcmp(m, s_guest_mem + so, n) != 0; }}
static int vraw_copy(u8* m, u32 loc, u32 so, u32 n) {{ (void)loc; memcpy(m, s_guest_mem + so, n); return 1; }}

/* --- SMP mocks --- */
static MaterialViews s_ssh;
static MaterialViews s_ssh_ring[SSH_RING_N];
static u32 s_ssh_ring_n, s_ssh_ring_pos;
static u64 s_ssh_subset_hits;
static u32 s_rtm_gen = 1;
static int s_subvp_n = 0;
static const void* s_screen_copy = NULL;
static const void* s_depth_copy = NULL;
static u64 s_material_epoch = 1;
static int material_static_views(const MaterialViews* v) {{ (void)v; return 1; }}

{vc_fn}

{fpcb_fn}

{smp_fn}

static int test_vc_cooldown(void)
{{
    _putenv("RSX_VC_COOLDOWN=1");
    GfStream st = {{ 16u, 0u, 0u, 16u }};
    GfPlace pl;
    memset(s_guest_mem, 0x11, 1024);

    /* Frame 10: streak=0 -> ring */
    s_vc_frame = 10;
    if (vc_place(&st, 0, 15, &pl) != 0) return 10;
    /* Frame 11: streak=1 -> cached */
    s_vc_frame = 11;
    if (vc_place(&st, 0, 15, &pl) != 1 || s_vs_vccopy != 1) return 11;
    /* Frame 12: mutate guest bytes -> miss #1 -> cooldown 4 frames (until frame 16), NO re-copy! */
    s_vc_frame = 12;
    s_guest_mem[0] = 0x22;
    if (vc_place(&st, 0, 15, &pl) != 0) return 12;
    if (s_vs_vccopy != 1) return 13; /* must NOT re-copy immediately */
    /* Frames 13..15: in cooldown -> must return 0 without copying */
    for (u32 f = 13; f <= 15; f++) {{
        s_vc_frame = f;
        s_guest_mem[0] = (u8)f;
        if (vc_place(&st, 0, 15, &pl) != 0) return 14;
        if (s_vs_vccopy != 1) return 15;
    }}
    /* Frame 16: cooldown expired -> re-admitted and cached */
    s_vc_frame = 16;
    if (vc_place(&st, 0, 15, &pl) != 1 || s_vs_vccopy != 2) return 16;
    /* Frames 17..25 (9 clean frames): hits and rehabilitates miss -> 0 */
    for (u32 f = 17; f <= 25; f++) {{
        s_vc_frame = f;
        if (vc_place(&st, 0, 15, &pl) != 1) return 17;
    }}
    VcEnt* e = vc_get(((u64)st.loc << 63) ^ ((u64)st.S << 40) ^ st.lo);
    if (!e || e->miss != 0) return 18;
    /* Frame 26: mutate again -> miss=1 -> cooldown 4 (until 30, not 34) because rehabilitated */
    s_vc_frame = 26;
    s_guest_mem[0] = 0x99;
    if (vc_place(&st, 0, 15, &pl) != 0) return 19;
    if (e->cool_until != 30u) return 20;
    printf("PASS vc_cooldown (copies=%llu hits=%llu misses=%llu)\n",
           (unsigned long long)s_vs_vccopy, (unsigned long long)s_vs_vchit, (unsigned long long)s_vs_vcmiss);
    return 0;
}}

static int test_fpcb_dedup(void)
{{
    _putenv("RSX_FP_CB_DEDUP=1");
    u8* mapped = (u8*)calloc((size_t)s_draw_cap * 2u, VP_FPCB_STRIDE);
    s_d3d.vp_fpcb_mapped = mapped;
    FR = &s_frs[0]; FR->parity = 0; FR->fpcb_count = 0;

    float ts0[20] = {{1,1,0,0, 1,1,0,0}};
    float fog0[4] = {{0.1f, 0.2f, 1.0f, 0.0f}};
    float exp0[16] = {{15.0f}};
    float hi0[24] = {{1.0f}};
    float mvt0[16] = {{0}};
    float fpk0[FP_CB_CONSTS * 4]; memset(fpk0, 0, sizeof fpk0);
    fpk0[0] = 0.5f; fpk0[1] = 0.25f; fpk0[2] = 0.75f; fpk0[3] = 1.0f;

    u32 s0 = fpcb_dedup_commit(0, ts0, fog0, exp0, hi0, mvt0, 1, fpk0, 2);
    u32 s1 = fpcb_dedup_commit(1, ts0, fog0, exp0, hi0, mvt0, 1, fpk0, 2);
    if (s0 != 0 || s1 != 0 || FR->fpcb_count != 1) return 30;

    /* Different constant -> new slot 1 */
    float fpk1[FP_CB_CONSTS * 4]; memcpy(fpk1, fpk0, sizeof fpk1);
    fpk1[4] = 9.0f;
    u32 s2 = fpcb_dedup_commit(2, ts0, fog0, exp0, hi0, mvt0, 1, fpk1, 2);
    if (s2 != 1 || FR->fpcb_count != 2) return 31;

    /* Copy-on-write when draw 1 patches ts[0..3] on shared slot 0 */
    D3D12DrawRecord dr1; memset(&dr1, 0, sizeof dr1);
    dr1.cb_slot = 1; dr1.fpcb_slot = s1;
    float* p = fpcb_writable_ts(&dr1);
    p[0] = 0.5f; p[1] = 0.5f;
    if (dr1.fpcb_slot != 2 || FR->fpcb_count != 3) return 32;
    /* Original slot 0 must still have ts0[0] == 1.0f, while slot 2 has 0.5f and fpk0[0] == 0.5f */
    float* orig = (float*)(mapped + 0 * VP_FPCB_STRIDE);
    float* cow  = (float*)(mapped + 2 * VP_FPCB_STRIDE);
    if (orig[0] != 1.0f || cow[0] != 0.5f || cow[20] != 0.5f) return 33;
    /* Second write on dr1 must NOT clone again */
    float* p2 = fpcb_writable_ts(&dr1);
    if (p2 != p || dr1.fpcb_slot != 2 || FR->fpcb_count != 3) return 34;

    free(mapped);
    printf("PASS fpcb_dedup (hits=%llu misses=%llu cow=%llu)\n",
           (unsigned long long)s_fpcb_dedup[0].hits,
           (unsigned long long)s_fpcb_dedup[0].misses,
           (unsigned long long)s_fpcb_dedup[0].cow);
    return 0;
}}

static int test_smp_compact(void)
{{
    FR = &s_frs[0]; FR->parity = 0; FR->mv.n = 0;
    s_ssh_ring_n = 0; s_ssh_ring_pos = 0; s_ssh_subset_hits = 0;

    /* Owner A (draw 0): uses units 0..3 (mask=0xF) */
    MaterialViews a; memset(&a, 0, sizeof a);
    a.valid = 1; a.owner = 0; a.mask = 0xFu; a.rt_off = 0x1000; a.has_cb = 1;
    a.rtm_gen = s_rtm_gen;
    a.tex_sc = 0x05; a.tex_self = 0x0C; a.tex_shd = 0x08;
    for (int u = 0; u < RSX_TEX_UNITS; u++) a.tex_rt[u] = (u < 4) ? (10 + u) : -1;
    for (int u = 0; u < 4; u++) {{ a.tex[u].set = 1; a.tex[u].raw = 0xA000u + (u32)u; }}

    /* Owner B (draw 1): uses unit 0 only (mask=0x1) with different tex0 */
    MaterialViews b = a;
    b.owner = 1; b.mask = 0x1u; b.tex[0].raw = 0xB000u;

    s_ssh_ring[0] = a; s_ssh_ring[1] = b; s_ssh_ring_n = 2; s_ssh_ring_pos = 2;
    s_ssh = b;

    /* Draw 2: subset of A (units 0,1 => mask=0x3), even though B was most recent! */
    D3D12DrawRecord dr; memset(&dr, 0, sizeof dr);
    dr.cb_slot = 2; dr.rt_off = 0x1000;
    dr.tex[0].set = 1; dr.tex[0].raw = 0xA000u;
    dr.tex[1].set = 1; dr.tex[1].raw = 0xA001u;
    dr.tex[2].set = 1; dr.tex[2].raw = 0xDEADu; /* unused by mask=0x3, must be ignored */

    const MaterialViews* hit = srv_share_find_compact(&dr, 2, 0x3u);
    if (!hit || hit->owner != 0) return 40;
    srv_share_apply_masked(hit, &dr, 2, 0x3u);
    if (dr.srv_src1 != 1u) return 41;
    if (dr.tex_sc != 0x01 || dr.tex_self != 0x00 || dr.tex_shd != 0x00) return 42;
    if (dr.tex_rt[0] != 10 || dr.tex_rt[1] != 11 || dr.tex_rt[2] != -1 || dr.tex_rt[3] != -1) return 43;

    /* Cube target must refuse strict subset */
    s_ssh_ring[0].tex_rtcube = 1;
    if (srv_share_find_compact(&dr, 2, 0x3u) != NULL) return 44;

    printf("PASS smp_compact (subset_hits=%llu)\n", (unsigned long long)s_ssh_subset_hits);
    return 0;
}}

int main(void)
{{
    int rc;
    if ((rc = test_vc_cooldown()) != 0) {{ fprintf(stderr, "FAIL vc_cooldown rc=%d\n", rc); return 1; }}
    if ((rc = test_fpcb_dedup()) != 0) {{ fprintf(stderr, "FAIL fpcb_dedup rc=%d\n", rc); return 1; }}
    if ((rc = test_smp_compact()) != 0) {{ fprintf(stderr, "FAIL smp_compact rc=%d\n", rc); return 1; }}
    printf("PASS rsx_gt6_opts: all 3 backend optimizations verified\n");
    return 0;
}}
'''


def main() -> int:
    src = BACKEND.read_text(encoding="utf-8", errors="replace")
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        cpath = td / "test_gt6_opts.c"
        exe = td / "test_gt6_opts.exe"
        cpath.write_text(build_harness(src), encoding="utf-8")
        subprocess.check_call([str(CLANG), "/nologo", "/O2", "-D_CRT_SECURE_NO_WARNINGS",
                               str(cpath), f"/Fe{exe}"])
        return subprocess.call([str(exe)])


if __name__ == "__main__":
    sys.exit(main())
