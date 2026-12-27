#!/usr/bin/env python3
"""Offline bit-exactness + microbenchmark for Wave 8A:
  1) rsx_fp_decompiler.c: RSX_FPHASH_FAST (packed cache + single-pass miss),
     fp_rd32, rsx_fp_apply_sampler_map, rsx_fp_apply_unnorm_scale.
  2) rsx_d3d12_backend.c: mv_pso_ensure HLSL compiles cleanly for all 6
     (OBJ=0,1,2 x VIZ=0,1) variants via D3DCompile.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT / "scratch" / "runtime")))
FP_C = RT / "libs" / "video" / "rsx_fp_decompiler.c"
VCVARS = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
CLANG = r"C:\Program Files\LLVM\bin\clang-cl.exe"


def extract_mv_hlsl() -> str:
    txt = backend_text(RT)
    m = re.search(
        r"static int mv_pso_ensure\(int obj\).*?static const char src\[\] =\s*((?:\s*\"[^\"]*\"\s*)+);",
        txt,
        re.S,
    )
    if not m:
        raise RuntimeError("Could not find mv_pso_ensure HLSL in rsx_d3d12_backend.c")
    parts = re.findall(r'"([^"]*)"', m.group(1))
    # Unescape \n inside C string literals
    return "".join(parts).replace("\\n", "\n")


HARNESS_C = r'''
#include <windows.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "rsx_fp_decompiler.c"

static uint32_t rng_s = 0x13579BDFu;
static uint32_t xorshift(void) {
    uint32_t x = rng_s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_s = x; return x;
}

static void write_fp_word(u8* p, u32 w) {
    /* inverse of rsx_fp_read_word: LE word with each 16-bit half byte-swapped */
    u32 v = ((w & 0x00FF00FFu) << 8) | ((w >> 8) & 0x00FF00FFu);
    memcpy(p, &v, 4);
}

static u32 make_prog(u8* buf, int ninst, int const_pct, int add_end, int allow_branch_const) {
    u32 off = 0;
    for (int i = 0; i < ninst && off + 16 <= 32768; i++) {
        u32 w0 = (xorshift() & ~FP_END) | ((i == ninst - 1 && add_end) ? FP_END : 0u);
        u32 w1 = xorshift() & ~FP_REG_TYPE_MASK;
        u32 w2 = (xorshift() & ~FP_REG_TYPE_MASK) & ~FP_BRANCH;
        u32 w3 = xorshift() & ~FP_REG_TYPE_MASK;
        int has_k = ((int)(xorshift() % 100) < const_pct);
        if (has_k) {
            int which = (int)(xorshift() % 3);
            if (which == 0) w1 |= FP_REG_TYPE_CONST;
            else if (which == 1) w2 |= FP_REG_TYPE_CONST;
            else w3 |= FP_REG_TYPE_CONST;
            if (allow_branch_const && (xorshift() & 7u) == 0)
                w2 |= FP_BRANCH;
        }
        write_fp_word(buf + off + 0, w0);
        write_fp_word(buf + off + 4, w1);
        write_fp_word(buf + off + 8, w2);
        write_fp_word(buf + off + 12, w3);
        off += 16;
        if (has_k && off + 16 <= 32768) {
            for (int c = 0; c < 4; c++) write_fp_word(buf + off + c * 4, xorshift());
            off += 16;
        }
    }
    return off;
}

static void reset_fph_cache(void) {
    for (int i = 0; i < FPH_ENTRIES; i++) s_fph[i].valid = 0;
}

static int test_fph_exact(void) {
    static u8 prog[32768];
    /* Verify fp_rd32 == reference byte shift across 100k random inputs */
    for (int i = 0; i < 100000; i++) {
        u8 b[4]; u32 r = xorshift(); memcpy(b, &r, 4);
        u32 be = ((u32)b[0] << 24) | ((u32)b[1] << 16) | ((u32)b[2] << 8) | (u32)b[3];
        u32 ref = (be << 16) | (be >> 16);
        if (rsx_fp_read_word(b) != ref) {
            fprintf(stderr, "FAIL: rsx_fp_read_word mismatch\n");
            return 1;
        }
    }

    int cases = 0;
    for (int tc = 0; tc < 400; tc++) {
        int ninst = (tc < 40) ? (tc + 1) : (int)(1 + (xorshift() % 180));
        int cpct  = (tc % 5 == 0) ? 0 : (tc % 5 == 1) ? 10 : (tc % 5 == 2) ? 35 : (tc % 5 == 3) ? 70 : 100;
        int ended = (tc % 17 != 0);
        int brc   = (tc % 19 == 0);
        u32 used = make_prog(prog, ninst, cpct, ended, brc);
        u32 max_b = (tc % 23 == 0 && used > 16) ? (used - 16) : (tc % 29 == 0 ? 8 : 32768);
        u32 key = (u32)(tc * 0x100u + 0x10000u);

        u32 ref_sz = rsx_fp_program_size(prog, max_b);
        u32 ref_h  = rsx_fp_code_hash(prog, max_b);
        u64 ref_id = rsx_fp_structural_hash(prog, max_b, 0);

        /* Miss populate (fast path) */
        u32 got_sz = 0, got_h = 0;
        u64 got_id = rsx_fp_code_identity_cached(key, prog, max_b, &got_sz, &got_h);
        if (got_sz != ref_sz || got_h != ref_h || got_id != ref_id) {
            fprintf(stderr, "FAIL miss tc=%d (n=%d cpct=%d end=%d brc=%d maxb=%u): sz %u/%u h %08X/%08X id %llX/%llX\n",
                    tc, ninst, cpct, ended, brc, max_b, got_sz, ref_sz, got_h, ref_h,
                    (unsigned long long)got_id, (unsigned long long)ref_id);
            return 1;
        }
        /* Hit check (fast path) */
        got_sz = 0; got_h = 0;
        got_id = rsx_fp_code_identity_cached(key, prog, max_b, &got_sz, &got_h);
        if (got_sz != ref_sz || got_h != ref_h || got_id != ref_id) {
            fprintf(stderr, "FAIL hit tc=%d\n", tc);
            return 1;
        }
        /* Mutate first instruction byte and verify cache invalidates */
        if (max_b >= 16) {
            prog[0] ^= 0x5Au;
            u32 r2_sz = rsx_fp_program_size(prog, max_b);
            u32 r2_h  = rsx_fp_code_hash(prog, max_b);
            u64 r2_id = rsx_fp_structural_hash(prog, max_b, 0);
            got_sz = 0; got_h = 0;
            got_id = rsx_fp_code_identity_cached(key, prog, max_b, &got_sz, &got_h);
            if (got_sz != r2_sz || got_h != r2_h || got_id != r2_id) {
                fprintf(stderr, "FAIL mutated tc=%d\n", tc);
                return 1;
            }
        }
        cases++;
    }
    printf("[PASS] fp_hash exactness: %d programs (miss + hit + mutated + edge cases) + 100k fp_rd32\n", cases);
    return 0;
}

static int test_hlsl_postpasses(void) {
    /* rsx_fp_apply_sampler_map */
    char buf[4096];
    strcpy(buf, "float4 a = rsx_tex[0].Sample(rsx_samp[0], uv) + rsx_tex12.Sample(rsx_samp12, uv2) + rsx_tex[15].Sample(rsx_samp[15], uv3);");
    /* map unit 0 -> 14, unit 12 -> 3, unit 15 -> 7 */
    u64 bank = (14ull << (4 * 0)) | (3ull << (4 * 12)) | (7ull << (4 * 15));
    int cnt = rsx_fp_apply_sampler_map(buf, sizeof buf, bank);
    const char* exp = "float4 a = rsx_tex[0].Sample(rsx_samp[14], uv) + rsx_tex12.Sample(rsx_samp3, uv2) + rsx_tex[15].Sample(rsx_samp[7], uv3);";
    if (cnt != 3 || strcmp(buf, exp) != 0) {
        fprintf(stderr, "FAIL sampler_map: cnt=%d got='%s'\n", cnt, buf);
        return 1;
    }

    /* rsx_fp_apply_unnorm_scale */
    strcpy(buf, "a = rsx_tex[1].Sample(rsx_samp[1], (r[0]).xy); b = rsx_tex1.Sample(rsx_samp[1], (r[1]).xy); c = rsx_tex[1].Sample(rsx_samp[1], (r[2]).xy);");
    u32 dim[16][2] = {{0}};
    dim[1][0] = 1024; dim[1][1] = 512;
    int p = rsx_fp_apply_unnorm_scale(buf, sizeof buf, 1u << 1, dim, 0);
    if (p != 3 || strstr(buf, "rsx_TEX") != NULL) {
        fprintf(stderr, "FAIL unnorm_scale: p=%d got='%s'\n", p, buf);
        return 1;
    }
    if (!strstr(buf, "(r[0]).xy * float2(") || !strstr(buf, "(r[1]).xy * float2(") || !strstr(buf, "(r[2]).xy * float2(")) {
        fprintf(stderr, "FAIL unnorm_scale content: '%s'\n", buf);
        return 1;
    }
    printf("[PASS] rsx_fp_apply_sampler_map & rsx_fp_apply_unnorm_scale exact\n");
    return 0;
}

static double bench_fph(int fast_mode, int mode_kind) {
    /* mode_kind: 0 = cache hits (64 realistic FPs), 1 = cache misses */
    static u8 progs[64][4096];
    for (int i = 0; i < 64; i++) {
        make_prog(progs[i], 48 + (i % 40), (i % 3 == 0) ? 0 : 30, 1, 0);
    }
    reset_fph_cache();
    /* Force env value before calling by patching s_fph_fast via separate process,
     * so here we just run with current env. */
    (void)fast_mode;
    /* Warm cache for hit bench */
    u32 sz = 0, h = 0;
    u64 sink = 0;
    if (mode_kind == 0) {
        for (int i = 0; i < 64; i++)
            sink ^= rsx_fp_code_identity_cached((u32)(i * 0x100u + 0x1000u), progs[i], 4096, &sz, &h);
    }
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    const int iters = mode_kind == 0 ? 4000 : 100;
    for (int it = 0; it < iters; it++) {
        for (int i = 0; i < 64; i++) {
            u32 key = mode_kind == 0 ? (u32)(i * 0x100u + 0x1000u)
                                     : (u32)((it * 64 + i) * 0x10000u + 0x100u);
            sink ^= rsx_fp_code_identity_cached(key, progs[i], 4096, &sz, &h);
        }
    }
    QueryPerformanceCounter(&t1);
    volatile u64 keep = sink; (void)keep;
    return (double)(t1.QuadPart - t0.QuadPart) * 1e9 / (double)freq.QuadPart / (double)(iters * 64);
}

static int test_mv_hlsl(const char* src) {
    const char* objv[3] = { "0", "1", "2" };
    for (int obj = 0; obj < 3; obj++) {
        size_t sz[2] = {0, 0};
        for (int viz = 0; viz < 2; viz++) {
            D3D_SHADER_MACRO defs[3] = {
                { "OBJ", objv[obj] },
                { "VIZ", viz ? "1" : "0" },
                { NULL, NULL }
            };
            ID3DBlob *vs = NULL, *ps = NULL, *err = NULL;
            HRESULT hr = D3DCompile(src, strlen(src), "motion-vectors", defs, NULL, "vs", "vs_5_0",
                                    D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vs, &err);
            if (FAILED(hr)) {
                fprintf(stderr, "FAIL MV VS obj=%d viz=%d: %s\n", obj, viz, err ? (const char*)err->lpVtbl->GetBufferPointer(err) : "?");
                return 1;
            }
            if (err) { err->lpVtbl->Release(err); err = NULL; }
            hr = D3DCompile(src, strlen(src), "motion-vectors", defs, NULL, "ps", "ps_5_0",
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &ps, &err);
            if (FAILED(hr)) {
                fprintf(stderr, "FAIL MV PS obj=%d viz=%d: %s\n", obj, viz, err ? (const char*)err->lpVtbl->GetBufferPointer(err) : "?");
                return 1;
            }
            sz[viz] = ps->lpVtbl->GetBufferSize(ps);
            vs->lpVtbl->Release(vs);
            ps->lpVtbl->Release(ps);
            if (err) err->lpVtbl->Release(err);
        }
        printf("[PASS] MV HLSL OBJ=%d: PS DXBC VIZ=1 %zu B -> VIZ=0 %zu B (%.1f%% smaller)\n",
               obj, sz[1], sz[0], 100.0 * (1.0 - (double)sz[0] / (double)sz[1]));
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 2 && strcmp(argv[1], "bench") == 0) {
        double hit_ns = bench_fph(1, 0);
        double miss_ns = bench_fph(1, 1);
        printf("BENCH hit=%.1f ns/call miss=%.1f ns/call\n", hit_ns, miss_ns);
        return 0;
    }
    if (test_fph_exact()) return 1;
    if (test_hlsl_postpasses()) return 1;
    if (argc >= 2) {
        FILE* f = fopen(argv[1], "rb");
        if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 1; }
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        char* s = (char*)malloc((size_t)n + 1);
        fread(s, 1, (size_t)n, f); s[n] = 0; fclose(f);
        int rc = test_mv_hlsl(s);
        free(s);
        if (rc) return rc;
    }
    return 0;
}
'''


def main() -> int:
    hlsl = extract_mv_hlsl()
    tmp = Path(tempfile.mkdtemp(prefix="pt5_w8a_"))
    try:
        (tmp / "mv.hlsl").write_text(hlsl, encoding="utf-8")
        (tmp / "test.c").write_text(HARNESS_C, encoding="utf-8")
        bat = tmp / "build.cmd"
        bat.write_text(
            f'@echo off\r\n'
            f'call "{VCVARS}" >nul\r\n'
            f'"{CLANG}" /O2 /W3 /nologo /D_CRT_SECURE_NO_WARNINGS -I"{RT / "libs" / "video"}" -I"{RT / "include"}" '
            f'"{tmp / "test.c"}" /Fe:"{tmp / "test.exe"}" d3dcompiler.lib\r\n',
            encoding="ascii",
        )
        subprocess.run(["cmd", "/c", str(bat)], check=True)
        exe = str(tmp / "test.exe")
        env_fast = dict(os.environ, RSX_FPHASH_FAST="1")
        env_slow = dict(os.environ, RSX_FPHASH_FAST="0")
        subprocess.run([exe, str(tmp / "mv.hlsl")], check=True, env=env_fast)
        out_slow = subprocess.check_output([exe, "bench"], text=True, env=env_slow).strip()
        out_fast = subprocess.check_output([exe, "bench"], text=True, env=env_fast).strip()
        print(f"RSX_FPHASH_FAST=0: {out_slow}")
        print(f"RSX_FPHASH_FAST=1: {out_fast}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
