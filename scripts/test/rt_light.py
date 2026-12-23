"""Finds the light constant in made-up pixel programs, as ray tracing does (rsx_rt_light.h).

    .venv/Scripts/python scripts/test/rt_light.py [--runtime DIR]

Builds the scanner with the runtime's microcode reader into a small program and runs it on
programs assembled here: no game data is needed.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
C = r'''#include "rsx_fp_decompiler.h"
#include "rsx_rt_light.h"
#include <stdio.h>
#include <string.h>
enum { MOV = 1, MUL = 2, ADD = 3, MAD = 4, DP3 = 5, TXP = 0x18, EX2 = 0x1C, LG2 = 0x1D, NRM = 0x39 };
#define X 1u
#define Y 2u
#define Z 4u
#define W 8u
#define XYZ 7u
static unsigned char p[4096]; static unsigned n;
static void word(unsigned v) { v = (v << 16) | (v >> 16); p[n++] = v >> 24; p[n++] = v >> 16; p[n++] = v >> 8; p[n++] = v; }
static unsigned src(unsigned type, unsigned reg, unsigned half, unsigned s) {   /* s: four swizzle digits, x first */
    unsigned v = type | (reg << 2) | (half << 8);
    for (int i = 0; i < 4; i++) v |= ((s >> (4 * (3 - i))) & 3u) << (9 + 2 * i);
    return v; }
#define R(r, s) src(0, r, 0, s)
#define H(r, s) src(0, r, 1, s)
#define IN src(1, 0, 0, 0x0123)
#define K src(2, 0, 0, 0x0123)
#define KX src(2, 0, 0, 0x0000)
#define NEG (1u << 17)
static unsigned lastk;
static void op(unsigned o, unsigned dst, unsigned half, unsigned mask, unsigned unit, unsigned a, unsigned b, unsigned c) {
    word((o << 24) | (dst << 1) | (half << 7) | (mask << 9) | (unit << 17));
    word(a | (7u << 18)); word(b); word(c);
    if ((a & 3u) == 2 || (b & 3u) == 2 || (c & 3u) == 2) { lastk = n; for (int i = 0; i < 4; i++) word(0x3f800000u + (unsigned)i); } }
static void end(void) { op(MOV, 0, 1, XYZ, 0, H(0, 0x0123), 0, 0); { unsigned at = n - 16; unsigned v = rsx_fp_read_word(p + at) | 1u, k = n; n = at; word(v); n = k; } }
static int bad;
static void check(const char* what, int nhit, int want_n, int shadowed, int want_sh, rt_light_hit* h, unsigned k0, int neg0, int pow0, unsigned k1, int pow1) {
    int ok = nhit == want_n && shadowed == want_sh;
    if (ok && want_n > 0) ok = h[0].off == k0 && h[0].neg == neg0 && h[0].powed == pow0;
    if (ok && want_n > 1) ok = h[1].off == k1 && h[1].powed == pow1;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what); if (!ok) { bad = 1; printf("      %d hits, shadow %d\n", nhit, shadowed); } }
int main(void) {
    rt_light_hit h[RT_LIGHT_MAX]; int sh; unsigned kd, ks;
    #define RUN rt_light_find(p, sizeof p, 13, h, &sh)
    n = 0; op(NRM, 1, 1, XYZ, 0, IN, 0, 0); op(DP3, 0, 1, Z, 0, H(1, 0x0123), K, 0); kd = lastk;
    op(TXP, 0, 0, X, 13, IN, 0, 0); op(MUL, 1, 1, W, 0, H(0, 0x2222), R(0, 0x0000), 0);
    op(MUL, 0, 1, XYZ, 0, H(1, 0x3333), K, 0); end();
    { int r = RUN; check("the light times the shadow", r, 1, sh, 1, h, kd, 0, 0, 0, 0); }

    n = 0; op(DP3, 0, 1, Z, 0, H(1, 0x0123), K | NEG, 0); kd = lastk; op(DP3, 2, 1, X, 0, H(3, 0x0123), K, 0); ks = lastk;
    op(LG2, 2, 1, X, 0, H(2, 0x0000), 0, 0); op(MUL, 2, 1, X, 0, H(2, 0x0000), KX, 0); op(EX2, 2, 1, X, 0, H(2, 0x0000), 0, 0);
    op(TXP, 0, 0, X, 13, IN, 0, 0); op(MUL, 1, 1, W, 0, R(0, 0x0000), H(0, 0x2222), 0);
    op(MUL, 1, 1, Z, 0, H(2, 0x0000), R(0, 0x0000), 0); end();
    { int r = RUN; check("a negated light, and a highlight raised to a power", r, 2, sh, 1, h, kd, 1, 0, ks, 1); }

    n = 0; op(DP3, 0, 1, Z, 0, H(1, 0x0123), K, 0); op(TXP, 0, 0, X, 12, IN, 0, 0);
    op(MUL, 1, 1, W, 0, H(0, 0x2222), R(0, 0x0000), 0); end();
    { int r = RUN; check("no shadow lookup, no light", r, 0, sh, 0, h, 0, 0, 0, 0, 0); }

    n = 0; op(DP3, 0, 1, Z, 0, H(1, 0x0123), K, 0); op(TXP, 0, 0, X, 13, IN, 0, 0);
    op(MOV, 0, 1, Z, 0, H(4, 0x0123), 0, 0); op(MUL, 1, 1, W, 0, H(0, 0x2222), R(0, 0x0000), 0); end();
    { int r = RUN; check("the dot is overwritten before the product", r, 0, sh, 1, h, 0, 0, 0, 0, 0); }

    n = 0; op(DP3, 0, 1, Z, 0, H(1, 0x0123), K, 0); op(TXP, 0, 0, X, 13, IN, 0, 0);
    op(MUL, 1, 1, W, 0, H(0, 0x0000), R(0, 0x0000), 0); end();
    { int r = RUN; check("another component of the same register", r, 0, sh, 1, h, 0, 0, 0, 0, 0); }

    n = 0; op(MUL, 3, 1, X, 0, KX, H(1, 0x0000), 0); op(DP3, 0, 1, Z, 0, H(1, 0x0123), K, 0); kd = lastk; op(TXP, 0, 0, X, 13, IN, 0, 0);
    op(MAD, 5, 1, X, 0, R(0, 0x0000), H(0, 0x2222), H(3, 0x0000)); end();
    { int r = RUN; check("a product inside MAD, after another constant", r, 1, sh, 1, h, kd, 0, 0, 0, 0); if (r == 1 && h[0].slot != 1) { bad = 1; printf("FAIL  slot %d\n", h[0].slot); } }

    n = 0; op(DP3, 0, 1, Z, 0, H(1, 0x0123), K, 0);
    { int r = RUN; check("a program cut short is harmless", r >= 0 ? 0 : 1, 0, 0, 0, h, 0, 0, 0, 0, 0); }
    return bad;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--runtime', type=Path, default=Path(os.environ.get('PS3RECOMP_DIR') or ROOT / 'scratch' / 'runtime'))
    a = ap.parse_args()
    video = a.runtime / 'libs' / 'video'
    clang = shutil.which('clang') or r'C:\Program Files\LLVM\bin\clang.exe'
    with tempfile.TemporaryDirectory(prefix='rt_light_') as t:
        src, exe = Path(t) / 't.c', Path(t) / 't.exe'
        src.write_text(C)
        subprocess.run([clang, '-O1', '-w', '-D_CRT_SECURE_NO_WARNINGS', f'-I{video}', f'-I{a.runtime / "include"}',
                        str(src), str(video / 'rsx_fp_decompiler.c'), '-o', str(exe)], check=True)
        return subprocess.run([str(exe)]).returncode


if __name__ == '__main__':
    sys.exit(main())
