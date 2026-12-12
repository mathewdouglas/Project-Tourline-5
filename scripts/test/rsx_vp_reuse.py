"""Compare the D3D12 walker's vertex program reuse with its scalar lookup.

Set PS3RECOMP_DIR to the runtime with the current compatibility patch.
Only the live shader table is stubbed. No game data or GPU required.
"""
import os
from pathlib import Path
import subprocess
import tempfile

from w4_drawrec import find_clang_cl

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))

SOURCE = r"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
typedef uint32_t u32;
typedef uint8_t u8;
static struct { int vp_vs_n; struct { u32 hash; } vp_vs[256]; } s_d3d;
/* PRODUCTION */
static int check(const u8* code, u32 n, int gpu) {
    u32 expected = vp_hash_ucode(code, n);
    VpReuse* e = vp_reuse_find(code, n);
    assert((e != NULL) == (n >= 16 && n <= VP_REUSE_BYTES));
    if (e) {
        assert(e->hash == expected && e->bytes == n && !memcmp(code, e->code, n));
    }
    u32 hash = expected ^ (gpu ? 0x6A09E667u : 0);
    int i = 0;
    while (i < s_d3d.vp_vs_n && s_d3d.vp_vs[i].hash != hash) ++i;
    int r = vp_find_compiled(e, gpu, hash);
    assert(r == (i == s_d3d.vp_vs_n ? -1 : i));
    return r;
}
int main(void) {
    u8 bytes[16384+16] = {0};
    u8* code = bytes+1;
    u32 hash = vp_hash_ucode(code, 256);
    assert(check(code,256,0) == -1);
    s_d3d.vp_vs[1].hash = hash;
    s_d3d.vp_vs[2].hash = hash ^ 0x6A09E667u;
    s_d3d.vp_vs_n = 3;
    for (int i=0;i<20;i++) assert(check(code,256,i&1) == 1+(i&1));
    VpReuse* slot = vp_reuse_find(code,256);
    code[23] = 1; /* Same sampled words, different program. */
    assert(check(code,256,0) == -1 && vp_reuse_find(code,256) == slot);
    code[23] = 0;
    assert(check(code,256,0) == 1);
    s_d3d.vp_vs_n = 0;
    assert(check(code,256,0) == -1);
    s_d3d.vp_vs[1].hash = 0;
    s_d3d.vp_vs[0].hash = hash;
    s_d3d.vp_vs_n = 3;
    assert(check(code,256,0) == 0);
    u32 seed = 7;
    for (int i=0;i<6000;i++) {
        seed = seed*1664525u+1013904223u;
        u32 n = i % 3 ? 16u * (1u + (seed >> 25)) : seed % 16385u;
        u8* p = bytes + (i & 15);
        if (n) p[(seed >> 9) % n] ^= 0x80;
        int gpu = (seed >> 18) & 1;
        check(p,n,gpu);
        s_d3d.vp_vs_n = 1 + ((seed >> 8) & 255);
        s_d3d.vp_vs[s_d3d.vp_vs_n-1].hash = vp_hash_ucode(p,n) ^ (gpu ? 0x6A09E667u : 0);
        check(p,n,gpu);
        check(p,n,gpu);
    }
    puts("PASS collisions, CPU/GPU keys, pending, reset and 18000 lookup comparisons");
}
"""


def main():
    code = (RT / "libs/video/rsx_d3d12_backend.c").read_text(encoding="utf-8")
    start = code.index("static u32 vp_hash_ucode(")
    prod = code[start:code.index("static HRESULT d3d_compile_cached", start)]
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "vp.c"
        exe = src.with_suffix(".exe")
        src.write_text(SOURCE.replace("/* PRODUCTION */", prod), encoding="utf-8")
        subprocess.run([find_clang_cl(), "/nologo", "/O2", "/std:c17", str(src),
                        f"/Fe:{exe}"], cwd=td, check=True)
        subprocess.run([str(exe)], cwd=td, check=True)


if __name__ == "__main__":
    main()
