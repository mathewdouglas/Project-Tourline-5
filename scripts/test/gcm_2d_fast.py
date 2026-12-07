#!/usr/bin/env python3
"""Differential unit test for GCM_WALK_2D_FAST (libs/video/gcm_2d_fast.h).

Compiles the real production header libs/video/gcm_2d_fast.h with clang-cl
against a reference gcm_2d_method() implementation and verifies bit-exact
state and guest-memory parity across:
  1. gcm_2d_fast_can_handle() matrix (subch 0..7, NV309E active/inactive,
     method 0x0300 exact and spanning increasing packets).
  2. NV3062 (subch 2 & 3) increasing and non-increasing packets.
  3. NV308A (subch 4 & 5) hot-case 4-word increasing colour runs:
     - single 128-byte line MAIN & LOCAL (verifies direct memcpy fast path),
     - cross-128-byte-line fallback,
     - SPU lock-line reserved fallback,
     - PPU reservation active fallback,
     - write-watch active fallback.
  4. NV308A hot-case 3-word point/size_out/size_in setup (0x0304 x3).
  5. NV308A general packets (non-increasing type 2, mixed setup + colour).
  6. Full GT5 m145 interleaved stream (64 reps of NV3062 + NV308A).

Usage:
  python scripts/test/gcm_2d_fast.py [--from-patch]
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
PATCH_PATH = ROOT / "patches" / "ps3recomp-5244db9-local.patch"
CLANG = r"C:\Program Files\LLVM\bin\clang-cl.exe"
VCVARS = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"


def extract_header_from_patch() -> str:
    text = PATCH_PATH.read_bytes().decode("utf-8", errors="replace")
    marker = "diff --git a/libs/video/gcm_2d_fast.h b/libs/video/gcm_2d_fast.h\n"
    idx = text.index(marker)
    next_diff = text.find("\ndiff --git ", idx + len(marker))
    block = text[idx:] if next_diff < 0 else text[idx:next_diff]
    lines = block.splitlines()
    out = []
    in_body = False
    for line in lines:
        if line.startswith("@@ "):
            in_body = True
            continue
        if in_body and line.startswith("+"):
            out.append(line[1:])
    if not out:
        raise RuntimeError("Could not extract libs/video/gcm_2d_fast.h from patch")
    return "\n".join(out) + "\n"


def resolve_header(from_patch: bool, tmpdir: Path) -> Path:
    if not from_patch:
        candidates = []
        if os.environ.get("PS3RECOMP_DIR"):
            candidates.append(Path(os.environ["PS3RECOMP_DIR"]) / "libs" / "video" / "gcm_2d_fast.h")
        candidates.append(ROOT / "scratch" / "runtime" / "libs" / "video" / "gcm_2d_fast.h")
        candidates.append(ROOT.parent / "ps3recomp-tourline5" / "libs" / "video" / "gcm_2d_fast.h")
        for c in candidates:
            if c.is_file():
                return c
    dst = tmpdir / "gcm_2d_fast.h"
    dst.write_text(extract_header_from_patch(), encoding="utf-8")
    return dst


TEST_C = r"""
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "gcm_2d_fast.h"

static uint32_t s_write32_calls = 0;
static uint32_t s_resolve_calls = 0;
static uint32_t s_coh_reserved_line = 0xFFFFFFFFu;

/* Map guest offsets into a 128 KiB flat backing buffer at [0x10000, 0x20000)
 * so dst_ea >= 0x10000 satisfies the direct-memcpy guest RAM range guard. */
static uint8_t  s_flat_fast[0x20000u];
static uint8_t  s_flat_ref[0x20000u];

static uint32_t fake_resolve(int local, uint32_t offset)
{
    s_resolve_calls++;
    return (local ? 0x18000u : 0x10000u) + (offset & 0x7FFFu);
}

static uint32_t fake_resolve_ref(int local, uint32_t offset)
{
    return (local ? 0x18000u : 0x10000u) + (offset & 0x7FFFu);
}

static void fake_write32_fast(uint32_t addr, uint32_t val)
{
    s_write32_calls++;
    uint32_t be = gcm_2d_bswap32(val);
    memcpy(s_flat_fast + addr, &be, 4);
}

static void fake_write32_ref(uint32_t addr, uint32_t val)
{
    uint32_t be = gcm_2d_bswap32(val);
    memcpy(s_flat_ref + addr, &be, 4);
}

static int fake_coh_reserved(uint32_t addr)
{
    return (addr >> 7) == s_coh_reserved_line;
}

/* Exact reference implementation matching cellGcmSys.c gcm_2d_method() */
static void ref_gcm_2d_method(Gcm2dState* s, uint32_t subch, uint32_t method, uint32_t data)
{
    if (subch == 2u || subch == 3u) {
        switch (method) {
        case 0x0184u: case 0x0188u: s->dst_dma    = data; return;
        case 0x0300u:               s->color_fmt  = data; return;
        case 0x0304u:               s->pitch      = data; return;
        case 0x030Cu:               s->dst_offset = data; return;
        }
        return;
    }
    if (subch == 4u || subch == 5u) {
        switch (method) {
        case 0x0304u: s->point    = data; return;
        case 0x0308u: s->size_out = data; return;
        case 0x030Cu: return;
        }
        if (method >= 0x0400u && method <= 0x07FCu) {
            uint32_t idx = (method - 0x0400u) >> 2;
            uint32_t px  = (s->point & 0xFFFFu) + idx;
            uint32_t py  = s->point >> 16;
            uint32_t dst_pitch = s->pitch >> 16;
            int local = (s->dst_dma != 0xFEED0001u);
            uint32_t base = fake_resolve_ref(local, s->dst_offset);
            fake_write32_ref(base + py * dst_pitch + px * 4u, data);
            return;
        }
        return;
    }
}

static void ref_packet(Gcm2dState* s, uint32_t subch, uint32_t type, uint32_t method,
                       uint32_t count, const uint8_t* dp)
{
    for (uint32_t j = 0; j < count; j++) {
        uint32_t m = (type == 0u) ? (method + j * 4u) : method;
        uint32_t v = gcm_2d_read_be32(dp + j * 4u);
        ref_gcm_2d_method(s, subch, m, v);
    }
}

static void pack_be(uint8_t* out, const uint32_t* words, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        uint32_t be = gcm_2d_bswap32(words[i]);
        memcpy(out + i * 4u, &be, 4);
    }
}

static int g_fails = 0;
#define CHECK(name, cond) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s\n", (name)); g_fails++; } \
    else         { printf("PASS: %s\n", (name)); } \
} while (0)

static int state_eq(const Gcm2dState* a, const Gcm2dState* b)
{
    return memcmp(a, b, sizeof(*a)) == 0;
}

static int mem_eq(void)
{
    return memcmp(s_flat_fast, s_flat_ref, sizeof(s_flat_fast)) == 0;
}

static void reset_all(Gcm2dState* sf, Gcm2dState* sr)
{
    memset(sf, 0, sizeof(*sf));
    memset(sr, 0, sizeof(*sr));
    memset(s_flat_fast, 0x5A, sizeof(s_flat_fast));
    memset(s_flat_ref,  0x5A, sizeof(s_flat_ref));
    s_write32_calls = 0;
    s_resolve_calls = 0;
    s_coh_reserved_line = 0xFFFFFFFFu;
}

int main(void)
{
    /* 1. gcm_2d_fast_can_handle matrix */
    CHECK("subch 0 rejected", !gcm_2d_fast_can_handle(0, 0, 0x0400, 4, 0, 0));
    CHECK("subch 1 rejected", !gcm_2d_fast_can_handle(1, 0, 0x030C, 1, 0, 0));
    CHECK("subch 6 rejected", !gcm_2d_fast_can_handle(6, 0, 0x040C, 1, 0, 0));
    CHECK("subch 7 rejected", !gcm_2d_fast_can_handle(7, 0, 0x0B00, 1, 0, 0));
    CHECK("subch 2 accepted",  gcm_2d_fast_can_handle(2, 0, 0x0300, 2, 1, 2));
    CHECK("subch 3 accepted",  gcm_2d_fast_can_handle(3, 0, 0x030C, 1, 1, 4));
    CHECK("subch 5 accepted with nv309e on 4",
          gcm_2d_fast_can_handle(5, 0, 0x0304, 3, 1, 4));
    CHECK("subch 4 rejected when nv309e active on 4",
          !gcm_2d_fast_can_handle(4, 0, 0x0304, 3, 1, 4));
    CHECK("subch 5 rejected on method 0x0300",
          !gcm_2d_fast_can_handle(5, 0, 0x0300, 1, 0, 0));
    CHECK("subch 5 rejected on increasing packet spanning 0x0300",
          !gcm_2d_fast_can_handle(5, 0, 0x02FC, 3, 0, 0));
    CHECK("subch 5 rejected on non-increasing 0x0300",
          !gcm_2d_fast_can_handle(5, 2, 0x0300, 4, 0, 0));
    CHECK("subch 5 accepted on 0x0400 x4",
          gcm_2d_fast_can_handle(5, 0, 0x0400, 4, 1, 4));

    Gcm2dState sf, sr;
    uint8_t buf[128];

    /* 2. NV3062 + NV308A hot-case single-line MAIN & LOCAL direct memcpy */
    reset_all(&sf, &sr);
    uint32_t setup_dma[2] = { 0xFEED0001u, 0xFEED0001u };
    uint32_t setup_fmt[2] = { 0x0000000Au, 0x04000400u };
    uint32_t setup_off[1] = { 0x00000200u };
    uint32_t pt_sz[3]     = { (2u << 16) | 4u, 0x00010004u, 0x00010004u };
    uint32_t col4[4]      = { 0x3F800000u, 0x40000000u, 0x40400000u, 0x40800000u };

    pack_be(buf, setup_dma, 2);
    gcm_2d_fast_packet(&sf, 3, 0, 0x0184, 2, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 3, 0, 0x0184, 2, buf);

    pack_be(buf, setup_fmt, 2);
    gcm_2d_fast_packet(&sf, 3, 0, 0x0300, 2, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 3, 0, 0x0300, 2, buf);

    pack_be(buf, setup_off, 1);
    gcm_2d_fast_packet(&sf, 3, 0, 0x030C, 1, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 3, 0, 0x030C, 1, buf);

    pack_be(buf, pt_sz, 3);
    gcm_2d_fast_packet(&sf, 5, 0, 0x0304, 3, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 5, 0, 0x0304, 3, buf);

    s_write32_calls = 0; s_resolve_calls = 0;
    pack_be(buf, col4, 4);
    gcm_2d_fast_packet(&sf, 5, 0, 0x0400, 4, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 5, 0, 0x0400, 4, buf);
    CHECK("hot MAIN 4-word direct memcpy parity",
          state_eq(&sf, &sr) && mem_eq() && s_write32_calls == 0 && s_resolve_calls == 1);

    /* LOCAL DMA */
    uint32_t local_dma[1] = { 0xFEED0000u };
    pack_be(buf, local_dma, 1);
    gcm_2d_fast_packet(&sf, 2, 0, 0x0188, 1, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 2, 0, 0x0188, 1, buf);
    s_write32_calls = 0; s_resolve_calls = 0;
    pack_be(buf, col4, 4);
    gcm_2d_fast_packet(&sf, 4, 0, 0x0400, 4, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 4, 0, 0x0400, 4, buf);
    CHECK("hot LOCAL 4-word direct memcpy parity",
          state_eq(&sf, &sr) && mem_eq() && s_write32_calls == 0 && s_resolve_calls == 1);

    /* 3. Cross-128B-line fallback */
    uint32_t cross_pt[3] = { (0u << 16) | 30u, 0x00010004u, 0x00010004u }; /* 30*4 = 120 -> spans 120..136 */
    pack_be(buf, cross_pt, 3);
    gcm_2d_fast_packet(&sf, 5, 0, 0x0304, 3, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 5, 0, 0x0304, 3, buf);
    s_write32_calls = 0; s_resolve_calls = 0;
    pack_be(buf, col4, 4);
    gcm_2d_fast_packet(&sf, 5, 0, 0x0400, 4, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 5, 0, 0x0400, 4, buf);
    CHECK("cross-128B-line fallback parity",
          state_eq(&sf, &sr) && mem_eq() && s_write32_calls == 4 && s_resolve_calls == 1);

    /* 4. SPU lock-line reserved fallback */
    pack_be(buf, pt_sz, 3);
    gcm_2d_fast_packet(&sf, 5, 0, 0x0304, 3, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 5, 0, 0x0304, 3, buf);
    uint32_t ea_now = fake_resolve_ref(1, sf.dst_offset) + (sf.point >> 16) * (sf.pitch >> 16) + (sf.point & 0xFFFFu) * 4u;
    s_coh_reserved_line = ea_now >> 7;
    s_write32_calls = 0;
    uint32_t col4b[4] = { 0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u };
    pack_be(buf, col4b, 4);
    gcm_2d_fast_packet(&sf, 5, 0, 0x0400, 4, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 5, 0, 0x0400, 4, buf);
    CHECK("spu_coh_is_reserved fallback parity",
          state_eq(&sf, &sr) && mem_eq() && s_write32_calls == 4);
    s_coh_reserved_line = 0xFFFFFFFFu;

    /* 5. resv_store_active and ww_hi fallbacks */
    s_write32_calls = 0;
    uint32_t col4c[4] = { 0xAAAAAAAAu, 0xBBBBBBBBu, 0xCCCCCCCCu, 0xDDDDDDDDu };
    pack_be(buf, col4c, 4);
    gcm_2d_fast_packet(&sf, 5, 0, 0x0400, 4, buf, s_flat_fast, 1, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 5, 0, 0x0400, 4, buf);
    CHECK("resv_store_active fallback parity",
          state_eq(&sf, &sr) && mem_eq() && s_write32_calls == 4);

    s_write32_calls = 0;
    uint32_t col4d[4] = { 0x12345678u, 0x9ABCDEF0u, 0x0FEDCBA9u, 0x87654321u };
    pack_be(buf, col4d, 4);
    gcm_2d_fast_packet(&sf, 5, 0, 0x0400, 4, buf, s_flat_fast, 0, 0x20000u, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 5, 0, 0x0400, 4, buf);
    CHECK("ww_hi active fallback parity",
          state_eq(&sf, &sr) && mem_eq() && s_write32_calls == 4);

    /* 6. Non-increasing type==2 colour writes */
    s_write32_calls = 0;
    pack_be(buf, col4, 4);
    gcm_2d_fast_packet(&sf, 5, 2, 0x0408, 4, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
    ref_packet(&sr, 5, 2, 0x0408, 4, buf);
    CHECK("non-increasing type==2 parity",
          state_eq(&sf, &sr) && mem_eq() && s_write32_calls == 4);

    /* 7. Full GT5 m145 interleaved stream (64 reps) */
    reset_all(&sf, &sr);
    for (uint32_t r = 0; r < 64; r++) {
        uint32_t dma2[2] = { (r & 1u) ? 0xFEED0000u : 0xFEED0001u, (r & 1u) ? 0xFEED0000u : 0xFEED0001u };
        uint32_t fmt2[2] = { 0xAu, 0x02000200u };
        uint32_t off1[1] = { (r & 3u) * 0x100u };
        uint32_t pt3[3]  = { ((r & 7u) << 16) | ((r * 4u) & 0x3Cu), 0x00010004u, 0x00010004u };
        uint32_t c4[4]   = { r * 17u + 1u, r * 31u + 2u, r * 47u + 3u, r * 61u + 4u };

        pack_be(buf, dma2, 2);
        gcm_2d_fast_packet(&sf, 3, 0, 0x0184, 2, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
        ref_packet(&sr, 3, 0, 0x0184, 2, buf);

        pack_be(buf, fmt2, 2);
        gcm_2d_fast_packet(&sf, 3, 0, 0x0300, 2, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
        ref_packet(&sr, 3, 0, 0x0300, 2, buf);

        pack_be(buf, off1, 1);
        gcm_2d_fast_packet(&sf, 3, 0, 0x030C, 1, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
        ref_packet(&sr, 3, 0, 0x030C, 1, buf);

        pack_be(buf, pt3, 3);
        gcm_2d_fast_packet(&sf, 5, 0, 0x0304, 3, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
        ref_packet(&sr, 5, 0, 0x0304, 3, buf);

        s_coh_reserved_line = (r % 9u == 0u) ? ((fake_resolve_ref((r & 1u) != 0, off1[0]) + (pt3[0] >> 16) * 0x200u + (pt3[0] & 0xFFFFu) * 4u) >> 7) : 0xFFFFFFFFu;
        pack_be(buf, c4, 4);
        gcm_2d_fast_packet(&sf, 5, 0, 0x0400, 4, buf, s_flat_fast, 0, 0, fake_resolve, fake_write32_fast, fake_coh_reserved);
        ref_packet(&sr, 5, 0, 0x0400, 4, buf);
    }
    CHECK("m145 64-rep interleaved stream parity", state_eq(&sf, &sr) && mem_eq());

    if (g_fails) {
        fprintf(stderr, "gcm_2d_fast: %d FAILED\n", g_fails);
        return 1;
    }
    printf("gcm_2d_fast: all PASS\n");
    return 0;
}
"""


def vcenv() -> dict:
    r = subprocess.run(f'call "{VCVARS}" >nul && set', shell=True, capture_output=True, text=True)
    env = os.environ.copy()
    for line in r.stdout.splitlines():
        k, _, v = line.partition("=")
        if k:
            env[k] = v
    return env


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--from-patch", action="store_true",
                    help="Extract libs/video/gcm_2d_fast.h directly from patches/ps3recomp-5244db9-local.patch")
    args = ap.parse_args()

    with tempfile.TemporaryDirectory(prefix="gcm_2d_fast_") as td:
        tmp = Path(td)
        hdr = resolve_header(args.from_patch, tmp)
        src = tmp / "test_gcm_2d_fast.c"
        exe = tmp / "test_gcm_2d_fast.exe"
        src.write_text(TEST_C, encoding="utf-8")

        env = vcenv()
        cmd = [CLANG, "/nologo", "/O2", "/W4", "-MD", f"-I{hdr.parent}", str(src), f"/Fe{exe}", f"/Fo{tmp}\\"]
        r = subprocess.run(cmd, env=env, capture_output=True, text=True)
        if r.returncode != 0 or not exe.is_file():
            sys.stderr.write(r.stdout)
            sys.stderr.write(r.stderr)
            return 1
        q = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        sys.stdout.write(q.stdout)
        sys.stderr.write(q.stderr)
        return q.returncode


if __name__ == "__main__":
    raise SystemExit(main())
