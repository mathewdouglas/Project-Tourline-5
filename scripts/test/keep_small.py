"""The car cull's small triangles (GT5P_KEEP_SMALL_TRIS, nc_decide in src/gt5p_native_cull_kernel.h) on random
triangles: 2 adds only triangles that miss every sample, 1 gives the choice of 2 or of 0: of 2 when small ones are at most a quarter, else by the area of the batch.
--old HEADER: also compare 0 with another version of the header, which must decide the same.
    .venv\\Scripts\\python scripts\\test\\keep_small.py"""
import argparse, subprocess, sys, tempfile
from pathlib import Path
root = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser(); ap.add_argument("--old"); a = ap.parse_args()
UNIT = r"""
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <immintrin.h>
#define NC_TLS __declspec(thread)
#ifndef SPU_LS_SIZE
#define SPU_LS_SIZE 0x40000u
#define SPU_LS_MASK 0x3FFFFu
#endif
#include "%s"
int %s(const uint8_t* ls, uint32_t nt, uint32_t nv, int keep_small, int table, const uint8_t* cov, const uint32_t* proj, uint8_t* keep)
{
    nc_consts k; memset(&k, 0, sizeof k);
    k.bias = 0.03125f; k.k1 = 0x1p-23f; k.k2 = 0x1p-46f; k.xlim = 1280; k.ylim = 720; k.cover_mask = ~1u;
    %s
    return nc_decide(ls, 0x1000, 0x20000, nt, nv, &k, keep, 1, table ? cov : NULL, proj);
}
"""
MAIN = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int now(const uint8_t*, uint32_t, uint32_t, int, int, const uint8_t*, const uint32_t*, uint8_t*);
int old(const uint8_t*, uint32_t, uint32_t, int, int, const uint8_t*, const uint32_t*, uint8_t*);
static uint32_t s = 1; static uint32_t r(void) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
static float f(float m) { return m * (float)(r() & 0xFFFFFF) / 16777216.0f; }
static uint8_t ls[0x40000 + 64]; static _Alignas(32) uint32_t proj[4 * 2048]; static uint8_t cov[1024];
int main(void)
{
    long both = 0, back = 0, added = 0, nold = 0;
    for (int it = 0; it < 20000; it++) {
        const uint32_t nt = 1 + r() % 600, nv = 3 * nt > 2000 ? 2000 : 3 * nt; const float size = (it & 3) == 0 ? 0.2f : (it & 3) == 1 ? 40.f : f(3);
        const float ow = it % 3 ? 5 + f(60) : 700, ox = f(1200), oy = f(600); uint8_t a[4][128]; int n[4]; memset(a, 0, sizeof a);
        for (int i = 0; i < 512; i++) cov[i] = (uint8_t)(r() % 12);
        for (uint32_t t = 0; t < nt; t++) {
            const float x = ox + f(ow) - 60, y = oy + f(ow) - 40;
            for (int c = 0; c < 3; c++) {
                const uint32_t v = (3 * t + c) % nv; float p[2] = { x + f(size), y + f(size) };
                memcpy(proj + 4 * v, p, 8); proj[4 * v + 2] = r() % 50 ? 0 : ~0u; proj[4 * v + 3] = r() % 50 ? 0 : ~0u;
                ls[0x1000 + 8 * t + 2 * c] = (uint8_t)(v >> 8); ls[0x1000 + 8 * t + 2 * c + 1] = (uint8_t)v;
            }
        }
        const int tab = it >> 2 & 1;
        for (int m = 0; m < 3; m++) n[m] = now(ls, nt, nv, m, tab, cov, proj, a[m]);
#ifdef OLD
        n[3] = old(ls, nt, nv, 0, tab, cov, proj, a[3]); nold++;
        if (n[3] != n[0] || memcmp(a[3], a[0], sizeof a[0])) { printf("differs from the old header at %d\n", it); return 1; }
#endif
        if (n[0] < 0 || n[1] < 0 || n[2] < 0) { printf("declined at %d\n", it); return 1; }
        int c0 = 0, c2 = 0;
        for (int i = 0; i < 128; i++) { if (a[0][i] & ~a[2][i]) { printf("lost a triangle at %d\n", it); return 1; } c0 += __builtin_popcount(a[0][i]); c2 += __builtin_popcount(a[2][i]); }
        float x0 = 1280, y0 = 720, x1 = 0, y1 = 0;
        for (uint32_t t = 0; t < nt; t++) if (a[2][t >> 3] >> (t & 7) & 1) for (int c = 0; c < 3; c++) {
            float p[2]; memcpy(p, proj + 4 * ((3 * t + c) % nv), 8);
            if (p[0] < x0) x0 = p[0]; if (p[1] < y0) y0 = p[1]; if (p[0] > x1) x1 = p[0]; if (p[1] > y1) y1 = p[1];
        }
        if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > 1280) x1 = 1280; if (y1 > 720) y1 = 720;
        const float area = x1 > x0 && y1 > y0 ? (x1 - x0) * (y1 - y0) : 0;
        const int w = (c2 - c0) * 4 > c2 && area < 8.0f * c2 ? 0 : 2;
        if (c0 != n[0] || c2 != n[2] || n[1] != n[w] || memcmp(a[1], a[w], sizeof a[1])) { printf("wrong choice at %d\n", it); return 1; }
        added += c2 - c0; if (w) both++; else back++;
    }
    printf("PASS: 20000 batches, %ld small triangles; kept in %ld batches, as the game in %ld; %ld compared with the old header\n", added, both, back, nold);
    return !(both && back && added);
}
"""
with tempfile.TemporaryDirectory(prefix="keep_small_") as d:
    d = Path(d)
    hdr = (root / "src/gt5p_native_cull_kernel.h").as_posix()
    (d / "now.c").write_text(UNIT % (hdr, "now", "k.keep_small = keep_small;"))
    (d / "main.c").write_text(MAIN)
    src = ["now.c", "main.c"]
    if a.old:
        (d / "old.c").write_text(UNIT % (Path(a.old).resolve().as_posix(), "old", "(void)keep_small;")); src.append("old.c")
    cl = r"C:\Program Files\LLVM\bin\clang.exe"
    r = subprocess.run([cl, "-O2", "-march=haswell", "-w", *(["-DOLD"] if a.old else []), *src, "-o", "t.exe"], cwd=d, capture_output=True, text=True)
    if r.returncode: sys.exit(r.stderr[-2000:])
    r = subprocess.run([str(d / "t.exe")], capture_output=True, text=True); print(r.stdout, end=""); sys.exit(r.returncode)
