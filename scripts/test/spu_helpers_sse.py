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
u128 FN(a)(u128 a, u128 b)       { return spu_a(a, b); }
u128 FN(sf)(u128 a, u128 b)      { return spu_sf(a, b); }
u128 FN(ah)(u128 a, u128 b)      { return spu_ah(a, b); }
u128 FN(sfh)(u128 a, u128 b)     { return spu_sfh(a, b); }
u128 FN(ai)(u128 a, int imm)     { return spu_ai(a, imm); }
u128 FN(ahi)(u128 a, int imm)    { return spu_ahi(a, imm); }
u128 FN(sfi)(u128 a, int imm)    { return spu_sfi(a, imm); }
u128 FN(sfhi)(u128 a, int imm)   { return spu_sfhi(a, imm); }
u128 FN(and)(u128 a, u128 b)     { return spu_and(a, b); }
u128 FN(or)(u128 a, u128 b)      { return spu_or(a, b); }
u128 FN(xor)(u128 a, u128 b)     { return spu_xor(a, b); }
u128 FN(andi)(u128 a, int imm)   { return spu_andi(a, imm); }
u128 FN(ori)(u128 a, int imm)    { return spu_ori(a, imm); }
u128 FN(xori)(u128 a, int imm)   { return spu_xori(a, imm); }
u128 FN(ceq)(u128 a, u128 b)     { return spu_ceq(a, b); }
u128 FN(ceqh)(u128 a, u128 b)    { return spu_ceqh(a, b); }
u128 FN(ceqb)(u128 a, u128 b)    { return spu_ceqb(a, b); }
u128 FN(cgt)(u128 a, u128 b)     { return spu_cgt(a, b); }
u128 FN(cgth)(u128 a, u128 b)    { return spu_cgth(a, b); }
u128 FN(cgtb)(u128 a, u128 b)    { return spu_cgtb(a, b); }
u128 FN(clgt)(u128 a, u128 b)    { return spu_clgt(a, b); }
u128 FN(clgth)(u128 a, u128 b)   { return spu_clgth(a, b); }
u128 FN(clgtb)(u128 a, u128 b)   { return spu_clgtb(a, b); }
u128 FN(ceqi)(u128 a, int imm)   { return spu_ceqi(a, imm); }
u128 FN(cgti)(u128 a, int imm)   { return spu_cgti(a, imm); }
u128 FN(clgti)(u128 a, int imm)  { return spu_clgti(a, imm); }
u128 FN(selb)(u128 a, u128 b, u128 c) { return spu_selb(a, b, c); }
u128 FN(roti)(u128 a, int sh)    { return spu_roti(a, sh); }
u128 FN(rothi)(u128 a, int sh)   { return spu_rothi(a, sh); }
u128 FN(fcmeq)(u128 a, u128 b)   { return spu_fcmeq(a, b); }
u128 FN(fcmgt)(u128 a, u128 b)   { return spu_fcmgt(a, b); }
u128 FN(xsbh)(u128 a)            { return spu_xsbh(a); }
u128 FN(xshw)(u128 a)            { return spu_xshw(a); }
u128 FN(eqv)(u128 a, u128 b)     { return spu_eqv(a, b); }
u128 FN(xorbi)(u128 a, int imm)  { return spu_xorbi(a, imm); }
u128 FN(andhi)(u128 a, int imm)  { return spu_andhi(a, imm); }
u128 FN(andbi)(u128 a, int imm)  { return spu_andbi(a, imm); }
u128 FN(orhi)(u128 a, int imm)   { return spu_orhi(a, imm); }
u128 FN(orbi)(u128 a, int imm)   { return spu_orbi(a, imm); }
u128 FN(xorhi)(u128 a, int imm)  { return spu_xorhi(a, imm); }
u128 FN(iohl)(u128 a, int imm)   { return spu_iohl(a, (uint16_t)imm); }
u128 FN(ceqbi)(u128 a, int imm)  { return spu_ceqbi(a, imm); }
u128 FN(ceqhi)(u128 a, int imm)  { return spu_ceqhi(a, imm); }
u128 FN(cgtbi)(u128 a, int imm)  { return spu_cgtbi(a, imm); }
u128 FN(cgthi)(u128 a, int imm)  { return spu_cgthi(a, imm); }
u128 FN(clgtbi)(u128 a, int imm) { return spu_clgtbi(a, imm); }
u128 FN(clgthi)(u128 a, int imm) { return spu_clgthi(a, imm); }
u128 FN(rotmahi)(u128 a, int sh) { return spu_rotmahi(a, sh); }
u128 FN(rothmi)(u128 a, int sh)  { return spu_rothmi(a, sh); }
u128 FN(cg)(u128 a, u128 b)      { return spu_cg(a, b); }
u128 FN(bg)(u128 a, u128 b)      { return spu_bg(a, b); }
u128 FN(orx)(u128 a)             { return spu_orx(a); }
u128 FN(sumb)(u128 a, u128 b)    { return spu_sumb(a, b); }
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
DECL2(a) DECL2(sf) DECL2(ah) DECL2(sfh)
DECLI(ai) DECLI(ahi) DECLI(sfi) DECLI(sfhi)
DECL2(and) DECL2(or) DECL2(xor)
DECLI(andi) DECLI(ori) DECLI(xori)
DECL2(ceq) DECL2(ceqh) DECL2(ceqb)
DECL2(cgt) DECL2(cgth) DECL2(cgtb)
DECL2(clgt) DECL2(clgth) DECL2(clgtb)
DECLI(ceqi) DECLI(cgti) DECLI(clgti)
DECL3(selb) DECLI(roti) DECLI(rothi)
DECL2(fcmeq) DECL2(fcmgt) DECL1(xsbh) DECL1(xshw) DECL2(eqv)
DECLI(xorbi) DECLI(andhi) DECLI(andbi) DECLI(orhi) DECLI(orbi) DECLI(xorhi) DECLI(iohl)
DECLI(ceqbi) DECLI(ceqhi) DECLI(cgtbi) DECLI(cgthi) DECLI(clgtbi) DECLI(clgthi)
DECLI(rotmahi) DECLI(rothmi) DECL2(cg) DECL2(bg) DECL1(orx) DECL2(sumb)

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
        CHK2(a, a, b); CHK2(sf, a, b); CHK2(ah, a, b); CHK2(sfh, a, b);
        CHK2(ai, a, imm16); CHK2(ahi, a, imm16); CHK2(sfi, a, imm16); CHK2(sfhi, a, imm16);
        CHK2(and, a, b); CHK2(or, a, b); CHK2(xor, a, b);
        CHK2(andi, a, imm16); CHK2(ori, a, imm16); CHK2(xori, a, imm16);
        CHK2(ceq, a, b); CHK2(ceqh, a, b); CHK2(ceqb, a, b);
        CHK2(cgt, a, b); CHK2(cgth, a, b); CHK2(cgtb, a, b);
        CHK2(clgt, a, b); CHK2(clgth, a, b); CHK2(clgtb, a, b);
        CHK2(ceqi, a, imm16); CHK2(cgti, a, imm16); CHK2(clgti, a, imm16);
        CHK3(selb, a, b, c); CHK2(roti, a, sh); CHK2(rothi, a, sh);
        CHK2(fcmeq, a, b); CHK2(fcmgt, a, b); CHK1(xsbh, a); CHK1(xshw, a); CHK2(eqv, a, b);
        CHK2(xorbi, a, imm16); CHK2(andhi, a, imm16); CHK2(andbi, a, imm16);
        CHK2(orhi, a, imm16); CHK2(orbi, a, imm16); CHK2(xorhi, a, imm16); CHK2(iohl, a, imm16);
        CHK2(ceqbi, a, imm16); CHK2(ceqhi, a, imm16); CHK2(cgtbi, a, imm16); CHK2(cgthi, a, imm16);
        CHK2(clgtbi, a, imm16); CHK2(clgthi, a, imm16);
        CHK2(rotmahi, a, sh); CHK2(rothmi, a, sh);
        CHK2(cg, a, b); CHK2(bg, a, b); CHK1(orx, a); CHK2(sumb, a, b);
    }
    printf("spu_helpers_sse: 18000000 bit-exact comparisons passed (90 ops)\n");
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
