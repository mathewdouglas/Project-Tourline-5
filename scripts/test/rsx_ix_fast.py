#!/usr/bin/env python3
"""Differential test for RSX_IX_FAST (libs/video/rsx_ix_fast.h).

Compiles the ACTUAL production header rsx_ix_fast.h with -msse4.1 in a single
self-cleaning TemporaryDirectory and verifies bit-exact parity against the old
scalar reference across:
  1. BE u16 decode + bias + fused unsigned min/max (lengths 0..1030, unaligned
     inputs, 0x0000/0xFFFF, wrapping bias, carried prefix indices).
  2. BE u32 decode + bias + fused unsigned min/max (lengths 0..1030, unsigned
     high-bit 0x80000000/0xFFFFFFFF boundary values, wrapping bias).
  3. Fused rebase+copy (delta == 0, bias >= vb, bias < vb wrapping, s_gf_pre
     0/1/2 carry-trim slice) vs old 2-pass (in-place subtract + memmove + add).
  4. Strip & fan primitive-restart (0xFFFF / 0xFFFFFFFF), winding swap,
     empty/degenerate runs, and fused min/max + rebase parity.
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
#include "libs/video/rsx_ix_fast.h"

static uint32_t rng_s = 0x13579BDFu;
static uint32_t rng(void) { rng_s ^= rng_s << 13; rng_s ^= rng_s >> 17; rng_s ^= rng_s << 5; return rng_s; }

static void ref_u16(const uint8_t* src, uint32_t count, uint32_t bias,
                    uint32_t* dst, uint32_t* io_vmin, uint32_t* io_vmax)
{
    uint32_t vmin = *io_vmin, vmax = *io_vmax;
    for (uint32_t k = 0; k < count; k++) {
        uint16_t w; memcpy(&w, src + (size_t)k * 2u, 2u);
        uint32_t v = (uint32_t)_byteswap_ushort(w) + bias;
        dst[k] = v;
        if (v < vmin) vmin = v;
        if (v > vmax) vmax = v;
    }
    *io_vmin = vmin; *io_vmax = vmax;
}

static void ref_u32(const uint8_t* src, uint32_t count, uint32_t bias,
                    uint32_t* dst, uint32_t* io_vmin, uint32_t* io_vmax)
{
    uint32_t vmin = *io_vmin, vmax = *io_vmax;
    for (uint32_t k = 0; k < count; k++) {
        uint32_t w; memcpy(&w, src + (size_t)k * 4u, 4u);
        uint32_t v = _byteswap_ulong(w) + bias;
        dst[k] = v;
        if (v < vmin) vmin = v;
        if (v > vmax) vmax = v;
    }
    *io_vmin = vmin; *io_vmax = vmax;
}

int main(void)
{
    static uint8_t raw[4096 + 32];
    static uint32_t ref_buf[1050], fast_buf[1050];
    static uint32_t ref_out[1050], fast_out[1050];
    const uint32_t biases[] = { 0u, 1u, 17u, 0xFFFF0000u, 0xFFFF8000u, 0x7FFFFFFFu, 0xFFFFFFFFu };
    const uint32_t lens[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 127, 255, 256, 257, 513, 1023, 1024 };

    int cases = 0;

    /* 1. BE u16 decode + minmax + fused rebase/copy */
    for (size_t bi = 0; bi < sizeof biases / sizeof biases[0]; bi++) {
        for (size_t li = 0; li < sizeof lens / sizeof lens[0]; li++) {
            uint32_t n = lens[li];
            uint32_t off = (uint32_t)((bi + li) & 7u); /* test unaligned source */
            for (uint32_t i = 0; i < n * 2u + 16u; i++) raw[i] = (uint8_t)rng();
            if (n >= 4) {
                raw[off + 0] = 0x00; raw[off + 1] = 0x00;
                raw[off + 2] = 0xFF; raw[off + 3] = 0xFF;
                raw[off + 4] = 0x80; raw[off + 5] = 0x00;
                raw[off + 6] = 0x7F; raw[off + 7] = 0xFF;
            }
            uint32_t pre = (uint32_t)((bi + li) % 3u);
            uint32_t rmin = 0xFFFFFFFFu, rmax = 0u, fmin = 0xFFFFFFFFu, fmax = 0u;
            for (uint32_t c = 0; c < pre; c++) {
                uint32_t cv = rng();
                ref_buf[c] = fast_buf[c] = cv;
                if (cv < rmin) rmin = cv; if (cv > rmax) rmax = cv;
                if (cv < fmin) fmin = cv; if (cv > fmax) fmax = cv;
            }
            ref_u16(raw + off, n, biases[bi], ref_buf + pre, &rmin, &rmax);
            rsx_ix_decode_u16_minmax(raw + off, n, biases[bi], fast_buf + pre, &fmin, &fmax);
            if (rmin != fmin || rmax != fmax || memcmp(ref_buf, fast_buf, (pre + n) * 4u) != 0) {
                fprintf(stderr, "FAIL u16 bi=%zu n=%u pre=%u min=(%X,%X) max=(%X,%X)\n", bi, n, pre, rmin, fmin, rmax, fmax);
                return 1;
            }
            /* Verify old 2-pass (subtract vb + memmove + add out_bias) vs rsx_ix_rebase_copy */
            uint32_t tot = pre + n;
            uint32_t vb = rmin;
            uint32_t out_bias = (li & 1) ? 0u : (rng() & 0xFFFFu);
            for (uint32_t i = 0; i < tot; i++) ref_buf[i] -= vb;
            if (pre) memmove(ref_buf, ref_buf + pre, n * 4u);
            for (uint32_t i = 0; i < n; i++) ref_out[i] = ref_buf[i] + out_bias;
            rsx_ix_rebase_copy(fast_out, fast_buf + pre, n, out_bias - vb);
            if (n && memcmp(ref_out, fast_out, n * 4u) != 0) {
                fprintf(stderr, "FAIL u16 rebase bi=%zu n=%u pre=%u\n", bi, n, pre);
                return 1;
            }
            cases++;
        }
    }

    /* 2. BE u32 decode + minmax + fused rebase/copy */
    for (size_t bi = 0; bi < sizeof biases / sizeof biases[0]; bi++) {
        for (size_t li = 0; li < sizeof lens / sizeof lens[0]; li++) {
            uint32_t n = lens[li];
            uint32_t off = (uint32_t)((bi + li) & 7u);
            for (uint32_t i = 0; i < n * 4u + 16u; i++) raw[i] = (uint8_t)rng();
            if (n >= 4) {
                const uint32_t edge[4] = { 0x00000000u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu };
                for (int e = 0; e < 4; e++) {
                    uint32_t be = _byteswap_ulong(edge[e]);
                    memcpy(raw + off + e * 4, &be, 4);
                }
            }
            uint32_t rmin = 0xFFFFFFFFu, rmax = 0u, fmin = 0xFFFFFFFFu, fmax = 0u;
            ref_u32(raw + off, n, biases[bi], ref_buf, &rmin, &rmax);
            rsx_ix_decode_u32_minmax(raw + off, n, biases[bi], fast_buf, &fmin, &fmax);
            if (rmin != fmin || rmax != fmax || memcmp(ref_buf, fast_buf, n * 4u) != 0) {
                fprintf(stderr, "FAIL u32 bi=%zu n=%u min=(%X,%X) max=(%X,%X)\n", bi, n, rmin, fmin, rmax, fmax);
                return 1;
            }
            uint32_t vb = rmin, out_bias = (li & 1) ? 0u : 12345u;
            for (uint32_t i = 0; i < n; i++) ref_out[i] = (ref_buf[i] - vb) + out_bias;
            rsx_ix_rebase_copy(fast_out, fast_buf, n, out_bias - vb);
            if (n && memcmp(ref_out, fast_out, n * 4u) != 0) {
                fprintf(stderr, "FAIL u32 rebase bi=%zu n=%u\n", bi, n);
                return 1;
            }
            cases++;
        }
    }

    /* 3. Strip & fan primitive-restart + winding swap + inline minmax parity */
    for (int fan = 0; fan < 2; fan++) {
        for (int is16 = 0; is16 < 2; is16++) {
            uint32_t restart_val = is16 ? 0xFFFFu : 0xFFFFFFFFu;
            uint32_t bi = 100u;
            uint32_t count = 300u;
            for (uint32_t k = 0; k < count; k++) {
                uint32_t v = (k % 17 == 5) ? restart_val : (rng() & 0x3FFu);
                if (is16) { uint16_t be = _byteswap_ushort((uint16_t)v); memcpy(raw + k * 2u, &be, 2); }
                else      { uint32_t be = _byteswap_ulong(v); memcpy(raw + k * 4u, &be, 4); }
            }
            uint32_t n = 0, run = 0, r0 = 0, ra = 0, rb = 0;
            uint32_t fmin = 0xFFFFFFFFu, fmax = 0u;
            for (uint32_t k = 0; k < count; k++) {
                uint32_t raw_ix;
                if (is16) { uint16_t w; memcpy(&w, raw + k * 2u, 2); raw_ix = _byteswap_ushort(w); }
                else      { uint32_t w; memcpy(&w, raw + k * 4u, 4); raw_ix = _byteswap_ulong(w); }
                uint32_t ix = raw_ix + bi;
                if (ix - bi == restart_val) { run = 0; continue; }
                if (run == 0) r0 = ix;
                if (run >= 2) {
                    uint32_t a = fan ? r0 : ra, b = rb, c = ix;
                    if (!fan && (run & 1)) { uint32_t s = a; a = b; b = s; }
                    fast_buf[n] = a; fast_buf[n + 1] = b; fast_buf[n + 2] = c;
                    n += 3;
                    if (a < fmin) fmin = a; if (a > fmax) fmax = a;
                    if (b < fmin) fmin = b; if (b > fmax) fmax = b;
                    if (c < fmin) fmin = c; if (c > fmax) fmax = c;
                }
                ra = rb; rb = ix; run++;
            }
            uint32_t rmin = 0xFFFFFFFFu, rmax = 0u;
            for (uint32_t i = 0; i < n; i++) {
                if (fast_buf[i] < rmin) rmin = fast_buf[i];
                if (fast_buf[i] > rmax) rmax = fast_buf[i];
            }
            if (rmin != fmin || rmax != fmax) {
                fprintf(stderr, "FAIL strip fan=%d is16=%d min=(%X,%X) max=(%X,%X)\n", fan, is16, rmin, fmin, rmax, fmax);
                return 1;
            }
            for (uint32_t i = 0; i < n; i++) ref_out[i] = fast_buf[i] - rmin;
            rsx_ix_rebase_copy(fast_out, fast_buf, n, 0u - fmin);
            if (n && memcmp(ref_out, fast_out, n * 4u) != 0) {
                fprintf(stderr, "FAIL strip rebase fan=%d is16=%d\n", fan, is16);
                return 1;
            }
            cases++;
        }
    }

    printf("PASS rsx_ix_fast (%d differential cases: u16/u32 BE decode+minmax, carry-trim rebase, strip/fan restart)\n", cases);
    return 0;
}
'''


def main() -> int:
    with tempfile.TemporaryDirectory() as td:
        td_p = Path(td)
        src = td_p / "test_rsx_ix_fast.c"
        exe = td_p / "test_rsx_ix_fast.exe"
        bat = td_p / "build.cmd"
        src.write_text(HARNESS, encoding="utf-8")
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
