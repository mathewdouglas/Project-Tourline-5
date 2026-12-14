#!/usr/bin/env python3
"""Bit-exact check of SSE4.1/AVX2 spu_helpers.h ops against scalar reference."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get("PS3RECOMP_DIR") or (ROOT.parent / "ps3recomp-tourline5"))
CLANG = Path(r"C:\Program Files\LLVM\bin\clang-cl.exe")

HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#define SPU_LS_NO_PROBES
#define SPU_CODEGEN_HELPERS
#include "spu_context.h"
#include "spu_helpers.h"

#ifdef REF_SCALAR
#define FN(x) ref_##x
#else
#define FN(x) sse_##x
#endif

u128 FN(frest)(u128 a)   { return spu_frest(a); }
u128 FN(frsqest)(u128 a) { return spu_frsqest(a); }
u128 FN(gb)(u128 a)      { return spu_gb(a); }
u128 FN(gbh)(u128 a)     { return spu_gbh(a); }
u128 FN(gbb)(u128 a)     { return spu_gbb(a); }
u128 FN(fsm)(u128 a)     { return spu_fsm(a); }
u128 FN(fsmh)(u128 a)    { return spu_fsmh(a); }
u128 FN(fsmb)(u128 a)    { return spu_fsmb(a); }
u128 FN(fsmbi)(int imm)  { return spu_fsmbi(imm); }
u128 FN(clz)(u128 a)     { return spu_clz(a); }
u128 FN(cntb)(u128 a)    { return spu_cntb(a); }
u128 FN(absdb)(u128 a, u128 b) { return spu_absdb(a, b); }
u128 FN(avgb)(u128 a, u128 b)  { return spu_avgb(a, b); }
u128 FN(mpy)(u128 a, u128 b)   { return spu_mpy(a, b); }
u128 FN(mpya)(u128 a, u128 b, u128 c)   { return spu_mpya(a, b, c); }
u128 FN(mpyu)(u128 a, u128 b)  { return spu_mpyu(a, b); }
u128 FN(mpyi)(u128 a, int imm) { return spu_mpyi(a, imm); }
u128 FN(mpyui)(u128 a, int imm){ return spu_mpyui(a, imm); }
u128 FN(mpyh)(u128 a, u128 b)  { return spu_mpyh(a, b); }
u128 FN(mpyhh)(u128 a, u128 b) { return spu_mpyhh(a, b); }
u128 FN(mpyhhu)(u128 a, u128 b){ return spu_mpyhhu(a, b); }
u128 FN(mpyhha)(u128 a, u128 b, u128 t)  { return spu_mpyhha(a, b, t); }
u128 FN(mpyhhau)(u128 a, u128 b, u128 t) { return spu_mpyhhau(a, b, t); }
u128 FN(mpys)(u128 a, u128 b)  { return spu_mpys(a, b); }
u128 FN(shl)(u128 a, u128 b)   { return spu_shl(a, b); }
u128 FN(rot)(u128 a, u128 b)   { return spu_rot(a, b); }
u128 FN(rotm)(u128 a, u128 b)  { return spu_rotm(a, b); }
u128 FN(rotma)(u128 a, u128 b) { return spu_rotma(a, b); }
u128 FN(csflt)(u128 a, int i8) { return spu_csflt(a, i8); }
u128 FN(cuflt)(u128 a, int i8) { return spu_cuflt(a, i8); }
u128 FN(cflts)(u128 a, int i8) { return spu_cflts(a, i8); }
u128 FN(shlqbii)(u128 a, int sh) { return spu_shlqbii(a, sh); }
u128 FN(rotqbii)(u128 a, int sh) { return spu_rotqbii(a, sh); }
u128 FN(rotqmbii)(u128 a, int sh){ return spu_rotqmbii(a, sh); }
u128 FN(shlqbi)(u128 a, u128 b)  { return spu_shlqbi(a, b); }
u128 FN(rotqbi)(u128 a, u128 b)  { return spu_rotqbi(a, b); }
u128 FN(rotqmbi)(u128 a, u128 b) { return spu_rotqmbi(a, b); }
'''

DRIVER = r'''
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#define SPU_LS_NO_PROBES
#include "spu_context.h"

#define DECL1(x) extern u128 ref_##x(u128), sse_##x(u128);
#define DECL2(x) extern u128 ref_##x(u128, u128), sse_##x(u128, u128);
#define DECL3(x) extern u128 ref_##x(u128, u128, u128), sse_##x(u128, u128, u128);
#define DECLI(x) extern u128 ref_##x(u128, int), sse_##x(u128, int);
DECL1(frest) DECL1(frsqest) DECL1(gb) DECL1(gbh) DECL1(gbb)
DECL1(fsm) DECL1(fsmh) DECL1(fsmb) DECL1(clz) DECL1(cntb)
extern u128 ref_fsmbi(int), sse_fsmbi(int);
DECL2(absdb) DECL2(avgb) DECL2(mpy) DECL2(mpyu) DECL2(mpyh) DECL2(mpyhh) DECL2(mpyhhu) DECL2(mpys)
DECL3(mpya) DECL3(mpyhha) DECL3(mpyhhau)
DECLI(mpyi) DECLI(mpyui)
DECL2(shl) DECL2(rot) DECL2(rotm) DECL2(rotma)
DECLI(csflt) DECLI(cuflt) DECLI(cflts)
DECLI(shlqbii) DECLI(rotqbii) DECLI(rotqmbii)
DECL2(shlqbi) DECL2(rotqbi) DECL2(rotqmbi)

static uint32_t rng = 0x12345678u;
static uint32_t nxt(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

#define CHK1(op, a) do { u128 r1 = ref_##op(a), r2 = sse_##op(a); if (memcmp(&r1,&r2,16)) { fprintf(stderr, "FAIL " #op " t=%d\n", t); return 1; } } while(0)
#define CHK2(op, a, b) do { u128 r1 = ref_##op(a,b), r2 = sse_##op(a,b); if (memcmp(&r1,&r2,16)) { fprintf(stderr, "FAIL " #op " t=%d\n", t); return 1; } } while(0)
#define CHK3(op, a, b, c) do { u128 r1 = ref_##op(a,b,c), r2 = sse_##op(a,b,c); if (memcmp(&r1,&r2,16)) { fprintf(stderr, "FAIL " #op " t=%d\n", t); return 1; } } while(0)

int main(void) {
    uint32_t edges[] = {
        0u, 0x80000000u, 1u, 0x7FFFFFu, 0x800000u, 0x3F800000u, 0xBF800000u,
        0x4EFFFFFFu, 0x4F000000u, 0xCF000000u, 0xCF000001u, 0x7E800000u,
        0x7F000000u, 0x7F7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FC00000u,
        0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000001u, 0x80008000u, 0x00008000u,
        0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0x00010000u, 0x0000001Fu, 0x00000020u
    };
    int ne = (int)(sizeof(edges) / sizeof(edges[0]));
    for (int t = 0; t < 200000; t++) {
        u128 a, b, c;
        for (int i = 0; i < 4; i++) {
            a._u32[i] = (t < 4096) ? edges[(t >> (i * 2)) % ne] : nxt();
            b._u32[i] = (t < 4096) ? edges[(t + i * 7) % ne] : nxt();
            c._u32[i] = (t < 4096) ? edges[(t + i * 13) % ne] : nxt();
        }
        int i8 = (t < 256) ? t : (int)(nxt() & 255);
        int sh = (t & 15) - 8;
        int imm16 = (t < 65536) ? t : (int)(nxt() & 0xFFFF);
        CHK1(frest, a); CHK1(frsqest, a);
        CHK1(gb, a); CHK1(gbh, a); CHK1(gbb, a);
        CHK1(fsm, a); CHK1(fsmh, a); CHK1(fsmb, a);
        { u128 r1 = ref_fsmbi(imm16), r2 = sse_fsmbi(imm16); if (memcmp(&r1,&r2,16)) { fprintf(stderr, "FAIL fsmbi\n"); return 1; } }
        CHK1(clz, a); CHK1(cntb, a);
        CHK2(absdb, a, b); CHK2(avgb, a, b);
        CHK2(mpy, a, b); CHK3(mpya, a, b, c); CHK2(mpyu, a, b);
        CHK2(mpyi, a, imm16); CHK2(mpyui, a, imm16);
        CHK2(mpyh, a, b); CHK2(mpyhh, a, b); CHK2(mpyhhu, a, b);
        CHK3(mpyhha, a, b, c); CHK3(mpyhhau, a, b, c); CHK2(mpys, a, b);
        CHK2(shl, a, b); CHK2(rot, a, b); CHK2(rotm, a, b); CHK2(rotma, a, b);
        CHK2(csflt, a, i8); CHK2(cuflt, a, i8);
        if (i8 >= 46) { CHK2(cflts, a, i8); }
        CHK2(shlqbii, a, sh); CHK2(rotqbii, a, sh); CHK2(rotqmbii, a, sh);
        CHK2(shlqbi, a, b); CHK2(rotqbi, a, b); CHK2(rotqmbi, a, b);
    }
    printf("spu_helpers_sse: 7400000 bit-exact comparisons passed (37 ops)\n");
    return 0;
}
'''

def run_mode(flag: str) -> int:
    inc = [f"-I{RUNTIME / 'runtime' / 'spu'}", f"-I{RUNTIME / 'include'}"]
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "ops.c").write_text(HARNESS)
        (td / "main.c").write_text(DRIVER)
        subprocess.check_call([str(CLANG), "/O2", "/c", "-D_CRT_SECURE_NO_WARNINGS", "-DSPU_FLOAT_SCALAR", "-DSPU_QBI_SCALAR",
                               "-DSPU_INT_SCALAR", "-DREF_SCALAR", *inc,
                               str(td / "ops.c"), f"/Fo{td / 'ref.obj'}"],
                              stdout=subprocess.DEVNULL)
        subprocess.check_call([str(CLANG), "/O2", "/c", "-D_CRT_SECURE_NO_WARNINGS", flag, *inc,
                               str(td / "ops.c"), f"/Fo{td / 'sse.obj'}"],
                              stdout=subprocess.DEVNULL)
        subprocess.check_call([str(CLANG), "/O2", "-D_CRT_SECURE_NO_WARNINGS", *inc, str(td / "main.c"),
                               str(td / "ref.obj"), str(td / "sse.obj"), f"/Fe{td / 'test.exe'}"],
                              stdout=subprocess.DEVNULL)
        rc = subprocess.call([str(td / "test.exe")])
        if rc != 0:
            print(f"FAILED under {flag}", file=sys.stderr)
        return rc

def main() -> int:
    for flag in ("-msse4.1", "-mavx2"):
        rc = run_mode(flag)
        if rc != 0:
            return rc
    return 0

if __name__ == "__main__":
    sys.exit(main())
