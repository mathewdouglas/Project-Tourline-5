"""Finds the cars' headlights in made-up pixel programs, as ray tracing does (rsx_rt_headlight.h).

    .venv/Scripts/python scripts/test/rt_headlight.py [--runtime DIR] [--catalog DIR]

No game data is needed. --catalog also reads programs saved with RSX_FP_CATALOG and prints what
is found in them (never commit such files).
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
#include "rsx_rt_headlight.h"
#include <stdio.h>
#include <string.h>
enum { MOV = 1, MUL = 2, ADD = 3, MAD = 4, DP3 = 5, TXP = 0x18, EX2 = 0x1C, TEX = 0x17, DIV = 0x3A, LG2 = 0x1D, NRM = 0x39 };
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
static float f(unsigned off) { unsigned v = rsx_fp_read_word(p + off); float r; memcpy(&r, &v, 4); return r; }
/* one lamp into h[t]: r0 is the place, h1 the normal */
static unsigned kpos, ksc, katt;
static void lamp(unsigned unit, int split_mov, int wrong) {
    op(ADD, 4, 1, XYZ, 0, R(0, 0x0123), K | NEG, 0); kpos = lastk;
    if (split_mov) { op(MOV, 3, 1, X | Z, 0, H(4, 0x0123), 0, 0); op(MUL, 3, 1, Y, 0, H(4, 0x0123), src(2, 0, 0, 0x3333), 0); ksc = lastk + 12; }
    else { op(MUL, 3, 1, Y, 0, H(4, 0x0123), src(2, 0, 0, 0x3333), 0); ksc = lastk + 12; op(MOV, 3, 1, X | Z, 0, H(4, 0x0123), 0, 0); }
    op(DP3, 2, 1, Z, 0, H(4, 0x0123), H(4, 0x0123), 0);
    op(NRM, 5, 1, XYZ, 0, H(4, 0x0123), 0, 0); op(DP3, 0, 1, W, 0, H(1, 0x0123), H(5, 0x0123) | NEG, 0);
    op(MAD, 1, 1, W, 0, H(2, 0x2222), src(2, 0, 0, 0x2222), src(2, 0, 0, 0x0000)); katt = lastk;
    op(TEX, 3, 0, XYZ, unit, H(3, 0x0123), 0, 0);
    if (wrong) op(MOV, 1, 1, W, 0, H(0, 0x3333), 0, 0);
    op(DIV, 6, 1, XYZ, 0, R(3, 0x0123), H(1, 0x3333), 0);
}
static void expect(const char* what, int ok) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); if (!ok) bad = 1; }
int main(int argc, char** argv) {
    rt_head_lamp l[RT_HEAD_MAX];
    #define RUN rt_head_find(p, sizeof p, l)
    if (argc > 1) {            /* a catalog file */
        for (int i = 1; i < argc; i++) {
            FILE* h = fopen(argv[i], "rb"); if (!h) continue;
            memset(p, 0, sizeof p); fread(p, 1, sizeof p, h); fclose(h);
            const int r = RUN; const char* b = strrchr(argv[i], '/'); if (!b) b = strrchr(argv[i], '\\');
            for (int k = 0; k < r; k++) printf("%s unit %d place%c %.3f %.3f %.3f  scale %c %.3f  a %.4f b %.6f\n", b ? b + 1 : argv[i], l[k].unit, l[k].pos_neg ? '-' : ' ',
                f(l[k].pos), f(l[k].pos + 4), f(l[k].pos + 8), "xyz"[l[k].scale_c], l[k].scale ? f(l[k].scale) : 1.0f, f(l[k].a), f(l[k].b));
        }
        return 0;
    }
    n = 0; op(MOV, 0, 0, XYZ, 0, IN, 0, 0); lamp(2, 0, 0); end();
    { int r = RUN; expect("one lamp with its place, scale and falloff", r == 1 && l[0].unit == 2 && l[0].pos == kpos && !l[0].pos_neg && l[0].scale == ksc
                          && l[0].scale_c == 1 && l[0].a == katt && l[0].b == katt + 8); }
    n = 0; op(MOV, 0, 0, XYZ, 0, IN, 0, 0); lamp(3, 1, 0); { unsigned k0 = kpos; lamp(5, 0, 0); end();
      int r = RUN; expect("two lamps, the registers used again", r == 2 && l[0].pos == k0 && l[0].unit == 3 && l[1].pos == kpos && l[1].unit == 5); }
    n = 0; op(MOV, 0, 0, XYZ, 0, IN, 0, 0); lamp(2, 0, 1); end();
    { int r = RUN; expect("a cube divided by something else is no lamp", r == 0); }
    n = 0; op(MOV, 0, 0, XYZ, 0, IN, 0, 0); op(TEX, 3, 0, XYZ, 14, H(3, 0x0123), 0, 0); op(DIV, 6, 1, XYZ, 0, R(3, 0x0123), H(1, 0x3333), 0); end();
    { int r = RUN; expect("a reflection cube is no lamp", r == 0); }
    n = 0; op(MOV, 0, 0, XYZ, 0, IN, 0, 0); lamp(2, 0, 0);
    { int r = RUN; expect("a program cut short is harmless", r >= 0); }
    return bad;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--runtime', type=Path, default=Path(os.environ.get('PS3RECOMP_DIR') or ROOT / 'scratch' / 'runtime'))
    ap.add_argument('--catalog', type=Path)
    a = ap.parse_args()
    video = a.runtime / 'libs' / 'video'
    clang = shutil.which('clang') or r'C:\Program Files\LLVM\bin\clang.exe'
    with tempfile.TemporaryDirectory(prefix='rt_head_') as t:
        src, exe = Path(t) / 't.c', Path(t) / 't.exe'
        src.write_text(C)
        subprocess.run([clang, '-O1', '-w', '-D_CRT_SECURE_NO_WARNINGS', f'-I{video}', f'-I{a.runtime / "include"}',
                        str(src), str(video / 'rsx_fp_decompiler.c'), '-o', str(exe)], check=True)
        rc = subprocess.run([str(exe)]).returncode
        files = sorted(str(f) for f in a.catalog.glob('fp_*.bin')) if a.catalog else []
        for i in range(0, len(files), 100):
            subprocess.run([str(exe), *files[i:i + 100]], check=True)
        return rc


if __name__ == '__main__':
    sys.exit(main())
