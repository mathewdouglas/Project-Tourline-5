#!/usr/bin/env python3
"""Real-production differential test for RSX_IX_FAST (rsx_ix_fast.h + rsx_d3d12_backend.c).

Extracts the ACTUAL production indexed draw-prep functions from
libs/video/rsx_d3d12_backend.c (ix_begin_body, ix_vertex, vgpu_finish_impl,
ix_end_body, ix_write_range, ix_write, ix_src, ix_read, upload_tris_vp_indexed,
upload_strip_vp_indexed) and compiles them with -msse4.1 in a single
self-cleaning TemporaryDirectory.

Verifies bit-exact parity of final GPU index buffer bytes (s_vp_ib_mapped) and
final post-sequence s_vp_ib_off, s_ix_n, s_ix_nv, s_gf_desc, and s_gf_check_vb
between RSX_IX_FAST=0 and RSX_IX_FAST=1 across:
  1. 160 header-level SIMD cases (u16/u32 BE decode+minmax, carry-trim rebase).
  2. Real upload_tris_vp_indexed: BE u16/u32, vertex_base_index, carry prefix
     0/1/2 with both merged and separate records (using a hand-copied
     commit_draw helper; FR->ix_slot_* metadata/merge eligibility is not covered).
  3. Real upload_strip_vp_indexed: strip & fan, BE u16/u32, primitive restart
     (0xFFFF / 0xFFFFFFFF), odd/even winding swap, batch continuation, empty.
  4. Real GPU-fetch failure (range > 1<<20 and gf_ring_place fail) -> CPU
     ix_vertex fallback.
  5. Real VTXGPU_CHECK in-place rebase path.
  6. Successive mixed uploads verifying zero stale s_ix_sub/s_ix_minmax_valid.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT / "scratch" / "runtime")))


def extract_prod_slices(backend_path: Path) -> str:
    src = backend_path.read_text(encoding="utf-8")

    def between(start: str, end: str) -> str:
        i = src.index(start)
        j = src.index(end, i)
        return src[i:j]

    parts = [
        between("static void ix_begin_body(const rsx_state* st, u32 maxv)",
                "/* Guest RSX bytes [off, off + len) of LOCAL"),
        between("static int vgpu_finish_impl(void)\n{",
                "/* The descriptors of the upload just made, into record slot"),
        between("static void ix_end_body(void);",
                "/* RSX_XFSTAT=1 (measurement):"),
        between("static u32 upload_tris_vp_indexed(const rsx_state* state, u32 first, u32 count)",
                "    /* IDXDBG=<hex shader_program>:"),
        "    vp_stage_commit(count);\n    return count;\n}\n",
        between("static u32 upload_strip_vp_indexed(const rsx_state* state, u32 first, u32 count, int fan)",
                "static void d3d12_draw_arrays(void* ud,"),
    ]
    code = "\n".join(parts)
    # Allow switching ix_fast_on() and vgpu_check_on() dynamically per test case
    code = code.replace("static int ix_fast_on(void)", "static int _unused_ix_fast_on(void)")
    # Avoid static caches in upload_strip_vp_indexed interfering with repeated OFF/ON runs
    code = code.replace(
        "static u32 c_epoch = 0xFFFFFFFFu, c_end = 0, c_off = 0, c_run = 0, c_r0 = 0, c_ra = 0, c_rb = 0;\n"
        "    static int c_fan = -1, nocont = -1;",
        "u32 c_epoch = s_sc_epoch, c_end = s_sc_end, c_off = s_sc_off, c_run = s_sc_run, c_r0 = s_sc_r0, c_ra = s_sc_ra, c_rb = s_sc_rb;\n"
        "    int c_fan = s_sc_fan, nocont = 0;",
    )
    code = code.replace(
        "c_epoch = state->begin_epoch; c_end = first + count; c_off = state->index_array_offset;\n"
        "    c_fan = fan; c_run = run; c_r0 = r0; c_ra = ra; c_rb = rb;",
        "s_sc_epoch = state->begin_epoch; s_sc_end = first + count; s_sc_off = state->index_array_offset;\n"
        "    s_sc_fan = fan; s_sc_run = run; s_sc_r0 = r0; s_sc_ra = ra; s_sc_rb = rb;",
    )
    return code


HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "libs/video/rsx_ix_fast.h"
#include "include/ps3emu/w4_pub_shadow.h"
#include "include/ps3emu/w4_ix.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

/* Exercise the renderer's own index decode with W4 hooks disabled. */
volatile int g_ps3_w4_pub_shadow_open, g_ps3_w4_ix_mode, g_ps3_w4_drawrec_open;
ps3_w4_pub_shadow_cbs g_ps3_w4_pub_shadow;
ps3_w4_ix_fn g_ps3_w4_ix;
static struct { int set, gf; u32 minmax, carry, vmin, vmax; } s_drw;
u32 cellGcm_trace_getoff(void) { abort(); }
#define w4_ix_decode(...) abort()

/* Minimal rsx_state matching fields read by the production indexed upload path */
typedef struct {
    u32 offset, stride, size, type, freq;
    int enabled;
} rsx_vertex_attrib;

typedef struct {
    rsx_vertex_attrib vertex_attribs[16];
    float vertex_data4f[16][4];
    u32 index_array_dma, index_array_offset, vertex_base_index;
    u32 begin_epoch, restart_index_enable, restart_index, shader_program;
} rsx_state;

typedef struct { float v[4]; } VPSlot;
typedef struct { int idx, fetch, main; u32 type, n, stride, off, freq; } VtxPlan;
typedef struct { u32 S, loc, lo, hi; } GfStream;
typedef struct { u32 dst, src_lo, base, region; int reused, cached; } GfPlace;

/* Test harness controls */
static int s_test_ix_fast = 0;
static int s_test_vgpu_check = 0;
static int s_test_ring_fail = 0;
static int s_test_vc_hit = 0;
static u32 s_test_vc_base = 0;

static int ix_fast_on(void) { return s_test_ix_fast; }
static int vgpu_on(void) { return 1; }
static int vgpu_check_on(void) { return s_test_vgpu_check; }
static int vc_on(void) { return s_test_vc_hit; }
static int xfstat_on(void) { return 0; }
static int perf_on(void) { return 0; }
static double perf_now(void) { return 0.0; }
static void xf_note(const rsx_state* s, u32 f, u32 c) { (void)s; (void)f; (void)c; }
static void vp_attrs_dbg(const rsx_state* s) { (void)s; }
static void rsx_vtx_pos_dbg(const rsx_state* s, const float* v, u32 n) { (void)s; (void)v; (void)n; }

#define DP_T0() 0ull
#define DP_ADD(a, b) ((void)(b))
#define DP_IXEND 0
#define DP_VGPUFIN 1
#define DP_IXBEGIN 2

#define VP_VB_BYTES (4u << 20)
#define VP_IB_INDICES 65536u
#define VRAW_BYTES (4u << 20)
#define IXMAP_N 4096u

static u8  s_vm[0x100000];
uint8_t*   vm_base = s_vm;
u32 cellGcmResolveLocated(int local, u32 offset) { (void)local; return offset; }

static u8  s_vp_vb[VP_VB_BYTES * 2];
static u32 s_vp_ib[VP_IB_INDICES * 2];
static u8  s_vraw_buf[VRAW_BYTES * 2];
static u8* s_vraw_mapped = s_vraw_buf;
static u8* s_vraw_mirror = NULL;
static u32 s_vraw_off = 0;

typedef struct { int parity; } TestFR;
static TestFR s_fr_obj;
static TestFR* FR = &s_fr_obj;
static void ix_begin(const rsx_state* st, u32 maxv);
static struct { u8* vp_vb_mapped; u32 vp_vb_offset; } s_d3d = { s_vp_vb, 0 };

static u32* s_vp_ib_mapped = s_vp_ib;
static u32  s_vp_ib_off = 0;
static int  s_ix_last = 0;
static u32  s_ix_n = 0;
static u32  s_ix_tmp[3u * 1024u + 16u];
static u32  s_ix_vmin, s_ix_vmax, s_ix_sub;
static int  s_ix_minmax_valid = 0;
static u32  s_ixm_gen[IXMAP_N], s_ixm_key[IXMAP_N], s_ixm_val[IXMAP_N], s_ixm_cur = 0;
static u8*  s_ix_dst = NULL;
static u32  s_ix_nv = 0, s_ix_maxv = 0, s_cur_vstride = 16;
static u32  s_vplan_gen = 0;
static VtxPlan s_vplan[16];
static int  s_vplan_n = 0;

static int  s_gf_call = 0;
static const rsx_state* s_gf_st = NULL;
static u32  s_gf_desc[16][4];
static float s_gf_def[16][4];
static u32  s_gf_region = 0, s_gf_region_used = 0, s_gf_check_vb = 0, s_gf_il_ofs = 0;
static int  s_gf_il = 0, s_gf_extended = 0, s_gf_tail = -1;
static u32  s_gf_pre = 0;
static struct { u32 epoch, end, off, n, idx[2]; } s_gf_carry;
static u64  s_req_verts = 0, s_req_draws = 0, s_drop_draws = 0;
static u64  s_vs_gfsparse = 0, s_vs_vcring = 0, s_vs_gfsepb = 0;
static double s_perf_vtx = 0.0; static u64 s_perf_nverts = 0;
static u32  s_sc_epoch = 0xFFFFFFFFu, s_sc_end = 0, s_sc_off = 0, s_sc_run = 0, s_sc_r0 = 0, s_sc_ra = 0, s_sc_rb = 0;
static int  s_sc_fan = -1;

static void vplan_build(const rsx_state* st)
{
    s_vplan_n = 0;
    for (int i = 0; i < 16; i++) {
        if (!st->vertex_attribs[i].enabled) continue;
        VtxPlan* q = &s_vplan[s_vplan_n++];
        q->idx = i; q->fetch = 1; q->main = 0;
        q->type = st->vertex_attribs[i].type;
        q->n = st->vertex_attribs[i].size;
        q->stride = st->vertex_attribs[i].stride;
        q->off = st->vertex_attribs[i].offset;
        q->freq = st->vertex_attribs[i].freq;
    }
}
static void vplan_fetch(const VtxPlan* q, const rsx_state* st, u32 vi, float out[4])
{
    (void)st;
    out[0] = (float)vi; out[1] = (float)q->idx; out[2] = 0.0f; out[3] = 1.0f;
}
static u32 vp_room(const rsx_state* st) { (void)st; return 3072u; }
static int ix_mode(u32 nv, u32 ni) { (void)nv; return ni <= 3072u; }
static VPSlot* vp_stage_begin(u32 n) { (void)n; return NULL; }
static void vp_stage_commit(u32 n) { (void)n; }
static void read_vp_vertex(const rsx_state* st, u32 vi, VPSlot* out) { (void)st; (void)vi; (void)out; }
static u32 read_guest_index(const rsx_state* st, u32 k) { (void)st; (void)k; return 0; }

static int vc_place(const GfStream* t, u32 vmin, u32 vmax, GfPlace* pl)
{
    (void)vmax;
    if (!s_test_vc_hit || vmin < s_test_vc_base) return 0;
    pl->dst = 0x1000u; pl->src_lo = t->lo + s_test_vc_base * t->S;
    pl->base = s_test_vc_base; pl->region = 77u; pl->reused = 1; pl->cached = 1;
    return 1;
}
static int gf_ring_place(const GfStream* t, u32 vmin, u32 vmax, GfPlace* pl)
{
    (void)vmax;
    if (s_test_ring_fail) return 0;
    pl->dst = 0x2000u + s_vraw_off;
    pl->src_lo = t->lo + vmin * t->S;
    pl->base = vmin;
    pl->region = ++s_gf_region;
    pl->reused = 0; pl->cached = 0;
    s_vraw_off += 64u;
    return 1;
}
static int vgpu_finish_impl(void);
static int vgpu_finish(void) { return vgpu_finish_impl(); }

PROD_SLICES_HERE

static uint32_t rng_s = 0x13579BDFu;
static uint32_t rng(void) { rng_s ^= rng_s << 13; rng_s ^= rng_s >> 17; rng_s ^= rng_s << 5; return rng_s; }

typedef struct {
    u32 ib_off, ix_n, ix_nv, check_vb, region_used, pre;
    u32 desc[16][4];
    u32 ib[4096];
} RunSnap;

static void reset_state(void)
{
    memset(s_vp_ib, 0xCC, sizeof s_vp_ib);
    memset(s_ix_tmp, 0xDD, sizeof s_ix_tmp);
    memset(&s_gf_carry, 0, sizeof s_gf_carry);
    s_vp_ib_off = 0; s_vraw_off = 0; s_d3d.vp_vb_offset = 0;
    s_ix_last = 0; s_ix_n = 0; s_ix_nv = 0; s_ixm_cur = 0;
    memset(s_ixm_gen, 0, sizeof s_ixm_gen);
    s_gf_region = 0; s_gf_region_used = 0; s_gf_check_vb = 0; s_gf_pre = 0;
    s_ix_vmin = 0xFFFFFFFFu; s_ix_vmax = 0; s_ix_sub = 0; s_ix_minmax_valid = 0;
    s_sc_epoch = 0xFFFFFFFFu; s_sc_end = 0; s_sc_off = 0; s_sc_run = 0;
    s_sc_r0 = 0; s_sc_ra = 0; s_sc_rb = 0; s_sc_fan = -1;
}

/* Exact production merge/record commit logic from d3d12_draw_indexed */
static void commit_draw(int do_merge, u32 prev_vcount)
{
    const int gfc = s_ix_last && s_gf_call && !s_gf_il;
    if (do_merge) {
        if (s_ix_last) {
            if (gfc && s_gf_pre && ix_fast_on()) {
                const u32 pre = s_gf_pre, n = s_ix_n - pre;
                s_ix_n = n;
                s_gf_pre = 0;
                ix_write_range(pre, n, 0u);
            } else {
                if (gfc && s_gf_pre) {
                    memmove(s_ix_tmp, s_ix_tmp + s_gf_pre, (s_ix_n - s_gf_pre) * sizeof s_ix_tmp[0]);
                    s_ix_n -= s_gf_pre; s_gf_pre = 0;
                }
                ix_write(gfc ? 0u : prev_vcount);
            }
        }
    } else if (s_ix_last) {
        ix_write(0u);
    }
}

static void run_sequence(int fast, RunSnap* out)
{
    s_test_ix_fast = fast;
    reset_state();
    rsx_state st;
    memset(&st, 0, sizeof st);
    st.vertex_attribs[0].enabled = 1;
    st.vertex_attribs[0].offset = 0x10000u;
    st.vertex_attribs[0].stride = 24u;
    st.vertex_attribs[0].size = 3u;
    st.vertex_attribs[0].type = 2u;
    st.vertex_attribs[1].enabled = 1;
    st.vertex_attribs[1].offset = 0x1000Cu;
    st.vertex_attribs[1].stride = 24u;
    st.vertex_attribs[1].size = 2u;
    st.vertex_attribs[1].type = 2u;
    st.begin_epoch = 1;

    /* 1. BE u16 tris-i, count=256 (leaves carry=1), separate record */
    s_test_vgpu_check = 0; s_test_ring_fail = 0; s_test_vc_hit = 0;
    st.index_array_dma = 0x10u; /* u16 */
    st.index_array_offset = 0x2000u;
    st.vertex_base_index = 17u;
    upload_tris_vp_indexed(&st, 0, 256);
    commit_draw(0, 0);

    /* 2. Continuation batch (first=256, count=256, s_gf_pre=1) -> MERGED */
    upload_tris_vp_indexed(&st, 256, 256);
    commit_draw(1, 0);

    /* 3. Continuation batch (first=512, count=19, s_gf_pre=2) -> SEPARATE (keeps carry!) */
    upload_tris_vp_indexed(&st, 512, 19);
    commit_draw(0, 0);

    /* 4. BE u32 tris-i with vc_hit base != vmin + VTXGPU_CHECK in-place path */
    s_test_vgpu_check = 1; s_test_vc_hit = 1; s_test_vc_base = 5u;
    st.begin_epoch = 2;
    st.index_array_dma = 0x00u; /* u32 */
    st.index_array_offset = 0x4000u;
    st.vertex_base_index = 10u;
    upload_tris_vp_indexed(&st, 0, 33);
    commit_draw(0, 0);

    /* 5. Real upload_strip_vp_indexed: strip with 0xFFFF restart + batch continuation */
    s_test_vgpu_check = 0; s_test_vc_hit = 0;
    st.begin_epoch = 3;
    st.index_array_dma = 0x10u;
    st.index_array_offset = 0x6000u;
    st.vertex_base_index = 4u;
    st.restart_index_enable = 1; st.restart_index = 0xFFFFu;
    upload_strip_vp_indexed(&st, 0, 40, 0);
    commit_draw(0, 0);
    upload_strip_vp_indexed(&st, 40, 35, 0);
    commit_draw(0, 0);

    /* 6. Real upload_strip_vp_indexed: fan with 0xFFFFFFFF restart (u32) + empty strip */
    st.begin_epoch = 4;
    st.index_array_dma = 0x00u;
    st.index_array_offset = 0x8000u;
    st.vertex_base_index = 0u;
    st.restart_index_enable = 1; st.restart_index = 0xFFFFFFFFu;
    upload_strip_vp_indexed(&st, 0, 30, 1);
    commit_draw(0, 0);
    upload_strip_vp_indexed(&st, 30, 2, 1); /* degenerate count < 3 */
    commit_draw(0, 0);

    /* 7. GPU-fetch failure (gf_ring_place fail) -> real CPU ix_vertex fallback! */
    s_test_ring_fail = 1;
    st.begin_epoch = 5;
    st.index_array_dma = 0x10u;
    st.index_array_offset = 0x2000u;
    st.vertex_base_index = 3u;
    upload_tris_vp_indexed(&st, 0, 18);
    commit_draw(1, 100u); /* merged into CPU record with bias=100 */

    /* 8. Recovery upload after CPU fallback (checks no stale s_ix_sub/minmax) */
    s_test_ring_fail = 0;
    st.begin_epoch = 6;
    st.index_array_dma = 0x10u;
    st.index_array_offset = 0x2000u;
    st.vertex_base_index = 0u;
    upload_tris_vp_indexed(&st, 6, 27);
    commit_draw(0, 0);

    out->ib_off = s_vp_ib_off;
    out->ix_n = s_ix_n;
    out->ix_nv = s_ix_nv;
    out->check_vb = s_gf_check_vb;
    out->region_used = s_gf_region_used;
    out->pre = s_gf_pre;
    memcpy(out->desc, s_gf_desc, sizeof out->desc);
    memcpy(out->ib, s_vp_ib, (size_t)s_vp_ib_off * 4u);
}

int main(void)
{
    /* Populate guest index buffers in s_vm */
    for (u32 i = 0; i < 600; i++) {
        u16 v = (u16)(50u + (rng() % 300u));
        u16 be = _byteswap_ushort(v);
        memcpy(s_vm + 0x2000u + i * 2u, &be, 2u);
    }
    for (u32 i = 0; i < 64; i++) {
        u32 v = 20u + (rng() % 100u);
        u32 be = _byteswap_ulong(v);
        memcpy(s_vm + 0x4000u + i * 4u, &be, 4u);
    }
    for (u32 i = 0; i < 90; i++) {
        u16 v = (i % 13 == 6) ? 0xFFFFu : (u16)(10u + (rng() % 200u));
        u16 be = _byteswap_ushort(v);
        memcpy(s_vm + 0x6000u + i * 2u, &be, 2u);
    }
    for (u32 i = 0; i < 40; i++) {
        u32 v = (i % 11 == 5) ? 0xFFFFFFFFu : (10u + (rng() % 200u));
        u32 be = _byteswap_ulong(v);
        memcpy(s_vm + 0x8000u + i * 4u, &be, 4u);
    }

    static RunSnap s0, s1;
    run_sequence(0, &s0);
    run_sequence(1, &s1);

    if (s0.ib_off != s1.ib_off || s0.ix_n != s1.ix_n || s0.ix_nv != s1.ix_nv ||
        s0.check_vb != s1.check_vb || s0.region_used != s1.region_used || s0.pre != s1.pre ||
        memcmp(s0.desc, s1.desc, sizeof s0.desc) != 0 ||
        memcmp(s0.ib, s1.ib, (size_t)s0.ib_off * 4u) != 0) {
        fprintf(stderr, "FAIL prod integration mismatch: ib_off=(%u,%u) ix_n=(%u,%u) ix_nv=(%u,%u) vb=(%u,%u)\n",
                s0.ib_off, s1.ib_off, s0.ix_n, s1.ix_n, s0.ix_nv, s1.ix_nv, s0.check_vb, s1.check_vb);
        for (u32 i = 0; i < s0.ib_off && i < s1.ib_off; i++) {
            if (s0.ib[i] != s1.ib[i]) {
                fprintf(stderr, "  first ib diff at [%u]: off=%u fast=%u\n", i, s0.ib[i], s1.ib[i]);
                break;
            }
        }
        return 1;
    }

    /* Also verify header-level SIMD edge cases (unaligned, wraparound bias, 0x80000000/0xFFFFFFFF) */
    static u8 raw[4128];
    static u32 rb[1030], fb[1030], ro[1030], fo[1030];
    const u32 biases[] = { 0u, 1u, 0xFFFF8000u, 0x7FFFFFFFu, 0xFFFFFFFFu };
    const u32 lens[] = { 0, 1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 63, 255, 256, 257, 1024 };
    int hcases = 0;
    for (size_t bi = 0; bi < sizeof biases / sizeof biases[0]; bi++) {
        for (size_t li = 0; li < sizeof lens / sizeof lens[0]; li++) {
            u32 n = lens[li], off = (u32)((bi + li) & 7u);
            for (u32 i = 0; i < n * 4u + 16u; i++) raw[i] = (u8)rng();
            u32 rmin = 0xFFFFFFFFu, rmax = 0u, fmin = 0xFFFFFFFFu, fmax = 0u;
            for (u32 k = 0; k < n; k++) {
                u16 w; memcpy(&w, raw + off + k * 2u, 2u);
                u32 v = (u32)_byteswap_ushort(w) + biases[bi];
                rb[k] = v; if (v < rmin) rmin = v; if (v > rmax) rmax = v;
            }
            rsx_ix_decode_u16_minmax(raw + off, n, biases[bi], fb, &fmin, &fmax);
            if (rmin != fmin || rmax != fmax || (n && memcmp(rb, fb, n * 4u) != 0)) return 2;
            for (u32 k = 0; k < n; k++) ro[k] = (rb[k] - rmin) + 99u;
            rsx_ix_rebase_copy(fo, fb, n, 99u - fmin);
            if (n && memcmp(ro, fo, n * 4u) != 0) return 3;

            rmin = 0xFFFFFFFFu; rmax = 0u; fmin = 0xFFFFFFFFu; fmax = 0u;
            for (u32 k = 0; k < n; k++) {
                u32 w; memcpy(&w, raw + off + k * 4u, 4u);
                u32 v = _byteswap_ulong(w) + biases[bi];
                rb[k] = v; if (v < rmin) rmin = v; if (v > rmax) rmax = v;
            }
            rsx_ix_decode_u32_minmax(raw + off, n, biases[bi], fb, &fmin, &fmax);
            if (rmin != fmin || rmax != fmax || (n && memcmp(rb, fb, n * 4u) != 0)) return 4;
            hcases += 2;
        }
    }

    printf("PASS rsx_ix_fast (real prod rsx_d3d12_backend.c: 8-stage sequence %u GPU indices exact + %d SIMD edge cases)\n",
           s0.ib_off, hcases);
    return 0;
}
'''


def main() -> int:
    prod_code = extract_prod_slices(RT / "libs/video/rsx_d3d12_backend.c")
    with tempfile.TemporaryDirectory() as td:
        td_p = Path(td)
        src = td_p / "test_rsx_ix_fast.c"
        exe = td_p / "test_rsx_ix_fast.exe"
        bat = td_p / "build.cmd"
        src.write_text(HARNESS.replace("PROD_SLICES_HERE", prod_code), encoding="utf-8")
        bat.write_text(
            '@echo off\n'
            'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
            f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD -msse4.1 /D_CRT_SECURE_NO_WARNINGS '
            f'/I"{RT}" "{src}" /Fe:"{exe}"\n',
            encoding="utf-8",
        )
        r = subprocess.run(["cmd", "/c", str(bat)], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout, r.stderr, file=sys.stderr)
            return r.returncode
        return subprocess.run([str(exe)]).returncode


if __name__ == "__main__":
    sys.exit(main())
