"""Compare the walker's hashed distinct-texture list (RSX_TS_HASH=1) with
its linear scan.

Compiles the production tex_rec_bytes/ts_extend code from the runtime's
D3D12 backend. Only the frame record types and the texture layout helper are
stubbed. Each step extends both copies of a frame by a random number of
draws (incremental extension as rsx_d3d12_before_guest_copy does), with
unset units, zero offsets, cubes, clears, non-vp draws, repeats, list resets
and frames that reach the 2048 cap; list contents, order and counts must be
identical. No game data or GPU required.

Set PS3RECOMP_DIR to the runtime (default ../ps3recomp-tourline5).
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "diag"))
from clang_env import find_clang_cl
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))

SOURCE = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef uint64_t u64;
#define RSX_TEX_UNITS 16
#define MAX_DRAWS 6144
static char* test_getenv(const char* n) { (void)n; return NULL; }
#define getenv test_getenv
typedef struct { u32 row_bytes, rows; } rsx_tex_layout;
static void rsx_texture_layout(u32 fmt, u32 w, u32 h, rsx_tex_layout* l)
{ l->row_bytes = w * (1u + (fmt & 3u)); l->rows = h; }
typedef struct { u32 off, fmt, w, h, depth, mips; u8 set, cube; } TexRec;
typedef struct { int is_vp, is_clear; TexRec tex[RSX_TEX_UNITS]; } D3D12DrawRecord;
typedef struct {
    D3D12DrawRecord draws[MAX_DRAWS];
    u32 draw_count;
    struct { u32 off, nb; u8 cube; } ts[2048];
    u32 ts_n, ts_upto;
    u16 ts_hidx[4096];
    u32 ts_hn;
} FrameSet;
/* PRODUCTION */
static FrameSet A, B;
static u32 seed = 12345;
static u32 rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }
static void fill(D3D12DrawRecord* d, u32 pool)
{
    memset(d, 0, sizeof *d);
    d->is_vp = (rnd() % 16) != 0;
    d->is_clear = (rnd() % 32) == 0;
    u32 nu = rnd() % 17;
    for (u32 u = 0; u < nu; u++) {
        TexRec* t = &d->tex[rnd() % RSX_TEX_UNITS];
        t->set = (rnd() % 8) != 0;
        u32 r = rnd() % pool;
        t->off = (rnd() % 64) == 0 ? 0u : (r * 0x1000u + (r & 7u) * 0x10u);
        if (rnd() % 4 == 0) t->off = ((rnd() % pool) * 0x9E37u) << 4;   /* scattered, hash collisions */
        t->cube = (rnd() % 10) == 0;
        t->fmt = r % 5; t->w = 1u + r % 512; t->h = 1u + (r >> 3) % 512;
        t->depth = (r % 9) == 0 ? 4u : 1u; t->mips = r % 12;
    }
}
static int same(void)
{
    if (A.ts_n != B.ts_n || A.ts_upto != B.ts_upto) return 0;
    for (u32 k = 0; k < A.ts_n; k++)
        if (A.ts[k].off != B.ts[k].off || A.ts[k].nb != B.ts[k].nb || A.ts[k].cube != B.ts[k].cube) return 0;
    return 1;
}
int main(void)
{
    u64 steps = 0, entries = 0, capped = 0;
    for (int frame = 0; frame < 150; frame++) {
        u32 pool = (frame % 5 == 0) ? 40000u : 64u + rnd() % 3000u;
        A.draw_count = B.draw_count = 0; A.ts_n = A.ts_upto = 0; B.ts_n = B.ts_upto = 0;
        u32 total = 200 + rnd() % (MAX_DRAWS + 200);   /* past MAX_DRAWS too */
        while (A.draw_count < total) {
            u32 add = 1 + rnd() % 300;
            for (u32 i = 0; i < add && A.draw_count < MAX_DRAWS + 400; i++) {
                if (A.draw_count < MAX_DRAWS) { fill(&A.draws[A.draw_count], pool); B.draws[A.draw_count] = A.draws[A.draw_count]; }
                A.draw_count++; B.draw_count++;
            }
            ts_extend(&A);           /* linear: RSX_TS_HASH unset */
            ts_extend_hashed(&B);
            if (rnd() % 8 == 0) ts_extend_hashed(&B);   /* nothing new */
            steps++;
            if (!same()) { printf("FAIL frame %d draws %u: n %u/%u\n", frame, A.draw_count, A.ts_n, B.ts_n); return 1; }
        }
        entries += A.ts_n; capped += A.ts_n == 2048;
    }
    if (ts_hash_on()) { puts("FAIL switch on without RSX_TS_HASH"); return 1; }
    if (!capped || capped == 150) { puts("FAIL cap coverage"); return 1; }
    printf("PASS %llu incremental extensions, %llu list entries, %llu frames at the 2048 cap\n",
           (unsigned long long)steps, (unsigned long long)entries, (unsigned long long)capped);
    return 0;
}
"""


def main():
    code = backend_text(RT)
    start = code.index("static u32 tex_rec_bytes(")
    prod = code[start:code.index("/* Walker time spent waiting in rsx_d3d12_before_guest_copy", start)]
    if "ts_extend_hashed" not in prod:
        raise SystemExit("runtime has no RSX_TS_HASH (ts_extend_hashed)")
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "ts.c"
        exe = src.with_suffix(".exe")
        src.write_text(SOURCE.replace("/* PRODUCTION */", prod), encoding="utf-8")
        subprocess.run([find_clang_cl(), "/nologo", "/O2", "/std:c17", "-Wno-unused-function", str(src),
                        f"/Fe:{exe}"], cwd=td, check=True)
        subprocess.run([str(exe)], cwd=td, check=True)


if __name__ == "__main__":
    main()
