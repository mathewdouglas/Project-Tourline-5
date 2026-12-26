"""Bit-exact check + micro-benchmark for SIMD and Morton-carry paths in rsx_texture_layout.c
(RSX_TEX_DECODE_SIMD=1 vs =0 across all RSX base formats, linear/swizzled, square/rectangular/NPOT,
pitched rows, argb_as_rgba=0/1, and sub-band [y0, y1) decoding)."""
from pathlib import Path
import os, shutil, subprocess, sys, tempfile

C_SRC = r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <windows.h>
#include "rsx_texture_layout.h"

static uint32_t s_rng = 0x12345678u;
static uint32_t xorshift32(void) {
    uint32_t x = s_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s_rng = x;
    return x;
}

static void fill_rand(u8* buf, size_t n) {
    for (size_t i = 0; i < n; i++) buf[i] = (u8)(xorshift32() & 0xFFu);
}

static void run_case(u32 rsx_fmt, u32 w, u32 h, u32 pitch, int argb_as_rgba, u32 y0, u32 y1,
                     u8* src, u8* dst, u32* out_pitch, size_t* out_bytes) {
    rsx_tex_layout tl;
    rsx_texture_layout_pitched(rsx_fmt, w, h, pitch, &tl);
    u32 nrows = rsx_texture_decode_nrows(h, &tl);
    u32 dp = (tl.dst_row_bytes + 255u) & ~255u;
    if (dp < tl.dst_row_bytes) dp = tl.dst_row_bytes;
    size_t total = (size_t)dp * nrows;
    memset(dst, 0xA5, total);
    rsx_texture_decode_rows(dst, dp, src, w, h, &tl, argb_as_rgba, y0, y1);
    *out_pitch = dp;
    *out_bytes = total;
}

static double now_ms(void) {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

int main(int argc, char** argv) {
    int bench = (argc > 1 && strcmp(argv[1], "--bench") == 0);
    static const u32 fmts[] = {
        0x81, /* R8 */
        0x82, /* A1R5G5B5 */
        0x83, /* A4R4G4B4 */
        0x84, /* R5G6B5 */
        0x85, /* A8R8G8B8 */
        0x86, /* BC1 */
        0x87, /* BC2 */
        0x88, /* BC3 */
        0x8B, /* G8B8 */
        0x8C, /* R8G8 */
        0x90, /* DEPTH24_D8 */
        0x92, /* R16 */
        0x94, /* DEPTH16 */
        0x95, /* R16G16 */
        0x97, /* R5G5B5A1 */
        0x9A, /* RGBA16F */
        0x9B, /* RGBA32F */
        0x9C, /* R32F */
        0x9D, /* D1R5G5B5 */
        0x9E, /* D8R8G8B8 */
        0x9F, /* R16G16F */
    };
    static const u32 dims[][2] = {
        {1, 1}, {2, 2}, {4, 4}, {8, 8},
        {16, 4}, {4, 16}, {32, 8}, {8, 32}, {64, 32},
        {13, 7}, {17, 19}, {63, 15}, {128, 64},
    };

    if (bench) {
        const u32 W = 512, H = 512;
        u8* src = (u8*)malloc((size_t)W * H * 16);
        u8* dst = (u8*)malloc((size_t)W * H * 16 + 65536);
        fill_rand(src, (size_t)W * H * 16);
        struct { const char* name; u32 fmt; } cases[] = {
            {"linear_0x85_ARGB8",   0x85u | 0x20u},
            {"linear_0x9A_RGBA16F", 0x9Au | 0x20u},
            {"linear_0x9B_RGBA32F", 0x9Bu | 0x20u},
            {"swiz_0x85_ARGB8",     0x85u},
            {"swiz_0x8B_R8G8",      0x8Bu},
            {"swiz_0x81_R8",        0x81u},
            {"swiz_0x9A_RGBA16F",   0x9Au},
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            rsx_tex_layout tl;
            rsx_texture_layout(cases[i].fmt, W, H, &tl);
            u32 dp = (tl.dst_row_bytes + 255u) & ~255u;
            double t0 = now_ms();
            for (int it = 0; it < 40; it++)
                rsx_texture_decode(dst, dp, src, W, H, &tl, 0);
            double dt = (now_ms() - t0) / 40.0;
            printf("BENCH %s %.3f\n", cases[i].name, dt);
        }
        free(src); free(dst);
        return 0;
    }

    const size_t MAX_SRC = 256 * 256 * 16 + 4096;
    const size_t MAX_DST = 256 * 256 * 16 + 65536;
    u8* src = (u8*)malloc(MAX_SRC);
    u8* dst = (u8*)malloc(MAX_DST);
    fill_rand(src, MAX_SRC);

    /* Hash every case output with FNV-1a 64-bit so parent compares scalar vs SIMD. */
    uint64_t h_all = 14695981039346656037ull;
    unsigned cases_run = 0;
    for (size_t fi = 0; fi < sizeof(fmts) / sizeof(fmts[0]); fi++) {
        for (int ln = 0; ln < 2; ln++) {
            u32 rsx_fmt = fmts[fi] | (ln ? 0x20u : 0u);
            for (size_t di = 0; di < sizeof(dims) / sizeof(dims[0]); di++) {
                u32 w = dims[di][0], h = dims[di][1];
                for (int argb = 0; argb < 2; argb++) {
                    for (int extra_pitch = 0; extra_pitch < 2; extra_pitch++) {
                        if (extra_pitch && !ln) continue;
                        rsx_tex_layout tl0;
                        rsx_texture_layout(rsx_fmt, w, h, &tl0);
                        u32 pitch = extra_pitch ? (tl0.row_bytes + 64u) : 0u;
                        u32 nrows = rsx_texture_decode_nrows(h, &tl0);
                        u32 dp = 0; size_t nb = 0;
                        /* Full decode */
                        run_case(rsx_fmt, w, h, pitch, argb, 0, nrows, src, dst, &dp, &nb);
                        for (size_t k = 0; k < nb; k++) { h_all ^= dst[k]; h_all *= 1099511628211ull; }
                        cases_run++;
                        /* Sub-band decode when nrows >= 4 */
                        if (nrows >= 4) {
                            run_case(rsx_fmt, w, h, pitch, argb, 1, nrows - 1, src, dst, &dp, &nb);
                            for (size_t k = 0; k < nb; k++) { h_all ^= dst[k]; h_all *= 1099511628211ull; }
                            cases_run++;
                        }
                    }
                }
            }
        }
    }
    printf("CASES %u HASH %016llx\n", cases_run, (unsigned long long)h_all);
    free(src); free(dst);
    return 0;
}
'''

root = Path(__file__).resolve().parents[2]
runtime = Path(os.environ.get('PS3RECOMP_DIR', root.parent / 'ps3recomp-tourline5')).resolve()
folder = Path(tempfile.mkdtemp(prefix='tex-simd-', dir=root / 'scratch'))
try:
    c_file = folder / 'test.c'
    c_file.write_text(C_SRC, encoding='utf-8')
    exe = folder / 'test.exe'
    subprocess.run([
        r'C:\Program Files\LLVM\bin\clang.exe', '-O2', '-msse4.1', '-Wno-deprecated-declarations',
        '-I', str(runtime / 'libs/video'), '-I', str(runtime / 'include'),
        str(c_file), str(runtime / 'libs/video/rsx_texture_layout.c'),
        '-o', str(exe),
    ], check=True)

    env0 = dict(os.environ, RSX_TEX_DECODE_SIMD='0')
    env1 = dict(os.environ, RSX_TEX_DECODE_SIMD='1')
    out0 = subprocess.check_output([str(exe)], env=env0, text=True, timeout=60).strip()
    out1 = subprocess.check_output([str(exe)], env=env1, text=True, timeout=60).strip()
    print('Scalar:', out0)
    print('SIMD:  ', out1)
    if out0 != out1:
        print('FAIL: hash mismatch between RSX_TEX_DECODE_SIMD=0 and =1!', file=sys.stderr)
        sys.exit(1)

    b0 = subprocess.check_output([str(exe), '--bench'], env=env0, text=True, timeout=60).strip().splitlines()
    b1 = subprocess.check_output([str(exe), '--bench'], env=env1, text=True, timeout=60).strip().splitlines()
    for l0, l1 in zip(b0, b1):
        _, name, ms0 = l0.split()
        _, _, ms1 = l1.split()
        f0, f1 = float(ms0), float(ms1)
        spd = f0 / f1 if f1 > 0 else 0.0
        print(f'  {name:22s}: {f0:6.3f} ms -> {f1:6.3f} ms ({spd:5.2f}x)')
    print('PASS: all texture decode SIMD + Morton cases bit-exact.')
finally:
    shutil.rmtree(folder, ignore_errors=True)
