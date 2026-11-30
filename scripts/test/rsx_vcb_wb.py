#!/usr/bin/env python3
"""Focused production-path differential test for RSX_VCB_WB (vp_record_cb).

Extracts and compiles the ACTUAL production vp_record_cb from
libs/video/rsx_d3d12_backend.c in a self-cleaning TemporaryDirectory, and
compares uploaded bytes in vp_cb_mapped (b0 + vpx) and vp_fpcb_mapped (b1:
ts, fog, expansion, hi_scale, mvt) plus returned slot/reuse state between
RSX_VCB_WB=0 and RSX_VCB_WB=1 across:
  - Normal full-bank draw (including -0.0f bits)
  - VCB slot reuse hit (same state/gen/frame/viewport/jitter)
  - vc_gen change -> new slot copy
  - Frame/parity change (FR->parity 0 -> 1, FR->ix_gen++)
  - Garbage-projection fallback: all-zero, NaN, >1e30f with uses_c03=1,
    plus all-zero with uses_c03=0 (must NOT trigger fallback)
  - Viewport vs_[2]==0 vs !=0, jit_xy_on=1, MV unjitter (s_mv_draw_t + jit_cur_px),
    shader_window, texture expansion/remap, unnormalized tex scales, fog, alphatest.
  - Null draw (dr == NULL), absent b1 mapping (vp_fpcb_mapped == NULL),
    partial-range fallback (vcb_range_on()==1, c_lo=8..16 preserving prior c[0..3]),
    and ultrawide narrow 2D edge stretch (rsx_ultrawide()==1, uw_edge in vpx[7]).

Coverage limits: stubs unrelated fragment-constant extraction and component-remap
helpers; verifies CPU upload preparation only (not full GPU/replay parity).
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT / "scratch" / "runtime")))
BACKEND = RT / "libs" / "video" / "rsx_d3d12_backend.c"


def extract_vp_record_cb(src: str) -> str:
    start = src.index("static u32 vp_record_cb(u32 slot, int vs_idx, const D3D12DrawRecord* dr)")
    end = src.index("/* Which offscreen surface (if any)", start)
    return src[start:end]


def build_harness(vp_fn: str) -> str:
    return f"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define RSX_MAX_VERTEX_CONSTANTS 468
#define RSX_TEX_UNITS 16
#define FP_CB_CONSTS 64
#define VP_CB_STRIDE ((RSX_MAX_VERTEX_CONSTANTS * 16 + 32 + 255) & ~255u)
#define VP_FPCB_BASE 1280u
#define VP_FPCB_STRIDE 1536u
#define FP_UCODE_MAX 4096u
#define TEST_DRAW_CAP 32u

typedef struct {{
    float vertex_constants[RSX_MAX_VERTEX_CONSTANTS][4];
    float viewport_scale[4];
    float viewport_offset[4];
    u32 viewport_x, viewport_y, viewport_w, viewport_h;
    u32 surface_clip_w, surface_clip_h;
    u32 vc_gen;
    u32 shader_window;
    float fog_params[2];
    u32 fog_mode;
    u32 depth_test_enable;
}} rsx_state;

typedef struct {{
    int set, depth, cube, local;
    u32 fmt, w, h, ctrl1, raw, off;
}} DrawTex;

typedef struct {{
    DrawTex tex[RSX_TEX_UNITS];
    u32 tex_address[RSX_TEX_UNITS];
    u32 fp_addr, rt_off, rt_w, rt_h, cmask, stencil, blend, alpha_ctl;
    int uw_edge;
}} D3D12DrawRecord;

typedef struct {{
    int uses_c03, c_known;
    u32 c_lo, c_hi, hash;
}} VpVs;

typedef struct {{
    const rsx_state* current_rsx_state;
    void* vp_cb_mapped;
    void* vp_fpcb_mapped;
    int vp_vs_n, vp_uses_c03;
    VpVs vp_vs[4];
    u64 frame_count;
    u32 width, height;
}} D3DState;

typedef struct {{ int parity; u32 ix_gen; }} FrameSlot;

static D3DState s_d3d;
static FrameSlot s_fr;
#define FR (&s_fr)
static u32 s_draw_cap = TEST_DRAW_CAP;
static u32 s_vcb_calls, s_vcb_copies;
static unsigned long long s_vcb_bytes;
static u32 s_gw = 1280, s_gh = 720;
static int s_lock_valid = 0;
static float s_lock_x = 0, s_lock_y = 0;
static const float* s_mv_draw_t = NULL;

static int s_test_wb = 0;
static int s_test_range = 0;
static int s_test_uw = 0;
static int s_test_jit_on = 0;
static float s_test_jit_xy[2] = {{ 0.0f, 0.0f }};
static float s_test_jit_px[2] = {{ 0.0f, 0.0f }};

static int vcb_wb_on(void) {{ return s_test_wb; }}
static int vcb_range_on(void) {{ return s_test_range; }}
static int rsx_ultrawide(void) {{ return s_test_uw; }}
static float uw_frac(void) {{ return s_test_uw ? 0.75f : 0.0f; }}
static int rs_on(void) {{ return 1; }}
static u32 uw_host_w(u32 gw, u32 gh) {{ (void)gh; return gw * 2u; }}
static u32 uw_host_h(u32 gw, u32 gh) {{ (void)gw; return gh * 2u; }}
static double perf_now(void) {{ return 0.0; }}
static void scene_consts_note(const D3D12DrawRecord* dr, const rsx_state* st) {{ (void)dr; (void)st; }}
static int jit_draw(const D3D12DrawRecord* dr, float out[2]) {{
    (void)dr;
    if (!s_test_jit_on) return 0;
    out[0] = s_test_jit_xy[0]; out[1] = s_test_jit_xy[1];
    return 1;
}}
static int jit_cur_px(float out[2]) {{
    out[0] = s_test_jit_px[0]; out[1] = s_test_jit_px[1];
    return (out[0] != 0.0f || out[1] != 0.0f);
}}
static void rsx_texture_component_remap(u32 ctrl1, u32 fmt, u8 map[4]) {{
    (void)fmt;
    for (int i = 0; i < 4; i++) map[i] = (u8)((ctrl1 >> (i * 2)) & 3u);
}}
static u32 rsx_fp_texture_mask(const u8* ucode, u32 max_b) {{ (void)ucode; (void)max_b; return 0xFFFFu; }}
typedef struct {{ float values[FP_CB_CONSTS][4]; }} rsx_fp_constant_block;
static int rsx_fp_collect_constants_to(const u8* u, u32 m, float (*dst)[4], u32 cap) {{ (void)u;(void)m;(void)dst;(void)cap; return 0; }}
static int rsx_fp_collect_constants(const u8* u, u32 m, rsx_fp_constant_block* b) {{ (void)u;(void)m;(void)b; return 0; }}
static void rsx_fp_extract_consts(const u8* u, u32 m, float* dst, u32 cap) {{ (void)u;(void)m;(void)dst;(void)cap; }}
static u32 tex_csum(const u8* p, u32 n) {{ (void)p; (void)n; return 0; }}
uint8_t* vm_base = NULL;
u32 cellGcmResolveLocated(int local, u32 offset) {{ (void)local; (void)offset; return 0xFFFFFFFFu; }}

/* === Production vp_record_cb extracted from rsx_d3d12_backend.c === */
{vp_fn}

static u8 s_cb_buf[2u * TEST_DRAW_CAP * VP_CB_STRIDE];
static u8 s_fp_buf[2u * TEST_DRAW_CAP * VP_FPCB_STRIDE];

typedef struct {{
    u32 ret[12];
    u32 copies;
    int uw_flag;
    u8 cb[sizeof s_cb_buf];
    u8 fp[sizeof s_fp_buf];
}} Snap;

static void run_seq(int wb, Snap* out)
{{
    s_test_wb = wb;
    s_test_range = 0;
    s_test_uw = 1; /* enable RSX_ULTRAWIDE_EDGES static init before first call */
    memset(s_cb_buf, 0xCC, sizeof s_cb_buf);
    memset(s_fp_buf, 0xDD, sizeof s_fp_buf);
    memset(&s_d3d, 0, sizeof s_d3d);
    s_d3d.vp_cb_mapped = s_cb_buf;
    s_d3d.vp_fpcb_mapped = s_fp_buf;
    s_d3d.vp_vs_n = 3;
    s_d3d.vp_vs[0].uses_c03 = 1;
    s_d3d.vp_vs[1].uses_c03 = 0;
    s_d3d.vp_vs[2].uses_c03 = 1; s_d3d.vp_vs[2].c_known = 1; s_d3d.vp_vs[2].c_lo = 8; s_d3d.vp_vs[2].c_hi = 16;
    s_d3d.width = 2560; s_d3d.height = 1440;
    s_fr.parity = 0; s_fr.ix_gen = 100 + (u32)wb * 50u; /* distinct ix_gen so reuse cache starts fresh */
    s_vcb_copies = 0;

    static rsx_state st;
    memset(&st, 0, sizeof st);
    st.vc_gen = 1;
    st.depth_test_enable = 1; /* normal 3D draws: no ultrawide edge stretch */
    st.viewport_scale[2] = 0.5f;
    st.viewport_offset[2] = 0.5f;
    st.shader_window = 0x12345u;
    st.fog_params[0] = 0.25f; st.fog_params[1] = -0.5f; st.fog_mode = 0x0801;
    for (int i = 0; i < RSX_MAX_VERTEX_CONSTANTS; i++) {{
        st.vertex_constants[i][0] = (float)(i + 1) * 0.25f;
        st.vertex_constants[i][1] = -0.0f; /* negative-zero bit preservation */
        st.vertex_constants[i][2] = (float)i * -0.125f;
        st.vertex_constants[i][3] = 1.0f;
    }}
    s_d3d.current_rsx_state = &st;

    static D3D12DrawRecord dr;
    memset(&dr, 0, sizeof dr);
    dr.rt_off = 0x100000u; dr.rt_w = 1280; dr.rt_h = 720;
    dr.alpha_ctl = (1u << 16) | (4u << 8) | 0x80u;
    dr.tex[0].set = 1; dr.tex[0].fmt = 0xC5u; dr.tex[0].w = 512; dr.tex[0].h = 256; dr.tex[0].ctrl1 = 0xE4u;
    dr.tex[5].set = 1; dr.tex[5].fmt = 0xC1u; dr.tex[5].w = 128; dr.tex[5].h = 64; dr.tex[5].ctrl1 = 0x1Bu;

    static const float mv_t[12] = {{ 1.0f, 0.1f, 0.2f, 3.0f,  -0.1f, 1.0f, 0.3f, 4.0f,  0.0f, 0.0f, 1.0f, 5.0f }};
    s_mv_draw_t = mv_t;
    s_test_jit_on = 1;
    s_test_jit_xy[0] = 0.0015f; s_test_jit_xy[1] = -0.0025f;
    s_test_jit_px[0] = 0.25f;   s_test_jit_px[1] = -0.5f;

    /* 0: Normal full-bank draw (with -0.0f, jitter, MV unjitter, shader_window) */
    out->ret[0] = vp_record_cb(0, 0, &dr);
    /* 1: Identical state -> VCB slot reuse hit (must return 0) */
    out->ret[1] = vp_record_cb(1, 0, &dr);
    /* 2: vc_gen changes -> new copy at slot 2 */
    st.vc_gen = 2;
    st.viewport_scale[2] = 0.0f; /* tests vs_[2]==0 branch */
    out->ret[2] = vp_record_cb(2, 0, &dr);
    /* 3: All-zero c0..c3 + uses_c03=1 -> fallback projection */
    st.vc_gen = 3;
    memset(st.vertex_constants[0], 0, 16 * sizeof(float));
    out->ret[3] = vp_record_cb(3, 0, &dr);
    /* 4: All-zero c0..c3 + uses_c03=0 -> NO fallback */
    st.vc_gen = 4;
    out->ret[4] = vp_record_cb(4, 1, &dr);
    /* 5: NaN in c0..c3 + uses_c03=1 -> fallback projection */
    st.vc_gen = 5;
    st.vertex_constants[0][0] = 1.0f;
    st.vertex_constants[2][1] = NAN;
    out->ret[5] = vp_record_cb(5, 0, &dr);
    /* 6: >1e30f in c0..c3 + uses_c03=1 -> fallback projection */
    st.vc_gen = 6;
    st.vertex_constants[2][1] = 2e30f;
    out->ret[6] = vp_record_cb(6, 0, &dr);
    /* 7: Parity flip + ix_gen bump -> must miss and write parity 1 half */
    s_fr.parity = 1; s_fr.ix_gen++;
    st.vertex_constants[2][1] = 0.5f;
    s_test_jit_on = 0; s_mv_draw_t = NULL;
    out->ret[7] = vp_record_cb(0, 0, &dr);
    /* 8: Null draw record (dr == NULL) */
    st.vc_gen = 7;
    out->ret[8] = vp_record_cb(1, 0, NULL);
    /* 9: Absent b1 mapping (vp_fpcb_mapped == NULL) */
    st.vc_gen = 8;
    s_d3d.vp_fpcb_mapped = NULL;
    out->ret[9] = vp_record_cb(2, 0, &dr);
    s_d3d.vp_fpcb_mapped = s_fp_buf;
    /* 10: Partial-range fallback (c_lo=8, c_hi=16 -> must take old path and inspect prior slot c[0..3]) */
    st.vc_gen = 9;
    s_test_range = 1;
    {{
        float* pre = (float*)(s_cb_buf + ((u64)s_fr.parity * TEST_DRAW_CAP + 3u) * VP_CB_STRIDE);
        for (int i = 0; i < 16; i++) pre[i] = 1.0f; /* valid prior slot c[0..3] */
        memset(st.vertex_constants[0], 0, 16 * sizeof(float)); /* CPU c[0..3] is zero, must NOT override prior slot */
    }}
    out->ret[10] = vp_record_cb(3, 2, &dr);
    s_test_range = 0;
    st.vertex_constants[0][0] = 1.0f;
    /* 11: Ultrawide narrow 2D draw (depth_test=0, rt_off=0, cmask=0xF, stencil=0, tex0 w=16) */
    st.vc_gen = 10;
    st.depth_test_enable = 0;
    dr.rt_off = 0; dr.cmask = 0xFu; dr.stencil = 0;
    dr.tex[0].w = 16; dr.tex[0].h = 16; dr.tex[5].set = 0;
    out->ret[11] = vp_record_cb(4, 0, &dr);
    out->uw_flag = dr.uw_edge;

    out->copies = s_vcb_copies;
    memcpy(out->cb, s_cb_buf, sizeof s_cb_buf);
    memcpy(out->fp, s_fp_buf, sizeof s_fp_buf);
}}

int main(void)
{{
    static Snap a, b;
    run_seq(0, &a);
    run_seq(1, &b);

    if (a.copies != b.copies) {{
        fprintf(stderr, "FAIL copy count mismatch: %u vs %u\\n", a.copies, b.copies);
        return 1;
    }}
    if (a.uw_flag != 1 || b.uw_flag != 1) {{
        fprintf(stderr, "FAIL ultrawide flag mismatch: a=%d b=%d\\n", a.uw_flag, b.uw_flag);
        return 1;
    }}
    for (int i = 0; i < 12; i++) {{
        if (a.ret[i] != b.ret[i]) {{
            fprintf(stderr, "FAIL step %d returned slot mismatch: %u vs %u\\n", i, a.ret[i], b.ret[i]);
            return 1;
        }}
    }}
    if (a.ret[1] != 0) {{
        fprintf(stderr, "FAIL step 1 did not reuse slot 0 (got %u)\\n", a.ret[1]);
        return 1;
    }}
    if (memcmp(a.cb, b.cb, sizeof a.cb) != 0) {{
        for (size_t i = 0; i < sizeof a.cb; i++) {{
            if (a.cb[i] != b.cb[i]) {{
                fprintf(stderr, "FAIL vp_cb_mapped byte diff at %zu: 0x%02X vs 0x%02X\\n", i, a.cb[i], b.cb[i]);
                return 1;
            }}
        }}
    }}
    if (memcmp(a.fp, b.fp, sizeof a.fp) != 0) {{
        for (size_t i = 0; i < sizeof a.fp; i++) {{
            if (a.fp[i] != b.fp[i]) {{
                fprintf(stderr, "FAIL vp_fpcb_mapped byte diff at %zu: 0x%02X vs 0x%02X\\n", i, a.fp[i], b.fp[i]);
                return 1;
            }}
        }}
    }}
    printf("PASS rsx_vcb_wb: production vp_record_cb bit-exact across 12 draws (b0+vpx+b1, -0.0f/NaN/1e30/zero fallback, c03=0/1, reuse, parity/gen, jitter, MV unjitter, shader_window, null dr, absent b1, range fallback, ultrawide)\\n");
    return 0;
}}
"""


def main() -> int:
    src = BACKEND.read_text(encoding="utf-8")
    vp_fn = extract_vp_record_cb(src)
    code = build_harness(vp_fn)
    with tempfile.TemporaryDirectory(prefix="rsx_vcb_wb_") as td:
        cfile = Path(td) / "test_vcb_wb.c"
        exe = Path(td) / "test_vcb_wb.exe"
        bat = Path(td) / "build.cmd"
        cfile.write_text(code, encoding="utf-8")
        bat.write_text(
            '@echo off\n'
            'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
            f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /W3 -msse4.1 -ffp-contract=off -fno-strict-aliasing /D_CRT_SECURE_NO_WARNINGS '
            f'"{cfile}" /Fe:"{exe}"\n',
            encoding="utf-8",
        )
        r = subprocess.run(["cmd", "/c", str(bat)], cwd=td, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout)
            print(r.stderr, file=sys.stderr)
            return r.returncode
        run = subprocess.run([str(exe)], cwd=td, capture_output=True, text=True)
        print(run.stdout, end="")
        if run.stderr:
            print(run.stderr, end="", file=sys.stderr)
        return run.returncode


if __name__ == "__main__":
    sys.exit(main())
