#!/usr/bin/env python3
"""Focused production-path verification for RSX_VRAW_DIRECT (rsx_d3d12_backend.c).

Extracts the ACTUAL production copy/placement routines from
libs/video/rsx_d3d12_backend.c (vraw_copy, vraw_cmp, vraw_put, gf_ring_place)
and compiles them in a single self-cleaning TemporaryDirectory.

Verifies:
  1. Bit-exact parity of s_vraw_mapped (parity 0 & 1), s_vraw_off, and GfPlace
     between RSX_VRAW_DIRECT=0 and RSX_VRAW_DIRECT=1 under RSX_VTXGPU_REUSE=0
     across alignment edges (src_lo & 3 == 0..3), 1 MiB IO page crossings with
     non-contiguous guest EA mappings, and multi-stream placements.
  2. s_vraw_mirror is untouched (0xAA sentinel) and region valid==0 under
     RSX_VRAW_DIRECT=1 + RSX_VTXGPU_REUSE=0.
  3. Automatic fallback to mirror when RSX_VTXGPU_REUSE=1, vgpu_check_on()==1,
     or vgpu_floatin_mode()!=0 (mirror populated, reuse/extension intact).
  4. Partial/unmapped-page copy failure (mapped page 0 -> unmapped page 1):
     gf_ring_place returns 0, s_vraw_off does not advance, and subsequent valid
     placements stay bit-exact.
  5. Ring-full boundary (dst + len + 16 > VRAW_BYTES) returns 0 cleanly.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT / "scratch" / "runtime")))
BACKEND = RT / "libs" / "video" / "rsx_d3d12_backend.c"


def slice_between(src: str, start_marker: str, end_marker: str) -> str:
    i = src.index(start_marker)
    j = src.index(end_marker, i)
    return src[i:j]


def build_harness(src: str) -> str:
    vraw_copy_cmp = slice_between(
        src,
        "static int vraw_copy(",
        "/* RSX_VTXCACHE_WRITE_WATCH=1:",
    )
    vraw_put_fn = slice_between(
        src,
        "static int vraw_put(u32 off, u32 loc, u32 src, u32 len)",
        "/* Copies the raw bytes for the indices in s_ix_tmp",
    )
    gf_ring_place_fn = slice_between(
        src,
        "static int gf_ring_place(const GfStream* t, u32 vmin, u32 vmax, GfPlace* pl)",
        "static int vgpu_finish_impl(void)",
    )

    return f"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define VRAW_BYTES (256u * 1024u)
#define GF_REGIONS 8

typedef struct {{ u32 loc, lo, hi, S; }} GfStream;
typedef struct {{ u32 dst, src_lo, base, region; int reused, cached; }} GfPlace;
typedef struct {{ int valid; u32 key, dst, len, vmin, vmax, src_lo, stride, loc, region, epoch, age; }} GfRegion;
typedef struct {{ int parity; }} FrameSlot;

static FrameSlot s_fr;
#define FR (&s_fr)

static u8  s_vraw_buf[2u * VRAW_BYTES];
static u8  s_vraw_mir[VRAW_BYTES];
static u8* s_vraw_mapped = s_vraw_buf;
static u8* s_vraw_mirror = s_vraw_mir;
static u32 s_vraw_off = 0;

static GfRegion s_gf_reg[GF_REGIONS];
static int s_gf_tail = -1;
static u32 s_gf_region = 0, s_gf_age = 0;
static u32 g_rsx_sema_epoch = 1;
static u64 s_vs_gfext, s_vs_gfextb, s_vs_gfnew, s_vs_gfnewb, s_vs_gfstride, s_vs_gfreuse;

/* Controllable test toggles (mirrors production vraw_direct_on predicate) */
static int s_test_direct = 0;
static int s_test_reuse = 1;
static int s_test_check = 0;
static int s_test_floatin = 0;

static int vgpu_reuse_on(void)     {{ return s_test_reuse; }}
static int vgpu_check_on(void)     {{ return s_test_check; }}
static int vgpu_floatin_mode(void) {{ return s_test_floatin; }}
static int vraw_direct_on(void)
{{
    return s_test_direct && !vgpu_reuse_on() && !vgpu_check_on() && vgpu_floatin_mode() == 0;
}}

/* Guest VM with 4 MiB backing and programmable 1 MiB RSX IO page table */
static u8 s_vm_storage[4u << 20];
uint8_t* vm_base = s_vm_storage;
static u32 s_page_map[8]; /* RSX page -> EA, or 0xFFFFFFFFu unmapped */

u32 cellGcmResolveLocated(int local, u32 offset)
{{
    (void)local;
    u32 pg = offset >> 20;
    if (pg >= 8u) return 0xFFFFFFFFu;
    return s_page_map[pg];
}}

/* === Production functions extracted from rsx_d3d12_backend.c === */
{vraw_copy_cmp}
{vraw_put_fn}
{gf_ring_place_fn}

static void reset_state(int parity, int reuse, int direct, int check, int floatin)
{{
    s_fr.parity = parity;
    s_test_reuse = reuse;
    s_test_direct = direct;
    s_test_check = check;
    s_test_floatin = floatin;
    memset(s_vraw_buf, 0x55, sizeof s_vraw_buf);
    memset(s_vraw_mir, 0xAA, sizeof s_vraw_mir);
    s_vraw_off = 0;
    memset(s_gf_reg, 0, sizeof s_gf_reg);
    s_gf_tail = -1;
    s_gf_region = 0;
    s_gf_age = 0;
    s_vs_gfext = s_vs_gfextb = s_vs_gfnew = s_vs_gfnewb = s_vs_gfstride = s_vs_gfreuse = 0;
}}

typedef struct {{
    int rc[10];
    GfPlace pl[10];
    u32 vraw_off;
    u8  mapped[2u * VRAW_BYTES];
}} Snap;

static void run_reuse0_seq(int parity, int direct, Snap* out)
{{
    reset_state(parity, 0, direct, 0, 0);

    /* Alignment edges: src_lo & 3 == 0, 1, 2, 3 */
    GfStream s0 = {{ 1, 0x000000u, 0x000020u, 32u }}; /* src_lo&3=0 */
    GfStream s1 = {{ 1, 0x001001u, 0x001015u, 20u }}; /* src_lo&3=1 */
    GfStream s2 = {{ 1, 0x002002u, 0x002010u, 14u }}; /* src_lo&3=2 */
    GfStream s3 = {{ 1, 0x003003u, 0x00300Bu,  8u }}; /* src_lo&3=3 */
    /* Crosses 1 MiB page 0 -> page 1 (non-contiguous EA: 0x200000 -> 0x000000) */
    GfStream s4 = {{ 1, 0x0FFFD0u, 0x0FFFF0u, 32u }};
    /* Partial/unmapped copy: page 1 (mapped) -> page 2 (unmapped 0xFFFFFFFF) */
    GfStream s5 = {{ 1, 0x1FFFC0u, 0x1FFFE0u, 32u }};
    /* Recovery upload after partial failure */
    GfStream s6 = {{ 1, 0x004000u, 0x00401Cu, 28u }};
    /* 1-byte odd upload */
    GfStream s7 = {{ 1, 0x005003u, 0x005004u,  1u }};
    /* Ring-full failure (> VRAW_BYTES) */
    GfStream s8 = {{ 1, 0x000000u, 0x000020u, 32u }};

    out->rc[0] = gf_ring_place(&s0, 0, 15, &out->pl[0]);
    out->rc[1] = gf_ring_place(&s1, 2, 27, &out->pl[1]);
    out->rc[2] = gf_ring_place(&s2, 1, 19, &out->pl[2]);
    out->rc[3] = gf_ring_place(&s3, 0, 33, &out->pl[3]);
    out->rc[4] = gf_ring_place(&s4, 0,  4, &out->pl[4]); /* spans 0x0FFFD0..0x100070 */
    u32 off_before_fail = s_vraw_off;
    out->rc[5] = gf_ring_place(&s5, 0,  4, &out->pl[5]); /* spans 0x1FFFC0..0x200060 (unmapped) */
    if (out->rc[5] != 0 || s_vraw_off != off_before_fail) {{
        fprintf(stderr, "FAIL partial unmapped failure: rc=%d off=%u expected=%u\\n",
                out->rc[5], s_vraw_off, off_before_fail);
        exit(1);
    }}
    out->rc[6] = gf_ring_place(&s6, 0, 20, &out->pl[6]);
    out->rc[7] = gf_ring_place(&s7, 0,  0, &out->pl[7]);
    u32 off_before_full = s_vraw_off;
    out->rc[8] = gf_ring_place(&s8, 0, 10000, &out->pl[8]); /* ~320 KiB > 256 KiB */
    if (out->rc[8] != 0 || s_vraw_off != off_before_full) {{
        fprintf(stderr, "FAIL ring-full check: rc=%d off=%u expected=%u\\n",
                out->rc[8], s_vraw_off, off_before_full);
        exit(1);
    }}
    out->rc[9] = 1;
    out->vraw_off = s_vraw_off;
    memcpy(out->mapped, s_vraw_buf, sizeof s_vraw_buf);

    /* Verify direct mode never touched mirror and marked all regions nonreusable */
    if (direct) {{
        for (size_t i = 0; i < VRAW_BYTES; i++) {{
            if (s_vraw_mir[i] != 0xAA) {{
                fprintf(stderr, "FAIL direct mode modified s_vraw_mirror at %zu (0x%02X)\\n", i, s_vraw_mir[i]);
                exit(1);
            }}
        }}
        for (int i = 0; i < GF_REGIONS; i++) {{
            if (s_gf_reg[i].valid != 0) {{
                fprintf(stderr, "FAIL direct mode left region %d valid=%d\\n", i, s_gf_reg[i].valid);
                exit(1);
            }}
        }}
    }}
}}

int main(void)
{{
    for (size_t i = 0; i < sizeof s_vm_storage; i++)
        s_vm_storage[i] = (u8)((i * 131u + 17u) ^ (i >> 9));
    for (int i = 0; i < 8; i++) s_page_map[i] = 0xFFFFFFFFu;
    /* Non-contiguous page mapping: RSX page 0 -> EA 0x200000, RSX page 1 -> EA 0x000000, page 2 -> unmapped */
    s_page_map[0] = 0x00200000u;
    s_page_map[1] = 0x00000000u;
    s_page_map[2] = 0xFFFFFFFFu;

    /* 1. Bit-exact parity for both parities 0 and 1 under REUSE=0 */
    static Snap a, b;
    for (int parity = 0; parity < 2; parity++) {{
        run_reuse0_seq(parity, 0, &a);
        run_reuse0_seq(parity, 1, &b);
        if (a.vraw_off != b.vraw_off) {{
            fprintf(stderr, "FAIL parity=%d vraw_off mismatch: %u vs %u\\n", parity, a.vraw_off, b.vraw_off);
            return 1;
        }}
        for (int i = 0; i < 9; i++) {{
            if (a.rc[i] != b.rc[i]) {{
                fprintf(stderr, "FAIL parity=%d step %d rc mismatch: %d vs %d\\n", parity, i, a.rc[i], b.rc[i]);
                return 1;
            }}
            if (a.rc[i] && memcmp(&a.pl[i], &b.pl[i], sizeof(GfPlace)) != 0) {{
                fprintf(stderr, "FAIL parity=%d step %d GfPlace mismatch\\n", parity, i);
                return 1;
            }}
        }}
        /* Compare written portion of active parity half (0..vraw_off) + untouched opposite half */
        size_t active_base = (size_t)parity * VRAW_BYTES;
        size_t other_base  = (size_t)(1 - parity) * VRAW_BYTES;
        if (memcmp(a.mapped + active_base, b.mapped + active_base, a.vraw_off) != 0) {{
            fprintf(stderr, "FAIL parity=%d active mapped bytes mismatch\\n", parity);
            return 1;
        }}
        if (memcmp(a.mapped + other_base, b.mapped + other_base, VRAW_BYTES) != 0) {{
            fprintf(stderr, "FAIL parity=%d opposite half disturbed\\n", parity);
            return 1;
        }}
    }}

    /* 2. Fallback to mirror when REUSE=1 (and verify reuse + extension work) */
    {{
        reset_state(0, 1, 1, 0, 0);
        GfStream st = {{ 1, 0x000000u, 0x000020u, 32u }};
        GfPlace p0, p1, p2;
        if (!gf_ring_place(&st, 0, 10, &p0) || p0.reused != 0) {{ fprintf(stderr, "FAIL reuse=1 p0\\n"); return 1; }}
        if (!gf_ring_place(&st, 2,  8, &p1) || p1.reused != 1 || p1.region != p0.region) {{ fprintf(stderr, "FAIL reuse=1 hit\\n"); return 1; }}
        if (!gf_ring_place(&st, 8, 16, &p2) || p2.reused != 1 || p2.region != p0.region) {{ fprintf(stderr, "FAIL reuse=1 ext\\n"); return 1; }}
        if (memcmp(s_vraw_mir + p0.dst, s_vraw_buf + p0.dst, (16u + 1u) * 32u) != 0) {{ fprintf(stderr, "FAIL reuse=1 mirror mismatch\\n"); return 1; }}
    }}

    /* 3. Fallback to mirror when vgpu_check_on()==1 or floatin!=0 even if REUSE=0 & DIRECT=1 */
    for (int mode = 0; mode < 2; mode++) {{
        reset_state(0, 0, 1, mode == 0 ? 1 : 0, mode == 1 ? 1 : 0);
        GfStream st = {{ 1, 0x001000u, 0x001020u, 32u }};
        GfPlace p0;
        if (!gf_ring_place(&st, 0, 7, &p0)) {{ fprintf(stderr, "FAIL diag fallback mode=%d\\n", mode); return 1; }}
        if (memcmp(s_vraw_mir + p0.dst, s_vraw_buf + p0.dst, 8u * 32u) != 0) {{
            fprintf(stderr, "FAIL diag fallback mode=%d did not populate mirror\\n", mode);
            return 1;
        }}
    }}

    printf("PASS rsx_vraw_direct: production vraw_copy/vraw_put/gf_ring_place parity (2 parities, alignment 0..3, 1MiB page cross, partial unmapped fail, ring-full, REUSE/check/floatin fallback)\\n");
    return 0;
}}
"""


def main() -> int:
    src = BACKEND.read_text(encoding="utf-8")
    code = build_harness(src)
    with tempfile.TemporaryDirectory(prefix="rsx_vraw_direct_") as td:
        cfile = Path(td) / "test_vraw_direct.c"
        exe = Path(td) / "test_vraw_direct.exe"
        bat = Path(td) / "build.cmd"
        cfile.write_text(code, encoding="utf-8")
        bat.write_text(
            '@echo off\n'
            'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
            f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /W3 /D_CRT_SECURE_NO_WARNINGS '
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
